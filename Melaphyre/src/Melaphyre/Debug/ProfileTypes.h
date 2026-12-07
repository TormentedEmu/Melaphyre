#pragma once

#include "Melaphyre/Core/Base.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// The data the profiler records (Docs/Design/Profiler.md §3): frames of per-thread scope trees, GPU pass
// timings and counters, and the tables that name what the frames refer to by index.

namespace Melaphyre {

	// What a scope measures. The frame-time graphs stack self time by category; every category has a
	// colour in the editor's Profiler panel.
	enum class ProfileCategory : uint8_t
	{
		Other = 0,
		Input,
		Scripts,
		Plugins,
		Physics,
		Animation,
		Audio,
		Navigation,
		Particles,
		UI,
		Networking,
		Assets,
		Rendering,
		Shadows,
		PostProcessing,
		Editor,
		// Time the main thread spends blocked (waiting for the GPU, presenting, the frame limiter): what
		// tells a GPU-bound frame from a CPU-bound one.
		Wait,
		Count
	};

	inline constexpr size_t ProfileCategoryCount = static_cast<size_t>(ProfileCategory::Count);

	std::string_view ProfileCategoryName(ProfileCategory category);
	std::optional<ProfileCategory> ProfileCategoryFromName(std::string_view name);

	// Where a scope comes from.
	enum class ProfileScopeKind : uint8_t
	{
		Code = 0,   // MP_PROFILE_* in engine code
		Script,     // a behaviour script's callback; Source is the script asset's path
		UserMarker, // Profiler.BeginSample in Lua or C#
		Gpu,        // a GPU pass
		Count
	};

	std::string_view ProfileScopeKindName(ProfileScopeKind kind);
	std::optional<ProfileScopeKind> ProfileScopeKindFromName(std::string_view name);

	using ProfileScopeId = uint32_t;
	using ProfileCounterId = uint32_t;

	// Scope 0 is the frame itself (the main thread's root scope).
	inline constexpr ProfileScopeId FrameScopeId = 0;
	// Stands in for a scope that could not be registered (and for the frame scope passed to BeginScope: only
	// BeginFrame records frames).
	inline constexpr ProfileScopeId UnknownScopeId = 1;

	struct ProfileScopeInfo
	{
		std::string Name;
		ProfileCategory Category = ProfileCategory::Other;
		ProfileScopeKind Kind = ProfileScopeKind::Code;
		// Script scopes: the script asset's path ("Assets/Scripts/Player.lua"); empty otherwise.
		std::string Source;

		bool operator==(const ProfileScopeInfo&) const = default;
	};

	enum class ProfileCounterUnit : uint8_t
	{
		Count = 0,
		Bytes,
		Milliseconds
	};

	std::string_view ProfileCounterUnitName(ProfileCounterUnit unit);
	std::optional<ProfileCounterUnit> ProfileCounterUnitFromName(std::string_view name);

	struct ProfileCounterInfo
	{
		std::string Name;
		ProfileCounterUnit Unit = ProfileCounterUnit::Count;
		ProfileCategory Category = ProfileCategory::Other;

		bool operator==(const ProfileCounterInfo&) const = default;
	};

	// Sample flags.
	namespace ProfileSampleFlags {

		inline constexpr uint16_t None = 0;
		// Started in an earlier frame (a worker thread's scope that spans frames): Begin is where this
		// frame's part starts.
		inline constexpr uint16_t Continued = 1u << 0;
		// Still open when the frame ended: End is where this frame's part ends.
		inline constexpr uint16_t Open = 1u << 1;

	}

	// One scope instance. A lane's samples are in pre-order (a parent before its children), and Depth
	// gives the nesting (roots at 0). Times are nanoseconds of the profiler's clock.
	struct ProfileSample
	{
		int64_t Begin = 0;
		int64_t End = 0;
		// What the scope ran for: the entity's UUID for script callbacks, else 0.
		uint64_t Context = 0;
		ProfileScopeId Scope = 0;
		uint16_t Depth = 0;
		uint16_t Flags = ProfileSampleFlags::None;

		int64_t GetDuration() const { return End - Begin; }
		bool operator==(const ProfileSample&) const = default;
	};

	// The samples one thread recorded during a frame.
	struct ProfileLane
	{
		uint32_t Thread = 0; // index into the thread table
		std::vector<ProfileSample> Samples;

		bool operator==(const ProfileLane&) const = default;
	};

	// A GPU pass. Samples are in pre-order with Depth like CPU samples; the GPU reports durations only.
	struct ProfileGpuSample
	{
		int64_t Duration = 0; // nanoseconds
		ProfileScopeId Scope = 0;
		uint16_t Depth = 0;

		bool operator==(const ProfileGpuSample&) const = default;
	};

	enum class ProfileGpuState : uint8_t
	{
		None = 0,   // the frame recorded no GPU work (headless, nothing rendered)
		Pending,    // queries in flight: the results come a few frames later
		Complete,   // every pass of the frame has its time
		Unavailable // the GPU cannot time passes, or the results were lost (device lost, cancelled)
	};

	std::string_view ProfileGpuStateName(ProfileGpuState state);
	std::optional<ProfileGpuState> ProfileGpuStateFromName(std::string_view name);

	// Frame flags.
	namespace ProfileFrameFlags {

		inline constexpr uint32_t None = 0;
		// Ran inside another frame: a frame the editor pumped while the game was paused at a breakpoint, or
		// a play frame profiler.capture stepped inside a command.
		inline constexpr uint32_t Nested = 1u << 0;
		// Some scopes were not recorded: a thread's buffer was full or scopes nested too deeply.
		inline constexpr uint32_t Truncated = 1u << 1;
		// Ran a frame of the game (the runtime; the editor's Play mode).
		inline constexpr uint32_t Game = 1u << 2;

	}

	struct ProfileFrame
	{
		uint64_t Index = 0;
		// The frame's own scope on the main thread.
		int64_t Begin = 0;
		int64_t End = 0;
		uint32_t Flags = ProfileFrameFlags::None;
		uint32_t DroppedScopes = 0;
		// Main thread first, then the others by thread index.
		std::vector<ProfileLane> Lanes;
		ProfileGpuState GpuState = ProfileGpuState::None;
		std::vector<ProfileGpuSample> Gpu;
		// By counter id; NaN where the frame did not set a counter.
		std::vector<double> Counters;

		int64_t GetDuration() const { return End - Begin; }
		const ProfileLane* GetMainLane() const { return Lanes.empty() ? nullptr : &Lanes.front(); }
		// The sum of the GPU's top-level passes (nanoseconds), when the GPU state is Complete.
		std::optional<int64_t> GetGpuTime() const;
		// Empties the frame: the lanes go (with their samples); the GPU passes' and counters' vectors keep
		// their capacity. The profiler recycles lanes itself.
		void Clear();
	};

	// Whether the GPU can time passes, and why not.
	struct ProfileGpuInfo
	{
		bool Supported = false;
		std::string Device;
		// Why timings are not available ("no GPU device", "the GPU has no timestamp queries").
		std::string Reason;

		bool operator==(const ProfileGpuInfo&) const = default;
	};

	// Read access to a sequence of frames and the tables naming what they refer to: the live history, a
	// capture in progress, or a capture saved to a file. The analysis (ProfileAnalysis.h), the editor's
	// Profiler panel and the profiler.* commands read frames through it.
	class ProfileFrameSet
	{
	public:
		virtual ~ProfileFrameSet() = default;

		virtual size_t GetFrameCount() const = 0;
		// Oldest first.
		virtual const ProfileFrame& GetFrame(size_t index) const = 0;
		// Null for an unknown id.
		virtual const ProfileScopeInfo* FindScope(ProfileScopeId scope) const = 0;
		virtual std::string GetThreadName(uint32_t thread) const = 0;
		// The entity name recorded for a sample context; empty when unknown.
		virtual std::string GetContextName(uint64_t context) const = 0;
		virtual std::vector<ProfileCounterInfo> GetCounters() const = 0;
		virtual ProfileGpuInfo GetGpuInfo() const = 0;

		// The position of the frame with this index, if the set has it.
		std::optional<size_t> FindFrame(uint64_t frameIndex) const;
	};

	// A self-contained recording: frames plus the tables they refer to. What profiler captures produce,
	// what capture files hold (ProfileCaptureFile.h), and what the editor loads to look at later.
	class ProfileCapture final : public ProfileFrameSet
	{
	public:
		std::vector<ProfileScopeInfo> Scopes; // indexed by ProfileScopeId
		std::vector<std::string> Threads;     // indexed by ProfileLane::Thread
		std::vector<ProfileCounterInfo> CounterInfos;
		std::unordered_map<uint64_t, std::string> ContextNames;
		std::vector<ProfileFrame> Frames;
		ProfileGpuInfo Gpu;
		// Who recorded it: the application name and the engine's build identity.
		std::string Application;
		std::string BuildIdentity;

		size_t GetFrameCount() const override { return Frames.size(); }
		const ProfileFrame& GetFrame(size_t index) const override { return Frames[index]; }
		const ProfileScopeInfo* FindScope(ProfileScopeId scope) const override;
		std::string GetThreadName(uint32_t thread) const override;
		std::string GetContextName(uint64_t context) const override;
		std::vector<ProfileCounterInfo> GetCounters() const override { return CounterInfos; }
		ProfileGpuInfo GetGpuInfo() const override { return Gpu; }
	};

	// A frame time in milliseconds from profiler nanoseconds.
	inline double ProfileToMilliseconds(int64_t nanoseconds)
	{
		return static_cast<double>(nanoseconds) / 1.0e6;
	}

	// Counter values are NaN where a frame did not set the counter.
	inline constexpr double ProfileCounterNotSet = std::numeric_limits<double>::quiet_NaN();

	inline bool IsProfileCounterSet(double value)
	{
		return !std::isnan(value);
	}

}
