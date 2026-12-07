#include "mppch.h"
#include "SurfaceShader.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Material.h"

#include <fast_float/fast_float.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Melaphyre {

	namespace {

		bool IsIdentifierStart(char c)
		{
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
		}

		bool IsIdentifierChar(char c)
		{
			return IsIdentifierStart(c) || (c >= '0' && c <= '9');
		}

		bool IsBlank(char c)
		{
			return c == ' ' || c == '\t';
		}

		bool IsFinite(const glm::vec4& v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
		}

		struct Token
		{
			enum class Kind : uint8_t
			{
				Identifier = 0,
				Number,
				Symbol,
				End
			};

			Kind Type = Kind::End;
			std::string_view Text;
			double Number = 0.0;
			uint32_t Column = 0; // 1-based
		};

		// The tokens of one `#pragma property` line: identifiers, numbers, = ( ) , and the end (a `//`
		// comment ends the line).
		class LineTokenizer
		{
		public:
			LineTokenizer(std::string_view line, size_t start)
				: m_Line(line), m_Position(start)
			{
			}

			Result<Token> Next()
			{
				while (m_Position < m_Line.size() && IsBlank(m_Line[m_Position]))
					m_Position++;
				Token token;
				token.Column = static_cast<uint32_t>(m_Position + 1);
				if (m_Position >= m_Line.size() || m_Line.substr(m_Position).starts_with("//"))
					return token;

				const char c = m_Line[m_Position];
				if (IsIdentifierStart(c))
				{
					const size_t start = m_Position;
					while (m_Position < m_Line.size() && IsIdentifierChar(m_Line[m_Position]))
						m_Position++;
					token.Type = Token::Kind::Identifier;
					token.Text = m_Line.substr(start, m_Position - start);
					return token;
				}
				if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')
				{
					const char* begin = m_Line.data() + m_Position;
					const char* end = m_Line.data() + m_Line.size();
					// fast_float does not take a leading '+'.
					const bool plus = c == '+';
					const fast_float::from_chars_result parsed = fast_float::from_chars(begin + (plus ? 1 : 0), end, token.Number);
					if (parsed.ec != std::errc() || (plus && begin + 1 < end && begin[1] == '-'))
						return Error("column {}: '{}' is not a number", token.Column, std::string(1, c));
					token.Type = Token::Kind::Number;
					token.Text = std::string_view(begin, static_cast<size_t>(parsed.ptr - begin));
					m_Position = static_cast<size_t>(parsed.ptr - m_Line.data());
					return token;
				}
				if (c == '=' || c == '(' || c == ')' || c == ',')
				{
					token.Type = Token::Kind::Symbol;
					token.Text = m_Line.substr(m_Position, 1);
					m_Position++;
					return token;
				}
				return Error("column {}: unexpected character '{}'", token.Column, std::string(1, c));
			}
		private:
			std::string_view m_Line;
			size_t m_Position = 0;
		};

		struct ParsedProperty
		{
			SurfaceProperty Property;
			std::vector<double> Defaults;
			std::string TextureDefault;
		};

		Result<SurfacePropertyType> ParseType(std::string_view text)
		{
			constexpr std::pair<std::string_view, SurfacePropertyType> types[] = {
				{ "float", SurfacePropertyType::Float },
				{ "float2", SurfacePropertyType::Float2 },
				{ "float3", SurfacePropertyType::Float3 },
				{ "float4", SurfacePropertyType::Float4 },
				{ "color", SurfacePropertyType::Color },
				{ "texture", SurfacePropertyType::Texture },
			};
			for (const auto& [name, type] : types)
			{
				if (name == text)
					return type;
			}
			return Error("unknown property type '{}' (float, float2, float3, float4, color or texture)", text);
		}

		bool IsPropertyName(std::string_view name)
		{
			if (name.empty() || name.size() > SurfaceShaderSource::MaxNameLength || name[0] < 'A' || name[0] > 'Z')
				return false;
			return std::all_of(name.begin(), name.end(), IsIdentifierChar);
		}

		// Parses the part of a `#pragma property` line after the keyword. Errors start with "column N".
		Result<ParsedProperty> ParseDeclaration(std::string_view line, size_t start)
		{
			LineTokenizer tokens(line, start);
			ParsedProperty parsed;
			SurfaceProperty& property = parsed.Property;

			Result<Token> type = tokens.Next();
			if (type.IsError())
				return Error(type.GetError());
			if (type->Type != Token::Kind::Identifier)
				return Error("column {}: expected a property type (float, float2, float3, float4, color or texture)", type->Column);
			Result<SurfacePropertyType> propertyType = ParseType(type->Text);
			if (propertyType.IsError())
				return Error("column {}: {}", type->Column, propertyType.GetError());
			property.Type = *propertyType;

			Result<Token> name = tokens.Next();
			if (name.IsError())
				return Error(name.GetError());
			if (name->Type != Token::Kind::Identifier || !IsPropertyName(name->Text))
				return Error("column {}: expected a property name that starts with an upper-case letter and uses letters, digits and _ (at most {} characters)", name->Column, SurfaceShaderSource::MaxNameLength);
			property.Name = std::string(name->Text);

			Result<Token> next = tokens.Next();
			if (next.IsError())
				return Error(next.GetError());
			if (next->Type == Token::Kind::Symbol && next->Text == "=")
			{
				Result<Token> value = tokens.Next();
				if (value.IsError())
					return Error(value.GetError());
				if (value->Type == Token::Kind::Number)
					parsed.Defaults.push_back(value->Number);
				else if (value->Type == Token::Kind::Identifier)
					parsed.TextureDefault = std::string(value->Text);
				else if (value->Type == Token::Kind::Symbol && value->Text == "(")
				{
					while (true)
					{
						Result<Token> number = tokens.Next();
						if (number.IsError())
							return Error(number.GetError());
						if (number->Type != Token::Kind::Number)
							return Error("column {}: expected a number in the default value", number->Column);
						if (parsed.Defaults.size() == 4)
							return Error("column {}: a default value has at most 4 numbers", number->Column);
						parsed.Defaults.push_back(number->Number);
						Result<Token> separator = tokens.Next();
						if (separator.IsError())
							return Error(separator.GetError());
						if (separator->Type == Token::Kind::Symbol && separator->Text == ")")
							break;
						if (separator->Type != Token::Kind::Symbol || separator->Text != ",")
							return Error("column {}: expected ',' or ')' in the default value", separator->Column);
					}
				}
				else
					return Error("column {}: expected a default value after '='", value->Column);
				next = tokens.Next();
				if (next.IsError())
					return Error(next.GetError());
			}

			if (next->Type == Token::Kind::Identifier && next->Text == "range")
			{
				const uint32_t column = next->Column;
				double bounds[2] = { 0.0, 0.0 };
				const std::string_view expected[] = { "(", ",", ")" };
				for (size_t i = 0; i < 3; i++)
				{
					Result<Token> symbol = tokens.Next();
					if (symbol.IsError())
						return Error(symbol.GetError());
					if (symbol->Type != Token::Kind::Symbol || symbol->Text != expected[i])
						return Error("column {}: expected range(<min>, <max>)", symbol->Column);
					if (i == 2)
						break;
					Result<Token> number = tokens.Next();
					if (number.IsError())
						return Error(number.GetError());
					if (number->Type != Token::Kind::Number)
						return Error("column {}: expected range(<min>, <max>)", number->Column);
					bounds[i] = number->Number;
				}
				if (property.Type != SurfacePropertyType::Float)
					return Error("column {}: only float properties have a range", column);
				if (!std::isfinite(bounds[0]) || !std::isfinite(bounds[1]) || bounds[0] > bounds[1])
					return Error("column {}: range({}, {}) needs finite bounds with min <= max", column, bounds[0], bounds[1]);
				property.Range = glm::vec2(static_cast<float>(bounds[0]), static_cast<float>(bounds[1]));
				next = tokens.Next();
				if (next.IsError())
					return Error(next.GetError());
			}

			if (next->Type != Token::Kind::End)
				return Error("column {}: unexpected '{}' (a declaration is <type> <Name> [= <default>] [range(<min>, <max>)])", next->Column, next->Text);
			return parsed;
		}

		// Checks the default against the type and stores it in the property.
		Result<void> ApplyDefault(ParsedProperty& parsed)
		{
			SurfaceProperty& property = parsed.Property;
			if (property.IsTexture())
			{
				if (!parsed.Defaults.empty())
					return Error("a texture's default is white, black or normal");
				if (parsed.TextureDefault.empty() || parsed.TextureDefault == "white")
					property.TextureDefault = SurfaceTextureDefault::White;
				else if (parsed.TextureDefault == "black")
					property.TextureDefault = SurfaceTextureDefault::Black;
				else if (parsed.TextureDefault == "normal")
					property.TextureDefault = SurfaceTextureDefault::Normal;
				else
					return Error("unknown texture default '{}' (white, black or normal)", parsed.TextureDefault);
				return {};
			}
			if (!parsed.TextureDefault.empty())
				return Error("the default of a {} property is a number or a list of numbers in parentheses", SurfacePropertyTypeToString(property.Type));

			const uint32_t components = property.GetComponentCount();
			const std::vector<double>& values = parsed.Defaults;
			property.Default = property.Type == SurfacePropertyType::Color ? glm::vec4(1.0f) : glm::vec4(0.0f);
			if (values.empty())
			{
				// Without a default, a ranged float starts at its minimum (0 may lie outside the range).
				if (property.Range)
					property.Default.x = property.Range->x;
				return {};
			}
			for (double value : values)
			{
				if (!std::isfinite(value) || std::abs(value) > 1.0e30)
					return Error("the default value must be finite");
			}
			if (property.Type == SurfacePropertyType::Color)
			{
				if (values.size() != 3 && values.size() != 4)
					return Error("a colour's default has 3 or 4 numbers, (r, g, b) or (r, g, b, a)");
				for (size_t i = 0; i < values.size(); i++)
					property.Default[static_cast<glm::length_t>(i)] = static_cast<float>(values[i]);
				return {};
			}
			if (values.size() == 1)
			{
				for (uint32_t i = 0; i < components; i++)
					property.Default[static_cast<glm::length_t>(i)] = static_cast<float>(values[0]);
			}
			else if (values.size() == components)
			{
				for (uint32_t i = 0; i < components; i++)
					property.Default[static_cast<glm::length_t>(i)] = static_cast<float>(values[i]);
			}
			else
				return Error("a {} default has {} number{} (or one for every component)", SurfacePropertyTypeToString(property.Type), components, components == 1 ? "" : "s");

			if (property.Range && (property.Default.x < property.Range->x || property.Default.x > property.Range->y))
				return Error("the default {} is outside range({}, {})", property.Default.x, property.Range->x, property.Range->y);
			return {};
		}

		// The source as the preprocessor sees directives (translation phases 2 and 3): backslash-newline
		// splices joined, comments replaced by spaces (string and character literals respected), newlines
		// kept. LineOf maps every character of Clean to its physical line (1-based).
		struct NormalizedSource
		{
			std::string Clean;
			std::vector<uint32_t> LineOf;
		};

		NormalizedSource Normalize(const std::vector<std::string_view>& lines)
		{
			std::string joined;
			std::vector<uint32_t> lineOf;
			for (size_t index = 0; index < lines.size(); index++)
			{
				std::string_view line = lines[index];
				const uint32_t number = static_cast<uint32_t>(index + 1);
				// Clang (and so dxc) also splices a backslash followed by blanks before the newline; it only
				// warns about the blanks.
				std::string_view trimmed = line;
				while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t' || trimmed.back() == '\v' || trimmed.back() == '\f'))
					trimmed.remove_suffix(1);
				const bool spliced = trimmed.ends_with('\\') && index + 1 < lines.size();
				if (spliced)
					line = trimmed.substr(0, trimmed.size() - 1);
				joined.append(line);
				lineOf.insert(lineOf.end(), line.size(), number);
				if (!spliced)
				{
					joined.push_back('\n');
					lineOf.push_back(number);
				}
			}

			enum class State : uint8_t
			{
				Code = 0,
				LineComment,
				BlockComment,
				String,
				Character
			};
			NormalizedSource result{ joined, std::move(lineOf) };
			std::string& clean = result.Clean;
			State state = State::Code;
			for (size_t i = 0; i < joined.size(); i++)
			{
				const char c = joined[i];
				const char next = i + 1 < joined.size() ? joined[i + 1] : '\0';
				switch (state)
				{
					case State::Code:
						if (c == '/' && next == '/')
							state = State::LineComment;
						else if (c == '/' && next == '*')
						{
							state = State::BlockComment;
							clean[i] = ' ';
							clean[++i] = ' ';
						}
						else if (c == '"')
							state = State::String;
						else if (c == '\'')
							state = State::Character;
						break;
					case State::BlockComment:
						if (c == '*' && next == '/')
						{
							state = State::Code;
							clean[i] = ' ';
							clean[++i] = ' ';
						}
						else if (c != '\n')
							clean[i] = ' ';
						break;
					case State::String:
					case State::Character:
					{
						const char quote = state == State::String ? '"' : '\'';
						if (c == '\\' && next != '\n')
							i++;
						else if (c == quote || c == '\n')
							state = State::Code;
						break;
					}
					case State::LineComment: break;
				}
				if (state == State::LineComment)
				{
					if (c == '\n')
						state = State::Code;
					else
						clean[i] = ' ';
				}
			}
			return result;
		}

		bool IsDirectiveBlank(char c)
		{
			return c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r';
		}

		// Whether an identifier token occurs in `text` (not as a part of a longer identifier).
		bool ContainsIdentifier(std::string_view text, std::string_view identifier)
		{
			size_t position = 0;
			while ((position = text.find(identifier, position)) != std::string_view::npos)
			{
				const size_t end = position + identifier.size();
				if ((position == 0 || !IsIdentifierChar(text[position - 1])) && (end >= text.size() || !IsIdentifierChar(text[end])))
					return true;
				position = end;
			}
			return false;
		}

		// Whether the code defines `void Surface(`.
		bool DefinesSurfaceFunction(std::string_view body)
		{
			size_t position = 0;
			while ((position = body.find("Surface", position)) != std::string_view::npos)
			{
				const size_t end = position + 7;
				const bool startsWord = position == 0 || !IsIdentifierChar(body[position - 1]);
				size_t after = end;
				while (after < body.size() && (IsBlank(body[after]) || body[after] == '\n' || body[after] == '\r'))
					after++;
				if (startsWord && (end >= body.size() || !IsIdentifierChar(body[end])) && after < body.size() && body[after] == '(')
				{
					size_t before = position;
					while (before > 0 && (IsBlank(body[before - 1]) || body[before - 1] == '\n' || body[before - 1] == '\r'))
						before--;
					if (before >= 4 && body.substr(before - 4, 4) == "void" && (before == 4 || !IsIdentifierChar(body[before - 5])) && before < position)
						return true;
				}
				position = end;
			}
			return false;
		}

		std::string QuoteForLine(std::string_view path)
		{
			std::string quoted = "\"";
			for (char c : path)
			{
				// Control characters (a newline in a file name would end the directive) are dropped.
				if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
					continue;
				if (c == '"' || c == '\\')
					quoted.push_back('\\');
				quoted.push_back(c);
			}
			quoted.push_back('"');
			return quoted;
		}

		std::string_view HlslType(SurfacePropertyType type)
		{
			switch (type)
			{
				case SurfacePropertyType::Float: return "float";
				case SurfacePropertyType::Float2: return "float2";
				case SurfacePropertyType::Float3: return "float3";
				case SurfacePropertyType::Float4:
				case SurfacePropertyType::Color: return "float4";
				case SurfacePropertyType::Texture: break;
			}
			return "Texture2D<float4>";
		}

		std::string Describe(const Value& value)
		{
			return std::string(ValueTypeToString(value.GetType()));
		}

	}

	std::string_view SurfacePropertyTypeToString(SurfacePropertyType type)
	{
		switch (type)
		{
			case SurfacePropertyType::Float: return "float";
			case SurfacePropertyType::Float2: return "float2";
			case SurfacePropertyType::Float3: return "float3";
			case SurfacePropertyType::Float4: return "float4";
			case SurfacePropertyType::Color: return "color";
			case SurfacePropertyType::Texture: return "texture";
		}
		return "float";
	}

	// --- SurfaceProperty -------------------------------------------------------------------------------

	uint32_t SurfaceProperty::GetComponentCount() const
	{
		switch (Type)
		{
			case SurfacePropertyType::Float: return 1;
			case SurfacePropertyType::Float2: return 2;
			case SurfacePropertyType::Float3: return 3;
			case SurfacePropertyType::Float4:
			case SurfacePropertyType::Color: return 4;
			case SurfacePropertyType::Texture: break;
		}
		return 0;
	}

	ValueType SurfaceProperty::GetValueType() const
	{
		switch (Type)
		{
			case SurfacePropertyType::Float: return ValueType::Float;
			case SurfacePropertyType::Float2: return ValueType::Vec2;
			case SurfacePropertyType::Float3: return ValueType::Vec3;
			case SurfacePropertyType::Float4: return ValueType::Vec4;
			case SurfacePropertyType::Color: return ValueType::Color4;
			case SurfacePropertyType::Texture: break;
		}
		return ValueType::Asset;
	}

	Value SurfaceProperty::GetDefaultValue() const
	{
		switch (Type)
		{
			case SurfacePropertyType::Float: return Value::Float(Default.x);
			case SurfacePropertyType::Float2: return Value::Vec2(glm::vec2(Default));
			case SurfacePropertyType::Float3: return Value::Vec3(glm::vec3(Default));
			case SurfacePropertyType::Float4: return Value::Vec4(Default);
			case SurfacePropertyType::Color: return Value::Color4(Default);
			case SurfacePropertyType::Texture: break;
		}
		return Value::Asset(0, AssetType::Texture2D);
	}

	Result<Value> SurfaceProperty::Validate(const Value& value) const
	{
		switch (Type)
		{
			case SurfacePropertyType::Float:
			{
				if (!value.IsNumber())
					return Error("{} expects a number (got {})", Name, Describe(value));
				const double number = *value.ToFloat();
				if (!std::isfinite(number))
					return Error("{} must be finite", Name);
				if (Range && (number < Range->x || number > Range->y))
					return Error("{} must be between {} and {} (got {})", Name, Range->x, Range->y, number);
				return Value::Float(number);
			}
			case SurfacePropertyType::Float2:
			{
				Result<glm::vec2> vector = value.ToVec2();
				if (vector.IsError() || !std::isfinite(vector->x) || !std::isfinite(vector->y))
					return Error("{} expects 2 finite numbers (got {})", Name, Describe(value));
				return Value::Vec2(*vector);
			}
			case SurfacePropertyType::Float3:
			{
				Result<glm::vec3> vector = value.ToVec3();
				if (vector.IsError() || !IsFinite(glm::vec4(*vector, 0.0f)))
					return Error("{} expects 3 finite numbers (got {})", Name, Describe(value));
				return Value::Vec3(*vector);
			}
			case SurfacePropertyType::Float4:
			{
				Result<glm::vec4> vector = value.ToVec4();
				if (vector.IsError() || !IsFinite(*vector))
					return Error("{} expects 4 finite numbers (got {})", Name, Describe(value));
				return Value::Vec4(*vector);
			}
			case SurfacePropertyType::Color:
			{
				Result<glm::vec4> color = value.ToVec4();
				if (color.IsError())
				{
					Result<glm::vec3> rgb = value.ToVec3();
					if (rgb.IsOk())
						color = glm::vec4(*rgb, 1.0f);
				}
				if (color.IsError() || !IsFinite(*color))
					return Error("{} expects a colour with 3 or 4 finite components (got {})", Name, Describe(value));
				return Value::Color4(*color);
			}
			case SurfacePropertyType::Texture:
			{
				if (value.GetType() != ValueType::Asset)
					return Error("{} expects a texture (got {})", Name, Describe(value));
				return Value::Asset(value.GetAsset().Handle, AssetType::Texture2D);
			}
		}
		return Error("{} has an unknown type", Name);
	}

	glm::vec4 SurfaceProperty::Resolve(const Value* value, std::string* problem) const
	{
		if (!value || IsTexture())
			return Default;
		glm::vec4 result = Default;
		bool usable = false;
		const uint32_t components = GetComponentCount();
		switch (value->GetType())
		{
			case ValueType::Int:
			case ValueType::Float:
				if (components == 1)
				{
					result.x = static_cast<float>(*value->ToFloat());
					usable = true;
				}
				break;
			case ValueType::Vec2:
				if (components <= 2)
				{
					result = glm::vec4(value->GetVec2(), 0.0f, 0.0f);
					usable = components == 2;
				}
				break;
			case ValueType::Vec3:
			case ValueType::Color3:
				if (components >= 2 && components <= 3)
				{
					result = glm::vec4(value->GetVec3(), 0.0f);
					usable = true;
				}
				else if (Type == SurfacePropertyType::Color)
				{
					result = glm::vec4(value->GetVec3(), 1.0f);
					usable = true;
				}
				break;
			case ValueType::Vec4:
			case ValueType::Color4:
				if (components >= 2)
				{
					result = value->GetVec4();
					usable = true;
				}
				break;
			default: break;
		}
		if (usable && components < 4)
		{
			for (uint32_t i = components; i < 4; i++)
				result[static_cast<glm::length_t>(i)] = 0.0f;
		}
		if (!usable || !IsFinite(result))
		{
			if (problem)
				*problem = fmt::format("{}: a stored {} does not fit a {} property; the default was used", Name, Describe(*value), SurfacePropertyTypeToString(Type));
			return Default;
		}
		if (Range)
		{
			const float clamped = std::min(std::max(result.x, Range->x), Range->y);
			if (clamped != result.x && problem)
				*problem = fmt::format("{}: {} is outside [{}, {}]; {} was used", Name, result.x, Range->x, Range->y, clamped);
			result.x = clamped;
		}
		return result;
	}

	AssetHandle SurfaceProperty::ResolveTexture(const Value* value, std::string* problem) const
	{
		if (!value || !IsTexture())
			return 0;
		if (value->GetType() != ValueType::Asset)
		{
			if (problem)
				*problem = fmt::format("{}: a stored {} is not a texture; the default was used", Name, Describe(*value));
			return 0;
		}
		return value->GetAsset().Handle;
	}

	// --- SurfaceShaderDiagnostic -----------------------------------------------------------------------

	std::string SurfaceShaderDiagnostic::Format(std::string_view assetPath) const
	{
		if (Line == 0)
			return fmt::format("{}: {}", assetPath, Message);
		if (Column == 0)
			return fmt::format("{}:{}: {}", assetPath, Line, Message);
		return fmt::format("{}:{}:{}: {}", assetPath, Line, Column, Message);
	}

	// --- SurfaceShaderSource ---------------------------------------------------------------------------

	SurfaceShaderSource SurfaceShaderSource::Parse(std::string_view text)
	{
		SurfaceShaderSource source;
		const auto addError = [&source](uint32_t line, uint32_t column, std::string message) {
			if (source.Errors.size() < MaxDiagnostics)
				source.Errors.push_back({ line, column, std::move(message) });
		};
		if (text.size() > MaxSourceBytes)
		{
			addError(0, 0, fmt::format("the file is {} bytes; surface shaders are at most {} bytes", text.size(), MaxSourceBytes));
			return source;
		}
		if (text.find('\0') != std::string_view::npos)
		{
			addError(0, 0, "the file contains a NUL byte (not a text file)");
			return source;
		}

		// Physical lines (a CR before the LF is dropped).
		std::vector<std::string_view> lines;
		for (size_t lineStart = 0;;)
		{
			size_t lineEnd = text.find('\n', lineStart);
			const bool last = lineEnd == std::string_view::npos;
			std::string_view line = text.substr(lineStart, (last ? text.size() : lineEnd) - lineStart);
			if (line.ends_with('\r'))
				line.remove_suffix(1);
			lines.push_back(line);
			if (last)
				break;
			lineStart = lineEnd + 1;
		}

		// Directives are found in the normalised source, so splices, comments before the '#' and the
		// %: digraph cannot hide an include (Docs/Design/Materials.md §2.3).
		const NormalizedSource normalized = Normalize(lines);
		const std::string_view clean = normalized.Clean;
		std::vector<bool> blanked(lines.size(), false);
		size_t values = 0;
		size_t textures = 0;
		for (size_t lineStart = 0; lineStart < clean.size();)
		{
			const size_t lineEnd = std::min(clean.find('\n', lineStart), clean.size());
			const std::string_view line = clean.substr(lineStart, lineEnd - lineStart);
			const uint32_t lineNumber = normalized.LineOf[lineStart];
			const uint32_t lastLine = normalized.LineOf[std::min(lineEnd, clean.size() - 1)];
			const auto blank = [&]() {
				for (uint32_t physical = lineNumber; physical <= lastLine; physical++)
					blanked[physical - 1] = true;
			};
			lineStart = lineEnd + 1;

			size_t position = 0;
			while (position < line.size() && IsDirectiveBlank(line[position]))
				position++;
			size_t hashLength = 0;
			if (line.substr(position).starts_with('#'))
				hashLength = 1;
			else if (line.substr(position).starts_with("%:"))
				hashLength = 2;
			if (hashLength == 0)
				continue;
			const uint32_t column = static_cast<uint32_t>(position + 1);
			size_t name = position + hashLength;
			while (name < line.size() && IsDirectiveBlank(line[name]))
				name++;
			size_t nameEnd = name;
			while (nameEnd < line.size() && IsIdentifierChar(line[nameEnd]))
				nameEnd++;
			const std::string_view directive = line.substr(name, nameEnd - name);

			if (directive == "include" || directive == "include_next" || directive == "import" || directive == "embed")
			{
				addError(lineNumber, column, fmt::format("#{} is not supported: a surface shader is one file (the engine's helpers are already in scope)", directive));
				blank();
				continue;
			}
			if (directive != "pragma")
				continue;
			size_t keyword = nameEnd;
			while (keyword < line.size() && IsDirectiveBlank(line[keyword]))
				keyword++;
			const std::string_view pragma = line.substr(keyword);
			if (keyword == nameEnd || !pragma.starts_with("property") || (pragma.size() > 8 && !IsDirectiveBlank(pragma[8])))
				continue;

			blank();
			Result<ParsedProperty> parsed = ParseDeclaration(line, keyword + 8);
			Result<void> applied = parsed.IsOk() ? ApplyDefault(*parsed) : Result<void>();
			if (parsed.IsError())
				addError(lineNumber, 0, std::string(parsed.GetError()));
			else if (applied.IsError())
				addError(lineNumber, 0, fmt::format("{}: {}", parsed->Property.Name, applied.GetError()));
			else
			{
				SurfaceProperty& property = parsed->Property;
				property.Line = lineNumber;
				const auto sameName = [&](const SurfaceProperty& other) {
					return other.Name == property.Name || (other.IsTexture() && other.Name + "Sampler" == property.Name) || (property.IsTexture() && property.Name + "Sampler" == other.Name);
				};
				if (std::any_of(source.Properties.begin(), source.Properties.end(), sameName))
					addError(lineNumber, 0, fmt::format("{}: the name is already used (by a property or a texture's sampler)", property.Name));
				else if (property.IsTexture() && textures == MaxTextureProperties)
					addError(lineNumber, 0, fmt::format("{}: a surface shader has at most {} texture properties", property.Name, MaxTextureProperties));
				else if (!property.IsTexture() && values == MaxValueProperties)
					addError(lineNumber, 0, fmt::format("{}: a surface shader has at most {} value properties", property.Name, MaxValueProperties));
				else
				{
					property.Slot = static_cast<uint32_t>(property.IsTexture() ? textures++ : values++);
					source.Properties.push_back(std::move(property));
				}
			}
		}

		// __has_include probes whether files exist, wherever it appears.
		for (const std::string_view probe : { "__has_include", "__has_include_next" })
		{
			if (!ContainsIdentifier(clean, probe))
				continue;
			const size_t at = clean.find(probe);
			addError(normalized.LineOf[at], 0, fmt::format("{} is not supported: a surface shader reads no other files", probe));
		}

		// The trigraphs for '#' and '\' could spell a directive or a splice the scan above does not see
		// (whether dxc replaces trigraphs is its own choice), so neither is accepted anywhere. The '\?'
		// escapes keep the C++ compiler from seeing a trigraph here.
		for (const std::string_view trigraph : { std::string_view("\?\?="), std::string_view("\?\?/") })
		{
			const size_t at = text.find(trigraph);
			if (at == std::string_view::npos)
				continue;
			const uint32_t line = static_cast<uint32_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n') + 1);
			addError(line, 0, fmt::format("the trigraph {} is not supported: write {} instead", trigraph, trigraph[2] == '=' ? "#" : "\\"));
		}

		// The code dxc compiles: the file with its directive lines blanked, so line numbers stay.
		source.Body.reserve(text.size());
		for (size_t index = 0; index < lines.size(); index++)
		{
			if (!blanked[index])
				source.Body.append(lines[index]);
			if (index + 1 < lines.size())
				source.Body.push_back('\n');
		}

		if (!DefinesSurfaceFunction(clean))
			addError(0, 0, "no surface function: define void Surface(SurfaceInput input, inout SurfaceOutput output)");
		return source;
	}

	const SurfaceProperty* SurfaceShaderSource::Find(std::string_view name) const
	{
		for (const SurfaceProperty& property : Properties)
		{
			if (property.Name == name)
				return &property;
		}
		return nullptr;
	}

	std::string SurfaceShaderSource::GenerateWrapper(std::string_view assetPath) const
	{
		const std::string file = QuoteForLine(assetPath);
		std::string out = "// Generated by Melaphyre: a surface shader's property declarations, then its code.\n";
		const bool hasValues = std::any_of(Properties.begin(), Properties.end(), [](const SurfaceProperty& property) { return !property.IsTexture(); });
		if (hasValues)
		{
			// One 16-byte slot per property: a member followed by scalar padding gives the same offsets
			// under HLSL packing and SPIR-V's relaxed std140 rules (Docs/Design/Materials.md §3.2).
			out += "cbuffer SurfaceParameters : register(b1, space2)\n{\n";
			for (const SurfaceProperty& property : Properties)
			{
				if (property.IsTexture())
					continue;
				out += fmt::format("#line {} {}\n\t{} {};", property.Line, file, HlslType(property.Type), property.Name);
				for (uint32_t pad = property.GetComponentCount(); pad < 4; pad++)
					out += fmt::format(" float MP_Padding{}_{};", property.Slot, pad);
				out += '\n';
			}
			out += "};\n";
		}
		for (const SurfaceProperty& property : Properties)
		{
			if (!property.IsTexture())
				continue;
			const uint32_t slot = 5 + property.Slot;
			out += fmt::format("#line {} {}\nTexture2D<float4> {} : register(t{}, space2);\nSamplerState {}Sampler : register(s{}, space2);\n", property.Line, file, property.Name, slot, property.Name, slot);
		}
		out += fmt::format("#line 1 {}\n", file);
		out += Body;
		out += '\n';
		return out;
	}

	uint32_t GetSurfaceConstantSize(std::span<const SurfaceProperty> properties)
	{
		const size_t values = static_cast<size_t>(std::count_if(properties.begin(), properties.end(), [](const SurfaceProperty& property) { return !property.IsTexture(); }));
		return static_cast<uint32_t>(std::max<size_t>(values, 1) * SurfaceShaderSource::ConstantSlotSize);
	}

	// --- SurfaceShader ---------------------------------------------------------------------------------

	SurfaceShader::SurfaceShader(std::string assetPath, std::vector<SurfaceProperty> properties, std::vector<SurfaceShaderDiagnostic> errors, ProgramArray programs)
		: m_AssetPath(std::move(assetPath)), m_Properties(std::move(properties)), m_Errors(std::move(errors)), m_Programs(std::move(programs))
	{
	}

	const SurfaceProperty* SurfaceShader::FindProperty(std::string_view name) const
	{
		for (const SurfaceProperty& property : m_Properties)
		{
			if (property.Name == name)
				return &property;
		}
		return nullptr;
	}

	bool SurfaceShader::IsCompiled() const
	{
		return m_Errors.empty() && std::all_of(m_Programs.begin(), m_Programs.end(), [](const std::vector<uint32_t>& program) { return !program.empty(); });
	}

	std::vector<std::string> SurfaceShader::FormatErrors() const
	{
		std::vector<std::string> lines;
		lines.reserve(m_Errors.size());
		for (const SurfaceShaderDiagnostic& error : m_Errors)
			lines.push_back(error.Format(m_AssetPath));
		return lines;
	}

	std::vector<uint8_t> SurfaceShader::BuildConstants(const MaterialProperties& properties, std::vector<std::string>* problems) const
	{
		std::vector<uint8_t> constants(GetConstantSize(), 0);
		for (const SurfaceProperty& property : m_Properties)
		{
			if (property.IsTexture())
				continue;
			std::string problem;
			glm::vec4 value = property.Resolve(properties.FindParameter(property.Name), &problem);
			if (!problem.empty() && problems)
				problems->push_back(std::move(problem));
			if (property.Type == SurfacePropertyType::Color)
				value = glm::vec4(ColorSpace::SrgbToLinear(value.r), ColorSpace::SrgbToLinear(value.g), ColorSpace::SrgbToLinear(value.b), value.a);
			const float components[4] = { value.x, value.y, value.z, value.w };
			std::memcpy(constants.data() + static_cast<size_t>(property.Slot) * SurfaceShaderSource::ConstantSlotSize, components, sizeof(components));
		}
		if (problems)
		{
			for (const MaterialParameter& parameter : properties.Parameters)
			{
				if (!FindProperty(parameter.Name))
					problems->push_back(fmt::format("{}: the shader declares no such property; the value is kept but unused", parameter.Name));
			}
		}
		return constants;
	}

	std::vector<AssetHandle> SurfaceShader::GetTextures(const MaterialProperties& properties, std::vector<std::string>* problems) const
	{
		std::vector<AssetHandle> textures;
		for (const SurfaceProperty& property : m_Properties)
		{
			if (!property.IsTexture())
				continue;
			std::string problem;
			const AssetHandle texture = property.ResolveTexture(properties.FindParameter(property.Name), &problem);
			if (!problem.empty() && problems)
				problems->push_back(std::move(problem));
			if (textures.size() <= property.Slot)
				textures.resize(property.Slot + 1, AssetHandle(0));
			textures[property.Slot] = texture;
		}
		return textures;
	}

	// --- MaterialParameters ----------------------------------------------------------------------------

	Ref<SurfaceShader> MaterialParameters::FindShader(AssetHandle shader)
	{
		AssetManagerBase& assets = AssetManager::GetActive();
		if (static_cast<uint64_t>(shader) == 0 || assets.GetAssetType(shader) != AssetType::SurfaceShader)
			return nullptr;
		return assets.GetAsset<SurfaceShader>(shader);
	}

	Result<const SurfaceProperty*> MaterialParameters::FindProperty(const SurfaceShader* shader, const MaterialProperties& properties, std::string_view name)
	{
		if (!shader)
		{
			if (static_cast<uint64_t>(properties.Shader) == 0)
				return Error("the material has no surface shader");
			return Error("the material's shader {} is missing or not a surface shader", properties.Shader);
		}
		if (const SurfaceProperty* property = shader->FindProperty(name))
			return property;
		std::vector<std::string_view> names;
		for (const SurfaceProperty& property : shader->GetProperties())
			names.push_back(property.Name);
		if (names.empty())
			return Error("the shader '{}' declares no properties ('{}' was asked for)", shader->GetAssetPath(), name);
		return Error("the shader '{}' has no property '{}' (it declares {})", shader->GetAssetPath(), name, fmt::join(names, ", "));
	}

	Result<Value> MaterialParameters::Get(const MaterialProperties& properties, std::string_view name)
	{
		const Ref<SurfaceShader> shader = FindShader(properties.Shader);
		Result<const SurfaceProperty*> property = FindProperty(shader.get(), properties, name);
		if (property.IsError())
			return Error(property.GetError());
		if (const Value* stored = properties.FindParameter(name))
		{
			if (Result<Value> valid = (*property)->Validate(*stored); valid.IsOk())
				return valid;
		}
		return (*property)->GetDefaultValue();
	}

	Result<void> MaterialParameters::Set(MaterialProperties& properties, std::string_view name, const Value& value)
	{
		const Ref<SurfaceShader> shader = FindShader(properties.Shader);
		Result<const SurfaceProperty*> property = FindProperty(shader.get(), properties, name);
		if (property.IsError())
			return Error(property.GetError());
		if (value.GetType() == ValueType::None)
		{
			properties.RemoveParameter(name);
			return {};
		}
		Result<Value> validated = (*property)->Validate(value);
		if (validated.IsError())
			return Error(validated.GetError());
		if ((*property)->IsTexture())
		{
			const AssetHandle texture = validated->GetAsset().Handle;
			if (static_cast<uint64_t>(texture) == 0)
			{
				properties.RemoveParameter(name);
				return {};
			}
			const AssetType type = AssetManager::GetActive().GetAssetType(texture);
			if (type != AssetType::Texture2D)
				return Error("{} expects a Texture2D (got {})", name, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
		}
		if (!properties.FindParameter(name) && properties.Parameters.size() >= MaxMaterialParameters)
			return Error("a material holds at most {} parameter values", MaxMaterialParameters);
		properties.SetParameter(name, std::move(*validated));
		return {};
	}

}
