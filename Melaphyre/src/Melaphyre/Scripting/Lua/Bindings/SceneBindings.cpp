#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptText.h"

#include <charconv>

namespace Melaphyre {

	namespace {

		std::optional<uint64_t> ParseID(std::string_view text)
		{
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (text.empty() || error != std::errc() || end != text.data() + text.size())
				return std::nullopt;
			return id;
		}

		// nil/none: no parent; an Entity: that entity; anything else raises.
		Entity OptionalParent(lua_State* L, const sol::stack_object& parent, std::string_view what)
		{
			if (!parent.valid() || parent.get_type() == sol::type::lua_nil)
				return {};
			ScriptEntity* entity = ToScriptEntity(L, parent.stack_index());
			if (!entity)
				ScriptRaise(L, "{}: parent must be an Entity or nil (got {})", what, LuaTypeName(L, parent.stack_index()));
			return ResolveEntity(L, *entity, what);
		}

		std::string GetSceneName(sol::this_state state)
		{
			return LuaContext::RequireScene(state, "Scene.name").GetName();
		}

		LuaEntityRef CreateEntity(sol::this_state state, sol::optional<std::string> name, sol::stack_object parent)
		{
			Scene& scene = LuaContext::RequireScene(state, "Scene.CreateEntity");
			const std::string entityName = name.value_or("Entity");
			if (entityName.size() > 1024 || !IsValidUTF8(entityName))
				ScriptRaise(state, "Scene.CreateEntity: the name must be valid UTF-8 of at most 1024 bytes");
			Entity parentEntity = OptionalParent(state, parent, "Scene.CreateEntity");
			Entity entity = parentEntity ? scene.CreateEntity(entityName, parentEntity) : scene.CreateEntity(entityName);
			return LuaEntityRef{ entity ? entity.GetHandle() : entt::null };
		}

		void DestroyEntity(sol::this_state state, sol::stack_object target)
		{
			LuaContext::RequireScene(state, "Scene.DestroyEntity");
			ScriptEntity* entity = target.valid() ? ToScriptEntity(state, target.stack_index()) : nullptr;
			if (!entity)
				ScriptRaise(state, "Scene.DestroyEntity expects an Entity (got {})", LuaTypeName(state, target.stack_index()));
			Entity resolved = ResolveEntity(state, *entity, "Scene.DestroyEntity");
			resolved.GetScene()->DestroyEntity(resolved);
		}

		AssetHandle ResolvePrefab(lua_State* L, const sol::stack_object& prefab)
		{
			if (prefab.get_type() == sol::type::string)
			{
				const std::string_view text = LuaStringView(L, prefab.stack_index());
				if (std::optional<uint64_t> id = ParseID(text))
					return *id;
				IScriptAssetProvider* assets = LuaContext::From(L).GetAssets();
				std::optional<AssetHandle> found = assets ? assets->FindAsset(text, AssetType::Prefab) : std::nullopt;
				if (!found)
					ScriptRaise(L, "Scene.Instantiate: no prefab at '{}'", text);
				return *found;
			}
			if (prefab.is<ScriptAsset>())
			{
				const ScriptAsset& asset = prefab.as<const ScriptAsset&>();
				if (asset.Type != AssetType::None && asset.Type != AssetType::Prefab)
					ScriptRaise(L, "Scene.Instantiate expects a Prefab asset (got a {})", AssetTypeToString(asset.Type));
				return asset.Handle;
			}
			ScriptRaise(L, "Scene.Instantiate expects a prefab Asset, id or path (got {})", LuaTypeName(L, prefab.stack_index()));
		}

		LuaEntityRef Instantiate(sol::this_state state, sol::stack_object prefab, sol::optional<glm::vec3> position, sol::optional<glm::quat> rotation, sol::stack_object parent)
		{
			Scene& scene = LuaContext::RequireScene(state, "Scene.Instantiate");
			const AssetHandle handle = ResolvePrefab(state, prefab);
			IScriptAssetProvider* assets = LuaContext::From(state).GetAssets();
			Ref<Prefab> asset = assets ? assets->LoadPrefab(handle) : nullptr;
			if (!asset)
				ScriptRaise(state, "Scene.Instantiate: prefab {} was not found", handle);
			if ((position && !Math::IsFinite(*position)) || (rotation && (!Math::IsFinite(*rotation) || glm::length(*rotation) < 1e-6f)))
				ScriptRaise(state, "Scene.Instantiate: the position or rotation is not finite");
			Entity parentEntity = OptionalParent(state, parent, "Scene.Instantiate");
			const std::optional<glm::vec3> placedPosition = position ? std::optional<glm::vec3>(*position) : std::nullopt;
			const std::optional<glm::quat> placedRotation = rotation ? std::optional<glm::quat>(*rotation) : std::nullopt;
			Entity instance = scene.Instantiate(*asset, placedPosition, placedRotation, parentEntity);
			if (!instance)
				ScriptRaise(state, "Scene.Instantiate: prefab {} could not be instantiated (see the log)", handle);
			return LuaEntityRef{ instance.GetHandle() };
		}

		LuaEntityRef FindEntityByName(sol::this_state state, std::string_view name)
		{
			Entity entity = LuaContext::RequireScene(state, "Scene.FindEntityByName").FindEntityByName(name);
			return LuaEntityRef{ entity ? entity.GetHandle() : entt::null };
		}

		LuaEntityList FindEntitiesWithTag(sol::this_state state, std::string_view tag)
		{
			LuaEntityList list;
			for (Entity entity : LuaContext::RequireScene(state, "Scene.FindEntitiesWithTag").FindEntitiesWithTag(tag))
				list.Handles.push_back(entity.GetHandle());
			return list;
		}

		LuaEntityRef GetEntityByID(sol::this_state state, std::string_view id)
		{
			Scene& scene = LuaContext::RequireScene(state, "Scene.GetEntityByID");
			std::optional<uint64_t> uuid = ParseID(id);
			if (!uuid)
				ScriptRaise(state, "Scene.GetEntityByID: '{}' is not an entity ID (IDs are decimal strings)", id);
			Entity entity = scene.GetEntityByUUID(*uuid);
			return LuaEntityRef{ entity ? entity.GetHandle() : entt::null };
		}

		LuaEntityList GetRootEntities(sol::this_state state)
		{
			Scene& scene = LuaContext::RequireScene(state, "Scene.GetRootEntities");
			LuaEntityList list;
			for (UUID id : scene.GetRootEntities())
			{
				if (Entity entity = scene.GetEntityByUUID(id))
					list.Handles.push_back(entity.GetHandle());
			}
			return list;
		}

	}

	void RegisterSceneBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Scene", "The running scene: create, find and destroy entities.")
			.Property("name", "string", "The scene's name.", &GetSceneName)
			.Function("CreateEntity", "(name?: string, parent?: Entity): Entity", "Creates an entity (default name \"Entity\") at the origin, as a root or under parent.", &CreateEntity)
			.Function("DestroyEntity", "(entity: Entity)", "Destroys the entity and its children at the end of the frame (same as entity:Destroy()).", &DestroyEntity)
			.Function("Instantiate", "(prefab: Asset|string, position?: Vec3, rotation?: Quat, parent?: Entity): Entity",
				"Copies a prefab (Asset, id or \"Assets/...\" path) into the scene; its behaviours run OnCreate before this returns.", &Instantiate)
			.Function("FindEntityByName", "(name: string): Entity|nil", "The first entity with the name, in hierarchy order.", &FindEntityByName)
			.Function("FindEntitiesWithTag", "(tag: string): Entity[]", "Every entity with the tag, in hierarchy order.", &FindEntitiesWithTag)
			.Function("GetEntityByID", "(id: string): Entity|nil", "The entity with the ID (a decimal string, see Entity.id).", &GetEntityByID)
			.Function("GetRootEntities", "(): Entity[]", "The entities without a parent, in order.", &GetRootEntities);
	}

}
