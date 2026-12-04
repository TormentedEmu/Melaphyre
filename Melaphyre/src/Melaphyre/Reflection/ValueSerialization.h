#pragma once

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/Value.h"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace YAML {

	class Emitter;
	class Node;

}

namespace Melaphyre {

	// Resolves asset references written as text ("Assets/Materials/Red.mat", "Builtin/Cube") to
	// handles. Implemented by the asset manager; serializers work without one (text references then
	// resolve to no asset, with a warning).
	class IAssetReferenceResolver
	{
	public:
		virtual ~IAssetReferenceResolver() = default;
		virtual std::optional<AssetHandle> Resolve(std::string_view reference, AssetType expectedType) const = 0;
	};

	// What a reader needs besides the text: the expected type (None infers it from the data), enum
	// names, the asset type of references, a resolver for text asset references, and a list that
	// collects non-fatal problems.
	struct ValueReadContext
	{
		ValueType ExpectedType = ValueType::None;
		ValueType ElementType = ValueType::None; // for arrays
		AssetType AssetFilter = AssetType::None;
		const std::vector<std::string>* EnumNames = nullptr;
		const IAssetReferenceResolver* Resolver = nullptr;
		std::vector<std::string>* Warnings = nullptr;

		static ValueReadContext ForField(const FieldInfo& field, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings);
	};

	struct ValueWriteContext
	{
		const std::vector<std::string>* EnumNames = nullptr; // enums are written by name when given
		ValueType ElementType = ValueType::None;             // the declared element type of an Array field
		// The reader will not know the type (elements of maps and of untyped arrays): entity and
		// asset references are tagged (!entity, !asset) and whole floats keep a ".0".
		bool Untyped = false;

		static ValueWriteContext ForField(const FieldInfo& field);
	};

	// YAML: numbers use the shortest text that reads back exactly (as a float when the value is a
	// float); vectors and colors are flow sequences; rotations are Euler degrees; entity and asset
	// references are integers; enums are names. When no type is expected, the type is inferred:
	// quoted scalars are strings, !entity/!asset tags mark references, and integers beyond the int64
	// range are entity references. Readers reject nesting deeper than 64 levels and documents that
	// expand (through YAML aliases) to more than a million elements.
	void WriteValue(YAML::Emitter& out, const Value& value, const ValueWriteContext& context = {});
	Result<Value> ReadValue(const YAML::Node& node, const ValueReadContext& context = {});

	// JSON (remote control): the same shapes, except that entity and asset IDs are strings so
	// clients without 64-bit integers (JavaScript) keep them exact. Readers accept numbers too.
	nlohmann::json ValueToJson(const Value& value, const ValueWriteContext& context = {});
	Result<Value> ValueFromJson(const nlohmann::json& json, const ValueReadContext& context = {});

	// The shortest decimal text for a number, preferring float precision when exact.
	std::string FormatNumber(double value);

}
