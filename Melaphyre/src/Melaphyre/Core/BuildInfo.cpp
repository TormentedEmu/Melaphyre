#include "mppch.h"
#include "BuildInfo.h"

#include "Melaphyre/Core/BuildIdentity.h" // generated at build time (cmake/GenerateBuildInfo.cmake)
#include "Melaphyre/Core/Version.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view GetConfigurationName()
		{
#if defined(MP_DIST)
			return "Dist";
#elif defined(MP_RELEASE)
			return "Release";
#else
			return "Debug";
#endif
		}

	}

	const BuildInfo& GetBuildInfo()
	{
		static const BuildInfo s_BuildInfo = {
			.Version = VersionString,
			.Commit = BuildIdentity::Commit,
			.Dirty = BuildIdentity::Dirty,
			.ChangesDigest = BuildIdentity::ChangesDigest,
			.Identity = BuildIdentity::Identity,
			.Configuration = GetConfigurationName(),
		};
		return s_BuildInfo;
	}

}
