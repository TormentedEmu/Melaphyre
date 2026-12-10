#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Scene/Entity.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	struct ComponentInfo;
	class Scene;

	// Reads the JSON arguments of the engine functions plugins call (PluginEngineFunctions.h) and writes
	// their results. Plugins are user code: every argument is checked, and the errors name it.
	class PluginArguments
	{
	public:
		// The argument at `index`; null when it is missing or JSON null (the function's default).
		static const nlohmann::json* Argument(const nlohmann::json& arguments, size_t index);
		static Result<std::string> StringArgument(const nlohmann::json& arguments, size_t index, std::string_view name);
		static Result<int64_t> IntegerArgument(const nlohmann::json& arguments, size_t index, std::string_view name, int64_t minimum, int64_t maximum);
		static Result<float> FloatArgument(const nlohmann::json& arguments, size_t index, std::string_view name, std::optional<float> fallback = std::nullopt);
		static Result<bool> BoolArgument(const nlohmann::json& arguments, size_t index, std::string_view name);
		static Result<glm::vec3> VectorArgument(const nlohmann::json& arguments, size_t index, std::string_view name);
		// A rotation [x, y, z, w], normalized.
		static Result<glm::quat> RotationArgument(const nlohmann::json& arguments, size_t index, std::string_view name);
		// An entity by its ID (a decimal string), live: not destroyed, not waiting to be.
		static Result<Entity> EntityArgument(Scene& scene, const nlohmann::json& arguments, size_t index, std::string_view name);
		// The same, or no entity when the argument is missing or null.
		static Result<Entity> OptionalEntityArgument(Scene& scene, const nlohmann::json& arguments, size_t index, std::string_view name);

		static nlohmann::json VectorJson(const glm::vec3& value);
		static nlohmann::json RotationJson(const glm::quat& value);
		// An entity's ID, or null for no entity.
		static nlohmann::json EntityJson(Entity entity);
		// The IDs of the live entities of a list.
		static nlohmann::json EntityListJson(const std::vector<Entity>& entities);

		// A live entity of the scene (not destroyed, not waiting to be destroyed).
		static Entity FindLiveEntity(Scene& scene, uint64_t id);
		// Components plugins may use: the scriptable ones (not Hidden), as for Lua.
		static const ComponentInfo* FindComponentType(std::string_view name);
		// A decimal ID.
		static std::optional<uint64_t> ParseID(std::string_view text);
	};

}
