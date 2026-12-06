#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Animation/AnimationSystem.h"
#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/ModelInstantiator.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/epsilon.hpp>

#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f)
	{
		return glm::all(glm::epsilonEqual(a, b, tolerance));
	}

	float AngleAbout(const glm::quat& rotation, const glm::vec3& axis)
	{
		const glm::quat twist = AnimationMath::Twist(rotation, axis);
		return glm::degrees(2.0f * std::atan2(glm::dot(glm::vec3(twist.x, twist.y, twist.z), axis), twist.w));
	}

	glm::vec4 Q(const glm::quat& rotation)
	{
		return glm::vec4(rotation.x, rotation.y, rotation.z, rotation.w);
	}

	AnimationChannel Linear(std::vector<std::string> path, AnimationProperty property, glm::vec4 from, glm::vec4 to, float duration = 1.0f)
	{
		AnimationChannel channel;
		channel.TargetPath = std::move(path);
		channel.Property = property;
		channel.Interpolation = AnimationInterpolation::Linear;
		channel.Times = { 0.0f, duration };
		channel.Values = { from, to };
		return channel;
	}

	// Memory assets that go away with the test.
	class MemoryAssets
	{
	public:
		~MemoryAssets()
		{
			for (AssetHandle handle : m_Handles)
				AssetManager::RemoveMemoryAsset(handle);
		}

		AssetHandle Add(Ref<Asset> asset)
		{
			const AssetHandle handle = AssetManager::AddMemoryAsset(std::move(asset));
			m_Handles.push_back(handle);
			return handle;
		}
	private:
		std::vector<AssetHandle> m_Handles;
	};

	const glm::quat QuarterZ = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 0, 1));
	const glm::quat QuarterY = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0));

	// Bend: Tip turns 0 -> 90 degrees about Z, Root moves (0, 0, 0) -> (0, 0, 2) in 1 s (Root is the
	// root-motion node). Raise: Tip moves (0, 1, 0) -> (0, 3, 0). Turn: Root turns 0 -> 90 degrees about Y.
	Ref<AnimationClip> MakeBend()
	{
		Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::vector<AnimationChannel>{
															   Linear({ "Rig", "Root", "Tip" }, AnimationProperty::Rotation, glm::vec4(0, 0, 0, 1), Q(QuarterZ)),
															   Linear({ "Rig", "Root" }, AnimationProperty::Translation, glm::vec4(0), glm::vec4(0, 0, 2, 0)) },
			"Bend");
		clip->SetRootMotion({ "Rig", "Root" }, 1, AnimationClip::NoChannel);
		return clip;
	}

	Ref<AnimationClip> MakeRaise()
	{
		return CreateRef<AnimationClip>(std::vector<AnimationChannel>{ Linear({ "Rig", "Root", "Tip" }, AnimationProperty::Translation, glm::vec4(0, 1, 0, 0), glm::vec4(0, 3, 0, 0)) }, "Raise");
	}

	Ref<AnimationClip> MakeTurn()
	{
		Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::vector<AnimationChannel>{ Linear({ "Rig", "Root" }, AnimationProperty::Rotation, glm::vec4(0, 0, 0, 1), Q(QuarterY)) }, "Turn");
		clip->SetRootMotion({ "Rig", "Root" }, AnimationClip::NoChannel, 0);
		return clip;
	}

	// States Bend, Raise and Turn (looping); a Float "Height" > 0.5 crossfades Bend -> Raise in 0.5 s.
	AssetHandle MakeController(MemoryAssets& assets)
	{
		AnimatorControllerData data;
		data.Parameters = { { "Height", AnimatorParameterType::Float, 0.0 }, { "Go", AnimatorParameterType::Trigger, 0.0 } };
		data.States = { { "Bend", assets.Add(MakeBend()), 1.0f, true, "" }, { "Raise", assets.Add(MakeRaise()), 1.0f, true, "" }, { "Turn", assets.Add(MakeTurn()), 1.0f, true, "" } };
		data.DefaultState = "Bend";
		AnimatorTransition raise;
		raise.From = "Bend";
		raise.To = "Raise";
		raise.Duration = 0.5f;
		raise.Conditions = { { "Height", AnimatorConditionMode::Greater, 0.5 } };
		data.Transitions = { raise };
		REQUIRE(data.Normalize(nullptr).IsOk());
		return assets.Add(CreateRef<AnimatorController>(std::move(data), "Test Controller"));
	}

	// Character (Animator) / Rig / Root / Tip (0, 1, 0).
	struct Rig
	{
		Ref<Scene> World = CreateRef<Scene>("Animation");
		Entity Character;
		Entity Root;
		Entity Tip;

		explicit Rig(AssetHandle controller, AnimatorRootMotion rootMotion = AnimatorRootMotion::Off)
		{
			Character = World->CreateEntity("Character");
			Entity rig = World->CreateEntity("Rig", Character);
			Root = World->CreateEntity("Root", rig);
			Tip = World->CreateEntity("Tip", Root);
			Tip.GetTransform().Translation = glm::vec3(0, 1, 0);
			AnimatorComponent& animator = Character.AddComponent<AnimatorComponent>();
			animator.Controller = controller;
			animator.RootMotion = rootMotion;
		}

		void Step(float seconds)
		{
			World->OnUpdateRuntime(Timestep(seconds));
		}

		AnimationSystem& System() const
		{
			AnimationSystem* system = World->GetSystem<AnimationSystem>();
			REQUIRE(system);
			return *system;
		}

		Result<Value> Call(std::string_view method, std::vector<Value> arguments) const
		{
			const MethodInfo* info = ComponentRegistry::Find("Animator")->FindMethod(method);
			REQUIRE(info);
			return info->Invoke(*World, Character.GetHandle(), arguments);
		}
	};

}

TEST_SUITE("Animation")
{
	TEST_CASE("AnimationSystem: an Animator poses its bones, crossfades and returns unanimated bones to rest")
	{
		MemoryAssets assets;
		Rig rig(MakeController(assets));
		rig.World->OnRuntimeStart();
		rig.Step(0.5f);
		CHECK(AngleAbout(rig.Tip.GetTransform().Rotation, glm::vec3(0, 0, 1)) == doctest::Approx(45.0f).epsilon(1e-3));
		CHECK(Near(rig.Root.GetTransform().Translation, glm::vec3(0, 0, 1))); // RootMotion Off: the bone moves
		CHECK(Near(rig.Tip.GetTransform().Translation, glm::vec3(0, 1, 0)));  // not animated by Bend

		REQUIRE(rig.System().SetFloat(rig.Character, "Height", 1.0).IsOk());
		rig.Step(0.0f); // fires Bend -> Raise
		CHECK(*rig.System().IsInTransition(rig.Character));
		rig.Step(0.25f); // halfway: Bend at 0.75 s, Raise at 0.25 s
		CHECK(Near(rig.Tip.GetTransform().Translation, glm::vec3(0, 1.25f, 0)));
		CHECK(AngleAbout(rig.Tip.GetTransform().Rotation, glm::vec3(0, 0, 1)) == doctest::Approx(33.75f).epsilon(1e-3));
		CHECK(Near(rig.Root.GetTransform().Translation, glm::vec3(0, 0, 0.75f)));
		rig.Step(0.25f); // done: only Raise; Bend's properties return to their rest pose
		CHECK_FALSE(*rig.System().IsInTransition(rig.Character));
		CHECK(*rig.System().GetCurrentState(rig.Character) == "Raise");
		CHECK(Near(rig.Tip.GetTransform().Translation, glm::vec3(0, 2, 0)));
		CHECK(AngleAbout(rig.Tip.GetTransform().Rotation, glm::vec3(0, 0, 1)) == doctest::Approx(0.0f).epsilon(1e-3));
		CHECK(Near(rig.Root.GetTransform().Translation, glm::vec3(0)));

		// Speed and the time scale: Animator.Speed 2 doubles the time step.
		rig.Character.GetComponent<AnimatorComponent>().Speed = 2.0f;
		REQUIRE(rig.System().Play(rig.Character, "Raise", 0.0f).IsOk());
		rig.Step(0.125f);
		CHECK(*rig.System().GetNormalizedTime(rig.Character) == doctest::Approx(0.25f));
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: root motion moves the entity, is reported in Manual mode, stays in the bone when Off")
	{
		MemoryAssets assets;
		const AssetHandle controller = MakeController(assets);
		{
			Rig rig(controller, AnimatorRootMotion::Apply);
			rig.Character.GetTransform().SetRotation(QuarterY); // its forward (+Z) is world +X
			rig.World->OnRuntimeStart();
			rig.Step(0.5f);
			CHECK(Near(rig.Character.GetTransform().Translation, glm::vec3(1, 0, 0)));
			CHECK(Near(rig.Root.GetTransform().Translation, glm::vec3(0))); // pinned to the first frame
			// Across a loop: 1.5 s in all is 3 m.
			rig.Step(0.5f);
			rig.Step(0.5f);
			CHECK(Near(rig.Character.GetTransform().Translation, glm::vec3(3, 0, 0), 1e-3f));
			CHECK(Near(rig.System().GetDeltaPosition(rig.Character), glm::vec3(1, 0, 0), 1e-3f));
			rig.World->OnRuntimeStop();
		}
		{
			Rig rig(controller, AnimatorRootMotion::Manual);
			rig.World->OnRuntimeStart();
			rig.Step(0.5f);
			CHECK(Near(rig.Character.GetTransform().Translation, glm::vec3(0)));
			CHECK(Near(rig.Root.GetTransform().Translation, glm::vec3(0)));
			Result<Value> delta = rig.Call("GetDeltaPosition", {});
			REQUIRE(delta.IsOk());
			CHECK(Near(delta->GetVec3(), glm::vec3(0, 0, 1)));
			rig.World->OnRuntimeStop();
		}
		{
			// Rotation: Turn rotates the entity about its up axis and pins the root's yaw.
			Rig rig(controller, AnimatorRootMotion::Apply);
			rig.World->OnRuntimeStart();
			REQUIRE(rig.System().Play(rig.Character, "Turn", 0.0f).IsOk());
			rig.Step(0.5f);
			CHECK(AngleAbout(rig.Character.GetTransform().Rotation, glm::vec3(0, 1, 0)) == doctest::Approx(45.0f).epsilon(1e-3));
			CHECK(AngleAbout(rig.Root.GetTransform().Rotation, glm::vec3(0, 1, 0)) == doctest::Approx(0.0f).epsilon(1e-3));
			Result<Value> rotation = rig.Call("GetDeltaRotation", {});
			REQUIRE(rotation.IsOk());
			CHECK(AngleAbout(rotation->GetQuat(), glm::vec3(0, 1, 0)) == doctest::Approx(45.0f).epsilon(1e-3));
			rig.World->OnRuntimeStop();
		}
		{
			Rig rig(controller, AnimatorRootMotion::Off);
			rig.World->OnRuntimeStart();
			rig.Step(0.5f);
			CHECK(Near(rig.Character.GetTransform().Translation, glm::vec3(0)));
			CHECK(rig.System().GetDeltaPosition(rig.Character) == glm::vec3(0));
			rig.World->OnRuntimeStop();
		}
	}

	TEST_CASE("AnimationSystem: root motion through a CharacterController collides with the world")
	{
		MemoryAssets assets;
		Rig rig(MakeController(assets), AnimatorRootMotion::Apply);
		rig.Character.GetTransform().Translation = glm::vec3(0, 1.05f, 0);
		CharacterControllerComponent& controller = rig.Character.AddComponent<CharacterControllerComponent>();
		controller.Height = 2.0f;
		controller.Radius = 0.4f;
		Entity floor = rig.World->CreateEntity("Floor");
		floor.GetTransform().Translation = glm::vec3(0, -0.5f, 0);
		floor.AddComponent<BoxColliderComponent>().Size = glm::vec3(40, 1, 40);
		// A wall 1.5 m ahead stops the walk.
		Entity wall = rig.World->CreateEntity("Wall");
		wall.GetTransform().Translation = glm::vec3(0, 1, 2.0f);
		wall.AddComponent<BoxColliderComponent>().Size = glm::vec3(4, 2, 1);
		rig.World->OnRuntimeStart();
		REQUIRE(PhysicsScene::Get(*rig.World));
		rig.Step(1.0f / 60.0f); // the bodies exist after the first fixed step
		for (int frame = 0; frame < 30; frame++)
			rig.Step(1.0f / 60.0f);
		const glm::vec3 halfway = rig.Character.GetTransform().Translation;
		CHECK(halfway.z == doctest::Approx(31.0f / 60.0f * 2.0f).epsilon(0.02));
		CHECK(std::abs(halfway.x) < 1e-3f);
		for (int frame = 0; frame < 90; frame++)
			rig.Step(1.0f / 60.0f);
		// The wall's near face is at z = 1.5; the capsule's radius keeps the centre 0.4 m before it.
		CHECK(rig.Character.GetTransform().Translation.z < 1.11f);
		CHECK(rig.Character.GetTransform().Translation.z > 0.9f);
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: methods, bones and attachments through reflection")
	{
		MemoryAssets assets;
		Rig rig(MakeController(assets));
		// Not playing: state methods fail, GetBone works.
		Result<Value> notPlaying = rig.Call("Play", { Value::String("Raise") });
		REQUIRE(notPlaying.IsError());
		CHECK(notPlaying.GetError().find("is not playing") != std::string::npos);
		Result<Value> bone = rig.Call("GetBone", { Value::String("Tip") });
		REQUIRE(bone.IsOk());
		CHECK(bone->GetEntity() == rig.Tip.GetUUID());
		CHECK(rig.Call("GetBone", { Value::String("Nope") })->GetType() == ValueType::None);

		rig.World->OnRuntimeStart();
		CHECK(rig.Call("Play", { Value::String("Raise"), Value::Float(0.5) }).IsOk());
		CHECK(rig.Call("GetCurrentState", {})->GetString() == "Raise");
		CHECK(rig.Call("GetNormalizedTime", {})->GetFloat() == doctest::Approx(0.5));
		CHECK(rig.Call("CrossFade", { Value::String("Bend"), Value::Float(0.2), Value() }).IsOk());
		CHECK(rig.Call("IsInTransition", {})->GetBool());
		CHECK(rig.Call("GetNextState", {})->GetString() == "Bend");
		CHECK(rig.Call("HasState", { Value::String("Turn") })->GetBool());
		CHECK_FALSE(rig.Call("HasState", { Value::String("Fly") })->GetBool());
		CHECK(rig.Call("SetFloat", { Value::String("Height"), Value::Float(0.25) }).IsOk());
		CHECK(rig.Call("GetFloat", { Value::String("Height") })->GetFloat() == doctest::Approx(0.25));
		CHECK(rig.Call("SetTrigger", { Value::String("Go") }).IsOk());
		CHECK(rig.Call("ResetTrigger", { Value::String("Go") }).IsOk());

		Result<Value> unknown = rig.Call("SetFloat", { Value::String("Weight"), Value::Float(1) });
		REQUIRE(unknown.IsError());
		CHECK(unknown.GetError().find("no parameter 'Weight'") != std::string::npos);
		Result<Value> wrongType = rig.Call("SetBool", { Value::String("Height"), Value::Bool(true) });
		REQUIRE(wrongType.IsError());
		CHECK(wrongType.GetError().find("is a Float, not a Bool") != std::string::npos);
		CHECK(rig.Call("SetInteger", { Value::String("Height"), Value::Int(1) }).IsError());
		CHECK(rig.Call("GetInteger", { Value::String("Height") }).IsError());
		CHECK(rig.Call("GetBool", { Value::String("Height") }).IsError());
		CHECK(rig.Call("Play", { Value::Int(3) }).IsError());
		CHECK(rig.Call("CrossFade", { Value::String("Bend") }).IsError()); // Duration missing

		// Attach keeps the local transform as the offset from the bone.
		Entity sword = rig.World->CreateEntity("Sword");
		sword.GetTransform().Translation = glm::vec3(0, 0.2f, 0);
		REQUIRE(rig.Call("Attach", { Value::Entity(sword.GetUUID()), Value::String("Tip") }).IsOk());
		CHECK(sword.GetParent() == rig.Tip);
		CHECK(sword.GetTransform().Translation == glm::vec3(0, 0.2f, 0));
		CHECK(rig.Call("Attach", { Value::Entity(sword.GetUUID()), Value::String("Hand") }).IsError());
		CHECK(rig.Call("Attach", { Value::Entity(rig.Character.GetUUID()), Value::String("Tip") }).IsError()); // a cycle
		// Reparenting rebinds; the animation keeps driving the bones.
		rig.Step(0.1f);
		CHECK(rig.World->IsDescendantOf(sword, rig.Character));
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: a rebind during an interrupted crossfade keeps the pose it blends from")
	{
		MemoryAssets assets;
		Rig rig(MakeController(assets));
		rig.World->OnRuntimeStart();
		rig.Step(0.5f); // Bend at 0.5 s: Tip at 45 degrees
		REQUIRE(rig.System().CrossFade(rig.Character, "Raise", 1.0f, 0.0f).IsOk());
		rig.Step(0.1f); // Tip about 48.6 degrees (Bend at 54, 10 % towards Raise's rest rotation)
		const float before = AngleAbout(rig.Tip.GetTransform().Rotation, glm::vec3(0, 0, 1));
		REQUIRE(rig.System().CrossFade(rig.Character, "Turn", 1.0f, 0.0f).IsOk()); // interrupts: a snapshot
		// Attaching reparents an entity, which rebinds every Animator before the next update.
		Entity sword = rig.World->CreateEntity("Sword");
		REQUIRE(rig.Call("Attach", { Value::Entity(sword.GetUUID()), Value::String("Tip") }).IsOk());
		rig.Step(0.1f);
		// 10 % into Turn (which leaves Tip at rest): the snapshot still dominates.
		CHECK(AngleAbout(rig.Tip.GetTransform().Rotation, glm::vec3(0, 0, 1)) == doctest::Approx(before * 0.9f).epsilon(0.02));
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: clips shorter than a millisecond are poses, without root motion")
	{
		// Two root keys 0.1 ms apart, 1 m of motion: looping would move the character 166 m per frame.
		MemoryAssets assets;
		Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::vector<AnimationChannel>{ Linear({ "Rig", "Root" }, AnimationProperty::Translation, glm::vec4(0), glm::vec4(0, 0, 1, 0), 1e-4f) }, "Blip");
		clip->SetRootMotion({ "Rig", "Root" }, 0, AnimationClip::NoChannel);
		AnimatorControllerData data;
		data.States = { { "Blip", assets.Add(clip), 1.0f, true, "" } };
		REQUIRE(data.Normalize(nullptr).IsOk());
		Rig rig(assets.Add(CreateRef<AnimatorController>(std::move(data), "Blip Controller")), AnimatorRootMotion::Apply);
		rig.World->OnRuntimeStart();
		for (int frame = 0; frame < 10; frame++)
			rig.Step(1.0f / 60.0f);
		CHECK(Near(rig.Character.GetTransform().Translation, glm::vec3(0)));
		CHECK(rig.System().GetDeltaPosition(rig.Character) == glm::vec3(0));
		CHECK(*rig.System().GetNormalizedTime(rig.Character) == doctest::Approx(10.0 / 60.0)); // a 1 s state
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: cached controller checks follow new controllers; only affected Animators rebind")
	{
		MemoryAssets assets;
		const AssetHandle first = MakeController(assets);
		AnimatorControllerData other;
		other.States = { { "Raise", assets.Add(MakeRaise()), 1.0f, true, "" } };
		REQUIRE(other.Normalize(nullptr).IsOk());
		const AssetHandle second = assets.Add(CreateRef<AnimatorController>(std::move(other), "Other"));
		Rig rig(first);
		Entity outsider = rig.World->CreateEntity("Outsider");
		rig.World->OnRuntimeStart();
		rig.Step(0.5f);
		CHECK(*rig.System().GetCurrentState(rig.Character) == "Bend");

		// No asset changed, but the component names another controller: it is picked up.
		rig.Character.GetComponent<AnimatorComponent>().Controller = second;
		rig.Step(0.25f);
		CHECK(*rig.System().GetCurrentState(rig.Character) == "Raise");
		CHECK(Near(rig.Tip.GetTransform().Translation, glm::vec3(0, 1.5f, 0)));

		// A bone moved out of the Animator is no longer animated; moved back, it is again.
		REQUIRE(rig.World->SetParent(rig.Tip, outsider, false).IsOk());
		rig.Step(0.25f);
		const glm::vec3 parked = rig.Tip.GetTransform().Translation;
		rig.Step(0.25f);
		CHECK(rig.Tip.GetTransform().Translation == parked);
		REQUIRE(rig.World->SetParent(rig.Tip, rig.Root, false).IsOk());
		rig.Step(0.25f);
		CHECK(rig.Tip.GetTransform().Translation != parked);
		// Renaming an entity outside every Animator changes nothing.
		const ComponentInfo* info = ComponentRegistry::Find("EntityInfo");
		REQUIRE(info);
		const FieldInfo* name = info->FindField("Name");
		REQUIRE(name);
		REQUIRE(rig.World->SetComponentField(outsider, *info, *name, Value::String("Elsewhere")).IsOk());
		rig.Step(0.25f);
		CHECK(*rig.System().GetCurrentState(rig.Character) == "Raise");
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: missing controllers and clips warn once, destroyed bones are dropped")
	{
		MemoryAssets assets;
		LogCapture log;
		Rig missing(AssetHandle(0x7FFF0000AAAA0000ull));
		missing.World->OnRuntimeStart();
		missing.Step(0.1f);
		missing.Step(0.1f);
		const auto countAnimatorWarnings = [&]() {
			const std::vector<LogEntry> entries = log.GetEntries(LogLevel::Warning);
			return std::count_if(entries.begin(), entries.end(), [](const LogEntry& entry) { return entry.Message.find("Animator on 'Character'") != std::string::npos; });
		};
		CHECK(countAnimatorWarnings() == 1); // once, not every frame
		CHECK(log.Contains(fmt::format("the controller '{}' is missing or failed to load", 0x7FFF0000AAAA0000ull)));
		CHECK(missing.Call("Play", { Value::String("Bend") }).IsError());
		missing.World->OnRuntimeStop();

		AnimatorControllerData data;
		data.States = { { "Empty", AssetHandle(0x7FFF0000BBBB0000ull), 1.0f, true, "" } };
		const AssetHandle controller = assets.Add(CreateRef<AnimatorController>(std::move(data), "Broken Clip"));
		Rig broken(controller);
		broken.World->OnRuntimeStart();
		broken.Step(0.1f);
		CHECK(log.Contains("state 'Empty' plays the clip"));
		CHECK(*broken.System().GetCurrentState(broken.Character) == "Empty");
		broken.World->OnRuntimeStop();

		Rig rig(MakeController(assets));
		rig.World->OnRuntimeStart();
		rig.Step(0.1f);
		rig.World->DestroyEntity(rig.Tip);
		rig.Step(0.1f);
		rig.Step(0.1f);
		CHECK(rig.Root.GetTransform().Translation.z > 0.2f);
		// A controller without states cannot play; no controller at all is not animated.
		rig.Character.GetComponent<AnimatorComponent>().Controller = 0;
		rig.Step(0.1f);
		CHECK(rig.System().GetStateMachine(rig.Character) == nullptr);
		rig.World->OnRuntimeStop();
	}

	TEST_CASE("AnimationSystem: a project's controller file plays the clips of an imported glTF rig")
	{
		TestProject project;
		project.Copy(GetSyntheticGltf("skinned.gltf"), "Assets/Models/Rig.gltf");
		project.WriteText("Assets/Animation/Rig.controller", R"(FileVersion: 1
Parameters:
  - { Name: Fast, Type: Bool, Default: false }
DefaultState: Bend
States:
  - { Name: Bend, Clip: Assets/Models/Rig.gltf#Animation:Bend, Speed: 1, Loop: true }
  - { Name: Late, Clip: Assets/Models/Rig.gltf#Animation2, Speed: 2, Loop: false }
Transitions:
  - { From: Bend, To: Late, Duration: 0, Conditions: [{ Parameter: Fast, Mode: If }] }
)");
		Ref<EditorAssetManager> manager = project.CreateManager();
		AssetManager::SetActive(manager);
		Result<AssetHandle> controllerHandle = manager->ResolveReference("Assets/Animation/Rig.controller");
		Result<AssetHandle> modelHandle = manager->ResolveReference("Assets/Models/Rig.gltf");
		REQUIRE(controllerHandle.IsOk());
		REQUIRE(modelHandle.IsOk());
		CHECK(manager->GetAssetType(*controllerHandle) == AssetType::AnimatorController);
		Ref<AnimatorController> controller = manager->GetAsset<AnimatorController>(*controllerHandle);
		REQUIRE(controller);
		CHECK(controller->GetData().States[0].Clip == *manager->ResolveReference("Assets/Models/Rig.gltf#Animation0"));
		Ref<Model> model = manager->GetAsset<Model>(*modelHandle);
		REQUIRE(model);

		Ref<Scene> scene = CreateRef<Scene>("Project");
		Entity root = ModelInstantiator::Instantiate(*scene, *model);
		root.GetComponent<AnimatorComponent>().Controller = *controllerHandle;
		Entity tip = scene->FindEntityByName("Tip");
		scene->OnRuntimeStart();
		scene->OnUpdateRuntime(Timestep(0.5f));
		CHECK(AngleAbout(tip.GetTransform().Rotation, glm::vec3(0, 0, 1)) == doctest::Approx(45.0f).epsilon(1e-3));
		// The Step-interpolated scale switched to 2 at 0.5 s.
		CHECK(Near(tip.GetTransform().Scale, glm::vec3(2)));

		AnimationSystem* system = scene->GetSystem<AnimationSystem>();
		REQUIRE(system);
		REQUIRE(system->SetBool(root, "Fast", true).IsOk());
		scene->OnUpdateRuntime(Timestep(0.0f));
		CHECK(*system->GetCurrentState(root) == "Late");
		scene->OnUpdateRuntime(Timestep(0.5f)); // speed 2: 1 s into a 1.5 s one-shot
		CHECK(*system->GetNormalizedTime(root) == doctest::Approx(1.0f / 1.5f).epsilon(1e-4));
		scene->OnRuntimeStop();
		AssetManager::SetActive(nullptr);
	}
}
