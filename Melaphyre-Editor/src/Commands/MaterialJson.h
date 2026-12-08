#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Reflection/Reflection.h"

namespace Melaphyre {

	class CommandContext;

	// The most material slots material.assign gives a renderer (`slot` is below it; a mistyped slot cannot grow
	// a renderer's list without bound); a mesh has one per submesh, and drops on a slot past it take every slot.
	inline constexpr uint32_t MaxMaterialSlots = 256;

	// Material properties (.mat files) through the same field machinery as components: the keys are
	// the .mat keys (ShadingModel, BaseColor, Roughness, BaseColorMap, Shader, ...), values use the
	// component conventions. "Parameters" (an object of the surface shader's property values) is handled
	// beside the fields (Docs/Design/Materials.md §6).
	class MaterialJson
	{
	public:
		// A ComponentInfo named "Material" whose fields read and write MaterialProperties (it is not
		// registered as a component).
		static const ComponentInfo& GetFields();
		// The material's values. "Parameters" holds every property the shader declares (the stored value,
		// else the default) and stored values the shader does not declare; without a shader, the stored
		// values.
		static Json ToWire(const MaterialProperties& properties, const SurfaceShader* shader = nullptr);
		// Validates every value first, then writes them. Parameters are checked against the shader the
		// material has after the other values (an unknown name, a wrong type or a value outside the range
		// is an error); null removes a stored value (the default applies).
		static std::optional<CommandError> Apply(CommandContext& context, MaterialProperties& properties, const Json& values);

		// A field for one shader property: its name, value type, range and texture filter.
		static FieldInfo MakeParameterField(const SurfaceProperty& property);
		// { "compiled", "properties": [{ name, type, default, min, max, line }], "errors": ["file:line: ..."] }
		static Json DescribeShader(const SurfaceShader& shader);
	};

}
