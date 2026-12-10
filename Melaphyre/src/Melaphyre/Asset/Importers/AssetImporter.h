#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Asset/AssetHandleGenerator.h"
#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Asset/Importers/ImportDefaults.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class IAssetReferenceResolver;

	enum class ImportMessageSeverity : uint8_t
	{
		Info = 0, // an unsupported optional feature was ignored
		Warning,  // data was changed or ignored
		Error     // a part of the asset failed (the rest may still import)
	};

	struct ImportMessage
	{
		ImportMessageSeverity Severity = ImportMessageSeverity::Info;
		std::string Text;
	};

	// Scratch storage shared by the imports of one frame, so for example the 40 sub-assets of one
	// glTF file parse the file once. Entries are keyed by importer-chosen strings; the cache keeps the
	// most recent few and is cleared by the asset manager at the end of every Update().
	class ImportCache
	{
	public:
		static constexpr size_t MaxEntries = 2;

		template<typename T>
		Ref<T> Find(std::string_view key) const
		{
			for (const auto& [entryKey, value] : m_Entries)
			{
				if (entryKey == key)
					return std::static_pointer_cast<T>(value);
			}
			return nullptr;
		}

		void Store(std::string key, std::shared_ptr<void> value);
		void Clear() { m_Entries.clear(); }
	private:
		std::vector<std::pair<std::string, std::shared_ptr<void>>> m_Entries;
	};

	// A file an import read, with what the import cache needs to tell whether it changed since.
	struct ImportFileRecord
	{
		std::filesystem::path Path; // absolute, lexically normal
		uint64_t Size = 0;
		uint64_t Hash = 0;    // XXH3-64 of the bytes read
		bool Missing = false; // looked for and not found (Size and Hash are 0)
	};

	// Everything an importer gets and returns. Importers are pure functions of this context: they
	// read files only through it (ReadFile, so dependencies and their hashes are recorded) and never
	// touch global state, so they run in headless tests and on the import workers.
	struct ImportContext
	{
		std::filesystem::path SourcePath;       // absolute path of the source file
		std::string AssetPath;                  // project-relative path ("Assets/Models/Helmet.glb")
		std::filesystem::path ProjectDirectory; // files outside it are never read (external references)
		AssetHandle Handle = 0;                 // the main asset's handle
		ImportSettings Settings;                // normalized against the importer's schema
		// The sub-asset table: read by Import(), rebuilt by UpdateSubAssets() (stable handles).
		std::vector<SubAssetEntry> SubAssets;
		std::string SubAssetKey;                     // the sub-asset to import; "" = the main asset
		AssetHandleGenerator* Handles = nullptr;     // null: the table is read-only (exported games)
		std::function<bool(AssetHandle)> IsHandleUsed; // collision check for new handles
		const IAssetReferenceResolver* Resolver = nullptr; // text references inside the file
		ImportCache* Cache = nullptr;
		// Set by background imports: a newer request or a closing project wants the result no more.
		const std::atomic<bool>* Cancelled = nullptr;
		// False in exported games: importers that need a tool (surface shaders need dxc) use only the
		// output they cached in the project's Library/ (Docs/Design/Materials.md §4.2).
		bool AllowCompilation = true;
		std::vector<std::filesystem::path> Dependencies; // out: other files read (absolute)
		std::vector<ImportFileRecord> FilesRead;         // out: every file read or looked for, the source included
		std::vector<ImportMessage> Messages;             // out
		bool InconsistentReads = false;                  // out: a file read twice gave different bytes

		// Reads a file (refused outside the project) and records it in FilesRead, and in Dependencies
		// unless it is the source. A file that does not exist is recorded as missing.
		Result<ScopedBuffer> ReadFile(const std::filesystem::path& path);
		// Records a file an importer looked for and did not find (a texture searched in several places):
		// the result is stale, and the asset re-imports, once the file appears.
		void RecordMissing(const std::filesystem::path& path);
		// Records a file read elsewhere (a parsed document shared between imports).
		void RecordFile(const ImportFileRecord& record);
		// Reads a file and appends its record to `records` (for readers that keep their own list).
		static Result<ScopedBuffer> ReadRecorded(const std::filesystem::path& path, std::vector<ImportFileRecord>& records);
		// Importers check this between expensive steps and return an error when it is set.
		bool IsCancelled() const { return Cancelled && Cancelled->load(std::memory_order_relaxed); }

		template<typename... Args>
		void Info(fmt::format_string<Args...> format, Args&&... args)
		{
			Messages.push_back({ ImportMessageSeverity::Info, fmt::format(format, std::forward<Args>(args)...) });
		}

		template<typename... Args>
		void Warn(fmt::format_string<Args...> format, Args&&... args)
		{
			Messages.push_back({ ImportMessageSeverity::Warning, fmt::format(format, std::forward<Args>(args)...) });
		}

		template<typename... Args>
		void Fail(fmt::format_string<Args...> format, Args&&... args)
		{
			Messages.push_back({ ImportMessageSeverity::Error, fmt::format(format, std::forward<Args>(args)...) });
		}

		bool HasErrors() const;
		// A new persistent handle that no asset uses; 0 when the table is read-only.
		AssetHandle AllocateHandle();
		// Whether a file may be read: inside the project directory (or anywhere when it is empty).
		bool IsPathAllowed(const std::filesystem::path& path) const;
	};

	// Converts source files into assets. One importer per asset type and file format; registered in
	// the AssetImporterRegistry by the module that owns the asset type (the Audio module registers
	// the AudioClip importer, for example).
	class AssetImporter
	{
	public:
		virtual ~AssetImporter() = default;

		// Stable name written to .meta files ("Texture", "glTF").
		virtual std::string_view GetName() const = 0;
		// Increment when the output changes: assets imported by older versions are re-imported.
		virtual uint32_t GetVersion() const = 0;
		virtual AssetType GetAssetType() const = 0;
		// Lower-case extensions with the dot (".png"); empty for types that are registered by code
		// rather than found under Assets/ (plugin assemblies).
		virtual std::vector<std::string> GetExtensions() const = 0;
		virtual const ImportSettingsSchema& GetSettingsSchema() const;
		// Resolves the settings that follow the project (a texture's compression). Called for every import,
		// after the settings match the schema.
		virtual void ApplyDefaults(ImportSettings& settings, const ImportDefaults& defaults) const;

		// Results may be kept in the project's import cache (Docs/Design/AssetPipeline.md §2): the importer
		// reads every file through ImportContext::ReadFile and produces types with a codec (AssetCodecs).
		virtual bool UsesImportCache() const { return false; }
		// Import() may run on an import worker: it uses no resolver, allocates no handles and touches
		// nothing outside its context (§3.1).
		virtual bool SupportsBackgroundImport() const { return false; }

		// Importers whose files contain sub-assets rebuild context.SubAssets from the file's
		// structure (without decoding heavy data), keeping the handles of entries that still exist.
		virtual bool HasSubAssets() const { return false; }
		virtual Result<void> UpdateSubAssets(ImportContext& context) const;

		// Imports the main asset, or the sub-asset context.SubAssetKey. Errors name the problem; the
		// caller adds the file path.
		virtual Result<Ref<Asset>> Import(ImportContext& context) const = 0;

		// Import() and UpdateSubAssets() behind the module boundary: an exception from the importer or
		// a library it uses (std::bad_alloc for a huge file) becomes an error. Managers call these.
		Result<Ref<Asset>> RunImport(ImportContext& context) const;
		Result<void> RunUpdateSubAssets(ImportContext& context) const;
	};

	// The importers known to the engine, keyed by name, extension and asset type. Registration
	// happens on the main thread during Engine::Initialize (before projects are opened).
	class AssetImporterRegistry
	{
	public:
		// Adds an importer; an importer with the same name is replaced. An extension claimed by an
		// earlier importer moves to the new one (with a warning).
		static void Register(Scope<AssetImporter> importer);
		static bool Unregister(std::string_view name);
		// The engine's own importers (everything in Asset/Importers). Safe to call repeatedly.
		static void RegisterBuiltinImporters();
		static void Clear();

		static const AssetImporter* FindByName(std::string_view name);
		static const AssetImporter* FindByExtension(std::string_view extension);
		static const AssetImporter* FindByType(AssetType type);
		// The importer for a file: by extension, else the first importer of the type.
		static const AssetImporter* FindForFile(std::string_view path, AssetType type = AssetType::None);
		static std::vector<const AssetImporter*> GetAll();
	};

}
