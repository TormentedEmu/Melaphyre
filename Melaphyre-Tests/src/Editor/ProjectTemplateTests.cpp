#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"

#include <string>

// The templates a new project starts from (EditorContext::CreateProject).

using namespace Melaphyre;

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: every project template makes a project that opens and plays")
	{
		CHECK(GetProjectTemplateNames() == std::vector<std::string>{ "Empty", "3DStarter", "3DPlatformer" });
		CHECK_FALSE(ProjectTemplateFromString("2DPlatformer"));
		for (const std::string& name : GetProjectTemplateNames())
		{
			CAPTURE(name);
			Tests::EditorFixture fixture(true, name);
			CHECK(fixture.GetEditor().GetProject()->GetSettings().StartScene.generic_string() == "Assets/Scenes/Main.scene");
			CHECK(fixture.Call("scene.info")["path"] == "Assets/Scenes/Main.scene");
			fixture.Call("log.clear");
			fixture.Call("play.start", Json{ { "paused", true } });
			fixture.Call("play.step", Json{ { "frames", 5 } });
			const Json log = fixture.Call("log.read", Json{ { "levels", Json::array({ "error", "critical" }) } });
			CHECK_MESSAGE(log["entries"].empty(), JsonUtils::Dump(log["entries"]));
			fixture.Call("play.stop");
		}
	}

	TEST_CASE("Editor: the 3D platformer template can be played")
	{
		Tests::EditorFixture fixture(true, "3DPlatformer");
		for (const AssetHandle script : AssetManager::GetActive().GetAllAssets(AssetType::LuaScript))
		{
			const Json checked = fixture.Call("lua.check", Json{ { "script", std::to_string(static_cast<uint64_t>(script)) } });
			INFO(JsonUtils::Dump(checked));
			CHECK(checked["ok"] == true);
			CHECK(checked["warnings"].empty());
		}

		fixture.Call("play.start", Json{ { "paused", true } });
		const auto step = [&fixture](int frames) { fixture.Call("play.step", Json{ { "frames", frames } }); };
		const auto lua = [&fixture](const std::string& code) {
			return fixture.Call("lua.exec", Json{ { "code", "local player = Scene.FindEntityByName('Player')\nlocal character = player:GetScript('PlatformerCharacter')\nlocal game = Scene.FindEntityByName('Game'):GetScript('PlatformerGame')\n" + code } })["returns"];
		};
		const auto player = [&lua] {
			const Json position = lua("local p = player.transform.position return p.x, p.y, p.z");
			return glm::vec3(position[0].get<float>(), position[1].get<float>(), position[2].get<float>());
		};
		step(30);
		const glm::vec3 start = player();
		CHECK(std::abs(start.y) < 0.05f); // on the ground
		CHECK(lua("return game.coinsInLevel")[0] == 10);
		const std::string label = lua("return Scene.FindEntityByName('Coins Label'):GetComponent('TextRenderer').text")[0].get<std::string>();
		CHECK(label == "Coins 0 / 10");

		// Runs away from the camera, over the coin in the way.
		fixture.Call("input.key", Json{ { "key", "W" }, { "action", "press" } });
		step(60);
		fixture.Call("input.key", Json{ { "key", "W" }, { "action", "release" } });
		step(20);
		CHECK(player().z < start.z - 4.0f);
		CHECK(lua("return game.coins")[0] == 1);

		// Jumps, about as high as it says, and lands.
		const float ground = player().y;
		fixture.Call("input.key", Json{ { "key", "Space" }, { "action", "press" } });
		float highest = ground;
		for (int frame = 0; frame < 60; frame++)
		{
			step(1);
			highest = std::max(highest, player().y);
		}
		fixture.Call("input.key", Json{ { "key", "Space" }, { "action", "release" } });
		CHECK(highest - ground == doctest::Approx(1.8f).epsilon(0.1));
		CHECK(std::abs(player().y - ground) < 0.05f);

		// Falling off brings it back: to the start, then to the checkpoint.
		static_cast<void>(lua("character:Teleport(Vec3(20, -20, 0))"));
		step(5);
		CHECK(glm::distance(player(), glm::vec3(0.0f, 0.1f, 2.0f)) < 0.5f);
		static_cast<void>(lua("character:Teleport(Vec3(-3.2, 2.6, -15))"));
		step(20);
		static_cast<void>(lua("character:Teleport(Vec3(20, -20, 0))"));
		step(20);
		CHECK(glm::distance(player(), glm::vec3(-3.2f, 2.5f, -15.0f)) < 0.5f);

		// The moving platform carries whoever stands on it.
		static_cast<void>(lua("local p = Scene.FindEntityByName('Moving Platform').transform.position character:Teleport(p + Vec3(0, 0.3, 0))"));
		step(60);
		CHECK(std::abs(lua("return player.transform.position.x - Scene.FindEntityByName('Moving Platform').transform.position.x")[0].get<float>()) < 0.3f);
		CHECK(player().y > 2.0f);

		// The goal ends the level.
		CHECK(lua("return game.won")[0] == false);
		static_cast<void>(lua("character:Teleport(Vec3(0, 3.1, -31.5))"));
		step(20);
		CHECK(lua("return game.won")[0] == true);
		CHECK(lua("return Scene.FindEntityByName('Message') ~= nil and Scene.FindEntityByName('Message').activeInHierarchy")[0] == true);
		fixture.Call("play.stop");
	}
}
