#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

#include <limits>

// Physics: queries and world settings of the running scene's physics (Docs/Architecture.md §4.9).
// Results are deterministic (the physics module sorts them); colliders added or moved this frame are
// found from the next fixed step on. Invalid query input (zero directions, non-positive distances or
// radii) finds nothing and is logged by the physics module, as in C++.

namespace Melaphyre {

	namespace {

		// Plane intersections: a ray this close to parallel misses.
		constexpr float ParallelTolerance = 1e-6f;
		constexpr float MaxGravity = 1e6f;

		PhysicsScene& RequirePhysics(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			PhysicsScene* physics = PhysicsScene::Get(scene);
			if (!physics)
				ScriptRaise(L, "{}: the scene has no physics (physics is disabled or unavailable)", what);
			return *physics;
		}

		const PhysicsSettings& GetPhysicsSettings()
		{
			static const PhysicsSettings s_Defaults;
			const Ref<Project>& project = Project::GetActive();
			return project ? project->GetSettings().Physics : s_Defaults;
		}

		std::optional<uint32_t> FindLayer(std::string_view name)
		{
			return GetPhysicsSettings().FindLayer(name);
		}

		uint32_t RequireLayer(lua_State* L, std::string_view name, std::string_view what)
		{
			if (std::optional<uint32_t> layer = FindLayer(name))
				return *layer;
			std::vector<std::string> names;
			for (const std::string& layerName : GetPhysicsSettings().LayerNames)
			{
				if (!layerName.empty())
					names.push_back(layerName);
			}
			ScriptRaise(L, "{}: there is no layer named '{}'{} (layers are named in the project's physics settings)", what, name, LuaBinding::Suggest(name, names));
		}

		// A layer mask argument: nil (every layer), an integer bit mask (bit i = layer i; -1 = every
		// layer), a layer name, or an array of layer names.
		uint32_t ToLayerMask(lua_State* L, const sol::stack_object& value, std::string_view what)
		{
			if (!value.valid())
				return AllPhysicsLayers;
			const int index = value.stack_index();
			switch (lua_type(L, index))
			{
				case LUA_TNONE:
				case LUA_TNIL: return AllPhysicsLayers;
				case LUA_TNUMBER:
				{
					if (!lua_isinteger(L, index))
						ScriptRaise(L, "{}: the layer mask must be an integer (got {})", what, lua_tonumber(L, index));
					const lua_Integer mask = lua_tointeger(L, index);
					if (mask < std::numeric_limits<int32_t>::min() || mask > static_cast<lua_Integer>(std::numeric_limits<uint32_t>::max()))
						ScriptRaise(L, "{}: the layer mask {} does not fit 32 bits", what, mask);
					// Two's complement: -1 selects every layer, as in Unity.
					return static_cast<uint32_t>(mask);
				}
				case LUA_TSTRING: return 1u << RequireLayer(L, LuaStringView(L, index), what);
				case LUA_TTABLE:
				{
					uint32_t mask = 0;
					const lua_Unsigned length = lua_rawlen(L, index);
					for (lua_Unsigned i = 1; i <= length; i++)
					{
						if (lua_rawgeti(L, index, static_cast<lua_Integer>(i)) != LUA_TSTRING)
							ScriptRaise(L, "{}: layer mask arrays hold layer names (element {} is a {})", what, i, LuaTypeName(L, -1));
						mask |= 1u << RequireLayer(L, LuaStringView(L, -1), what);
						lua_pop(L, 1);
					}
					return mask;
				}
				default: break;
			}
			ScriptRaise(L, "{}: the layer mask must be an integer, a layer name or an array of layer names (got {})", what, LuaTypeName(L, index));
		}

		float ToMaxDistance(lua_State* L, const sol::optional<double>& maxDistance, std::string_view what)
		{
			if (!maxDistance)
				return std::numeric_limits<float>::infinity();
			if (std::isnan(*maxDistance))
				ScriptRaise(L, "{}: maxDistance is not a number", what);
			return static_cast<float>(*maxDistance);
		}

		void PushHit(lua_State* L, const RaycastHit& hit)
		{
			lua_createtable(L, 0, 5);
			PushEntity(L, hit.HitEntity.GetHandle());
			lua_setfield(L, -2, "entity");
			PushEntity(L, hit.BodyEntity.GetHandle());
			lua_setfield(L, -2, "body");
			sol::stack::push(L, hit.Point);
			lua_setfield(L, -2, "point");
			sol::stack::push(L, hit.Normal);
			lua_setfield(L, -2, "normal");
			lua_pushnumber(L, static_cast<lua_Number>(hit.Distance));
			lua_setfield(L, -2, "distance");
		}

		// --- Queries ----------------------------------------------------------------------------

		sol::stack_count Raycast(glm::vec3 origin, glm::vec3 direction, sol::optional<double> maxDistance, sol::stack_object layerMask, sol::this_state state)
		{
			constexpr std::string_view what = "Physics.Raycast";
			PhysicsScene& physics = RequirePhysics(state, what);
			RaycastHit hit;
			if (physics.Raycast(origin, direction, ToMaxDistance(state, maxDistance, what), hit, ToLayerMask(state, layerMask, what)))
				PushHit(state, hit);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		sol::stack_count RaycastAll(glm::vec3 origin, glm::vec3 direction, sol::optional<double> maxDistance, sol::stack_object layerMask, sol::this_state state)
		{
			constexpr std::string_view what = "Physics.RaycastAll";
			PhysicsScene& physics = RequirePhysics(state, what);
			std::vector<RaycastHit> hits;
			physics.RaycastAll(origin, direction, ToMaxDistance(state, maxDistance, what), hits, ToLayerMask(state, layerMask, what));
			lua_createtable(state, static_cast<int>(hits.size()), 0);
			for (size_t i = 0; i < hits.size(); i++)
			{
				PushHit(state, hits[i]);
				lua_rawseti(state, -2, static_cast<lua_Integer>(i + 1));
			}
			return sol::stack_count(1);
		}

		sol::stack_count SphereCast(glm::vec3 origin, double radius, glm::vec3 direction, sol::optional<double> maxDistance, sol::stack_object layerMask, sol::this_state state)
		{
			constexpr std::string_view what = "Physics.SphereCast";
			PhysicsScene& physics = RequirePhysics(state, what);
			RaycastHit hit;
			if (physics.SphereCast(origin, static_cast<float>(radius), direction, ToMaxDistance(state, maxDistance, what), hit, ToLayerMask(state, layerMask, what)))
				PushHit(state, hit);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		LuaEntityList ToList(const std::vector<Entity>& entities)
		{
			LuaEntityList list;
			list.Handles.reserve(entities.size());
			for (Entity entity : entities)
				list.Handles.push_back(entity.GetHandle());
			return list;
		}

		LuaEntityList OverlapSphere(glm::vec3 center, double radius, sol::stack_object layerMask, sol::this_state state)
		{
			constexpr std::string_view what = "Physics.OverlapSphere";
			PhysicsScene& physics = RequirePhysics(state, what);
			std::vector<Entity> entities;
			physics.OverlapSphere(center, static_cast<float>(radius), entities, ToLayerMask(state, layerMask, what));
			return ToList(entities);
		}

		LuaEntityList OverlapBox(glm::vec3 center, glm::vec3 halfExtents, sol::optional<glm::quat> rotation, sol::stack_object layerMask, sol::this_state state)
		{
			constexpr std::string_view what = "Physics.OverlapBox";
			PhysicsScene& physics = RequirePhysics(state, what);
			std::vector<Entity> entities;
			physics.OverlapBox(center, halfExtents, rotation.value_or(glm::quat(1.0f, 0.0f, 0.0f, 0.0f)), entities, ToLayerMask(state, layerMask, what));
			return ToList(entities);
		}

		// Pure geometry: the point where the ray meets the plane, and its distance along the ray.
		sol::stack_count RaycastPlane(glm::vec3 origin, glm::vec3 direction, sol::optional<glm::vec3> planeNormal, sol::optional<glm::vec3> planePoint, sol::this_state state)
		{
			const glm::vec3 normal = planeNormal.value_or(glm::vec3(0.0f, 1.0f, 0.0f));
			const glm::vec3 point = planePoint.value_or(glm::vec3(0.0f));
			const float directionLength = glm::length(direction);
			const float normalLength = glm::length(normal);
			const bool valid = Math::IsFinite(origin) && Math::IsFinite(direction) && Math::IsFinite(normal) && Math::IsFinite(point) && directionLength > 0.0f && normalLength > 0.0f;
			const glm::vec3 unit = valid ? direction / directionLength : glm::vec3(0.0f);
			const glm::vec3 unitNormal = valid ? normal / normalLength : glm::vec3(0.0f);
			const float facing = glm::dot(unit, unitNormal);
			if (!valid || std::abs(facing) < ParallelTolerance)
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			const float distance = glm::dot(point - origin, unitNormal) / facing;
			if (!(distance >= 0.0f) || !std::isfinite(distance))
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			sol::stack::push(state, origin + unit * distance);
			lua_pushnumber(state, static_cast<lua_Number>(distance));
			return sol::stack_count(2);
		}

		// --- Layers and world settings ----------------------------------------------------------

		int64_t GetLayerMask(sol::variadic_args names, sol::this_state state)
		{
			uint32_t mask = 0;
			for (const sol::stack_proxy name : names)
			{
				if (name.get_type() != sol::type::string)
					ScriptRaise(state, "Physics.GetLayerMask expects layer names (got {})", LuaTypeName(state, name.stack_index()));
				mask |= 1u << RequireLayer(state, LuaStringView(state, name.stack_index()), "Physics.GetLayerMask");
			}
			return static_cast<int64_t>(mask);
		}

		sol::optional<int64_t> NameToLayer(std::string_view name)
		{
			if (std::optional<uint32_t> layer = FindLayer(name))
				return static_cast<int64_t>(*layer);
			return sol::nullopt;
		}

		sol::optional<std::string> LayerToName(int64_t layer, sol::this_state state)
		{
			if (layer < 0 || layer >= static_cast<int64_t>(PhysicsLayerCount))
				ScriptRaise(state, "Physics.LayerToName: the layer must be between 0 and {} (got {})", PhysicsLayerCount - 1, layer);
			const std::string& name = GetPhysicsSettings().LayerNames[static_cast<size_t>(layer)];
			if (name.empty())
				return sol::nullopt;
			return name;
		}

		glm::vec3 GetGravity(sol::this_state state)
		{
			return RequirePhysics(state, "Physics.gravity").GetGravity();
		}

		void SetGravity(glm::vec3 gravity, sol::this_state state)
		{
			PhysicsScene& physics = RequirePhysics(state, "Physics.gravity");
			if (!Math::IsFinite(gravity) || glm::length(gravity) > MaxGravity)
				ScriptRaise(state, "Physics.gravity must be finite and at most {} m/s² long", static_cast<int64_t>(MaxGravity));
			physics.SetGravity(gravity);
		}

		bool GetQueriesHitTriggers(sol::this_state state)
		{
			return RequirePhysics(state, "Physics.queriesHitTriggers").GetQueriesHitTriggers();
		}

		void SetQueriesHitTriggers(bool hitTriggers, sol::this_state state)
		{
			RequirePhysics(state, "Physics.queriesHitTriggers").SetQueriesHitTriggers(hitTriggers);
		}

	}

	void RegisterPhysicsBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("RaycastHit", LuaApiTypeKind::Table, "What a physics query hit (a new table per hit).");
		binder.RecordMember("RaycastHit", "entity", LuaApiKind::Field, {}, "Entity", "The entity whose collider was hit.", true);
		binder.RecordMember("RaycastHit", "body", LuaApiKind::Field, {}, "Entity", "The entity that owns the collider's body: its Rigidbody (or CharacterController) entity, else entity itself.", true);
		binder.RecordMember("RaycastHit", "point", LuaApiKind::Field, {}, "Vec3", "The world-space point where the ray (or the sphere) touched the collider.", true);
		binder.RecordMember("RaycastHit", "normal", LuaApiKind::Field, {}, "Vec3", "The surface normal at point (unit length).", true);
		binder.RecordMember("RaycastHit", "distance", LuaApiKind::Field, {}, "number", "Distance from the origin along the direction.", true);

		constexpr std::string_view layerMaskHelp = " layerMask: an integer bit mask (bit i = layer i, -1 = all), a layer name or an array of layer names; default all layers.";
		binder.Namespace("Physics", "Queries and world settings of the running scene's physics. Colliders added or moved this frame are found from the next fixed step.")
			.Function("Raycast", "(origin: Vec3, direction: Vec3, maxDistance?: number, layerMask?: integer|string|string[]): RaycastHit|nil",
				fmt::format("The closest collider along the ray (maxDistance defaults to unlimited), or nil. Rays starting inside a collider do not hit it; triggers count unless queriesHitTriggers is false.{}", layerMaskHelp), &Raycast)
			.Function("RaycastAll", "(origin: Vec3, direction: Vec3, maxDistance?: number, layerMask?: integer|string|string[]): RaycastHit[]",
				"Every collider along the ray (the closest hit of each body), nearest first.", &RaycastAll)
			.Function("SphereCast", "(origin: Vec3, radius: number, direction: Vec3, maxDistance?: number, layerMask?: integer|string|string[]): RaycastHit|nil",
				"The first collider a sphere moving along the ray touches (colliders it overlaps at the start are ignored), or nil.", &SphereCast)
			.Function("OverlapSphere", "(center: Vec3, radius: number, layerMask?: integer|string|string[]): Entity[]",
				"The entities whose colliders overlap the sphere, each once, in a fixed order.", &OverlapSphere)
			.Function("OverlapBox", "(center: Vec3, halfExtents: Vec3, rotation?: Quat, layerMask?: integer|string|string[]): Entity[]",
				"The entities whose colliders overlap the (rotated) box, each once, in a fixed order.", &OverlapBox)
			.Function("RaycastPlane", "(origin: Vec3, direction: Vec3, planeNormal?: Vec3, planePoint?: Vec3): Vec3|nil, number|nil",
				"Where the ray meets an infinite plane (default: the ground, normal +Y through the origin) and the distance along the ray; nil when the ray is parallel to the plane or points away from it. Pure geometry: no colliders, no physics needed.", &RaycastPlane)
			.Function("GetLayerMask", "(...: string): integer", "The bit mask of the named layers (layer names come from the project's physics settings).", &GetLayerMask)
			.Function("NameToLayer", "(name: string): integer|nil", "The index (0 to 31) of the layer with that name, or nil.", &NameToLayer)
			.Function("LayerToName", "(layer: integer): string|nil", "The name of a layer (0 to 31), or nil when it has none.", &LayerToName)
			.Property("gravity", "Vec3", "The world's gravity in m/s² (starts as the project's setting).", &GetGravity, &SetGravity)
			.Property("queriesHitTriggers", "boolean", "Whether queries report trigger colliders (Unity's Physics.queriesHitTriggers).", &GetQueriesHitTriggers, &SetQueriesHitTriggers);
	}

}
