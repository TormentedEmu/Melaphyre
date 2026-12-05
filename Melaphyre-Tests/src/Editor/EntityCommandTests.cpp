#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

// entity.* and component.* through the registry, including undo and redo of every change.

using namespace Melaphyre;

namespace {

	Json Ids(std::initializer_list<std::string> ids)
	{
		Json array = Json::array();
		for (const std::string& id : ids)
			array.push_back(id);
		return array;
	}

	void Undo(Tests::EditorFixture& fixture, int steps = 1)
	{
		const Json result = fixture.Call("editor.undo", Json{ { "steps", steps } });
		CHECK(result["undone"].size() == static_cast<size_t>(steps));
	}

	void Redo(Tests::EditorFixture& fixture, int steps = 1)
	{
		const Json result = fixture.Call("editor.redo", Json{ { "steps", steps } });
		CHECK(result["redone"].size() == static_cast<size_t>(steps));
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: entity.create makes presets with component values, and undo removes them")
	{
		Tests::EditorFixture fixture;
		const std::string before = fixture.SerializeScene();
		const Json created = fixture.Call("entity.create", Json::parse(R"({"name":"Lamp","preset":"PointLight","position":[1,2,3],"rotation":[0,90,0],"scale":[2,2,2],"components":{"Light":{"Intensity":5,"Color":"#FF8000"},"Rigidbody":{"Mass":3}},"tag":"Player","layer":4})"));
		CHECK(created["name"] == "Lamp");
		CHECK(created["path"] == "/Lamp");
		CHECK(created["components"] == Json::array({ "Transform", "Light", "Rigidbody" }));

		const std::string id = created["id"].get<std::string>();
		const Json light = fixture.Component(id, "Light");
		CHECK(light["Type"] == "Point");
		CHECK(light["Intensity"] == 5);
		CHECK(light["Color"] == Json::array({ 1.0, JsonUtils::Number(128.0f / 255.0f), 0.0 }));
		const Json transform = fixture.Component("Lamp", "Transform");
		CHECK(transform["Translation"] == Json::array({ 1, 2, 3 }));
		CHECK(transform["Rotation"] == Json::array({ 0, 90, 0 }));
		const Json detail = fixture.Call("entity.get", Json{ { "entity", id } });
		CHECK(detail["tag"] == "Player");
		CHECK(detail["layer"] == 4);
		CHECK(detail["components"]["Rigidbody"]["Mass"] == 3);
		CHECK(fixture.GetEditor().IsSceneDirty());

		Undo(fixture);
		CHECK(fixture.SerializeScene() == before);
		CHECK_FALSE(fixture.GetEditor().IsSceneDirty());
		Redo(fixture);
		CHECK(fixture.Component(id, "Light")["Intensity"] == 5); // the same id comes back

		// Primitives get their mesh and collider; cameras are primary only when none is.
		fixture.Call("entity.create", Json{ { "name", "Box" }, { "preset", "Cube" } });
		CHECK(fixture.Component("Box", "MeshRenderer")["Mesh"] == "Builtin/Cube");
		fixture.Component("Box", "BoxCollider");
		fixture.Call("entity.create", Json{ { "name", "Cam1" }, { "preset", "Camera" } });
		fixture.Call("entity.create", Json{ { "name", "Cam2" }, { "preset", "Camera" } });
		CHECK(fixture.Component("Cam1", "Camera")["Primary"] == true);
		CHECK(fixture.Component("Cam2", "Camera")["Primary"] == false);
		fixture.Call("entity.create", Json{ { "name", "Child" }, { "parent", "Box" } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", "/Box/Child" } })["parent"]["name"] == "Box");
	}

	TEST_CASE("Editor: entity.create validates everything before creating anything")
	{
		Tests::EditorFixture fixture;
		const size_t count = fixture.GetEditor().GetEditScene().GetEntityCount();
		CHECK(fixture.Fail("entity.create", Json::parse(R"({"components":{"Ligth":{}}})"), ErrorCode::ComponentTypeNotFound).Data["suggestions"][0] == "Light");
		CHECK(fixture.Fail("entity.create", Json::parse(R"({"components":{"Light":{"Intensty":2}}})"), ErrorCode::FieldNotFound).Data["suggestions"][0] == "Intensity");
		fixture.Fail("entity.create", Json::parse(R"({"components":{"Light":{"Intensity":"bright"}}})"), ErrorCode::TypeMismatch);
		fixture.Fail("entity.create", Json::parse(R"({"components":{"Light":{"Type":"Laser"}}})"), ErrorCode::InvalidValue);
		fixture.Fail("entity.create", Json::parse(R"({"components":{"Light":{"Color":"#GG0000"}}})"), ErrorCode::InvalidValue);
		fixture.Fail("entity.create", Json::parse(R"({"components":{"EntityInfo":{"Name":"x"}}})"), ErrorCode::NotAllowed);
		fixture.Fail("entity.create", Json::parse(R"({"parent":"Nobody"})"), ErrorCode::EntityNotFound);
		CHECK(fixture.Fail("entity.create", Json::parse(R"({"tag":"Enemy"})"), ErrorCode::NotFound).Data["kind"] == "tag");
		fixture.Fail("entity.create", Json::parse(R"({"position":[1e300,0,0]})"), ErrorCode::InvalidValue);
		CHECK(fixture.GetEditor().GetEditScene().GetEntityCount() == count);
		CHECK_FALSE(fixture.GetEditor().GetUndo().CanUndo());
	}

	TEST_CASE("Editor: entity references resolve ids, paths and unique names")
	{
		Tests::EditorFixture fixture;
		const std::string a = fixture.CreateEntity(Json{ { "name", "Twin" } });
		const std::string b = fixture.CreateEntity(Json{ { "name", "Twin" } });
		fixture.CreateEntity(Json{ { "name", "Leaf" }, { "parent", a } });
		fixture.CreateEntity(Json{ { "name", "1234" } });

		const CommandError ambiguous = fixture.Fail("entity.get", Json{ { "entity", "Twin" } }, ErrorCode::AmbiguousReference);
		CHECK(ambiguous.Data["candidates"].size() == 2);
		CHECK(fixture.Call("entity.get", Json{ { "entity", a } })["children"][0]["name"] == "Leaf");
		CHECK(fixture.Call("entity.get", Json{ { "entity", "Leaf" } })["path"] == "/Twin/Leaf");
		fixture.Fail("entity.get", Json{ { "entity", "/Twin/Leaf" } }, ErrorCode::AmbiguousReference);
		CHECK(fixture.Call("entity.get", Json{ { "entity", "1234" } })["name"] == "1234"); // digits: an id first, else a name
		const CommandError missing = fixture.Fail("entity.get", Json{ { "entity", "Lef" } }, ErrorCode::EntityNotFound);
		CHECK(missing.Data["suggestions"][0]["name"] == "Leaf");
		CHECK(JsonUtils::GetString(missing.Data, "hint")->find("Did you mean 'Leaf'") != std::string::npos);
		fixture.Fail("entity.get", Json{ { "entity", "/Nope/Leaf" } }, ErrorCode::EntityNotFound);
		fixture.Fail("entity.get", Json{ { "entity", "99999" } }, ErrorCode::EntityNotFound);
		static_cast<void>(b);
	}

	TEST_CASE("Editor: destroy, duplicate, rename and reparent are undoable")
	{
		Tests::EditorFixture fixture;
		const std::string parent = fixture.CreateEntity(Json{ { "name", "Parent" }, { "position", Json::array({ 10, 0, 0 }) } });
		const std::string child = fixture.CreateEntity(Json{ { "name", "Child" }, { "parent", parent }, { "position", Json::array({ 1, 0, 0 }) } });
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" } });
		const std::string start = fixture.SerializeScene();

		const Json destroyed = fixture.Call("entity.destroy", Json{ { "entities", Ids({ parent, child }) } });
		CHECK(destroyed["count"] == 2);
		CHECK(destroyed["destroyed"].size() == 1); // the child went with its parent
		fixture.Fail("entity.get", Json{ { "entity", child } }, ErrorCode::EntityNotFound);
		Undo(fixture);
		CHECK(fixture.SerializeScene() == start);
		Redo(fixture);
		Undo(fixture);

		const Json copies = fixture.Call("entity.duplicate", Json{ { "entities", Ids({ parent }) } });
		CHECK(copies["entities"][0]["name"] == "Parent (1)");
		const Json again = fixture.Call("entity.duplicate", Json{ { "entities", Ids({ parent }) } });
		CHECK(again["entities"][0]["name"] == "Parent (2)");
		CHECK(fixture.Call("entity.get", Json{ { "entity", copies["entities"][0]["id"] } })["children"].size() == 1);
		Undo(fixture, 2);
		CHECK(fixture.SerializeScene() == start);

		CHECK(fixture.Call("entity.rename", Json{ { "entity", child }, { "name", "Renamed" } })["path"] == "/Parent/Renamed");
		Undo(fixture);
		CHECK(fixture.SerializeScene() == start);

		// Reparenting keeps the world position by default.
		fixture.Call("entity.setParent", Json{ { "entities", Ids({ child }) }, { "parent", other } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", child } })["world"]["position"] == Json::array({ 11, 0, 0 }));
		CHECK(fixture.Component(child, "Transform")["Translation"] == Json::array({ 11, 0, 0 }));
		fixture.Call("entity.setParent", Json{ { "entities", Ids({ child }) }, { "parent", nullptr }, { "keepWorldTransform", false } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", child } })["parent"].is_null());
		Undo(fixture, 2);
		CHECK(fixture.SerializeScene() == start);

		const CommandError cycle = fixture.Fail("entity.setParent", Json{ { "entities", Ids({ parent }) }, { "parent", child } }, ErrorCode::InvalidHierarchy);
		CHECK(cycle.Data["entity"]["name"] == "Parent");
		fixture.Fail("entity.setParent", Json{ { "entities", Ids({ parent }) }, { "parent", parent } }, ErrorCode::InvalidHierarchy);

		// Sibling order.
		CHECK(fixture.Call("entity.reorder", Json{ { "entity", other }, { "siblingIndex", 0 } })["siblingIndex"] == 0);
		CHECK(fixture.Call("scene.get", Json{ { "depth", 0 } })["entities"][0]["name"] == "Other");
		CHECK(fixture.Call("entity.reorder", Json{ { "entity", other }, { "siblingIndex", 99 } })["siblingIndex"] == 1);
		Undo(fixture, 2);
		CHECK(fixture.SerializeScene() == start);
	}

	TEST_CASE("Editor: active state, tags, layers, transforms and lookAt")
	{
		Tests::EditorFixture fixture;
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" } });
		const std::string start = fixture.SerializeScene();

		fixture.Call("entity.setActive", Json{ { "entities", Ids({ box }) }, { "active", false } });
		CHECK(fixture.Call("entity.get", Json{ { "entity", box } })["active"] == false);
		fixture.Call("entity.setTag", Json{ { "entities", Ids({ box }) }, { "tag", "Respawn" } });
		fixture.Fail("entity.setTag", Json{ { "entities", Ids({ box }) }, { "tag", "Nope" } }, ErrorCode::NotFound);
		fixture.Call("entity.setLayer", Json{ { "entities", Ids({ box }) }, { "layer", 31 } });
		fixture.Fail("entity.setLayer", Json{ { "entities", Ids({ box }) }, { "layer", 32 } }, ErrorCode::InvalidParams);

		Json transforms = fixture.Call("entity.setTransform", Json{ { "entity", box }, { "position", Json::array({ 0, 0, 5 }) }, { "rotation", Json::array({ 0, 45, 0 }) } });
		CHECK(transforms["local"]["position"] == Json::array({ 0, 0, 5 }));
		CHECK(transforms["local"]["rotation"] == Json::array({ 0, 45, 0 }));
		transforms = fixture.Call("entity.setTransform", Json{ { "entity", box }, { "position", Json::array({ 1, 2, 3 }) }, { "space", "world" } });
		CHECK(transforms["world"]["position"] == Json::array({ 1, 2, 3 }));
		fixture.Fail("entity.setTransform", Json{ { "entity", box }, { "rotation", Json::array({ 0, 0, 0, 0 }) } }, ErrorCode::InvalidValue);

		// Forward is -Z: looking at a point on -Z needs no rotation, on +X a -90 degree yaw.
		transforms = fixture.Call("entity.lookAt", Json{ { "entity", box }, { "point", Json::array({ 1, 2, -10 }) } });
		CHECK(transforms["world"]["rotation"] == Json::array({ 0, 0, 0 }));
		transforms = fixture.Call("entity.lookAt", Json{ { "entity", box }, { "point", Json::array({ 11, 2, 3 }) } });
		CHECK(std::abs(transforms["world"]["rotation"][1].get<double>() + 90.0) < 1e-3);
		fixture.Fail("entity.lookAt", Json{ { "entity", box } }, ErrorCode::InvalidParams);
		fixture.Fail("entity.lookAt", Json{ { "entity", box }, { "point", Json::array({ 1, 2, 3 }) } }, ErrorCode::InvalidValue);

		Undo(fixture, 7);
		CHECK(fixture.SerializeScene() == start);
	}

	TEST_CASE("Editor: entity.find, entity.copy and entity.paste")
	{
		Tests::EditorFixture fixture;
		const std::string enemy = fixture.CreateEntity(Json::parse(R"({"name":"Enemy A","preset":"Cube","tag":"Player"})"));
		fixture.CreateEntity(Json{ { "name", "Enemy B" }, { "parent", enemy } });
		fixture.CreateEntity(Json{ { "name", "Friend" }, { "active", false } });

		CHECK(fixture.Call("entity.find", Json{ { "name", "enemy*" } })["total"] == 2);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Enemy ?" }, { "under", enemy } })["entities"][0]["name"] == "Enemy B");
		CHECK(fixture.Call("entity.find", Json{ { "component", "BoxCollider" } })["total"] == 1);
		CHECK(fixture.Call("entity.find", Json{ { "tag", "Player" } })["total"] == 1);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Friend" }, { "activeOnly", true } })["total"] == 0);
		CHECK(fixture.Call("entity.find", Json{ { "name", "*" }, { "limit", 1 } })["entities"].size() == 1);

		const Json copied = fixture.Call("entity.copy", Json{ { "entities", Ids({ enemy }) } });
		CHECK(copied["count"] == 2);
		const Json pasted = fixture.Call("entity.paste", Json{ { "yaml", copied["yaml"] }, { "position", Json::array({ 0, 9, 0 }) } });
		REQUIRE(pasted["entities"].size() == 1);
		const std::string copy = pasted["entities"][0]["id"].get<std::string>();
		CHECK(copy != enemy);
		CHECK(fixture.Component(copy, "Transform")["Translation"] == Json::array({ 0, 9, 0 }));
		CHECK(fixture.Call("entity.get", Json{ { "entity", copy } })["children"].size() == 1);
		Undo(fixture);
		fixture.Fail("entity.get", Json{ { "entity", copy } }, ErrorCode::EntityNotFound);
		fixture.Fail("entity.paste", Json{ { "yaml", "not: [a scene" } }, ErrorCode::InvalidFile);
	}

	TEST_CASE("Editor: component.add, set, setField, reset, copy and remove with validation and undo")
	{
		Tests::EditorFixture fixture;
		const std::string a = fixture.CreateEntity(Json{ { "name", "A" } });
		const std::string b = fixture.CreateEntity(Json{ { "name", "B" } });
		const std::string start = fixture.SerializeScene();

		Json added = fixture.Call("component.add", Json::parse(R"({"entities":["A","B"],"component":"Light","values":{"Intensity":2}})"));
		CHECK(added["added"].size() == 2);
		CHECK(fixture.Fail("component.add", Json{ { "entities", Ids({ a }) }, { "component", "Light" } }, ErrorCode::ComponentAlreadyPresent).Data["component"] == "Light");
		added = fixture.Call("component.add", Json{ { "entities", Ids({ a }) }, { "component", "Light" }, { "ifMissing", true } });
		CHECK(added["skipped"].size() == 1);

		// All-or-nothing: a bad value leaves every entity unchanged.
		fixture.Fail("component.set", Json::parse(R"({"entities":["A","B"],"component":"Light","values":{"Intensity":4,"Range":"far"}})"), ErrorCode::TypeMismatch);
		CHECK(fixture.Component(a, "Light")["Intensity"] == 2);
		const Json set = fixture.Call("component.set", Json::parse(R"({"entities":["A","B"],"component":"Light","values":{"Intensity":4,"Type":"spot","Color":[0.5,0.5,0.5]}})"));
		CHECK(set["updated"] == 2);
		CHECK(set["values"]["Type"] == "Spot");
		CHECK(fixture.Component(b, "Light")["Intensity"] == 4);
		// Out-of-range numbers are clamped to the field's range.
		CHECK(fixture.Call("component.set", Json::parse(R"({"entities":["A"],"component":"Light","values":{"InnerConeAngle":-5}})"))["values"]["InnerConeAngle"] == 0);
		fixture.Fail("component.set", Json::parse(R"({"entities":["A"],"component":"Light","values":{}})"), ErrorCode::InvalidParams);
		fixture.Fail("component.set", Json::parse(R"({"entities":["A"],"component":"Camera","values":{"Primary":true}})"), ErrorCode::ComponentMissing);

		// One element of a field.
		CHECK(fixture.Call("component.setField", Json::parse(R"({"entities":["A"],"component":"Transform","field":"Translation/1","value":2.5})"))["value"] == Json::array({ 0, 2.5, 0 }));
		fixture.Fail("component.setField", Json::parse(R"({"entities":["A"],"component":"Transform","field":"Translation/7","value":1})"), ErrorCode::InvalidValue);
		fixture.Fail("component.setField", Json::parse(R"({"entities":["A"],"component":"Transform","field":"Position","value":1})"), ErrorCode::FieldNotFound);

		fixture.Call("component.reset", Json{ { "entities", Ids({ a }) }, { "component", "Light" } });
		CHECK(fixture.Component(a, "Light")["Intensity"] == 1);
		fixture.Call("component.add", Json{ { "entities", Ids({ a }) }, { "component", "Rigidbody" }, { "values", Json{ { "Mass", 7 } } } });
		CHECK(fixture.Call("component.copy", Json{ { "source", a }, { "targets", Ids({ b }) }, { "component", "Rigidbody" } })["added"] == 1);
		CHECK(fixture.Component(b, "Rigidbody")["Mass"] == 7);

		fixture.Fail("component.remove", Json{ { "entities", Ids({ a }) }, { "component", "Transform" } }, ErrorCode::NotAllowed);
		fixture.Fail("component.remove", Json{ { "entities", Ids({ a }) }, { "component", "Camera" } }, ErrorCode::ComponentMissing);
		CHECK(fixture.Call("component.remove", Json{ { "entities", Ids({ a, b }) }, { "component", "Rigidbody" } })["removed"].size() == 2);
		CHECK(fixture.Call("component.remove", Json{ { "entities", Ids({ a }) }, { "component", "Camera" }, { "ifPresent", true } })["skipped"].size() == 1);

		const Json history = fixture.Call("editor.history");
		CHECK(history["entries"].size() == 10);
		Undo(fixture, 8);
		CHECK(fixture.SerializeScene() == start);
		Redo(fixture, 8);
		CHECK(fixture.Component(a, "Transform")["Translation"] == Json::array({ 0, 2.5, 0 }));
	}

	TEST_CASE("Editor: component.list describes fields and methods; component.get filters fields")
	{
		Tests::EditorFixture fixture;
		const Json light = fixture.Call("component.list", Json{ { "name", "Light" } })["components"][0];
		CHECK(light["name"] == "Light");
		bool foundIntensity = false;
		for (const Json& field : light["fields"])
		{
			if (field["name"] == "Intensity")
			{
				foundIntensity = true;
				CHECK(field["type"] == "Float");
				CHECK(field["default"] == 1);
			}
			if (field["name"] == "Type")
				CHECK(field["enum"] == Json::array({ "Directional", "Point", "Spot" }));
		}
		CHECK(foundIntensity);
		const Json all = fixture.Call("component.list");
		const Json hidden = fixture.Call("component.list", Json{ { "includeHidden", true } });
		CHECK(hidden["components"].size() > all["components"].size());
		const Json rigidbody = fixture.Call("component.list", Json{ { "name", "Rigidbody" } })["components"][0];
		CHECK(rigidbody["methods"].size() > 0);

		fixture.CreateEntity(Json{ { "name", "L" }, { "preset", "PointLight" } });
		const Json values = fixture.Call("component.get", Json::parse(R"({"entity":"L","component":"Light","fields":["Intensity","Range"]})"))["values"];
		CHECK(values.size() == 2);
		fixture.Fail("component.get", Json::parse(R"({"entity":"L","component":"Light","fields":["Nope"]})"), ErrorCode::FieldNotFound);
	}

	TEST_CASE("Editor: component.call runs component methods in play mode")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json::parse(R"({"name":"Ball","preset":"Sphere","position":[0,10,0],"components":{"Rigidbody":{"UseGravity":false}}})"));
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Call("play.step");
		const Json pushed = fixture.Call("component.call", Json::parse(R"({"entity":"Ball","component":"Rigidbody","method":"SetVelocity","args":[[0,3,0]]})"));
		CHECK(pushed["transient"] == true);
		fixture.Call("play.step");
		const Json velocity = fixture.Call("component.call", Json::parse(R"({"entity":"Ball","component":"Rigidbody","method":"GetVelocity"})"));
		CHECK(std::abs(velocity["result"][1].get<double>() - 3.0) < 0.01); // linear damping takes a little off
		CHECK(fixture.Fail("component.call", Json::parse(R"({"entity":"Ball","component":"Rigidbody","method":"Fly"})"), ErrorCode::NotFound).Data["kind"] == "method");
		fixture.Fail("component.call", Json::parse(R"({"entity":"Ball","component":"Rigidbody","method":"SetVelocity","args":["up"]})"), ErrorCode::InvalidValue);
		fixture.Call("play.stop");
	}
}
