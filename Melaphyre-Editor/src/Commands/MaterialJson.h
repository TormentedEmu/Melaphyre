#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Reflection/Reflection.h"

namespace Melaphyre {

	class CommandContext;

	// Material properties (.mat files) through the same field machinery as components: the keys are
	// the .mat keys (BaseColor, Roughness, BaseColorMap, ...), values use the component conventions.
	class MaterialJson
	{
	public:
		// A ComponentInfo named "Material" whose fields read and write MaterialProperties (it is not
		// registered as a component).
		static const ComponentInfo& GetFields();
		static Json ToWire(const MaterialProperties& properties);
		// Validates every value first, then writes them.
		static std::optional<CommandError> Apply(CommandContext& context, MaterialProperties& properties, const Json& values);
	};

}
