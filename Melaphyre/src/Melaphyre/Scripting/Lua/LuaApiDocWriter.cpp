#include "mppch.h"
#include "LuaApiDocWriter.h"

#include "Melaphyre/Scripting/Lua/LuaApiRegistry.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view Header = "---@meta melaphyre\n"
											"-- Melaphyre Lua API annotations for the Lua Language Server (LuaLS / EmmyLua).\n"
											"-- Generated from the engine's API registry: do not edit. Regenerate with\n"
											"--   Melaphyre-Tests --no-skip --test-case=\"Scripting: write the generated Lua API files\"\n";

		std::vector<const LuaApiMember*> MembersOf(const LuaApiRegistry& registry, std::string_view owner)
		{
			std::vector<const LuaApiMember*> members;
			for (const LuaApiMember& member : registry.GetMembers())
			{
				if (member.Owner == owner)
					members.push_back(&member);
			}
			return members;
		}

		// Description lines as LuaLS comments ("---text").
		void WriteDescription(std::string& out, std::string_view description)
		{
			size_t start = 0;
			while (start <= description.size())
			{
				const size_t end = description.find('\n', start);
				const std::string_view line = description.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
				out += fmt::format("---{}\n", line);
				if (end == std::string_view::npos)
					break;
				start = end + 1;
			}
		}

		std::string SingleLine(std::string_view text)
		{
			std::string line(text);
			std::replace(line.begin(), line.end(), '\n', ' ');
			return line;
		}

		std::string ParameterList(const LuaApiSignature& signature)
		{
			std::string list;
			for (const LuaApiParameter& parameter : signature.Parameters)
			{
				if (!list.empty())
					list += ", ";
				list += parameter.Name;
			}
			return list;
		}

		// fun(a: number, b?: Vec3): number
		std::string FunctionType(const LuaApiSignature& signature, std::string_view self)
		{
			std::string text = "fun(";
			bool first = true;
			if (!self.empty())
			{
				text += fmt::format("self: {}", self);
				first = false;
			}
			for (const LuaApiParameter& parameter : signature.Parameters)
			{
				if (!first)
					text += ", ";
				first = false;
				text += fmt::format("{}{}: {}", parameter.Name, parameter.Optional ? "?" : "", parameter.Type);
			}
			text += ")";
			for (size_t i = 0; i < signature.Returns.size(); i++)
				text += (i == 0 ? ": " : ", ") + signature.Returns[i];
			return text;
		}

		std::string OperatorName(std::string_view name)
		{
			if (name == "__add")
				return "add";
			if (name == "__sub")
				return "sub";
			if (name == "__mul")
				return "mul";
			if (name == "__div")
				return "div";
			if (name == "__unm")
				return "unm";
			return {};
		}

		void WriteFunction(std::string& out, const LuaApiMember& member, std::string_view table, char separator, const std::vector<std::string>& extraOverloads = {})
		{
			WriteDescription(out, member.Description);
			const LuaApiSignature empty;
			const LuaApiSignature& main = member.Signatures.empty() ? empty : member.Signatures.front();
			for (const LuaApiParameter& parameter : main.Parameters)
				out += fmt::format("---@param {}{} {}\n", parameter.Name, parameter.Optional ? "?" : "", parameter.Type);
			for (const std::string& type : main.Returns)
				out += fmt::format("---@return {}\n", type);
			const std::string self = separator == ':' ? member.Owner : std::string();
			for (size_t i = 1; i < member.Signatures.size(); i++)
				out += fmt::format("---@overload {}\n", FunctionType(member.Signatures[i], self));
			for (const std::string& overload : extraOverloads)
				out += fmt::format("---@overload {}\n", overload);
			if (table.empty())
				out += fmt::format("function {}({}) end\n\n", member.Name, ParameterList(main));
			else
				out += fmt::format("function {}{}{}({}) end\n\n", table, separator, member.Name, ParameterList(main));
		}

		std::string FieldLine(const LuaApiMember& member)
		{
			std::string description = SingleLine(member.Description);
			if (member.Kind == LuaApiKind::Property && member.ReadOnly)
				description += " (read-only)";
			if (member.Kind == LuaApiKind::Constant)
				description += " (constant)";
			return fmt::format("---@field {} {} {}\n", member.Name, member.Type, description);
		}

		// The Lua class names of the component types, for GetComponent/AddComponent overloads.
		std::vector<std::pair<std::string, std::string>> ComponentClasses(const LuaApiRegistry& registry)
		{
			std::vector<std::pair<std::string, std::string>> classes;
			for (const LuaApiType& type : registry.GetTypes())
			{
				if (type.Kind != LuaApiTypeKind::Component)
					continue;
				const std::string_view suffix = "Component";
				std::string componentName = type.Name;
				// Components renamed because their name is another Lua type (Transform -> TransformComponent).
				if (componentName.size() > suffix.size() && componentName.ends_with(suffix) && registry.FindType(componentName.substr(0, componentName.size() - suffix.size())))
					componentName.resize(componentName.size() - suffix.size());
				classes.emplace_back(componentName, type.Name);
			}
			return classes;
		}

		void WriteClass(std::string& out, const LuaApiRegistry& registry, const LuaApiType& type)
		{
			const std::vector<const LuaApiMember*> members = MembersOf(registry, type.Name);
			WriteDescription(out, type.Description);
			out += type.Kind == LuaApiTypeKind::Component ? fmt::format("---@class {} : Component\n", type.Name) : fmt::format("---@class {}\n", type.Name);
			for (const LuaApiMember* member : members)
			{
				switch (member->Kind)
				{
					case LuaApiKind::Property:
					case LuaApiKind::Constant:
					case LuaApiKind::Field: out += FieldLine(*member); break;
					case LuaApiKind::Callback:
						out += fmt::format("---@field {}? {} {}\n", member->Name, FunctionType(member->Signatures.empty() ? LuaApiSignature() : member->Signatures.front(), type.Name), SingleLine(member->Description));
						break;
					case LuaApiKind::Operator:
					{
						const std::string name = OperatorName(member->Name);
						if (name.empty())
							break;
						for (const LuaApiSignature& signature : member->Signatures)
						{
							const std::string result = signature.Returns.empty() ? std::string("nil") : signature.Returns.front();
							if (signature.Parameters.empty())
								out += fmt::format("---@operator {}: {}\n", name, result);
							else
								out += fmt::format("---@operator {}({}): {}\n", name, signature.Parameters.front().Type, result);
						}
						break;
					}
					case LuaApiKind::Constructor:
						for (const LuaApiSignature& signature : member->Signatures)
							out += fmt::format("---@overload {}\n", FunctionType(signature, {}));
						break;
					default: break;
				}
			}
			// Component classes, table shapes and Behaviour are not globals.
			const bool global = type.Kind == LuaApiTypeKind::Class && type.Name != "Behaviour";
			out += global ? fmt::format("{} = {{}}\n\n", type.Name) : fmt::format("local {} = {{}}\n\n", type.Name);

			for (const LuaApiMember* member : members)
			{
				if (member->Kind != LuaApiKind::Function && member->Kind != LuaApiKind::Method)
					continue;
				std::vector<std::string> overloads;
				if (type.Name == "Entity" && (member->Name == "GetComponent" || member->Name == "AddComponent"))
				{
					for (const auto& [componentName, className] : ComponentClasses(registry))
						overloads.push_back(fmt::format("fun(self: Entity, name: \"{}\"): {}{}", componentName, className, member->Name == "GetComponent" ? "|nil" : ""));
				}
				WriteFunction(out, *member, type.Name, member->Kind == LuaApiKind::Method ? ':' : '.', overloads);
			}
		}

		void WriteNamespace(std::string& out, const LuaApiRegistry& registry, const LuaApiType& type)
		{
			const std::vector<const LuaApiMember*> members = MembersOf(registry, type.Name);
			WriteDescription(out, type.Description);
			out += fmt::format("---@class {}Namespace\n", type.Name);
			for (const LuaApiMember* member : members)
			{
				if (member->Kind == LuaApiKind::Property || member->Kind == LuaApiKind::Constant)
					out += FieldLine(*member);
			}
			out += fmt::format("{} = {{}}\n\n", type.Name);
			for (const LuaApiMember* member : members)
			{
				if (member->Kind == LuaApiKind::Function)
					WriteFunction(out, *member, type.Name, '.');
			}
		}

		void WriteEnum(std::string& out, const LuaApiType& type)
		{
			WriteDescription(out, type.Description);
			out += fmt::format("---@enum {}\n{} = {{\n", type.Name, type.Name);
			for (const auto& [name, value] : type.EnumValues)
				out += fmt::format("\t{} = {},\n", name, value);
			out += "}\n\n";
		}

		std::string EscapeCell(std::string_view text)
		{
			std::string cell;
			for (const char character : text)
			{
				if (character == '|')
					cell += "\\|";
				else if (character == '\n')
					cell += ' ';
				else
					cell += character;
			}
			return cell;
		}

		std::string SignatureText(const LuaApiMember& member, std::string_view prefix)
		{
			std::string text;
			for (const LuaApiSignature& signature : member.Signatures)
			{
				std::string parameters;
				for (const LuaApiParameter& parameter : signature.Parameters)
				{
					if (!parameters.empty())
						parameters += ", ";
					parameters += fmt::format("{}{}: {}", parameter.Name, parameter.Optional ? "?" : "", parameter.Type);
				}
				std::string returns;
				for (size_t i = 0; i < signature.Returns.size(); i++)
					returns += (i == 0 ? ": " : ", ") + signature.Returns[i];
				if (!text.empty())
					text += "<br>";
				text += fmt::format("`{}({}){}`", prefix, EscapeCell(parameters), EscapeCell(returns));
			}
			if (text.empty())
				text = fmt::format("`{}()`", prefix);
			return text;
		}

		std::string_view KindName(LuaApiKind kind, bool readOnly)
		{
			switch (kind)
			{
				case LuaApiKind::Function: return "function";
				case LuaApiKind::Method: return "method";
				case LuaApiKind::Property: return readOnly ? "property (read-only)" : "property";
				case LuaApiKind::Constant: return "constant";
				case LuaApiKind::Constructor: return "constructor";
				case LuaApiKind::Operator: return "operator";
				case LuaApiKind::Field: return "field";
				case LuaApiKind::Callback: return "callback";
			}
			return "";
		}

		std::string_view TypeKindName(LuaApiTypeKind kind)
		{
			switch (kind)
			{
				case LuaApiTypeKind::Globals: return "globals";
				case LuaApiTypeKind::Namespace: return "namespace";
				case LuaApiTypeKind::Class: return "class";
				case LuaApiTypeKind::Enum: return "enum";
				case LuaApiTypeKind::Component: return "component";
				case LuaApiTypeKind::Table: return "table";
			}
			return "";
		}

	}

	std::string LuaApiDocWriter::WriteAnnotations(const LuaApiRegistry& registry)
	{
		std::string out(Header);
		out += "\n";
		bool componentBaseWritten = false;
		for (const LuaApiType& type : registry.GetTypes())
		{
			switch (type.Kind)
			{
				case LuaApiTypeKind::Globals:
					for (const LuaApiMember* member : MembersOf(registry, type.Name))
						WriteFunction(out, *member, {}, '.');
					break;
				case LuaApiTypeKind::Namespace: WriteNamespace(out, registry, type); break;
				case LuaApiTypeKind::Enum: WriteEnum(out, type); break;
				case LuaApiTypeKind::Component:
					if (!componentBaseWritten)
					{
						out += "---A component proxy (entity:GetComponent(name)): reflected fields in camelCase and component methods.\n---@class Component\n\n";
						componentBaseWritten = true;
					}
					WriteClass(out, registry, type);
					break;
				case LuaApiTypeKind::Class:
				case LuaApiTypeKind::Table: WriteClass(out, registry, type); break;
			}
		}
		while (out.ends_with("\n\n"))
			out.pop_back();
		return out;
	}

	std::string LuaApiDocWriter::WriteReference(const LuaApiRegistry& registry)
	{
		std::string out;
		out += "Generated from the engine's API registry (do not edit this section by hand; see the `lua-api` skill).\n\n";
		for (const LuaApiType& type : registry.GetTypes())
		{
			const std::string title = type.Kind == LuaApiTypeKind::Globals ? std::string("Globals") : type.Name;
			out += fmt::format("### {} ({})\n\n{}\n\n", title, TypeKindName(type.Kind), type.Description);
			if (type.Kind == LuaApiTypeKind::Enum)
			{
				std::string values;
				for (const auto& [name, value] : type.EnumValues)
					values += (values.empty() ? "" : ", ") + fmt::format("`{}` = {}", name, value);
				out += values + "\n\n";
				continue;
			}
			const std::vector<const LuaApiMember*> members = MembersOf(registry, type.Name);
			if (members.empty())
				continue;
			out += "| Member | Kind | Signature or type | Description |\n|--------|------|-------------------|-------------|\n";
			for (const LuaApiMember* member : members)
			{
				std::string signature;
				switch (member->Kind)
				{
					case LuaApiKind::Function:
					case LuaApiKind::Callback:
						signature = SignatureText(*member, type.Kind == LuaApiTypeKind::Globals ? member->Name : fmt::format("{}.{}", type.Name, member->Name));
						break;
					case LuaApiKind::Method: signature = SignatureText(*member, fmt::format("{}:{}", type.Name, member->Name)); break;
					case LuaApiKind::Constructor: signature = SignatureText(*member, type.Name); break;
					case LuaApiKind::Operator: signature = SignatureText(*member, member->Name); break;
					default: signature = fmt::format("`{}`", EscapeCell(member->Type)); break;
				}
				out += fmt::format("| `{}` | {} | {} | {} |\n", member->Name, KindName(member->Kind, member->ReadOnly), signature, EscapeCell(member->Description));
			}
			out += "\n";
		}
		return out;
	}

	Result<std::string> LuaApiDocWriter::ReplaceGeneratedRegion(std::string_view document, std::string_view reference)
	{
		const size_t begin = document.find(BeginMarker);
		const size_t end = document.find(EndMarker);
		if (begin == std::string_view::npos || end == std::string_view::npos || end < begin)
			return Error("the document has no '{}' ... '{}' region", BeginMarker, EndMarker);
		std::string result(document.substr(0, begin + BeginMarker.size()));
		result += "\n\n";
		result += reference;
		result += document.substr(end);
		return result;
	}

}
