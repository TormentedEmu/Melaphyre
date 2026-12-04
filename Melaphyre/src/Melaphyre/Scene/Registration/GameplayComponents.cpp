#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"

// Physics, audio, scripting and UI components. Their behaviour is implemented by the respective
// modules, which add component methods (for example Rigidbody.AddForce) when they initialize.

namespace Melaphyre {

	namespace {

		Value GetScripts(const ScriptComponent& component)
		{
			ValueArray scripts;
			scripts.reserve(component.Scripts.size());
			for (const ScriptEntry& entry : component.Scripts)
			{
				Value script = Value::Map();
				script.Set("Script", Value::Asset(entry.Script, AssetType::LuaScript));
				script.Set("Enabled", Value::Bool(entry.Enabled));
				script.Set("Properties", entry.Properties);
				scripts.push_back(std::move(script));
			}
			return Value::Array(std::move(scripts));
		}

		Result<ScriptEntry> ReadScriptEntry(const Value& element, size_t index)
		{
			if (element.GetType() != ValueType::Map)
				return Error("script {}: expected a map with Script, Enabled and Properties", index);

			ScriptEntry entry;
			for (const auto& [key, field] : element.GetMap())
			{
				if (key == "Script")
				{
					Result<UUID> script = Reflection::FieldTraits<UUID>::FromValue(field);
					if (script.IsError())
						return Error("script {}: Script: {}", index, script.GetError());
					entry.Script = *script;
				}
				else if (key == "Enabled")
				{
					Result<bool> enabled = field.ToBool();
					if (enabled.IsError())
						return Error("script {}: Enabled: {}", index, enabled.GetError());
					entry.Enabled = *enabled;
				}
				else if (key == "Properties")
				{
					if (field.GetType() != ValueType::Map)
						return Error("script {}: Properties must be a map", index);
					entry.Properties = field;
				}
				else
					return Error("script {}: unknown key '{}'", index, key);
			}
			return entry;
		}

		Result<void> SetScripts(ScriptComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of scripts");
			std::vector<ScriptEntry> scripts;
			scripts.reserve(value.GetArray().size());
			for (size_t i = 0; i < value.GetArray().size(); i++)
			{
				Result<ScriptEntry> entry = ReadScriptEntry(value.GetArray()[i], i);
				if (entry.IsError())
					return Error(entry.GetError());
				scripts.push_back(std::move(entry).GetValue());
			}
			component.Scripts = std::move(scripts);
			return {};
		}

		template<typename T>
		void AddColliderCommonFields(ComponentBuilder<T>& builder)
		{
			builder.Field("Center", &T::Center).Tooltip("Offset from the entity's origin, in local space");
			builder.Field("IsTrigger", &T::IsTrigger).Tooltip("Reports overlaps instead of colliding");
			builder.Field("Friction", &T::Friction).Range(0.0, 10.0);
			builder.Field("Restitution", &T::Restitution).Range(0.0, 1.0).Tooltip("Bounciness");
		}

	}

	void RegisterPhysicsComponents()
	{
		{
			ComponentBuilder<RigidbodyComponent> builder("Rigidbody", "Physics", "Simulates the entity as a dynamic or kinematic body.");
			builder.Field("Mass", &RigidbodyComponent::Mass).Range(0.0001, 1000000.0).Tooltip("Kilograms");
			builder.Field("LinearDamping", &RigidbodyComponent::LinearDamping).Range(0.0, 100.0);
			builder.Field("AngularDamping", &RigidbodyComponent::AngularDamping).Range(0.0, 100.0);
			builder.Field("UseGravity", &RigidbodyComponent::UseGravity);
			builder.Field("IsKinematic", &RigidbodyComponent::IsKinematic).Tooltip("Moved by its transform, not by forces");
			builder.Field("Interpolate", &RigidbodyComponent::Interpolate).Tooltip("Smooths rendering between physics steps");
			builder.Field("ContinuousCollision", &RigidbodyComponent::ContinuousCollision).Tooltip("Prevents fast bodies from passing through thin colliders");
			builder.Field("FreezePosition", &RigidbodyComponent::FreezePosition).Tooltip("Locks movement along X, Y, Z");
			builder.Field("FreezeRotation", &RigidbodyComponent::FreezeRotation).Tooltip("Locks rotation about X, Y, Z");
			builder.Register();
		}
		{
			ComponentBuilder<BoxColliderComponent> builder("BoxCollider", "Physics", "A box-shaped collider.");
			builder.DisplayName("Box Collider");
			builder.Field("Size", &BoxColliderComponent::Size);
			AddColliderCommonFields(builder);
			builder.Register();
		}
		{
			ComponentBuilder<SphereColliderComponent> builder("SphereCollider", "Physics", "A sphere-shaped collider.");
			builder.DisplayName("Sphere Collider");
			builder.Field("Radius", &SphereColliderComponent::Radius).Range(0.0001, 100000.0);
			AddColliderCommonFields(builder);
			builder.Register();
		}
		{
			ComponentBuilder<CapsuleColliderComponent> builder("CapsuleCollider", "Physics", "A capsule-shaped collider along local Y.");
			builder.DisplayName("Capsule Collider");
			builder.Field("Radius", &CapsuleColliderComponent::Radius).Range(0.0001, 100000.0);
			builder.Field("Height", &CapsuleColliderComponent::Height).Range(0.0001, 100000.0).Tooltip("Total height including the caps");
			AddColliderCommonFields(builder);
			builder.Register();
		}
		{
			ComponentBuilder<MeshColliderComponent> builder("MeshCollider", "Physics", "A collider built from a mesh.");
			builder.DisplayName("Mesh Collider");
			builder.Field("Mesh", &MeshColliderComponent::Mesh).Asset(AssetType::StaticMesh).Tooltip("Empty: use the Mesh Renderer's mesh");
			builder.Field("Convex", &MeshColliderComponent::Convex).Tooltip("Required on dynamic bodies");
			builder.Field("IsTrigger", &MeshColliderComponent::IsTrigger);
			builder.Field("Friction", &MeshColliderComponent::Friction).Range(0.0, 10.0);
			builder.Field("Restitution", &MeshColliderComponent::Restitution).Range(0.0, 1.0);
			builder.Register();
		}
		{
			ComponentBuilder<CharacterControllerComponent> builder("CharacterController", "Physics", "A capsule character moved by scripts that slides along walls and climbs steps.");
			builder.DisplayName("Character Controller");
			builder.Field("Height", &CharacterControllerComponent::Height).Range(0.01, 1000.0);
			builder.Field("Radius", &CharacterControllerComponent::Radius).Range(0.001, 1000.0);
			builder.Field("StepHeight", &CharacterControllerComponent::StepHeight).Range(0.0, 100.0);
			builder.Field("SlopeLimit", &CharacterControllerComponent::SlopeLimit).Range(0.0, 90.0).Tooltip("Steepest walkable slope in degrees");
			builder.Field("Center", &CharacterControllerComponent::Center);
			builder.Register();
		}
	}

	void RegisterAudioComponents()
	{
		{
			ComponentBuilder<AudioSourceComponent> builder("AudioSource", "Audio", "Plays an audio clip, in 3D or 2D.");
			builder.DisplayName("Audio Source");
			builder.Field("Clip", &AudioSourceComponent::Clip).Asset(AssetType::AudioClip);
			builder.Field("Volume", &AudioSourceComponent::Volume).Range(0.0, 10.0);
			builder.Field("Pitch", &AudioSourceComponent::Pitch).Range(0.01, 10.0);
			builder.Field("Loop", &AudioSourceComponent::Loop);
			builder.Field("PlayOnAwake", &AudioSourceComponent::PlayOnAwake);
			builder.Field("Spatial", &AudioSourceComponent::Spatial).Tooltip("3D positional audio; off plays at the listener");
			builder.Field("MinDistance", &AudioSourceComponent::MinDistance).Range(0.0, 100000.0);
			builder.Field("MaxDistance", &AudioSourceComponent::MaxDistance).Range(0.0, 100000.0);
			builder.Field("Rolloff", &AudioSourceComponent::Rolloff).Enum({ "Logarithmic", "Linear" });
			builder.Register();
		}
		{
			ComponentBuilder<AudioListenerComponent> builder("AudioListener", "Audio", "The position the scene is heard from.");
			builder.DisplayName("Audio Listener");
			builder.Field("Volume", &AudioListenerComponent::Volume).Range(0.0, 10.0);
			builder.Register();
		}
	}

	void RegisterScriptingComponents()
	{
		ComponentBuilder<ScriptComponent> builder("Script", "Scripting", "Lua behaviours attached to the entity.");
		builder.Property("Scripts", ValueType::Array, GetScripts, SetScripts);
		builder.Register();
	}

	void RegisterUIComponents()
	{
		ComponentBuilder<TextRendererComponent> builder("TextRenderer", "UI", "Draws text on screen or in the world.");
		builder.DisplayName("Text Renderer");
		builder.Field("Text", &TextRendererComponent::Text);
		builder.Field("Font", &TextRendererComponent::Font).Asset(AssetType::Font).Tooltip("Empty: the built-in Inter font");
		builder.Field("FontSize", &TextRendererComponent::FontSize).Range(1.0, 1000.0);
		builder.Field("Color", &TextRendererComponent::Color).Color();
		builder.Field("Space", &TextRendererComponent::Space).Enum({ "Screen", "World" });
		builder.Field("Anchor", &TextRendererComponent::Anchor).Enum({ "TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight", "BottomLeft", "BottomCenter", "BottomRight" });
		builder.Field("Offset", &TextRendererComponent::Offset).Tooltip("Pixels from the anchor (Screen space)");
		builder.Field("Alignment", &TextRendererComponent::Alignment).Enum({ "Left", "Center", "Right" });
		builder.Register();
	}

}
