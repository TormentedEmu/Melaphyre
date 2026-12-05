#pragma once

#include "Commands/Json.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// A JSON Schema (2020-12) built in C++. The builder can emit only the subset that the validator
	// implements (Docs/Design/RemoteControl.md §2.2): type (one type, optionally nullable),
	// properties, required, additionalProperties (false or a schema), items, minItems, maxItems,
	// minProperties, enum, minimum, maximum, minLength, maxLength, anyOf, $ref to "#/$defs/<Name>"
	// (shared definitions, see SchemaDefinitions), and the annotations title, description, default,
	// examples, contentEncoding and contentMediaType.
	//
	//   Schema params = Schema::Object()
	//       .Required("entity", Schema::Ref("EntityRef"))
	//       .Property("name", Schema::String().MinLength(1).MaxLength(256).Description("New name."))
	//       .Property("select", Schema::Boolean().Default(false));
	//
	// Object() schemas are closed (additionalProperties: false) unless AnyProperties() is called.
	class Schema
	{
	public:
		Schema() = default;

		static Schema Object();
		static Schema String();
		static Schema Integer();
		static Schema Number();
		static Schema Boolean();
		static Schema Array(const Schema& items);
		static Schema Enum(std::initializer_list<std::string_view> values);
		static Schema Enum(const std::vector<std::string>& values);
		// "$ref": "#/$defs/<definition>"; the definition must exist in SchemaDefinitions.
		static Schema Ref(std::string_view definition);
		// Any JSON value.
		static Schema Any();
		// An object whose property values all match `values` (a dictionary).
		static Schema Map(const Schema& values);
		static Schema AnyOf(std::initializer_list<Schema> alternatives);
		// A schema written as JSON (it must stay within the supported subset).
		static Schema FromJson(Json json) { return Schema(std::move(json)); }

		Schema& Title(std::string_view title);
		Schema& Description(std::string_view description);
		Schema& Default(Json value);
		Schema& Minimum(double minimum);
		Schema& Maximum(double maximum);
		Schema& Range(double minimum, double maximum);
		Schema& MinLength(uint64_t length);
		Schema& MaxLength(uint64_t length);
		Schema& MinItems(uint64_t count);
		Schema& MaxItems(uint64_t count);
		Schema& MinProperties(uint64_t count);
		// Also accepts null.
		Schema& Nullable();
		// Objects: an optional / a required property, in declaration order.
		Schema& Property(std::string_view name, const Schema& schema);
		Schema& Required(std::string_view name, const Schema& schema);
		// Objects: any further properties are allowed.
		Schema& AnyProperties();
		Schema& ContentEncoding(std::string_view encoding);
		Schema& ContentMediaType(std::string_view mediaType);

		const Json& ToJson() const { return m_Json; }
		// The default of an object property (the "default" annotation), or null.
		const Json& GetPropertyDefault(std::string_view property) const;
		bool HasProperty(std::string_view property) const;
	private:
		explicit Schema(Json json)
			: m_Json(std::move(json))
		{
		}
	private:
		Json m_Json = Json::object();
	};

	// The shared "$defs" (EntityRef, AssetRef, ProjectPath, Vec3, Euler, Color, EntityInfo, ...).
	// Registered once at startup by the command layer; command schemas refer to them with Schema::Ref.
	class SchemaDefinitions
	{
	public:
		static void Register(std::string_view name, const Schema& schema);
		static const Json* Find(std::string_view name);
		// { name: schema } for every definition, sorted by name.
		static Json GetAll();
	};

	struct SchemaViolation
	{
		std::string Pointer; // JSON Pointer of the offending value ("/position/2"); "" for the root
		std::string Message; // "expected number, got string"
	};

	class SchemaValidator
	{
	public:
		// Every violation of `value` against `schema` (not only the first), at most `maxViolations`.
		// Unknown properties come with a closest-name suggestion.
		static std::vector<SchemaViolation> Validate(const Json& schema, const Json& value, size_t maxViolations = 50);
		// The schema with every $ref replaced by its definition (definitions are not recursive), for
		// clients that do not resolve references (MCP tool input schemas).
		static Json InlineReferences(const Json& schema);
		// Checks that a schema uses only the supported subset (tests and command registration).
		static std::vector<std::string> CheckSubset(const Json& schema);
	};

}
