#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/CameraProjection.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

// Camera: the main camera and conversions between screen pixels and the world (CameraProjection,
// the engine's projection conventions). Screen points are pixels from the top-left corner of the view
// the host reports (ScriptEngine::SetScreenSize), the same pixels as Input.mousePosition. Registered
// before the component bindings, so the Camera component is documented as CameraComponent.

namespace Melaphyre {

	namespace {

		// The camera argument (an Entity with a Camera component) or the primary camera; invalid when
		// the scene has none.
		Entity ResolveCamera(lua_State* L, const sol::stack_object& camera, Scene& scene, std::string_view what)
		{
			if (!camera.valid() || camera.get_type() == sol::type::lua_nil)
				return scene.GetPrimaryCameraEntity();
			ScriptEntity* entity = ToScriptEntity(L, camera.stack_index());
			if (!entity)
				ScriptRaise(L, "{}: camera must be an Entity or nil (got {})", what, LuaTypeName(L, camera.stack_index()));
			Entity resolved = ResolveEntity(L, *entity, what);
			if (!resolved.HasComponent<CameraComponent>())
				ScriptRaise(L, "{}: '{}' has no Camera component", what, resolved.GetName());
			return resolved;
		}

		// nullopt (scripts get nil) without a camera or with an empty screen.
		std::optional<CameraProjection> GetProjection(lua_State* L, const sol::stack_object& camera, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			Entity entity = ResolveCamera(L, camera, scene, what);
			if (!entity)
				return std::nullopt;
			const ScriptScreenSize screen = ScriptEngine::GetScreenSize();
			return CameraProjection::Create(entity.GetComponent<CameraComponent>(), scene.GetWorldTransform(entity), glm::vec2(static_cast<float>(screen.Width), static_cast<float>(screen.Height)));
		}

		// A Vec2 or Vec3 screen point; Vec3 keeps z.
		glm::vec3 ToScreenPoint(lua_State* L, const sol::stack_object& point, bool needsDepth, std::string_view what)
		{
			if (point.is<glm::vec3>())
				return point.as<glm::vec3>();
			if (!needsDepth && point.is<glm::vec2>())
				return glm::vec3(point.as<glm::vec2>(), 0.0f);
			ScriptRaise(L, "{} expects a {} (got {})", what, needsDepth ? "Vec3 (x, y in pixels, z = depth)" : "Vec2 or Vec3", LuaTypeName(L, point.stack_index()));
		}

		LuaEntityRef GetMain(sol::this_state state)
		{
			Entity camera = LuaContext::RequireScene(state, "Camera.main").GetPrimaryCameraEntity();
			return LuaEntityRef{ camera ? camera.GetHandle() : entt::null };
		}

		sol::stack_count ScreenToWorldRay(sol::stack_object screenPoint, sol::stack_object camera, sol::this_state state)
		{
			constexpr std::string_view what = "Camera.ScreenToWorldRay";
			const glm::vec3 point = ToScreenPoint(state, screenPoint, false, what);
			std::optional<CameraProjection> projection = GetProjection(state, camera, what);
			if (!projection || !Math::IsFinite(point))
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			const WorldRay ray = projection->ScreenToWorldRay(glm::vec2(point));
			lua_createtable(state, 0, 2);
			sol::stack::push(state, ray.Origin);
			lua_setfield(state, -2, "origin");
			sol::stack::push(state, ray.Direction);
			lua_setfield(state, -2, "direction");
			return sol::stack_count(1);
		}

		sol::stack_count WorldToScreenPoint(glm::vec3 worldPoint, sol::stack_object camera, sol::this_state state)
		{
			std::optional<CameraProjection> projection = GetProjection(state, camera, "Camera.WorldToScreenPoint");
			if (!projection || !Math::IsFinite(worldPoint))
				lua_pushnil(state);
			else
				sol::stack::push(state, projection->WorldToScreenPoint(worldPoint));
			return sol::stack_count(1);
		}

		sol::stack_count ScreenToWorldPoint(sol::stack_object screenPoint, sol::stack_object camera, sol::this_state state)
		{
			constexpr std::string_view what = "Camera.ScreenToWorldPoint";
			const glm::vec3 point = ToScreenPoint(state, screenPoint, true, what);
			std::optional<CameraProjection> projection = GetProjection(state, camera, what);
			if (!projection || !Math::IsFinite(point))
				lua_pushnil(state);
			else
				sol::stack::push(state, projection->ScreenToWorldPoint(point));
			return sol::stack_count(1);
		}

	}

	void RegisterCameraBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("Ray", LuaApiTypeKind::Table, "A ray in world space (a new table per call).");
		binder.RecordMember("Ray", "origin", LuaApiKind::Field, {}, "Vec3", "Where the ray starts (on the camera's near plane).", true);
		binder.RecordMember("Ray", "direction", LuaApiKind::Field, {}, "Vec3", "The ray's direction (unit length).", true);

		constexpr std::string_view cameraHelp = " camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area.";
		binder.Namespace("Camera", "The main camera and conversions between screen pixels (from the top-left corner of the view, like Input.mousePosition) and world space. The Camera component itself is CameraComponent.")
			.Property("main", "Entity|nil", "The entity of the camera that renders the game (the active primary camera with the highest depth), or nil.", &GetMain)
			.Function("ScreenToWorldRay", "(screenPoint: Vec2|Vec3, camera?: Entity): Ray|nil",
				fmt::format("The ray from the camera through a screen point (Unity's ScreenPointToRay), for Physics.Raycast(ray.origin, ray.direction).{}", cameraHelp), &ScreenToWorldRay)
			.Function("WorldToScreenPoint", "(worldPoint: Vec3, camera?: Entity): Vec3|nil",
				fmt::format("The screen position of a world point: x and y in pixels, z = its distance in front of the camera (negative behind it).{}", cameraHelp), &WorldToScreenPoint)
			.Function("ScreenToWorldPoint", "(screenPoint: Vec3, camera?: Entity): Vec3|nil",
				fmt::format("The world point under the pixel (x, y) at depth z in front of the camera.{}", cameraHelp), &ScreenToWorldPoint);
	}

}
