#pragma once

#include "Melaphyre/Core/Result.h"

#include <nlohmann/json.hpp>

#include <string_view>

namespace Melaphyre {

	class Scene;

	// The "Scene", "Entity" and "Prefs" services of NativeApi::InvokeEngineJson (PluginEngineFunctions.h):
	// what Lua's Scene, Entity and Prefs offer beyond the functions with a NativeApi entry of their own.
	class PluginSceneFunctions
	{
	public:
		static Result<nlohmann::json> InvokeScene(Scene& scene, std::string_view function, const nlohmann::json& arguments);
		// The first argument is always the entity.
		static Result<nlohmann::json> InvokeEntity(Scene& scene, std::string_view function, const nlohmann::json& arguments);
		static Result<nlohmann::json> InvokePrefs(std::string_view function, const nlohmann::json& arguments);
	};

}
