#include "mppch.h"
#include "LuaApiRegistry.h"

namespace Melaphyre {

	namespace {

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
				text.remove_prefix(1);
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
				text.remove_suffix(1);
			return text;
		}

		// Splits at `separator` outside parentheses, braces, brackets and string literals.
		std::vector<std::string_view> SplitTopLevel(std::string_view text, char separator)
		{
			std::vector<std::string_view> parts;
			int depth = 0;
			char quote = 0;
			size_t start = 0;
			for (size_t i = 0; i < text.size(); i++)
			{
				const char character = text[i];
				if (quote)
				{
					if (character == quote)
						quote = 0;
					continue;
				}
				if (character == '"' || character == '\'')
					quote = character;
				else if (character == '(' || character == '{' || character == '[' || character == '<')
					depth++;
				else if (character == ')' || character == '}' || character == ']' || character == '>')
					depth--;
				else if (character == separator && depth == 0)
				{
					parts.push_back(text.substr(start, i - start));
					start = i + 1;
				}
			}
			parts.push_back(text.substr(start));
			return parts;
		}

		// Index of the ')' that closes the '(' at `open`, or npos.
		size_t FindClosingParenthesis(std::string_view text, size_t open)
		{
			int depth = 0;
			char quote = 0;
			for (size_t i = open; i < text.size(); i++)
			{
				const char character = text[i];
				if (quote)
				{
					if (character == quote)
						quote = 0;
					continue;
				}
				if (character == '"' || character == '\'')
					quote = character;
				else if (character == '(')
					depth++;
				else if (character == ')' && --depth == 0)
					return i;
			}
			return std::string_view::npos;
		}

		Result<LuaApiSignature> ParseSignature(std::string_view text)
		{
			text = Trim(text);
			if (text.empty() || text.front() != '(')
				return Error("signature '{}' must start with '('", text);
			const size_t close = FindClosingParenthesis(text, 0);
			if (close == std::string_view::npos)
				return Error("signature '{}' has no closing ')'", text);

			LuaApiSignature signature;
			const std::string_view parameters = Trim(text.substr(1, close - 1));
			if (!parameters.empty())
			{
				for (std::string_view parameter : SplitTopLevel(parameters, ','))
				{
					parameter = Trim(parameter);
					const size_t colon = parameter.find(':');
					std::string_view name = Trim(parameter.substr(0, colon));
					std::string_view type = colon == std::string_view::npos ? std::string_view("any") : Trim(parameter.substr(colon + 1));
					LuaApiParameter& entry = signature.Parameters.emplace_back();
					if (!name.empty() && name.back() == '?')
					{
						entry.Optional = true;
						name.remove_suffix(1);
					}
					if (name.empty() || type.empty())
						return Error("signature '{}' has an empty parameter name or type", text);
					entry.Name = std::string(name);
					entry.Type = std::string(type);
				}
			}

			std::string_view rest = Trim(text.substr(close + 1));
			if (!rest.empty())
			{
				if (rest.front() != ':')
					return Error("signature '{}': expected ':' before the return types", text);
				for (std::string_view type : SplitTopLevel(rest.substr(1), ','))
				{
					type = Trim(type);
					if (type.empty())
						return Error("signature '{}' has an empty return type", text);
					signature.Returns.emplace_back(type);
				}
			}
			return signature;
		}

	}

	LuaApiType& LuaApiRegistry::AddType(std::string_view name, LuaApiTypeKind kind, std::string_view description)
	{
		for (LuaApiType& type : m_Types)
		{
			if (type.Name == name)
				return type;
		}
		LuaApiType& type = m_Types.emplace_back();
		type.Name = std::string(name);
		type.Kind = kind;
		type.Description = std::string(description);
		if (kind == LuaApiTypeKind::Enum)
			type.CoverageId = AllocateCoverageId(type.Name);
		return type;
	}

	size_t LuaApiRegistry::AddMember(LuaApiMember member)
	{
		const std::string key = member.Owner + "." + member.Name;
		MP_CORE_ASSERT(!m_MemberIndex.contains(key), "Lua API member '{}' is registered twice", key);
		MP_CORE_ASSERT(!member.Description.empty(), "Lua API member '{}' has no description", key);
		// Plain fields and callbacks are not engine code that runs when used: nothing to count.
		if (member.Kind != LuaApiKind::Field && member.Kind != LuaApiKind::Callback)
			member.CoverageId = AllocateCoverageId(key);
		if (member.Kind == LuaApiKind::Property && !member.ReadOnly)
			member.WriteCoverageId = AllocateCoverageId(key + " (write)");
		const size_t index = m_Members.size();
		m_Members.push_back(std::move(member));
		m_MemberIndex.emplace(key, index);
		return index;
	}

	const LuaApiType* LuaApiRegistry::FindType(std::string_view name) const
	{
		for (const LuaApiType& type : m_Types)
		{
			if (type.Name == name)
				return &type;
		}
		return nullptr;
	}

	const LuaApiMember* LuaApiRegistry::FindMember(std::string_view owner, std::string_view name) const
	{
		auto it = m_MemberIndex.find(fmt::format("{}.{}", owner, name));
		return it != m_MemberIndex.end() ? &m_Members[it->second] : nullptr;
	}

	uint32_t LuaApiRegistry::AllocateCoverageId(std::string label)
	{
		m_CoverageLabels.push_back(std::move(label));
		return static_cast<uint32_t>(m_CoverageLabels.size() - 1);
	}

	void LuaApiRegistry::AddNativeTypeName(std::string nativeName, std::string luaName)
	{
		if (nativeName.empty() || nativeName == luaName)
			return;
		auto position = std::find_if(m_NativeTypeNames.begin(), m_NativeTypeNames.end(), [&](const auto& entry) { return entry.first.size() < nativeName.size(); });
		m_NativeTypeNames.emplace(position, std::move(nativeName), std::move(luaName));
	}

	std::string LuaApiRegistry::MapNativeTypeNames(std::string_view message) const
	{
		std::string result(message);
		for (const auto& [nativeName, luaName] : m_NativeTypeNames)
		{
			for (size_t position = result.find(nativeName); position != std::string::npos; position = result.find(nativeName, position + luaName.size()))
				result.replace(position, nativeName.size(), luaName);
		}
		return result;
	}

	Result<std::vector<LuaApiSignature>> LuaApiRegistry::ParseSignatures(std::string_view text)
	{
		std::vector<LuaApiSignature> signatures;
		for (std::string_view part : SplitTopLevel(text, ';'))
		{
			Result<LuaApiSignature> signature = ParseSignature(part);
			if (signature.IsError())
				return Error(signature.GetError());
			signatures.push_back(std::move(signature).GetValue());
		}
		return signatures;
	}

}
