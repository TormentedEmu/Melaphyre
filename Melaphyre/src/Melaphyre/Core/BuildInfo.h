#pragma once

#include <string_view>

namespace Melaphyre {

	// What this engine build was made from (Docs/Architecture.md §3, "Build identity"). Captured on
	// every build by cmake/GenerateBuildInfo.cmake, so the editor and the runtime built from the same
	// sources report the same Identity and an older build does not.
	struct BuildInfo
	{
		std::string_view Version;       // the engine version, "0.1.0"
		// A git commit with these sources (40 hex digits); empty when unknown (no git at build time). Later
		// commits that leave the engine's sources alone may have been built from since.
		std::string_view Commit;
		bool Dirty = false;             // the engine's sources differed from Commit
		std::string_view ChangesDigest; // with Dirty: 12 hex digits of a SHA-256 of those changes
		// "0.1.0+0cd08af1b2c3" (12 hex digits of a SHA-256 of the engine's sources in Commit),
		// "0.1.0+0cd08af1b2c3.dirty.4f2a9c1e0b7d", or "0.1.0+unknown" without a commit (builds without git
		// cannot be told apart).
		std::string_view Identity;
		std::string_view Configuration; // "Debug", "Release" or "Dist": not part of the identity

		bool HasRevision() const { return !Commit.empty(); }
	};

	const BuildInfo& GetBuildInfo();

}
