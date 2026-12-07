#include "mppch.h"
#include "Profiler.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/Platform.h"

#include <thread>

namespace Melaphyre {

	namespace {

		// --- Records: what threads write into their buffers ----------------------------------------------

		enum class RecordKind : uint32_t
		{
			Begin = 1,
			End = 2
		};

		struct Record
		{
			int64_t Ticks = 0;
			uint64_t Context = 0; // Begin: the scope's context (the frame index for frame scopes)
			ProfileScopeId Scope = 0;
			RecordKind Kind = RecordKind::Begin;
		};

		// One thread's records: a single-producer (the thread), single-consumer (the main thread) ring.
		// Begin reserves room for the ends of every open scope, so an end always fits.
		class ThreadRecorder
		{
		public:
			ThreadRecorder(uint32_t thread, uint32_t capacity)
				: m_Thread(thread), m_Records(capacity), m_Mask(capacity - 1)
			{
				MP_CORE_ASSERT((capacity & (capacity - 1)) == 0, "Profiler buffers hold a power of two of records");
			}

			// --- The owning thread ---
			bool Begin(ProfileScopeId scope, uint64_t context, int64_t ticks)
			{
				if (m_Open >= Profiler::MaxDepth)
				{
					m_Dropped.fetch_add(1, std::memory_order_relaxed);
					return false;
				}
				const uint64_t write = m_Write.load(std::memory_order_relaxed);
				const uint64_t read = m_Read.load(std::memory_order_acquire);
				const uint64_t free = m_Records.size() - (write - read);
				if (free < static_cast<uint64_t>(m_Open) + 2)
				{
					m_Dropped.fetch_add(1, std::memory_order_relaxed);
					return false;
				}
				m_Records[write & m_Mask] = Record{ ticks, context, scope, RecordKind::Begin };
				m_Write.store(write + 1, std::memory_order_release);
				m_Open++;
				return true;
			}

			void End(ProfileScopeId scope, int64_t ticks)
			{
				const uint64_t write = m_Write.load(std::memory_order_relaxed);
				m_Records[write & m_Mask] = Record{ ticks, 0, scope, RecordKind::End };
				m_Write.store(write + 1, std::memory_order_release);
				if (m_Open > 0)
					m_Open--;
			}

			uint32_t EditorDepth = 0; // recorded Editor scopes open on the thread (owning thread only)

			// --- The main thread ---
			template<typename Function>
			void Drain(Function&& function)
			{
				const uint64_t write = m_Write.load(std::memory_order_acquire);
				uint64_t read = m_Read.load(std::memory_order_relaxed);
				for (; read != write; read++)
					function(m_Records[read & m_Mask]);
				m_Read.store(write, std::memory_order_release);
			}

			void Discard() { m_Read.store(m_Write.load(std::memory_order_acquire), std::memory_order_release); }
			bool IsEmpty() const { return m_Read.load(std::memory_order_relaxed) == m_Write.load(std::memory_order_acquire); }
			uint64_t GetDropped() const { return m_Dropped.load(std::memory_order_relaxed); }
			uint32_t GetThread() const { return m_Thread; }
			void Retire() { m_Retired.store(true, std::memory_order_release); }
			bool IsRetired() const { return m_Retired.load(std::memory_order_acquire); }
		private:
			uint32_t m_Thread;
			std::vector<Record> m_Records;
			uint64_t m_Mask;
			std::atomic<uint64_t> m_Write = 0;
			std::atomic<uint64_t> m_Read = 0;
			std::atomic<uint64_t> m_Dropped = 0;
			std::atomic<bool> m_Retired = false;
			uint32_t m_Open = 0; // owning thread only
		};

		// Keeps a thread's recorder alive as long as the thread and marks it retired when the thread ends;
		// the collector drops it after reading what is left. The plain pointer is the hot path.
		struct RecorderHolder
		{
			Ref<ThreadRecorder> Recorder;

			~RecorderHolder();
		};

		thread_local ThreadRecorder* t_Recorder = nullptr;
		// The name SetThreadName gave a thread that has not recorded yet.
		thread_local std::string t_PendingThreadName;
		// Set when the thread's holder is destroyed: scopes in later thread_local destructors record nothing
		// (the retired recorder may already be freed).
		thread_local bool t_ThreadExited = false;
		thread_local RecorderHolder t_RecorderHolder;

		RecorderHolder::~RecorderHolder()
		{
			t_ThreadExited = true;
			t_Recorder = nullptr;
			if (Recorder)
				Recorder->Retire();
		}

		// --- The scope table: appended under a lock, read without one ------------------------------------

		struct ScopeEntry
		{
			ProfileScopeInfo Info;
			bool Editor = false;
		};

		class ScopeTable
		{
		public:
			static constexpr uint32_t ChunkSize = 1024;
			static constexpr uint32_t MaxChunks = 4096;

			uint32_t GetCount() const { return m_Count.load(std::memory_order_acquire); }

			const ScopeEntry* Find(ProfileScopeId scope) const
			{
				if (scope >= GetCount())
					return nullptr;
				const ScopeEntry* chunk = m_Chunks[scope / ChunkSize].load(std::memory_order_acquire);
				return chunk ? &chunk[scope % ChunkSize] : nullptr;
			}

			// Under the registry lock. Nullopt when the table is full.
			std::optional<ProfileScopeId> Append(ProfileScopeInfo info)
			{
				const uint32_t index = m_Count.load(std::memory_order_relaxed);
				if (index / ChunkSize >= MaxChunks)
					return std::nullopt;
				std::unique_ptr<ScopeEntry[]>& owned = m_Owned[index / ChunkSize];
				if (!owned)
				{
					owned = std::make_unique<ScopeEntry[]>(ChunkSize);
					m_Chunks[index / ChunkSize].store(owned.get(), std::memory_order_release);
				}
				ScopeEntry& entry = owned[index % ChunkSize];
				entry.Editor = info.Category == ProfileCategory::Editor;
				entry.Info = std::move(info);
				m_Count.store(index + 1, std::memory_order_release);
				return index;
			}
		private:
			std::array<std::atomic<ScopeEntry*>, MaxChunks> m_Chunks = {};
			std::array<std::unique_ptr<ScopeEntry[]>, MaxChunks> m_Owned;
			std::atomic<uint32_t> m_Count = 0;
		};

		std::string ScopeKey(std::string_view name, ProfileCategory category, ProfileScopeKind kind, std::string_view source)
		{
			std::string key;
			key.reserve(name.size() + source.size() + 4);
			key.append(name);
			key.push_back('\x1f');
			key.push_back(static_cast<char>('A' + static_cast<int>(category)));
			key.push_back(static_cast<char>('A' + static_cast<int>(kind)));
			key.append(source);
			return key;
		}

		// --- The collector (main thread) ----------------------------------------------------------------

		struct OpenSample
		{
			size_t Builder = 0; // the frame builder (main thread) the sample was added to
			size_t Index = 0;   // in that frame's lane
		};

		// A frame being assembled from the main thread's records (frames nest).
		struct FrameBuilder
		{
			ProfileFrame Frame;
			size_t OpenBase = 0; // the main thread's open samples below this frame
			// Main-thread scopes begun outside every recorded frame and open around this one (Application::Run
			// when the profiler was switched on before it): set aside while the frame records.
			uint32_t OuterStrayDepth = 0;
		};

		// What the collector keeps per thread between frames.
		struct CollectedThread
		{
			Ref<ThreadRecorder> Recorder;
			// Worker threads: scopes still open at the last publish (continued in the next frame).
			struct OpenWorkerSample
			{
				ProfileScopeId Scope = 0;
				uint64_t Context = 0;
				int64_t Begin = 0;
				size_t Index = 0;
			};
			std::vector<OpenWorkerSample> Open;
			uint32_t StrayDepth = 0; // begins whose frame was not recorded (main thread)
			uint64_t DroppedSeen = 0;
			// The latest time given to the thread's samples: times never go back within a thread (a clock
			// read before a record was written can be older than the last drain), so samples always nest.
			// Worker threads: also where the part published last ended, so a continued part starts there.
			int64_t Cursor = std::numeric_limits<int64_t>::min();
		};

		struct ApiFrame
		{
			uint64_t Index = 0;
			bool Recorded = false;
			bool GpuWork = false;
			uint32_t Flags = ProfileFrameFlags::None;
			uint32_t UserSampleBase = 0;
			uint32_t PreviousUserFloor = 0;
		};

		struct UserSample
		{
			ProfileScopeId Scope = 0;
			bool Recorded = false;
		};

		class FrameRing final : public ProfileFrameSet
		{
		public:
			size_t GetFrameCount() const override { return Count; }
			const ProfileFrame& GetFrame(size_t index) const override { return Frames[(Start + index) % Frames.size()]; }
			ProfileFrame& GetFrame(size_t index) { return Frames[(Start + index) % Frames.size()]; }
			const ProfileScopeInfo* FindScope(ProfileScopeId scope) const override;
			std::string GetThreadName(uint32_t thread) const override;
			std::string GetContextName(uint64_t context) const override;
			std::vector<ProfileCounterInfo> GetCounters() const override;
			ProfileGpuInfo GetGpuInfo() const override;

			std::vector<ProfileFrame> Frames;
			size_t Start = 0;
			size_t Count = 0;
		};

		class FrameList final : public ProfileFrameSet
		{
		public:
			size_t GetFrameCount() const override { return Frames.size(); }
			const ProfileFrame& GetFrame(size_t index) const override { return Frames[index]; }
			const ProfileScopeInfo* FindScope(ProfileScopeId scope) const override;
			std::string GetThreadName(uint32_t thread) const override;
			std::string GetContextName(uint64_t context) const override;
			std::vector<ProfileCounterInfo> GetCounters() const override;
			ProfileGpuInfo GetGpuInfo() const override;

			std::vector<ProfileFrame> Frames;
		};

		struct ProfilerState
		{
			ProfilerState()
			{
				Ring.Frames.resize(Profiler::DefaultHistorySize);
				UserSamples.reserve(Profiler::MaxUserSampleDepth);
				OpenFrames.reserve(16);
				Builders.resize(4);
				Scopes.Append(ProfileScopeInfo{ "Frame", ProfileCategory::Other, ProfileScopeKind::Code, {} });
				ScopeIds.emplace(ScopeKey("Frame", ProfileCategory::Other, ProfileScopeKind::Code, {}), FrameScopeId);
				Scopes.Append(ProfileScopeInfo{ "Unknown Scope", ProfileCategory::Other, ProfileScopeKind::Code, {} });
				ScopeIds.emplace(ScopeKey("Unknown Scope", ProfileCategory::Other, ProfileScopeKind::Code, {}), UnknownScopeId);
			}

			~ProfilerState()
			{
				// Threads still running during static destruction must not record into a destroyed state.
				Destroying = true;
				Profiler::SetEnabled(false);
			}

			bool Destroying = false;

			// Registry (any thread; RegistryMutex).
			std::mutex RegistryMutex;
			ScopeTable Scopes;
			std::unordered_map<std::string, ProfileScopeId> ScopeIds;
			std::vector<Ref<ThreadRecorder>> Recorders;
			std::vector<std::string> ThreadNames;
			std::thread::id MainThread;
			std::vector<ProfileCounterInfo> CounterInfos;
			std::unordered_map<std::string, ProfileCounterId> CounterIds;
			ProfileGpuInfo Gpu = { false, {}, "no GPU device" };
			// Lanes of frames that left the history, their sample vectors kept for the next frames.
			std::vector<ProfileLane> SpareLanes;
			std::atomic<Profiler::Clock> Clock = nullptr;

			// Main thread.
			std::vector<CollectedThread> Collected; // parallel to Recorders up to CollectedRecorders
			std::vector<ApiFrame> OpenFrames;
			std::vector<FrameBuilder> Builders;
			size_t BuilderDepth = 0;
			std::vector<OpenSample> MainOpen;
			uint64_t NextFrameIndex = 0;
			FrameRing Ring;
			std::vector<double> CurrentCounters;
			std::function<void()> CounterCollector;
			std::function<std::string(uint64_t)> ContextNamer;
			std::unordered_map<uint64_t, std::string> ContextNames;
			size_t ContextNamesAfterPrune = 0;
			std::vector<UserSample> UserSamples;
			uint32_t UserFloor = 0;
			std::unordered_set<ProfileScopeId> ReportedUnclosed;
			std::optional<double> LastCpuFrameTime;
			std::optional<double> LastGpuFrameTime;
			uint64_t LastGpuFrameIndex = 0;
			// Results for frames not published yet (rare: a frame paused for a long time).
			std::unordered_map<uint64_t, std::pair<std::vector<ProfileGpuSample>, ProfileGpuState>> EarlyGpuResults;

			// Captures.
			ProfileCaptureStatus CaptureStatus;
			FrameList CaptureFrames;
			bool CaptureEnabledProfiler = false;
			uint64_t FinishingSince = 0; // NextFrameIndex when Finishing began
			Ref<const ProfileCapture> Capture;
			uint64_t DroppedTotal = 0;
		};

		ProfilerState& State()
		{
			static ProfilerState s_State;
			return s_State;
		}

		bool IsEditorScope(ProfileScopeId scope)
		{
			const ScopeEntry* entry = State().Scopes.Find(scope);
			return entry && entry->Editor;
		}

		ThreadRecorder* RegisterThread()
		{
			ProfilerState& state = State();
			std::lock_guard lock(state.RegistryMutex);
			const std::thread::id id = std::this_thread::get_id();
			const bool main = id == state.MainThread;
			const uint32_t thread = static_cast<uint32_t>(state.ThreadNames.size());
			Ref<ThreadRecorder> recorder = CreateRef<ThreadRecorder>(thread, main ? Profiler::MainThreadBufferRecords : Profiler::WorkerThreadBufferRecords);
			// A name the thread gave itself before it recorded (it dies with the thread, so a later thread with
			// the same id never inherits it).
			std::string name = !t_PendingThreadName.empty() ? std::move(t_PendingThreadName) : (main ? std::string("Main Thread") : fmt::format("Thread {}", thread));
			t_PendingThreadName.clear();
			state.ThreadNames.push_back(std::move(name));
			state.Recorders.push_back(recorder);
			t_RecorderHolder.Recorder = recorder;
			t_Recorder = recorder.get();
			return t_Recorder;
		}

		// Brings the collector's thread list up to date with the registry (new threads).
		void SyncCollectedThreads(ProfilerState& state)
		{
			std::lock_guard lock(state.RegistryMutex);
			for (const Ref<ThreadRecorder>& recorder : state.Recorders)
			{
				const bool known = std::any_of(state.Collected.begin(), state.Collected.end(), [&](const CollectedThread& collected) { return collected.Recorder == recorder; });
				if (!known)
					state.Collected.push_back(CollectedThread{ recorder, {}, 0, recorder->GetDropped() });
			}
		}

		void DropRetiredThreads(ProfilerState& state)
		{
			std::lock_guard lock(state.RegistryMutex);
			for (size_t index = state.Collected.size(); index > 0; index--)
			{
				CollectedThread& collected = state.Collected[index - 1];
				if (!collected.Recorder->IsRetired() || !collected.Recorder->IsEmpty() || !collected.Open.empty())
					continue;
				std::erase(state.Recorders, collected.Recorder);
				state.Collected.erase(state.Collected.begin() + static_cast<std::ptrdiff_t>(index - 1));
			}
		}

		// A frame's lane of `thread`; a new lane takes a spare's sample vector (no allocation once the
		// history is full: the frames leaving it hand their lanes on).
		ProfileLane& LaneFor(std::vector<ProfileLane>& spares, ProfileFrame& frame, uint32_t thread)
		{
			for (ProfileLane& lane : frame.Lanes)
			{
				if (lane.Thread == thread)
					return lane;
			}
			if (spares.empty())
			{
				ProfileLane& lane = frame.Lanes.emplace_back();
				lane.Thread = thread;
				return lane;
			}
			ProfileLane& lane = frame.Lanes.emplace_back(std::move(spares.back()));
			spares.pop_back();
			lane.Thread = thread;
			lane.Samples.clear();
			return lane;
		}

		// Empties a frame, keeping its lanes' sample vectors as spares.
		void RecycleFrame(ProfilerState& state, ProfileFrame& frame)
		{
			// Enough for every thread of a few frames; more are let go.
			constexpr size_t MaxSpareLanes = 256;
			for (ProfileLane& lane : frame.Lanes)
			{
				if (state.SpareLanes.size() >= MaxSpareLanes)
					break;
				lane.Samples.clear();
				state.SpareLanes.push_back(std::move(lane));
			}
			frame.Clear();
		}

		FrameBuilder& PushBuilder(ProfilerState& state)
		{
			if (state.BuilderDepth == state.Builders.size())
				state.Builders.emplace_back();
			FrameBuilder& builder = state.Builders[state.BuilderDepth++];
			RecycleFrame(state, builder.Frame);
			builder.OpenBase = state.MainOpen.size();
			return builder;
		}

		// Turns the main thread's records into samples of the frame builders; returns the builder that the
		// End record of `endingFrame` closed (nullopt when the drain did not close it).
		std::optional<size_t> ProcessMainRecords(ProfilerState& state, CollectedThread& main, uint64_t endingFrame)
		{
			std::optional<size_t> closed;
			const uint32_t thread = main.Recorder->GetThread();
			main.Recorder->Drain([&](const Record& source) {
				Record record = source;
				record.Ticks = std::max(record.Ticks, main.Cursor);
				main.Cursor = record.Ticks;
				if (record.Kind == RecordKind::Begin)
				{
					if (record.Scope == FrameScopeId)
					{
						FrameBuilder& builder = PushBuilder(state);
						builder.OuterStrayDepth = main.StrayDepth;
						main.StrayDepth = 0;
						builder.Frame.Index = record.Context;
						builder.Frame.Begin = record.Ticks;
						ProfileLane& lane = LaneFor(state.SpareLanes, builder.Frame, thread);
						lane.Samples.push_back(ProfileSample{ record.Ticks, record.Ticks, 0, FrameScopeId, 0, ProfileSampleFlags::None });
						state.MainOpen.push_back(OpenSample{ state.BuilderDepth - 1, 0 });
						return;
					}
					if (state.BuilderDepth == 0 || main.StrayDepth > 0)
					{
						// Begun outside every recorded frame (the profiler was switched on mid-frame).
						main.StrayDepth++;
						return;
					}
					const size_t builderIndex = state.BuilderDepth - 1;
					FrameBuilder& builder = state.Builders[builderIndex];
					ProfileLane& lane = LaneFor(state.SpareLanes, builder.Frame, thread);
					const size_t depth = state.MainOpen.size() - builder.OpenBase;
					lane.Samples.push_back(ProfileSample{ record.Ticks, record.Ticks, record.Context, record.Scope, static_cast<uint16_t>(depth), ProfileSampleFlags::None });
					state.MainOpen.push_back(OpenSample{ builderIndex, lane.Samples.size() - 1 });
					return;
				}

				if (main.StrayDepth > 0)
				{
					main.StrayDepth--;
					return;
				}
				if (state.MainOpen.empty())
					return; // an end whose begin was discarded (the profiler was switched off and on)
				const OpenSample open = state.MainOpen.back();
				state.MainOpen.pop_back();
				FrameBuilder& builder = state.Builders[open.Builder];
				ProfileLane& lane = LaneFor(state.SpareLanes, builder.Frame, thread);
				if (open.Index < lane.Samples.size())
					lane.Samples[open.Index].End = record.Ticks;
				if (record.Scope == FrameScopeId && open.Index == 0)
				{
					main.StrayDepth = builder.OuterStrayDepth;
					builder.Frame.End = record.Ticks;
					if (builder.Frame.Index == endingFrame)
						closed = open.Builder;
				}
			});
			return closed;
		}

		// Moves a worker thread's records into `frame`'s lane of that thread. Its part of the thread's time
		// starts where the part published last ended (scopes still open there continue from it, so parts
		// never overlap, nested frames included) and ends at `frameEnd` or the thread's latest record.
		void ProcessWorkerRecords(std::vector<ProfileLane>& spares, CollectedThread& worker, ProfileFrame& frame, int64_t frameEnd)
		{
			const uint32_t thread = worker.Recorder->GetThread();
			ProfileLane* lane = nullptr;
			auto getLane = [&]() -> ProfileLane& {
				if (!lane)
					lane = &LaneFor(spares, frame, thread);
				return *lane;
			};
			for (size_t depth = 0; depth < worker.Open.size(); depth++)
			{
				CollectedThread::OpenWorkerSample& open = worker.Open[depth];
				ProfileLane& target = getLane();
				target.Samples.push_back(ProfileSample{ worker.Cursor, worker.Cursor, open.Context, open.Scope, static_cast<uint16_t>(depth), ProfileSampleFlags::Continued });
				open.Index = target.Samples.size() - 1;
			}
			worker.Recorder->Drain([&](const Record& record) {
				// Times never go back within the thread: every end is at or after its begin, and children stay
				// inside their parents.
				const int64_t ticks = std::max(record.Ticks, worker.Cursor);
				worker.Cursor = ticks;
				if (record.Kind == RecordKind::Begin)
				{
					ProfileLane& target = getLane();
					target.Samples.push_back(ProfileSample{ ticks, ticks, record.Context, record.Scope, static_cast<uint16_t>(worker.Open.size()), ProfileSampleFlags::None });
					worker.Open.push_back(CollectedThread::OpenWorkerSample{ record.Scope, record.Context, ticks, target.Samples.size() - 1 });
					return;
				}
				if (worker.Open.empty())
					return;
				const CollectedThread::OpenWorkerSample open = worker.Open.back();
				worker.Open.pop_back();
				ProfileLane& target = getLane();
				if (open.Index < target.Samples.size())
					target.Samples[open.Index].End = ticks;
			});
			// Still open: this frame's part ends at the frame's end, or later when the thread recorded after it
			// (between the frame's end and this drain).
			if (lane && !worker.Open.empty())
			{
				worker.Cursor = std::max(worker.Cursor, frameEnd);
				for (const CollectedThread::OpenWorkerSample& open : worker.Open)
				{
					ProfileSample& sample = lane->Samples[open.Index];
					sample.End = worker.Cursor;
					sample.Flags |= ProfileSampleFlags::Open;
				}
			}
		}

		void SortLanes(ProfileFrame& frame, uint32_t mainThread)
		{
			std::stable_sort(frame.Lanes.begin(), frame.Lanes.end(), [mainThread](const ProfileLane& a, const ProfileLane& b) {
				const bool aMain = a.Thread == mainThread;
				const bool bMain = b.Thread == mainThread;
				if (aMain != bMain)
					return aMain;
				return a.Thread < b.Thread;
			});
		}

		void ApplyGpuResults(ProfileFrame& frame, std::span<const ProfileGpuSample> samples, ProfileGpuState state)
		{
			frame.Gpu.assign(samples.begin(), samples.end());
			frame.GpuState = state;
		}

		bool CaptureHasPendingGpu(const ProfilerState& state)
		{
			return std::any_of(state.CaptureFrames.Frames.begin(), state.CaptureFrames.Frames.end(), [](const ProfileFrame& frame) { return frame.GpuState == ProfileGpuState::Pending; });
		}

		// Who recorded a capture: the application and the engine's build.
		void StampCapture(ProfileCapture& capture)
		{
			capture.BuildIdentity = std::string(GetBuildInfo().Identity);
			capture.Application = Application::Exists() ? Application::Get().GetSpecification().Name : std::string();
		}

		void CompleteCapture(ProfilerState& state)
		{
			Ref<ProfileCapture> capture = CreateRef<ProfileCapture>();
			StampCapture(*capture);
			capture->Frames = std::move(state.CaptureFrames.Frames);
			state.CaptureFrames.Frames.clear();
			{
				std::lock_guard lock(state.RegistryMutex);
				const uint32_t count = state.Scopes.GetCount();
				capture->Scopes.reserve(count);
				for (uint32_t scope = 0; scope < count; scope++)
					capture->Scopes.push_back(state.Scopes.Find(scope)->Info);
				capture->Threads = state.ThreadNames;
				capture->CounterInfos = state.CounterInfos;
				capture->Gpu = state.Gpu;
			}
			for (const ProfileFrame& frame : capture->Frames)
			{
				for (const ProfileLane& lane : frame.Lanes)
				{
					for (const ProfileSample& sample : lane.Samples)
					{
						if (sample.Context == 0 || capture->ContextNames.contains(sample.Context))
							continue;
						if (const auto it = state.ContextNames.find(sample.Context); it != state.ContextNames.end())
							capture->ContextNames.emplace(sample.Context, it->second);
					}
				}
			}
			state.Capture = std::move(capture);
			state.CaptureStatus.State = ProfileCaptureState::Complete;
		}

		// Moves a capture along: Capturing → Finishing (every frame recorded) → Complete (every GPU
		// timing in, or given up on).
		void UpdateCapture(ProfilerState& state)
		{
			ProfileCaptureStatus& status = state.CaptureStatus;
			if (status.State == ProfileCaptureState::Capturing && status.FramesRecorded >= status.FramesRequested)
			{
				status.State = ProfileCaptureState::Finishing;
				state.FinishingSince = state.NextFrameIndex;
				if (state.CaptureEnabledProfiler)
				{
					state.CaptureEnabledProfiler = false;
					Profiler::SetEnabled(false);
				}
			}
			if (status.State != ProfileCaptureState::Finishing)
				return;
			// GPU timings arrive a few frames late; frames that never get them (a lost device) are not waited
			// for beyond this.
			constexpr uint64_t GpuWaitFrames = 120;
			if (CaptureHasPendingGpu(state) && state.NextFrameIndex - state.FinishingSince < GpuWaitFrames)
				return;
			for (ProfileFrame& frame : state.CaptureFrames.Frames)
			{
				if (frame.GpuState == ProfileGpuState::Pending)
					frame.GpuState = ProfileGpuState::Unavailable;
			}
			CompleteCapture(state);
		}

		void NameContexts(ProfilerState& state, const ProfileFrame& frame)
		{
			if (!state.ContextNamer)
				return;
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
				{
					if (sample.Context == 0 || state.ContextNames.contains(sample.Context))
						continue;
					state.ContextNames.emplace(sample.Context, state.ContextNamer(sample.Context));
				}
			}
		}

		// Entities come and go: once the names have doubled since the last pruning (and number thousands), the
		// names no kept frame (history, capture in progress, `current`) refers to are dropped.
		void PruneContextNames(ProfilerState& state, const ProfileFrame& current)
		{
			constexpr size_t MinimumNames = 4096;
			if (state.ContextNames.size() < std::max(MinimumNames, state.ContextNamesAfterPrune * 2))
				return;
			std::unordered_map<uint64_t, std::string> kept;
			auto keep = [&](const ProfileFrame& frame) {
				for (const ProfileLane& lane : frame.Lanes)
				{
					for (const ProfileSample& sample : lane.Samples)
					{
						if (sample.Context == 0 || kept.contains(sample.Context))
							continue;
						if (const auto it = state.ContextNames.find(sample.Context); it != state.ContextNames.end())
							kept.emplace(sample.Context, it->second);
					}
				}
			};
			for (size_t index = 0; index < state.Ring.Count; index++)
				keep(state.Ring.GetFrame(index));
			for (const ProfileFrame& frame : state.CaptureFrames.Frames)
				keep(frame);
			keep(current);
			state.ContextNames = std::move(kept);
			state.ContextNamesAfterPrune = state.ContextNames.size();
		}

		// The frame built in `builder` joins the history (and the capture).
		void Publish(ProfilerState& state, FrameBuilder& builder, const ApiFrame& apiFrame, uint32_t mainThread)
		{
			ProfileFrame& frame = builder.Frame;
			frame.Flags |= apiFrame.Flags;
			frame.GpuState = apiFrame.GpuWork ? ProfileGpuState::Pending : ProfileGpuState::None;
			if (const auto early = state.EarlyGpuResults.find(frame.Index); early != state.EarlyGpuResults.end())
			{
				ApplyGpuResults(frame, early->second.first, early->second.second);
				state.EarlyGpuResults.erase(early);
			}
			frame.Counters.assign(state.CurrentCounters.begin(), state.CurrentCounters.end());
			std::fill(state.CurrentCounters.begin(), state.CurrentCounters.end(), ProfileCounterNotSet);
			SortLanes(frame, mainThread);
			NameContexts(state, frame);
			PruneContextNames(state, frame);
			state.LastCpuFrameTime = ProfileToMilliseconds(frame.GetDuration());

			FrameRing& ring = state.Ring;
			size_t slot = 0;
			if (ring.Count < ring.Frames.size())
			{
				slot = (ring.Start + ring.Count) % ring.Frames.size();
				ring.Count++;
			}
			else
			{
				slot = ring.Start;
				ring.Start = (ring.Start + 1) % ring.Frames.size();
			}
			if (state.CaptureStatus.State == ProfileCaptureState::Capturing)
			{
				state.CaptureFrames.Frames.push_back(frame);
				state.CaptureStatus.FramesRecorded++;
			}
			std::swap(ring.Frames[slot], frame);
			RecycleFrame(state, frame);
		}

		ProfileFrame* FindPublishedFrame(ProfilerState& state, uint64_t frameIndex)
		{
			for (size_t position = state.Ring.Count; position > 0; position--)
			{
				ProfileFrame& frame = state.Ring.GetFrame(position - 1);
				if (frame.Index == frameIndex)
					return &frame;
			}
			return nullptr;
		}

		void DiscardAllRecords(ProfilerState& state)
		{
			std::lock_guard lock(state.RegistryMutex);
			for (const Ref<ThreadRecorder>& recorder : state.Recorders)
				recorder->Discard();
		}

		void ResetCollector(ProfilerState& state)
		{
			for (CollectedThread& collected : state.Collected)
			{
				collected.Open.clear();
				collected.StrayDepth = 0;
				collected.Cursor = std::numeric_limits<int64_t>::min();
				collected.DroppedSeen = collected.Recorder->GetDropped();
			}
			state.MainOpen.clear();
			state.BuilderDepth = 0;
		}

		void ResetCapture(ProfilerState& state)
		{
			state.CaptureStatus = {};
			state.CaptureFrames.Frames.clear();
			if (state.CaptureEnabledProfiler)
			{
				state.CaptureEnabledProfiler = false;
				Profiler::SetEnabled(false);
			}
		}

		void CheckMainThread([[maybe_unused]] const char* function)
		{
			[[maybe_unused]] const ProfilerState& state = State();
			MP_CORE_ASSERT(state.MainThread == std::thread::id() || state.MainThread == std::this_thread::get_id(), "Profiler::{} must run on the main thread", function);
		}

		void ClaimMainThread(ProfilerState& state)
		{
			if (state.MainThread != std::thread::id())
				return;
			std::lock_guard lock(state.RegistryMutex);
			state.MainThread = std::this_thread::get_id();
		}

		const std::string_view ModulePrefixes[] = { "Melaphyre::" };

		bool IsIdentifierCharacter(char character)
		{
			return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '_';
		}

	}

	// --- FrameRing / FrameList tables --------------------------------------------------------------------

	namespace {

		const ProfileScopeInfo* FindLiveScope(ProfileScopeId scope)
		{
			const ScopeEntry* entry = State().Scopes.Find(scope);
			return entry ? &entry->Info : nullptr;
		}

		std::string LiveThreadName(uint32_t thread)
		{
			ProfilerState& state = State();
			std::lock_guard lock(state.RegistryMutex);
			return thread < state.ThreadNames.size() ? state.ThreadNames[thread] : fmt::format("Thread {}", thread);
		}

		std::string LiveContextName(uint64_t context)
		{
			const ProfilerState& state = State();
			const auto it = state.ContextNames.find(context);
			return it != state.ContextNames.end() ? it->second : std::string();
		}

	}

	const ProfileScopeInfo* FrameRing::FindScope(ProfileScopeId scope) const
	{
		return FindLiveScope(scope);
	}

	std::string FrameRing::GetThreadName(uint32_t thread) const
	{
		return LiveThreadName(thread);
	}

	std::string FrameRing::GetContextName(uint64_t context) const
	{
		return LiveContextName(context);
	}

	std::vector<ProfileCounterInfo> FrameRing::GetCounters() const
	{
		return Profiler::GetCounterInfos();
	}

	ProfileGpuInfo FrameRing::GetGpuInfo() const
	{
		return Profiler::GetGpuInfo();
	}

	const ProfileScopeInfo* FrameList::FindScope(ProfileScopeId scope) const
	{
		return FindLiveScope(scope);
	}

	std::string FrameList::GetThreadName(uint32_t thread) const
	{
		return LiveThreadName(thread);
	}

	std::string FrameList::GetContextName(uint64_t context) const
	{
		return LiveContextName(context);
	}

	std::vector<ProfileCounterInfo> FrameList::GetCounters() const
	{
		return Profiler::GetCounterInfos();
	}

	ProfileGpuInfo FrameList::GetGpuInfo() const
	{
		return Profiler::GetGpuInfo();
	}

	// --- Names --------------------------------------------------------------------------------------------

	std::string_view ProfileCaptureStateName(ProfileCaptureState state)
	{
		switch (state)
		{
			case ProfileCaptureState::None: return "None";
			case ProfileCaptureState::Capturing: return "Capturing";
			case ProfileCaptureState::Finishing: return "Finishing";
			case ProfileCaptureState::Complete: return "Complete";
		}
		return "Unknown";
	}

	std::string ProfileFunctionName(std::string_view signature, std::string_view function)
	{
		if (function.empty())
			return std::string(signature);
		// MSVC's __FUNCSIG__ and GCC/Clang's __PRETTY_FUNCTION__ put the qualified name before the
		// parameter list: find the first "<function>(" and walk back over the qualification (template
		// arguments may hold spaces).
		size_t end = std::string_view::npos;
		for (size_t position = signature.find(function); position != std::string_view::npos && end == std::string_view::npos; position = signature.find(function, position + 1))
		{
			const size_t after = position + function.size();
			const bool boundaryBefore = position == 0 || !IsIdentifierCharacter(signature[position - 1]);
			if (boundaryBefore && after < signature.size() && signature[after] == '(')
				end = after;
		}
		if (end == std::string_view::npos)
			return std::string(function);
		size_t begin = end - function.size();
		int templateDepth = 0;
		while (begin > 0)
		{
			const char character = signature[begin - 1];
			if (character == '>')
				templateDepth++;
			else if (character == '<')
			{
				if (templateDepth == 0)
					break;
				templateDepth--;
			}
			else if (templateDepth == 0 && !IsIdentifierCharacter(character) && character != ':' && character != '~')
				break;
			begin--;
		}
		std::string_view name = signature.substr(begin, end - begin);
		for (std::string_view prefix : ModulePrefixes)
		{
			if (name.starts_with(prefix))
				name.remove_prefix(prefix.size());
		}
		return std::string(name);
	}

	ProfileCategory ProfileCategoryFromFile(std::string_view file)
	{
		std::string path(file);
		std::replace(path.begin(), path.end(), '\\', '/');
		if (path.find("Melaphyre-Editor/") != std::string::npos)
			return ProfileCategory::Editor;
		struct Folder
		{
			std::string_view Name;
			ProfileCategory Category;
		};
		static constexpr Folder Folders[] = {
			{ "/Melaphyre/Scripting/", ProfileCategory::Scripts },
			{ "/Melaphyre/Plugins/", ProfileCategory::Plugins },
			{ "/Melaphyre/Physics/", ProfileCategory::Physics },
			{ "/Melaphyre/Animation/", ProfileCategory::Animation },
			{ "/Melaphyre/Audio/", ProfileCategory::Audio },
			{ "/Melaphyre/Navigation/", ProfileCategory::Navigation },
			{ "/Melaphyre/Particles/", ProfileCategory::Particles },
			{ "/Melaphyre/UI/", ProfileCategory::UI },
			{ "/Melaphyre/Networking/", ProfileCategory::Networking },
			{ "/Platform/ENet/", ProfileCategory::Networking },
			{ "/Melaphyre/Asset/", ProfileCategory::Assets },
			{ "/Melaphyre/Renderer/", ProfileCategory::Rendering },
			{ "/Platform/Vulkan/", ProfileCategory::Rendering },
			{ "/Melaphyre/ImGui/", ProfileCategory::Editor },
			{ "/Melaphyre/Input/", ProfileCategory::Input },
			{ "/Platform/GLFW/", ProfileCategory::Input },
		};
		for (const Folder& folder : Folders)
		{
			if (path.find(folder.Name) != std::string::npos)
				return folder.Category;
		}
		return ProfileCategory::Other;
	}

	// --- Recording ---------------------------------------------------------------------------------------

	ProfileScopeId Profiler::RegisterScope(std::string_view name, ProfileCategory category, ProfileScopeKind kind, std::string_view source)
	{
		ProfilerState& state = State();
		std::string key = ScopeKey(name, category, kind, source);
		std::lock_guard lock(state.RegistryMutex);
		if (const auto it = state.ScopeIds.find(key); it != state.ScopeIds.end())
			return it->second;
		const std::optional<ProfileScopeId> id = state.Scopes.Append(ProfileScopeInfo{ std::string(name), category, kind, std::string(source) });
		if (!id)
		{
			// More than four million distinct scopes is a bug (names built from data); a stand-in scope
			// rather than failing a site.
			return UnknownScopeId;
		}
		state.ScopeIds.emplace(std::move(key), *id);
		return *id;
	}

	ProfileScopeId Profiler::RegisterFunctionScope(const char* signature, const char* function, const char* file)
	{
		return RegisterScope(ProfileFunctionName(signature, function), ProfileCategoryFromFile(file));
	}

	ProfileScopeId Profiler::RegisterFileScope(std::string_view name, const char* file)
	{
		return RegisterScope(name, ProfileCategoryFromFile(file));
	}

	ProfileScopeInfo Profiler::GetScopeInfo(ProfileScopeId scope)
	{
		const ScopeEntry* entry = State().Scopes.Find(scope);
		return entry ? entry->Info : ProfileScopeInfo{};
	}

	uint32_t Profiler::GetScopeCount()
	{
		return State().Scopes.GetCount();
	}

	bool Profiler::BeginScope(ProfileScopeId scope, uint64_t context)
	{
		// Only BeginFrame records the frame scope: a fallback id must not open a frame.
		return BeginRecord(scope == FrameScopeId ? UnknownScopeId : scope, context);
	}

	void Profiler::EndScope(ProfileScopeId scope)
	{
		EndRecord(scope == FrameScopeId ? UnknownScopeId : scope);
	}

	bool Profiler::BeginRecord(ProfileScopeId scope, uint64_t context)
	{
		if (!IsEnabled() || t_ThreadExited)
			return false;
		ThreadRecorder* recorder = t_Recorder ? t_Recorder : RegisterThread();
		const bool editor = IsEditorScope(scope);
		if (editor && recorder->EditorDepth > 0 && !IsEditorDetail())
			return false;
		if (!recorder->Begin(scope, context, Now()))
			return false;
		if (editor)
			recorder->EditorDepth++;
		return true;
	}

	void Profiler::EndRecord(ProfileScopeId scope)
	{
		ThreadRecorder* recorder = t_Recorder;
		if (!recorder || t_ThreadExited)
			return;
		recorder->End(scope, Now());
		if (recorder->EditorDepth > 0 && IsEditorScope(scope))
			recorder->EditorDepth--;
	}

	void Profiler::SetThreadName(std::string_view name)
	{
		ProfilerState& state = State();
		std::lock_guard lock(state.RegistryMutex);
		if (ThreadRecorder* recorder = t_Recorder)
		{
			state.ThreadNames[recorder->GetThread()] = std::string(name);
			return;
		}
		t_PendingThreadName = std::string(name);
	}

	// --- Frames ------------------------------------------------------------------------------------------

	void Profiler::BeginFrame()
	{
		ProfilerState& state = State();
		ClaimMainThread(state);
		CheckMainThread("BeginFrame");
		ApiFrame frame;
		frame.Index = ++state.NextFrameIndex;
		frame.Flags = state.OpenFrames.empty() ? ProfileFrameFlags::None : ProfileFrameFlags::Nested;
		frame.UserSampleBase = static_cast<uint32_t>(state.UserSamples.size());
		frame.PreviousUserFloor = state.UserFloor;
		state.UserFloor = frame.UserSampleBase;
		frame.Recorded = IsEnabled() && BeginRecord(FrameScopeId, frame.Index);
		state.OpenFrames.push_back(frame);
	}

	void Profiler::EndFrame()
	{
		ProfilerState& state = State();
		CheckMainThread("EndFrame");
		if (state.OpenFrames.empty())
			return;

		// Samples a script left open (top-level code: the editor's lua.exec) end with the frame.
		const uint32_t userBase = state.OpenFrames.back().UserSampleBase;
		if (state.UserSamples.size() > userBase)
		{
			ProfileScopeId first = 0;
			const uint32_t closed = CloseUserSamples(userBase, &first);
			if (state.ReportedUnclosed.insert(first).second)
				MP_CORE_WARN("Profiler: {} sample(s) begun with Profiler.BeginSample were still open at the end of the frame (the outermost: '{}'); they were ended there", closed, GetScopeInfo(first).Name);
		}

		const ApiFrame frame = state.OpenFrames.back();
		state.OpenFrames.pop_back();
		state.UserFloor = frame.PreviousUserFloor;
		if (frame.Recorded)
		{
			if (state.CounterCollector)
				state.CounterCollector();
			EndRecord(FrameScopeId);

			SyncCollectedThreads(state);
			const ThreadRecorder* mainRecorder = t_Recorder;
			CollectedThread* main = nullptr;
			for (CollectedThread& collected : state.Collected)
			{
				if (collected.Recorder.get() == mainRecorder)
					main = &collected;
			}
			std::optional<size_t> builder = main ? ProcessMainRecords(state, *main, frame.Index) : std::nullopt;
			if (builder)
			{
				FrameBuilder& built = state.Builders[*builder];
				ProfileFrame& published = built.Frame;
				uint64_t dropped = 0;
				for (CollectedThread& collected : state.Collected)
				{
					const uint64_t total = collected.Recorder->GetDropped();
					dropped += total - collected.DroppedSeen;
					collected.DroppedSeen = total;
					if (&collected != main)
						ProcessWorkerRecords(state.SpareLanes, collected, published, published.End);
				}
				published.DroppedScopes = static_cast<uint32_t>(std::min<uint64_t>(dropped, UINT32_MAX));
				if (dropped > 0)
					published.Flags |= ProfileFrameFlags::Truncated;
				state.DroppedTotal += dropped;
				Publish(state, built, frame, mainRecorder ? mainRecorder->GetThread() : 0);
				// The builder closed by this frame is the innermost one.
				state.MainOpen.resize(std::min(state.MainOpen.size(), built.OpenBase));
				state.BuilderDepth = *builder;
			}
			DropRetiredThreads(state);
		}
		UpdateCapture(state);
	}

	void Profiler::MarkGameFrame()
	{
		ProfilerState& state = State();
		if (!state.OpenFrames.empty())
			state.OpenFrames.back().Flags |= ProfileFrameFlags::Game;
	}

	uint64_t Profiler::GetCurrentFrameIndex()
	{
		const ProfilerState& state = State();
		for (size_t index = state.OpenFrames.size(); index > 0; index--)
		{
			if (state.OpenFrames[index - 1].Recorded)
				return state.OpenFrames[index - 1].Index;
		}
		return 0;
	}

	bool Profiler::IsFrameOpen(uint64_t frameIndex)
	{
		const ProfilerState& state = State();
		return std::any_of(state.OpenFrames.begin(), state.OpenFrames.end(), [frameIndex](const ApiFrame& frame) { return frame.Index == frameIndex; });
	}

	// --- Control -----------------------------------------------------------------------------------------

	void Profiler::SetEnabled(bool enabled)
	{
		ProfilerState& state = State();
		if (enabled == IsEnabled())
			return;
		if (enabled)
		{
			ClaimMainThread(state);
			CheckMainThread("SetEnabled");
			// Whatever threads wrote before belongs to an earlier session.
			DiscardAllRecords(state);
			ResetCollector(state);
		}
		s_Enabled.store(enabled, std::memory_order_relaxed);
		// A capture records only while the profiler does: switching it off (profiler.stop, selecting a frame,
		// Profiler.enabled = false) ends the capture with the frames it has, rather than leaving it waiting.
		if (!enabled && !state.Destroying && state.CaptureStatus.State == ProfileCaptureState::Capturing && std::this_thread::get_id() == state.MainThread)
		{
			state.CaptureEnabledProfiler = false;
			state.CaptureStatus.FramesRequested = state.CaptureStatus.FramesRecorded;
			UpdateCapture(state);
		}
	}

	void Profiler::SetEditorDetail(bool detail)
	{
		s_EditorDetail.store(detail, std::memory_order_relaxed);
	}

	void Profiler::SetHistorySize(uint32_t frames)
	{
		ProfilerState& state = State();
		CheckMainThread("SetHistorySize");
		frames = std::clamp(frames, MinHistorySize, MaxHistorySize);
		FrameRing& ring = state.Ring;
		if (frames == ring.Frames.size())
			return;
		std::vector<ProfileFrame> kept;
		const size_t keep = std::min<size_t>(ring.Count, frames);
		kept.reserve(frames);
		for (size_t index = ring.Count - keep; index < ring.Count; index++)
			kept.push_back(std::move(ring.GetFrame(index)));
		kept.resize(frames);
		ring.Frames = std::move(kept);
		ring.Start = 0;
		ring.Count = keep;
	}

	uint32_t Profiler::GetHistorySize()
	{
		return static_cast<uint32_t>(State().Ring.Frames.size());
	}

	void Profiler::Clear()
	{
		ProfilerState& state = State();
		CheckMainThread("Clear");
		for (ProfileFrame& frame : state.Ring.Frames)
			frame.Clear();
		state.Ring.Start = 0;
		state.Ring.Count = 0;
		ResetCapture(state);
		state.Capture.reset();
		state.ContextNames.clear();
		state.ContextNamesAfterPrune = 0;
		state.EarlyGpuResults.clear();
		state.LastCpuFrameTime.reset();
		state.LastGpuFrameTime.reset();
		state.LastGpuFrameIndex = 0;
		std::fill(state.CurrentCounters.begin(), state.CurrentCounters.end(), ProfileCounterNotSet);
	}

	const ProfileFrameSet& Profiler::GetHistory()
	{
		return State().Ring;
	}

	void Profiler::StartCapture(uint32_t frames)
	{
		ProfilerState& state = State();
		CheckMainThread("StartCapture");
		ResetCapture(state);
		state.Capture.reset();
		state.CaptureStatus.State = ProfileCaptureState::Capturing;
		state.CaptureStatus.FramesRequested = std::clamp<uint32_t>(frames, 1, MaxCaptureFrames);
		state.CaptureFrames.Frames.reserve(std::min<uint32_t>(state.CaptureStatus.FramesRequested, 4096));
		if (!IsEnabled())
		{
			SetEnabled(true);
			state.CaptureEnabledProfiler = true;
		}
	}

	void Profiler::CancelCapture()
	{
		ProfilerState& state = State();
		CheckMainThread("CancelCapture");
		if (state.CaptureStatus.State == ProfileCaptureState::Capturing || state.CaptureStatus.State == ProfileCaptureState::Finishing)
			ResetCapture(state);
	}

	void Profiler::EndCapture()
	{
		ProfilerState& state = State();
		CheckMainThread("EndCapture");
		if (state.CaptureStatus.State != ProfileCaptureState::Capturing)
			return;
		state.CaptureStatus.FramesRequested = state.CaptureStatus.FramesRecorded;
		UpdateCapture(state);
	}

	ProfileCaptureStatus Profiler::GetCaptureStatus()
	{
		return State().CaptureStatus;
	}

	const ProfileFrameSet& Profiler::GetCaptureInProgress()
	{
		return State().CaptureFrames;
	}

	Ref<const ProfileCapture> Profiler::GetCapture()
	{
		return State().Capture;
	}

	void Profiler::SetCapture(Ref<const ProfileCapture> capture)
	{
		ProfilerState& state = State();
		CheckMainThread("SetCapture");
		ResetCapture(state);
		state.Capture = std::move(capture);
		if (state.Capture)
		{
			state.CaptureStatus.State = ProfileCaptureState::Complete;
			state.CaptureStatus.FramesRequested = static_cast<uint32_t>(std::min<size_t>(state.Capture->Frames.size(), UINT32_MAX));
			state.CaptureStatus.FramesRecorded = state.CaptureStatus.FramesRequested;
		}
	}

	ProfileCapture Profiler::SnapshotHistory()
	{
		ProfilerState& state = State();
		CheckMainThread("SnapshotHistory");
		ProfileCapture capture;
		StampCapture(capture);
		capture.Frames.reserve(state.Ring.Count);
		for (size_t index = 0; index < state.Ring.Count; index++)
			capture.Frames.push_back(state.Ring.GetFrame(index));
		{
			std::lock_guard lock(state.RegistryMutex);
			const uint32_t count = state.Scopes.GetCount();
			capture.Scopes.reserve(count);
			for (uint32_t scope = 0; scope < count; scope++)
				capture.Scopes.push_back(state.Scopes.Find(scope)->Info);
			capture.Threads = state.ThreadNames;
			capture.CounterInfos = state.CounterInfos;
			capture.Gpu = state.Gpu;
		}
		for (const ProfileFrame& frame : capture.Frames)
		{
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
				{
					if (sample.Context == 0 || capture.ContextNames.contains(sample.Context))
						continue;
					if (const auto it = state.ContextNames.find(sample.Context); it != state.ContextNames.end())
						capture.ContextNames.emplace(sample.Context, it->second);
				}
			}
		}
		return capture;
	}

	void Profiler::FinishCaptureWithoutGpu()
	{
		ProfilerState& state = State();
		CheckMainThread("FinishCaptureWithoutGpu");
		if (state.CaptureStatus.State != ProfileCaptureState::Finishing)
			return;
		for (ProfileFrame& frame : state.CaptureFrames.Frames)
		{
			if (frame.GpuState == ProfileGpuState::Pending)
				frame.GpuState = ProfileGpuState::Unavailable;
		}
		CompleteCapture(state);
	}

	std::optional<double> Profiler::GetLastCpuFrameTime()
	{
		return State().LastCpuFrameTime;
	}

	std::optional<double> Profiler::GetLastGpuFrameTime()
	{
		return State().LastGpuFrameTime;
	}

	// --- GPU ---------------------------------------------------------------------------------------------

	void Profiler::SetGpuInfo(const ProfileGpuInfo& info)
	{
		ProfilerState& state = State();
		std::lock_guard lock(state.RegistryMutex);
		state.Gpu = info;
	}

	ProfileGpuInfo Profiler::GetGpuInfo()
	{
		ProfilerState& state = State();
		std::lock_guard lock(state.RegistryMutex);
		return state.Gpu;
	}

	void Profiler::NoteGpuWork(uint64_t frameIndex)
	{
		ProfilerState& state = State();
		for (ApiFrame& frame : state.OpenFrames)
		{
			if (frame.Index == frameIndex)
				frame.GpuWork = true;
		}
	}

	void Profiler::DeliverGpuResults(uint64_t frameIndex, std::span<const ProfileGpuSample> samples, ProfileGpuState gpuState)
	{
		ProfilerState& state = State();
		CheckMainThread("DeliverGpuResults");
		bool found = false;
		if (ProfileFrame* frame = FindPublishedFrame(state, frameIndex))
		{
			ApplyGpuResults(*frame, samples, gpuState);
			found = true;
		}
		for (ProfileFrame& frame : state.CaptureFrames.Frames)
		{
			if (frame.Index == frameIndex)
			{
				ApplyGpuResults(frame, samples, gpuState);
				found = true;
			}
		}
		if (!found && IsFrameOpen(frameIndex))
			state.EarlyGpuResults[frameIndex] = { std::vector<ProfileGpuSample>(samples.begin(), samples.end()), gpuState };
		if (gpuState == ProfileGpuState::Complete && frameIndex >= state.LastGpuFrameIndex)
		{
			int64_t total = 0;
			for (const ProfileGpuSample& sample : samples)
			{
				if (sample.Depth == 0)
					total += sample.Duration;
			}
			state.LastGpuFrameIndex = frameIndex;
			state.LastGpuFrameTime = ProfileToMilliseconds(total);
		}
		UpdateCapture(state);
	}

	// --- Counters ----------------------------------------------------------------------------------------

	ProfileCounterId Profiler::RegisterCounter(std::string_view name, ProfileCounterUnit unit, ProfileCategory category)
	{
		ProfilerState& state = State();
		std::lock_guard lock(state.RegistryMutex);
		if (const auto it = state.CounterIds.find(std::string(name)); it != state.CounterIds.end())
			return it->second;
		const ProfileCounterId id = static_cast<ProfileCounterId>(state.CounterInfos.size());
		state.CounterInfos.push_back(ProfileCounterInfo{ std::string(name), unit, category });
		state.CounterIds.emplace(std::string(name), id);
		return id;
	}

	std::vector<ProfileCounterInfo> Profiler::GetCounterInfos()
	{
		ProfilerState& state = State();
		std::lock_guard lock(state.RegistryMutex);
		return state.CounterInfos;
	}

	void Profiler::SetCounter(ProfileCounterId counter, double value)
	{
		ProfilerState& state = State();
		if (counter >= state.CurrentCounters.size())
		{
			std::lock_guard lock(state.RegistryMutex);
			if (counter >= state.CounterInfos.size())
				return;
			state.CurrentCounters.resize(state.CounterInfos.size(), ProfileCounterNotSet);
		}
		state.CurrentCounters[counter] = value;
	}

	void Profiler::SetCounterCollector(std::function<void()> collector)
	{
		State().CounterCollector = std::move(collector);
	}

	std::function<void()> Profiler::GetCounterCollector()
	{
		return State().CounterCollector;
	}

	// --- Contexts ----------------------------------------------------------------------------------------

	void Profiler::SetContextNamer(std::function<std::string(uint64_t context)> namer)
	{
		State().ContextNamer = std::move(namer);
	}

	std::function<std::string(uint64_t context)> Profiler::GetContextNamer()
	{
		return State().ContextNamer;
	}

	std::string Profiler::GetContextName(uint64_t context)
	{
		return LiveContextName(context);
	}

	// --- User samples ------------------------------------------------------------------------------------

	ProfileUserSampleResult Profiler::BeginUserSample(ProfileScopeId scope)
	{
		ProfilerState& state = State();
		if (state.UserSamples.size() >= MaxUserSampleDepth)
			return ProfileUserSampleResult::TooDeep;
		state.UserSamples.push_back(UserSample{ scope, IsEnabled() && BeginScope(scope) });
		return ProfileUserSampleResult::Ok;
	}

	ProfileUserSampleResult Profiler::EndUserSample(std::optional<ProfileScopeId> expected)
	{
		ProfilerState& state = State();
		if (state.UserSamples.size() <= state.UserFloor)
			return ProfileUserSampleResult::NotOpen;
		const UserSample sample = state.UserSamples.back();
		if (expected && *expected != sample.Scope)
			return ProfileUserSampleResult::NameMismatch;
		state.UserSamples.pop_back();
		if (sample.Recorded)
			EndScope(sample.Scope);
		return ProfileUserSampleResult::Ok;
	}

	uint32_t Profiler::GetUserSampleDepth()
	{
		return static_cast<uint32_t>(State().UserSamples.size());
	}

	uint32_t Profiler::CloseUserSamples(uint32_t depth, ProfileScopeId* firstUnclosed)
	{
		ProfilerState& state = State();
		uint32_t closed = 0;
		// Never below the current callback's samples: those of the code that called it stay open.
		depth = std::max(depth, state.UserFloor);
		while (state.UserSamples.size() > depth)
		{
			const UserSample sample = state.UserSamples.back();
			state.UserSamples.pop_back();
			if (sample.Recorded)
				EndScope(sample.Scope);
			if (firstUnclosed)
				*firstUnclosed = sample.Scope;
			closed++;
		}
		return closed;
	}

	std::optional<ProfileScopeId> Profiler::GetInnermostUserSample()
	{
		const ProfilerState& state = State();
		if (state.UserSamples.empty())
			return std::nullopt;
		return state.UserSamples.back().Scope;
	}

	uint32_t Profiler::EnterUserSampleFrame()
	{
		ProfilerState& state = State();
		const uint32_t previous = state.UserFloor;
		state.UserFloor = static_cast<uint32_t>(state.UserSamples.size());
		return previous;
	}

	uint32_t Profiler::LeaveUserSampleFrame(uint32_t previousFloor, ProfileScopeId* firstUnclosed)
	{
		ProfilerState& state = State();
		const uint32_t closed = CloseUserSamples(state.UserFloor, firstUnclosed);
		state.UserFloor = std::min(previousFloor, static_cast<uint32_t>(state.UserSamples.size()));
		return closed;
	}

	// --- Tests -------------------------------------------------------------------------------------------

	void Profiler::SetClock(Clock clock)
	{
		State().Clock.store(clock, std::memory_order_relaxed);
	}

	int64_t Profiler::Now()
	{
		if (const Clock clock = State().Clock.load(std::memory_order_relaxed))
			return clock();
		return static_cast<int64_t>(Platform::GetTimeNanoseconds());
	}

	void Profiler::Reset()
	{
		ProfilerState& state = State();
		s_Enabled.store(false, std::memory_order_relaxed);
		s_EditorDetail.store(false, std::memory_order_relaxed);
		state.CaptureEnabledProfiler = false;
		Clear();
		DiscardAllRecords(state);
		ResetCollector(state);
		state.OpenFrames.clear();
		state.UserSamples.clear();
		state.UserFloor = 0;
		state.ReportedUnclosed.clear();
		state.DroppedTotal = 0;
		SetHistorySize(DefaultHistorySize);
	}

	uint64_t Profiler::GetDroppedScopeCount()
	{
		return State().DroppedTotal;
	}

}
