#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Asset/LODGroupSetup.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Renderer/LODSelection.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <cmath>

// The LODGroup component (Docs/Design/Instancing.md §5): its levels as an array of records (the screen-relative
// height and the renderer entities) and its methods for scripts, C# and remote control. Registered from
// RegisterAllComponents(); the renderer chooses the levels per view (RenderScene).

namespace Melaphyre {

	namespace {

		Value GetLevels(const LODGroupComponent& component)
		{
			ValueArray levels;
			levels.reserve(component.Levels.size());
			for (const LODLevel& level : component.Levels)
			{
				ValueArray renderers;
				renderers.reserve(level.Renderers.size());
				for (UUID renderer : level.Renderers)
					renderers.push_back(Value::Entity(renderer));
				levels.push_back(Value::Map({ { "ScreenRelativeHeight", Value::Float(level.ScreenRelativeHeight) }, { "Renderers", Value::Array(std::move(renderers)) } }));
			}
			return Value::Array(std::move(levels));
		}

		const Value* FindKey(const Value& record, std::string_view key)
		{
			for (const auto& [name, value] : record.GetMap())
			{
				if (name == key)
					return &value;
			}
			return nullptr;
		}

		Result<void> SetLevels(LODGroupComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of LOD levels");
			const ValueArray& elements = value.GetArray();
			if (elements.size() > LODGroupComponent::MaxLevels)
				return Error("at most {} LOD levels (got {})", LODGroupComponent::MaxLevels, elements.size());
			std::vector<LODLevel> levels;
			levels.reserve(elements.size());
			for (size_t i = 0; i < elements.size(); i++)
			{
				Result<Reflection::RecordReader> record = Reflection::RecordReader::Open(elements[i], { "ScreenRelativeHeight", "Renderers" });
				if (record.IsError())
					return Error("level {}: {}", i, record.GetError());
				const LODLevel defaults;
				Result<float> height = record->ReadFloat("ScreenRelativeHeight", defaults.ScreenRelativeHeight);
				if (height.IsError())
					return Error("level {}: {}", i, height.GetError());
				if (!std::isfinite(*height))
					return Error("level {}: ScreenRelativeHeight must be a finite number from 0 to 1", i);
				LODLevel level;
				level.ScreenRelativeHeight = std::min(std::max(*height, 0.0f), 1.0f);
				if (const Value* renderers = FindKey(elements[i], "Renderers"))
				{
					if (renderers->GetType() != ValueType::Array)
						return Error("level {}: Renderers must be an array of entity references", i);
					for (const Value& element : renderers->GetArray())
					{
						Result<UUID> renderer = Reflection::FieldTraits<UUID>::FromValue(element);
						if (renderer.IsError())
							return Error("level {}: {}", i, renderer.GetError());
						if (static_cast<uint64_t>(*renderer) != 0)
							level.Renderers.push_back(*renderer);
					}
				}
				levels.push_back(std::move(level));
			}
			component.Levels = std::move(levels);
			component.MarkLevelsChanged();
			return {};
		}

		// Lua and C# pass omitted trailing arguments as None.
		Result<Entity> PrepareCall(Scene& scene, entt::entity handle, std::span<const Value> arguments, std::string_view method)
		{
			const bool extra = std::any_of(arguments.begin(), arguments.end(), [](const Value& argument) { return argument.GetType() != ValueType::None; });
			if (extra)
				return Error("LODGroup.{}: takes no arguments", method);
			Entity entity(handle, &scene);
			if (!scene.IsValid(entity) || !entity.HasComponent<LODGroupComponent>())
				return Error("LODGroup.{}: the entity has no LODGroup component", method);
			return entity;
		}

		Result<Value> InvokeGetCurrentLOD(Scene& scene, entt::entity handle, std::span<const Value> arguments)
		{
			Result<Entity> entity = PrepareCall(scene, handle, arguments, "GetCurrentLOD");
			if (entity.IsError())
				return Error(entity.GetError());
			const Entity camera = scene.GetPrimaryCameraEntity();
			if (!camera)
				return Value::Int(-1);
			// The level the game's view shows; its aspect ratio does not matter (heights are vertical).
			const RenderCamera view = RenderCamera::FromComponent(camera.GetComponent<CameraComponent>(), scene.GetWorldTransform(camera), 1.0f);
			const uint32_t level = LODSelection::EffectiveLevel(scene, *entity, view, Renderer::GetRenderSettings());
			return Value::Int(level == LODSelection::Culled ? -1 : static_cast<int64_t>(level));
		}

		Result<Value> InvokeRecalculateBounds(Scene& scene, entt::entity handle, std::span<const Value> arguments)
		{
			Result<Entity> entity = PrepareCall(scene, handle, arguments, "RecalculateBounds");
			if (entity.IsError())
				return Error(entity.GetError());
			return Value::Bool(LODGroupSetup::RecalculateBounds(scene, *entity));
		}

		MethodInfo MakeMethod(std::string name, std::string description, ValueType returnType, std::function<Result<Value>(Scene&, entt::entity, std::span<const Value>)> invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

	}

	void RegisterLODComponents()
	{
		ComponentBuilder<LODGroupComponent> builder("LODGroup", "Rendering", "Shows one level of detail of an object at a time, chosen by its size on screen.");
		builder.DisplayName("LOD Group");
		FieldBuilder levels = builder.Property("Levels", ValueType::Array, GetLevels, SetLevels);
		levels.Tooltip("The most detailed level first: each shows its renderers while the object's height on screen is at least its ScreenRelativeHeight");
		levels.Element("ScreenRelativeHeight", ValueType::Float).Range(0.0, 1.0).Tooltip("The object's height on screen over the view's height below which the next level takes over");
		levels.Element("Renderers", ValueType::Array).Entity().Tooltip("Entities whose MeshRenderer or SkinnedMeshRenderer this level shows, and nested LOD groups (culled while this level is hidden)");
		builder.Field("LocalReferencePoint", &LODGroupComponent::LocalReferencePoint).Tooltip("The object's centre in the entity's space (RecalculateBounds sets it)");
		builder.Field("Size", &LODGroupComponent::Size).Range(0.0001, 1000000.0).Tooltip("The object's largest extent in the entity's space (RecalculateBounds sets it)");
		builder.Field("ForceLOD", &LODGroupComponent::ForceLOD).Range(-1.0, LODGroupComponent::MaxLevels).Tooltip("-1: chosen by size on screen; else always this level (past the last: none)");
		ComponentInfo& info = builder.Register();
		info.Methods.push_back(MakeMethod("GetCurrentLOD", "The level the main camera shows now (-1: none, the group is culled, an enclosing group hides it, or there is no main camera).", ValueType::Int, InvokeGetCurrentLOD));
		info.Methods.push_back(MakeMethod("RecalculateBounds", "Sets Size and LocalReferencePoint from the bounds of every level's meshes; false when no renderer has a mesh.", ValueType::Bool, InvokeRecalculateBounds));
	}

}
