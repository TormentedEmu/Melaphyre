#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

// NavMesh: queries on the running scene's baked navmesh (Docs/Design/Navigation.md §5). Agents are
// NavMeshAgent components (agent:SetDestination(point), agent.remainingDistance, ...).

namespace Melaphyre {

	namespace {

		const NavMeshQuery* RequireQuery(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			NavigationSystem* navigation = NavigationSystem::Get(scene);
			if (!navigation)
				ScriptRaise(L, "{}: the scene is not running", what);
			return navigation->GetQuery();
		}

		void RequireFinite(lua_State* L, const glm::vec3& value, std::string_view name, std::string_view what)
		{
			if (!Math::IsFinite(value))
				ScriptRaise(L, "{}: {} is not finite", what, name);
		}

		sol::stack_count FindPath(glm::vec3 from, glm::vec3 to, sol::this_state state)
		{
			constexpr std::string_view what = "NavMesh.FindPath";
			const NavMeshQuery* query = RequireQuery(state, what);
			RequireFinite(state, from, "from", what);
			RequireFinite(state, to, "to", what);
			const std::optional<NavMeshPath> path = query ? query->FindPath(from, to) : std::nullopt;
			if (!path)
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			lua_createtable(state, static_cast<int>(path->Points.size()), 0);
			for (size_t i = 0; i < path->Points.size(); i++)
			{
				sol::stack::push(state, path->Points[i]);
				lua_rawseti(state, -2, static_cast<lua_Integer>(i) + 1);
			}
			lua_pushboolean(state, path->Complete ? 1 : 0);
			return sol::stack_count(2);
		}

		sol::stack_count Raycast(glm::vec3 from, glm::vec3 to, sol::this_state state)
		{
			constexpr std::string_view what = "NavMesh.Raycast";
			const NavMeshQuery* query = RequireQuery(state, what);
			RequireFinite(state, from, "from", what);
			RequireFinite(state, to, "to", what);
			const std::optional<NavMeshRaycastHit> hit = query ? query->Raycast(from, to) : std::nullopt;
			if (!hit)
			{
				lua_pushnil(state);
				return sol::stack_count(1);
			}
			lua_createtable(state, 0, 4);
			lua_pushboolean(state, hit->Hit ? 1 : 0);
			lua_setfield(state, -2, "hit");
			sol::stack::push(state, hit->Position);
			lua_setfield(state, -2, "position");
			sol::stack::push(state, hit->Normal);
			lua_setfield(state, -2, "normal");
			lua_pushnumber(state, static_cast<lua_Number>(hit->Distance));
			lua_setfield(state, -2, "distance");
			return sol::stack_count(1);
		}

		sol::stack_count SamplePosition(glm::vec3 position, double maxDistance, sol::this_state state)
		{
			constexpr std::string_view what = "NavMesh.SamplePosition";
			const NavMeshQuery* query = RequireQuery(state, what);
			RequireFinite(state, position, "position", what);
			if (!std::isfinite(maxDistance) || maxDistance <= 0.0)
				ScriptRaise(state, "{}: maxDistance must be a positive number (got {})", what, maxDistance);
			const std::optional<glm::vec3> point = query ? query->SamplePosition(position, static_cast<float>(maxDistance)) : std::nullopt;
			if (point)
				sol::stack::push(state, *point);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		bool HasNavMesh(sol::this_state state)
		{
			return RequireQuery(state, "NavMesh.HasNavMesh") != nullptr;
		}

	}

	void RegisterNavigationBindings(LuaApiBinder& binder)
	{
		binder.Namespace("NavMesh", "Queries on the running scene's baked navmesh. Agents walk with NavMeshAgent components (agent:SetDestination(point)).")
			.Function("HasNavMesh", "(): boolean", "Whether the scene has a baked NavMeshSurface (agents and queries need one).", &HasNavMesh)
			.Function("FindPath", "(from: Vec3, to: Vec3): Vec3[]|nil, boolean",
				"The path's corners between the navmesh points nearest from and to, and whether it reaches to (false: it ends as close as it gets); nil when either point is off the navmesh.", &FindPath)
			.Function("Raycast", "(from: Vec3, to: Vec3): NavMeshHit|nil",
				"Walks from from towards to along the navmesh and stops at the first edge; nil when from is off the navmesh.", &Raycast)
			.Function("SamplePosition", "(position: Vec3, maxDistance: number): Vec3|nil", "The navmesh point nearest position, or nil when none is within maxDistance.", &SamplePosition);
		binder.GetRegistry().AddType("NavMeshHit", LuaApiTypeKind::Table, "What NavMesh.Raycast found (a new table per call).");
		binder.RecordMember("NavMeshHit", "hit", LuaApiKind::Field, {}, "boolean", "True when an edge of the navmesh stopped the ray before to.", true);
		binder.RecordMember("NavMeshHit", "position", LuaApiKind::Field, {}, "Vec3", "Where the ray stopped (to when nothing was hit).", true);
		binder.RecordMember("NavMeshHit", "normal", LuaApiKind::Field, {}, "Vec3", "The edge's horizontal normal (zero without a hit).", true);
		binder.RecordMember("NavMeshHit", "distance", LuaApiKind::Field, {}, "number", "From the start to position.", true);
	}

}
