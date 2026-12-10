#include "mppch.h"
#include "PluginArguments.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Scene.h"

#include <array>
#include <charconv>
#include <cmath>

namespace Melaphyre {

	const nlohmann::json* PluginArguments::Argument(const nlohmann::json& arguments, size_t index)
	{
		return index < arguments.size() && !arguments[index].is_null() ? &arguments[index] : nullptr;
	}

	Result<std::string> PluginArguments::StringArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
			return Error("{} is required", name);
		if (!value->is_string())
			return Error("{} must be a string", name);
		return value->get<std::string>();
	}

	Result<int64_t> PluginArguments::IntegerArgument(const nlohmann::json& arguments, size_t index, std::string_view name, int64_t minimum, int64_t maximum)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
			return Error("{} is required", name);
		if (!value->is_number_integer())
			return Error("{} must be a whole number", name);
		const int64_t number = value->is_number_unsigned() && value->get<uint64_t>() > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : value->get<int64_t>();
		if (number < minimum || number > maximum)
			return Error("{} must be {} to {} (got {})", name, minimum, maximum, number);
		return number;
	}

	Result<float> PluginArguments::FloatArgument(const nlohmann::json& arguments, size_t index, std::string_view name, std::optional<float> fallback)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
		{
			if (fallback)
				return *fallback;
			return Error("{} is required", name);
		}
		if (!value->is_number())
			return Error("{} must be a number", name);
		const double number = value->get<double>();
		if (!std::isfinite(number))
			return Error("{} must be finite", name);
		if (!Math::IsFiniteFloat(number))
			return Error("{} is out of the float range (got {})", name, number);
		return static_cast<float>(number);
	}

	Result<bool> PluginArguments::BoolArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
			return Error("{} is required", name);
		if (!value->is_boolean())
			return Error("{} must be true or false", name);
		return value->get<bool>();
	}

	Result<glm::vec3> PluginArguments::VectorArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
			return Error("{} is required", name);
		if (!value->is_array() || value->size() != 3)
			return Error("{} must be [x, y, z]", name);
		glm::vec3 result(0.0f);
		for (size_t i = 0; i < 3; i++)
		{
			if (!(*value)[i].is_number() || !Math::IsFiniteFloat((*value)[i].get<double>()))
				return Error("{} must be three finite numbers in the float range", name);
			result[static_cast<glm::length_t>(i)] = static_cast<float>((*value)[i].get<double>());
		}
		return result;
	}

	nlohmann::json PluginArguments::VectorJson(const glm::vec3& value)
	{
		return nlohmann::json::array({ value.x, value.y, value.z });
	}

	Entity PluginArguments::FindLiveEntity(Scene& scene, uint64_t id)
	{
		if (id == 0)
			return {};
		Entity entity = scene.GetEntityByUUID(UUID(id));
		if (!entity || scene.IsPendingDestroy(entity))
			return {};
		return entity;
	}

	const ComponentInfo* PluginArguments::FindComponentType(std::string_view name)
	{
		const ComponentInfo* info = ComponentRegistry::Find(name);
		return info && !info->HasFlag(ComponentFlags::Hidden) ? info : nullptr;
	}

	std::optional<uint64_t> PluginArguments::ParseID(std::string_view text)
	{
		uint64_t id = 0;
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
		if (error != std::errc() || end != text.data() + text.size())
			return std::nullopt;
		return id;
	}

	Result<Entity> PluginArguments::EntityArgument(Scene& scene, const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		Result<std::string> text = StringArgument(arguments, index, name);
		if (text.IsError())
			return Error(text.GetError());
		Entity entity = FindLiveEntity(scene, ParseID(*text).value_or(0));
		if (!entity)
			return Error("the entity {} does not exist", *text);
		return entity;
	}

	Result<Entity> PluginArguments::OptionalEntityArgument(Scene& scene, const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		if (!Argument(arguments, index))
			return Entity();
		return EntityArgument(scene, arguments, index, name);
	}

	Result<glm::quat> PluginArguments::RotationArgument(const nlohmann::json& arguments, size_t index, std::string_view name)
	{
		const nlohmann::json* value = Argument(arguments, index);
		if (!value)
			return Error("{} is required", name);
		if (!value->is_array() || value->size() != 4)
			return Error("{} must be [x, y, z, w]", name);
		std::array<float, 4> numbers = {};
		for (size_t i = 0; i < numbers.size(); i++)
		{
			if (!(*value)[i].is_number() || !Math::IsFiniteFloat((*value)[i].get<double>()))
				return Error("{} must be four finite numbers in the float range", name);
			numbers[i] = static_cast<float>((*value)[i].get<double>());
		}
		const glm::quat rotation(numbers[3], numbers[0], numbers[1], numbers[2]);
		const float length = glm::length(rotation);
		if (!std::isfinite(length) || length < 1e-6f)
			return Error("{} must not be zero", name);
		return rotation / length;
	}

	nlohmann::json PluginArguments::RotationJson(const glm::quat& value)
	{
		return nlohmann::json::array({ value.x, value.y, value.z, value.w });
	}

	nlohmann::json PluginArguments::EntityJson(Entity entity)
	{
		return entity ? nlohmann::json(std::to_string(static_cast<uint64_t>(entity.GetUUID()))) : nlohmann::json();
	}

	nlohmann::json PluginArguments::EntityListJson(const std::vector<Entity>& entities)
	{
		nlohmann::json list = nlohmann::json::array();
		for (const Entity& entity : entities)
		{
			if (entity && !entity.GetScene()->IsPendingDestroy(entity))
				list.push_back(EntityJson(entity));
		}
		return list;
	}

}
