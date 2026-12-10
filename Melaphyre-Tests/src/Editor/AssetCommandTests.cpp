#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

// asset.*, material.* and prefab.*: files on disk, handles that survive moves and undo, import
// settings, and prefab instances.

using namespace Melaphyre;

namespace {

	constexpr std::string_view Script = "local Spinner = {}\nSpinner.Properties = { speed = 90.0 }\nfunction Spinner:OnUpdate(dt) end\nreturn Spinner\n";

	std::filesystem::path File(Tests::EditorFixture& fixture, std::string_view path)
	{
		return fixture.GetProjectDirectory() / std::filesystem::path(std::string(path));
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: asset.create makes folders, scenes, materials, scripts and prefabs")
	{
		Tests::EditorFixture fixture;
		CHECK(fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Art" } })["type"] == "Folder");
		CHECK(FileSystem::IsDirectory(File(fixture, "Assets/Art")));
		fixture.Fail("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Art" } }, ErrorCode::AlreadyExists);

		const Json scene = fixture.Call("asset.create", Json{ { "type", "Scene" }, { "path", "Assets/Scenes/Menu" } });
		CHECK(scene["path"] == "Assets/Scenes/Menu.scene");
		CHECK(scene["type"] == "Scene");
		CHECK_FALSE(scene["handle"].is_null());

		const Json material = fixture.Call("asset.create", Json::parse(R"({"type":"Material","path":"Assets/Materials/Red","values":{"BaseColor":"#FF0000","Roughness":0.25}})"));
		CHECK(material["path"] == "Assets/Materials/Red.mat");
		CHECK(fixture.Call("material.get", Json{ { "material", "Assets/Materials/Red.mat" } })["values"]["Roughness"] == 0.25);
		fixture.Fail("asset.create", Json::parse(R"({"type":"Material","path":"Assets/Materials/Bad","values":{"Roughnes":1}})"), ErrorCode::FieldNotFound);
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Materials/Bad.mat")));

		const Json script = fixture.Call("asset.create", Json{ { "type", "LuaScript" }, { "path", "Assets/Scripts/Player Controller.lua" } });
		CHECK(script["type"] == "LuaScript");
		const Json checked = fixture.Call("lua.check", Json{ { "script", "Assets/Scripts/Player Controller.lua" } });
		CHECK(checked["ok"] == true);
		CHECK(checked["properties"][0]["name"] == "speed");

		const Json prefab = fixture.Call("asset.create", Json{ { "type", "Prefab" }, { "path", "Assets/Prefabs/Empty" } });
		CHECK(prefab["type"] == "Prefab");
		fixture.Fail("asset.create", Json{ { "type", "Prefab" }, { "path", "Assets/Prefabs/Broken" }, { "content", "not a prefab" } }, ErrorCode::InvalidFile);
		fixture.Fail("asset.create", Json{ { "type", "Scene" }, { "path", "Assets/Scenes/Main.scene" }, { "overwrite", true } }, ErrorCode::NotAllowed);
		fixture.Fail("asset.create", Json{ { "type", "Folder" }, { "path", "../Escape" } }, ErrorCode::PathOutsideProject);
		fixture.Fail("asset.create", Json{ { "type", "Folder" }, { "path", "Library/Cache" } }, ErrorCode::ProtectedPath);
		fixture.Fail("asset.create", Json{ { "type", "Folder" }, { "path", "Art" } }, ErrorCode::PathOutsideAssets);

		// Undo removes what was created (newest first).
		fixture.Call("editor.undo", Json{ { "steps", 5 } });
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Prefabs/Empty.prefab")));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Materials/Red.mat")));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Art")));
		fixture.Fail("asset.info", Json{ { "asset", "Assets/Scenes/Menu.scene" } }, ErrorCode::AssetNotFound);
		fixture.Call("editor.redo", Json{ { "steps", 5 } });
		CHECK(fixture.Call("asset.info", Json{ { "asset", "Assets/Scenes/Menu.scene" } })["handle"] == scene["handle"]);
	}

	TEST_CASE("Editor: project files outside the asset folder are listed, read and deleted; the editor's own are protected")
	{
		Tests::EditorFixture fixture;
		fixture.Call("asset.write", Json{ { "path", "README.md" }, { "content", "# Game\n" } });
		fixture.Call("asset.write", Json{ { "path", "Screenshots/notes.txt" }, { "content", "shot 1" } });
		REQUIRE(FileSystem::CreateDirectories(File(fixture, ".git")).IsOk());
		REQUIRE(FileSystem::WriteText(File(fixture, ".git/config"), "[core]").IsOk());
		const std::string projectFile = std::filesystem::path(fixture.Call("project.info")["projectFile"].get<std::string>()).filename().generic_string();

		// Listing the project folder: its files and folders, never Library/, the project file or hidden folders.
		auto paths = [](const Json& entries) {
			std::vector<std::string> result;
			for (const Json& entry : entries)
				result.push_back(entry.is_object() ? entry["path"].get<std::string>() : entry.get<std::string>());
			return result;
		};
		auto contains = [](const std::vector<std::string>& list, std::string_view value) { return std::find(list.begin(), list.end(), value) != list.end(); };
		const Json root = fixture.Call("asset.list", Json{ { "folder", "." }, { "recursive", false } });
		CHECK(contains(paths(root["assets"]), "README.md"));
		CHECK(root["assets"][0]["type"] == "File");
		CHECK(contains(paths(root["folders"]), "Assets"));
		CHECK(contains(paths(root["folders"]), "Screenshots"));
		CHECK_FALSE(contains(paths(root["folders"]), "Library"));
		CHECK_FALSE(contains(paths(root["folders"]), ".git"));
		CHECK_FALSE(contains(paths(root["assets"]), projectFile));
		const Json everything = fixture.Call("asset.list", Json{ { "folder", "." } });
		CHECK(contains(paths(everything["assets"]), "Screenshots/notes.txt"));
		CHECK(contains(paths(everything["assets"]), "Assets/Scenes/Main.scene"));
		for (const std::string& path : paths(everything["assets"]))
		{
			INFO(path);
			CHECK_FALSE(path.starts_with("Library/"));
			CHECK_FALSE(path.starts_with(".git/"));
		}
		const Json shots = fixture.Call("asset.list", Json{ { "folder", "Screenshots" } });
		REQUIRE(shots["assets"].size() == 1);
		CHECK(shots["assets"][0]["path"] == "Screenshots/notes.txt");

		// Reading and deleting them (undoable) works like for assets.
		CHECK(fixture.Call("asset.read", Json{ { "asset", "Screenshots/notes.txt" } })["content"] == "shot 1");
		CHECK(fixture.Call("asset.delete", Json{ { "assets", Json::array({ "Screenshots" }) } })["deleted"] == Json::array({ "Screenshots" }));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Screenshots")));
		fixture.Call("editor.undo");
		CHECK(FileSystem::ReadText(File(fixture, "Screenshots/notes.txt")).ValueOr(std::string()) == "shot 1");

		// The files the editor manages, with errors that say so.
		CHECK(fixture.Fail("asset.list", Json{ { "folder", "Library" } }, ErrorCode::ProtectedPath).Data["reason"] == "library");
		fixture.Fail("asset.read", Json{ { "asset", "Library/EditorState.yaml" } }, ErrorCode::ProtectedPath);
		CHECK(fixture.Fail("asset.read", Json{ { "asset", projectFile } }, ErrorCode::ProtectedPath).Data["reason"] == "projectFile");
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ projectFile }) } }, ErrorCode::ProtectedPath);
		fixture.Fail("asset.write", Json{ { "path", projectFile }, { "content", "x" } }, ErrorCode::ProtectedPath);
		CHECK(FileSystem::Exists(File(fixture, projectFile)));
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ "." }) } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.list", Json{ { "folder", "../Elsewhere" } }, ErrorCode::PathOutsideProject);
		fixture.Fail("asset.list", Json{ { "folder", "Nowhere" } }, ErrorCode::NotFound);
		// Commands that make assets keep them in the asset folder.
		fixture.Fail("material.create", Json{ { "path", "Screenshots/Red.mat" } }, ErrorCode::PathOutsideAssets);
	}

	TEST_CASE("Editor: asset.write and asset.read handle text, binary and errors")
	{
		Tests::EditorFixture fixture;
		const Json written = fixture.Call("asset.write", Json{ { "path", "Assets/Scripts/Spinner.lua" }, { "content", std::string(Script) } });
		CHECK(written["type"] == "LuaScript");
		CHECK(written["bytes"] == Script.size());
		const Json read = fixture.Call("asset.read", Json{ { "asset", "Assets/Scripts/Spinner.lua" } });
		CHECK(read["content"] == Script);
		CHECK(read["truncated"] == false);
		CHECK(fixture.Call("asset.read", Json{ { "asset", written["handle"] }, { "maxBytes", 5 } })["content"] == "local");

		// Files that are not assets (data, notes) are files all the same.
		CHECK(fixture.Call("asset.write", Json{ { "path", "Assets/Data/levels.json" }, { "content", "{\"levels\":3}" } })["type"] == "File");
		CHECK(fixture.Call("asset.write", Json{ { "path", "README.md" }, { "content", "# Game\n" } })["type"] == "File");
		CHECK(fixture.Call("asset.read", Json{ { "asset", "Assets/Data/levels.json" } })["content"] == "{\"levels\":3}");

		// Binary through base64; reading it as text is refused.
		fixture.Call("asset.write", Json{ { "path", "Assets/Data/blob.bin" }, { "content", Base64::Encode(std::string("\x00\xFF\xFE", 3)) }, { "encoding", "base64" } });
		CHECK(fixture.Call("asset.read", Json{ { "asset", "Assets/Data/blob.bin" }, { "encoding", "base64" } })["content"] == "AP/+");
		fixture.Fail("asset.read", Json{ { "asset", "Assets/Data/blob.bin" } }, ErrorCode::InvalidFile);
		fixture.Fail("asset.write", Json{ { "path", "Assets/x.bin" }, { "content", "!!" }, { "encoding", "base64" } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.write", Json{ { "path", "Assets/Scripts/Spinner.lua.meta" }, { "content", "x" } }, ErrorCode::ReadOnly);
		fixture.Fail("asset.write", Json{ { "path", "Library/x" }, { "content", "x" } }, ErrorCode::ProtectedPath);
		fixture.Fail("asset.write", Json{ { "path", "Assets/Scripts/Spinner.lua" }, { "content", "x" }, { "overwrite", false } }, ErrorCode::AlreadyExists);
		fixture.Fail("asset.write", Json{ { "path", "Assets/Scenes/Main.scene" }, { "content", "x" } }, ErrorCode::NotAllowed);
		fixture.Fail("asset.read", Json{ { "asset", "Builtin/Cube" } }, ErrorCode::ReadOnly);

		// Overwriting is undoable: the old content comes back, the handle stays.
		fixture.Call("asset.write", Json{ { "path", "Assets/Scripts/Spinner.lua" }, { "content", "return {}\n" } });
		fixture.Call("editor.undo");
		CHECK(fixture.Call("asset.read", Json{ { "asset", "Assets/Scripts/Spinner.lua" } })["content"] == Script);
		CHECK(fixture.Call("asset.info", Json{ { "asset", "Assets/Scripts/Spinner.lua" } })["handle"] == written["handle"]);
	}

	TEST_CASE("Editor: rename, move, duplicate and delete keep handles, also through undo")
	{
		Tests::EditorFixture fixture;
		const std::string handle = fixture.Call("asset.write", Json{ { "path", "Assets/Scripts/A.lua" }, { "content", std::string(Script) } })["handle"].get<std::string>();
		fixture.Call("asset.write", Json{ { "path", "Assets/Scripts/Utils/B.lua" }, { "content", "return {}\n" } });

		CHECK(fixture.Call("asset.rename", Json{ { "asset", "Assets/Scripts/A.lua" }, { "name", "Hero" } })["path"] == "Assets/Scripts/Hero.lua");
		CHECK(fixture.Call("asset.info", Json{ { "asset", handle } })["path"] == "Assets/Scripts/Hero.lua");
		fixture.Fail("asset.rename", Json{ { "asset", "Assets/Scripts/Hero.lua" }, { "name", "Hero.txt" } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.rename", Json{ { "asset", "Assets/Scripts/Hero.lua" }, { "name", "a/b" } }, ErrorCode::InvalidValue);

		const Json moved = fixture.Call("asset.move", Json{ { "assets", Json::array({ "Assets/Scripts/Utils" }) }, { "folder", "Assets/Lib" } });
		CHECK(moved["assets"][0]["path"] == "Assets/Lib/Utils");
		CHECK(moved["assets"][0]["type"] == "Folder");
		CHECK(FileSystem::Exists(File(fixture, "Assets/Lib/Utils/B.lua")));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Scripts/Utils")));
		fixture.Fail("asset.move", Json{ { "assets", Json::array({ "Assets/Lib" }) }, { "folder", "Assets/Lib/Utils" } }, ErrorCode::InvalidValue);

		const Json copy = fixture.Call("asset.duplicate", Json{ { "asset", "Assets/Scripts/Hero.lua" } });
		CHECK(copy["path"] == "Assets/Scripts/Hero 1.lua");
		CHECK(copy["handle"] != handle);

		CHECK(fixture.Call("asset.delete", Json{ { "assets", Json::array({ "Assets/Scripts/Hero.lua", "Assets/Lib" }) } })["deleted"].size() == 2);
		fixture.Fail("asset.info", Json{ { "asset", handle } }, ErrorCode::AssetNotFound);
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ "Builtin/Cube" }) } }, ErrorCode::ReadOnly);
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ "Assets/Scenes/Main.scene" }) } }, ErrorCode::NotAllowed);
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ "Assets/Scenes" }) } }, ErrorCode::NotAllowed);

		// Undo the delete: same handle, same contents, the folder tree is back.
		fixture.Call("editor.undo");
		CHECK(fixture.Call("asset.info", Json{ { "asset", handle } })["path"] == "Assets/Scripts/Hero.lua");
		CHECK(FileSystem::Exists(File(fixture, "Assets/Lib/Utils/B.lua")));
		fixture.Call("editor.undo", Json{ { "steps", 3 } }); // duplicate, move, rename
		CHECK(fixture.Call("asset.info", Json{ { "asset", handle } })["path"] == "Assets/Scripts/A.lua");
		CHECK(FileSystem::Exists(File(fixture, "Assets/Scripts/Utils/B.lua")));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Lib")));
		CHECK_FALSE(FileSystem::Exists(File(fixture, "Assets/Scripts/Hero 1.lua")));
		fixture.Call("editor.redo", Json{ { "steps", 4 } });
		fixture.Fail("asset.info", Json{ { "asset", handle } }, ErrorCode::AssetNotFound);
	}

	TEST_CASE("Editor: asset.list, asset.find, asset.info, import settings and asset.import")
	{
		Tests::EditorFixture fixture;
		fixture.WriteAsset("Assets/Scripts/A.lua", Script);
		fixture.WriteAsset("Assets/Scripts/Deep/B.lua", Script);
		const std::filesystem::path box = std::filesystem::path(MP_TESTS_ASSETS_DIR) / "glTF" / "Box";

		Json list = fixture.Call("asset.list", Json{ { "folder", "Assets/Scripts" } });
		CHECK(list["total"] == 2);
		CHECK(list["folders"] == Json::array({ "Assets/Scripts/Deep" }));
		list = fixture.Call("asset.list", Json{ { "folder", "Assets/Scripts" }, { "recursive", false } });
		CHECK(list["total"] == 1);
		CHECK(fixture.Call("asset.list", Json{ { "type", "Scene" } })["total"] == 1);
		CHECK(fixture.Call("asset.list", Json{ { "search", "deep/b" } })["total"] == 1);
		CHECK(fixture.Call("asset.list", Json{ { "limit", 1 } })["truncated"] == true);
		fixture.Fail("asset.list", Json{ { "folder", "Assets/Nope" } }, ErrorCode::NotFound);
		CHECK(fixture.Call("asset.find", Json{ { "name", "?.lua" } })["total"] == 2);
		CHECK(fixture.Call("asset.find", Json{ { "name", "*" }, { "type", "LuaScript" } })["total"] == 2);

		// Importing a glTF folder from outside the project brings its sub-assets.
		const Json imported = fixture.Call("asset.import", Json{ { "source", box.generic_string() }, { "folder", "Assets/Models" } });
		CHECK(imported["assets"].size() >= 2);
		fixture.Fail("asset.import", Json{ { "source", box.generic_string() }, { "folder", "Assets/Models" } }, ErrorCode::AlreadyExists);
		fixture.Fail("asset.import", Json{ { "source", "relative/path" } }, ErrorCode::NotFound);
		const Json model = fixture.Call("asset.info", Json{ { "asset", "Assets/Models/Box/glTF-Binary/Box.glb" } });
		CHECK(model["type"] == "Model");
		CHECK(model["subAssets"].size() >= 2);
		CHECK(fixture.Call("asset.list", Json{ { "folder", "Assets/Models" }, { "includeSubAssets", true }, { "type", "StaticMesh" } })["total"] >= 1);

		const Json settings = fixture.Call("asset.getImportSettings", Json{ { "asset", "Assets/Models/Box/glTF-Binary/Box.glb" } });
		CHECK(settings["importer"] == "glTF");
		REQUIRE(settings["schema"].size() > 0);
		const std::string firstSetting = settings["schema"][0]["name"].get<std::string>();
		CHECK(fixture.Fail("asset.setImportSettings", Json{ { "asset", "Assets/Models/Box/glTF-Binary/Box.glb" }, { "settings", Json{ { "Nonsense", 1 } } } }, ErrorCode::FieldNotFound).Data["field"] == "Nonsense");
		fixture.Fail("asset.getImportSettings", Json{ { "asset", "Assets/Data" } }, ErrorCode::AssetNotFound);
		static_cast<void>(firstSetting);

		CHECK(fixture.Call("asset.reimport", Json{ { "assets", Json::array({ "Assets/Scripts/A.lua" }) } })["reimported"].size() == 1);
		CHECK(fixture.Call("project.refresh")["registered"].get<int>() >= 4);
	}

	TEST_CASE("Editor: materials: get, set, assign; built-in materials are read-only")
	{
		Tests::EditorFixture fixture;
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Floor.mat","values":{"BaseColor":[0.2,0.4,0.6,1],"Tiling":[4,4]}})"));
		Json values = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Floor.mat" } })["values"];
		CHECK(values["Tiling"] == Json::array({ 4, 4 }));
		CHECK(values["AlphaMode"] == "Opaque");
		CHECK(values["BaseColorMap"].is_null());

		values = fixture.Call("material.set", Json::parse(R"({"material":"Assets/Materials/Floor.mat","values":{"Metallic":2,"AlphaMode":"Blend","DoubleSided":true}})"))["values"];
		CHECK(values["Metallic"] == 1); // clamped to [0, 1]
		CHECK(values["AlphaMode"] == "Blend");
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Floor.mat","values":{"AlphaMode":"Glass"}})"), ErrorCode::InvalidValue);
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Floor.mat","values":{"BaseColorMap":"Assets/Materials/Floor.mat"}})"), ErrorCode::TypeMismatch);
		CHECK(fixture.Call("material.get", Json{ { "material", "Builtin/DefaultMaterial" } })["readOnly"] == true);
		fixture.Fail("material.set", Json::parse(R"({"material":"Builtin/DefaultMaterial","values":{"Metallic":1}})"), ErrorCode::ReadOnly);
		fixture.Fail("material.get", Json{ { "material", "Builtin/Cube" } }, ErrorCode::TypeMismatch);

		fixture.Call("editor.undo");
		CHECK(fixture.Call("material.get", Json{ { "material", "Assets/Materials/Floor.mat" } })["values"]["Metallic"] == 0);

		fixture.CreateEntity(Json{ { "name", "Ground" }, { "preset", "Plane" } });
		fixture.CreateEntity(Json{ { "name", "Empty" } });
		CHECK(fixture.Call("material.assign", Json{ { "entities", Json::array({ "Ground" }) }, { "material", "Assets/Materials/Floor.mat" } })["updated"] == 1);
		CHECK(fixture.Component("Ground", "MeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Floor.mat" }));
		fixture.Call("material.assign", Json{ { "entities", Json::array({ "Ground" }) }, { "material", "Builtin/DefaultMaterial" }, { "slot", 2 } });
		CHECK(fixture.Component("Ground", "MeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Floor.mat", nullptr, "Builtin/DefaultMaterial" }));
		fixture.Fail("material.assign", Json{ { "entities", Json::array({ "Empty" }) }, { "material", "Assets/Materials/Floor.mat" } }, ErrorCode::ComponentMissing);

		// Asset fields accept paths and report paths.
		fixture.Call("component.set", Json::parse(R"({"entities":["Ground"],"component":"MeshRenderer","values":{"Mesh":"Builtin/Sphere"}})"));
		CHECK(fixture.Component("Ground", "MeshRenderer")["Mesh"] == "Builtin/Sphere");
		fixture.Fail("component.set", Json::parse(R"({"entities":["Ground"],"component":"MeshRenderer","values":{"Mesh":"Builtin/Sphear"}})"), ErrorCode::AssetNotFound);
		fixture.Fail("component.set", Json::parse(R"({"entities":["Ground"],"component":"MeshRenderer","values":{"Mesh":"Assets/Materials/Floor.mat"}})"), ErrorCode::TypeMismatch);
		CHECK(fixture.Call("asset.dependencies", Json{ { "asset", "Assets/Materials/Floor.mat" } })["entities"][0]["name"] == "Ground");
	}

	TEST_CASE("Editor: prefabs: create, instantiate, info, apply, revert and unpack")
	{
		Tests::EditorFixture fixture;
		const std::string enemy = fixture.CreateEntity(Json::parse(R"({"name":"Enemy","preset":"Cube","components":{"Rigidbody":{"Mass":5}}})"));
		fixture.CreateEntity(Json{ { "name", "Eye" }, { "parent", enemy } });

		const Json created = fixture.Call("prefab.create", Json{ { "entity", enemy }, { "path", "Assets/Prefabs/Enemy" } });
		CHECK(created["prefab"]["path"] == "Assets/Prefabs/Enemy.prefab");
		CHECK(created["instance"]["id"] == enemy);
		Json info = fixture.Call("prefab.info", Json{ { "entity", "Eye" } });
		CHECK(info["root"]["id"] == enemy);
		CHECK(info["modified"] == false);
		fixture.Fail("prefab.create", Json{ { "entity", enemy }, { "path", "Assets/Prefabs/Enemy.prefab" } }, ErrorCode::AlreadyExists);

		const Json instance = fixture.Call("prefab.instantiate", Json::parse(R"({"prefab":"Assets/Prefabs/Enemy.prefab","name":"Enemy 2","position":[5,0,0]})"));
		CHECK(instance["prefab"]["path"] == "Assets/Prefabs/Enemy.prefab");
		const std::string second = instance["id"].get<std::string>();
		CHECK(fixture.Component(second, "Rigidbody")["Mass"] == 5);
		CHECK(fixture.Component(second, "Transform")["Translation"] == Json::array({ 5, 0, 0 }));
		CHECK(fixture.Call("entity.get", Json{ { "entity", second } })["children"].size() == 1);

		// Change the instance, see it as modified, apply it to the prefab.
		fixture.Call("component.set", Json{ { "entities", Json::array({ second }) }, { "component", "Rigidbody" }, { "values", Json{ { "Mass", 9 } } } });
		CHECK(fixture.Call("prefab.info", Json{ { "entity", second } })["modified"] == true);
		fixture.Call("prefab.apply", Json{ { "instance", second } });
		CHECK(fixture.Call("prefab.info", Json{ { "entity", second } })["modified"] == false);
		const Json third = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Enemy.prefab" } });
		CHECK(fixture.Component(third["id"].get<std::string>(), "Rigidbody")["Mass"] == 9);

		// Revert replaces the instance with the prefab's state, keeping its place and name.
		fixture.Call("component.set", Json{ { "entities", Json::array({ second }) }, { "component", "Rigidbody" }, { "values", Json{ { "Mass", 1 } } } });
		const Json reverted = fixture.Call("prefab.revert", Json{ { "instance", second } });
		CHECK(reverted["name"] == "Enemy 2");
		CHECK(fixture.Component(reverted["id"].get<std::string>(), "Rigidbody")["Mass"] == 9);
		CHECK(fixture.Component(reverted["id"].get<std::string>(), "Transform")["Translation"] == Json::array({ 5, 0, 0 }));

		fixture.Call("prefab.unpack", Json{ { "instance", reverted["id"] } });
		fixture.Fail("prefab.info", Json{ { "entity", reverted["id"] } }, ErrorCode::NotAllowed);
		fixture.Fail("prefab.apply", Json{ { "instance", reverted["id"] } }, ErrorCode::NotAllowed);
		fixture.Fail("prefab.instantiate", Json{ { "prefab", "Assets/Scenes/Main.scene" } }, ErrorCode::TypeMismatch);

		// Undo walks it all back: unpack, revert, set, instantiate, apply, set, instantiate.
		fixture.Call("editor.undo", Json{ { "steps", 7 } });
		CHECK(fixture.Call("entity.find", Json{ { "name", "Enemy*" } })["total"] == 1);
		CHECK(fixture.Component(enemy, "Rigidbody")["Mass"] == 5);
	}

	TEST_CASE("Editor: prefab.instantiate puts an instance at a place among its parent's children")
	{
		Tests::EditorFixture fixture;
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" } });
		fixture.Call("prefab.create", Json{ { "entity", crate }, { "path", "Assets/Prefabs/Crate" } });
		const std::string shelf = fixture.CreateEntity(Json{ { "name", "Shelf" } });
		fixture.CreateEntity(Json{ { "name", "A" }, { "parent", shelf } });
		fixture.CreateEntity(Json{ { "name", "B" }, { "parent", shelf } });
		auto childNames = [&fixture, &shelf]() {
			const Scene& scene = fixture.GetEditor().GetEditScene();
			const Entity holder = scene.GetEntityByUUID(UUID(std::stoull(shelf)));
			REQUIRE(holder);
			std::vector<std::string> names;
			for (UUID child : holder.GetComponent<RelationshipComponent>().Children)
				names.push_back(scene.GetEntityByUUID(child).GetName());
			return names;
		};

		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Crate.prefab" }, { "parent", shelf }, { "siblingIndex", 1 }, { "name", "Middle" } });
		CHECK(childNames() == std::vector<std::string>{ "A", "Middle", "B" });
		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Crate.prefab" }, { "parent", shelf }, { "siblingIndex", 0 }, { "name", "First" } });
		CHECK(childNames() == std::vector<std::string>{ "First", "A", "Middle", "B" });
		// Past the end: last.
		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Prefabs/Crate.prefab" }, { "parent", shelf }, { "siblingIndex", 99 }, { "name", "Last" } });
		CHECK(childNames() == std::vector<std::string>{ "First", "A", "Middle", "B", "Last" });
		fixture.Call("editor.undo", Json{ { "steps", 3 } });
		CHECK(childNames() == std::vector<std::string>{ "A", "B" });
	}

	TEST_CASE("Editor: models instantiate into entities with mesh renderers")
	{
		Tests::EditorFixture fixture;
		const std::filesystem::path box = std::filesystem::path(MP_TESTS_ASSETS_DIR) / "glTF" / "Box";
		fixture.Call("asset.import", Json{ { "source", box.generic_string() }, { "folder", "Assets/Models" } });
		const Json root = fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/Box/glTF-Binary/Box.glb" }, { "position", Json::array({ 0, 1, 0 }) } });
		CHECK(root["prefab"]["type"] == "Model");
		CHECK(fixture.Call("entity.find", Json{ { "component", "MeshRenderer" } })["total"].get<int>() >= 1);
		fixture.Call("editor.undo");
		CHECK(fixture.Call("entity.find", Json{ { "component", "MeshRenderer" } })["total"] == 0);
	}

	TEST_CASE("Editor: asset.setImportSettings changes several assets or a folder's at once")
	{
		Tests::EditorFixture fixture;
		const std::filesystem::path images = std::filesystem::path(MP_TESTS_ASSETS_DIR) / "Synthetic" / "Images";
		for (const char* name : { "Assets/Art/A.png", "Assets/Art/Deep/B.png", "Assets/Other/C.png" })
		{
			std::filesystem::create_directories(File(fixture, name).parent_path());
			std::filesystem::copy_file(images / "rgba8.png", File(fixture, name));
		}
		fixture.WriteAsset("Assets/Art/Notes.lua", Script);
		fixture.Call("project.refresh");
		const auto compression = [&](const char* path) { return fixture.Call("asset.getImportSettings", Json{ { "asset", path } })["importSettings"]["Compression"].get<std::string>(); };
		CHECK(compression("Assets/Art/A.png") == "Project");

		// A folder: everything below it that has the settings; scripts have none.
		Json result = fixture.Call("asset.setImportSettings", Json::parse(R"({"folder":"Assets/Art","settings":{"Compression":"High"}})"));
		CHECK(result["updated"] == Json::array({ "Assets/Art/A.png", "Assets/Art/Deep/B.png" }));
		CHECK(result["importSettings"]["Compression"] == "High");
		CHECK(compression("Assets/Art/Deep/B.png") == "High");
		CHECK(compression("Assets/Other/C.png") == "Project");
		fixture.Call("editor.undo"); // all of them, one step
		CHECK(compression("Assets/Art/A.png") == "Project");
		CHECK(compression("Assets/Art/Deep/B.png") == "Project");

		// A list, each asset once.
		result = fixture.Call("asset.setImportSettings", Json::parse(R"({"assets":["Assets/Art/A.png","Assets/Other/C.png","Assets/Art/A.png"],"settings":{"MaxSize":256}})"));
		CHECK(result["updated"] == Json::array({ "Assets/Art/A.png", "Assets/Other/C.png" }));
		// One bad value or asset changes none of them.
		fixture.Fail("asset.setImportSettings", Json::parse(R"({"assets":["Assets/Art/A.png","Assets/Other/C.png"],"settings":{"MaxSize":512,"Filter":"Blurry"}})"), ErrorCode::InvalidValue);
		CHECK(fixture.Call("asset.getImportSettings", Json{ { "asset", "Assets/Art/A.png" } })["importSettings"]["MaxSize"] == 256);
		const CommandError missing = fixture.Fail("asset.setImportSettings", Json::parse(R"({"assets":["Assets/Art/A.png","Assets/Art/Notes.lua"],"settings":{"MaxSize":512}})"), ErrorCode::FieldNotFound);
		CHECK(missing.Data["path"] == "Assets/Art/Notes.lua");
		CHECK(fixture.Call("asset.getImportSettings", Json{ { "asset", "Assets/Art/A.png" } })["importSettings"]["MaxSize"] == 256);

		fixture.Fail("asset.setImportSettings", Json::parse(R"({"folder":"Assets/Nowhere","settings":{"MaxSize":512}})"), ErrorCode::NotFound);
		fixture.Fail("asset.setImportSettings", Json::parse(R"({"folder":"Assets/Scenes","settings":{"MaxSize":512}})"), ErrorCode::AssetNotFound);
		fixture.Fail("asset.setImportSettings", Json::parse(R"({"settings":{"MaxSize":512}})"), ErrorCode::InvalidParams);
		fixture.Fail("asset.setImportSettings", Json::parse(R"({"asset":"Assets/Art/A.png","folder":"Assets/Art","settings":{"MaxSize":512}})"), ErrorCode::InvalidParams);
	}

	TEST_CASE("Editor: the project's Assets settings decide how its textures are imported")
	{
		Tests::EditorFixture fixture;
		// New projects compress; a project file without the section (older ones) does not.
		CHECK(fixture.Call("project.getSettings", Json{ { "section", "Assets" } })["settings"]["Assets"] == Json::parse(R"({"TextureCompression":"Fast","MaxTextureSize":16384})"));
		std::filesystem::create_directories(File(fixture, "Assets/Art"));
		std::filesystem::copy_file(std::filesystem::path(MP_TESTS_ASSETS_DIR) / "Synthetic" / "Images" / "gradient64.png", File(fixture, "Assets/Art/A.png"));
		fixture.Call("project.refresh");
		const auto format = [&] {
			AssetManagerBase& assets = AssetManager::GetActive();
			const AssetManagerBase::ScopedSynchronousImports synchronous(assets);
			const Ref<Texture2D> texture = assets.GetAsset<Texture2D>(*assets.ResolveReference("Assets/Art/A.png"));
			REQUIRE(texture);
			return texture->GetFormat();
		};
		CHECK(format() == TextureFormat::BC7_SRGB);
		const auto settle = [] { CHECK(AssetManager::GetActive().WaitForImports(std::chrono::seconds(30))); };
		fixture.Call("project.setSettings", Json::parse(R"({"settings":{"Assets":{"TextureCompression":"None"}}})"));
		settle();
		CHECK(format() == TextureFormat::RGBA8_SRGB);
		fixture.Call("editor.undo");
		settle();
		CHECK(format() == TextureFormat::BC7_SRGB);

		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Assets":{"TextureCompression":"Best"}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Assets":{"MaxTextureSize":1000}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Assets":{"MaxTextureSize":8589934592}}})"), ErrorCode::InvalidValue);
		fixture.Fail("project.setSettings", Json::parse(R"({"settings":{"Assets":{"MaxSize":512}}})"), ErrorCode::FieldNotFound);
		CHECK(format() == TextureFormat::BC7_SRGB);
	}
}
