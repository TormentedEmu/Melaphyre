#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/InspectorPanel.h"
#include "Panels/Models/InspectorModel.h"
#include "UI/EditorUI.h"
#include "Viewport/ParticleGizmos.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Renderer/DebugDraw.h"

#include <glm/gtc/matrix_transform.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The Inspector's generic field groups, module toggles, random ranges, curves, gradients and record lists,
// and the particle preview controls (Docs/Design/Particles.md §7.1), in the headless UI harness.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	std::optional<std::pair<ImVec2, ImVec2>> FindRow(EditorUiHarness& harness, std::string_view path)
	{
		InspectorPanel* inspector = dynamic_cast<InspectorPanel*>(harness.GetUI().FindPanel("Inspector"));
		REQUIRE(inspector);
		return inspector->GetRowRect(path);
	}

	std::pair<ImVec2, ImVec2> Row(EditorUiHarness& harness, std::string_view path)
	{
		const std::optional<std::pair<ImVec2, ImVec2>> rect = FindRow(harness, path);
		INFO(path);
		REQUIRE(rect);
		return *rect;
	}

	Json Particles(Tests::EditorFixture& fixture)
	{
		return fixture.Component("Fire", "ParticleSystem");
	}

	// Scrolls the Inspector until the row is on the screen (the harness display is 900 pixels high).
	std::pair<ImVec2, ImVec2> Visible(EditorUiHarness& harness, std::string_view path)
	{
		const ImVec2 over = Center(Row(harness, "ParticleSystem/Duration"));
		for (int attempt = 0; attempt < 20; attempt++)
		{
			const std::pair<ImVec2, ImVec2> rect = Row(harness, path);
			const float bottom = ImGui::GetIO().DisplaySize.y - 60.0f;
			if (rect.first.y > 60.0f && rect.second.y < bottom)
				return rect;
			harness.MoveMouse(ImVec2(over.x, 400.0f));
			ImGui::GetIO().AddMouseWheelEvent(0.0f, rect.second.y >= bottom ? -1.0f : 1.0f);
			harness.Frame(2);
		}
		FAIL("the row never scrolled into view: " << path);
		return {};
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor UI harness: the Inspector shows particle modules as sections with toggles")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("entity.create", Json::parse(R"({"name":"Fire","preset":"ParticleSystem","components":{"ParticleSystem":{"Bursts":[{"Time":0.5,"Count":12}]}}})"));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ "Fire" }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);

		// Ungrouped fields and plain groups are open; module groups (with a toggle) start closed.
		Row(harness, "ParticleSystem/Duration");
		Row(harness, "ParticleSystem/StartLifetime");
		Row(harness, "ParticleSystem/RateOverTime");
		Row(harness, "ParticleSystem/Bursts");
		Row(harness, "ParticleSystem/Group/Size over Lifetime");
		CHECK_FALSE(FindRow(harness, "ParticleSystem/SizeOverLifetime"));
		Row(harness, "ParticleSystem/Controls");
		harness.SweepMouse();

		// The header's checkbox turns the module on (one undo entry) without opening it.
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Click(Center(Visible(harness, "ParticleSystem/SizeOverLifetimeEnabled")));
		harness.Frame(2);
		CHECK(Particles(fixture)["SizeOverLifetimeEnabled"] == true);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);

		// Opening the module shows its curve: a plot and one block per key.
		harness.Click(Visible(harness, "ParticleSystem/Group/Size over Lifetime").first + ImVec2(6.0f, 6.0f));
		harness.Frame(2);
		Row(harness, "ParticleSystem/SizeOverLifetime");
		harness.Click(Visible(harness, "ParticleSystem/Group/Color over Lifetime").first + ImVec2(6.0f, 6.0f));
		harness.Frame(2);
		Row(harness, "ParticleSystem/ColorOverLifetime");
		harness.SweepMouse();

		// A constant range drags as one value: both ends move together.
		const std::pair<ImVec2, ImVec2> lifetime = Visible(harness, "ParticleSystem/StartLifetime");
		const ImVec2 field(lifetime.first.x + (lifetime.second.x - lifetime.first.x) * 0.4f, Center(lifetime).y);
		harness.Drag(field, ImVec2(field.x + 40.0f, field.y));
		const Json range = Particles(fixture)["StartLifetime"];
		CHECK(range[0].get<double>() > 5.0);
		CHECK(range[0] == range[1]);
	}

	TEST_CASE("Editor: particle shape gizmos outline each shape where the entity puts it")
	{
		ParticleSystemComponent particles;
		const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f));
		const auto lines = [&](ParticleShape shape) {
			particles.Shape = shape;
			DebugDrawList list;
			const size_t added = ParticleGizmos::AddShape(particles, world, list);
			CHECK(added == list.GetLineCount());
			return list;
		};
		CHECK(lines(ParticleShape::Point).GetLineCount() == 3);
		CHECK(lines(ParticleShape::Box).GetLineCount() == 12);
		CHECK(lines(ParticleShape::Circle).GetLineCount() == 32);
		CHECK(lines(ParticleShape::Cone).GetLineCount() == 68);
		CHECK(lines(ParticleShape::Sphere).GetLineCount() == 96);
		// Everything sits around the entity: the circle of radius 1 stays within 1 of x = 10.
		const DebugDrawList circle = lines(ParticleShape::Circle);
		for (const DebugLine& line : circle.GetLines())
		{
			CHECK(std::abs(line.Start.x - 10.0f) <= 1.0001f);
			CHECK(line.Start.y == doctest::Approx(0.0f));
		}
		// A wide cone: one unit along, directions from the rim lean out by sin(angle) and rise by
		// cos(angle), as the simulation tilts them (tan(angle) drew the outline far too wide).
		particles.ShapeAngle = 60.0f;
		const DebugDrawList cone = lines(ParticleShape::Cone);
		float widest = 0.0f;
		float highest = 0.0f;
		for (const DebugLine& line : cone.GetLines())
		{
			for (const glm::vec3& point : { line.Start, line.End })
			{
				widest = std::max(widest, glm::length(glm::vec2(point.x - 10.0f, point.z)));
				highest = std::max(highest, point.y);
			}
		}
		CHECK(widest == doctest::Approx(1.0f + std::sin(glm::radians(60.0f))).epsilon(1e-3));
		CHECK(highest == doctest::Approx(std::cos(glm::radians(60.0f))).epsilon(1e-3));

		particles.ShapeRadius = std::numeric_limits<float>::quiet_NaN();
		CHECK(lines(ParticleShape::Sphere).GetLineCount() == 96);
	}

	TEST_CASE("Editor: the Inspector model splits a card into sections, ungrouped fields after a group too")
	{
		ComponentInfo info;
		const auto add = [&info](std::string name, std::string group, FieldPresentation presentation = FieldPresentation::Default, uint32_t flags = 0) {
			FieldInfo& field = info.Fields.emplace_back();
			field.Name = std::move(name);
			field.Group = std::move(group);
			field.Presentation = presentation;
			field.Flags = flags;
		};
		add("A", "");
		add("Toggle", "Module", FieldPresentation::GroupToggle);
		add("B", "Module");
		add("Secret", "Module", FieldPresentation::Default, static_cast<uint32_t>(FieldFlags::Hidden));
		add("C", "");
		add("Live", "", FieldPresentation::Default, static_cast<uint32_t>(FieldFlags::RuntimeOnly));

		const std::vector<InspectorFieldSection> sections = InspectorModel::GetFieldSections(info, false);
		REQUIRE(sections.size() == 3);
		CHECK(sections[0].Group.empty());
		REQUIRE(sections[0].Fields.size() == 1);
		CHECK(sections[0].Fields[0]->Name == "A");
		CHECK(sections[1].Group == "Module");
		REQUIRE(sections[1].Toggle);
		CHECK(sections[1].Toggle->Name == "Toggle");
		REQUIRE(sections[1].Fields.size() == 1);
		CHECK(sections[1].Fields[0]->Name == "B");
		// The ungrouped field after the module is not drawn inside it.
		CHECK(sections[2].Group.empty());
		REQUIRE(sections[2].Fields.size() == 1);
		CHECK(sections[2].Fields[0]->Name == "C");

		const std::vector<InspectorFieldSection> playing = InspectorModel::GetFieldSections(info, true);
		REQUIRE(playing.size() == 3);
		REQUIRE(playing[2].Fields.size() == 2);
		CHECK(playing[2].Fields[1]->Name == "Live");
	}
}
