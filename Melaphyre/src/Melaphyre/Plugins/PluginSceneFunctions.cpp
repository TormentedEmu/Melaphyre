#include "mppch.h"
#include "PluginSceneFunctions.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Plugins/PluginArguments.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <array>
#include <optional>
#include <string>

namespace Melaphyre {

	namespace {

		using Json = nlohmann::json;

		constexpr size_t MaxNameLength = 1024;

		// --- Scene ------------------------------------------------------------------------------------------

		using SceneFunction = Result<Json> (*)(Scene& scene, const Json& arguments);

		Result<Json> GetSceneName(Scene& scene, const Json&)
		{
			return Json(scene.GetName());
		}

		Result<Json> GetRootEntities(Scene& scene, const Json&)
		{
			std::vector<Entity> roots;
			for (UUID id : scene.GetRootEntities())
				roots.push_back(scene.GetEntityByUUID(id));
			return PluginArguments::EntityListJson(roots);
		}

		Result<Json> FindEntitiesWithTag(Scene& scene, const Json& arguments)
		{
			Result<std::string> tag = PluginArguments::StringArgument(arguments, 0, "tag");
			if (tag.IsError())
				return Error(tag.GetError());
			return PluginArguments::EntityListJson(scene.FindEntitiesWithTag(*tag));
		}

		Result<const ComponentInfo*> ComponentArgument(const Json& arguments, size_t index)
		{
			Result<std::string> name = PluginArguments::StringArgument(arguments, index, "component");
			if (name.IsError())
				return Error(name.GetError());
			const ComponentInfo* component = PluginArguments::FindComponentType(*name);
			if (!component)
				return Error("there is no component named '{}'", *name);
			return component;
		}

		Result<Json> FindEntitiesWithComponent(Scene& scene, const Json& arguments)
		{
			Result<const ComponentInfo*> component = ComponentArgument(arguments, 0);
			if (component.IsError())
				return Error(component.GetError());
			std::vector<Entity> entities;
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				if ((*component)->Has(scene.GetRegistry(), entity.GetHandle()))
					entities.push_back(entity);
			}
			return PluginArguments::EntityListJson(entities);
		}

		// An asset by its path or its ID (a decimal string).
		Result<AssetHandle> AssetArgument(const std::string& reference, AssetType type)
		{
			if (const std::optional<uint64_t> id = PluginArguments::ParseID(reference))
				return AssetHandle(*id);
			return AssetManager::GetActive().ResolveReference(reference, type);
		}

		Result<Json> Instantiate(Scene& scene, const Json& arguments)
		{
			Result<std::string> reference = PluginArguments::StringArgument(arguments, 0, "prefab");
			if (reference.IsError())
				return Error(reference.GetError());
			Result<AssetHandle> handle = AssetArgument(*reference, AssetType::Prefab);
			if (handle.IsError())
				return Error("no prefab '{}': {}", *reference, handle.GetError());
			if (AssetManager::GetAssetType(*handle) != AssetType::Prefab)
				return Error("'{}' is not a prefab", *reference);
			std::optional<glm::vec3> position;
			if (PluginArguments::Argument(arguments, 1))
			{
				Result<glm::vec3> value = PluginArguments::VectorArgument(arguments, 1, "position");
				if (value.IsError())
					return Error(value.GetError());
				position = *value;
			}
			std::optional<glm::quat> rotation;
			if (PluginArguments::Argument(arguments, 2))
			{
				Result<glm::quat> value = PluginArguments::RotationArgument(arguments, 2, "rotation");
				if (value.IsError())
					return Error(value.GetError());
				rotation = *value;
			}
			Result<Entity> parent = PluginArguments::OptionalEntityArgument(scene, arguments, 3, "parent");
			if (parent.IsError())
				return Error(parent.GetError());
			const Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(*handle);
			if (!prefab)
				return Error("the prefab '{}' could not be loaded (see the log)", *reference);
			const Entity instance = scene.Instantiate(*prefab, position, rotation, *parent);
			if (!instance)
				return Error("the prefab '{}' could not be instantiated (see the log)", *reference);
			return PluginArguments::EntityJson(instance);
		}

		Result<Json> LoadScene(Scene&, const Json& arguments)
		{
			Result<std::string> reference = PluginArguments::StringArgument(arguments, 0, "scene");
			if (reference.IsError())
				return Error(reference.GetError());
			if (!ScriptEngine::HasSceneLoadHandler())
				return Error("no scene host is installed (scenes are switched by the runtime player and by the editor in Play mode)");
			Result<AssetHandle> handle = AssetArgument(*reference, AssetType::Scene);
			if (handle.IsError() || AssetManager::GetAssetType(*handle) == AssetType::None)
				handle = SceneAsset::FindByName(*reference);
			if (handle.IsError())
				return Error(handle.GetError());
			if (AssetManager::GetAssetType(*handle) != AssetType::Scene)
				return Error("'{}' is not a scene", *reference);
			SceneLoadRequest request;
			request.Scene = *handle;
			request.Path = AssetManager::GetActive().GetReferenceText(*handle);
			if (Result<void> requested = ScriptEngine::RequestSceneLoad(request); requested.IsError())
				return Error(requested.GetError());
			return Json();
		}

		struct NamedSceneFunction
		{
			std::string_view Name;
			SceneFunction Function;
		};

		constexpr std::array<NamedSceneFunction, 6> SceneFunctions = { {
			{ "GetName", &GetSceneName },
			{ "GetRootEntities", &GetRootEntities },
			{ "FindEntitiesWithTag", &FindEntitiesWithTag },
			{ "FindEntitiesWithComponent", &FindEntitiesWithComponent },
			{ "Instantiate", &Instantiate },
			{ "Load", &LoadScene },
		} };

		// --- Entity -----------------------------------------------------------------------------------------

		using EntityFunction = Result<Json> (*)(Entity entity, const Json& arguments);

		// The running systems hear about a changed name, tag or layer as about component fields set from Lua.
		void NotifyInfoChanged(Entity entity)
		{
			const ComponentInfo* info = ComponentRegistry::Find<EntityInfoComponent>();
			MP_CORE_ASSERT(info, "EntityInfo is not registered");
			entity.GetScene()->NotifyComponentChanged(entity, *info);
		}

		// Behaviours turned on or off by a change to the hierarchy or the active flags hear of it at once.
		void RefreshActivation(Scene& scene)
		{
			if (ScriptSystem* scripts = scene.GetSystem<ScriptSystem>())
				scripts->RefreshActivation();
		}

		Result<std::string> NameArgument(const Json& arguments, size_t index, std::string_view name)
		{
			Result<std::string> text = PluginArguments::StringArgument(arguments, index, name);
			if (text.IsOk() && (text->size() > MaxNameLength || !Unicode::IsValidUTF8(*text)))
				return Error("{} must be valid UTF-8 of at most {} bytes", name, MaxNameLength);
			return text;
		}

		Result<Json> SetName(Entity entity, const Json& arguments)
		{
			Result<std::string> name = NameArgument(arguments, 1, "name");
			if (name.IsError())
				return Error(name.GetError());
			entity.SetName(std::move(*name));
			NotifyInfoChanged(entity);
			return Json();
		}

		Result<Json> GetTag(Entity entity, const Json&)
		{
			return Json(entity.GetComponent<EntityInfoComponent>().Tag);
		}

		Result<Json> SetTag(Entity entity, const Json& arguments)
		{
			Result<std::string> tag = NameArgument(arguments, 1, "tag");
			if (tag.IsError())
				return Error(tag.GetError());
			entity.GetComponent<EntityInfoComponent>().Tag = std::move(*tag);
			NotifyInfoChanged(entity);
			return Json();
		}

		Result<Json> GetLayer(Entity entity, const Json&)
		{
			return Json(entity.GetComponent<EntityInfoComponent>().Layer);
		}

		Result<Json> SetLayer(Entity entity, const Json& arguments)
		{
			Result<int64_t> layer = PluginArguments::IntegerArgument(arguments, 1, "layer", 0, 31);
			if (layer.IsError())
				return Error(layer.GetError());
			entity.GetComponent<EntityInfoComponent>().Layer = static_cast<uint32_t>(*layer);
			NotifyInfoChanged(entity);
			return Json();
		}

		Result<Json> IsActive(Entity entity, const Json&)
		{
			return Json(entity.IsActive());
		}

		Result<Json> IsActiveInHierarchy(Entity entity, const Json&)
		{
			return Json(entity.IsActiveInHierarchy());
		}

		Result<Json> SetActive(Entity entity, const Json& arguments)
		{
			Result<bool> active = PluginArguments::BoolArgument(arguments, 1, "active");
			if (active.IsError())
				return Error(active.GetError());
			if (entity.IsActive() != *active)
			{
				Scene& scene = *entity.GetScene();
				entity.SetActive(*active);
				RefreshActivation(scene);
			}
			return Json();
		}

		Result<Json> GetParent(Entity entity, const Json&)
		{
			return PluginArguments::EntityJson(entity.GetParent());
		}

		Result<Json> SetParent(Entity entity, const Json& arguments)
		{
			Scene& scene = *entity.GetScene();
			Result<Entity> parent = PluginArguments::OptionalEntityArgument(scene, arguments, 1, "parent");
			Result<bool> keepWorldTransform = PluginArguments::BoolArgument(arguments, 2, "keepWorldTransform");
			if (parent.IsError() || keepWorldTransform.IsError())
				return Error(parent.IsError() ? parent.GetError() : keepWorldTransform.GetError());
			if (Result<void> changed = scene.SetParent(entity, *parent, *keepWorldTransform); changed.IsError())
				return Error(changed.GetError());
			RefreshActivation(scene);
			return Json();
		}

		Result<Json> GetChildren(Entity entity, const Json&)
		{
			return PluginArguments::EntityListJson(entity.GetChildren());
		}

		Result<Json> FindChild(Entity entity, const Json& arguments)
		{
			Result<std::string> path = PluginArguments::StringArgument(arguments, 1, "path");
			if (path.IsError())
				return Error(path.GetError());
			return PluginArguments::EntityJson(entity.FindChild(*path));
		}

		Result<Json> FindDescendant(Entity entity, const Json& arguments)
		{
			Result<std::string> name = PluginArguments::StringArgument(arguments, 1, "name");
			if (name.IsError())
				return Error(name.GetError());
			return PluginArguments::EntityJson(entity.FindDescendant(*name));
		}

		// The entity itself or its first active descendant with the component, in hierarchy order.
		Result<Json> FindComponentInChildren(Entity entity, const Json& arguments)
		{
			Result<const ComponentInfo*> component = ComponentArgument(arguments, 1);
			Result<bool> includeInactive = PluginArguments::BoolArgument(arguments, 2, "includeInactive");
			if (component.IsError() || includeInactive.IsError())
				return Error(component.IsError() ? component.GetError() : includeInactive.GetError());
			const Scene& scene = *entity.GetScene();
			std::vector<Entity> stack = { entity };
			for (size_t visited = 0; !stack.empty() && visited <= scene.GetEntityCount(); visited++)
			{
				const Entity current = stack.back();
				stack.pop_back();
				if ((*component)->Has(scene.GetRegistry(), current.GetHandle()))
					return PluginArguments::EntityJson(current);
				const std::vector<Entity> children = current.GetChildren();
				for (auto child = children.rbegin(); child != children.rend(); ++child)
				{
					if (*includeInactive || child->IsActive())
						stack.push_back(*child);
				}
			}
			return Json();
		}

		// The entity itself or its nearest ancestor with the component.
		Result<Json> FindComponentInParent(Entity entity, const Json& arguments)
		{
			Result<const ComponentInfo*> component = ComponentArgument(arguments, 1);
			if (component.IsError())
				return Error(component.GetError());
			const Scene& scene = *entity.GetScene();
			for (size_t depth = 0; entity && depth <= scene.GetEntityCount(); depth++)
			{
				if ((*component)->Has(scene.GetRegistry(), entity.GetHandle()))
					return PluginArguments::EntityJson(entity);
				entity = entity.GetParent();
			}
			return Json();
		}

		Result<Json> GetLocalTransform(Entity entity, const Json&)
		{
			const TransformComponent& transform = entity.GetTransform();
			return Json{ { "Position", PluginArguments::VectorJson(transform.Translation) }, { "Rotation", PluginArguments::RotationJson(transform.Rotation) }, { "Scale", PluginArguments::VectorJson(transform.Scale) } };
		}

		Result<Json> SetLocalPosition(Entity entity, const Json& arguments)
		{
			Result<glm::vec3> position = PluginArguments::VectorArgument(arguments, 1, "position");
			if (position.IsError())
				return Error(position.GetError());
			entity.GetTransform().Translation = *position;
			return Json();
		}

		Result<Json> SetLocalRotation(Entity entity, const Json& arguments)
		{
			Result<glm::quat> rotation = PluginArguments::RotationArgument(arguments, 1, "rotation");
			if (rotation.IsError())
				return Error(rotation.GetError());
			entity.GetTransform().SetRotation(*rotation);
			return Json();
		}

		Result<Json> SetLocalScale(Entity entity, const Json& arguments)
		{
			Result<glm::vec3> scale = PluginArguments::VectorArgument(arguments, 1, "scale");
			if (scale.IsError())
				return Error(scale.GetError());
			entity.GetTransform().Scale = *scale;
			return Json();
		}

		struct NamedEntityFunction
		{
			std::string_view Name;
			EntityFunction Function;
		};

		constexpr std::array<NamedEntityFunction, 19> EntityFunctions = { {
			{ "SetName", &SetName },
			{ "GetTag", &GetTag },
			{ "SetTag", &SetTag },
			{ "GetLayer", &GetLayer },
			{ "SetLayer", &SetLayer },
			{ "IsActive", &IsActive },
			{ "IsActiveInHierarchy", &IsActiveInHierarchy },
			{ "SetActive", &SetActive },
			{ "GetParent", &GetParent },
			{ "SetParent", &SetParent },
			{ "GetChildren", &GetChildren },
			{ "FindChild", &FindChild },
			{ "FindDescendant", &FindDescendant },
			{ "FindComponentInChildren", &FindComponentInChildren },
			{ "FindComponentInParent", &FindComponentInParent },
			{ "GetLocalTransform", &GetLocalTransform },
			{ "SetLocalPosition", &SetLocalPosition },
			{ "SetLocalRotation", &SetLocalRotation },
			{ "SetLocalScale", &SetLocalScale },
		} };

		Result<Json> Done(const Result<void>& result)
		{
			if (result.IsError())
				return Error(result.GetError());
			return Json();
		}

		template<typename T>
		Json OptionalJson(const std::optional<T>& value)
		{
			return value ? Json(*value) : Json();
		}

	}

	Result<nlohmann::json> PluginSceneFunctions::InvokeScene(Scene& scene, std::string_view function, const nlohmann::json& arguments)
	{
		for (const NamedSceneFunction& entry : SceneFunctions)
		{
			if (entry.Name == function)
				return entry.Function(scene, arguments);
		}
		return Error("unknown function 'Scene.{}'", function);
	}

	Result<nlohmann::json> PluginSceneFunctions::InvokeEntity(Scene& scene, std::string_view function, const nlohmann::json& arguments)
	{
		for (const NamedEntityFunction& entry : EntityFunctions)
		{
			if (entry.Name != function)
				continue;
			Result<Entity> entity = PluginArguments::EntityArgument(scene, arguments, 0, "entity");
			if (entity.IsError())
				return Error(entity.GetError());
			return entry.Function(*entity, arguments);
		}
		return Error("unknown function 'Entity.{}'", function);
	}

	Result<nlohmann::json> PluginSceneFunctions::InvokePrefs(std::string_view function, const nlohmann::json& arguments)
	{
		ScriptPrefs& prefs = ScriptEngine::GetPrefs();
		if (function == "Save")
			return Done(prefs.Save());
		if (function == "DeleteAll")
		{
			prefs.DeleteAll();
			return Json();
		}

		Result<std::string> key = PluginArguments::StringArgument(arguments, 0, "key");
		if (key.IsError())
			return Error(key.GetError());
		if (function == "HasKey")
			return Json(prefs.HasKey(*key));
		if (function == "DeleteKey")
		{
			prefs.DeleteKey(*key);
			return Json();
		}
		if (function == "GetString")
			return OptionalJson(prefs.GetString(*key));
		if (function == "GetNumber")
			return OptionalJson(prefs.GetNumber(*key));
		if (function == "GetBool")
			return OptionalJson(prefs.GetBool(*key));
		if (function == "SetString")
		{
			Result<std::string> value = PluginArguments::StringArgument(arguments, 1, "value");
			return value.IsError() ? Result<Json>(Error(value.GetError())) : Done(prefs.SetString(*key, *value));
		}
		if (function == "SetNumber")
		{
			const Json* value = PluginArguments::Argument(arguments, 1);
			if (!value || !value->is_number())
				return Error("value must be a number");
			return Done(prefs.SetNumber(*key, value->get<double>()));
		}
		if (function == "SetBool")
		{
			Result<bool> value = PluginArguments::BoolArgument(arguments, 1, "value");
			return value.IsError() ? Result<Json>(Error(value.GetError())) : Done(prefs.SetBool(*key, *value));
		}
		return Error("unknown function 'Prefs.{}'", function);
	}

}
