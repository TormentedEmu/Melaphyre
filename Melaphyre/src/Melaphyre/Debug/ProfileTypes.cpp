#include "mppch.h"
#include "ProfileTypes.h"

namespace Melaphyre {

	namespace {

		constexpr std::array<std::string_view, ProfileCategoryCount> CategoryNames = {
			"Other", "Input", "Scripts", "Plugins", "Physics", "Animation", "Audio", "Navigation", "Particles",
			"UI", "Networking", "Assets", "Rendering", "Shadows", "PostProcessing", "Editor", "Wait"
		};

		constexpr std::array<std::string_view, static_cast<size_t>(ProfileScopeKind::Count)> KindNames = { "Code", "Script", "UserMarker", "Gpu" };

		constexpr std::array<std::string_view, 3> UnitNames = { "Count", "Bytes", "Milliseconds" };

		constexpr std::array<std::string_view, 4> GpuStateNames = { "None", "Pending", "Complete", "Unavailable" };

		template<typename Enum, size_t N>
		std::optional<Enum> FindName(const std::array<std::string_view, N>& names, std::string_view name)
		{
			for (size_t index = 0; index < names.size(); index++)
			{
				if (names[index] == name)
					return static_cast<Enum>(index);
			}
			return std::nullopt;
		}

		template<size_t N>
		std::string_view NameAt(const std::array<std::string_view, N>& names, size_t index)
		{
			return index < names.size() ? names[index] : std::string_view("Unknown");
		}

	}

	std::string_view ProfileCategoryName(ProfileCategory category)
	{
		return NameAt(CategoryNames, static_cast<size_t>(category));
	}

	std::optional<ProfileCategory> ProfileCategoryFromName(std::string_view name)
	{
		return FindName<ProfileCategory>(CategoryNames, name);
	}

	std::string_view ProfileScopeKindName(ProfileScopeKind kind)
	{
		return NameAt(KindNames, static_cast<size_t>(kind));
	}

	std::optional<ProfileScopeKind> ProfileScopeKindFromName(std::string_view name)
	{
		return FindName<ProfileScopeKind>(KindNames, name);
	}

	std::string_view ProfileCounterUnitName(ProfileCounterUnit unit)
	{
		return NameAt(UnitNames, static_cast<size_t>(unit));
	}

	std::optional<ProfileCounterUnit> ProfileCounterUnitFromName(std::string_view name)
	{
		return FindName<ProfileCounterUnit>(UnitNames, name);
	}

	std::string_view ProfileGpuStateName(ProfileGpuState state)
	{
		return NameAt(GpuStateNames, static_cast<size_t>(state));
	}

	std::optional<ProfileGpuState> ProfileGpuStateFromName(std::string_view name)
	{
		return FindName<ProfileGpuState>(GpuStateNames, name);
	}

	std::optional<int64_t> ProfileFrame::GetGpuTime() const
	{
		if (GpuState != ProfileGpuState::Complete)
			return std::nullopt;
		int64_t total = 0;
		for (const ProfileGpuSample& sample : Gpu)
		{
			if (sample.Depth == 0)
				total += sample.Duration;
		}
		return total;
	}

	void ProfileFrame::Clear()
	{
		Index = 0;
		Begin = 0;
		End = 0;
		Flags = ProfileFrameFlags::None;
		DroppedScopes = 0;
		for (ProfileLane& lane : Lanes)
			lane.Samples.clear();
		Lanes.clear();
		GpuState = ProfileGpuState::None;
		Gpu.clear();
		Counters.clear();
	}

	std::optional<size_t> ProfileFrameSet::FindFrame(uint64_t frameIndex) const
	{
		// Frames are in recording order, which is index order except around nested frames: search back
		// from the newest, where lookups land.
		for (size_t position = GetFrameCount(); position > 0; position--)
		{
			if (GetFrame(position - 1).Index == frameIndex)
				return position - 1;
		}
		return std::nullopt;
	}

	const ProfileScopeInfo* ProfileCapture::FindScope(ProfileScopeId scope) const
	{
		return scope < Scopes.size() ? &Scopes[scope] : nullptr;
	}

	std::string ProfileCapture::GetThreadName(uint32_t thread) const
	{
		return thread < Threads.size() ? Threads[thread] : fmt::format("Thread {}", thread);
	}

	std::string ProfileCapture::GetContextName(uint64_t context) const
	{
		const auto it = ContextNames.find(context);
		return it != ContextNames.end() ? it->second : std::string();
	}

}
