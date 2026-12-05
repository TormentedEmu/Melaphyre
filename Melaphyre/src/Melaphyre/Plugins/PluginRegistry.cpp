#include "mppch.h"
#include "PluginRegistry.h"

namespace Melaphyre {

	namespace {

		constexpr size_t MaxActionLength = 64;
		constexpr size_t MaxFunctionNameLength = 128;
		constexpr size_t MaxSchemaLength = 1024 * 1024;

		bool IsLetter(char character)
		{
			return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
		}

		bool IsDigit(char character)
		{
			return character >= '0' && character <= '9';
		}

		std::string_view KindName(PluginEntryKind kind)
		{
			return kind == PluginEntryKind::EditorCommand ? "editor command" : "script function";
		}

		std::string Dump(const nlohmann::json& json)
		{
			// Invalid UTF-8 in strings becomes U+FFFD instead of throwing.
			return json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		}

	}

	PluginCallResult PluginCallResult::Success(nlohmann::json value)
	{
		PluginCallResult result;
		result.Succeeded = true;
		result.Value = std::move(value);
		return result;
	}

	PluginCallResult PluginCallResult::Failure(std::string error, std::string exceptionType)
	{
		PluginCallResult result;
		result.Error = std::move(error);
		result.ExceptionType = std::move(exceptionType);
		return result;
	}

	Result<void> PluginRegistry::ValidateCommandAction(std::string_view action)
	{
		if (action.empty() || action.size() > MaxActionLength)
			return Error("command names have 1 to {} characters (got {})", MaxActionLength, action.size());
		if (action.front() < 'a' || action.front() > 'z')
			return Error("command name '{}' must start with a lowercase letter", action);
		for (const char character : action)
		{
			if (!IsLetter(character) && !IsDigit(character))
				return Error("command name '{}' may contain only letters and digits", action);
		}
		return {};
	}

	Result<void> PluginRegistry::ValidateFunctionName(std::string_view name)
	{
		if (name.empty() || name.size() > MaxFunctionNameLength)
			return Error("function names have 1 to {} characters (got {})", MaxFunctionNameLength, name.size());
		bool segmentStart = true;
		for (const char character : name)
		{
			if (character == '.')
			{
				if (segmentStart)
					return Error("function name '{}' has an empty part (names are identifiers separated by dots)", name);
				segmentStart = true;
				continue;
			}
			const bool valid = IsLetter(character) || character == '_' || (!segmentStart && IsDigit(character));
			if (!valid)
				return Error("function name '{}' may contain only identifiers (letters, digits, '_') separated by dots", name);
			segmentStart = false;
		}
		if (segmentStart)
			return Error("function name '{}' ends with a dot", name);
		return {};
	}

	std::string PluginRegistry::ToCommandSegment(std::string_view pluginName)
	{
		std::string segment;
		for (const char character : pluginName)
		{
			if (IsLetter(character) || (IsDigit(character) && !segment.empty()))
				segment.push_back(character);
		}
		if (segment.empty())
			return "plugin";
		if (segment.front() >= 'A' && segment.front() <= 'Z')
			segment.front() = static_cast<char>(segment.front() - 'A' + 'a');
		return segment;
	}

	Result<nlohmann::json> PluginRegistry::ParseParameterSchema(std::string_view schemaJson)
	{
		if (schemaJson.find_first_not_of(" \t\r\n") == std::string_view::npos)
			return nlohmann::json{ { "type", "object" } };
		if (schemaJson.size() > MaxSchemaLength)
			return Error("the parameter schema is larger than {} bytes", MaxSchemaLength);
		nlohmann::json schema = nlohmann::json::parse(schemaJson, nullptr, false);
		if (schema.is_discarded())
			return Error("the parameter schema is not valid JSON");
		if (!schema.is_object())
			return Error("the parameter schema must be a JSON object (a JSON Schema)");
		const auto type = schema.find("type");
		if (type != schema.end() && (!type->is_string() || type->get<std::string>() != "object"))
			return Error("the parameter schema must describe an object (\"type\": \"object\")");
		return schema;
	}

	Result<void> PluginRegistry::RegisterEditorCommand(std::string_view action, std::string description, std::string_view parameterSchemaJson, int32_t pluginId, std::string pluginName, PluginHandler handler)
	{
		MP_CORE_ASSERT(handler, "RegisterEditorCommand without a handler");
		if (Result<void> valid = ValidateCommandAction(action); valid.IsError())
			return valid;
		Result<nlohmann::json> schema = ParseParameterSchema(parameterSchemaJson);
		if (schema.IsError())
			return Error("command '{}': {}", action, schema.GetError());

		std::string name = fmt::format("plugin.{}.{}", ToCommandSegment(pluginName), action);
		if (const PluginRegistryEntry* existing = Find(PluginEntryKind::EditorCommand, name))
			return Error("the editor command '{}' is already registered by plugin '{}'", name, existing->PluginName);

		PluginRegistryEntry& entry = m_Entries.emplace_back();
		entry.Kind = PluginEntryKind::EditorCommand;
		entry.Name = std::move(name);
		entry.LocalName = std::string(action);
		entry.Description = std::move(description);
		entry.ParameterSchema = std::move(*schema);
		entry.PluginID = pluginId;
		entry.PluginName = std::move(pluginName);
		entry.Handler = std::move(handler);
		m_Revision++;
		return {};
	}

	Result<void> PluginRegistry::RegisterScriptFunction(std::string_view name, std::string description, int32_t pluginId, std::string pluginName, PluginHandler handler)
	{
		MP_CORE_ASSERT(handler, "RegisterScriptFunction without a handler");
		if (Result<void> valid = ValidateFunctionName(name); valid.IsError())
			return valid;
		if (const PluginRegistryEntry* existing = Find(PluginEntryKind::ScriptFunction, name))
			return Error("the script function '{}' is already registered by plugin '{}'", name, existing->PluginName);

		PluginRegistryEntry& entry = m_Entries.emplace_back();
		entry.Kind = PluginEntryKind::ScriptFunction;
		entry.Name = std::string(name);
		entry.LocalName = entry.Name;
		entry.Description = std::move(description);
		entry.PluginID = pluginId;
		entry.PluginName = std::move(pluginName);
		entry.Handler = std::move(handler);
		m_Revision++;
		return {};
	}

	size_t PluginRegistry::UnregisterPlugin(int32_t pluginId)
	{
		const size_t removed = std::erase_if(m_Entries, [pluginId](const PluginRegistryEntry& entry) { return entry.PluginID == pluginId; });
		if (removed > 0)
			m_Revision++;
		return removed;
	}

	void PluginRegistry::Clear()
	{
		if (m_Entries.empty())
			return;
		m_Entries.clear();
		m_Revision++;
	}

	const PluginRegistryEntry* PluginRegistry::FindEditorCommand(std::string_view name) const
	{
		return Find(PluginEntryKind::EditorCommand, name);
	}

	const PluginRegistryEntry* PluginRegistry::FindScriptFunction(std::string_view name) const
	{
		return Find(PluginEntryKind::ScriptFunction, name);
	}

	std::vector<const PluginRegistryEntry*> PluginRegistry::GetEditorCommands() const
	{
		return GetAll(PluginEntryKind::EditorCommand);
	}

	std::vector<const PluginRegistryEntry*> PluginRegistry::GetScriptFunctions() const
	{
		return GetAll(PluginEntryKind::ScriptFunction);
	}

	PluginCallResult PluginRegistry::InvokeEditorCommand(std::string_view name, const nlohmann::json& parameters) const
	{
		if (parameters.is_null())
			return Invoke(PluginEntryKind::EditorCommand, name, nlohmann::json::object());
		if (!parameters.is_object())
			return PluginCallResult::Failure(fmt::format("the parameters of '{}' must be a JSON object", name));
		return Invoke(PluginEntryKind::EditorCommand, name, parameters);
	}

	PluginCallResult PluginRegistry::InvokeScriptFunction(std::string_view name, const nlohmann::json& arguments) const
	{
		if (!arguments.is_array())
			return PluginCallResult::Failure(fmt::format("the arguments of '{}' must be a JSON array", name));
		return Invoke(PluginEntryKind::ScriptFunction, name, arguments);
	}

	const PluginRegistryEntry* PluginRegistry::Find(PluginEntryKind kind, std::string_view name) const
	{
		for (const PluginRegistryEntry& entry : m_Entries)
		{
			if (entry.Kind == kind && entry.Name == name)
				return &entry;
		}
		return nullptr;
	}

	std::vector<const PluginRegistryEntry*> PluginRegistry::GetAll(PluginEntryKind kind) const
	{
		std::vector<const PluginRegistryEntry*> entries;
		for (const PluginRegistryEntry& entry : m_Entries)
		{
			if (entry.Kind == kind)
				entries.push_back(&entry);
		}
		std::sort(entries.begin(), entries.end(), [](const PluginRegistryEntry* a, const PluginRegistryEntry* b) { return a->Name < b->Name; });
		return entries;
	}

	PluginCallResult PluginRegistry::Invoke(PluginEntryKind kind, std::string_view name, const nlohmann::json& arguments) const
	{
		const PluginRegistryEntry* entry = Find(kind, name);
		if (!entry)
			return PluginCallResult::Failure(fmt::format("no plugin has registered the {} '{}'", KindName(kind), name));

		// Copies: the handler may register more entries, which moves m_Entries.
		const PluginHandler handler = entry->Handler;
		const std::string pluginName = entry->PluginName;
		PluginCallResult result = handler(Dump(arguments));
		if (!result.Succeeded && result.Error.empty())
			result.Error = fmt::format("plugin '{}' failed to run '{}'", pluginName, name);
		return result;
	}

}
