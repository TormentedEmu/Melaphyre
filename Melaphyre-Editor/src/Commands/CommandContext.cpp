#include "CommandContext.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace Melaphyre {

	namespace {

		std::string ToLowerASCII(std::string_view text)
		{
			std::string lower(text);
			std::transform(lower.begin(), lower.end(), lower.begin(), [](char character) { return StringUtils::ToLowerASCII(character); });
			return lower;
		}

		// Why a normalized project path cannot be used safely on every OS, if it cannot. Windows
		// drops a trailing dot or space and reads ':' as a stream name, so "Library./x" or
		// "a.meta::$DATA" would reach protected files; device names open devices.
		std::optional<std::string> FindInvalidPathSegment(std::string_view path)
		{
			size_t start = 0;
			while (start <= path.size())
			{
				const size_t end = std::min(path.find('/', start), path.size());
				const std::string_view segment = path.substr(start, end - start);
				for (const char character : segment)
				{
					const unsigned char code = static_cast<unsigned char>(character);
					if (code < 0x20 || code == 0x7F)
						return fmt::format("'{}' contains a control character", segment);
					if (std::string_view(":*?\"<>|").find(character) != std::string_view::npos)
						return fmt::format("'{}' contains '{}'", segment, character);
				}
				if (!segment.empty() && (segment.back() == '.' || segment.back() == ' '))
					return fmt::format("'{}' ends with a dot or a space", segment);
				const std::string stem = ToLowerASCII(segment.substr(0, segment.find('.')));
				static constexpr std::string_view DeviceNames[] = { "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9" };
				if (std::find(std::begin(DeviceNames), std::end(DeviceNames), stem) != std::end(DeviceNames))
					return fmt::format("'{}' is a reserved device name", segment);
				start = end + 1;
			}
			return std::nullopt;
		}

		// An absolute path or one with a ".." segment: it names something outside the project.
		bool LeavesProject(std::string_view path)
		{
			if (path.empty())
				return false;
			if (path.front() == '/' || path.front() == '\\' || (path.size() >= 2 && path[1] == ':'))
				return true;
			size_t start = 0;
			while (start <= path.size())
			{
				const size_t end = std::min(path.find_first_of("/\\", start), path.size());
				if (path.substr(start, end - start) == "..")
					return true;
				start = end + 1;
			}
			return false;
		}

		bool IsDigits(std::string_view text)
		{
			return !text.empty() && std::all_of(text.begin(), text.end(), [](char character) { return character >= '0' && character <= '9'; });
		}

		std::optional<uint64_t> ParseID(std::string_view text)
		{
			uint64_t value = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return value;
		}

		std::vector<std::string> SplitPath(std::string_view path)
		{
			std::vector<std::string> segments;
			size_t start = 0;
			while (start <= path.size())
			{
				const size_t slash = path.find('/', start);
				const size_t end = slash == std::string_view::npos ? path.size() : slash;
				segments.emplace_back(path.substr(start, end - start));
				if (slash == std::string_view::npos)
					break;
				start = slash + 1;
			}
			return segments;
		}

		Json Candidates(const std::vector<Entity>& entities)
		{
			Json candidates = Json::array();
			for (size_t i = 0; i < entities.size() && i < 10; i++)
				candidates.push_back(CommandContext::EntityInfo(entities[i]));
			return candidates;
		}

	}

	CommandContext::CommandContext(CommandRegistry& registry, EditorContext& editor, const CommandSpec& specification, const CommandOptions& options, const Json& params, UndoTransaction* transaction)
		: m_Registry(registry), m_Editor(editor), m_Specification(specification), m_Options(options), m_Params(params), m_Transaction(transaction)
	{
	}

	Scene& CommandContext::GetScene()
	{
		return m_Editor.GetActiveScene();
	}

	bool CommandContext::IsTransient() const
	{
		return m_Editor.IsPlaying();
	}

	const Json& CommandContext::Param(std::string_view name) const
	{
		if (const Json* value = JsonUtils::Find(m_Params, name))
			return *value;
		return m_Specification.Params.GetPropertyDefault(name);
	}

	bool CommandContext::Has(std::string_view name) const
	{
		return JsonUtils::Find(m_Params, name) != nullptr;
	}

	std::string CommandContext::GetString(std::string_view name) const
	{
		const Json& value = Param(name);
		return value.is_string() ? value.get<std::string>() : std::string();
	}

	bool CommandContext::GetBool(std::string_view name) const
	{
		const Json& value = Param(name);
		return value.is_boolean() && value.get<bool>();
	}

	int64_t CommandContext::GetInteger(std::string_view name) const
	{
		const Json& value = Param(name);
		if (value.is_number_unsigned())
		{
			const uint64_t number = value.get<uint64_t>();
			return number > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ? std::numeric_limits<int64_t>::max() : static_cast<int64_t>(number);
		}
		if (value.is_number_integer())
			return value.get<int64_t>();
		if (value.is_number_float())
		{
			// Clamped: casting an out-of-range double is undefined behaviour.
			const double number = value.get<double>();
			if (!std::isfinite(number))
				return 0;
			if (number >= 9.2233720368547758e18)
				return std::numeric_limits<int64_t>::max();
			if (number <= -9.2233720368547758e18)
				return std::numeric_limits<int64_t>::min();
			return static_cast<int64_t>(number);
		}
		return 0;
	}

	double CommandContext::GetNumber(std::string_view name) const
	{
		const Json& value = Param(name);
		return value.is_number() ? value.get<double>() : 0.0;
	}

	void CommandContext::Touch(Entity entity)
	{
		if (m_Transaction && entity.IsValid())
			m_Transaction->TouchEntity(*entity.GetScene(), entity.GetUUID());
	}

	void CommandContext::TouchSubtree(Entity root)
	{
		if (m_Transaction && root.IsValid())
			m_Transaction->TouchEntitySubtree(*root.GetScene(), root.GetUUID());
	}

	void CommandContext::MarkCreatedSubtree(Entity root)
	{
		if (!m_Transaction || !root.IsValid())
			return;
		m_Transaction->MarkCreated(root.GetUUID());
		for (const Entity& child : root.GetChildren())
			MarkCreatedSubtree(child);
	}

	void CommandContext::TouchFile(const std::string& relativePath)
	{
		if (m_Transaction)
			m_Transaction->TouchFile(m_Editor, relativePath);
	}

	void CommandContext::TouchNewFolders(const std::string& relativePath)
	{
		if (!m_Transaction)
			return;
		// Walk up from the parent folder to the first one that exists.
		std::vector<std::string> missing;
		for (std::string folder = AssetPath::GetDirectory(relativePath); !folder.empty();)
		{
			folder.pop_back(); // the trailing '/'
			if (FileSystem::Exists(AssetPath::ToAbsolute(m_Editor.GetProjectDirectory(), folder)))
				break;
			missing.push_back(folder);
			folder = AssetPath::GetDirectory(folder);
		}
		for (const std::string& folder : missing)
			m_Transaction->TouchFile(m_Editor, folder);
	}

	void CommandContext::TouchImportSettings(AssetHandle handle)
	{
		if (!m_Transaction)
			return;
		if (EditorAssetManager* assets = m_Editor.GetAssetManager())
		{
			if (const AssetRecord* record = assets->GetRegistry().FindOwner(handle))
				m_Transaction->TouchImportSettings(record->Handle, record->Settings);
		}
	}

	void CommandContext::TouchProjectSettings()
	{
		if (m_Transaction && m_Editor.GetProject())
			m_Transaction->TouchProjectSettings(m_Editor.GetProject()->GetSettings());
	}

	CommandError CommandContext::EntityNotFound(std::string_view reference, std::string message)
	{
		// Close names, for "did you mean".
		std::vector<std::string> names;
		std::vector<Entity> entities = GetScene().GetEntitiesInHierarchyOrder();
		for (const Entity& entity : entities)
			names.push_back(entity.GetName());
		const std::string_view lastSegment = reference.substr(reference.rfind('/') == std::string_view::npos ? 0 : reference.rfind('/') + 1);
		const std::vector<std::string> close = Suggestions::Find(lastSegment, names, 5);

		Json suggestions = Json::array();
		for (const std::string& name : close)
		{
			for (const Entity& entity : entities)
			{
				if (entity.GetName() == name)
				{
					suggestions.push_back(EntityInfo(entity));
					break;
				}
			}
		}
		std::string hint = "Use entity.find or scene.get to look entities up; ids from earlier results always work.";
		if (!suggestions.empty())
			hint = fmt::format("Did you mean '{}' (id \"{}\")? {}", suggestions.front()["name"].get<std::string>(), suggestions.front()["id"].get<std::string>(), hint);
		return CommandError::Make(ErrorCode::EntityNotFound, std::move(message), std::move(hint)).WithData("ref", std::string(reference)).WithData("suggestions", std::move(suggestions));
	}

	Expected<Entity> CommandContext::ResolveEntity(const Json& reference)
	{
		std::string text;
		if (reference.is_string())
			text = reference.get<std::string>();
		else if (reference.is_number_unsigned() || (reference.is_number_integer() && reference.get<int64_t>() > 0))
			text = std::to_string(reference.get<uint64_t>());
		else
			return CommandError::Make(ErrorCode::InvalidParams, fmt::format("An entity reference must be a string, got {}", reference.type_name()), "Pass an id string, \"/Parent/Child\" or a unique name.");

		if (text.empty())
			return CommandError::Make(ErrorCode::InvalidParams, "An entity reference is empty");
		if (IsDigits(text))
		{
			const std::optional<uint64_t> id = ParseID(text);
			if (id)
			{
				if (Entity entity = GetScene().GetEntityByUUID(*id); entity.IsValid())
					return entity;
			}
			// An all-digit string may still be a name ("2048").
			Expected<Entity> named = ResolveEntityName(text);
			if (named.IsOk())
				return named;
			return EntityNotFound(text, fmt::format("No entity has the id {}", text));
		}
		if (text.front() == '/')
			return ResolveEntityPath(text);
		return ResolveEntityName(text);
	}

	Expected<Entity> CommandContext::ResolveEntityName(std::string_view name)
	{
		std::vector<Entity> matches;
		for (const Entity& entity : GetScene().GetEntitiesInHierarchyOrder())
		{
			if (entity.GetName() == name)
				matches.push_back(entity);
		}
		if (matches.size() == 1)
			return matches.front();
		if (matches.empty())
			return EntityNotFound(name, fmt::format("Entity '{}' not found", name));
		return CommandError::Make(ErrorCode::AmbiguousReference, fmt::format("{} entities are named '{}'", matches.size(), name), "Use an id from data.candidates, or an absolute path such as \"/Parent/Child\".")
			.WithData("ref", std::string(name))
			.WithData("candidates", Candidates(matches));
	}

	Expected<Entity> CommandContext::ResolveEntityPath(std::string_view path)
	{
		const std::vector<std::string> segments = SplitPath(path.substr(1));
		Scene& scene = GetScene();
		std::vector<Entity> level;
		for (UUID root : scene.GetRootEntities())
			level.push_back(scene.GetEntityByUUID(root));

		Entity current;
		for (size_t i = 0; i < segments.size(); i++)
		{
			const std::string& segment = segments[i];
			if (segment.empty())
				return CommandError::Make(ErrorCode::InvalidParams, fmt::format("The entity path '{}' has an empty segment", path));
			std::vector<Entity> matches;
			for (const Entity& candidate : level)
			{
				if (candidate.IsValid() && candidate.GetName() == segment)
					matches.push_back(candidate);
			}
			if (matches.empty())
				return EntityNotFound(path, fmt::format("Entity path '{}' not found: no '{}' under '{}'", path, segment, i == 0 ? std::string("/") : EntityPath(current)));
			if (matches.size() > 1)
				return CommandError::Make(ErrorCode::AmbiguousReference, fmt::format("The entity path '{}' is ambiguous: {} entities are named '{}' there", path, matches.size(), segment), "Use an id from data.candidates.")
					.WithData("ref", std::string(path))
					.WithData("candidates", Candidates(matches));
			current = matches.front();
			level = current.GetChildren();
		}
		return current;
	}

	Expected<std::vector<Entity>> CommandContext::ResolveEntities(const Json& references)
	{
		std::vector<Entity> entities;
		if (!references.is_array())
			return CommandError::Make(ErrorCode::InvalidParams, "Expected an array of entity references");
		for (const Json& reference : references)
		{
			Expected<Entity> entity = ResolveEntity(reference);
			if (!entity)
				return entity.GetError();
			if (std::find(entities.begin(), entities.end(), *entity) == entities.end())
				entities.push_back(*entity);
		}
		return entities;
	}

	Expected<AssetHandle> CommandContext::ResolveAsset(const Json& reference, AssetType expected)
	{
		if (!reference.is_string() && !reference.is_number_unsigned())
			return CommandError::Make(ErrorCode::InvalidParams, fmt::format("An asset reference must be a string, got {}", reference.type_name()), "Pass a path such as \"Assets/Materials/Red.mat\", \"Builtin/Cube\" or a handle string.");
		const std::string text = reference.is_string() ? reference.get<std::string>() : std::to_string(reference.get<uint64_t>());
		AssetManagerBase& assets = AssetManager::GetActive();

		AssetHandle handle = 0;
		if (IsDigits(text))
		{
			const std::optional<uint64_t> value = ParseID(text);
			if (!value || !assets.IsAssetHandleValid(*value))
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("No asset has the handle {}", text), "Use asset.list or asset.find to look assets up.").WithData("ref", text);
			handle = *value;
		}
		else if (text.starts_with(BuiltinAssets::ReferencePrefix))
		{
			const BuiltinAssetInfo* builtin = BuiltinAssets::Find(text);
			if (!builtin)
			{
				std::vector<std::string> names;
				for (const BuiltinAssetInfo& info : BuiltinAssets::GetAll())
					names.push_back(std::string(BuiltinAssets::ReferencePrefix) + std::string(info.Name));
				const std::vector<std::string> close = Suggestions::Find(text, names, 5, 4);
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("There is no built-in asset '{}'", text), close.empty() ? fmt::format("Built-in assets: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
					.WithData("ref", text)
					.WithData("suggestions", close);
			}
			handle = builtin->Handle;
		}
		else
		{
			const AssetReferenceParts parts = AssetPath::SplitReference(text);
			Result<std::string> normalized = AssetPath::Normalize(parts.FilePart);
			if (normalized.IsError())
				return CommandError::Make(ErrorCode::PathOutsideProject, fmt::format("'{}' is not a project-relative path: {}", text, normalized.GetError())).WithData("path", text);
			const AssetRecord* record = assets.GetRegistry().FindByExactPath(*normalized);
			if (!record)
			{
				std::vector<std::string> paths;
				for (const AssetRecord* candidate : assets.GetRegistry().GetRecords())
					paths.push_back(candidate->Path);
				std::vector<std::string> close = Suggestions::Find(*normalized, paths, 5, 3);
				if (close.empty())
				{
					// Same file name in another folder.
					for (const std::string& candidate : paths)
					{
						if (close.size() < 5 && AssetPath::GetFileName(candidate) == AssetPath::GetFileName(*normalized))
							close.push_back(candidate);
					}
				}
				std::string hint = close.empty() ? std::string("Use asset.list to see the project's assets (paths are case-sensitive).") : fmt::format("Did you mean {}? Paths are case-sensitive.", Suggestions::Join(close));
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("Asset '{}' not found", text), std::move(hint)).WithData("ref", text).WithData("suggestions", close);
			}
			std::string exact = *normalized;
			if (!parts.SubAssetPart.empty())
				exact += "#" + parts.SubAssetPart;
			Result<AssetHandle> resolved = assets.ResolveReference(exact, expected);
			if (resolved.IsError() && expected != AssetType::None)
			{
				// The asset exists but has another type: say so.
				if (Result<AssetHandle> other = assets.ResolveReference(exact, AssetType::None); other.IsOk())
					resolved = *other;
			}
			if (resolved.IsError())
			{
				std::vector<std::string> subAssets;
				for (const SubAssetEntry& entry : record->SubAssets)
					subAssets.push_back(fmt::format("{}#{} ({} '{}')", record->Path, entry.Key, AssetTypeToString(entry.Type), entry.Name));
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("Asset '{}' not found: {}", text, resolved.GetError()), subAssets.empty() ? std::string() : fmt::format("Its sub-assets: {}", Suggestions::Join(subAssets)))
					.WithData("ref", text);
			}
			handle = *resolved;
		}

		if (expected != AssetType::None)
		{
			const AssetType actual = assets.GetAssetType(handle);
			if (actual != expected)
				return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("'{}' is a {}, expected a {}", text, AssetTypeToString(actual), AssetTypeToString(expected)))
					.WithData("expected", std::string(AssetTypeToString(expected)))
					.WithData("actual", std::string(AssetTypeToString(actual)));
		}
		return handle;
	}

	Expected<std::string> CommandContext::ResolveProjectPath(const std::string& path, ProjectPathScope scope)
	{
		if (!m_Editor.HasProject())
			return CommandError::Make(ErrorCode::NoProject, "No project is open");
		Result<std::string> normalized = AssetPath::Normalize(path);
		if (normalized.IsError())
		{
			// Leaving the project (absolute, "..") is one thing; naming no file at all ("", ".") another.
			const ErrorCode code = LeavesProject(path) ? ErrorCode::PathOutsideProject : ErrorCode::InvalidValue;
			return CommandError::Make(code, fmt::format("'{}' is not a project-relative path: {}", path, normalized.GetError()), "Paths are relative to the project folder with '/' separators, for example \"Assets/Scripts/Player.lua\".").WithData("path", path);
		}
		const std::string& result = *normalized;
		if (std::optional<std::string> invalid = FindInvalidPathSegment(result))
			return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is not a usable project path: {}", path, *invalid), "Use plain names: no control characters, no ':*?\"<>|', no trailing dot or space, no device names such as CON or NUL.").WithData("path", path);
		if (std::optional<CommandError> protectedPath = CheckProtectedPath(result))
			return *protectedPath;
		if (ToLowerASCII(result).ends_with(".meta"))
			return CommandError::Make(ErrorCode::ReadOnly, fmt::format("'{}' is a .meta file, which the editor maintains", result), "Change import settings with asset.setImportSettings.").WithData("target", result);
		if (scope == ProjectPathScope::Assets)
		{
			const std::string prefix = AssetPath::ToGenericUTF8(m_Editor.GetProject()->GetSettings().AssetDirectory);
			if (result != prefix && !result.starts_with(prefix + "/"))
				return CommandError::Make(ErrorCode::PathOutsideAssets, fmt::format("'{}' is not inside the {} folder, where assets live", result, prefix), fmt::format("Use a path such as \"{}/...\".", prefix)).WithData("path", result);
		}
		return result;
	}

	std::optional<CommandError> CommandContext::CheckProtectedPath(const std::string& relativePath) const
	{
		if (!m_Editor.HasProject())
			return std::nullopt;
		// Case-insensitive: Windows and macOS file systems are.
		const std::string lower = ToLowerASCII(relativePath);
		if (lower == "library" || lower.starts_with("library/"))
		{
			return CommandError::Make(ErrorCode::ProtectedPath, fmt::format("'{}' is inside Library/, the editor's private caches, session and lock", relativePath))
				.WithData("path", relativePath)
				.WithData("reason", "library");
		}
		if (lower == ToLowerASCII(FileSystem::ToUTF8(m_Editor.GetProject()->GetProjectFile().filename())))
		{
			return CommandError::Make(ErrorCode::ProtectedPath, fmt::format("'{}' is the project file", relativePath), "Read and change it with project.getSettings and project.setSettings.")
				.WithData("path", relativePath)
				.WithData("reason", "projectFile");
		}
		return std::nullopt;
	}

	std::string CommandContext::EntityPath(Entity entity)
	{
		std::vector<std::string> names;
		for (Entity current = entity; current.IsValid() && names.size() < 1000; current = current.GetParent())
			names.push_back(current.GetName());
		std::string path;
		for (auto it = names.rbegin(); it != names.rend(); ++it)
			path += "/" + *it;
		return path;
	}

	Json CommandContext::EntityInfo(Entity entity)
	{
		Json info = Json::object();
		info["id"] = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		info["name"] = entity.GetName();
		info["path"] = EntityPath(entity);
		return info;
	}

	Json CommandContext::AssetInfo(AssetHandle handle) const
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		AssetManagerBase& assets = AssetManager::GetActive();
		Json info = Json::object();
		info["handle"] = std::to_string(static_cast<uint64_t>(handle));
		info["path"] = assets.GetReferenceText(handle);
		info["type"] = std::string(AssetTypeToString(assets.GetAssetType(handle)));
		return info;
	}

	Json CommandContext::AssetInfoForPath(const std::string& relativePath) const
	{
		Json info = Json::object();
		info["handle"] = nullptr;
		info["path"] = relativePath;
		const std::filesystem::path file = AssetPath::ToAbsolute(m_Editor.GetProjectDirectory(), relativePath);
		if (FileSystem::IsDirectory(file))
		{
			info["type"] = "Folder";
			return info;
		}
		if (const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindByExactPath(relativePath))
		{
			info["handle"] = std::to_string(static_cast<uint64_t>(record->Handle));
			info["type"] = std::string(AssetTypeToString(record->Type));
			return info;
		}
		info["type"] = "File";
		return info;
	}

	Json CommandContext::Finish(Json result) const
	{
		if (IsTransient() && !m_Specification.HasFlag(CommandFlags::ReadOnly) && result.is_object())
			result["transient"] = true;
		return result;
	}

}
