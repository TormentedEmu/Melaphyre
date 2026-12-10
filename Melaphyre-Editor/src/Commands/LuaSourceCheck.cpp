#include "Commands/LuaSourceCheck.h"

#include "Commands/Json.h"

#include "Melaphyre/Reflection/Reflection.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <set>
#include <unordered_map>

namespace Melaphyre {

	namespace {

		enum class TokenKind
		{
			End = 0,
			Name,
			Keyword,
			String,
			Number,
			Symbol
		};

		struct Token
		{
			TokenKind Kind = TokenKind::End;
			std::string_view Text; // a string's contents as written, without the quotes
			int Line = 0;

			bool Is(std::string_view text) const { return (Kind == TokenKind::Symbol || Kind == TokenKind::Keyword) && Text == text; }
		};

		constexpr std::array<std::string_view, 22> Keywords = { "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while" };

		bool IsNameStart(char character)
		{
			return std::isalpha(static_cast<unsigned char>(character)) || character == '_';
		}

		bool IsNamePart(char character)
		{
			return std::isalnum(static_cast<unsigned char>(character)) || character == '_';
		}

		// Splits valid Lua into tokens; comments are dropped. Ends with an End token.
		class Lexer
		{
		public:
			explicit Lexer(std::string_view source)
				: m_Source(source)
			{
			}

			std::vector<Token> Run()
			{
				std::vector<Token> tokens;
				if (m_Source.starts_with("#"))
					SkipLine();
				while (SkipSpace(), m_Position < m_Source.size())
					tokens.push_back(Next());
				tokens.push_back({ TokenKind::End, {}, m_Line });
				return tokens;
			}
		private:
			char Peek(size_t offset = 0) const { return m_Position + offset < m_Source.size() ? m_Source[m_Position + offset] : '\0'; }

			void Advance()
			{
				if (Peek() == '\n')
					m_Line++;
				m_Position++;
			}

			void SkipLine()
			{
				while (m_Position < m_Source.size() && Peek() != '\n')
					Advance();
			}

			// The level of a long bracket ("[[": 0, "[==[": 2) at the position.
			std::optional<size_t> LongBracket() const
			{
				if (Peek() != '[')
					return std::nullopt;
				size_t level = 0;
				while (Peek(1 + level) == '=')
					level++;
				return Peek(1 + level) == '[' ? std::optional<size_t>(level) : std::nullopt;
			}

			// The text of the long string or comment at the position.
			std::string_view SkipLong(size_t level)
			{
				m_Position += level + 2;
				const std::string close = "]" + std::string(level, '=') + "]";
				const size_t end = std::min(m_Source.find(close, m_Position), m_Source.size());
				const std::string_view text = m_Source.substr(m_Position, end - m_Position);
				m_Line += static_cast<int>(std::count(text.begin(), text.end(), '\n'));
				m_Position = std::min(end + close.size(), m_Source.size());
				return text;
			}

			void SkipSpace()
			{
				while (m_Position < m_Source.size())
				{
					if (std::isspace(static_cast<unsigned char>(Peek())))
					{
						Advance();
					}
					else if (Peek() == '-' && Peek(1) == '-')
					{
						m_Position += 2;
						if (const std::optional<size_t> level = LongBracket())
							SkipLong(*level);
						else
							SkipLine();
					}
					else
					{
						return;
					}
				}
			}

			Token Next()
			{
				Token token;
				token.Line = m_Line;
				const size_t start = m_Position;
				const char first = Peek();
				if (IsNameStart(first))
				{
					while (IsNamePart(Peek()))
						m_Position++;
					token.Text = m_Source.substr(start, m_Position - start);
					token.Kind = std::find(Keywords.begin(), Keywords.end(), token.Text) != Keywords.end() ? TokenKind::Keyword : TokenKind::Name;
					return token;
				}
				if (std::isdigit(static_cast<unsigned char>(first)) || (first == '.' && std::isdigit(static_cast<unsigned char>(Peek(1)))))
				{
					// Every character a number can hold, exponents' signs included.
					while (IsNamePart(Peek()) || Peek() == '.' || ((Peek() == '+' || Peek() == '-') && std::string_view("eEpP").find(m_Source[m_Position - 1]) != std::string_view::npos))
						m_Position++;
					token.Kind = TokenKind::Number;
					token.Text = m_Source.substr(start, m_Position - start);
					return token;
				}
				if (first == '"' || first == '\'')
				{
					m_Position++;
					while (m_Position < m_Source.size() && Peek() != first)
					{
						if (Peek() == '\\')
							Advance();
						Advance();
					}
					token.Kind = TokenKind::String;
					token.Text = m_Source.substr(start + 1, std::min(m_Position, m_Source.size()) - start - 1);
					m_Position++;
					return token;
				}
				if (const std::optional<size_t> level = LongBracket())
				{
					token.Kind = TokenKind::String;
					token.Text = SkipLong(*level);
					return token;
				}
				static constexpr std::array<std::string_view, 10> Long = { "...", "..", "==", "~=", "<=", ">=", "//", "::", "<<", ">>" };
				token.Kind = TokenKind::Symbol;
				for (std::string_view symbol : Long)
				{
					if (m_Source.substr(m_Position).starts_with(symbol))
					{
						token.Text = m_Source.substr(start, symbol.size());
						m_Position += symbol.size();
						return token;
					}
				}
				m_Position++;
				token.Text = m_Source.substr(start, 1);
				return token;
			}
		private:
			std::string_view m_Source;
			size_t m_Position = 0;
			int m_Line = 1;
		};

		class Checker
		{
		public:
			Checker(std::string_view source, const LuaApiRegistry& api)
				: m_Tokens(Lexer(source).Run()), m_Api(api)
			{
			}

			std::vector<LuaSourceWarning> Run()
			{
				CollectBindings();
				ResolveTypes();
				m_Report = true;
				for (size_t i = 0; i + 1 < m_Tokens.size(); i++)
				{
					if (IsChainStart(i))
						static_cast<void>(WalkChain(i));
				}
				return std::move(m_Warnings);
			}
		private:
			// What an expression is: an instance of an engine type ("Rigidbody", "Vec3"), or a name that stands
			// for a namespace, a value type or an enum ("Mathf", "Vec3", "Key"). Empty: not known.
			struct Type
			{
				std::string Name;
				bool Static = false;

				explicit operator bool() const { return !Name.empty(); }
				bool operator==(const Type& other) const = default;
			};

			struct Chain
			{
				Type Result;
				size_t End = 0; // the first token after it
			};

			// One assignment to a variable: the token its value starts at, or 0 when the value says nothing (a
			// parameter, a loop variable, one of several).
			struct Binding
			{
				size_t Value = 0;
			};

			const Token& At(size_t index) const { return m_Tokens[std::min(index, m_Tokens.size() - 1)]; }
			const Token* Before(size_t index) const { return index > 0 ? &m_Tokens[index - 1] : nullptr; }

			bool IsChainStart(size_t index) const
			{
				const Token& token = At(index);
				if (token.Kind != TokenKind::Name)
					return false;
				const Token* before = Before(index);
				if (before && (before->Is(".") || before->Is(":") || before->Is("::") || before->Is("function") || before->Is("goto")))
					return false;
				// A table's field: `{ Input = 1 }`. A statement's target reads the same; checking neither is safe.
				return !(At(index + 1).Is("=") && before && (before->Is("{") || before->Is(",") || before->Is(";")));
			}

			void Warn(size_t token, std::string message)
			{
				if (!m_Report)
					return;
				const int line = At(token).Line;
				for (const LuaSourceWarning& warning : m_Warnings)
				{
					if (warning.Line == line && warning.Message == message)
						return;
				}
				m_Warnings.push_back({ line, std::move(message) });
			}

			static std::string DidYouMean(std::string_view name, const std::vector<std::string>& candidates)
			{
				const std::vector<std::string> close = Suggestions::Find(name, candidates, 2);
				return close.empty() ? std::string() : fmt::format(" (did you mean {}?)", Suggestions::Join(close));
			}

			// --- Variables ---------------------------------------------------------------------------------

			void Bind(std::string_view name, size_t value) { m_Bindings[std::string(name)].push_back({ value }); }

			// Every assignment in the file, by the variable's name; self's fields as "self.<name>".
			void CollectBindings()
			{
				for (size_t i = 0; i < m_Tokens.size(); i++)
				{
					const Token& token = m_Tokens[i];
					if (token.Is("function"))
						BindFunction(i);
					else if (token.Is("for"))
					{
						for (size_t name = i + 1; At(name).Kind == TokenKind::Name || At(name).Is(","); name++)
						{
							if (At(name).Kind == TokenKind::Name)
								Bind(At(name).Text, 0);
						}
					}
					else if (token.Is("="))
						BindAssignment(i);
					else if (token.Is("local") && !At(i + 1).Is("function"))
					{
						// `local a, b`: nil until assigned, but names of their own.
						for (size_t name = i + 1; At(name).Kind == TokenKind::Name; name += 2)
						{
							m_Bindings.try_emplace(std::string(At(name).Text));
							if (!At(name + 1).Is(","))
								break;
						}
					}
				}
			}

			void BindFunction(size_t index)
			{
				size_t token = index + 1;
				// `function name(`, but not `function self.name(` or `function Class:name(`.
				if (At(token).Kind == TokenKind::Name && At(token + 1).Is("("))
					Bind(At(token).Text, 0);
				while (!At(token).Is("(") && At(token).Kind != TokenKind::End)
					token++;
				for (token++; !At(token).Is(")") && At(token).Kind != TokenKind::End; token++)
				{
					if (At(token).Kind == TokenKind::Name)
						Bind(At(token).Text, 0);
				}
			}

			// The variables before an `=`; only one target with one value says what it holds.
			void BindAssignment(size_t equals)
			{
				size_t index = equals;
				bool several = At(NextExpressionEnd(equals + 1)).Is(",");
				bool first = true;
				while (index > 0)
				{
					size_t name = index - 1;
					// `local x <const> = ...`
					if (At(name).Is(">") && name >= 3 && At(name - 2).Is("<"))
						name -= 3;
					if (At(name).Kind != TokenKind::Name)
						return;
					std::string key(At(name).Text);
					size_t start = name;
					if (name >= 1 && (At(name - 1).Is(".") || At(name - 1).Is(":")))
					{
						const bool ofSelf = name >= 2 && At(name - 1).Is(".") && At(name - 2).Kind == TokenKind::Name && At(name - 2).Text == "self" && !(name >= 3 && At(name - 3).Is("."));
						if (!ofSelf)
							return; // another table's field
						key = "self." + key;
						start = name - 2;
					}
					const bool listed = start > 0 && At(start - 1).Is(",");
					// `{ name = ... }`: a field of some table, perhaps of the one `self` is.
					if (start > 0 && (listed || At(start - 1).Is("{")))
						m_TableFields.insert(key);
					several = several || listed;
					Bind(key, several || !first ? 0 : equals + 1);
					if (!listed)
						return;
					first = false;
					index = start - 1;
				}
			}

			// Where a chain starting at `index` ends; `index` itself when none starts there.
			size_t NextExpressionEnd(size_t index)
			{
				return At(index).Kind == TokenKind::Name ? WalkChain(index).End : index;
			}

			// The types of the variables, from their assignments, until nothing more is learned: a variable's
			// value may depend on another's.
			void ResolveTypes()
			{
				for (int round = 0; round < 8; round++)
				{
					bool changed = false;
					for (const auto& [name, bindings] : m_Bindings)
					{
						const Type type = TypeOfBindings(bindings);
						Type& known = m_Variables[name];
						if (!(known == type))
						{
							known = type;
							changed = true;
						}
					}
					if (!changed)
						return;
				}
			}

			Type TypeOfBindings(const std::vector<Binding>& bindings)
			{
				Type type;
				for (const Binding& binding : bindings)
				{
					if (binding.Value != 0 && At(binding.Value).Is("nil"))
						continue;
					if (binding.Value == 0 || !IsChainStart(binding.Value))
						return {};
					const Chain chain = WalkChain(binding.Value);
					if (!chain.Result || chain.Result.Static || !EndsExpression(chain.End) || (type && !(type == chain.Result)))
						return {};
					type = chain.Result;
				}
				return type;
			}

			// Whether an expression can end before this token (not `a + b`, `a and b`, `a == b`).
			bool EndsExpression(size_t index) const
			{
				const Token& token = At(index);
				switch (token.Kind)
				{
					case TokenKind::End:
					case TokenKind::Name: return true;
					case TokenKind::Keyword: return token.Text != "and" && token.Text != "or";
					case TokenKind::Symbol: return token.Text == ";" || token.Text == ")" || token.Text == "}" || token.Text == "," || token.Text == "::";
					case TokenKind::String:
					case TokenKind::Number: return false;
				}
				return false;
			}

			// --- The API -------------------------------------------------------------------------------------

			// The type a LuaLS type text names ("Vec3", "Entity|nil"), when it is one engine type.
			Type InstanceType(std::string_view text) const
			{
				for (std::string_view optional : { "|nil", "?" })
				{
					if (text.ends_with(optional))
						text.remove_suffix(optional.size());
				}
				const LuaApiType* type = m_Api.FindType(text);
				const bool checked = type && (type->Kind == LuaApiTypeKind::Class || type->Kind == LuaApiTypeKind::Component);
				return checked ? Type{ std::string(text), false } : Type{};
			}

			Type ReturnType(const LuaApiMember& member) const
			{
				Type type;
				for (const LuaApiSignature& signature : member.Signatures)
				{
					const Type returned = signature.Returns.empty() ? Type{} : InstanceType(signature.Returns.front());
					if (!returned || (type && !(type == returned)))
						return {};
					type = returned;
				}
				return type;
			}

			// A component's type in the API: its own name, or <Name>Component where that is taken.
			Type ComponentType(std::string_view name) const
			{
				for (const std::string& candidate : { std::string(name), std::string(name) + "Component" })
				{
					const LuaApiType* type = m_Api.FindType(candidate);
					if (type && type->Kind == LuaApiTypeKind::Component)
						return { candidate, false };
				}
				return {};
			}

			const LuaApiMember* FindMember(const Type& type, std::string_view name) const
			{
				if (const LuaApiMember* member = m_Api.FindMember(type.Name, name))
					return member;
				const LuaApiType* api = m_Api.FindType(type.Name);
				return api && api->Kind == LuaApiTypeKind::Component ? m_Api.FindMember("Component", name) : nullptr;
			}

			std::vector<std::string> MemberNames(const Type& type) const
			{
				std::vector<std::string> names;
				for (const LuaApiMember& member : m_Api.GetMembers())
				{
					if (member.Owner == type.Name && member.Kind != LuaApiKind::Operator && member.Kind != LuaApiKind::Constructor)
						names.push_back(member.Name);
				}
				if (const LuaApiType* api = m_Api.FindType(type.Name))
				{
					for (const auto& [name, value] : api->EnumValues)
						names.push_back(name);
				}
				return names;
			}

			bool HasEnumValue(const Type& type, std::string_view name) const
			{
				const LuaApiType* api = m_Api.FindType(type.Name);
				return api && std::any_of(api->EnumValues.begin(), api->EnumValues.end(), [&](const auto& value) { return value.first == name; });
			}

			// --- Chains --------------------------------------------------------------------------------------

			// The token after the bracket that closes the one at `index`.
			size_t SkipBrackets(size_t index) const
			{
				size_t depth = 0;
				for (; At(index).Kind != TokenKind::End; index++)
				{
					if (At(index).Is("(") || At(index).Is("{") || At(index).Is("["))
						depth++;
					else if ((At(index).Is(")") || At(index).Is("}") || At(index).Is("]")) && --depth == 0)
						return index + 1;
				}
				return index;
			}

			bool IsCall(size_t index) const { return At(index).Is("(") || At(index).Is("{") || At(index).Kind == TokenKind::String; }
			size_t SkipCall(size_t index) const { return At(index).Kind == TokenKind::String ? index + 1 : SkipBrackets(index); }

			Type TypeOfName(std::string_view name) const
			{
				if (name == "self")
					return { "self", true };
				if (const auto variable = m_Variables.find(std::string(name)); variable != m_Variables.end())
					return variable->second;
				if (m_Bindings.contains(std::string(name)))
					return {}; // not resolved yet
				const LuaApiType* type = m_Api.FindType(name);
				const bool named = type && (type->Kind == LuaApiTypeKind::Namespace || type->Kind == LuaApiTypeKind::Class || type->Kind == LuaApiTypeKind::Enum);
				return named ? Type{ std::string(name), true } : Type{};
			}

			Type TypeOfSelfField(std::string_view name) const
			{
				const std::string key = fmt::format("self.{}", name);
				if (const auto variable = m_Variables.find(key); variable != m_Variables.end() && !m_TableFields.contains(std::string(name)))
					return variable->second;
				if (m_Bindings.contains(key) || m_TableFields.contains(std::string(name)))
					return {};
				// What every behaviour has (a module's class that has its own assigns it somewhere).
				if (name == "entity")
					return { "Entity", false };
				return name == "transform" ? InstanceType("Transform") : Type{};
			}

			// Follows `a.b:c(...).d` from its first name, reporting members that do not exist.
			Chain WalkChain(size_t index)
			{
				Chain chain{ TypeOfName(At(index).Text), index + 1 };
				// Vec3(1, 2, 3)
				if (chain.Result.Static && chain.Result.Name != "self" && IsCall(chain.End))
				{
					const LuaApiType* type = m_Api.FindType(chain.Result.Name);
					chain.Result = type->Kind == LuaApiTypeKind::Class ? Type{ chain.Result.Name, false } : Type{};
					chain.End = SkipCall(chain.End);
				}
				while (true)
				{
					const Token& token = At(chain.End);
					if ((token.Is(".") || token.Is(":")) && At(chain.End + 1).Kind == TokenKind::Name)
					{
						bool function = false;
						const Type accessed = Access(chain.Result, chain.End, function);
						chain.End += 2;
						const bool called = IsCall(chain.End);
						// Neither a function that is not called nor the result of calling something else is known.
						chain.Result = called == function ? accessed : Type{};
						if (called)
							chain.End = SkipCall(chain.End);
					}
					else if (token.Is("["))
					{
						chain.Result = {};
						chain.End = SkipBrackets(chain.End);
					}
					else if (IsCall(chain.End))
					{
						chain.Result = {};
						chain.End = SkipCall(chain.End);
					}
					else
						return chain;
				}
			}

			// The type of `.name` or `:name(...)` (the separator's token is `index`) of `type`; for functions
			// and methods (`function`) what calling them returns.
			Type Access(const Type& type, size_t index, bool& function)
			{
				const std::string_view name = At(index + 1).Text;
				const bool colon = At(index).Is(":");
				const bool called = IsCall(index + 2);
				if (!type)
					return {};
				if (type.Static && type.Name == "self")
					return colon ? Type{} : TypeOfSelfField(name);

				const LuaApiMember* member = FindMember(type, name);
				if (!member)
				{
					if (!HasEnumValue(type, name))
						Warn(index + 1, fmt::format("{} has no member '{}'{}", type.Name, name, DidYouMean(name, MemberNames(type))));
					return {};
				}
				const std::string full = fmt::format("{}.{}", type.Name, name);
				if (member->Kind == LuaApiKind::Property && !called && At(index + 2).Is("=") && member->ReadOnly)
					Warn(index + 1, fmt::format("{} is read-only", full));
				if (member->Kind == LuaApiKind::Function && colon)
				{
					Warn(index + 1, fmt::format("{} is a function: call it with a dot, {}(...)", full, full));
					return {};
				}
				if (member->Kind == LuaApiKind::Method && !colon && called && !type.Static)
				{
					Warn(index + 1, fmt::format("{} is a method: call it with a colon, {}:{}(...)", full, type.Name, name));
					return {};
				}
				switch (member->Kind)
				{
					case LuaApiKind::Property:
					case LuaApiKind::Constant: return InstanceType(member->Type);
					case LuaApiKind::Function:
					case LuaApiKind::Method:
						function = true;
						return IsComponentLookup(type, name) ? Component(index + 2) : ReturnType(*member);
					default: return {};
				}
			}

			static bool IsComponentLookup(const Type& type, std::string_view name)
			{
				static constexpr std::array<std::string_view, 6> Lookups = { "GetComponent", "AddComponent", "HasComponent", "RemoveComponent", "GetComponentInChildren", "GetComponentInParent" };
				return type.Name == "Entity" && std::find(Lookups.begin(), Lookups.end(), name) != Lookups.end();
			}

			// The component a lookup's argument names (the call starts at `index`).
			Type Component(size_t index)
			{
				const size_t argument = At(index).Is("(") ? index + 1 : index;
				if (At(argument).Kind != TokenKind::String || (argument != index && !At(argument + 1).Is(")") && !At(argument + 1).Is(",")))
					return {};
				const std::string_view name = At(argument).Text;
				const ComponentInfo* component = ComponentRegistry::Find(name);
				if (!component || component->HasFlag(ComponentFlags::Hidden))
				{
					std::vector<std::string> names;
					for (const ComponentInfo* candidate : ComponentRegistry::GetAll())
					{
						if (!candidate->HasFlag(ComponentFlags::Hidden))
							names.push_back(candidate->Name);
					}
					Warn(argument, fmt::format("there is no component '{}'{}", name, DidYouMean(name, names)));
					return {};
				}
				// What Has and Remove return is no component.
				const std::string_view lookup = At(index - 1).Text;
				return lookup == "HasComponent" || lookup == "RemoveComponent" ? Type{} : ComponentType(name);
			}
		private:
			std::vector<Token> m_Tokens;
			const LuaApiRegistry& m_Api;
			std::unordered_map<std::string, std::vector<Binding>> m_Bindings;
			std::unordered_map<std::string, Type> m_Variables;
			std::set<std::string> m_TableFields; // the names of fields in table constructors
			std::vector<LuaSourceWarning> m_Warnings;
			bool m_Report = false;
		};

	}

	std::vector<LuaSourceWarning> LuaSourceCheck::Check(std::string_view source, const LuaApiRegistry& api)
	{
		return Checker(source, api).Run();
	}

}
