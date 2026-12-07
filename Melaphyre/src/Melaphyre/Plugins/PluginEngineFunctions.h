#pragma once

#include "Melaphyre/Core/Result.h"

#include <nlohmann/json.hpp>

#include <string_view>

namespace Melaphyre {

	class Scene;

	// The functions of NativeApi::InvokeEngineJson (Docs/Design/CSharpPlugins.md §4): engine services that
	// have no NativeApi entry of their own, named "<Service>.<Function>" ("InputActions.IsPressed").
	// `arguments` is a JSON array; the result is the function's JSON result or an error (the caller names the
	// function). Every argument is validated: plugins are user code.
	Result<nlohmann::json> InvokeEngineFunction(Scene& scene, std::string_view function, const nlohmann::json& arguments);

}
