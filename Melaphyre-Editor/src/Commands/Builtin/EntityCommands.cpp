#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <limits>
#include <unordered_set>

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr std::string_view PresetNames[] = { "Empty", "Cube", "Sphere", "Capsule", "Cylinder", "Plane", "Quad", "Cone", "Torus", "Camera", "DirectionalLight",
			"PointLight", "SpotLight", "SkyLight", "Fog", "AudioSource", "AudioListener", "TextScreen", "TextWorld", "PostProcess", "Sprite", "ParticleSystem" };

		std::string DefaultName(std::string_view preset)
		{
			if (preset == "Empty")
				return "Entity";
			if (preset == "DirectionalLight")
				return "Directional Light";
			if (preset == "PointLight")
				return "Point Light";
			if (preset == "SpotLight")
				return "Spot Light";
			if (preset == "SkyLight")
				return "Sky Light";
			if (preset == "AudioSource")
				return "Audio Source";
			if (preset == "AudioListener")
				return "Audio Listener";
			if (preset == "TextScreen" || preset == "TextWorld")
				return "Text";
			if (preset == "PostProcess")
				return "Post-processing";
			if (preset == "ParticleSystem")
				return "Particle System";
			return std::string(preset);
		}

		// Adds a preset's components (Unity's choices for primitives' colliders).
		void ApplyPreset(Entity entity, std::string_view preset)
		{
			Scene& scene = *entity.GetScene();
			const std::pair<std::string_view, AssetHandle> meshes[] = { { "Cube", BuiltinAssets::Cube }, { "Sphere", BuiltinAssets::Sphere }, { "Capsule", BuiltinAssets::Capsule },
				{ "Cylinder", BuiltinAssets::Cylinder }, { "Plane", BuiltinAssets::Plane }, { "Quad", BuiltinAssets::Quad }, { "Cone", BuiltinAssets::Cone }, { "Torus", BuiltinAssets::Torus } };
			for (const auto& [name, mesh] : meshes)
			{
				if (preset != name)
					continue;
				entity.AddComponent<MeshRendererComponent>().Mesh = mesh;
				if (preset == "Cube")
					entity.AddComponent<BoxColliderComponent>();
				else if (preset == "Sphere")
					entity.AddComponent<SphereColliderComponent>();
				else if (preset == "Capsule" || preset == "Cylinder")
					entity.AddComponent<CapsuleColliderComponent>();
				else
					entity.AddComponent<MeshColliderComponent>().Convex = preset == "Cone";
				return;
			}

			if (preset == "Camera")
			{
				const bool hasPrimary = scene.GetPrimaryCameraEntity().IsValid();
				entity.AddComponent<CameraComponent>().Primary = !hasPrimary;
			}
			else if (preset == "DirectionalLight")
			{
				entity.GetTransform().SetRotationEuler({ -50.0f, -30.0f, 0.0f });
				entity.AddComponent<LightComponent>().Type = LightType::Directional;
			}
			else if (preset == "PointLight")
				entity.AddComponent<LightComponent>().Type = LightType::Point;
			else if (preset == "SpotLight")
				entity.AddComponent<LightComponent>().Type = LightType::Spot;
			else if (preset == "SkyLight")
				entity.AddComponent<SkyLightComponent>().Environment = BuiltinAssets::DefaultSky;
			else if (preset == "Fog")
				entity.AddComponent<FogComponent>();
			else if (preset == "AudioSource")
				entity.AddComponent<AudioSourceComponent>();
			else if (preset == "AudioListener")
				entity.AddComponent<AudioListenerComponent>();
			else if (preset == "TextScreen" || preset == "TextWorld")
			{
				TextRendererComponent& text = entity.AddComponent<TextRendererComponent>();
				text.Text = "New Text";
				text.Space = preset == "TextWorld" ? TextSpace::World : TextSpace::Screen;
			}
			else if (preset == "PostProcess")
				entity.AddComponent<PostProcessComponent>();
			else if (preset == "Sprite")
				entity.AddComponent<SpriteRendererComponent>().Sprite = BuiltinAssets::Square;
			else if (preset == "ParticleSystem")
				entity.AddComponent<ParticleSystemComponent>();
		}

		Expected<glm::vec3> ReadVector(const Json& json, std::string_view name)
		{
			glm::vec3 vector(0.0f);
			for (int i = 0; i < 3; i++)
			{
				const double component = json[static_cast<size_t>(i)].get<double>();
				if (!std::isfinite(component) || std::abs(component) > 1.0e12)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}[{}] is not a finite number", name, i)).WithData("field", std::string(name));
				vector[i] = static_cast<float>(component);
			}
			return vector;
		}

		// Euler degrees [x, y, z] or a quaternion [x, y, z, w].
		Expected<glm::quat> ReadRotation(const Json& json, std::string_view name)
		{
			if (json.size() == 4)
			{
				// Range-checked as doubles first: converting an out-of-range double to float is undefined.
				for (const Json& component : json)
				{
					if (!component.is_number() || std::fabs(component.get<double>()) > 1e30)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{} is not a valid quaternion [x, y, z, w]", name)).WithData("field", std::string(name));
				}
				const glm::quat rotation(json[3].get<float>(), json[0].get<float>(), json[1].get<float>(), json[2].get<float>());
				if (!Math::IsFinite(rotation) || glm::length(rotation) < 1e-6f)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{} is not a valid quaternion [x, y, z, w]", name)).WithData("field", std::string(name));
				return glm::normalize(rotation);
			}
			Expected<glm::vec3> euler = ReadVector(json, name);
			if (!euler)
				return euler.GetError();
			return Math::EulerDegreesToQuat(*euler);
		}

		// Running systems (physics bodies, audio emitters) follow the edited transform.
		void NotifyTransformChanged(Entity entity)
		{
			if (const ComponentInfo* transform = ComponentRegistry::Find<TransformComponent>())
				entity.GetScene()->NotifyComponentChanged(entity, *transform);
		}

		// Applies position/rotation/scale parameters to the local transform (Euler angles keep their
		// hint so files show what was entered).
		std::optional<CommandError> ApplyLocalTransform(Entity entity, const Json& params)
		{
			TransformComponent& transform = entity.GetTransform();
			if (params.contains("position"))
			{
				Expected<glm::vec3> position = ReadVector(params["position"], "position");
				if (!position)
					return position.GetError();
				transform.Translation = *position;
			}
			if (params.contains("rotation"))
			{
				const Json& rotation = params["rotation"];
				if (rotation.size() == 3)
				{
					Expected<glm::vec3> euler = ReadVector(rotation, "rotation");
					if (!euler)
						return euler.GetError();
					transform.SetRotationEuler(*euler);
				}
				else
				{
					Expected<glm::quat> quaternion = ReadRotation(rotation, "rotation");
					if (!quaternion)
						return quaternion.GetError();
					transform.SetRotation(*quaternion);
				}
			}
			if (params.contains("scale"))
			{
				Expected<glm::vec3> scale = ReadVector(params["scale"], "scale");
				if (!scale)
					return scale.GetError();
				transform.Scale = *scale;
			}
			return std::nullopt;
		}

		std::optional<CommandError> CheckTag(CommandContext& context, const std::string& tag)
		{
			const Ref<Project>& project = context.GetEditor().GetProject();
			if (!project)
				return std::nullopt;
			const std::vector<std::string>& tags = project->GetSettings().Tags;
			if (std::find(tags.begin(), tags.end(), tag) != tags.end())
				return std::nullopt;
			return CommandError::Make(ErrorCode::NotFound, fmt::format("Tag '{}' is not defined in the project", tag), fmt::format("Tags: {}. Add one with project.setSettings {{\"settings\": {{\"Tags\": [...]}}}}.", Suggestions::Join(tags)))
				.WithData("kind", "tag")
				.WithData("name", tag);
		}

		// Entities without their descendants that are also in the list (operations on a subtree).
		// Names are path segments ("/Level/Player"): a '/' would make paths resolve to another entity.
		std::optional<CommandError> CheckEntityName(const std::string& name)
		{
			if (name.find('/') != std::string::npos)
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' contains '/', which separates names in entity paths", name), "Choose a name without '/'.").WithData("field", "name");
			return std::nullopt;
		}

		std::vector<Entity> SelectionRoots(const std::vector<Entity>& entities)
		{
			// One walk up the ancestors per entity (not a pairwise check): large selections stay fast.
			std::unordered_set<UUID> selected;
			for (const Entity& entity : entities)
				selected.insert(entity.GetUUID());
			std::vector<Entity> roots;
			for (const Entity& entity : entities)
			{
				bool covered = false;
				for (Entity ancestor = entity.GetParent(); ancestor.IsValid() && !covered; ancestor = ancestor.GetParent())
					covered = selected.contains(ancestor.GetUUID());
				if (!covered)
					roots.push_back(entity);
			}
			return roots;
		}

		std::string UniqueCopyName(Entity original)
		{
			// "Cube" -> "Cube (1)", "Cube (1)" -> "Cube (2)": the next free number among the siblings.
			std::string base = original.GetName();
			if (base.size() > 4 && base.back() == ')')
			{
				const size_t open = base.rfind(" (");
				if (open != std::string::npos && std::all_of(base.begin() + static_cast<ptrdiff_t>(open) + 2, base.end() - 1, [](char c) { return c >= '0' && c <= '9'; }))
					base = base.substr(0, open);
			}
			std::vector<Entity> siblings;
			Scene& scene = *original.GetScene();
			if (Entity parent = original.GetParent(); parent.IsValid())
				siblings = parent.GetChildren();
			else
			{
				for (UUID id : scene.GetRootEntities())
					siblings.push_back(scene.GetEntityByUUID(id));
			}
			for (int number = 1;; number++)
			{
				const std::string candidate = fmt::format("{} ({})", base, number);
				const bool taken = std::any_of(siblings.begin(), siblings.end(), [&](const Entity& sibling) { return sibling.IsValid() && sibling.GetName() == candidate; });
				if (!taken)
					return candidate;
			}
		}

		bool MatchesWildcard(std::string_view pattern, std::string_view text)
		{
			// Case-insensitive '*' and '?' matching with backtracking on the last '*'.
			size_t p = 0;
			size_t t = 0;
			size_t star = std::string_view::npos;
			size_t resume = 0;
			while (t < text.size())
			{
				if (p < pattern.size() && (pattern[p] == '?' || StringUtils::ToLowerASCII(pattern[p]) == StringUtils::ToLowerASCII(text[t])))
				{
					p++;
					t++;
				}
				else if (p < pattern.size() && pattern[p] == '*')
				{
					star = p++;
					resume = t;
				}
				else if (star != std::string_view::npos)
				{
					p = star + 1;
					t = ++resume;
				}
				else
					return false;
			}
			while (p < pattern.size() && pattern[p] == '*')
				p++;
			return p == pattern.size();
		}

		Json EntitiesJson(const std::vector<Entity>& entities)
		{
			Json list = Json::array();
			for (const Entity& entity : entities)
				list.push_back(CommandContext::EntityInfo(entity));
			return list;
		}

		Schema EntitiesResult()
		{
			return Schema::Object().Required("entities", Schema::Array(Schema::Ref("EntityInfo"))).Property("transient", Schema::Boolean());
		}

		Schema EntityList(uint64_t maximum = 10000)
		{
			return Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(maximum);
		}

		Schema TransformResult()
		{
			return Schema::Object().Required("local", Schema::Ref("Transform")).Required("world", Schema::Ref("Transform")).Property("transient", Schema::Boolean());
		}

		Json TransformsJson(Entity entity)
		{
			return Json{ { "local", LocalTransformToJson(entity) }, { "world", WorldTransformToJson(entity) } };
		}

	}

	void RegisterEntityCommands(CommandRegistry& registry)
	{
		std::vector<std::string> presets;
		for (std::string_view preset : PresetNames)
			presets.emplace_back(preset);

		CommandBuilder(registry, "entity.create", "Create entity")
			.Summary("Creates an entity: empty, a primitive (Cube, Sphere, ...) or a preset (Camera, PointLight, TextScreen, Sprite, ...), optionally with component values.")
			.Description(
				"Primitives get a MeshRenderer with the built-in mesh and a collider (Cube: BoxCollider, Sphere: SphereCollider, Capsule/Cylinder: CapsuleCollider, others: MeshCollider). "
				"`components` adds components or updates the preset's ones: `{\"Light\": {\"Intensity\": 3}, \"Rigidbody\": {}}` (component.list shows the fields). "
				"Without `position` the entity is created at the origin. Returns `{id, name, path, components}`: use the id in later calls.")
			.Params(Schema::Object()
					.Property("name", Schema::String().MinLength(1).MaxLength(256).Description("Entity name. Default: the preset's name."))
					.Property("preset", Schema::Enum(presets).Default("Empty"))
					.Property("parent", Schema::Ref("EntityRef"))
					.Property("siblingIndex", Schema::Integer().Minimum(0))
					.Property("position", Schema::Ref("Vec3").Description("Local position. Default [0, 0, 0]."))
					.Property("rotation", Schema::Ref("Euler"))
					.Property("scale", Schema::Ref("Vec3"))
					.Property("components", Schema::Map(Schema::Object().AnyProperties()).Description("Component name -> { Field: value }, added or updated after the preset."))
					.Property("tag", Schema::String().MinLength(1))
					.Property("layer", Schema::Integer().Range(0, 31))
					.Property("active", Schema::Boolean().Default(true))
					.Property("select", Schema::Boolean().Default(false)))
			.Result(Schema::Object()
					.Required("id", Schema::String())
					.Required("name", Schema::String())
					.Required("path", Schema::String())
					.Required("components", Schema::Array(Schema::String()))
					.Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::TypeMismatch, ErrorCode::NotFound })
			.Example("A red point light", Json::parse(R"({"name":"Lamp","preset":"PointLight","position":[0,3,0],"components":{"Light":{"Color":[1,0.2,0.2],"Intensity":5}}})"))
			.Example("A physics crate", Json::parse(R"({"name":"Crate","preset":"Cube","position":[0,5,0],"components":{"Rigidbody":{"Mass":2}}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Scene& scene = context.GetScene();
			const std::string preset = context.GetString("preset");

			Entity parent;
			if (params.contains("parent"))
			{
				Expected<Entity> resolved = context.ResolveEntity(params["parent"]);
				if (!resolved)
					return resolved.GetError();
				parent = *resolved;
			}
			if (params.contains("tag"))
			{
				if (std::optional<CommandError> tag = CheckTag(context, context.GetString("tag")))
					return *tag;
			}

				// Validate every component value before creating anything.
			std::vector<std::pair<const ComponentInfo*, ValueJson::FieldValues>> components;
			if (params.contains("components"))
			{
				for (const auto& [name, values] : params["components"].items())
				{
					Expected<const ComponentInfo*> info = ValueJson::FindComponentType(name);
					if (!info)
						return info.GetError();
					Expected<ValueJson::FieldValues> parsed = ValueJson::ParseComponentValues(context, **info, values);
					if (!parsed)
						return parsed.GetError();
					components.emplace_back(*info, std::move(*parsed));
				}
			}

			const UUID id;
			if (UndoTransaction* transaction = context.GetTransaction())
				transaction->MarkCreated(id);
			const std::string name = context.Has("name") ? context.GetString("name") : DefaultName(preset);
			if (std::optional<CommandError> invalid = CheckEntityName(name))
				return *invalid;
			Entity entity = parent.IsValid() ? scene.CreateEntityWithUUID(id, name, parent) : scene.CreateEntityWithUUID(id, name);
			if (!entity.IsValid())
				return CommandError::Make(ErrorCode::InternalError, "The scene refused to create the entity");
			ApplyPreset(entity, preset);
			if (std::optional<CommandError> transform = ApplyLocalTransform(entity, params))
				return *transform;
			for (const auto& [info, values] : components)
			{
				if (std::optional<CommandError> added = AddComponentWithValues(entity, *info, values))
					return *added;
			}
			EntityInfoComponent& entityInfo = entity.GetComponent<EntityInfoComponent>();
			if (params.contains("tag"))
				entityInfo.Tag = context.GetString("tag");
			if (params.contains("layer"))
				entityInfo.Layer = static_cast<uint32_t>(context.GetInteger("layer"));
			// Through the scene so that running systems hear about an entity created inactive at once.
			entity.SetActive(context.GetBool("active"));
			if (params.contains("siblingIndex"))
				static_cast<void>(scene.SetSiblingIndex(entity, static_cast<size_t>(context.GetInteger("siblingIndex"))));
			if (context.GetBool("select"))
				context.GetEditor().GetSelection().Set({ SelectionKind::Entities, { entity.GetUUID() }, {}, entity.GetUUID() });

			Json result = CommandContext::EntityInfo(entity);
			Json names = Json::array();
			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->HasFlag(ComponentFlags::Hidden) && info->IsSerialized() && info->Has(scene.GetRegistry(), entity.GetHandle()))
					names.push_back(info->Name);
			}
			result["components"] = std::move(names);
			return context.Finish(std::move(result));
		});

		CommandBuilder(registry, "entity.destroy", "Destroy entities")
			.Summary("Destroys entities and their descendants.")
			.Params(Schema::Object().Required("entities", EntityList()))
			.Result(Schema::Object().Required("destroyed", Schema::Array(Schema::Ref("EntityInfo"))).Required("count", Schema::Integer().Description("Including descendants.")).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Destructive)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Scene& scene = context.GetScene();
			Json destroyed = Json::array();
			size_t count = 0;
			for (Entity entity : SelectionRoots(*entities))
			{
				destroyed.push_back(CommandContext::EntityInfo(entity));
				context.TouchSubtree(entity);
				std::vector<Entity> stack = { entity };
				while (!stack.empty())
				{
					Entity current = stack.back();
					stack.pop_back();
					count++;
					for (const Entity& child : current.GetChildren())
						stack.push_back(child);
				}
				scene.DestroyEntity(entity);
			}
			context.GetEditor().GetSelection().Prune(scene);
			return context.Finish(Json{ { "destroyed", std::move(destroyed) }, { "count", count } });
		});

		CommandBuilder(registry, "entity.duplicate", "Duplicate entities")
			.Summary("Copies entities with their descendants (new ids, internal references remapped), placed right after the originals.")
			.Params(Schema::Object().Required("entities", EntityList(1000)))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			std::vector<Entity> copies;
			for (Entity entity : SelectionRoots(*entities))
			{
				const std::string name = UniqueCopyName(entity);
				Entity copy = context.GetScene().DuplicateEntity(entity);
				if (!copy.IsValid())
					return CommandError::Make(ErrorCode::InternalError, fmt::format("Entity '{}' could not be duplicated", entity.GetName()));
				context.MarkCreatedSubtree(copy);
				copy.SetName(name);
				copies.push_back(copy);
			}
			return context.Finish(Json{ { "entities", EntitiesJson(copies) } });
		});

		CommandBuilder(registry, "entity.rename", "Rename entity")
			.Summary("Renames an entity.")
			.Description("Names need not be unique, but references by name need a unique one. Names cannot contain '/' (it separates entity paths); names that are all digits can only be referenced by id.")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")).Required("name", Schema::String().MinLength(1).MaxLength(256)))
			.Result(Schema::Object().Required("id", Schema::String()).Required("name", Schema::String()).Required("path", Schema::String()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			context.Touch(*entity);
			if (std::optional<CommandError> invalid = CheckEntityName(context.GetString("name")))
				return *invalid;
			entity->SetName(context.GetString("name"));
			return context.Finish(CommandContext::EntityInfo(*entity));
		});

		CommandBuilder(registry, "entity.setParent", "Set parent")
			.Summary("Moves entities under a new parent (null: to the scene root), keeping their world transform by default.")
			.Params(Schema::Object()
					.Required("entities", EntityList())
					.Required("parent", Schema::Ref("EntityRef").Nullable().Description("The new parent, or null for the scene root."))
					.Property("siblingIndex", Schema::Integer().Minimum(0).Description("Where the moved entities go among the new parent's children that are not moved (0 = before the first; clamped to after the last); they stay together in the given order. Default: after the last child."))
					.Property("keepWorldTransform", Schema::Boolean().Default(true)))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::InvalidHierarchy })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Entity parent;
			if (!params["parent"].is_null())
			{
				Expected<Entity> resolved = context.ResolveEntity(params["parent"]);
				if (!resolved)
					return resolved.GetError();
				parent = *resolved;
			}
			Scene& scene = context.GetScene();
			for (const Entity& entity : *entities)
			{
				if (parent.IsValid() && (parent == entity || scene.IsDescendantOf(parent, entity)))
					return CommandError::Make(ErrorCode::InvalidHierarchy, fmt::format("'{}' cannot become a child of '{}': that would make it its own ancestor", entity.GetName(), parent.GetName()))
						.WithData("entity", CommandContext::EntityInfo(entity))
						.WithData("parent", CommandContext::EntityInfo(parent));
			}
			const bool keepWorld = context.GetBool("keepWorldTransform");
			// Every entity's place is recorded before any of them moves: each move shifts the sibling
			// indices of the others, and undo puts them back at the recorded indices.
			for (Entity entity : *entities)
				context.Touch(entity);
			const UUID parentID = parent.IsValid() ? parent.GetUUID() : UUID(0);
			for (Entity entity : *entities)
			{
				// Already under the new parent (a reorder): only its place changes, to the end like a
				// reparent. Going through SetParent would recompute its local transform from the world
				// matrix, which rounds it and replaces the rotation's Euler angles.
				if (entity.GetComponent<RelationshipComponent>().Parent == parentID)
				{
					static_cast<void>(scene.SetSiblingIndex(entity, std::numeric_limits<size_t>::max()));
					continue;
				}
				if (Result<void> moved = scene.SetParent(entity, parent, keepWorld); moved.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' cannot be moved: {}", entity.GetName(), moved.GetError()));
			}
			if (context.Has("siblingIndex"))
			{
				// Every moved entity is now among the last children, in the given order, and the others
				// kept their order: the block moves to its index among those others.
				const size_t siblings = parent.IsValid() ? parent.GetComponent<RelationshipComponent>().Children.size() : scene.GetRootEntities().size();
				const size_t staying = siblings > entities->size() ? siblings - entities->size() : 0;
				size_t index = std::min(static_cast<size_t>(context.GetInteger("siblingIndex")), staying);
				for (Entity entity : *entities)
					static_cast<void>(scene.SetSiblingIndex(entity, index++));
			}
			return context.Finish(Json{ { "entities", EntitiesJson(*entities) } });
		});

		CommandBuilder(registry, "entity.reorder", "Reorder entity")
			.Summary("Moves an entity to another position among its siblings (0 = first).")
			.Params(Schema::Object().Required("entity", Schema::Ref("EntityRef")).Required("siblingIndex", Schema::Integer().Minimum(0).Description("Clamped to the last position.")))
			.Result(Schema::Object().Required("entity", Schema::Ref("EntityInfo")).Required("siblingIndex", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Scene& scene = context.GetScene();
			const Entity parent = entity->GetParent();
			const size_t siblings = parent.IsValid() ? parent.GetChildren().size() : scene.GetRootEntities().size();
			context.Touch(*entity);
			static_cast<void>(scene.SetSiblingIndex(*entity, std::min(static_cast<size_t>(context.GetInteger("siblingIndex")), siblings - 1)));
			return context.Finish(Json{ { "entity", CommandContext::EntityInfo(*entity) }, { "siblingIndex", scene.GetSiblingIndex(*entity) } });
		});

		CommandBuilder(registry, "entity.setActive", "Activate or deactivate")
			.Summary("Sets entities active or inactive (inactive entities and their children do not update, render or simulate).")
			.Params(Schema::Object().Required("entities", EntityList()).Required("active", Schema::Boolean()))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				entity.SetActive(context.GetBool("active"));
			}
			return context.Finish(Json{ { "entities", EntitiesJson(*entities) } });
		});

		CommandBuilder(registry, "entity.setTag", "Set tag")
			.Summary("Sets the tag of entities (the tag must be defined in the project settings).")
			.Params(Schema::Object().Required("entities", EntityList()).Required("tag", Schema::String().MinLength(1)))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			const std::string tag = context.GetString("tag");
			if (std::optional<CommandError> unknown = CheckTag(context, tag))
				return *unknown;
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				entity.GetComponent<EntityInfoComponent>().Tag = tag;
			}
			return context.Finish(Json{ { "entities", EntitiesJson(*entities) } });
		});

		CommandBuilder(registry, "entity.setLayer", "Set layer")
			.Summary("Sets the layer (0-31) of entities: physics collision filtering and camera culling.")
			.Params(Schema::Object().Required("entities", EntityList()).Required("layer", Schema::Integer().Range(0, 31)))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				entity.GetComponent<EntityInfoComponent>().Layer = static_cast<uint32_t>(context.GetInteger("layer"));
			}
			return context.Finish(Json{ { "entities", EntitiesJson(*entities) } });
		});

		CommandBuilder(registry, "entity.get", "Get entity")
			.Summary("Returns an entity: identity, hierarchy, tag, layer, prefab link, world transform and component values.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Property("components", Schema::Array(Schema::String()).Description("Only these components (default: all)."))
					.Property("includeChildren", Schema::Boolean().Default(false).Description("Also return the children's details.")))
			.Result(Schema::Object()
					.Required("id", Schema::String())
					.Required("name", Schema::String())
					.Required("path", Schema::String())
					.Required("active", Schema::Boolean())
					.Required("activeInHierarchy", Schema::Boolean())
					.Required("tag", Schema::String())
					.Required("layer", Schema::Integer())
					.Required("parent", Schema::Ref("EntityInfo").Nullable())
					.Required("children", Schema::Array(Schema::Ref("EntityInfo")))
					.Required("prefab", Schema::Object().Required("asset", Schema::Ref("AssetInfo").Nullable()).Required("sourceEntity", Schema::String()).Nullable())
					.Required("components", Schema::Object().AnyProperties().Description("{ Component: { Field: value } }"))
					.Required("world", Schema::Ref("Transform"))
					.Property("childDetails", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			std::optional<std::vector<const ComponentInfo*>> only;
			if (params.contains("components"))
			{
				only.emplace();
				for (const Json& name : params["components"])
				{
					Expected<const ComponentInfo*> info = ValueJson::FindComponentType(name.get<std::string>(), true);
					if (!info)
						return info.GetError();
					only->push_back(*info);
				}
			}
			auto describe = [&](Entity target) {
				const EntityInfoComponent& info = target.GetComponent<EntityInfoComponent>();
				Json detail = CommandContext::EntityInfo(target);
				detail["active"] = info.Active;
				detail["activeInHierarchy"] = target.IsActiveInHierarchy();
				detail["tag"] = info.Tag;
				detail["layer"] = info.Layer;
				const Entity parent = target.GetParent();
				detail["parent"] = parent.IsValid() ? CommandContext::EntityInfo(parent) : Json(nullptr);
				detail["children"] = EntitiesJson(target.GetChildren());
				if (const PrefabInstanceComponent* prefab = target.TryGetComponent<PrefabInstanceComponent>())
					detail["prefab"] = Json{ { "asset", context.AssetInfo(prefab->Prefab) }, { "sourceEntity", std::to_string(static_cast<uint64_t>(prefab->SourceEntity)) } };
				else
					detail["prefab"] = nullptr;
				detail["components"] = ValueJson::EntityComponentsToWire(target, only ? &*only : nullptr);
				detail["world"] = WorldTransformToJson(target);
				return detail;
			};
			Json result = describe(*entity);
			if (context.GetBool("includeChildren"))
			{
				Json children = Json::array();
				for (const Entity& child : entity->GetChildren())
					children.push_back(describe(child));
				result["childDetails"] = std::move(children);
			}
			return result;
		});

		CommandBuilder(registry, "entity.find", "Find entities")
			.Summary("Finds entities by name (wildcards * and ?, case-insensitive), tag, component, layer or subtree.")
			.Params(Schema::Object()
					.Property("name", Schema::String().Description("Name pattern, e.g. \"Enemy*\"."))
					.Property("tag", Schema::String())
					.Property("component", Schema::String().Description("Entities with this component."))
					.Property("layer", Schema::Integer().Range(0, 31))
					.Property("activeOnly", Schema::Boolean().Default(false).Description("Only entities active in the hierarchy."))
					.Property("under", Schema::Ref("EntityRef").Description("Only descendants of this entity."))
					.Property("limit", Schema::Integer().Range(1, 10000).Default(100)))
			.Result(Schema::Object().Required("entities", Schema::Array(Schema::Ref("EntityInfo"))).Required("total", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::ComponentTypeNotFound, ErrorCode::EntityNotFound })
			.Example("Every enemy", Json{ { "name", "Enemy*" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const ComponentInfo* component = nullptr;
			if (params.contains("component"))
			{
				Expected<const ComponentInfo*> info = ValueJson::FindComponentType(context.GetString("component"), true);
				if (!info)
					return info.GetError();
				component = *info;
			}
			Entity under;
			if (params.contains("under"))
			{
				Expected<Entity> resolved = context.ResolveEntity(params["under"]);
				if (!resolved)
					return resolved.GetError();
				under = *resolved;
			}
			Scene& scene = context.GetScene();
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			Json found = Json::array();
			size_t total = 0;
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				const EntityInfoComponent& info = entity.GetComponent<EntityInfoComponent>();
				if (params.contains("name") && !MatchesWildcard(context.GetString("name"), info.Name))
					continue;
				if (params.contains("tag") && info.Tag != context.GetString("tag"))
					continue;
				if (params.contains("layer") && info.Layer != static_cast<uint32_t>(context.GetInteger("layer")))
					continue;
				if (component && !component->Has(scene.GetRegistry(), entity.GetHandle()))
					continue;
				if (context.GetBool("activeOnly") && !entity.IsActiveInHierarchy())
					continue;
				if (under.IsValid() && !scene.IsDescendantOf(entity, under))
					continue;
				total++;
				if (found.size() < limit)
					found.push_back(CommandContext::EntityInfo(entity));
			}
			return Json{ { "entities", std::move(found) }, { "total", total } };
		});

		CommandBuilder(registry, "entity.setTransform", "Set transform")
			.Summary("Sets an entity's position, rotation and/or scale, in local (default) or world space.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Property("position", Schema::Ref("Vec3"))
					.Property("rotation", Schema::Ref("Euler"))
					.Property("scale", Schema::Ref("Vec3"))
					.Property("space", Schema::Enum({ "local", "world" }).Default("local")))
			.Result(TransformResult())
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::InvalidValue })
			.Example("Move up and turn", Json::parse(R"({"entity":"Player","position":[0,2,0],"rotation":[0,90,0]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			context.Touch(*entity);
			if (context.GetString("space") == "local")
			{
				if (std::optional<CommandError> applied = ApplyLocalTransform(*entity, params))
					return *applied;
			}
			else
			{
				Scene& scene = context.GetScene();
				glm::vec3 position(0.0f);
				glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
				glm::vec3 scale(1.0f);
				if (!Math::DecomposeTransform(scene.GetWorldTransform(*entity), position, rotation, scale))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' has a degenerate world transform", entity->GetName()));
				if (params.contains("position"))
				{
					Expected<glm::vec3> value = ReadVector(params["position"], "position");
					if (!value)
						return value.GetError();
					position = *value;
				}
				if (params.contains("rotation"))
				{
					Expected<glm::quat> value = ReadRotation(params["rotation"], "rotation");
					if (!value)
						return value.GetError();
					rotation = *value;
				}
				if (params.contains("scale"))
				{
					Expected<glm::vec3> value = ReadVector(params["scale"], "scale");
					if (!value)
						return value.GetError();
					scale = *value;
				}
				if (Result<void> set = scene.SetWorldTransform(*entity, Math::ComposeTransform(position, rotation, scale)); set.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}': {}", entity->GetName(), set.GetError()));
			}
			NotifyTransformChanged(*entity);
			return context.Finish(TransformsJson(*entity));
		});

		CommandBuilder(registry, "entity.lookAt", "Look at")
			.Summary("Rotates an entity so its forward (-Z) points at another entity or a world point.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Property("target", Schema::Ref("EntityRef"))
					.Property("point", Schema::Ref("Vec3"))
					.Property("up", Schema::Ref("Vec3").Default(Json::array({ 0, 1, 0 }))))
			.Result(TransformResult())
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (params.contains("target") == params.contains("point"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass exactly one of target and point");
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Scene& scene = context.GetScene();
			glm::vec3 point(0.0f);
			if (params.contains("target"))
			{
				Expected<Entity> target = context.ResolveEntity(params["target"]);
				if (!target)
					return target.GetError();
				point = glm::vec3(scene.GetWorldTransform(*target)[3]);
			}
			else
			{
				Expected<glm::vec3> value = ReadVector(params["point"], "point");
				if (!value)
					return value.GetError();
				point = *value;
			}
			Expected<glm::vec3> up = ReadVector(context.Param("up"), "up");
			if (!up)
				return up.GetError();

			glm::vec3 position(0.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 scale(1.0f);
			if (!Math::DecomposeTransform(scene.GetWorldTransform(*entity), position, rotation, scale))
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' has a degenerate world transform", entity->GetName()));
			const glm::vec3 direction = point - position;
			if (glm::length(direction) < 1e-6f)
				return CommandError::Make(ErrorCode::InvalidValue, "The target is at the entity's position: there is no direction to look in");
			context.Touch(*entity);
			if (Result<void> set = scene.SetWorldTransform(*entity, Math::ComposeTransform(position, Math::LookRotation(glm::normalize(direction), *up), scale)); set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}': {}", entity->GetName(), set.GetError()));
			NotifyTransformChanged(*entity);
			return context.Finish(TransformsJson(*entity));
		});

		CommandBuilder(registry, "entity.copy", "Copy entities")
			.Summary("Returns entities with their descendants as scene YAML, for entity.paste (here or in another scene).")
			.Params(Schema::Object().Required("entities", EntityList()))
			.Result(Schema::Object().Required("yaml", Schema::String()).Required("count", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Scene clipboard("Clipboard");
			for (const Entity& entity : SelectionRoots(*entities))
				clipboard.CopyEntityFrom(context.GetScene(), entity);
			return Json{ { "yaml", SceneSerializer::Serialize(clipboard) }, { "count", clipboard.GetEntityCount() } };
		});

		CommandBuilder(registry, "entity.paste", "Paste entities")
			.Summary("Adds the entities of scene YAML (from entity.copy) with new ids; references inside the pasted set are remapped.")
			.Params(Schema::Object()
					.Required("yaml", Schema::String().MinLength(1).MaxLength(8 * 1024 * 1024))
					.Property("parent", Schema::Ref("EntityRef"))
					.Property("position", Schema::Ref("Vec3").Description("Local position of every pasted root.")))
			.Result(EntitiesResult())
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::InvalidFile, ErrorCode::EntityNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Entity parent;
			if (params.contains("parent"))
			{
				Expected<Entity> resolved = context.ResolveEntity(params["parent"]);
				if (!resolved)
					return resolved.GetError();
				parent = *resolved;
			}
			SceneLoadOptions options;
			options.Resolver = &AssetManager::GetActive();
			Result<Ref<Scene>> clipboard = SceneSerializer::Deserialize(context.GetString("yaml"), options);
			if (clipboard.IsError())
				return CommandError::Make(ErrorCode::InvalidFile, fmt::format("The YAML is not a scene: {}", clipboard.GetError()));
			std::vector<Entity> pasted;
			for (UUID root : (*clipboard)->GetRootEntities())
			{
				Entity copy = context.GetScene().CopyEntityFrom(**clipboard, (*clipboard)->GetEntityByUUID(root), parent);
				if (!copy.IsValid())
					continue;
				context.MarkCreatedSubtree(copy);
				if (params.contains("position"))
				{
					Expected<glm::vec3> position = ReadVector(params["position"], "position");
					if (!position)
						return position.GetError();
					copy.GetTransform().Translation = *position;
				}
				pasted.push_back(copy);
			}
			return context.Finish(Json{ { "entities", EntitiesJson(pasted) } });
		});
	}

}
