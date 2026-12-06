#include "mppch.h"
#include "RuntimeAssetManager.h"

#include "Melaphyre/Asset/Cache/ImportArtifact.h"
#include "Melaphyre/Asset/Cache/ImportPipeline.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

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

	Ref<Asset> RuntimeAssetManager::LoadCookedAsset(AssetHandle handle, const AssetImporter& importer, ImportContext& context, AssetType type)
	{
		MP_PROFILE_FUNCTION();

		if (!ImportPipeline::IsCacheable(importer, type))
			return nullptr;
		const std::filesystem::path file = m_ProjectDirectory / CookedFolderName / fmt::format("{:016x}.mpa", static_cast<uint64_t>(handle));
		if (!VirtualFileSystem::Exists(file))
			return nullptr;
		Result<ScopedBuffer> bytes = VirtualFileSystem::ReadBinary(file);
		if (bytes.IsError())
		{
			MP_CORE_WARN("The cooked data of '{}' cannot be read ({}); importing its source", context.AssetPath, bytes.GetError());
			return nullptr;
		}
		// The export and the game have the same build: the artifact must name this asset, importer and
		// settings exactly (the source's hash is not checked: the source may not be shipped).
		const std::string identity = ImportPipeline::BuildKeyIdentity(importer, context, type);
		ArtifactDecodeResult decoded = ImportArtifactFormat::Decode(bytes->GetSpan(), type, [&](std::string_view key) { return key.starts_with(identity); });
		if (decoded.Status != ArtifactDecodeStatus::Ok)
		{
			MP_CORE_WARN("The cooked data of '{}' is {} ({}); importing its source", context.AssetPath, decoded.Status == ArtifactDecodeStatus::Mismatch ? "stale" : "damaged", decoded.Error);
			return nullptr;
		}
		context.Messages.insert(context.Messages.end(), decoded.Artifact.Messages.begin(), decoded.Artifact.Messages.end());
		return decoded.Artifact.Object;
	}

}
