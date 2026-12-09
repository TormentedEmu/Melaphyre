#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "UI/EditorUI.h"
#include "Viewport/ColliderGizmos.h"

#include "Melaphyre/Physics/ColliderWireframes.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Setting up a physics character by hand (Docs/Design/Editor.md §13.2): what the Inspector says about bodies
// nothing can touch, the Rigidbody's axis checkboxes, and the collider outlines of the selection.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	InspectorPanel& InspectorOf(EditorUiHarness& harness)
	{
		InspectorPanel* panel = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(panel);
		return *panel;
	}

	UUID IdOf(const std::string& id)
	{
		return UUID(std::stoull(id));
	}

	// The notes the Inspector shows, joined by '|'.
	std::string ShownNotes(EditorUiHarness& harness)
	{
		std::string joined;
		for (const std::string& note : InspectorOf(harness).GetShownSetupNotes())
		{
			if (!joined.empty())
				joined += '|';
			joined += note;
		}
		return joined;
	}

	bool Contains(const std::string& text, std::string_view part)
	{
		return text.find(part) != std::string::npos;
	}

	size_t CountColor(const DebugDrawList& lines, const glm::vec4& color)
	{
		const std::span<const DebugLine> all = lines.GetLines();
		return static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const DebugLine& line) { return line.Color == color; }));
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: bool vectors are described as three axis toggles")
	{
		const ComponentInfo* rigidbody = ComponentRegistry::Find<RigidbodyComponent>();
		REQUIRE(rigidbody);
		for (const std::string name : { "FreezePosition", "FreezeRotation" })
		{
			CAPTURE(name);
			const auto field = std::find_if(rigidbody->Fields.begin(), rigidbody->Fields.end(), [&](const FieldInfo& candidate) { return candidate.Name == name; });
			REQUIRE(field != rigidbody->Fields.end());
			CHECK(field->Type == ValueType::Array);
			CHECK(field->ElementType == ValueType::Bool);
			CHECK(field->Presentation == FieldPresentation::AxisToggles);
		}
		CHECK(std::string(FieldPresentationToString(FieldPresentation::AxisToggles)) == "AxisToggles");

		// The value stays three booleans for files, commands and scripts; anything else is refused.
		Tests::EditorFixture fixture(true, "Empty");
		const std::string body = fixture.CreateEntity(Json{ { "name", "Body" }, { "components", Json{ { "Rigidbody", Json{ { "FreezeRotation", Json::array({ true, false, true }) } } } } } });
		CHECK(fixture.Component(body, "Rigidbody")["FreezeRotation"] == Json::array({ true, false, true }));
		fixture.Call("component.setField", Json{ { "entities", Json::array({ body }) }, { "component", "Rigidbody" }, { "field", "FreezeRotation/1" }, { "value", true } });
		CHECK(fixture.Component(body, "Rigidbody")["FreezeRotation"] == Json::array({ true, true, true }));
		fixture.Fail("component.set", Json{ { "entities", Json::array({ body }) }, { "component", "Rigidbody" }, { "values", Json{ { "FreezeRotation", Json::array({ true, true }) } } } }, ErrorCode::InvalidValue);
		fixture.Fail("component.set", Json{ { "entities", Json::array({ body }) }, { "component", "Rigidbody" }, { "values", Json{ { "FreezeRotation", Json::array({ true, true, true, true }) } } } }, ErrorCode::InvalidValue);
		CHECK(fixture.Component(body, "Rigidbody")["FreezeRotation"] == Json::array({ true, true, true }));
		const Json description = fixture.Call("component.list", Json{ { "name", "Rigidbody" } });
		CHECK(Contains(description.dump(), "\"presentation\":\"AxisToggles\""));
	}

	TEST_CASE("Editor UI harness: Freeze Position and Freeze Rotation are X, Y and Z checkboxes")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string first = fixture.CreateEntity(Json{ { "name", "First" }, { "components", Json{ { "Rigidbody", Json::object() } } } });
		const std::string second = fixture.CreateEntity(Json{ { "name", "Second" }, { "components", Json{ { "Rigidbody", Json{ { "FreezeRotation", Json::array({ true, false, false }) } } } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ first }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = InspectorOf(harness);
		const auto axis = [&](std::string_view field, std::string_view name) {
			const std::optional<Rect> rect = inspector.GetRowRect(fmt::format("Rigidbody/{}/{}", field, name));
			REQUIRE(rect);
			return *rect;
		};

		// One row per field: the three boxes share a line inside the field's row.
		const Rect row = *inspector.GetRowRect("Rigidbody/FreezeRotation");
		const Rect x = axis("FreezeRotation", "X");
		const Rect y = axis("FreezeRotation", "Y");
		const Rect z = axis("FreezeRotation", "Z");
		CHECK(x.first.y == y.first.y);
		CHECK(y.first.y == z.first.y);
		CHECK(x.second.x <= y.first.x);
		CHECK(y.second.x <= z.first.x);
		CHECK(x.first.x >= row.first.x);
		CHECK(z.second.x <= row.second.x);
		CHECK(z.second.y - x.first.y <= 2.0f * ImGui::GetFrameHeight());

		// A click ticks one axis, in one undo entry; the other field is untouched.
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Click(Center(y));
		harness.Frame(2);
		CHECK(fixture.Component(first, "Rigidbody")["FreezeRotation"] == Json::array({ false, true, false }));
		CHECK(fixture.Component(first, "Rigidbody")["FreezePosition"] == Json::array({ false, false, false }));
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		harness.Frame(20);
		harness.Click(Center(axis("FreezePosition", "Z")));
		harness.Frame(2);
		CHECK(fixture.Component(first, "Rigidbody")["FreezePosition"] == Json::array({ false, false, true }));
		harness.Frame(20);
		harness.Click(Center(axis("FreezeRotation", "Y")));
		harness.Frame(2);
		CHECK(fixture.Component(first, "Rigidbody")["FreezeRotation"] == Json::array({ false, false, false }));
		fixture.Call("editor.undo");
		harness.Frame(2);
		CHECK(fixture.Component(first, "Rigidbody")["FreezeRotation"] == Json::array({ false, true, false }));

		// Several bodies: a click sets that axis on each and leaves the axes they differ in alone.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ first, second }) } });
		harness.Frame(3);
		harness.Click(Center(axis("FreezeRotation", "Z")));
		harness.Frame(2);
		CHECK(fixture.Component(first, "Rigidbody")["FreezeRotation"] == Json::array({ false, true, true }));
		CHECK(fixture.Component(second, "Rigidbody")["FreezeRotation"] == Json::array({ true, false, true }));

		// Every item under the mouse has its own ID.
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: the Inspector says that nothing can touch a Rigidbody without a collider, until it has one")
	{
		Tests::EditorFixture fixture(true, "Empty");
		// The reported setup: an empty entity holding a model, given a Rigidbody for gravity.
		const std::string player = fixture.CreateEntity(Json{ { "name", "Player" }, { "position", Json::array({ 0, 2, 0 }) } });
		const std::string model = fixture.CreateEntity(Json{ { "name", "Model" }, { "parent", player } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ player }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = InspectorOf(harness);
		CHECK(ShownNotes(harness).empty());
		CHECK_FALSE(inspector.GetRowRect("Rigidbody/Note"));

		fixture.Call("component.add", Json{ { "entities", Json::array({ player }) }, { "component", "Rigidbody" } });
		harness.Frame(2);
		std::string notes = ShownNotes(harness);
		CHECK(Contains(notes, "Rigidbody: No collider on this entity or its children"));
		CHECK(Contains(notes, "gravity pulls it through the floor"));
		// The note is the first thing under the component's header.
		const std::optional<Rect> note = inspector.GetRowRect("Rigidbody/Note");
		const std::optional<Rect> mass = inspector.GetRowRect("Rigidbody/Mass");
		REQUIRE(note);
		REQUIRE(mass);
		CHECK(note->second.y <= mass->first.y);
		CHECK(note->second.x - note->first.x > 100.0f);

		// It follows the values that decide it.
		fixture.Call("component.set", Json{ { "entities", Json::array({ player }) }, { "component", "Rigidbody" }, { "values", Json{ { "UseGravity", false } } } });
		harness.Frame(2);
		notes = ShownNotes(harness);
		CHECK(Contains(notes, "nothing can touch this body."));
		CHECK_FALSE(Contains(notes, "gravity"));
		fixture.Call("editor.undo");

		// A collider on a child is the body's: the note goes, and comes back when the child is switched off.
		fixture.Call("component.add", Json{ { "entities", Json::array({ model }) }, { "component", "CapsuleCollider" } });
		harness.Frame(2);
		CHECK(ShownNotes(harness).empty());
		CHECK_FALSE(inspector.GetRowRect("Rigidbody/Note"));
		fixture.Call("entity.setActive", Json{ { "entities", Json::array({ model }) }, { "active", false } });
		harness.Frame(2);
		CHECK(Contains(ShownNotes(harness), "No collider"));
		fixture.Call("entity.setActive", Json{ { "entities", Json::array({ model }) }, { "active", true } });

		// A Character Controller next to the Rigidbody: the controller's card says what is ignored.
		fixture.Call("component.add", Json{ { "entities", Json::array({ player }) }, { "component", "CharacterController" } });
		harness.Frame(2);
		notes = ShownNotes(harness);
		CHECK(Contains(notes, "CharacterController: A Character Controller is its own collider"));
		CHECK_FALSE(Contains(notes, "Rigidbody: "));
		CHECK(inspector.GetRowRect("CharacterController/Note"));
		fixture.Call("component.remove", Json{ { "entities", Json::array({ player }) }, { "component", "Rigidbody" } });
		harness.Frame(2);
		CHECK(ShownNotes(harness).empty());

		// Several entities at once show no notes (each is about one entity's own setup).
		const std::string other = fixture.CreateEntity(Json{ { "name", "Other" }, { "components", Json{ { "Rigidbody", Json::object() } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ other }) } });
		harness.Frame(2);
		CHECK(Contains(ShownNotes(harness), "No collider"));
		const std::string third = fixture.CreateEntity(Json{ { "name", "Third" }, { "components", Json{ { "Rigidbody", Json::object() } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ other, third }) } });
		harness.Frame(2);
		CHECK(ShownNotes(harness).empty());

		// The note shows while the game plays too.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ other }) } });
		fixture.Call("play.start", Json{ { "paused", true } });
		harness.Frame(2);
		CHECK(Contains(ShownNotes(harness), "No collider"));
		fixture.Call("play.stop");
		harness.SweepMouse();
	}

	TEST_CASE("Editor: the selection's colliders are outlined, each once, in the overlay's colours")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string player = fixture.CreateEntity(Json{ { "name", "Player" }, { "components", Json{ { "CharacterController", Json::object() } } } });
		const std::string hand = fixture.CreateEntity(Json{ { "name", "Hand" }, { "parent", player }, { "components", Json{ { "SphereCollider", Json{ { "IsTrigger", true } } } } } });
		const std::string crate = fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" }, { "position", Json::array({ 5, 0, 0 }) } });
		const std::string broken = fixture.CreateEntity(Json{ { "name", "Broken" }, { "scale", Json::array({ 1, 0, 1 }) }, { "components", Json{ { "CapsuleCollider", Json::object() } } } });
		const std::string plain = fixture.CreateEntity(Json{ { "name", "Plain" } });
		Scene& scene = fixture.GetEditor().GetEditScene();

		DebugDrawList lines;
		CHECK(ColliderGizmos::AddSelection(scene, {}, lines) == 0);
		const std::vector<UUID> nothing = { IdOf(plain), UUID(12345) };
		CHECK(ColliderGizmos::AddSelection(scene, nothing, lines) == 0);
		CHECK(lines.IsEmpty());

		// A selected entity: its own colliders and those below it.
		const std::vector<UUID> one = { IdOf(player) };
		const size_t playerLines = ColliderGizmos::AddSelection(scene, one, lines);
		CHECK(playerLines == lines.GetLineCount());
		const size_t controllerLines = CountColor(lines, ColliderWireColors::Solid);
		const size_t triggerLines = CountColor(lines, ColliderWireColors::Trigger);
		CHECK(controllerLines > 0);
		CHECK(triggerLines > 0);
		CHECK(controllerLines + triggerLines == playerLines);

		// The child selected with its parent is not drawn twice, in either order.
		for (const std::vector<UUID>& nested : { std::vector<UUID>{ IdOf(player), IdOf(hand) }, std::vector<UUID>{ IdOf(hand), IdOf(player) } })
		{
			lines.Clear();
			CHECK(ColliderGizmos::AddSelection(scene, nested, lines) == playerLines);
		}
		lines.Clear();
		const std::vector<UUID> child = { IdOf(hand) };
		CHECK(ColliderGizmos::AddSelection(scene, child, lines) == triggerLines);
		CHECK(CountColor(lines, ColliderWireColors::Trigger) == triggerLines);

		// A box has 12 edges; a collider the simulation skips is drawn in the warning colour.
		lines.Clear();
		const std::vector<UUID> several = { IdOf(crate), IdOf(broken), IdOf(plain) };
		ColliderGizmos::AddSelection(scene, several, lines);
		CHECK(CountColor(lines, ColliderWireColors::Solid) == 12);
		CHECK(CountColor(lines, ColliderWireColors::Invalid) > 0);

		// An inactive entity draws nothing, and neither does what is below it.
		fixture.Call("entity.setActive", Json{ { "entities", Json::array({ player }) }, { "active", false } });
		lines.Clear();
		CHECK(ColliderGizmos::AddSelection(scene, one, lines) == 0);
		CHECK(ColliderGizmos::AddSelection(scene, child, lines) == 0);
	}
}
