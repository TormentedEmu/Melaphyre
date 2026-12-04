#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scripting/AssetScriptProvider.h"

// Lua behaviours connected to the other modules: physics contacts reach OnCollision*/OnTrigger*
// callbacks, and scripts load through the asset system.

using namespace Melaphyre;

namespace {

	constexpr std::string_view ContactRecorder = R"(
local Recorder = {}
function Recorder:OnCollisionEnter(collision)
	self.entity.tag = "Hit:" .. collision.entity.name
	if collision.normal.y > 0.5 then
		self.entity.name = "PushedUp"
	end
end
function Recorder:OnTriggerEnter(other)
	self.entity.tag = "Trigger:" .. other.name
end
return Recorder
)";

	class ScopedActiveAssetManager
	{
	public:
		explicit ScopedActiveAssetManager(Ref<AssetManagerBase> manager) { AssetManager::SetActive(std::move(manager)); }
		~ScopedActiveAssetManager() { AssetManager::SetActive(nullptr); }

		ScopedActiveAssetManager(const ScopedActiveAssetManager&) = delete;
		ScopedActiveAssetManager& operator=(const ScopedActiveAssetManager&) = delete;
	};

}

TEST_SUITE("Integration")
{
	TEST_CASE("Scripts: physics collisions reach Lua callbacks from each side's point of view")
	{
		Tests::ScriptingFixture fixture;
		const AssetHandle recorder = fixture.AddScript("Recorder", ContactRecorder);
		Scene& scene = fixture.GetScene();

		Entity ground = scene.CreateEntity("Ground");
		ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		ground.AddComponent<BoxColliderComponent>().Size = { 20.0f, 1.0f, 20.0f };

		Entity box = fixture.CreateEntityWithScripts("Box", { recorder });
		box.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
		box.AddComponent<BoxColliderComponent>();
		box.AddComponent<RigidbodyComponent>();

		fixture.Start();
		fixture.Step(120);

		CHECK(box.GetComponent<EntityInfoComponent>().Tag == "Hit:Ground");
		// The ground pushes the box up: the normal points away from the other collider.
		CHECK(box.GetName() == "PushedUp");
	}

	TEST_CASE("Scripts: trigger volumes reach OnTriggerEnter on both sides")
	{
		Tests::ScriptingFixture fixture;
		const AssetHandle recorder = fixture.AddScript("Recorder", ContactRecorder);
		Entity zone = fixture.CreateEntityWithScripts("Zone", { recorder });
		BoxColliderComponent& volume = zone.AddComponent<BoxColliderComponent>();
		volume.Size = { 4.0f, 4.0f, 4.0f };
		volume.IsTrigger = true;

		Entity ball = fixture.CreateEntityWithScripts("Ball", { recorder });
		ball.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
		ball.AddComponent<SphereColliderComponent>();
		ball.AddComponent<RigidbodyComponent>();

		fixture.Start();
		fixture.Step(60);

		CHECK(zone.GetComponent<EntityInfoComponent>().Tag == "Trigger:Ball");
		CHECK(ball.GetComponent<EntityInfoComponent>().Tag == "Trigger:Zone");
	}

	TEST_CASE("Scripts: the asset-backed provider finds, loads and reports changes of scripts")
	{
		Tests::TestProject project;
		project.WriteText("Assets/Scripts/Spin.lua", "local Spin = {}\nreturn Spin\n");
		project.WriteText("Assets/Notes.txt", "not a script");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		ScopedActiveAssetManager active(manager);

		AssetScriptProvider provider;
		const std::optional<AssetHandle> handle = provider.FindScript("Assets/Scripts/Spin.lua");
		REQUIRE(handle.has_value());
		CHECK_FALSE(provider.FindScript("Assets/Scripts/Missing.lua").has_value());

		const std::optional<ScriptSource> source = provider.LoadScript(*handle);
		REQUIRE(source.has_value());
		CHECK(source->Path == "Assets/Scripts/Spin.lua");
		CHECK(source->Source.find("return Spin") != std::string::npos);
		CHECK(provider.GetScriptPaths() == std::vector<std::string>{ "Assets/Scripts/Spin.lua" });

		std::vector<AssetHandle> changed;
		provider.AddChangeListener([&](AssetHandle script) { changed.push_back(script); });
		provider.OnAssetEvent(AssetEvent::Reloaded, *handle);
		CHECK(changed == std::vector<AssetHandle>{ *handle });
	}
}
