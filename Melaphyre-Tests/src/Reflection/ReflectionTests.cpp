#include <doctest/doctest.h>

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Networking/NetworkComponents.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/UI/UIComponents.h"

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <cmath>
#include <limits>

using namespace Melaphyre;

namespace {

	class FakeResolver : public IAssetReferenceResolver
	{
	public:
		std::optional<AssetHandle> Resolve(std::string_view reference, AssetType) const override
		{
			if (reference == "Assets/Materials/Red.mat")
				return AssetHandle(4242);
			if (reference == "Builtin/Cube")
				return AssetHandle(1);
			return std::nullopt;
		}
	};

	std::string ToYaml(const Value& value, const ValueWriteContext& context = {})
	{
		YAML::Emitter out;
		WriteValue(out, value, context);
		return out.c_str();
	}

	Result<Value> FromYaml(const std::string& text, const ValueReadContext& context = {})
	{
		return ReadValue(YAML::Load(text), context);
	}

	// A value of the field's type that differs from `current`, to prove Set() really stores data.
	Value DifferentValue(const FieldInfo& field, const Value& current)
	{
		switch (field.Type)
		{
			case ValueType::Bool: return Value::Bool(!current.GetBool());
			case ValueType::Int:
			{
				const int64_t candidate = field.Min ? static_cast<int64_t>(*field.Min) + 1 : current.GetInt() + 1;
				return Value::Int(field.Max && candidate > *field.Max ? static_cast<int64_t>(*field.Min) : candidate);
			}
			case ValueType::Float:
			{
				double candidate = current.GetFloat() + 0.25;
				if (field.Max && candidate > *field.Max)
					candidate = field.Min ? *field.Min : current.GetFloat() - 0.25;
				return Value::Float(candidate);
			}
			case ValueType::String: return Value::String(current.GetString() + " changed");
			case ValueType::Vec2: return Value::Vec2(current.GetVec2() + glm::vec2(0.5f));
			case ValueType::Vec3: return Value::Vec3(current.GetVec3() + glm::vec3(0.5f));
			case ValueType::Vec4: return Value::Vec4(current.GetVec4() + glm::vec4(0.5f));
			case ValueType::Color3: return Value::Color3(glm::vec3(0.25f, 0.5f, 0.75f));
			case ValueType::Color4: return Value::Color4(glm::vec4(0.25f, 0.5f, 0.75f, 0.5f));
			case ValueType::Enum: return Value::Enum((current.GetEnum() + 1) % static_cast<int64_t>(std::max<size_t>(field.EnumNames.size(), 1)));
			case ValueType::Entity: return Value::Entity(UUID(987654321));
			case ValueType::Asset: return Value::Asset(UUID(123456789), field.AssetFilter);
			default: return current;
		}
	}

}

TEST_SUITE("Reflection")
{
	TEST_CASE("Value: constructors, accessors and equality")
	{
		CHECK(Value().IsNone());
		CHECK(Value::Bool(true).GetBool());
		CHECK(Value::Int(-5).GetInt() == -5);
		CHECK(Value::Float(2.5).GetFloat() == 2.5);
		CHECK(Value::String("hi").GetString() == "hi");
		CHECK(Value::Color3({ 1, 0, 0 }).GetVec3() == glm::vec3(1, 0, 0));
		CHECK(Value::Entity(UUID(7)).GetEntity() == UUID(7));
		CHECK(Value::Asset(UUID(9), AssetType::Material).GetAsset().Type == AssetType::Material);
		CHECK(Value::Vec3({ 1, 2, 3 }) == Value::Vec3({ 1, 2, 3 }));
		CHECK(Value::Vec3({ 1, 2, 3 }) != Value::Color3({ 1, 2, 3 }));

		Value map = Value::Map();
		map.Set("a", Value::Int(1));
		map.Set("b", Value::Int(2));
		map.Set("a", Value::Int(3));
		REQUIRE(map.GetMap().size() == 2);
		CHECK(map.GetMap()[0].first == "a");
		CHECK(map.Find("a")->GetInt() == 3);
		CHECK(map.Find("missing") == nullptr);
	}

	TEST_CASE("Value: lenient conversions")
	{
		CHECK(*Value::Int(3).ToFloat() == 3.0);
		CHECK(*Value::Float(4.0).ToInt() == 4);
		CHECK(Value::Float(4.5).ToInt().IsError());
		CHECK(*Value::Color3({ 1, 2, 3 }).ToVec3() == glm::vec3(1, 2, 3));
		CHECK(*Value::Array({ Value::Int(1), Value::Float(2.5), Value::Int(3) }).ToVec3() == glm::vec3(1, 2.5f, 3));
		CHECK(Value::Array({ Value::Int(1) }).ToVec3().IsError());
		CHECK(Value::String("x").ToFloat().IsError());

		const glm::quat fromEuler = *Value::Vec3({ 0, 90, 0 }).ToQuat();
		CHECK(std::abs(std::abs(glm::dot(fromEuler, glm::quat(glm::radians(glm::vec3(0, 90, 0))))) - 1.0f) < 1e-5f);
		const glm::quat fromXyzw = *Value::Array({ Value::Int(0), Value::Int(0), Value::Int(0), Value::Int(2) }).ToQuat();
		CHECK(fromXyzw.w == doctest::Approx(1.0f));
		CHECK(Value::Array({ Value::Int(0), Value::Int(0), Value::Int(0), Value::Int(0) }).ToQuat().IsError());
	}

	TEST_CASE("ValueSerialization: YAML shapes")
	{
		CHECK(ToYaml(Value::Float(0.1f)) == "0.1");
		CHECK(ToYaml(Value::Float(1.0)) == "1");
		CHECK(ToYaml(Value::Bool(true)) == "true");
		CHECK(ToYaml(Value::Vec3({ 1, 0.5f, -2 })) == "[1, 0.5, -2]");
		CHECK(ToYaml(Value::String("123")) == "\"123\"");
		CHECK(ToYaml(Value::String("true")) == "\"true\"");
		CHECK(ToYaml(Value::String("Hello")) == "Hello");
		const std::vector<std::string> names = { "Directional", "Point", "Spot" };
		CHECK(ToYaml(Value::Enum(2), ValueWriteContext{ &names }) == "Spot");
	}

	TEST_CASE("ValueSerialization: YAML reading with expected types")
	{
		ValueReadContext context;
		context.ExpectedType = ValueType::Vec3;
		CHECK(FromYaml("[1, 2, 3]", context)->GetVec3() == glm::vec3(1, 2, 3));
		CHECK(FromYaml("[1, 2]", context).IsError());
		CHECK(FromYaml("abc", context).IsError());

		context.ExpectedType = ValueType::Float;
		CHECK(FromYaml("5", context)->GetFloat() == 5.0);
		CHECK(std::isinf(FromYaml(".inf", context)->GetFloat()));

		const std::vector<std::string> names = { "Perspective", "Orthographic" };
		context.ExpectedType = ValueType::Enum;
		context.EnumNames = &names;
		CHECK(FromYaml("Orthographic", context)->GetEnum() == 1);
		CHECK(FromYaml("1", context)->GetEnum() == 1);
		CHECK(FromYaml("Fisheye", context).IsError());

		std::vector<std::string> warnings;
		FakeResolver resolver;
		ValueReadContext assetContext;
		assetContext.ExpectedType = ValueType::Asset;
		assetContext.AssetFilter = AssetType::Material;
		assetContext.Resolver = &resolver;
		assetContext.Warnings = &warnings;
		CHECK(FromYaml("Assets/Materials/Red.mat", assetContext)->GetAsset().Handle == UUID(4242));
		CHECK(FromYaml("123456", assetContext)->GetAsset().Handle == UUID(123456));
		CHECK(FromYaml("Assets/Missing.mat", assetContext)->GetAsset().Handle == UUID(0));
		CHECK(warnings.size() == 1);
	}

	TEST_CASE("ValueSerialization: floating-point text follows the std::from_chars rules on every platform")
	{
		// fast_float parses it (Apple's libc++ has no floating-point std::from_chars before macOS 26),
		// by the rules std::from_chars has elsewhere: none of these results may depend on the platform.
		ValueReadContext floats;
		floats.ExpectedType = ValueType::Float;
		CHECK(FromYaml("1.5", floats)->GetFloat() == 1.5);
		CHECK(FromYaml("-2.5e-3", floats)->GetFloat() == -2.5e-3);
		CHECK(FromYaml("0.1", floats)->GetFloat() == 0.1); // the nearest double: correctly rounded
		CHECK(FromYaml("4.9406564584124654e-324", floats)->GetFloat() == std::numeric_limits<double>::denorm_min());
		CHECK(std::isinf(FromYaml("inf", floats)->GetFloat()));
		CHECK(std::isnan(FromYaml("nan", floats)->GetFloat()));
		CHECK(FromYaml("1e400", floats).IsError()); // out of range
		CHECK(FromYaml("+1.5", floats).IsError());  // no leading plus
		CHECK(FromYaml("0x1p3", floats).IsError()); // no hexadecimal floats
		CHECK(FromYaml("1.5f", floats).IsError());
		CHECK(FromYaml("1,5", floats).IsError()); // never the user's locale

		// Untyped scalars are floats only when the whole text parses; anything else stays a string, and
		// a string that would read back as a number is quoted when written.
		CHECK(FromYaml("2.25")->GetType() == ValueType::Float);
		CHECK(FromYaml("1e400")->GetType() == ValueType::String);
		CHECK(FromYaml("+1.5")->GetType() == ValueType::String);
		CHECK(ToYaml(Value::String("2.25")) == "\"2.25\"");
		CHECK(ToYaml(Value::String("1e400")) == "1e400");
	}

	TEST_CASE("ValueSerialization: inferred YAML values keep quoted strings as strings")
	{
		Result<Value> map = FromYaml("{ speed: 5, scale: 2.5, name: \"42\", enabled: true, target: [1, 2, 3] }");
		REQUIRE(map.IsOk());
		CHECK(map->Find("speed")->GetType() == ValueType::Int);
		CHECK(map->Find("scale")->GetType() == ValueType::Float);
		CHECK(map->Find("name")->GetType() == ValueType::String);
		CHECK(map->Find("enabled")->GetBool());
		CHECK(*map->Find("target")->ToVec3() == glm::vec3(1, 2, 3));
	}

	TEST_CASE("ValueSerialization: tagged references in untyped YAML accept reference text")
	{
		std::vector<std::string> warnings;
		FakeResolver resolver;
		ValueReadContext context;
		context.Resolver = &resolver;
		context.Warnings = &warnings;
		Result<Value> map = FromYaml("{ material: !asset Assets/Materials/Red.mat, id: !asset 77, missing: !asset Assets/Gone.mat, target: !entity 5 }", context);
		REQUIRE(map.IsOk());
		CHECK(map->Find("material")->GetAsset().Handle == UUID(4242));
		CHECK(map->Find("id")->GetAsset().Handle == UUID(77));
		CHECK(map->Find("missing")->GetAsset().Handle == UUID(0));
		CHECK(map->Find("target")->GetEntity() == UUID(5));
		CHECK(warnings.size() == 1);

		// Without a resolver the text stays a string (the reader of the value reports it).
		Result<Value> unresolved = FromYaml("{ material: !asset Assets/Materials/Red.mat }");
		REQUIRE(unresolved.IsOk());
		CHECK(unresolved->Find("material")->GetType() == ValueType::String);
	}

	TEST_CASE("ValueSerialization: JSON keeps 64-bit IDs exact as strings")
	{
		const UUID id(0xFEDCBA9876543210ull);
		const nlohmann::json json = ValueToJson(Value::Entity(id));
		REQUIRE(json.is_string());
		ValueReadContext context;
		context.ExpectedType = ValueType::Entity;
		CHECK(ValueFromJson(json, context)->GetEntity() == id);
		CHECK(ValueFromJson(nlohmann::json(12345), context)->GetEntity() == UUID(12345));
		CHECK(ValueFromJson(nlohmann::json(-1), context).IsError());

		context.ExpectedType = ValueType::Color4;
		CHECK(ValueFromJson(nlohmann::json::parse("[1, 0, 0, 1]"), context)->GetVec4() == glm::vec4(1, 0, 0, 1));
		CHECK(ValueFromJson(nlohmann::json::parse("[1, \"x\", 0, 1]"), context).IsError());
		CHECK(ValueToJson(Value::Float(std::numeric_limits<double>::quiet_NaN())).is_null());
	}

	TEST_CASE("ComponentRegistry: every component is registered once with consistent metadata")
	{
		const char* expected[] = { "ID", "EntityInfo", "Relationship", "Transform", "WorldTransform", "PrefabInstance", "Camera", "Light",
			"MeshRenderer", "SkinnedMeshRenderer", "LODGroup", "SkyLight", "Fog", "PostProcess", "SpriteRenderer", "Rigidbody", "BoxCollider", "SphereCollider", "CapsuleCollider",
			"MeshCollider", "CharacterController", "FixedJoint", "HingeJoint", "SliderJoint", "DistanceJoint", "PointJoint", "SwingTwistJoint", "NavMeshSurface", "NavMeshAgent", "AudioSource", "AudioListener", "Animator", "ParticleSystem", "Script", "Canvas", "RectTransform", "Image", "RectMask", "Button",
			"Toggle", "Slider", "ScrollRect", "HorizontalLayoutGroup", "VerticalLayoutGroup", "GridLayoutGroup", "LayoutElement", "TextRenderer", "NetworkIdentity", "NetworkTransform" };
		for (const char* name : expected)
		{
			const ComponentInfo* info = ComponentRegistry::Find(name);
			REQUIRE_MESSAGE(info, name);
			CHECK(ComponentRegistry::Find(info->TypeID) == info);
			for (const FieldInfo& field : info->Fields)
			{
				CHECK(field.Getter);
				CHECK(field.Setter);
				CHECK(!field.Name.empty());
				if (field.Type == ValueType::Enum)
					CHECK_MESSAGE(!field.EnumNames.empty(), info->Name << "." << field.Name);
			}
		}
		CHECK(ComponentRegistry::GetAll().size() == std::size(expected));
		CHECK(ComponentRegistry::Find<LightComponent>()->Name == "Light");
		CHECK(ComponentRegistry::Find("NoSuchComponent") == nullptr);
	}

	TEST_CASE("ComponentRegistry: defaults match the documented values")
	{
		const LODGroupComponent lod;
		CHECK(lod.Levels.empty());
		CHECK(lod.Size == 1.0f);
		CHECK(lod.ForceLOD == -1);
		CHECK(lod.LocalReferencePoint == glm::vec3(0.0f));
		CHECK(LODLevel().ScreenRelativeHeight == 0.5f);
		const LightComponent light;
		CHECK(light.Type == LightType::Directional);
		CHECK(light.OuterConeAngle == 35.0f);
		const CameraComponent camera;
		CHECK(camera.FieldOfView == 60.0f);
		CHECK(camera.NearClip == doctest::Approx(0.1f));
		const RigidbodyComponent rigidbody;
		CHECK(rigidbody.Mass == 1.0f);
		CHECK(rigidbody.UseGravity);
		const HingeJointComponent hinge;
		CHECK(hinge.Axis == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(hinge.AutoConfigureConnectedAnchor);
		CHECK(hinge.BreakForce == 0.0f);
		CHECK(hinge.MaxAngle == 90.0f);
		CHECK_FALSE(hinge.EnableCollision);
		const DistanceJointComponent distance;
		CHECK_FALSE(distance.AutoConfigureConnectedAnchor);
		CHECK(distance.MaxDistance == -1.0f);
		const SwingTwistJointComponent swingTwist;
		CHECK(swingTwist.NormalConeAngle == 45.0f);
		CHECK(swingTwist.TwistMinAngle == -45.0f);
		const NavMeshSurfaceComponent surface;
		CHECK(surface.AgentRadius == 0.5f);
		CHECK(surface.IncludeLayers == -1);
		CHECK(surface.UseGeometry == NavMeshGeometry::PhysicsColliders);
		const NavMeshAgentComponent agent;
		CHECK(agent.Speed == 3.5f);
		CHECK(agent.UpdatePosition);
		CHECK(std::isinf(agent.RemainingDistance));
		const PostProcessComponent post;
		CHECK(post.Tonemapper == TonemapperType::ACES);
		CHECK(post.BloomIntensity == doctest::Approx(0.04f));
		const TextRendererComponent text;
		CHECK(text.FontSize == 32.0f);
		CHECK(text.Anchor == TextAnchor::TopLeft);
		CHECK(text.VerticalAlignment == TextVerticalAlignment::Top);
		CHECK(text.Wrap);
		const CanvasComponent canvas;
		CHECK(canvas.ScaleMode == CanvasScaleMode::ScaleWithScreenSize);
		CHECK(canvas.ReferenceResolution == glm::vec2(1920.0f, 1080.0f));
		CHECK(canvas.MatchWidthOrHeight == 0.5f);
		const RectTransformComponent rect;
		CHECK(rect.AnchorMin == glm::vec2(0.5f));
		CHECK(rect.SizeDelta == glm::vec2(100.0f));
		const ImageComponent image;
		CHECK(image.Type == ImageType::Simple);
		CHECK(image.RaycastTarget);
		const SliderComponent slider;
		CHECK(slider.Interactable);
		CHECK(slider.MaxValue == 1.0f);
		CHECK(slider.Navigation == NavigationMode::Automatic);
		CHECK(slider.FadeDuration == doctest::Approx(0.1f));
		const ToggleComponent toggle;
		CHECK(toggle.IsOn);
		const NetworkIdentityComponent identity;
		CHECK(identity.NetworkId == 0);
		CHECK(identity.Owner == 0);
		CHECK(identity.DestroyWithOwner);
		CHECK(identity.ReplicateActive);
		const NetworkTransformComponent networkTransform;
		CHECK(networkTransform.SyncPosition);
		CHECK(networkTransform.SyncRotation);
		CHECK_FALSE(networkTransform.SyncScale);
		CHECK(networkTransform.Interpolate);
		const ScrollRectComponent scroll;
		CHECK(scroll.DecelerationRate == doctest::Approx(0.135f));
		CHECK(ComponentRegistry::Find("Button")->FindField("SelectOnUp")->Type == ValueType::Entity);
		CHECK(ComponentRegistry::Find("Slider")->FindField("Interactable") != nullptr);
		const LayoutElementComponent layout;
		CHECK(layout.PreferredSize == glm::vec2(-1.0f));
		CHECK(ComponentRegistry::Find("Image")->FindField("Sprite")->AssetFilter == AssetType::Sprite);
		CHECK(ComponentRegistry::Find("VerticalLayoutGroup")->FindField("ChildAlignment")->EnumNames.size() == 9);
		const SpriteRendererComponent sprite;
		CHECK(sprite.Color == glm::vec4(1.0f));
		CHECK(sprite.DrawMode == SpriteDrawMode::Simple);
		CHECK(sprite.Size == glm::vec2(1.0f));
		CHECK(sprite.SortingLayer == 0);
		CHECK(ComponentRegistry::Find("SpriteRenderer")->FindField("Sprite")->AssetFilter == AssetType::Sprite);
		const EntityInfoComponent info;
		CHECK(info.Tag == "Untagged");
		const SkinnedMeshRendererComponent skinned;
		CHECK(skinned.CastShadows);
		CHECK(skinned.Bones.empty());
		const AnimatorComponent animator;
		CHECK(animator.Speed == 1.0f);
		CHECK(animator.RootMotion == AnimatorRootMotion::Off);
		CHECK(animator.UpdateMode == AnimatorUpdateMode::Normal);
		const ParticleSystemComponent particles;
		CHECK(particles.Duration == 5.0f);
		CHECK(particles.Looping);
		CHECK(particles.StartLifetime == glm::vec2(5.0f));
		CHECK(particles.StartSpeed == glm::vec2(5.0f));
		CHECK(particles.StartSize == glm::vec2(1.0f));
		CHECK(particles.MaxParticles == 1000);
		CHECK(particles.Seed == 0);
		CHECK(particles.PlayOnAwake);
		CHECK(particles.RateOverTime == 10.0f);
		CHECK(particles.Shape == ParticleShape::Cone);
		CHECK(particles.ShapeAngle == 25.0f);
		CHECK(particles.ShapeArc == 360.0f);
		CHECK(particles.RenderMode == ParticleRenderMode::Billboard);
		CHECK(particles.BlendMode == ParticleBlendMode::Alpha);
		CHECK(particles.SortMode == ParticleSortMode::ByDistance);
		CHECK(particles.Texture == BuiltinAssets::ParticleTexture);
		CHECK(particles.SizeOverLifetime.Evaluate(0.0f) == 1.0f);
		CHECK(particles.SizeOverLifetime.Evaluate(1.0f) == 0.0f);
		CHECK(particles.ColorOverLifetime.Evaluate(1.0f).a == 0.0f);
		const ComponentInfo* particleInfo = ComponentRegistry::Find("ParticleSystem");
		CHECK(particleInfo->FindField("ParticleCount")->HasFlag(FieldFlags::RuntimeOnly));
		CHECK(particleInfo->FindField("StartLifetime")->Presentation == FieldPresentation::RandomRange);
		CHECK(particleInfo->FindField("SizeOverLifetime")->Presentation == FieldPresentation::Curve);
		CHECK(particleInfo->FindField("ColorOverLifetime")->Presentation == FieldPresentation::Gradient);
		CHECK(particleInfo->FindField("NoiseEnabled")->Presentation == FieldPresentation::GroupToggle);
		CHECK(particleInfo->FindField("NoiseStrength")->Group == "Noise");
		CHECK(particleInfo->FindField("Bursts")->ElementFields.size() == 5);

		// Reflection reports the same defaults.
		const ComponentInfo* lightInfo = ComponentRegistry::Find("Light");
		CHECK(lightInfo->FindField("Intensity")->Get(&light).GetFloat() == 1.0);
		CHECK(lightInfo->FindField("Color")->Get(&light).GetType() == ValueType::Color3);
		CHECK(lightInfo->FindField("Type")->Get(&light).GetType() == ValueType::Enum);
	}

	TEST_CASE("ComponentRegistry: every field round-trips through Value, YAML and JSON")
	{
		entt::registry registry;
		const entt::entity entity = registry.create();

		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			void* component = info->Add(registry, entity);
			if (!component)
				continue;

			for (const FieldInfo& field : info->Fields)
			{
				if (!field.IsSerialized())
					continue;
				CAPTURE(info->Name);
				CAPTURE(field.Name);

				const Value original = field.Get(component);
				const Value changed = DifferentValue(field, original);
				REQUIRE(field.Set(component, changed).IsOk());
				const Value stored = field.Get(component);

				YAML::Emitter out;
				WriteValue(out, stored, ValueWriteContext::ForField(field));
				Result<Value> fromYaml = ReadValue(YAML::Load(out.c_str()), ValueReadContext::ForField(field, nullptr, nullptr));
				REQUIRE_MESSAGE(fromYaml.IsOk(), (fromYaml.IsOk() ? "" : fromYaml.GetError()));
				REQUIRE(field.Set(component, *fromYaml).IsOk());
				CHECK(field.Get(component) == stored);

				const nlohmann::json json = ValueToJson(stored, ValueWriteContext::ForField(field));
				Result<Value> fromJson = ValueFromJson(json, ValueReadContext::ForField(field, nullptr, nullptr));
				REQUIRE_MESSAGE(fromJson.IsOk(), (fromJson.IsOk() ? "" : fromJson.GetError()));
				REQUIRE(field.Set(component, *fromJson).IsOk());
				CHECK(field.Get(component) == stored);
			}
		}
	}

	TEST_CASE("FieldInfo: constraints and error reporting")
	{
		LightComponent light;
		const ComponentInfo* info = ComponentRegistry::Find("Light");

		REQUIRE(info->FindField("Intensity")->Set(&light, Value::Float(-5.0)).IsOk());
		CHECK(light.Intensity == 0.0f); // clamped to the range

		REQUIRE(info->FindField("Type")->Set(&light, Value::String("Spot")).IsOk());
		CHECK(light.Type == LightType::Spot);
		Result<void> badEnum = info->FindField("Type")->Set(&light, Value::String("Laser"));
		REQUIRE(badEnum.IsError());
		CHECK(badEnum.GetError().find("Type") != std::string::npos);
		CHECK(info->FindField("Type")->Set(&light, Value::Int(7)).IsError());

		CHECK(info->FindField("Range")->Set(&light, Value::Float(std::numeric_limits<double>::infinity())).IsError());
		CHECK(info->FindField("Color")->Set(&light, Value::String("red")).IsError());

		EntityInfoComponent entityInfo;
		const ComponentInfo* entityInfoInfo = ComponentRegistry::Find("EntityInfo");
		REQUIRE(entityInfoInfo->FindField("Layer")->Set(&entityInfo, Value::Int(99)).IsOk());
		CHECK(entityInfo.Layer == 31u);
	}

	TEST_CASE("ComponentInfo: ToValue and ApplyValue")
	{
		const ComponentInfo* info = ComponentRegistry::Find("BoxCollider");
		BoxColliderComponent box;
		Value map = info->ToValue(&box);
		CHECK(map.Find("Size") != nullptr);
		CHECK(map.Find("IsTrigger") != nullptr);

		Value patch = Value::Map();
		patch.Set("Size", Value::Array({ Value::Int(2), Value::Int(3), Value::Int(4) }));
		patch.Set("IsTrigger", Value::Bool(true));
		REQUIRE(info->ApplyValue(&box, patch).IsOk());
		CHECK(box.Size == glm::vec3(2, 3, 4));
		CHECK(box.IsTrigger);

		patch.Set("Bogus", Value::Int(1));
		CHECK(info->ApplyValue(&box, patch).IsError());
		std::vector<std::string> warnings;
		CHECK(info->ApplyValue(&box, patch, true, &warnings).IsOk());
		CHECK(warnings.size() == 1);
	}

	TEST_CASE("Transform: rotation is presented as stable Euler degrees")
	{
		TransformComponent transform;
		transform.SetRotationEuler({ 90.0f, 0.0f, 45.0f });
		CHECK(transform.GetRotationEuler() == glm::vec3(90.0f, 0.0f, 45.0f));

		const ComponentInfo* info = ComponentRegistry::Find("Transform");
		const FieldInfo* rotation = info->FindField("Rotation");
		CHECK(rotation->Get(&transform).GetVec3() == glm::vec3(90.0f, 0.0f, 45.0f));

		// Changing the quaternion directly makes the hint stale; the decomposition is used instead.
		transform.Rotation = glm::quat(glm::radians(glm::vec3(0.0f, 30.0f, 0.0f)));
		const glm::vec3 euler = transform.GetRotationEuler();
		CHECK(std::abs(std::abs(glm::dot(glm::quat(glm::radians(euler)), transform.Rotation)) - 1.0f) < 1e-5f);

		REQUIRE(rotation->Set(&transform, Value::Array({ Value::Int(0), Value::Int(0), Value::Int(0), Value::Int(1) })).IsOk());
		CHECK(transform.Rotation.w == doctest::Approx(1.0f));
	}
}
