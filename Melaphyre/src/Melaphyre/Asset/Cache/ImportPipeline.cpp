#include "mppch.h"
#include "ImportPipeline.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		// The vendored libraries whose output importers store (part of every key: an upgrade invalidates
		// the artifacts it may change). Update with Melaphyre/vendor/README.md.
		constexpr std::string_view ImportLibraries = "stb 6b5799bae8a1, cgltf 1.15, ufbx 0.24.0, bc7enc_rdo b9438627eef7, meshoptimizer 1.3, MikkTSpace 3e895b49d05e";

		// The dependencies an artifact can record: every file read (or looked for) through the context,
		// with the hash of the bytes the import used, inside the project. nullopt when one is not.
		std::optional<std::vector<ArtifactDependency>> CollectDependencies(const ImportContext& context)
		{
			std::vector<ArtifactDependency> dependencies;
			for (const std::filesystem::path& path : context.Dependencies)
			{
				const auto record = std::find_if(context.FilesRead.begin(), context.FilesRead.end(), [&](const ImportFileRecord& file) { return file.Path == path.lexically_normal(); });
				if (record == context.FilesRead.end())
					return std::nullopt;
				std::optional<std::string> relative = AssetPath::MakeRelative(context.ProjectDirectory, record->Path);
				// A file looked for under a name an artifact cannot hold is left out (its appearance goes
				// unnoticed); a file that was read must be listed, or the result is not stored.
				if (record->Missing && (!relative || !PackageArchive::IsValidEntryPath(*relative)))
					continue;
				if (!relative)
					return std::nullopt;
				dependencies.push_back({ std::move(*relative), record->Size, record->Hash, record->Missing });
			}
			return dependencies;
		}

		// Whether every file an artifact lists is still as it was: the same size and hash, or still missing.
		std::function<bool(const std::vector<ArtifactDependency>&)> MakeDependencyCheck(const ImportContext& context, FileHashMemo& hashes)
		{
			return [&context, &hashes](const std::vector<ArtifactDependency>& dependencies) {
				for (const ArtifactDependency& dependency : dependencies)
				{
					const std::filesystem::path path = AssetPath::ToAbsolute(context.ProjectDirectory, dependency.Path);
					if (dependency.Missing)
					{
						if (VirtualFileSystem::Exists(path))
							return false;
						continue;
					}
					const std::optional<FileHashMemo::Digest> current = hashes.Get(path);
					if (!current || current->Size != dependency.Size || current->Hash != dependency.Hash)
						return false;
				}
				return true;
			};
		}

		// The guard every stored artifact passes: the import read exactly the source the key names, read no
		// file twice with different contents, and every other file it read (or looked for) can be checked
		// later. Returns the dependencies to record.
		std::optional<std::vector<ArtifactDependency>> CheckStorable(const ImportContext& context, const FileHashMemo::Digest& source)
		{
			if (context.InconsistentReads)
				return std::nullopt;
			const std::filesystem::path sourcePath = context.SourcePath.lexically_normal();
			const auto sourceRecord = std::find_if(context.FilesRead.begin(), context.FilesRead.end(), [&](const ImportFileRecord& file) { return file.Path == sourcePath; });
			if (sourceRecord == context.FilesRead.end() || sourceRecord->Missing || sourceRecord->Size != source.Size || sourceRecord->Hash != source.Hash)
				return std::nullopt;
			return CollectDependencies(context);
		}

	}

	std::optional<FileHashMemo::Digest> FileHashMemo::Get(const std::filesystem::path& path)
	{
		std::error_code error;
		const uint64_t size = std::filesystem::file_size(path, error);
		if (error)
			return std::nullopt;
		const std::filesystem::file_time_type time = std::filesystem::last_write_time(path, error);
		if (error)
			return std::nullopt;

		const std::string key = FileSystem::ToUTF8(path.lexically_normal());
		if (const auto found = m_Entries.find(key); found != m_Entries.end() && found->second.Size == size && found->second.Time == time)
			return Digest{ size, found->second.Hash };

		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(path);
		if (bytes.IsError())
			return std::nullopt;
		// Measured from the bytes read: the file may have changed since the stat above.
		const Digest digest{ bytes->Size(), Hash::XXH3(bytes->GetSpan()) };
		m_Entries[key] = { digest.Size, time, digest.Hash };
		return digest;
	}

	bool ImportPipeline::IsCacheable(const AssetImporter& importer, AssetType type)
	{
		return importer.UsesImportCache() && AssetCodecs::Supports(type);
	}

	std::string ImportPipeline::BuildKeyIdentity(const AssetImporter& importer, const ImportContext& context, AssetType type)
	{
		YAML::Emitter settings;
		ImportSettingsSerializer::Write(settings, context.Settings, true);

		std::string text = fmt::format("MelaphyreArtifact {}\nImportCode: {}\nLibraries: {}\nPlatform: {}\nImporter: {} {}\nAsset: {} {} {}\nSettings: {}\n", ImportArtifactFormat::FormatVersion,
			ImportArtifactFormat::ImportCodeVersion, ImportLibraries, ImportArtifactFormat::GetPlatformName(), importer.GetName(), importer.GetVersion(), context.Handle, AssetTypeToString(type), context.SubAssetKey,
			settings.c_str());
		if (importer.HasSubAssets())
		{
			text += "SubAssets:";
			for (const SubAssetEntry& entry : context.SubAssets)
				text += fmt::format(" {}={}:{}", entry.Key, entry.Handle, AssetTypeToString(entry.Type));
			text += "\n";
		}
		return text;
	}

	std::string ImportPipeline::BuildKeyText(std::string_view identity, uint64_t sourceSize, uint64_t sourceHash)
	{
		return fmt::format("{}Source: {} {:016x}\n", identity, sourceSize, sourceHash);
	}

	Result<Ref<Asset>> ImportPipeline::Run(const AssetImporter& importer, ImportContext& context, AssetType expectedType, ImportArtifactCache* cache, FileHashMemo& hashes)
	{
		MP_PROFILE_FUNCTION();

		if (!cache || !IsCacheable(importer, expectedType))
			return importer.RunImport(context);
		const std::optional<FileHashMemo::Digest> source = hashes.Get(context.SourcePath);
		if (!source)
			return importer.RunImport(context);

		const std::string keyText = BuildKeyText(BuildKeyIdentity(importer, context, expectedType), source->Size, source->Hash);
		const uint64_t key = Hash::XXH3(keyText);
		if (std::optional<ImportArtifact> artifact = cache->Load(key, keyText, expectedType, MakeDependencyCheck(context, hashes)))
		{
			context.Messages.insert(context.Messages.end(), artifact->Messages.begin(), artifact->Messages.end());
			context.FilesRead.push_back({ context.SourcePath.lexically_normal(), source->Size, source->Hash, false });
			for (const ArtifactDependency& dependency : artifact->Dependencies)
				context.RecordFile({ AssetPath::ToAbsolute(context.ProjectDirectory, dependency.Path).lexically_normal(), dependency.Size, dependency.Hash, dependency.Missing });
			return artifact->Object;
		}

		const size_t firstMessage = context.Messages.size();
		Result<Ref<Asset>> imported = importer.RunImport(context);
		if (imported.IsError() || !*imported || (*imported)->GetAssetType() != expectedType || context.HasErrors() || context.IsCancelled())
			return imported;
		std::optional<std::vector<ArtifactDependency>> dependencies = CheckStorable(context, *source);
		if (!dependencies)
			return imported;

		ImportArtifact artifact;
		artifact.KeyText = keyText;
		artifact.Object = *imported;
		artifact.Dependencies = std::move(*dependencies);
		artifact.Messages.assign(context.Messages.begin() + static_cast<std::ptrdiff_t>(firstMessage), context.Messages.end());
		cache->Store(key, artifact);
		return imported;
	}

	Result<std::vector<uint8_t>> ImportPipeline::Cook(const AssetImporter& importer, ImportContext& context, AssetType type, ImportArtifactCache* cache, FileHashMemo& hashes)
	{
		MP_PROFILE_FUNCTION();

		if (!IsCacheable(importer, type))
			return Error("{} assets of the {} importer cannot be cooked", AssetTypeToString(type), importer.GetName());
		const std::optional<FileHashMemo::Digest> source = hashes.Get(context.SourcePath);
		if (!source)
			return Error("cannot read '{}'", FileSystem::ToUTF8(context.SourcePath));
		const std::string keyText = BuildKeyText(BuildKeyIdentity(importer, context, type), source->Size, source->Hash);
		const uint64_t key = Hash::XXH3(keyText);
		if (cache)
		{
			// Decoded just now: its encoding reads back.
			if (std::optional<ImportArtifact> artifact = cache->Load(key, keyText, type, MakeDependencyCheck(context, hashes)))
				return ImportArtifactFormat::Encode(*artifact);
		}

		const size_t firstMessage = context.Messages.size();
		Result<Ref<Asset>> imported = importer.RunImport(context);
		if (imported.IsError())
			return Error(imported.GetError());
		if (!*imported || (*imported)->GetAssetType() != type)
			return Error("the {} importer produced no {}", importer.GetName(), AssetTypeToString(type));
		if (context.HasErrors())
			return Error("the import reported errors (see the log)");
		// A file read twice with different contents (saved during the export): the object may mix both.
		if (context.InconsistentReads)
			return Error("a file changed while it was being imported");

		ImportArtifact artifact;
		artifact.KeyText = keyText;
		artifact.Object = *imported;
		artifact.Messages.assign(context.Messages.begin() + static_cast<std::ptrdiff_t>(firstMessage), context.Messages.end());
		// The editor's cache keeps it only under the same guard as Run(): a source saved after the key was
		// made must not pair the old hash with the new content.
		std::optional<std::vector<ArtifactDependency>> dependencies = CheckStorable(context, *source);
		if (dependencies)
			artifact.Dependencies = std::move(*dependencies);
		// Shipped only when a game can read it back; verified once for the export and the cache.
		Result<std::vector<uint8_t>> encoded = ImportArtifactFormat::EncodeVerified(artifact);
		if (encoded.IsError())
			return Error(encoded.GetError());
		if (dependencies && cache)
			cache->StoreVerified(key, *encoded);
		return encoded;
	}

}
