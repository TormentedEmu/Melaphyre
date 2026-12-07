#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Debug/ProfileTypes.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The engine's profiler (Docs/Design/Profiler.md): hierarchical CPU scopes per thread, GPU pass timings
// and counters, recorded per frame into a ring of recent frames and into explicit captures. It is
// compiled into every configuration and switched on at run time; while it is off an MP_PROFILE_* scope
// costs one relaxed atomic load (its scope id is registered the first time it runs while recording, in a
// constant-initialized site: no static guard).
//
//   void PhysicsScene::Step(float deltaTime)
//   {
//       MP_PROFILE_FUNCTION();                  // "PhysicsScene::Step", category from the file (Physics)
//       { MP_PROFILE_SCOPE("Broad Phase"); ... }
//   }
//
// Threads: scopes may begin and end on any thread; each thread writes into its own buffer without
// locks or allocation (after its first scope). Frames, control, captures and the readers run on the
// main thread (the one that calls BeginFrame).

namespace Melaphyre {

	class ProfileFrameSet;

	enum class ProfileCaptureState : uint8_t
	{
		None = 0,  // no capture was started since the last Clear()
		Capturing, // recording its frames
		Finishing, // every frame is recorded; waiting for their GPU timings
		Complete   // GetCapture() has it
	};

	std::string_view ProfileCaptureStateName(ProfileCaptureState state);

	struct ProfileCaptureStatus
	{
		ProfileCaptureState State = ProfileCaptureState::None;
		uint32_t FramesRequested = 0;
		uint32_t FramesRecorded = 0;
	};

	// What a script or plugin marker call did (Profiler.BeginSample / EndSample in Lua and C#).
	enum class ProfileUserSampleResult : uint8_t
	{
		Ok = 0,
		NotOpen,      // EndSample without an open sample (in this callback)
		NameMismatch, // EndSample(name) while another sample is the innermost open one
		TooDeep       // more than MaxUserSampleDepth open samples
	};

	class Profiler
	{
	public:
		// Frames kept in the history ring by default, and the limits of SetHistorySize and captures.
		static constexpr uint32_t DefaultHistorySize = 300;
		static constexpr uint32_t MinHistorySize = 2;
		static constexpr uint32_t MaxHistorySize = 10000;
		static constexpr uint32_t MaxCaptureFrames = 100000;
		// Scopes nest at most this deep per thread (deeper ones are dropped and counted).
		static constexpr uint32_t MaxDepth = 255;
		static constexpr uint32_t MaxUserSampleDepth = 64;
		// Records per thread buffer (a record is one scope begin or end).
		static constexpr uint32_t MainThreadBufferRecords = 1u << 17;
		static constexpr uint32_t WorkerThreadBufferRecords = 1u << 14;

		// --- Recording (any thread) ----------------------------------------------------------------------
		static bool IsEnabled() { return s_Enabled.load(std::memory_order_relaxed); }
		// Scopes in editor code (category Editor) nested inside another Editor scope are recorded only with
		// editor detail on; otherwise the editor's work shows as a few collapsed scopes around the game's.
		static bool IsEditorDetail() { return s_EditorDetail.load(std::memory_order_relaxed); }

		// Interns a scope: the same (name, category, kind, source) always gives the same id. Thread-safe;
		// call it once per site (the macros keep the id in a function-local static).
		static ProfileScopeId RegisterScope(std::string_view name, ProfileCategory category, ProfileScopeKind kind = ProfileScopeKind::Code, std::string_view source = {});
		// MP_PROFILE_FUNCTION: the scope of a function named from its signature ("SceneRenderer::Render"),
		// with the category of the source file's module.
		static ProfileScopeId RegisterFunctionScope(const char* signature, const char* function, const char* file);
		// MP_PROFILE_SCOPE: a named scope with the category of the source file's module.
		static ProfileScopeId RegisterFileScope(std::string_view name, const char* file);
		static ProfileScopeInfo GetScopeInfo(ProfileScopeId scope);
		static uint32_t GetScopeCount();

		// Records the start of a scope on the calling thread; false when it was not recorded (the profiler
		// is off, the thread's buffer is full, scopes nest too deeply, the thread is exiting). Call EndScope
		// only after a recorded begin, on the same thread, in last-in first-out order (ProfileScope does).
		// FrameScopeId is recorded as UnknownScopeId: only BeginFrame records frames.
		static bool BeginScope(ProfileScopeId scope, uint64_t context = 0);
		static void EndScope(ProfileScopeId scope);
		// Names the calling thread's lane ("Physics Worker 2"). Any thread, any time.
		static void SetThreadName(std::string_view name);

		// --- Frames (main thread) ------------------------------------------------------------------------
		// A frame is the main thread's root scope. Frames nest: a frame begun inside another (a play frame
		// stepped inside a command; the editor's frames while the game is stopped in the Lua debugger,
		// Application::RunNestedFrame) is recorded as a frame of its own, flagged Nested; the outer one
		// continues around it.
		static void BeginFrame();
		static void EndFrame();
		// Marks the innermost open frame as one that ran the game.
		static void MarkGameFrame();
		// The index of the innermost open recorded frame (frame indices start at 1), 0 when none is open.
		static uint64_t GetCurrentFrameIndex();
		// Whether a frame with this index is still being recorded.
		static bool IsFrameOpen(uint64_t frameIndex);

		// --- Control (main thread) -----------------------------------------------------------------------
		static void SetEnabled(bool enabled);
		static void SetEditorDetail(bool detail);
		// Resizes the history ring (MinHistorySize..MaxHistorySize); the most recent frames are kept.
		static void SetHistorySize(uint32_t frames);
		static uint32_t GetHistorySize();
		// Drops the history, the capture (in progress or complete) and the counters' last values.
		static void Clear();

		// The most recent frames, oldest first (valid until the next EndFrame, Clear, SetHistorySize or
		// Reset).
		static const ProfileFrameSet& GetHistory();
		// Records the next `frames` frames (1..MaxCaptureFrames) into a capture, turning the profiler on for
		// as long as it takes when it is off. Replaces an earlier capture.
		static void StartCapture(uint32_t frames);
		static void CancelCapture();
		// Ends a running capture now with the frames it has (the game stopped before it was full).
		static void EndCapture();
		static ProfileCaptureStatus GetCaptureStatus();
		// The frames recorded so far by the running capture (empty when none runs).
		static const ProfileFrameSet& GetCaptureInProgress();
		// The complete capture, or the one set with SetCapture (a loaded file); null when there is none.
		static Ref<const ProfileCapture> GetCapture();
		static void SetCapture(Ref<const ProfileCapture> capture);
		// Copies the history into a self-contained capture (to save it or look at it later).
		static ProfileCapture SnapshotHistory();
		// Ends a capture that waits for GPU timings now: their frames' GPU state becomes Unavailable.
		static void FinishCaptureWithoutGpu();

		// The CPU time of the last recorded frame (its main thread scope) and the GPU time of the last
		// frame whose GPU passes were all timed, in milliseconds; nullopt when there is none.
		static std::optional<double> GetLastCpuFrameTime();
		static std::optional<double> GetLastGpuFrameTime();

		// --- GPU timings (main thread; the renderer's GpuProfiler) ---------------------------------------
		static void SetGpuInfo(const ProfileGpuInfo& info);
		static ProfileGpuInfo GetGpuInfo();
		// The frame `frameIndex` issued GPU timer queries: it is published with GPU state Pending.
		static void NoteGpuWork(uint64_t frameIndex);
		// The GPU passes of a frame (pre-order), with state Complete or Unavailable. Frames no longer in the
		// history or the capture are ignored.
		static void DeliverGpuResults(uint64_t frameIndex, std::span<const ProfileGpuSample> samples, ProfileGpuState state);

		// --- Counters (main thread) ----------------------------------------------------------------------
		// Interns a counter by name (the unit and category of the first registration stay).
		static ProfileCounterId RegisterCounter(std::string_view name, ProfileCounterUnit unit, ProfileCategory category);
		static std::vector<ProfileCounterInfo> GetCounterInfos();
		// The counter's value for the frame being recorded.
		static void SetCounter(ProfileCounterId counter, double value);
		// Called at the end of each recorded frame, before the frame is published, to set counters (the
		// engine reads renderer, scene, physics, audio and Lua statistics; Engine/EngineProfiling.h).
		static void SetCounterCollector(std::function<void()> collector);
		static std::function<void()> GetCounterCollector();

		// --- Names of sample contexts (main thread) ------------------------------------------------------
		// Resolves the entity UUIDs of script samples to names when a frame is published (the scene the
		// scripts run in may be gone by the time anyone reads the capture).
		static void SetContextNamer(std::function<std::string(uint64_t context)> namer);
		static std::function<std::string(uint64_t context)> GetContextNamer();
		static std::string GetContextName(uint64_t context);

		// --- Script and plugin markers (main thread) -----------------------------------------------------
		// Profiler.BeginSample / EndSample. Pairing is checked whether or not the profiler records.
		static ProfileUserSampleResult BeginUserSample(ProfileScopeId scope);
		// `expected`: the sample the caller means to end (a name given to EndSample); nullopt ends the
		// innermost one.
		static ProfileUserSampleResult EndUserSample(std::optional<ProfileScopeId> expected = std::nullopt);
		static uint32_t GetUserSampleDepth();
		// Ends every sample above `depth` (a script callback returned without ending them), never one begun
		// before the current callback, and returns how many; `firstUnclosed` receives the outermost one ended.
		static uint32_t CloseUserSamples(uint32_t depth, ProfileScopeId* firstUnclosed = nullptr);
		// The innermost open user sample's scope.
		static std::optional<ProfileScopeId> GetInnermostUserSample();
		// Around a script or plugin callback (ProfileUserSampleFrame): EndUserSample cannot end samples begun
		// before Enter; Leave ends the ones begun since and returns how many.
		static uint32_t EnterUserSampleFrame();
		static uint32_t LeaveUserSampleFrame(uint32_t previousFloor, ProfileScopeId* firstUnclosed = nullptr);

		// --- Tests ---------------------------------------------------------------------------------------
		// The clock in nanoseconds (null: Platform::GetTimeNanoseconds). Tests inject one to get exact
		// times; set it while the profiler is off.
		using Clock = int64_t (*)();
		static void SetClock(Clock clock);
		static int64_t Now();
		// Turns the profiler off and drops every frame, capture, buffer, counter value, user sample and
		// GPU state; the scope and counter tables stay (ids held in statics must remain valid).
		static void Reset();
		// Records dropped since the last Reset (full buffers, too-deep scopes), over every thread.
		static uint64_t GetDroppedScopeCount();
	private:
		// BeginScope and EndScope without the frame scope's stand-in: BeginFrame and EndFrame record frames.
		static bool BeginRecord(ProfileScopeId scope, uint64_t context);
		static void EndRecord(ProfileScopeId scope);

		static inline std::atomic<bool> s_Enabled = false;
		static inline std::atomic<bool> s_EditorDetail = false;
	};

	// The scope id of one MP_PROFILE_* site, registered the first time the site runs while the profiler
	// records. Constant-initialized (a function-local static of it has no guard), so a site costs nothing
	// but the profiler's switch while it is off. Two threads registering at once get the same id.
	class ProfileScopeSite
	{
	public:
		// What a site registers (strings with static storage: literals, __FILE__, __func__).
		struct Function
		{
			const char* Signature;
			const char* Name;
			const char* File;
			ProfileScopeId Register() const { return Profiler::RegisterFunctionScope(Signature, Name, File); }
		};
		struct Named
		{
			const char* Name;
			const char* File;
			ProfileScopeId Register() const { return Profiler::RegisterFileScope(Name, File); }
		};
		struct Categorized
		{
			const char* Name;
			ProfileCategory Category;
			ProfileScopeId Register() const { return Profiler::RegisterScope(Name, Category); }
		};

		constexpr ProfileScopeSite() = default;

		template<typename Registration>
		ProfileScopeId Resolve(const Registration& registration)
		{
			ProfileScopeId id = m_Id.load(std::memory_order_acquire);
			if (id == Unregistered)
			{
				id = registration.Register();
				m_Id.store(id, std::memory_order_release);
			}
			return id;
		}
	private:
		static constexpr ProfileScopeId Unregistered = UINT32_MAX;
		std::atomic<ProfileScopeId> m_Id = Unregistered;
	};

	// Records a scope for its lifetime (MP_PROFILE_SCOPE).
	class ProfileScope
	{
	public:
		explicit ProfileScope(ProfileScopeId scope, uint64_t context = 0)
			: m_Scope(scope)
		{
			if (Profiler::IsEnabled())
				m_Recorded = Profiler::BeginScope(scope, context);
		}

		// An MP_PROFILE_* site: registers its scope on first use while recording.
		template<typename Registration>
		ProfileScope(ProfileScopeSite& site, const Registration& registration)
		{
			if (!Profiler::IsEnabled())
				return;
			m_Scope = site.Resolve(registration);
			m_Recorded = Profiler::BeginScope(m_Scope, 0);
		}

		~ProfileScope()
		{
			if (m_Recorded)
				Profiler::EndScope(m_Scope);
		}

		ProfileScope(const ProfileScope&) = delete;
		ProfileScope& operator=(const ProfileScope&) = delete;
	private:
		ProfileScopeId m_Scope = UnknownScopeId;
		bool m_Recorded = false;
	};

	// The extent of one script or plugin callback for Profiler.BeginSample / EndSample: samples must end in
	// the callback that began them. Leave() ends the ones left open and says how many (to report them);
	// the destructor does the same silently when Leave() was not called (an exception unwound the call).
	class ProfileUserSampleFrame
	{
	public:
		ProfileUserSampleFrame()
			: m_PreviousFloor(Profiler::EnterUserSampleFrame())
		{
		}

		~ProfileUserSampleFrame()
		{
			if (!m_Left)
				Profiler::LeaveUserSampleFrame(m_PreviousFloor);
		}

		ProfileUserSampleFrame(const ProfileUserSampleFrame&) = delete;
		ProfileUserSampleFrame& operator=(const ProfileUserSampleFrame&) = delete;

		uint32_t Leave(ProfileScopeId* firstUnclosed = nullptr)
		{
			m_Left = true;
			return Profiler::LeaveUserSampleFrame(m_PreviousFloor, firstUnclosed);
		}
	private:
		uint32_t m_PreviousFloor = 0;
		bool m_Left = false;
	};

	// A frame for its lifetime: BeginFrame and EndFrame.
	class ProfileFrameScope
	{
	public:
		ProfileFrameScope() { Profiler::BeginFrame(); }
		~ProfileFrameScope() { Profiler::EndFrame(); }

		ProfileFrameScope(const ProfileFrameScope&) = delete;
		ProfileFrameScope& operator=(const ProfileFrameScope&) = delete;
	};

	// Cleans a compiler's function signature into a scope name: "SceneRenderer::Render" for
	// "bool __cdecl Melaphyre::SceneRenderer::Render(Melaphyre::Scene &,...)". `function` is __func__.
	std::string ProfileFunctionName(std::string_view signature, std::string_view function);
	// The category of a source file's module ("Melaphyre/src/Melaphyre/Physics/..." → Physics).
	ProfileCategory ProfileCategoryFromFile(std::string_view file);

}

// clang-format off
#define MP_PROFILE_CONCAT_INNER(a, b) a##b
#define MP_PROFILE_CONCAT(a, b) MP_PROFILE_CONCAT_INNER(a, b)

#define MP_PROFILE_SITE(registration) \
	static constinit ::Melaphyre::ProfileScopeSite MP_PROFILE_CONCAT(mpProfileSite, __LINE__); \
	const ::Melaphyre::ProfileScope MP_PROFILE_CONCAT(mpProfileScope, __LINE__)(MP_PROFILE_CONCAT(mpProfileSite, __LINE__), registration)

// A scope named after the enclosing function, in the category of the file's module.
#define MP_PROFILE_FUNCTION() \
	MP_PROFILE_SITE((::Melaphyre::ProfileScopeSite::Function{ MP_FUNCTION_SIGNATURE, __func__, __FILE__ }))

// A named scope (a string literal) in the category of the file's module.
#define MP_PROFILE_SCOPE(name) \
	MP_PROFILE_SITE((::Melaphyre::ProfileScopeSite::Named{ name, __FILE__ }))

// A named scope with an explicit category (ProfileCategory::Wait, ...).
#define MP_PROFILE_SCOPE_CATEGORY(name, category) \
	MP_PROFILE_SITE((::Melaphyre::ProfileScopeSite::Categorized{ name, ::Melaphyre::ProfileCategory::category }))
// clang-format on
