#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/SceneAsset.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/PrefabInstance.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <algorithm>
#include <string>
#include <vector>

// Prefab instances (Docs/Design/Prefabs.md): what they have of their own, and how they follow their
// prefab: prefab.apply, re-imports, scenes loaded later, prefabs inside prefabs.

using namespace Melaphyre;

namespace {

	constexpr std::string_view CoinPath = "Assets/Prefabs/Coin.prefab";

	constexpr std::string_view SpinnerScript = "local Spinner = {}\nSpinner.Properties = { speed = 90.0, axis = \"Y\" }\nfunction Spinner:OnUpdate(dt) end\nreturn Spinner\n";

	// A scene with instances of a Coin prefab (a sphere with a child "Glow" that has a light).
	struct CoinFixture : Tests::EditorFixture
	{
		std::string First; // the entity the prefab was made from

		CoinFixture()
		{
			First = CreateEntity(Json::parse(R"({"name":"Coin","preset":"Sphere","position":[1,0,0]})"));
			const std::string glow = CreateEntity(Json{ { "name", "Glow" }, { "parent", First } });
			Call("component.add", Json{ { "entities", Json::array({ glow }) }, { "component", "Light" } });
			Call("prefab.create", Json{ { "entity", First }, { "path", std::string(CoinPath) } });
		}

		std::string Place(const std::string& name, const Json& position)
		{
			return Call("prefab.instantiate", Json{ { "prefab", std::string(CoinPath) }, { "name", name }, { "position", position } })["id"].get<std::string>();
		}

		void Set(const std::string& entity, const std::string& component, const std::string& field, const Json& value)
		{
			Call("component.setField", Json{ { "entities", Json::array({ entity }) }, { "component", component }, { "field", field }, { "value", value } });
		}

		void SetProperty(const std::string& entity, const std::string& property, const Json& value)
		{
			Call("lua.setProperty", Json{ { "entities", Json::array({ entity }) }, { "script", "Assets/Scripts/Spinner.lua" }, { "property", property }, { "value", value } });
		}

		double Radius(const std::string& entity) { return Component(entity, "SphereCollider")["Radius"].get<double>(); }

		Json Info(const std::string& entity) { return Call("prefab.info", Json{ { "entity", entity } }); }

		std::vector<std::string> Overrides(const std::string& entity)
		{
			std::vector<std::string> paths;
			const Json info = Info(entity);
			for (const Json& entry : info["overrides"])
				paths.push_back(entry["path"].get<std::string>());
			std::sort(paths.begin(), paths.end());
			return paths;
		}

		std::string Child(const std::string& entity, size_t index = 0)
		{
			return Call("entity.get", Json{ { "entity", entity } })["children"].at(index)["id"].get<std::string>();
		}

		size_t ChildCount(const std::string& entity) { return Call("entity.get", Json{ { "entity", entity } })["children"].size(); }

		std::string PrefabText(std::string_view path = CoinPath)
		{
			Result<std::string> text = FileSystem::ReadText(GetProjectDirectory() / FileSystem::FromUTF8(path));
			REQUIRE(text.IsOk());
			return *text;
		}

		void Apply(const std::string& entity) { Call("prefab.apply", Json{ { "instance", entity } }); }

		void SaveScene(const std::string& path = "Assets/Scenes/Level.scene") { Call("scene.save", Json{ { "path", path } }); }
		void OpenScene(const std::string& path = "Assets/Scenes/Level.scene") { Call("scene.open", Json{ { "scene", path }, { "unsavedChanges", "discard" } }); }
	};

}

TEST_SUITE("Editor")
{
	TEST_CASE("Prefabs: applying keeps the prefab's entity IDs, name and place")
	{
		CoinFixture fixture;
		const std::string second = fixture.Place("Coin 7", Json::array({ 40, 9, -7 }));
		const std::string sourceRoot = fixture.Info(second)["sourceEntity"].get<std::string>();
		const std::string sourceGlow = fixture.Info(fixture.Child(second))["sourceEntity"].get<std::string>();

		fixture.Set(second, "SphereCollider", "Radius", 0.8);
		fixture.Set(second, "Transform", "Scale", Json::array({ 2, 2, 2 }));
		fixture.Apply(second);

		CHECK(fixture.Info(second)["sourceEntity"] == sourceRoot);
		CHECK(fixture.Info(fixture.Child(second))["sourceEntity"] == sourceGlow);
		CHECK(fixture.Info(fixture.First)["sourceEntity"] == sourceRoot);
		const std::string text = fixture.PrefabText();
		CHECK(text.find("Prefab: Coin\n") != std::string::npos);
		CHECK(text.find("Coin 7") == std::string::npos);
		// A new instance appears where the prefab was made, not where the applied one stands; the size is
		// the prefab's.
		const Json fresh = fixture.Call("prefab.instantiate", Json{ { "prefab", std::string(CoinPath) } });
		CHECK(fresh["name"] == "Coin");
		const Json transform = fixture.Component(fresh["id"].get<std::string>(), "Transform");
		CHECK(transform["Translation"] == Json::array({ 1, 0, 0 }));
		CHECK(transform["Scale"] == Json::array({ 2, 2, 2 }));
	}

	TEST_CASE("Prefabs: applying updates the other instances except for their own values, as one undo step")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		fixture.Set(own, "SphereCollider", "Radius", 0.3);
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "SphereCollider/Radius" });
		CHECK(fixture.Info(own)["modified"] == true);
		CHECK(fixture.Info(plain)["modified"] == false);
		const std::string before = fixture.SerializeScene();
		const std::string prefabBefore = fixture.PrefabText();

		fixture.Set(source, "SphereCollider", "Radius", 0.9);
		fixture.Set(source, "SphereCollider", "IsTrigger", true);
		fixture.Set(fixture.Child(source), "Light", "Intensity", 7);
		const Json result = fixture.Call("prefab.apply", Json{ { "instance", source } });
		CHECK(result["updatedInstances"] == 3); // the first one, Plain and Own

		CHECK(fixture.Radius(plain) == doctest::Approx(0.9));
		CHECK(fixture.Component(plain, "SphereCollider")["IsTrigger"] == true);
		CHECK(fixture.Component(fixture.Child(plain), "Light")["Intensity"] == 7);
		CHECK(fixture.Component(plain, "Transform")["Translation"] == Json::array({ 2, 0, 0 }));
		CHECK(fixture.Call("entity.get", Json{ { "entity", plain } })["name"] == "Plain");
		// Its own radius stays; the rest followed.
		CHECK(fixture.Radius(own) == doctest::Approx(0.3));
		CHECK(fixture.Component(own, "SphereCollider")["IsTrigger"] == true);
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "SphereCollider/Radius" });
		for (const std::string& entity : { fixture.First, plain, source })
			CHECK(fixture.Info(entity)["modified"] == false);

		// One undo step for the apply (and three for the edits): file and instances go back together.
		fixture.Call("editor.undo", Json{ { "steps", 4 } });
		CHECK(fixture.SerializeScene() == before);
		CHECK(fixture.PrefabText() == prefabBefore);
		fixture.GetEditor().Update(0.016f);
		CHECK(fixture.SerializeScene() == before);
		fixture.Call("editor.redo", Json{ { "steps", 4 } });
		CHECK(fixture.Radius(plain) == doctest::Approx(0.9));
		CHECK(fixture.Radius(own) == doctest::Approx(0.3));
	}

	TEST_CASE("Prefabs: undoing an apply keeps an own value the prefab came to share")
	{
		CoinFixture fixture;
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		fixture.Set(own, "SphereCollider", "Radius", 0.9);
		fixture.Set(source, "SphereCollider", "Radius", 0.9);
		fixture.Apply(source);
		CHECK(fixture.Overrides(own).empty());
		fixture.Call("editor.undo");
		fixture.GetEditor().Update(0.016f);
		CHECK(fixture.Radius(own) == doctest::Approx(0.9));
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "SphereCollider/Radius" });
	}

	TEST_CASE("Prefabs: components and entities added to or removed from a prefab reach its instances")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));

		// What "Own" has of its own: an audio source more, no light, a child, and no mesh.
		fixture.Call("component.add", Json{ { "entities", Json::array({ own }) }, { "component", "AudioSource" } });
		fixture.Call("component.remove", Json{ { "entities", Json::array({ own }) }, { "component", "MeshRenderer" } });
		const std::string extra = fixture.CreateEntity(Json{ { "name", "Extra" }, { "parent", own } });
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "+AudioSource", "-MeshRenderer" });
		CHECK(fixture.Info(own)["added"][0]["name"] == "Extra");

		fixture.Call("component.add", Json{ { "entities", Json::array({ source }) }, { "component", "Rigidbody" } });
		fixture.Set(source, "MeshRenderer", "CastShadows", false);
		const std::string trail = fixture.CreateEntity(Json{ { "name", "Trail" }, { "parent", source } });
		fixture.CreateEntity(Json{ { "name", "Tip" }, { "parent", trail } });
		fixture.Apply(source);

		for (const std::string& entity : { plain, own, fixture.First })
		{
			CHECK(fixture.Component(entity, "Rigidbody")["Mass"] == 1);
			const Json info = fixture.Call("entity.find", Json{ { "name", "Tip" } });
			CHECK(info["total"] == 4);
		}
		CHECK(fixture.ChildCount(plain) == 2);
		CHECK(fixture.ChildCount(own) == 3);
		CHECK(fixture.Component(own, "AudioSource").contains("Volume"));
		fixture.Fail("component.get", Json{ { "entity", own }, { "component", "MeshRenderer" } }, ErrorCode::ComponentMissing);
		CHECK(fixture.Info(plain)["modified"] == false);

		// The prefab loses them again: instances lose what is the prefab's, and keep what is theirs.
		fixture.Call("component.remove", Json{ { "entities", Json::array({ source }) }, { "component", "Rigidbody" } });
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ trail, fixture.Child(source, 0) }) } });
		fixture.Apply(source);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Tip" } })["total"] == 0);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Glow" } })["total"] == 0);
		fixture.Fail("component.get", Json{ { "entity", plain }, { "component", "Rigidbody" } }, ErrorCode::ComponentMissing);
		CHECK(fixture.ChildCount(plain) == 0);
		CHECK(fixture.Child(own) == extra);
		CHECK(fixture.Component(own, "AudioSource").contains("Volume"));

		fixture.Call("editor.undo");
		CHECK(fixture.Call("entity.find", Json{ { "name", "Tip" } })["total"] == 3);
		CHECK(fixture.ChildCount(own) == 3);
	}

	TEST_CASE("Prefabs: an entity an instance deleted stays deleted, and one with the instance's own below it stays")
	{
		CoinFixture fixture;
		const std::string bare = fixture.Place("Bare", Json::array({ 2, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		const std::string decorated = fixture.Place("Decorated", Json::array({ 6, 0, 0 }));
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ fixture.Child(bare) }) } });
		CHECK(fixture.Info(bare)["removed"] == Json::array({ "Glow" }));
		fixture.CreateEntity(Json{ { "name", "Ribbon" }, { "parent", fixture.Child(decorated) } });

		fixture.Set(source, "SphereCollider", "Radius", 0.7);
		fixture.Apply(source);
		CHECK(fixture.ChildCount(bare) == 0);
		CHECK(fixture.Radius(bare) == doctest::Approx(0.7));
		fixture.SaveScene();
		fixture.OpenScene();
		CHECK(fixture.ChildCount(bare) == 0);

		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ fixture.Child(source) }) } });
		fixture.Apply(source);
		CHECK(fixture.ChildCount(decorated) == 1);
		CHECK(fixture.ChildCount(fixture.Child(decorated)) == 1);
		CHECK(fixture.ChildCount(fixture.First) == 0);
	}

	TEST_CASE("Prefabs: instances of scenes that were closed follow when they are opened, loaded or played")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		fixture.Set(own, "SphereCollider", "Radius", 0.3);
		fixture.SaveScene();

		fixture.Call("scene.new", Json{ { "unsavedChanges", "discard" } });
		const std::string source = fixture.Place("Source", Json::array({ 0, 0, 0 }));
		fixture.Set(source, "SphereCollider", "Radius", 0.9);
		fixture.Set(source, "SphereCollider", "Friction", 0.2);
		fixture.Apply(source);

		fixture.OpenScene();
		CHECK(fixture.Radius(plain) == doctest::Approx(0.9));
		CHECK(fixture.Radius(own) == doctest::Approx(0.3));
		CHECK(fixture.Component(own, "SphereCollider")["Friction"].get<double>() == doctest::Approx(0.2));
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "SphereCollider/Radius" });
		// Opened, not edited.
		CHECK(fixture.Call("scene.info")["dirty"] == false);

		// The player loads scenes through SceneAsset.
		Ref<SceneAsset> asset = AssetManager::GetAsset<SceneAsset>(*AssetManager::GetActive().ResolveReference("Assets/Scenes/Level.scene", AssetType::Scene));
		REQUIRE(asset);
		Result<Ref<Scene>> loaded = asset->Load(&AssetManager::GetActive());
		REQUIRE(loaded.IsOk());
		CHECK((*loaded)->FindEntityByName("Plain").GetComponent<SphereColliderComponent>().Radius == doctest::Approx(0.9f));
		CHECK((*loaded)->FindEntityByName("Own").GetComponent<SphereColliderComponent>().Radius == doctest::Approx(0.3f));
	}

	TEST_CASE("Prefabs: scenes saved before overrides were recorded keep every value, and record them when saved")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		fixture.Set(own, "SphereCollider", "Radius", 0.3);
		fixture.SaveScene();
		// An old file: no Overrides.
		const std::filesystem::path file = fixture.GetProjectDirectory() / "Assets/Scenes/Level.scene";
		Result<std::string> text = FileSystem::ReadText(file);
		REQUIRE(text.IsOk());
		std::string old;
		bool inList = false;
		for (size_t start = 0; start < text->size();)
		{
			const size_t end = text->find('\n', start);
			const std::string line = text->substr(start, end - start);
			start = end + 1;
			if (line.find("Overrides:") != std::string::npos)
			{
				inList = true;
				continue;
			}
			inList = inList && line.find("        - ") == 0;
			if (!inList)
				old += line + "\n";
		}
		REQUIRE(old.find("Overrides") == std::string::npos);
		REQUIRE(old.size() < text->size());

		fixture.Call("scene.new", Json{ { "unsavedChanges", "discard" } });
		const std::string source = fixture.Place("Source", Json::array({ 0, 0, 0 }));
		fixture.Set(source, "SphereCollider", "Radius", 0.9);
		fixture.Apply(source);
		REQUIRE(FileSystem::WriteTextAtomic(file, old).IsOk());

		fixture.OpenScene();
		CHECK(fixture.Radius(plain) == doctest::Approx(0.5));
		CHECK(fixture.Radius(own) == doctest::Approx(0.3));
		CHECK(fixture.Overrides(plain) == std::vector<std::string>{ "SphereCollider/Radius" });
		// Saved, it has recorded them: from now on only these values are its own.
		fixture.SaveScene();
		fixture.Call("scene.new", Json{ { "unsavedChanges", "discard" } });
		const std::string again = fixture.Place("Again", Json::array({ 0, 0, 0 }));
		fixture.Set(again, "SphereCollider", "Friction", 0.2);
		fixture.Apply(again);
		fixture.OpenScene();
		CHECK(fixture.Radius(plain) == doctest::Approx(0.5));
		CHECK(fixture.Component(plain, "SphereCollider")["Friction"].get<double>() == doctest::Approx(0.2));
	}

	TEST_CASE("Prefabs: an instance's own script property stays while the script's others follow")
	{
		CoinFixture fixture;
		fixture.WriteAsset("Assets/Scripts/Spinner.lua", SpinnerScript);
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ source }) }, { "script", "Assets/Scripts/Spinner.lua" }, { "properties", Json{ { "speed", 45.0 }, { "axis", "X" } } } });
		fixture.Apply(source);
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		fixture.SetProperty(own, "speed", 10.0);
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "Script/Scripts/0/Properties/speed" });

		fixture.SetProperty(source, "speed", 60.0);
		fixture.SetProperty(source, "axis", "Z");
		fixture.Apply(source);
		const Json properties = fixture.Component(own, "Script")["Scripts"][0]["Properties"];
		CHECK(properties["speed"] == 10.0);
		CHECK(properties["axis"] == "Z");
		// Recorded and read back.
		fixture.SaveScene();
		fixture.OpenScene();
		CHECK(fixture.Overrides(own) == std::vector<std::string>{ "Script/Scripts/0/Properties/speed" });
		CHECK(fixture.Overrides(source).empty());
	}

	TEST_CASE("Prefabs: references between a prefab's entities follow as references between the instance's")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		fixture.Call("component.add", Json{ { "entities", Json::array({ source, fixture.Child(source) }) }, { "component", "Rigidbody" } });
		fixture.Call("component.add", Json{ { "entities", Json::array({ source }) }, { "component", "FixedJoint" } });
		fixture.Set(source, "FixedJoint", "ConnectedBody", fixture.Child(source));
		fixture.Apply(source);
		CHECK(fixture.Component(plain, "FixedJoint")["ConnectedBody"] == fixture.Child(plain));
		CHECK(fixture.Info(plain)["modified"] == false);
		// A reference to something else is the instance's own.
		fixture.Set(plain, "FixedJoint", "ConnectedBody", source);
		CHECK(fixture.Overrides(plain) == std::vector<std::string>{ "FixedJoint/ConnectedBody" });
	}

	TEST_CASE("Prefabs: reverting an instance keeps its entities' ids, its name and its place")
	{
		CoinFixture fixture;
		const std::string instance = fixture.Place("Instance", Json::array({ 2, 0, 0 }));
		const std::string glow = fixture.Child(instance);
		fixture.Set(instance, "SphereCollider", "Radius", 0.3);
		fixture.Call("component.add", Json{ { "entities", Json::array({ instance }) }, { "component", "Rigidbody" } });
		fixture.Call("component.remove", Json{ { "entities", Json::array({ instance }) }, { "component", "MeshRenderer" } });
		const std::string extra = fixture.CreateEntity(Json{ { "name", "Extra" }, { "parent", instance } });
		fixture.Call("entity.setParent", Json{ { "entities", Json::array({ glow }) }, { "parent", extra } });
		const std::string before = fixture.SerializeScene();

		const Json reverted = fixture.Call("prefab.revert", Json{ { "instance", instance } });
		CHECK(reverted["id"] == instance);
		CHECK(reverted["name"] == "Instance");
		CHECK(fixture.Radius(instance) == doctest::Approx(0.5));
		CHECK(fixture.Component(instance, "Transform")["Translation"] == Json::array({ 2, 0, 0 }));
		CHECK(fixture.Component(instance, "MeshRenderer").contains("Mesh"));
		fixture.Fail("component.get", Json{ { "entity", instance }, { "component", "Rigidbody" } }, ErrorCode::ComponentMissing);
		CHECK(fixture.ChildCount(instance) == 1);
		CHECK(fixture.Child(instance) == glow);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Extra" } })["total"] == 0);
		CHECK(fixture.Info(instance)["modified"] == false);
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);

		// A deleted entity comes back.
		fixture.Call("editor.redo");
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ glow }) } });
		fixture.Call("prefab.revert", Json{ { "instance", instance } });
		CHECK(fixture.ChildCount(instance) == 1);
		CHECK(fixture.Component(fixture.Child(instance), "Light").contains("Intensity"));
	}

	TEST_CASE("Prefabs: a prefab inside a prefab stays linked to its own")
	{
		CoinFixture fixture;
		const std::string chest = fixture.CreateEntity(Json{ { "name", "Chest" } });
		const std::string inner = fixture.Call("prefab.instantiate", Json{ { "prefab", std::string(CoinPath) }, { "name", "Inner" }, { "parent", chest } })["id"].get<std::string>();
		fixture.Set(inner, "SphereCollider", "Friction", 0.1);
		fixture.Call("prefab.create", Json{ { "entity", chest }, { "path", "Assets/Prefabs/Chest.prefab" } });

		CHECK(fixture.Info(inner)["prefab"]["path"] == std::string(CoinPath));
		CHECK(fixture.Info(chest)["prefab"]["path"] == "Assets/Prefabs/Chest.prefab");
		CHECK(fixture.Info(chest)["modified"] == false);

		// The inner coin of a new chest is a coin too, with the chest's values of its own.
		const std::string second = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Chest.prefab" }, { "name", "Second" } })["id"].get<std::string>();
		const std::string secondInner = fixture.Child(second);
		CHECK(fixture.Info(secondInner)["prefab"]["path"] == std::string(CoinPath));
		CHECK(fixture.Info(secondInner)["root"]["id"] == secondInner);
		CHECK(fixture.Overrides(secondInner) == std::vector<std::string>{ "SphereCollider/Friction" });
		CHECK(fixture.Info(second)["modified"] == false);

		// A change of the coin reaches the coins in chests, and chests made later.
		const std::string coin = fixture.Place("Source", Json::array({ 0, 0, 0 }));
		fixture.Set(coin, "SphereCollider", "Radius", 0.9);
		fixture.Set(coin, "SphereCollider", "Friction", 0.4);
		fixture.Apply(coin);
		const std::string third = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Chest.prefab" } })["id"].get<std::string>();
		for (const std::string& entity : { inner, secondInner, fixture.Child(third) })
		{
			CHECK(fixture.Radius(entity) == doctest::Approx(0.9));
			CHECK(fixture.Component(entity, "SphereCollider")["Friction"].get<double>() == doctest::Approx(0.1));
		}

		// Applying and reverting the chest leaves the link alone.
		fixture.Call("component.add", Json{ { "entities", Json::array({ second }) }, { "component", "Light" } });
		fixture.Apply(second);
		CHECK(fixture.Component(chest, "Light").contains("Intensity"));
		CHECK(fixture.Info(secondInner)["prefab"]["path"] == std::string(CoinPath));
		fixture.Call("prefab.revert", Json{ { "instance", second } });
		CHECK(fixture.ChildCount(second) == 1);
		CHECK(fixture.Info(fixture.Child(second))["prefab"]["path"] == std::string(CoinPath));
		// Unpacking one leaves the other.
		fixture.Call("prefab.unpack", Json{ { "instance", chest } });
		fixture.Fail("prefab.info", Json{ { "entity", chest } }, ErrorCode::NotAllowed);
		CHECK(fixture.Info(inner)["prefab"]["path"] == std::string(CoinPath));
	}

	TEST_CASE("Prefabs: an instance below another of the same prefab is its own")
	{
		CoinFixture fixture;
		const std::string outer = fixture.Place("Outer", Json::array({ 2, 0, 0 }));
		const std::string inner = fixture.Call("prefab.instantiate", Json{ { "prefab", std::string(CoinPath) }, { "name", "Inner" }, { "parent", outer } })["id"].get<std::string>();
		CHECK(fixture.Info(inner)["root"]["id"] == inner);
		CHECK(fixture.Info(outer)["overrides"].empty());
		CHECK(fixture.Info(outer)["added"][0]["id"] == inner);
		fixture.Set(inner, "SphereCollider", "Radius", 0.9);
		fixture.Apply(inner);
		CHECK(fixture.Radius(outer) == doctest::Approx(0.9));
		// A prefab that contains itself would never end: applied, the inner one becomes part of it.
		fixture.Apply(outer);
		const std::string fresh = fixture.Place("Fresh", Json::array({ 0, 0, 0 }));
		CHECK(fixture.ChildCount(fresh) == 2);
		CHECK(fixture.Info(fixture.Child(fresh, 1))["root"]["id"] == fresh);
	}

	TEST_CASE("Prefabs: a prefab file changed outside the editor updates its instances, as an undo step of its own")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string own = fixture.Place("Own", Json::array({ 3, 0, 0 }));
		fixture.Set(own, "SphereCollider", "Radius", 0.3);
		std::string text = fixture.PrefabText();
		const size_t radius = text.find("Radius: 0.5");
		REQUIRE(radius != std::string::npos);
		text.replace(radius, 11, "Radius: 0.8");

		const std::string before = fixture.SerializeScene();
		REQUIRE(FileSystem::WriteTextAtomic(fixture.GetProjectDirectory() / FileSystem::FromUTF8(CoinPath), text).IsOk());
		fixture.Call("asset.reimport", Json{ { "assets", Json::array({ std::string(CoinPath) }) } });
		CHECK(fixture.Radius(plain) == doctest::Approx(0.8));
		CHECK(fixture.Radius(own) == doctest::Approx(0.3));
		CHECK(fixture.Call("editor.undo")["undone"][0] == "Update prefab instances");
		CHECK(fixture.SerializeScene() == before);
		fixture.Call("editor.redo");
		CHECK(fixture.Radius(plain) == doctest::Approx(0.8));

		// The same content again changes nothing, and adds no step.
		const size_t steps = fixture.GetEditor().GetUndo().GetHistory().size();
		fixture.Call("asset.reimport", Json{ { "assets", Json::array({ std::string(CoinPath) }) } });
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == steps);

		// While the game plays the edited scene waits.
		const size_t again = text.find("Radius: 0.8");
		text.replace(again, 11, "Radius: 0.7");
		fixture.Call("play.start", Json{ { "paused", true } });
		REQUIRE(FileSystem::WriteTextAtomic(fixture.GetProjectDirectory() / FileSystem::FromUTF8(CoinPath), text).IsOk());
		REQUIRE(fixture.GetEditor().GetAssetManager()->ReimportAsset(*AssetManager::GetActive().ResolveReference(CoinPath, AssetType::Prefab)).IsOk());
		fixture.Call("play.stop");
		fixture.GetEditor().Update(0.016f);
		CHECK(fixture.Radius(plain) == doctest::Approx(0.7));
	}

	TEST_CASE("Prefabs: instances of a prefab that was replaced or deleted keep what they have")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		fixture.SaveScene();
		// Replaced by another prefab at the same path: new entities, so nothing to follow.
		const std::string other = fixture.CreateEntity(Json::parse(R"({"name":"Crate","preset":"Cube"})"));
		fixture.Call("prefab.create", Json{ { "entity", other }, { "path", std::string(CoinPath) }, { "overwrite", true } });
		CHECK(fixture.Radius(plain) == doctest::Approx(0.5));
		CHECK(fixture.ChildCount(plain) == 1);
		fixture.OpenScene();
		CHECK(fixture.Radius(plain) == doctest::Approx(0.5));
		CHECK(fixture.ChildCount(plain) == 1);
		fixture.SaveScene();
		fixture.OpenScene();
		CHECK(fixture.ChildCount(plain) == 1);
		CHECK(fixture.Info(plain)["modified"] == true);

		fixture.Call("asset.delete", Json{ { "assets", Json::array({ std::string(CoinPath) }) } });
		fixture.SaveScene();
		fixture.OpenScene();
		CHECK(fixture.Radius(plain) == doctest::Approx(0.5));
		CHECK(fixture.Info(plain)["modified"] == true);
		fixture.Fail("prefab.revert", Json{ { "instance", plain } }, ErrorCode::AssetNotFound);
		fixture.Fail("prefab.apply", Json{ { "instance", plain } }, ErrorCode::AssetNotFound);
	}

	TEST_CASE("Prefabs: an instance whose links are stale is paired by name when it is applied or reverted")
	{
		// What applying left behind before it kept the prefab's entity IDs.
		CoinFixture fixture;
		const std::string stale = fixture.Place("Stale", Json::array({ 2, 0, 0 }));
		const std::string glow = fixture.Child(stale);
		const std::string sourceGlow = fixture.Info(glow)["sourceEntity"].get<std::string>();
		const auto breakLinks = [&fixture]() {
			Entity root = fixture.GetEditor().GetEditScene().FindEntityByName("Stale");
			root.GetComponent<PrefabInstanceComponent>().SourceEntity = UUID();
			root.GetChildren().front().GetComponent<PrefabInstanceComponent>().SourceEntity = UUID();
		};
		breakLinks();
		fixture.Set(stale, "SphereCollider", "Radius", 0.9);
		CHECK(fixture.Overrides(stale) == std::vector<std::string>{ "SphereCollider/Radius" });
		fixture.Call("prefab.revert", Json{ { "instance", stale } });
		CHECK(fixture.Radius(stale) == doctest::Approx(0.5));
		CHECK(fixture.Child(stale) == glow);
		CHECK(fixture.Info(glow)["sourceEntity"] == sourceGlow);

		breakLinks();
		fixture.Set(stale, "SphereCollider", "Radius", 0.8);
		fixture.Apply(stale);
		CHECK(fixture.Info(glow)["sourceEntity"] == sourceGlow);
		CHECK(fixture.Radius(fixture.First) == doctest::Approx(0.8));
	}

	TEST_CASE("Prefabs: reverting an instance while the game plays")
	{
		CoinFixture fixture;
		fixture.Place("Instance", Json::array({ 2, 0, 0 }));
		fixture.Call("play.start", Json{ { "paused", true } });
		const std::string id = fixture.Call("entity.find", Json{ { "name", "Instance" } })["entities"][0]["id"].get<std::string>();
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ fixture.Child(id) }) } });
		fixture.Set(id, "SphereCollider", "Radius", 0.9);
		fixture.CreateEntity(Json{ { "name", "Extra" }, { "parent", id } });
		fixture.Call("play.step", Json{ { "frames", 2 } });
		CHECK(fixture.ChildCount(id) == 1);
		fixture.Call("prefab.revert", Json{ { "instance", id } });
		fixture.Call("play.step", Json{ { "frames", 2 } });
		CHECK(fixture.Radius(id) == doctest::Approx(0.5));
		CHECK(fixture.ChildCount(id) == 1);
		CHECK(fixture.Component(fixture.Child(id), "Light").contains("Intensity"));
		fixture.Call("play.stop");
		CHECK(fixture.ChildCount("Instance") == 1);
	}

	TEST_CASE("Prefabs: recorded overrides that make no sense are ignored")
	{
		CoinFixture fixture;
		const std::string plain = fixture.Place("Plain", Json::array({ 2, 0, 0 }));
		const std::string source = fixture.Place("Source", Json::array({ 4, 0, 0 }));
		Entity entity = fixture.GetEditor().GetEditScene().FindEntityByName("Plain");
		entity.GetComponent<PrefabInstanceComponent>().Overrides = { "", "/", "Nope/Field", "SphereCollider/Radius/0/deeper", "MeshRenderer/Materials/9", "-Entity/none", "-Entity/", "+", "Transform" };
		REQUIRE(SceneSerializer::SaveToFile(fixture.GetEditor().GetEditScene(), fixture.GetProjectDirectory() / "Assets/Scenes/Odd.scene").IsOk());
		fixture.Call("project.refresh");
		fixture.Set(source, "SphereCollider", "Radius", 0.9);
		fixture.Apply(source);
		fixture.OpenScene("Assets/Scenes/Odd.scene");
		CHECK(fixture.Radius(plain) == doctest::Approx(0.9));
		CHECK(fixture.ChildCount(plain) == 1);
	}
}
