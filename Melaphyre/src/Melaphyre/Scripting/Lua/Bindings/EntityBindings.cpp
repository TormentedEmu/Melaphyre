#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaComponentProxy.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <charconv>

// Entity and Asset (Docs/Design/Scripting.md §12). Entity IDs are decimal strings: 64-bit UUIDs do
// not fit Lua integers exactly.

namespace Melaphyre {

	namespace {

		constexpr size_t MaxNameLength = 1024;

		Entity Resolve(lua_State* L, const ScriptEntity& self, std::string_view what)
		{
			return ResolveEntity(L, self, what);
		}

		ScriptSystem& RequireSystem(lua_State* L, std::string_view what)
		{
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{} requires a running scene", what);
			return *system;
		}

		std::string ValidateName(lua_State* L, std::string_view text, std::string_view what)
		{
			if (text.size() > MaxNameLength || !Unicode::IsValidUTF8(text))
				ScriptRaise(L, "{} must be valid UTF-8 of at most {} bytes", what, MaxNameLength);
			return std::string(text);
		}

		// Name, tag and layer live in EntityInfo: the running systems hear about these edits like about
		// component fields set from Lua (Scene::SetComponentField).
		void NotifyEntityInfoChanged(Entity entity)
		{
			const ComponentInfo* info = ComponentRegistry::Find<EntityInfoComponent>();
			MP_CORE_ASSERT(info, "EntityInfo is not registered");
			entity.GetScene()->NotifyComponentChanged(entity, *info);
		}

		// --- Entity properties -----------------------------------------------------------------

		std::string GetID(const ScriptEntity& self)
		{
			return fmt::format("{}", static_cast<uint64_t>(self.ID));
		}

		bool GetIsValid(const ScriptEntity& self, sol::this_state state)
		{
			Scene* scene = LuaContext::From(state).GetScene();
			return scene && IsLive(*scene, self);
		}

		std::string GetName(const ScriptEntity& self, sol::this_state state)
		{
			return Resolve(state, self, "Entity.name").GetName();
		}

		void SetName(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity.name");
			entity.SetName(ValidateName(state, name, "Entity.name"));
			NotifyEntityInfoChanged(entity);
		}

		std::string GetTag(const ScriptEntity& self, sol::this_state state)
		{
			return Resolve(state, self, "Entity.tag").GetComponent<EntityInfoComponent>().Tag;
		}

		void SetTag(const ScriptEntity& self, std::string_view tag, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity.tag");
			entity.GetComponent<EntityInfoComponent>().Tag = ValidateName(state, tag, "Entity.tag");
			NotifyEntityInfoChanged(entity);
		}

		bool CompareTag(const ScriptEntity& self, std::string_view tag, sol::this_state state)
		{
			return Resolve(state, self, "Entity:CompareTag").GetComponent<EntityInfoComponent>().Tag == tag;
		}

		int64_t GetLayer(const ScriptEntity& self, sol::this_state state)
		{
			return Resolve(state, self, "Entity.layer").GetComponent<EntityInfoComponent>().Layer;
		}

		void SetLayer(const ScriptEntity& self, int64_t layer, sol::this_state state)
		{
			if (layer < 0 || layer > 31)
				ScriptRaise(state, "Entity.layer must be between 0 and 31 (got {})", layer);
			Entity entity = Resolve(state, self, "Entity.layer");
			entity.GetComponent<EntityInfoComponent>().Layer = static_cast<uint32_t>(layer);
			NotifyEntityInfoChanged(entity);
		}

		bool GetActive(const ScriptEntity& self, sol::this_state state)
		{
			return Resolve(state, self, "Entity.active").IsActive();
		}

		void SetActive(const ScriptEntity& self, bool active, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity.active");
			if (entity.IsActive() == active)
				return;
			// The running systems (physics, audio) hear about it at once.
			entity.SetActive(active);
			// OnEnable/OnDisable run immediately (Unity semantics).
			if (ScriptSystem* system = LuaContext::From(state).GetScriptSystem())
				system->RefreshActivation();
		}

		bool GetActiveInHierarchy(const ScriptEntity& self, sol::this_state state)
		{
			return Resolve(state, self, "Entity.activeInHierarchy").IsActiveInHierarchy();
		}

		LuaEntityRef GetParent(const ScriptEntity& self, sol::this_state state)
		{
			Entity parent = Resolve(state, self, "Entity.parent").GetParent();
			return LuaEntityRef{ parent ? parent.GetHandle() : entt::null };
		}

		void Reparent(lua_State* L, Entity entity, sol::stack_object parent, bool keepWorldTransform, std::string_view what)
		{
			Entity newParent;
			if (parent.valid() && !parent.is<sol::lua_nil_t>())
			{
				ScriptEntity* parentEntity = ToScriptEntity(L, parent.stack_index());
				if (!parentEntity)
					ScriptRaise(L, "{} expects an Entity or nil (got {})", what, LuaTypeName(L, parent.stack_index()));
				newParent = ResolveEntity(L, *parentEntity, what);
			}
			if (Result<void> result = entity.GetScene()->SetParent(entity, newParent, keepWorldTransform); result.IsError())
				ScriptRaise(L, "{}: {}", what, result.GetError());
			if (ScriptSystem* system = LuaContext::From(L).GetScriptSystem())
				system->RefreshActivation();
		}

		void SetParentProperty(const ScriptEntity& self, sol::stack_object parent, sol::this_state state)
		{
			Reparent(state, Resolve(state, self, "Entity.parent"), parent, true, "Entity.parent");
		}

		void SetParent(const ScriptEntity& self, sol::stack_object parent, sol::optional<bool> keepWorldTransform, sol::this_state state)
		{
			Reparent(state, Resolve(state, self, "Entity:SetParent"), parent, keepWorldTransform.value_or(true), "Entity:SetParent");
		}

		LuaEntityList GetChildren(const ScriptEntity& self, sol::this_state state)
		{
			LuaEntityList list;
			for (Entity child : Resolve(state, self, "Entity:GetChildren").GetChildren())
				list.Handles.push_back(child.GetHandle());
			return list;
		}

		// The first child of `parent` with the name, in sibling order.
		Entity FindChildNamed(Entity parent, std::string_view name)
		{
			const Scene& scene = *parent.GetScene();
			for (UUID id : scene.GetRegistry().get<RelationshipComponent>(parent.GetHandle()).Children)
			{
				const Entity child = scene.GetEntityByUUID(id);
				if (child && child.GetName() == name)
					return child;
			}
			return Entity();
		}

		LuaEntityRef FindChild(const ScriptEntity& self, std::string_view path, sol::this_state state)
		{
			Entity current = Resolve(state, self, "Entity:FindChild");
			// "Model/Armature": each name is a child of the one before it.
			for (size_t start = 0; start <= path.size();)
			{
				const size_t slash = path.find('/', start);
				const std::string_view name = path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
				current = FindChildNamed(current, name);
				if (!current)
					return LuaEntityRef{ entt::null };
				if (slash == std::string_view::npos)
					break;
				start = slash + 1;
			}
			return LuaEntityRef{ current.GetHandle() };
		}

		LuaEntityRef FindDescendant(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			const Entity root = Resolve(state, self, "Entity:FindDescendant");
			const Scene& scene = *root.GetScene();
			const entt::registry& registry = scene.GetRegistry();
			// Level by level, so the nearest entity with the name wins.
			std::vector<entt::entity> level = { root.GetHandle() };
			std::vector<entt::entity> next;
			for (size_t visited = 0; !level.empty() && visited <= scene.GetEntityCount();)
			{
				next.clear();
				for (entt::entity parent : level)
				{
					for (UUID id : registry.get<RelationshipComponent>(parent).Children)
					{
						const Entity child = scene.GetEntityByUUID(id);
						if (!child)
							continue;
						if (child.GetName() == name)
							return LuaEntityRef{ child.GetHandle() };
						next.push_back(child.GetHandle());
						visited++;
					}
				}
				level.swap(next);
			}
			return LuaEntityRef{ entt::null };
		}

		ScriptTransform GetTransform(const ScriptEntity& self, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity.transform");
			return ScriptTransform{ entity.GetHandle(), entity.GetUUID() };
		}

		// --- Components and scripts -----------------------------------------------------------

		sol::stack_count GetComponent(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:GetComponent");
			const uint32_t type = RequireComponentType(state, name);
			if (ComponentRegistry::GetAll()[type]->Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				PushComponentProxy(state, entity.GetHandle(), type);
			else
				lua_pushnil(state);
			return sol::stack_count(1);
		}

		sol::stack_count GetComponentInChildren(const ScriptEntity& self, std::string_view name, sol::optional<bool> includeInactive, sol::this_state state)
		{
			const Entity root = Resolve(state, self, "Entity:GetComponentInChildren");
			const uint32_t type = RequireComponentType(state, name);
			const ComponentInfo& info = *ComponentRegistry::GetAll()[type];
			const Scene& scene = *root.GetScene();
			const entt::registry& registry = scene.GetRegistry();
			const bool inactive = includeInactive.value_or(false);
			// The entity itself, then its descendants in hierarchy order (a child's subtree before the next child).
			std::vector<entt::entity> stack = { root.GetHandle() };
			for (size_t visited = 0; !stack.empty() && visited <= scene.GetEntityCount(); visited++)
			{
				const entt::entity entity = stack.back();
				stack.pop_back();
				if (info.Has(registry, entity))
				{
					PushComponentProxy(state, entity, type);
					return sol::stack_count(1);
				}
				const std::vector<UUID>& children = registry.get<RelationshipComponent>(entity).Children;
				for (auto it = children.rbegin(); it != children.rend(); ++it)
				{
					const Entity child = scene.GetEntityByUUID(*it);
					if (child && (inactive || child.IsActive()))
						stack.push_back(child.GetHandle());
				}
			}
			lua_pushnil(state);
			return sol::stack_count(1);
		}

		sol::stack_count GetComponentInParent(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity current = Resolve(state, self, "Entity:GetComponentInParent");
			const uint32_t type = RequireComponentType(state, name);
			const ComponentInfo& info = *ComponentRegistry::GetAll()[type];
			const Scene& scene = *current.GetScene();
			for (size_t depth = 0; current && depth <= scene.GetEntityCount(); depth++)
			{
				if (info.Has(scene.GetRegistry(), current.GetHandle()))
				{
					PushComponentProxy(state, current.GetHandle(), type);
					return sol::stack_count(1);
				}
				current = current.GetParent();
			}
			lua_pushnil(state);
			return sol::stack_count(1);
		}

		sol::stack_count AddComponent(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:AddComponent");
			const uint32_t type = RequireComponentType(state, name);
			entity.GetScene()->AddComponent(entity, *ComponentRegistry::GetAll()[type]);
			if (!entity.GetScene()->IsValid(entity))
				ScriptRaise(state, "Entity:AddComponent: the entity was destroyed while adding {}", name);
			PushComponentProxy(state, entity.GetHandle(), type);
			return sol::stack_count(1);
		}

		bool HasComponent(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:HasComponent");
			const uint32_t type = RequireComponentType(state, name);
			return ComponentRegistry::GetAll()[type]->Has(entity.GetScene()->GetRegistry(), entity.GetHandle());
		}

		void RemoveComponent(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:RemoveComponent");
			const uint32_t type = RequireComponentType(state, name);
			if (Result<void> removed = entity.GetScene()->RemoveComponent(entity, *ComponentRegistry::GetAll()[type]); removed.IsError())
				ScriptRaise(state, "Entity:RemoveComponent: {}", removed.GetError());
		}

		sol::stack_count GetScript(const ScriptEntity& self, std::string_view name, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:GetScript");
			RequireSystem(state, "Entity:GetScript").PushScript(state, entity.GetHandle(), name);
			return sol::stack_count(1);
		}

		AssetHandle ResolveScriptAsset(lua_State* L, int index)
		{
			if (lua_type(L, index) == LUA_TSTRING)
			{
				const std::string_view text = LuaStringView(L, index);
				uint64_t handle = 0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), handle);
				if (error == std::errc() && end == text.data() + text.size())
					return handle;
				IScriptAssetProvider* assets = LuaContext::From(L).GetAssets();
				std::optional<AssetHandle> found = assets ? assets->FindScript(text) : std::nullopt;
				if (!found)
					ScriptRaise(L, "Entity:AddScript: no script at '{}'", text);
				return *found;
			}
			if (lua_type(L, index) == LUA_TUSERDATA && sol::stack::check<ScriptAsset>(L, index, &sol::no_panic))
			{
				const ScriptAsset& asset = sol::stack::get<const ScriptAsset&>(L, index);
				if (asset.Type != AssetType::None && asset.Type != AssetType::LuaScript)
					ScriptRaise(L, "Entity:AddScript expects a LuaScript asset (got a {})", AssetTypeToString(asset.Type));
				return asset.Handle;
			}
			ScriptRaise(L, "Entity:AddScript expects a script path, id or Asset (got {})", LuaTypeName(L, index));
		}

		sol::stack_count AddScript(const ScriptEntity& self, sol::stack_object script, sol::stack_object properties, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:AddScript");
			ScriptSystem& system = RequireSystem(state, "Entity:AddScript");
			const AssetHandle handle = ResolveScriptAsset(state, script.stack_index());
			const bool hasProperties = properties.valid() && properties.get_type() != sol::type::lua_nil;
			if (hasProperties && properties.get_type() != sol::type::table)
				ScriptRaise(state, "Entity:AddScript: properties must be a table (got {})", LuaTypeName(state, properties.stack_index()));
			system.AddScript(state, entity.GetHandle(), handle, hasProperties ? properties.stack_index() : 0);
			return sol::stack_count(1);
		}

		void SendMessage(const ScriptEntity& self, std::string_view method, sol::variadic_args arguments, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:SendMessage");
			RequireSystem(state, "Entity:SendMessage").SendMessage(state, entity.GetHandle(), method, static_cast<int>(arguments.size()));
		}

		void Destroy(const ScriptEntity& self, sol::optional<double> delay, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Entity:Destroy");
			const double seconds = delay.value_or(0.0);
			if (!std::isfinite(seconds))
				ScriptRaise(state, "Entity:Destroy: the delay must be a finite number of seconds");
			RequireSystem(state, "Entity:Destroy").DestroyAfter(entity.GetHandle(), seconds);
		}

		bool EntityEqual(sol::stack_object a, sol::stack_object b)
		{
			ScriptEntity* left = ToScriptEntity(a.lua_state(), a.stack_index());
			ScriptEntity* right = ToScriptEntity(b.lua_state(), b.stack_index());
			return left && right && left->Handle == right->Handle && left->ID == right->ID;
		}

		std::string EntityToString(const ScriptEntity& self, sol::this_state state)
		{
			Scene* scene = LuaContext::From(state).GetScene();
			if (scene && IsLive(*scene, self))
				return fmt::format("Entity('{}', {})", Entity(self.Handle, scene).GetName(), static_cast<uint64_t>(self.ID));
			if (!self.DestroyedName.empty())
				return fmt::format("Entity(destroyed, was '{}', {})", self.DestroyedName, static_cast<uint64_t>(self.ID));
			return fmt::format("Entity(destroyed, {})", static_cast<uint64_t>(self.ID));
		}

		// --- Asset -----------------------------------------------------------------------------

		std::string AssetID(const ScriptAsset& asset)
		{
			return fmt::format("{}", static_cast<uint64_t>(asset.Handle));
		}

		std::string AssetTypeName(const ScriptAsset& asset)
		{
			// References without a type (generic Asset properties) report the asset's own.
			const AssetType type = asset.Type != AssetType::None ? asset.Type : AssetManager::GetActive().GetAssetType(asset.Handle);
			return std::string(AssetTypeToString(type));
		}

		std::string AssetPath(const ScriptAsset& asset)
		{
			return AssetManager::GetActive().GetReferenceText(asset.Handle);
		}

		bool AssetIsValid(const ScriptAsset& asset)
		{
			return asset.Handle.IsValid();
		}

		bool AssetEqual(sol::stack_object a, sol::stack_object b)
		{
			// Materials are assets too: asset == material compares the handles.
			const std::optional<ScriptAsset> left = ToAssetReference(a.lua_state(), a.stack_index());
			const std::optional<ScriptAsset> right = ToAssetReference(b.lua_state(), b.stack_index());
			return left && right && left->Handle == right->Handle;
		}

		std::string AssetToString(const ScriptAsset& asset)
		{
			return fmt::format("Asset({}, {})", AssetTypeToString(asset.Type), static_cast<uint64_t>(asset.Handle));
		}

	}

	void PushEntity(lua_State* L, entt::entity handle)
	{
		Scene* scene = LuaContext::From(L).GetScene();
		if (handle == entt::null || !scene || !scene->IsValid(Entity(handle, scene)))
		{
			lua_pushnil(L);
			return;
		}
		// Interned by handle (index + version). The version wraps after 4096 reuses of a slot, so a
		// cached value of an older entity on the same handle is replaced.
		const UUID id = Entity(handle, scene).GetUUID();
		const auto key = static_cast<lua_Integer>(entt::to_integral(handle));
		lua_rawgeti(L, LUA_REGISTRYINDEX, LuaContext::From(L).GetEntityCacheRef());
		if (lua_rawgeti(L, -1, key) != LUA_TNIL)
		{
			const ScriptEntity* cached = ToScriptEntity(L, -1);
			if (cached && cached->ID == id)
			{
				lua_remove(L, -2);
				return;
			}
		}
		lua_pop(L, 1);
		sol::stack::push(L, ScriptEntity{ handle, id, {} });
		lua_pushvalue(L, -1);
		lua_rawseti(L, -3, key);
		lua_remove(L, -2);
	}

	Entity ResolveEntity(lua_State* L, const ScriptEntity& entity, std::string_view what)
	{
		Scene& scene = LuaContext::RequireScene(L, what);
		Entity resolved(entity.Handle, &scene);
		if (!IsLive(scene, entity))
		{
			if (!entity.DestroyedName.empty())
				ScriptRaise(L, "{}: attempt to use a destroyed entity (id {}, was '{}')", what, static_cast<uint64_t>(entity.ID), entity.DestroyedName);
			ScriptRaise(L, "{}: attempt to use a destroyed entity (id {})", what, static_cast<uint64_t>(entity.ID));
		}
		return resolved;
	}

	bool IsLive(Scene& scene, const ScriptEntity& entity)
	{
		Entity resolved(entity.Handle, &scene);
		return scene.IsValid(resolved) && resolved.GetUUID() == entity.ID;
	}

	ScriptEntity* ToScriptEntity(lua_State* L, int index)
	{
		if (lua_type(L, index) != LUA_TUSERDATA || !sol::stack::check<ScriptEntity>(L, index, &sol::no_panic))
			return nullptr;
		return &sol::stack::get<ScriptEntity&>(L, index);
	}

	int sol_lua_push(sol::types<LuaEntityRef>, lua_State* L, const LuaEntityRef& entity)
	{
		PushEntity(L, entity.Handle);
		return 1;
	}

	int sol_lua_push(sol::types<LuaEntityList>, lua_State* L, const LuaEntityList& entities)
	{
		lua_createtable(L, static_cast<int>(entities.Handles.size()), 0);
		lua_Integer index = 1;
		for (entt::entity handle : entities.Handles)
		{
			PushEntity(L, handle);
			if (lua_isnil(L, -1))
			{
				lua_pop(L, 1);
				continue;
			}
			lua_rawseti(L, -2, index++);
		}
		return 1;
	}

	void RegisterEntityBindings(LuaApiBinder& binder)
	{
		auto entity = binder.Type<ScriptEntity>("Entity", "An entity of the running scene. One Entity value exists per live entity, so ==, rawequal and table keys work. Every member except id, isValid and tostring raises an error once the entity is destroyed.");
		entity.Property("id", "string", "The persistent ID as a decimal string (64-bit IDs do not fit Lua integers exactly).", &GetID);
		entity.Property("isValid", "boolean", "False once the entity has been destroyed.", &GetIsValid);
		entity.Property("name", "string", "The entity's name.", &GetName, &SetName);
		entity.Property("tag", "string", "The entity's tag.", &GetTag, &SetTag);
		entity.Property("layer", "integer", "The layer (0 to 31) used by physics and cameras.", &GetLayer, &SetLayer);
		entity.Property("active", "boolean", "The entity's own active flag (activeSelf). Changing it runs OnEnable/OnDisable at once.", &GetActive, &SetActive);
		entity.Property("activeInHierarchy", "boolean", "True when the entity and all its parents are active.", &GetActiveInHierarchy);
		entity.Property("parent", "Entity|nil", "The parent (nil for a root). Assigning keeps the world transform.", &GetParent, &SetParentProperty);
		entity.Property("transform", "Transform", "The entity's transform (position, rotation and scale, world and local).", &GetTransform);
		entity.Method("SetParent", "(parent: Entity|nil, keepWorldTransform?: boolean)", "Moves the entity under parent (nil: root) as its last child; keepWorldTransform defaults to true.", &SetParent);
		entity.Method("GetChildren", "(): Entity[]", "The children in order, as a new array.", &GetChildren);
		entity.Method("FindChild", "(path: string): Entity|nil", "The child with that name, or the entity at a path of names below this one (\"Model/Armature\": Armature under the child Model); nil when there is none. The first child with a name wins.", &FindChild);
		entity.Method("FindDescendant", "(name: string): Entity|nil", "The nearest entity below this one with that name, however deep (children before grandchildren), or nil.", &FindDescendant);
		entity.Method("CompareTag", "(tag: string): boolean", "True when the entity's tag is tag.", &CompareTag);
		entity.Method("GetComponent", "(name: string): any", "The component named name (\"Light\", \"Rigidbody\", ...) as a proxy with camelCase fields, or nil if the entity has none.", &GetComponent);
		entity.Method("GetComponentInChildren", "(name: string, includeInactive?: boolean): any", "The component of the entity itself or, failing that, of the first entity below it that has one (in hierarchy order), or nil: a model's Animator from the entity that moves it. Inactive children and what is below them are skipped unless includeInactive is true.", &GetComponentInChildren);
		entity.Method("GetComponentInParent", "(name: string): any", "The component of the entity itself or, failing that, of its nearest parent that has one, or nil: the Rigidbody a collider belongs to.", &GetComponentInParent);
		entity.Method("AddComponent", "(name: string): any", "Adds the component (or returns the existing one) and returns its proxy.", &AddComponent);
		entity.Method("HasComponent", "(name: string): boolean", "True when the entity has the component.", &HasComponent);
		entity.Method("RemoveComponent", "(name: string)", "Removes the component (Transform cannot be removed).", &RemoveComponent);
		entity.Method("GetScript", "(name: string): table|nil", "The behaviour instance whose class name (\"Player\") or script path is name, or nil.", &GetScript);
		entity.Method("AddScript", "(script: string|Asset, properties?: table): table|nil", "Adds a behaviour (script path, id or Asset) with optional property values; returns its instance (nil while the entity is inactive).", &AddScript);
		entity.Method("SendMessage", "(method: string, ...: any)", "Calls method on every enabled behaviour of the entity that has it; errors stop only the receiver.", &SendMessage);
		entity.Method("Destroy", "(delay?: number)", "Destroys the entity and its children at the end of the frame, or after delay seconds of game time.", &Destroy);
		entity.Operator(sol::meta_function::equal_to, "__eq", "(other: Entity): boolean", "True for the same entity.", &EntityEqual);
		entity.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Entity('Crate', 1795385630925148461)\".", &EntityToString);
		entity.Finish();

		auto asset = binder.Type<ScriptAsset>("Asset", "A reference to an asset (from component fields and script properties).");
		asset.Property("id", "string", "The asset handle as a decimal string.", &AssetID);
		asset.Property("type", "string", "The asset type (\"Prefab\", \"Material\", \"LuaScript\", ...).", &AssetTypeName);
		asset.Property("path", "string", "The asset path (\"Assets/Prefabs/Crate.prefab\", \"Builtin/Cube\", \"Assets/Models/Crate.glb#Mesh0\"); empty for assets made at run time.", &AssetPath);
		asset.Property("isValid", "boolean", "False for the empty reference.", &AssetIsValid);
		asset.Operator(sol::meta_function::equal_to, "__eq", "(other: Asset|Material): boolean", "True for the same asset.", &AssetEqual);
		asset.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Asset(Prefab, 1234)\".", &AssetToString);
		asset.Finish();
	}

}
