#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/MaterialJson.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <limits>
#include <set>
#include <vector>

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr uint64_t MaxReadBytes = 32ull * 1024 * 1024;

		std::filesystem::path Absolute(CommandContext& context, const std::string& path)
		{
			return AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path);
		}

		EditorAssetManager* Assets(CommandContext& context)
		{
			return context.GetEditor().GetAssetManager();
		}

		bool IsImportable(const std::string& path)
		{
			return !AssetPath::IsIgnoredFileName(AssetPath::GetFileName(path)) && AssetImporterRegistry::FindByExtension(AssetPath::GetExtension(path)) != nullptr;
		}

		// An asset reference or a project path of a file or folder (folders are not assets).
		struct FileTarget
		{
			std::string Path;
			bool IsFolder = false;
			AssetHandle Handle = 0;
		};

		// `scope` Project also takes the project's other files (README.md, Screenshots/...): reading and
		// deleting them works like for assets; the files the editor manages stay refused.
		Expected<FileTarget> ResolveFileTarget(CommandContext& context, const Json& reference, ProjectPathScope scope = ProjectPathScope::Assets)
		{
			const std::string text = reference.is_string() ? reference.get<std::string>() : std::string();
			const bool looksLikePath = !text.empty() && !text.starts_with(BuiltinAssets::ReferencePrefix) && !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
			if (looksLikePath && text.find('#') == std::string::npos)
			{
				Expected<std::string> path = context.ResolveProjectPath(text, scope);
				if (!path)
					return path.GetError();
				const std::filesystem::path file = Absolute(context, *path);
				std::error_code error;
				if (std::filesystem::is_directory(file, error))
					return FileTarget{ *path, true, 0 };
				if (std::filesystem::is_regular_file(file, error))
				{
					const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindByExactPath(*path);
					return FileTarget{ *path, false, record ? record->Handle : AssetHandle(0) };
				}
			}
			Expected<AssetHandle> handle = context.ResolveAsset(reference);
			if (!handle)
				return handle.GetError();
			if (IsBuiltinAssetHandle(*handle))
				return CommandError::Make(ErrorCode::ReadOnly, fmt::format("'{}' is a built-in asset", text), "Built-in assets have no file; create your own asset instead.").WithData("target", text);
			const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindOwner(*handle);
			if (!record)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("Asset '{}' has no file", text)).WithData("ref", text);
			if (record->Handle != *handle)
				return CommandError::Make(ErrorCode::ReadOnly, fmt::format("'{}' is a sub-asset of '{}'; change the file instead", text, record->Path)).WithData("target", text);
			return FileTarget{ record->Path, false, record->Handle };
		}

		// Every file and folder below a folder (project-relative), folders first. A listing that
		// fails part-way is an error: a partial list would make move and delete skip files.
		// Every file and folder below `folder` (the project root for ""), except .meta files and what the
		// editor manages (Library/, the project file). With `skipHidden`, folders whose name starts with
		// '.' (.git, .vs) are left out too: listings of the project root stay small.
		Expected<std::vector<FileTarget>> ListTree(CommandContext& context, const std::string& folder, bool skipHidden = false)
		{
			std::vector<FileTarget> entries;
			const std::filesystem::path root = folder.empty() ? context.GetEditor().GetProjectDirectory() : Absolute(context, folder);
			std::error_code error;
			std::filesystem::recursive_directory_iterator it(root, error);
			for (const std::filesystem::recursive_directory_iterator end; !error && it != end; it.increment(error))
			{
				const std::optional<std::string> relative = AssetPath::MakeRelative(context.GetEditor().GetProjectDirectory(), it->path().lexically_normal());
				if (!relative)
					continue;
				std::error_code typeError;
				const bool isFolder = it->is_directory(typeError);
				const bool hidden = skipHidden && isFolder && AssetPath::GetFileName(*relative).starts_with('.');
				if (hidden || context.CheckProtectedPath(*relative))
				{
					if (isFolder)
						it.disable_recursion_pending();
					continue;
				}
				if (!isFolder && AssetPath::IsMetaFile(*relative))
					continue;
				const AssetRecord* record = isFolder ? nullptr : AssetManager::GetActive().GetRegistry().FindByExactPath(*relative);
				entries.push_back({ *relative, isFolder, record ? record->Handle : AssetHandle(0) });
			}
			if (error)
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot list '{}': {}", folder, error.message())).WithData("path", folder);
			std::stable_sort(entries.begin(), entries.end(), [](const FileTarget& left, const FileTarget& right) { return left.IsFolder && !right.IsFolder; });
			return entries;
		}

		std::string LowerASCII(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](char character) { return StringUtils::ToLowerASCII(character); });
			return lower;
		}

		// `path` is `folder` or inside it, ignoring case (Windows and macOS file systems do; on a
		// case-sensitive one this only refuses more).
		bool IsSameOrInsideIgnoringCase(const std::string& path, const std::string& folder)
		{
			const std::string lowerPath = LowerASCII(path);
			const std::string lowerFolder = LowerASCII(folder);
			return lowerPath == lowerFolder || lowerPath.starts_with(lowerFolder + "/");
		}

		// Folders that must not be moved, renamed or deleted: the asset root, and anything holding
		// the open scene (the editor saves it by path).
		std::optional<CommandError> CheckMovable(CommandContext& context, const FileTarget& target, std::string_view action)
		{
			if (EditorAssetManager* assets = Assets(context); assets && target.IsFolder && target.Path + "/" == assets->GetAssetPathPrefix())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is the project's asset folder and cannot be {}", target.Path, action)).WithData("reason", "asset root");
			const std::string& scene = context.GetEditor().GetScenePath();
			if (!scene.empty() && (target.Path == scene || (target.IsFolder && IsSameOrInsideIgnoringCase(scene, target.Path))))
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' {} the open scene and cannot be {}", target.Path, target.IsFolder ? "contains" : "is", action), "Open or create another scene first.").WithData("reason", "open scene");
			return std::nullopt;
		}

		// Removes the emptied folders of a moved or deleted tree, deepest first. A folder that still
		// holds something (a file nobody recorded) stays: nothing is deleted without an undo record.
		void RemoveEmptyFolders(CommandContext& context, const std::vector<FileTarget>& tree, const std::string& root)
		{
			std::vector<std::string> folders;
			for (const FileTarget& entry : tree)
			{
				if (entry.IsFolder)
					folders.push_back(entry.Path);
			}
			std::sort(folders.begin(), folders.end(), [](const std::string& left, const std::string& right) { return left.size() > right.size(); });
			folders.push_back(root);
			for (const std::string& folder : folders)
			{
				std::error_code error;
				std::filesystem::remove(Absolute(context, folder), error); // fails (harmlessly) when not empty
			}
		}

		// `name` as a new name next to `path`: one plain file name (no folders), checked like every
		// project path (no .meta, no device names, nothing Windows would alter).
		Expected<std::string> ResolveSiblingName(CommandContext& context, const std::string& path, const std::string& name)
		{
			if (name.find_first_of("/\\") != std::string::npos || name == "." || name == "..")
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is not a file name (no folders, '.' or '..')", name)).WithData("field", "name");
			Expected<std::string> destination = context.ResolveProjectPath(AssetPath::GetDirectory(path) + name, ProjectPathScope::Project);
			if (!destination)
			{
				CommandError failure = destination.GetError();
				failure.Code = failure.Code == ErrorCode::ReadOnly ? ErrorCode::ReadOnly : ErrorCode::InvalidValue;
				return failure.WithData("field", "name");
			}
			return destination;
		}

		// Writes a file (the caller recorded it for undo) and registers or re-imports it.
		std::optional<CommandError> WriteProjectFile(CommandContext& context, const std::string& path, std::string_view bytes)
		{
			context.TouchNewFolders(path);
			const std::filesystem::path file = Absolute(context, path);
			if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError()).WithData("path", path);
			if (Result<void> written = FileSystem::WriteBinaryAtomic(file, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size())); written.IsError())
				return CommandError::Make(ErrorCode::IoError, written.GetError()).WithData("path", path);
			EditorAssetManager* assets = Assets(context);
			if (!assets || !path.starts_with(assets->GetAssetPathPrefix()) || !IsImportable(path))
				return std::nullopt;
			if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(path))
			{
				if (Result<void> reimported = assets->ReimportAsset(record->Handle); reimported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError()).WithData("path", path);
				return std::nullopt;
			}
			if (Result<AssetHandle> imported = assets->ImportAsset(path); imported.IsError())
				return CommandError::Make(ErrorCode::ImportFailed, imported.GetError()).WithData("path", path);
			return std::nullopt;
		}

		// Moves one file (with its .meta; handles stay the same) after recording both paths for undo.
		std::optional<CommandError> MoveFile(CommandContext& context, const std::string& from, const std::string& to)
		{
			context.TouchFile(from);
			context.TouchNewFolders(to);
			context.TouchFile(to);
			EditorAssetManager* assets = Assets(context);
			if (assets && assets->GetRegistry().FindByExactPath(from))
			{
				if (Result<void> moved = assets->MoveAsset(from, to); moved.IsError())
					return CommandError::Make(ErrorCode::IoError, moved.GetError()).WithData("path", from);
				return std::nullopt;
			}
			if (Result<void> folder = FileSystem::CreateDirectories(Absolute(context, to).parent_path()); folder.IsError())
				return CommandError::Make(ErrorCode::IoError, folder.GetError()).WithData("path", to);
			std::error_code error;
			std::filesystem::rename(Absolute(context, from), Absolute(context, to), error);
			if (error)
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot move '{}' to '{}': {}", from, to, error.message())).WithData("path", from);
			return std::nullopt;
		}

		std::optional<CommandError> MoveTarget(CommandContext& context, const FileTarget& target, const std::string& destination)
		{
			if (std::optional<CommandError> refused = CheckMovable(context, target, "moved"))
				return refused;
			if (!target.IsFolder)
				return MoveFile(context, target.Path, destination);
			Expected<std::vector<FileTarget>> listed = ListTree(context, target.Path);
			if (!listed)
				return listed.GetError();
			const std::vector<FileTarget>& tree = *listed;
			context.TouchFile(target.Path);
			context.TouchNewFolders(destination);
			context.TouchFile(destination);
			for (const FileTarget& entry : tree)
			{
				const std::string moved = destination + entry.Path.substr(target.Path.size());
				if (entry.IsFolder)
				{
					context.TouchFile(entry.Path);
					context.TouchFile(moved);
					if (Result<void> created = FileSystem::CreateDirectories(Absolute(context, moved)); created.IsError())
						return CommandError::Make(ErrorCode::IoError, created.GetError());
					continue;
				}
				if (std::optional<CommandError> failed = MoveFile(context, entry.Path, moved))
					return failed;
			}
			if (Result<void> created = FileSystem::CreateDirectories(Absolute(context, destination)); created.IsError())
				return CommandError::Make(ErrorCode::IoError, created.GetError());
			RemoveEmptyFolders(context, tree, target.Path);
			return std::nullopt;
		}

		std::optional<CommandError> DeleteTarget(CommandContext& context, const FileTarget& target)
		{
			if (std::optional<CommandError> refused = CheckMovable(context, target, "deleted"))
				return refused;
			EditorAssetManager* assets = Assets(context);
			std::vector<FileTarget> entries = { target };
			if (target.IsFolder)
			{
				Expected<std::vector<FileTarget>> listed = ListTree(context, target.Path);
				if (!listed)
					return listed.GetError();
				entries = std::move(*listed);
			}
			if (target.IsFolder)
				context.TouchFile(target.Path);
			for (const FileTarget& entry : entries)
			{
				context.TouchFile(entry.Path);
				if (entry.IsFolder)
					continue;
				if (assets && assets->GetRegistry().FindByExactPath(entry.Path))
				{
					if (Result<void> deleted = assets->DeleteAsset(entry.Path); deleted.IsError())
						return CommandError::Make(ErrorCode::IoError, deleted.GetError()).WithData("path", entry.Path);
					continue;
				}
				std::error_code error;
				std::filesystem::remove(Absolute(context, entry.Path), error);
				if (error)
					return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot delete '{}': {}", entry.Path, error.message())).WithData("path", entry.Path);
			}
			if (target.IsFolder)
				RemoveEmptyFolders(context, entries, target.Path);
			return std::nullopt;
		}

		std::string LuaIdentifier(const std::string& stem)
		{
			std::string identifier;
			for (char character : stem)
			{
				const bool valid = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '_';
				identifier.push_back(valid ? character : '_');
			}
			if (identifier.empty() || (identifier.front() >= '0' && identifier.front() <= '9'))
				identifier.insert(identifier.begin(), '_');
			return identifier;
		}

		std::string BehaviourTemplate(const std::string& stem)
		{
			const std::string name = LuaIdentifier(stem);
			return fmt::format(
				"-- {0}: a behaviour. Attach it to an entity (drag this file onto it, or lua.attach); Docs/ScriptingAPI.md\n"
				"-- describes the callbacks and everything scripts can call.\n"
				"local {1} = {{}}\n\n"
				"{1}.Properties = {{\n"
				"\tspeed = 5.0,\n"
				"}}\n\n"
				"function {1}:OnCreate()\n"
				"end\n\n"
				"function {1}:OnUpdate(dt)\n"
				"end\n\n"
				"return {1}\n",
				stem, name);
		}

		// A surface shader's properties and compile errors for command results; null for other assets.
		// Loading the asset compiles it when its cache is stale.
		Json DescribeShader(AssetHandle handle)
		{
			if (static_cast<uint64_t>(handle) == 0 || AssetManager::GetActive().GetAssetType(handle) != AssetType::SurfaceShader)
				return nullptr;
			const Ref<SurfaceShader> shader = AssetManager::GetAsset<SurfaceShader>(handle);
			if (!shader)
				return Json{ { "compiled", false }, { "properties", Json::array() }, { "errors", Json::array({ "the file could not be read (see log.read)" }) } };
			return MaterialJson::DescribeShader(*shader);
		}

		// Adds "shader" to an AssetInfoForPath() result of a surface shader.
		Json WithShaderInfo(Json info)
		{
			AssetHandle handle = 0;
			if (info.contains("handle") && info["handle"].is_string())
				handle = AssetHandle(std::stoull(info["handle"].get<std::string>()));
			info["shader"] = DescribeShader(handle);
			return info;
		}

		std::string SurfaceShaderTemplate(const std::string& stem, bool empty)
		{
			if (empty)
				return "void Surface(SurfaceInput input, inout SurfaceOutput output)\n{\n}\n";
			return fmt::format(
				"// {}: a surface shader (Docs/Design/Materials.md). The engine fills `output` from the material's properties;\n"
				"// Surface() changes what it wants. Properties appear in the Inspector of materials that use the shader.\n"
				"#pragma property color Tint = (1, 1, 1, 1)\n"
				"#pragma property float Glow = 0 range(0, 10)\n\n"
				"void Surface(SurfaceInput input, inout SurfaceOutput output)\n"
				"{{\n"
				"\toutput.Albedo *= Tint.rgb;\n"
				"\toutput.Emission += output.Albedo * Glow;\n"
				"}}\n",
				stem);
		}

		std::string WithExtension(std::string path, std::string_view extension)
		{
			if (AssetPath::GetExtension(path) != extension)
				path += extension;
			return path;
		}

		Json ImportSettingsSchemaJson(const ImportSettingsSchema& schema)
		{
			Json list = Json::array();
			for (const ImportSettingInfo& setting : schema)
			{
				Json entry = Json::object();
				entry["name"] = setting.Name;
				const char* kinds[] = { "Bool", "Int", "Float", "Choice", "String", "StringList", "AssetMap" };
				entry["kind"] = kinds[static_cast<size_t>(setting.Kind)];
				entry["default"] = ValueJson::ToWire(setting.Default);
				if (!setting.Choices.empty())
					entry["choices"] = setting.Choices;
				if (setting.Kind == ImportSettingKind::Int || setting.Kind == ImportSettingKind::Float)
				{
					if (setting.Min > std::numeric_limits<double>::lowest())
						entry["min"] = JsonUtils::Number(setting.Min);
					if (setting.Max < std::numeric_limits<double>::max())
						entry["max"] = JsonUtils::Number(setting.Max);
				}
				entry["description"] = setting.Description;
				list.push_back(std::move(entry));
			}
			return list;
		}

		Json ImportSettingsJson(const ImportSettings& settings)
		{
			Json object = Json::object();
			for (const auto& [name, value] : settings.GetEntries())
				object[name] = ValueJson::ToWire(value);
			return object;
		}

		Schema AssetInfoWith(std::initializer_list<std::pair<std::string_view, Schema>> extra)
		{
			Schema schema = Schema::Object()
								.Required("handle", Schema::String().Nullable())
								.Required("path", Schema::String())
								.Required("type", Schema::Ref("AssetType"));
			for (const auto& [name, property] : extra)
				schema.Required(name, property);
			return schema.Property("transient", Schema::Boolean());
		}

		Json AssetsJson(CommandContext& context, const std::vector<std::string>& paths)
		{
			Json list = Json::array();
			for (const std::string& path : paths)
				list.push_back(context.AssetInfoForPath(path));
			return list;
		}

		// `settings` with the patch merged in: the importer's own names and valid values only.
		Expected<ImportSettings> MergeImportSettings(const AssetImporter& importer, ImportSettings settings, const Json& patch)
		{
			const ImportSettingsSchema& schema = importer.GetSettingsSchema();
			std::vector<std::string> names;
			for (const ImportSettingInfo& setting : schema)
				names.push_back(setting.Name);
			for (const auto& [name, json] : patch.items())
			{
				const auto setting = std::find_if(schema.begin(), schema.end(), [&](const ImportSettingInfo& info) { return info.Name == name; });
				if (setting == schema.end())
				{
					const std::vector<std::string> close = Suggestions::Find(name, names, 2);
					return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("The {} importer has no setting '{}'", importer.GetName(), name), close.empty() ? fmt::format("Settings: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
						.WithData("field", name)
						.WithData("suggestions", close);
				}
				if (json.is_null())
				{
					settings.Set(setting->Name, setting->Default);
					continue;
				}
				Result<Value> value = ValueFromJson(JsonUtils::ToEngine(json));
				if (value.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {}", name, value.GetError())).WithData("field", name);
				bool valid = true;
				switch (setting->Kind)
				{
					case ImportSettingKind::Bool: valid = json.is_boolean(); break;
					case ImportSettingKind::Int:
					case ImportSettingKind::Float: valid = json.is_number() && json.get<double>() >= setting->Min && json.get<double>() <= setting->Max; break;
					case ImportSettingKind::Choice: valid = json.is_string() && std::find(setting->Choices.begin(), setting->Choices.end(), json.get<std::string>()) != setting->Choices.end(); break;
					case ImportSettingKind::String: valid = json.is_string(); break;
					case ImportSettingKind::StringList: valid = json.is_array() && std::all_of(json.begin(), json.end(), [](const Json& element) { return element.is_string(); }); break;
					case ImportSettingKind::AssetMap: valid = json.is_object(); break;
				}
				if (!valid)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {} is not valid here", name, JsonUtils::Dump(json)), setting->Choices.empty() ? setting->Description : fmt::format("Choices: {}", Suggestions::Join(setting->Choices)))
						.WithData("field", name);
				settings.Set(setting->Name, std::move(*value));
			}
			return settings;
		}

		// The imported files asset.setImportSettings changes: one asset, a list of them, or the files below a
		// folder whose importer has every named setting.
		Expected<std::vector<AssetHandle>> FindImportSettingsTargets(CommandContext& context, const Json& params)
		{
			const AssetRegistry& registry = AssetManager::GetActive().GetRegistry();
			std::vector<AssetHandle> handles;
			if (params.contains("folder"))
			{
				const std::string folder = params["folder"].get<std::string>();
				Expected<std::string> path = context.ResolveProjectPath(folder);
				if (!path)
					return path.GetError();
				if (!FileSystem::IsDirectory(Absolute(context, *path)))
					return CommandError::Make(ErrorCode::NotFound, fmt::format("'{}' is not a folder", *path)).WithData("path", *path);
				for (const AssetRecord* record : registry.GetRecords())
				{
					if (!record->Path.starts_with(*path + "/"))
						continue;
					const AssetImporter* importer = AssetImporterRegistry::FindForFile(record->Path, record->Type);
					const auto hasSetting = [&](const std::string& name) {
						const ImportSettingsSchema& schema = importer->GetSettingsSchema();
						return std::any_of(schema.begin(), schema.end(), [&](const ImportSettingInfo& info) { return info.Name == name; });
					};
					bool all = importer != nullptr;
					for (auto it = params["settings"].begin(); all && it != params["settings"].end(); ++it)
						all = hasSetting(it.key());
					if (all)
						handles.push_back(record->Handle);
				}
				if (handles.empty())
					return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("No asset below '{}' has these import settings", *path), "asset.getImportSettings lists an asset's settings.").WithData("path", *path);
				return handles;
			}
			const Json references = params.contains("assets") ? params["assets"] : Json::array({ params["asset"] });
			for (const Json& reference : references)
			{
				Expected<FileTarget> target = ResolveFileTarget(context, reference);
				if (!target)
					return target.GetError();
				const AssetRecord* record = target->Handle ? registry.FindRecord(target->Handle) : nullptr;
				if (!record || !AssetImporterRegistry::FindForFile(record->Path, record->Type))
					return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' is not an imported asset", target->Path));
				if (std::find(handles.begin(), handles.end(), record->Handle) == handles.end())
					handles.push_back(record->Handle);
			}
			return handles;
		}

	}

	void RegisterAssetCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "asset.list", "List assets")
			.Summary("Lists the files and folders under a project folder (default Assets) with their asset handles and types.")
			.Description("Any project folder works: files outside the asset folder (README.md, Screenshots/) are listed with type `File`. \".\" lists the project "
						 "folder itself. The files the editor manages are never listed (Library/, the project file), nor hidden folders such as .git.")
			.Params(Schema::Object()
					.Property("folder", Schema::Ref("ProjectPath").Default("Assets").Description("A project folder, \".\" for the project folder itself."))
					.Property("recursive", Schema::Boolean().Default(true))
					.Property("type", Schema::Ref("AssetType").Description("Only assets of this type."))
					.Property("search", Schema::String().Description("Case-insensitive part of the path."))
					.Property("includeSubAssets", Schema::Boolean().Default(false).Description("Also list the meshes, materials and textures inside models."))
					.Property("limit", Schema::Integer().Range(1, 100000).Default(1000)))
			.Result(Schema::Object()
					.Required("assets", Schema::Array(Schema::Ref("AssetInfo")))
					.Required("folders", Schema::Array(Schema::String()))
					.Required("total", Schema::Integer())
					.Required("truncated", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::NotFound, ErrorCode::PathOutsideProject, ErrorCode::ProtectedPath })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			// "" is the project folder itself.
			const std::string folderText = context.GetString("folder");
			std::string folder;
			if (folderText != "." && folderText != "./")
			{
				Expected<std::string> resolved = context.ResolveProjectPath(folderText, ProjectPathScope::Project);
				if (!resolved)
					return resolved.GetError();
				folder = *resolved;
			}
			if (!folder.empty() && !FileSystem::IsDirectory(Absolute(context, folder)))
				return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no folder '{}'", folder)).WithData("kind", "folder").WithData("name", folder);
			const bool recursive = context.GetBool("recursive");
			const std::string type = context.GetString("type");
			std::string search = context.GetString("search");
			std::transform(search.begin(), search.end(), search.begin(), [](char c) { return StringUtils::ToLowerASCII(c); });
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			const bool subAssets = context.GetBool("includeSubAssets");

			Json assets = Json::array();
			Json folders = Json::array();
			size_t total = 0;
			auto consider = [&](Json info) {
				if (!type.empty() && info["type"].get<std::string>() != type)
					return;
				if (!search.empty())
				{
					std::string path = info["path"].get<std::string>();
					std::transform(path.begin(), path.end(), path.begin(), [](char c) { return StringUtils::ToLowerASCII(c); });
					if (path.find(search) == std::string::npos)
						return;
				}
				total++;
				if (assets.size() < limit)
					assets.push_back(std::move(info));
			};
			Expected<std::vector<FileTarget>> listed = ListTree(context, folder, true);
			if (!listed)
				return listed.GetError();
			const std::string directPrefix = folder.empty() ? std::string() : folder + "/";
			for (const FileTarget& entry : *listed)
			{
				const bool direct = AssetPath::GetDirectory(entry.Path) == directPrefix;
				if (!recursive && !direct)
					continue;
				if (entry.IsFolder)
				{
					folders.push_back(entry.Path);
					continue;
				}
				consider(context.AssetInfoForPath(entry.Path));
				if (subAssets && entry.Handle)
				{
					if (const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(entry.Handle))
					{
						for (const SubAssetEntry& sub : record->SubAssets)
							consider(context.AssetInfo(sub.Handle));
					}
				}
			}
			return Json{ { "assets", std::move(assets) }, { "folders", std::move(folders) }, { "total", total }, { "truncated", total > limit } };
		});

		CommandBuilder(registry, "asset.find", "Find assets")
			.Summary("Finds assets anywhere in the project by file or sub-asset name (wildcards * and ?) and type.")
			.Params(Schema::Object()
					.Required("name", Schema::String().MinLength(1).Description("Name pattern, e.g. \"*Wood*\" or \"Player.lua\"."))
					.Property("type", Schema::Ref("AssetType"))
					.Property("limit", Schema::Integer().Range(1, 10000).Default(100)))
			.Result(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetInfo"))).Required("total", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string pattern = context.GetString("name");
			const std::string type = context.GetString("type");
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			auto matches = [&pattern](std::string_view text) {
					// Case-insensitive wildcard match.
				size_t p = 0;
				size_t t = 0;
				size_t star = std::string::npos;
				size_t resume = 0;
				while (t < text.size())
				{
					if (p < pattern.size() && (pattern[p] == '?' || StringUtils::ToLowerASCII(pattern[p]) == StringUtils::ToLowerASCII(text[t])))
					{
						p++;
						t++;
					}
					else if (p < pattern.size() && pattern[p] == '*')
					{
						star = p++;
						resume = t;
					}
					else if (star != std::string::npos)
					{
						p = star + 1;
						t = ++resume;
					}
					else
						return false;
				}
				while (p < pattern.size() && pattern[p] == '*')
					p++;
				return p == pattern.size();
			};
			Json assets = Json::array();
			size_t total = 0;
			for (const AssetRecord* record : AssetManager::GetActive().GetRegistry().GetRecords())
			{
				auto consider = [&](AssetHandle handle, AssetType assetType, std::string_view name) {
					if (!type.empty() && AssetTypeToString(assetType) != type)
						return;
					if (!matches(name))
						return;
					total++;
					if (assets.size() < limit)
						assets.push_back(context.AssetInfo(handle));
				};
				consider(record->Handle, record->Type, AssetPath::GetFileName(record->Path));
				for (const SubAssetEntry& sub : record->SubAssets)
					consider(sub.Handle, sub.Type, sub.Name);
			}
			return Json{ { "assets", std::move(assets) }, { "total", total } };
		});

		CommandBuilder(registry, "asset.info", "Asset information")
			.Summary("Returns an asset's path, type, size, modification time, import settings and sub-assets (and a surface shader's properties and compile errors).")
			.Params(Schema::Object().Required("asset", Schema::Ref("AssetRef")))
			.Result(AssetInfoWith({ { "size", Schema::Integer() },
				{ "modified", Schema::String().Nullable() },
				{ "state", Schema::Enum({ "Unloaded", "Importing", "Loaded", "Missing", "Failed" }) },
				{ "importSettings", Schema::Object().AnyProperties() },
				{ "subAssets", Schema::Array(Schema::Ref("AssetInfo")) },
				{ "readOnly", Schema::Boolean() },
				{ "shader", Schema::Object().AnyProperties().Nullable().Description("SurfaceShader assets: compiled, properties and errors (file:line: message); null otherwise.") } }))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AssetHandle> handle = context.ResolveAsset(params["asset"]);
			if (!handle)
				return handle.GetError();
			AssetManagerBase& assets = AssetManager::GetActive();
			Json info = context.AssetInfo(*handle);
			const AssetRecord* record = assets.GetRegistry().FindOwner(*handle);
			uint64_t size = 0;
			Json modified = nullptr;
			if (record && context.GetEditor().HasProject())
			{
				std::error_code error;
				const std::filesystem::path file = Absolute(context, record->Path);
				size = std::filesystem::file_size(file, error);
				if (error)
					size = 0;
				const std::filesystem::file_time_type time = std::filesystem::last_write_time(file, error);
				if (!error)
				{
						// The file clock's epoch is unspecified: convert through the offset between both clocks now.
					const auto system = std::chrono::system_clock::now() + std::chrono::duration_cast<std::chrono::system_clock::duration>(time - std::filesystem::file_time_type::clock::now());
					modified = FormatUtcTimestamp(system);
				}
			}
			info["size"] = size;
			info["modified"] = std::move(modified);
			info["state"] = std::string(AssetStateToString(assets.GetAssetState(*handle)));
			info["importSettings"] = record && record->Handle == *handle ? ImportSettingsJson(record->Settings) : Json::object();
			Json subAssets = Json::array();
			if (record && record->Handle == *handle)
			{
				for (const SubAssetEntry& sub : record->SubAssets)
					subAssets.push_back(context.AssetInfo(sub.Handle));
			}
			info["subAssets"] = std::move(subAssets);
			info["readOnly"] = !record || record->Handle != *handle;
			info["shader"] = DescribeShader(*handle);
			return info;
		});

		CommandBuilder(registry, "asset.create", "Create an asset")
			.Summary("Creates a folder, scene, material, Lua script, surface shader, prefab or animator controller, optionally with contents.")
			.Description(
				"Paths are project-relative inside Assets; the extension is added when missing (.scene, .mat, .lua, .hlsl, .prefab, .controller). "
				"Scene: `template` Basic (default) or Empty. Material: `values` as material.set. LuaScript: `content`, or `template` Behaviour (default, a commented skeleton) or Empty. "
				"SurfaceShader (.hlsl): `content`, or `template` Surface (default, a commented example that compiles) or Empty; the result's `shader` holds its properties and compile errors. "
				"Prefab: `content` is prefab YAML (from a .prefab file); default: one empty root entity. Use prefab.create to turn scene entities into a prefab. "
				"AnimatorController: `values` as animation.createController (Parameters, States, DefaultState, Transitions) and `fromModel` (a state per clip of a model); default: an empty controller.")
			.Params(Schema::Object()
					.Required("type", Schema::Enum({ "Folder", "Scene", "Material", "LuaScript", "SurfaceShader", "Prefab", "AnimatorController" }))
					.Required("path", Schema::Ref("ProjectPath"))
					.Property("template", Schema::Enum({ "Basic", "Empty", "Behaviour", "Surface" }))
					.Property("content", Schema::String().MaxLength(8 * 1024 * 1024))
					.Property("values", Schema::Object().AnyProperties().Description("Material properties, or an animator controller's sections."))
					.Property("fromModel", Schema::Ref("AssetRef").Description("AnimatorController: a model whose animation clips become the states (animation.createController's fromModel)."))
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(AssetInfoWith({ { "shader", Schema::Object().AnyProperties().Nullable() } }))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath, ErrorCode::IoError, ErrorCode::InvalidValue, ErrorCode::InvalidFile, ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ImportFailed, ErrorCode::NotAllowed, ErrorCode::ReadOnly })
			.Example("An unlit material", Json::parse(R"({"type":"Material","path":"Assets/Materials/Glow.mat","values":{"ShadingModel":"Unlit","BaseColor":"#40C0FF"}})"))
			.Example("A surface shader", Json{ { "type", "SurfaceShader" }, { "path", "Assets/Shaders/Glow.hlsl" } })
			.Example("A behaviour script", Json{ { "type", "LuaScript" }, { "path", "Assets/Scripts/Player.lua" } })
			.Example("A red material", Json::parse(R"({"type":"Material","path":"Assets/Materials/Red.mat","values":{"BaseColor":"#FF2020","Roughness":0.4}})"))
			.Example("An empty animator controller", Json{ { "type", "AnimatorController" }, { "path", "Assets/Animation/Hero.controller" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::string> resolved = context.ResolveProjectPath(context.GetString("path"));
			if (!resolved)
				return resolved.GetError();
			const std::string type = context.GetString("type");
			std::string path = *resolved;
			if (type == "Scene")
				path = WithExtension(path, ".scene");
			else if (type == "Material")
				path = WithExtension(path, ".mat");
			else if (type == "LuaScript")
				path = WithExtension(path, ".lua");
			else if (type == "SurfaceShader")
				path = WithExtension(path, ".hlsl");
			else if (type == "Prefab")
				path = WithExtension(path, ".prefab");
			else if (type == "AnimatorController")
			{
				// Controllers have one implementation (checking the sections, writing, importing): the
				// animation command's. Run inside this command, it is part of this command's undo entry.
				Json arguments = Json{ { "path", WithExtension(path, ".controller") }, { "overwrite", context.GetBool("overwrite") } };
				for (const char* key : { "values", "fromModel" })
				{
					if (params.contains(key))
						arguments[key] = params[key];
				}
				CommandResult created = context.GetRegistry().Execute("animation.createController", arguments, context.GetOptions());
				if (!created.IsOk())
					return created.GetError();
				return WithShaderInfo(created.GetValue()["controller"]);
			}

			const std::filesystem::path file = Absolute(context, path);
			if (FileSystem::Exists(file) && (type == "Folder" || !context.GetBool("overwrite")))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", path), type == "Folder" ? std::string() : std::string("Pass \"overwrite\": true to replace it, or use asset.write.")).WithData("path", path);
			if (path == context.GetEditor().GetScenePath())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is the open scene", path), "Change it with entity and component commands, then scene.save.");

			context.TouchNewFolders(path);
			context.TouchFile(path);
			if (type == "Folder")
			{
				if (Result<void> created = FileSystem::CreateDirectories(file); created.IsError())
					return CommandError::Make(ErrorCode::IoError, created.GetError());
				return WithShaderInfo(context.AssetInfoForPath(path));
			}

			std::string contents;
			const std::string stem = AssetPath::GetStem(path);
			if (type == "Scene")
			{
				Scene scene(stem);
				EditorContext::PopulateScene(scene, context.GetString("template") == "Empty" ? SceneTemplate::Empty : SceneTemplate::Basic);
				contents = SceneSerializer::Serialize(scene);
			}
			else if (type == "Material")
			{
				MaterialProperties properties;
				if (params.contains("values"))
				{
					if (std::optional<CommandError> applied = MaterialJson::Apply(context, properties, params["values"]))
						return *applied;
				}
				contents = MaterialSerializer::Serialize(properties);
			}
			else if (type == "LuaScript")
			{
				if (params.contains("content"))
					contents = context.GetString("content");
				else
					contents = context.GetString("template") == "Empty" ? std::string("return {}\n") : BehaviourTemplate(stem);
			}
			else if (type == "SurfaceShader")
			{
				contents = params.contains("content") ? context.GetString("content") : SurfaceShaderTemplate(stem, context.GetString("template") == "Empty");
			}
			else if (type == "Prefab")
			{
				if (params.contains("content"))
				{
					Result<Ref<Prefab>> prefab = SceneSerializer::DeserializePrefab(context.GetString("content"));
					if (prefab.IsError())
						return CommandError::Make(ErrorCode::InvalidFile, fmt::format("The content is not a prefab: {}", prefab.GetError()));
					contents = context.GetString("content");
				}
				else
				{
					Ref<Scene> scene = CreateRef<Scene>(stem);
					scene->CreateEntity(stem);
					contents = SceneSerializer::SerializePrefab(Prefab(scene));
				}
			}
			if (std::optional<CommandError> written = WriteProjectFile(context, path, contents))
				return *written;
			return WithShaderInfo(context.AssetInfoForPath(path));
		});

		CommandBuilder(registry, "asset.write", "Write a file")
			.Summary("Writes a text or binary file in the project (a Lua script, a JSON data file, ...), registering or re-importing it.")
			.Description("The usual way to author Lua scripts: write them, check them with lua.check, attach them with lua.attach. Scripts changed while playing apply at the next play.start. `.meta` files and Library/ cannot be written.")
			.Params(Schema::Object()
					.Required("path", Schema::Ref("ProjectPath"))
					.Required("content", Schema::String().MaxLength(48 * 1024 * 1024))
					.Property("encoding", Schema::Enum({ "utf8", "base64" }).Default("utf8"))
					.Property("overwrite", Schema::Boolean().Default(true)))
			.Result(AssetInfoWith({ { "bytes", Schema::Integer() }, { "shader", Schema::Object().AnyProperties().Nullable().Description("Surface shaders (.hlsl): compiled, properties and errors after the write.") } }))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::PathOutsideProject, ErrorCode::ProtectedPath, ErrorCode::InvalidValue, ErrorCode::ReadOnly, ErrorCode::IoError, ErrorCode::ImportFailed })
			.Example("A Lua behaviour", Json{ { "path", "Assets/Scripts/Spinner.lua" }, { "content", "local Spinner = {}\nSpinner.Properties = { speed = 90.0 }\nfunction Spinner:OnUpdate(dt)\n\tself.transform:Rotate(Vec3(0, self.speed * dt, 0))\nend\nreturn Spinner\n" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<std::string> path = context.ResolveProjectPath(context.GetString("path"), ProjectPathScope::Project);
			if (!path)
				return path.GetError();
			if (*path == context.GetEditor().GetScenePath())
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("'{}' is the open scene", *path), "Change it with entity and component commands, then scene.save; or open another scene first.");
			const std::filesystem::path file = Absolute(context, *path);
			if (FileSystem::IsDirectory(file))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' is a folder", *path)).WithData("path", *path);
			if (FileSystem::Exists(file) && !context.GetBool("overwrite"))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", *path), "Pass \"overwrite\": true to replace it.").WithData("path", *path);
			std::string bytes = context.GetString("content");
			if (context.GetString("encoding") == "base64")
			{
				Result<std::vector<uint8_t>> decoded = Base64::Decode(bytes);
				if (decoded.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("content: {}", decoded.GetError())).WithData("field", "content");
				bytes.assign(decoded->begin(), decoded->end());
			}
			context.TouchFile(*path);
			if (std::optional<CommandError> written = WriteProjectFile(context, *path, bytes))
				return *written;
			Json info = WithShaderInfo(context.AssetInfoForPath(*path));
			info["bytes"] = bytes.size();
			return context.Finish(std::move(info));
		});

		CommandBuilder(registry, "asset.read", "Read a file")
			.Summary("Reads a project file (a script, scene, material, data file) as UTF-8 text or base64.")
			.Description("Any file of the project, inside the asset folder or not (README.md, Screenshots/shot.png), except the files the editor manages: Library/ and the project file (ProtectedPath).")
			.Params(Schema::Object()
					.Required("asset", Schema::Ref("AssetRef").Description("An asset reference or the project path of any file."))
					.Property("encoding", Schema::Enum({ "utf8", "base64" }).Default("utf8"))
					.Property("maxBytes", Schema::Integer().Range(1, static_cast<double>(MaxReadBytes)).Default(1048576)))
			.Result(Schema::Object()
					.Required("path", Schema::String())
					.Required("content", Schema::String())
					.Required("encoding", Schema::Enum({ "utf8", "base64" }))
					.Required("size", Schema::Integer())
					.Required("truncated", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::InvalidFile, ErrorCode::ReadOnly, ErrorCode::ProtectedPath, ErrorCode::PathOutsideProject })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<FileTarget> target = ResolveFileTarget(context, params["asset"], ProjectPathScope::Project);
			if (!target)
				return target.GetError();
			if (target->IsFolder)
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is a folder", target->Path), "List it with asset.list.");
			// Only the first maxBytes are read: a huge file is not loaded to return a slice of it.
			const std::filesystem::path file = Absolute(context, target->Path);
			std::error_code sizeError;
			const uintmax_t fileSize = std::filesystem::file_size(file, sizeError);
			if (sizeError)
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot read '{}': {}", target->Path, sizeError.message())).WithData("path", target->Path);
			const size_t size = static_cast<size_t>(fileSize);
			const size_t maxBytes = static_cast<size_t>(context.GetInteger("maxBytes"));
			std::string content(std::min(size, maxBytes), '\0');
			std::ifstream stream(file, std::ios::binary);
			if (!stream || !stream.read(content.data(), static_cast<std::streamsize>(content.size())))
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot read '{}'", target->Path)).WithData("path", target->Path);
			const std::string encoding = context.GetString("encoding");
			if (encoding == "base64")
				content = Base64::Encode(content);
			else
			{
				// A cut may split a UTF-8 sequence: drop it only when it is incomplete.
				if (content.size() < size)
				{
					size_t lead = content.size();
					while (lead > 0 && content.size() - lead < 4 && (static_cast<unsigned char>(content[lead - 1]) & 0xC0) == 0x80)
						lead--;
					if (lead > 0)
					{
						const unsigned char first = static_cast<unsigned char>(content[lead - 1]);
						const size_t expected = first >= 0xF0 ? 4 : first >= 0xE0 ? 3
							: first >= 0xC0                                       ? 2
																				  : 1;
						if (content.size() - (lead - 1) < expected)
							content.resize(lead - 1);
					}
				}
				if (!Unicode::IsValidUTF8(content))
					return CommandError::Make(ErrorCode::InvalidFile, fmt::format("'{}' is not UTF-8 text", target->Path), "Read it with \"encoding\": \"base64\".").WithData("path", target->Path);
			}
			return Json{ { "path", target->Path }, { "content", std::move(content) }, { "encoding", encoding }, { "size", size }, { "truncated", size > maxBytes } };
		});

		CommandBuilder(registry, "asset.rename", "Rename an asset")
			.Summary("Renames a file or folder in place (the extension is kept when the new name has none); handles and references stay valid.")
			.Params(Schema::Object()
					.Required("asset", Schema::Ref("AssetRef").Description("An asset reference or a folder path."))
					.Required("name", Schema::String().MinLength(1).MaxLength(255)))
			.Result(AssetInfoWith({}))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::AlreadyExists, ErrorCode::InvalidValue, ErrorCode::ReadOnly })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<FileTarget> target = ResolveFileTarget(context, params["asset"]);
			if (!target)
				return target.GetError();
			std::string name = context.GetString("name");
			if (!target->IsFolder && AssetPath::GetExtension(name).empty())
				name += AssetPath::GetExtension(target->Path);
			else if (!target->IsFolder && AssetPath::GetExtension(name) != AssetPath::GetExtension(target->Path))
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Renaming '{}' to '{}' would change its type", target->Path, name), "Keep the extension (or leave it out).");
			Expected<std::string> destination = ResolveSiblingName(context, target->Path, name);
			if (!destination)
				return destination.GetError();
			if (*destination == target->Path)
				return context.AssetInfoForPath(*destination);
			if (IsSameOrInsideIgnoringCase(*destination, target->Path))
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Renaming '{}' to '{}' changes only the letter case", target->Path, name), "Rename it to another name first, then to this one.").WithData("field", "name");
			if (FileSystem::Exists(Absolute(context, *destination)))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", *destination)).WithData("path", *destination);
			if (std::optional<CommandError> moved = MoveTarget(context, *target, *destination))
				return *moved;
			return context.AssetInfoForPath(*destination);
		});

		CommandBuilder(registry, "asset.move", "Move assets")
			.Summary("Moves files or folders into another folder (created when missing); handles and references stay valid.")
			.Params(Schema::Object()
					.Required("assets", Schema::Array(Schema::Ref("AssetRef")).MinItems(1).MaxItems(1000))
					.Required("folder", Schema::Ref("ProjectPath")))
			.Result(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetInfo"))))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::AlreadyExists, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath, ErrorCode::ReadOnly, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::string> folder = context.ResolveProjectPath(context.GetString("folder"));
			if (!folder)
				return folder.GetError();
			std::vector<FileTarget> targets;
			std::set<std::string> destinations; // lower case: two sources must not land on one name
			for (const Json& reference : params["assets"])
			{
				Expected<FileTarget> target = ResolveFileTarget(context, reference);
				if (!target)
					return target.GetError();
				if (target->IsFolder && IsSameOrInsideIgnoringCase(*folder, target->Path))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' cannot move into itself", target->Path));
				const std::string destination = *folder + "/" + AssetPath::GetFileName(target->Path);
				if (!destinations.insert(LowerASCII(destination)).second)
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("Two of the assets would both become '{}'", destination)).WithData("path", destination);
				if (destination != target->Path && FileSystem::Exists(Absolute(context, destination)))
					return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", destination)).WithData("path", destination);
				if (std::optional<CommandError> refused = CheckMovable(context, *target, "moved"))
					return *refused;
				targets.push_back(*target);
			}
			std::vector<std::string> moved;
			for (const FileTarget& target : targets)
			{
				const std::string destination = *folder + "/" + AssetPath::GetFileName(target.Path);
				if (destination != target.Path)
				{
					if (std::optional<CommandError> failed = MoveTarget(context, target, destination))
						return *failed;
				}
				moved.push_back(destination);
			}
			return Json{ { "assets", AssetsJson(context, moved) } };
		});

		CommandBuilder(registry, "asset.duplicate", "Duplicate an asset")
			.Summary("Copies an asset file next to the original (\"Name 1.ext\"); the copy gets new handles and the same import settings.")
			.Params(Schema::Object().Required("asset", Schema::Ref("AssetRef")).Property("name", Schema::String().MinLength(1).Description("File name of the copy (default: \"<Name> 1.<ext>\").")))
			.Result(AssetInfoWith({}))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::AlreadyExists, ErrorCode::ReadOnly })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<FileTarget> target = ResolveFileTarget(context, params["asset"]);
			if (!target)
				return target.GetError();
			if (target->IsFolder)
				return CommandError::Make(ErrorCode::InvalidValue, "Folders cannot be duplicated");
			std::string destination;
			if (context.Has("name"))
			{
				std::string name = context.GetString("name");
				if (AssetPath::GetExtension(name).empty())
					name += AssetPath::GetExtension(target->Path);
				else if (AssetPath::GetExtension(name) != AssetPath::GetExtension(target->Path))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("A copy named '{}' would change the type of '{}'", name, target->Path), "Keep the extension (or leave it out).").WithData("field", "name");
				Expected<std::string> resolved = ResolveSiblingName(context, target->Path, name);
				if (!resolved)
					return resolved.GetError();
				destination = std::move(*resolved);
			}
			else
			{
				for (int number = 1; destination.empty() || FileSystem::Exists(Absolute(context, destination)); number++)
					destination = fmt::format("{}{} {}{}", AssetPath::GetDirectory(target->Path), AssetPath::GetStem(target->Path), number, AssetPath::GetExtension(target->Path));
			}
			if (FileSystem::Exists(Absolute(context, destination)))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", destination)).WithData("path", destination);
			context.TouchNewFolders(destination);
			context.TouchFile(destination);
			EditorAssetManager* assets = Assets(context);
			if (assets && target->Handle)
			{
				if (Result<AssetHandle> copy = assets->DuplicateAsset(target->Path, destination); copy.IsError())
					return CommandError::Make(ErrorCode::IoError, copy.GetError());
			}
			else
			{
				std::error_code error;
				std::filesystem::copy_file(Absolute(context, target->Path), Absolute(context, destination), error);
				if (error)
					return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot copy '{}': {}", target->Path, error.message()));
			}
			return context.AssetInfoForPath(destination);
		});

		CommandBuilder(registry, "asset.delete", "Delete assets")
			.Summary("Deletes files or folders (with their .meta files); undo brings them back with the same handles.")
			.Description("Any project file or folder, inside the asset folder or not (Screenshots/), except the asset folder itself, folders holding the open scene, and the files the editor manages: Library/ and the project file (ProtectedPath).")
			.Params(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetRef")).MinItems(1).MaxItems(1000)))
			.Result(Schema::Object().Required("deleted", Schema::Array(Schema::String())))
			.Flags(CommandFlags::Undoable | CommandFlags::Destructive | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::ReadOnly, ErrorCode::NotAllowed, ErrorCode::IoError, ErrorCode::ProtectedPath, ErrorCode::PathOutsideProject })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			std::vector<FileTarget> targets;
			for (const Json& reference : params["assets"])
			{
				Expected<FileTarget> target = ResolveFileTarget(context, reference, ProjectPathScope::Project);
				if (!target)
					return target.GetError();
				targets.push_back(*target);
			}
			Json deleted = Json::array();
			for (const FileTarget& target : targets)
			{
				if (!FileSystem::Exists(Absolute(context, target.Path)))
					continue; // inside a folder deleted before
				if (std::optional<CommandError> failed = DeleteTarget(context, target))
					return *failed;
				deleted.push_back(target.Path);
			}
			return Json{ { "deleted", std::move(deleted) } };
		});

		CommandBuilder(registry, "asset.import", "Import files")
			.Summary("Copies files or a folder from outside the project into an Assets folder and imports them.")
			.Description("For models, textures, audio and fonts made elsewhere. Not undoable (like Unity's imports); delete the result with asset.delete. `.meta` files in the source are not copied.")
			.Params(Schema::Object()
					.Required("source", Schema::String().MinLength(1).Description("Absolute path of a file or folder."))
					.Property("folder", Schema::Ref("ProjectPath").Default("Assets"))
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetInfo"))))
			.Flags(CommandFlags::RequiresProject | CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::AlreadyExists, ErrorCode::ImportFailed, ErrorCode::IoError, ErrorCode::PathOutsideAssets })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::filesystem::path source = FileSystem::FromUTF8(context.GetString("source"));
			std::error_code error;
			if (!source.is_absolute() || !std::filesystem::exists(source, error))
				return CommandError::Make(ErrorCode::NotFound, fmt::format("'{}' does not exist (pass an absolute path)", context.GetString("source"))).WithData("kind", "file").WithData("name", context.GetString("source"));
			Expected<std::string> folder = context.ResolveProjectPath(context.GetString("folder"));
			if (!folder)
				return folder.GetError();
			const std::string target = *folder + "/" + FileSystem::ToUTF8(source.filename());
			if (FileSystem::Exists(Absolute(context, target)) && !context.GetBool("overwrite"))
				return CommandError::Make(ErrorCode::AlreadyExists, fmt::format("'{}' already exists", target), "Pass \"overwrite\": true to replace it.").WithData("path", target);

			std::vector<std::pair<std::filesystem::path, std::string>> files;
			if (std::filesystem::is_directory(source, error))
			{
				for (std::filesystem::recursive_directory_iterator it(source, error), end; !error && it != end; it.increment(error))
				{
					std::error_code typeError;
					if (!it->is_regular_file(typeError) || AssetPath::IsMetaFile(FileSystem::ToUTF8(it->path().filename())))
						continue;
					const std::string relative = AssetPath::ToGenericUTF8(std::filesystem::relative(it->path(), source, typeError));
					files.emplace_back(it->path(), target + "/" + relative);
				}
			}
			else
				files.emplace_back(source, target);

			std::vector<std::string> imported;
			for (const auto& [from, to] : files)
			{
				if (Result<void> folderCreated = FileSystem::CreateDirectories(Absolute(context, to).parent_path()); folderCreated.IsError())
					return CommandError::Make(ErrorCode::IoError, folderCreated.GetError());
				std::filesystem::copy_file(from, Absolute(context, to), std::filesystem::copy_options::overwrite_existing, error);
				if (error)
					return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot copy '{}': {}", FileSystem::ToUTF8(from), error.message())).WithData("path", to);
				if (EditorAssetManager* assets = Assets(context); assets && IsImportable(to))
				{
					if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(to))
					{
						if (Result<void> reimported = assets->ReimportAsset(record->Handle); reimported.IsError())
							return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError()).WithData("path", to);
					}
					else if (Result<AssetHandle> registered = assets->ImportAsset(to); registered.IsError())
						return CommandError::Make(ErrorCode::ImportFailed, registered.GetError()).WithData("path", to);
				}
				imported.push_back(to);
			}
			return Json{ { "assets", AssetsJson(context, imported) } };
		});

		CommandBuilder(registry, "asset.reimport", "Reimport assets")
			.Summary("Imports assets again from their files (after outside changes or for a fresh import).")
			.Params(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetRef")).MinItems(1).MaxItems(1000)))
			.Result(Schema::Object().Required("reimported", Schema::Array(Schema::Ref("AssetInfo"))))
			.Flags(CommandFlags::RequiresProject | CommandFlags::Idempotent | CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::ImportFailed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorAssetManager* assets = Assets(context);
			if (!assets)
				return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only");
			Json reimported = Json::array();
			for (const Json& reference : params["assets"])
			{
				Expected<FileTarget> target = ResolveFileTarget(context, reference);
				if (!target)
					return target.GetError();
				if (!target->Handle)
					return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' is not an asset", target->Path));
				if (Result<void> done = assets->ReimportAsset(target->Handle); done.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, done.GetError()).WithData("path", target->Path);
				reimported.push_back(context.AssetInfo(target->Handle));
			}
			return Json{ { "reimported", std::move(reimported) } };
		});

		CommandBuilder(registry, "asset.getImportSettings", "Get import settings")
			.Summary("Returns an asset's import settings and the importer's schema (names, kinds, defaults, choices, ranges).")
			.Params(Schema::Object().Required("asset", Schema::Ref("AssetRef")))
			.Result(Schema::Object().Required("importer", Schema::String()).Required("importSettings", Schema::Object().AnyProperties()).Required("schema", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::ReadOnly })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<FileTarget> target = ResolveFileTarget(context, params["asset"]);
			if (!target)
				return target.GetError();
			const AssetRecord* record = target->Handle ? AssetManager::GetActive().GetRegistry().FindRecord(target->Handle) : nullptr;
			const AssetImporter* importer = record ? AssetImporterRegistry::FindForFile(record->Path, record->Type) : nullptr;
			if (!record || !importer)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' is not an imported asset", target->Path));
			return Json{ { "importer", std::string(importer->GetName()) }, { "importSettings", ImportSettingsJson(record->Settings) }, { "schema", ImportSettingsSchemaJson(importer->GetSettingsSchema()) } };
		});

		CommandBuilder(registry, "asset.setImportSettings", "Change import settings")
			.Summary("Changes the import settings of an asset, of several or of a folder's (merge patch, PascalCase names from asset.getImportSettings) and re-imports them.")
			.Description("Name exactly one of `asset`, `assets` or `folder`. `folder` takes every asset below it whose importer has all the named settings, and leaves the others alone; `assets` fails when one of them lacks a setting. Nothing changes unless every value is valid for every asset.")
			.Params(Schema::Object()
					.Property("asset", Schema::Ref("AssetRef"))
					.Property("assets", Schema::Array(Schema::Ref("AssetRef")).MinItems(1).MaxItems(1000))
					.Property("folder", Schema::Ref("ProjectPath").Description("A folder below Assets, for example Assets/Textures."))
					.Required("settings", Schema::Object().AnyProperties().MinProperties(1)))
			.Result(Schema::Object()
					.Required("importSettings", Schema::Object().AnyProperties().Description("The settings of the asset, or of the first of several."))
					.Required("updated", Schema::Array(Schema::String()).Description("The files changed.")))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::InvalidParams, ErrorCode::AssetNotFound, ErrorCode::NotFound, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::ImportFailed })
			.Example("A texture as a normal map", Json::parse(R"({"asset":"Assets/Textures/Bricks_N.png","settings":{"Usage":"Normal"}})"))
			.Example("Compress every texture of a folder", Json::parse(R"({"folder":"Assets/Textures","settings":{"Compression":"Normal"}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (static_cast<int>(params.contains("asset")) + static_cast<int>(params.contains("assets")) + static_cast<int>(params.contains("folder")) != 1)
				return CommandError::Make(ErrorCode::InvalidParams, "Name exactly one of asset, assets and folder");
			EditorAssetManager* assets = Assets(context);
			if (!assets)
				return CommandError::Make(ErrorCode::Unsupported, "The project's assets are read-only");
			Expected<std::vector<AssetHandle>> handles = FindImportSettingsTargets(context, params);
			if (!handles)
				return handles.GetError();

			std::vector<ImportSettings> changed;
			for (AssetHandle handle : *handles)
			{
				const AssetRecord* record = assets->GetRegistry().FindRecord(handle);
				const AssetImporter* importer = AssetImporterRegistry::FindForFile(record->Path, record->Type);
				Expected<ImportSettings> merged = MergeImportSettings(*importer, record->Settings, params["settings"]);
				if (!merged)
				{
					CommandError error = merged.GetError();
					return error.WithData("path", record->Path);
				}
				changed.push_back(std::move(*merged));
			}

			Json updated = Json::array();
			for (size_t i = 0; i < changed.size(); i++)
			{
				const AssetHandle handle = (*handles)[i];
				context.TouchImportSettings(handle);
				if (Result<void> applied = assets->SetImportSettings(handle, std::move(changed[i])); applied.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, applied.GetError());
				updated.push_back(assets->GetRegistry().FindRecord(handle)->Path);
			}
			return Json{ { "importSettings", ImportSettingsJson(assets->GetRegistry().FindRecord(handles->front())->Settings) }, { "updated", std::move(updated) } };
		});

		CommandBuilder(registry, "asset.dependencies", "Asset usages")
			.Summary("Lists what uses an asset: assets whose files read it and entities of the open scene that reference it.")
			.Params(Schema::Object().Required("asset", Schema::Ref("AssetRef")))
			.Result(Schema::Object().Required("assets", Schema::Array(Schema::Ref("AssetInfo"))).Required("entities", Schema::Array(Schema::Ref("EntityInfo"))))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AssetHandle> handle = context.ResolveAsset(params["asset"]);
			if (!handle)
				return handle.GetError();
				// The asset and, for a file, its sub-assets.
			std::vector<AssetHandle> handles = { *handle };
			if (const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(*handle))
			{
				for (const SubAssetEntry& sub : record->SubAssets)
					handles.push_back(sub.Handle);
			}
			Json assets = Json::array();
			if (EditorAssetManager* manager = Assets(context))
			{
				for (AssetHandle dependent : manager->GetDependents(*handle))
					assets.push_back(context.AssetInfo(dependent));
			}

			std::function<bool(const Value&)> references = [&](const Value& value) -> bool {
				switch (value.GetType())
				{
					case ValueType::Asset: return std::find(handles.begin(), handles.end(), value.GetAsset().Handle) != handles.end();
					case ValueType::Array: return std::any_of(value.GetArray().begin(), value.GetArray().end(), references);
					case ValueType::Map: return std::any_of(value.GetMap().begin(), value.GetMap().end(), [&](const auto& entry) { return references(entry.second); });
					default: return false;
				}
			};
			Json entities = Json::array();
			Scene& scene = context.GetScene();
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				bool uses = false;
				for (const ComponentInfo* info : ComponentRegistry::GetAll())
				{
					if (uses || !info->IsSerialized() || !info->Has(scene.GetRegistry(), entity.GetHandle()))
						continue;
					uses = references(info->ToValue(info->GetConst(scene.GetRegistry(), entity.GetHandle())));
				}
				if (uses)
					entities.push_back(CommandContext::EntityInfo(entity));
			}
			return Json{ { "assets", std::move(assets) }, { "entities", std::move(entities) } };
		});
	}

}
