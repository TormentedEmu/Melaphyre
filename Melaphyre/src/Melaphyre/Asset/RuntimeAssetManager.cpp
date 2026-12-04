#include "mppch.h"
#include "RuntimeAssetManager.h"

#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	RuntimeAssetManager::RuntimeAssetManager(std::filesystem::path gameDirectory, AssetRegistry registry)
		: AssetManagerBase(std::move(gameDirectory), std::nullopt)
	{
		m_Registry = std::move(registry);
	}

	Result<Ref<RuntimeAssetManager>> RuntimeAssetManager::Open(const std::filesystem::path& gameDirectory)
	{
		MP_PROFILE_FUNCTION();

		std::vector<std::string> warnings;
		Result<AssetRegistry> registry = AssetRegistry::LoadFromFile(gameDirectory / RegistryFileName, &warnings);
		if (registry.IsError())
			return Error(registry.GetError());
		for (const std::string& warning : warnings)
			MP_CORE_WARN("{}: {}", RegistryFileName, warning);

		MP_CORE_INFO("Opened the asset registry of '{}' ({} source files)", FileSystem::ToUTF8(gameDirectory), registry->GetRecordCount());
		return CreateRef<RuntimeAssetManager>(gameDirectory, std::move(*registry));
	}

}
