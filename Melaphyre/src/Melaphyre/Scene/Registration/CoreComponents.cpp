#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"

namespace Melaphyre {

	namespace {

		Value GetChildren(const RelationshipComponent& component)
		{
			ValueArray children;
			children.reserve(component.Children.size());
			for (UUID child : component.Children)
				children.push_back(Value::Entity(child));
			return Value::Array(std::move(children));
		}

		Value GetOverrides(const PrefabInstanceComponent& component)
		{
			ValueArray paths;
			for (const std::string& path : component.Overrides)
				paths.push_back(Value::String(path));
			return Value::Array(std::move(paths));
		}

		Result<void> SetOverrides(PrefabInstanceComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected a list of paths");
			std::vector<std::string> paths;
			for (const Value& element : value.GetArray())
			{
				Result<std::string> path = element.ToString();
				if (path.IsError())
					return Error(path.GetError());
				paths.push_back(std::move(*path));
			}
			component.Overrides = std::move(paths);
			return {};
		}

		Result<void> SetChildren(RelationshipComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of entity IDs");
			std::vector<UUID> children;
			children.reserve(value.GetArray().size());
			for (const Value& element : value.GetArray())
			{
				Result<UUID> child = Reflection::FieldTraits<UUID>::FromValue(element);
				if (child.IsError())
					return Error(child.GetError());
				children.push_back(*child);
			}
			component.Children = std::move(children);
			return {};
		}

		Value GetRotation(const TransformComponent& component)
		{
			return Value::Vec3(component.GetRotationEuler());
		}

		// Accepts Euler degrees ([x, y, z]) or a quaternion (Quat or [x, y, z, w]).
		Result<void> SetRotation(TransformComponent& component, const Value& value)
		{
			const bool isQuaternion = value.GetType() == ValueType::Quat || value.GetType() == ValueType::Vec4 || (value.GetType() == ValueType::Array && value.GetArray().size() == 4);
			if (isQuaternion)
			{
				Result<glm::quat> rotation = value.ToQuat();
				if (rotation.IsError())
					return Error(rotation.GetError());
				component.SetRotation(*rotation);
				return {};
			}

			Result<glm::vec3> euler = value.ToVec3();
			if (euler.IsError())
				return Error("expected Euler angles in degrees [x, y, z]: {}", euler.GetError());
			if (!std::isfinite(euler->x) || !std::isfinite(euler->y) || !std::isfinite(euler->z))
				return Error("the rotation is not finite");
			component.SetRotationEuler(*euler);
			return {};
		}

	}

	void RegisterAllComponents()
	{
		if (ComponentRegistry::Find<IDComponent>())
			return;

		RegisterCoreComponents();
		RegisterRenderingComponents();
		RegisterLODComponents();
		RegisterPhysicsComponents();
		RegisterJointComponents();
		RegisterNavigationComponents();
		RegisterAudioComponents();
		RegisterAnimationComponents();
		RegisterParticleComponents();
		RegisterScriptingComponents();
		RegisterUIComponents();
		RegisterNetworkComponents();
	}

	void RegisterCoreComponents()
	{
		{
			ComponentBuilder<IDComponent> builder("ID", "General", "The entity's persistent identifier.");
			builder.Flags(ComponentFlags::Hidden).Flags(ComponentFlags::Required);
			builder.Field("ID", &IDComponent::ID).Entity().ReadOnly();
			builder.Register();
		}
		{
			ComponentBuilder<EntityInfoComponent> builder("EntityInfo", "General", "Name, tag, layer and active state.");
			builder.DisplayName("Entity").Flags(ComponentFlags::Hidden).Flags(ComponentFlags::Required);
			builder.Field("Name", &EntityInfoComponent::Name);
			builder.Field("Tag", &EntityInfoComponent::Tag);
			builder.Field("Layer", &EntityInfoComponent::Layer).Range(0, 31).Tooltip("Physics and rendering layer (0-31)");
			builder.Field("Active", &EntityInfoComponent::Active).Tooltip("Inactive entities and their children do not update, render or simulate");
			builder.Register();
		}
		{
			ComponentBuilder<RelationshipComponent> builder("Relationship", "General", "Parent and ordered children.");
			builder.Flags(ComponentFlags::Hidden).Flags(ComponentFlags::Required);
			builder.Field("Parent", &RelationshipComponent::Parent).Entity().Hidden().ReadOnly();
			builder.Property("Children", ValueType::Array, GetChildren, SetChildren).Entity().Hidden().ReadOnly();
			builder.Register();
		}
		{
			ComponentBuilder<TransformComponent> builder("Transform", "General", "Position, rotation and scale relative to the parent.");
			builder.Flags(ComponentFlags::Required);
			builder.Field("Translation", &TransformComponent::Translation).DisplayName("Position");
			builder.Property("Rotation", ValueType::Vec3, GetRotation, SetRotation).Tooltip("Euler angles in degrees (X, then Y, then Z about the parent's axes)");
			builder.Field("Scale", &TransformComponent::Scale);
			builder.Register();
		}
		{
			ComponentBuilder<WorldTransformComponent> builder("WorldTransform", "General", "Cached world matrix.");
			builder.Flags(ComponentFlags::Hidden).Flags(ComponentFlags::RuntimeOnly);
			builder.Register();
		}
		{
			ComponentBuilder<PrefabInstanceComponent> builder("PrefabInstance", "General", "Links an entity to the prefab it was instantiated from.");
			builder.Flags(ComponentFlags::Hidden);
			builder.Field("Prefab", &PrefabInstanceComponent::Prefab).Asset(AssetType::Prefab).ReadOnly();
			builder.Field("SourceEntity", &PrefabInstanceComponent::SourceEntity).Entity().ReadOnly();
			builder.Property("Overrides", ValueType::Array, GetOverrides, SetOverrides).ReadOnly();
			builder.Register();
		}
	}

}
