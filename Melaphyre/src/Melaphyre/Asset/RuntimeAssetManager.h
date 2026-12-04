#pragma once

#include "Melaphyre/Asset/AssetManager.h"

#include <filesystem>
#include <string_view>

namespace Melaphyre {

	// The asset manager of exported games (Docs/Design/Assets.md §7.3): reads <game>/AssetRegistry.yaml
	// (written by EditorAssetManager::WriteRegistry at export), imports assets from the files next to
	// it, never reads .meta files, never writes and never watches files.
	class RuntimeAssetManager : public AssetManagerBase
	{
	public:
		static constexpr std::string_view RegistryFileName = "AssetRegistry.yaml";

		// `gameDirectory` holds AssetRegistry.yaml and the paths it lists. An empty directory and
		// registry make a manager with only built-in and memory assets.
		RuntimeAssetManager(std::filesystem::path gameDirectory, AssetRegistry registry);

		static Result<Ref<RuntimeAssetManager>> Open(const std::filesystem::path& gameDirectory);

		bool IsReadOnly() const override { return true; }
	};

}
