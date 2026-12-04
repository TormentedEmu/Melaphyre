#include <doctest/doctest.h>

#include "Melaphyre/ImGui/ImGuiRenderer.h"

#include <limits>
#include <optional>

using namespace Melaphyre;

namespace {

	ImVec2 Project(const ImGuiProjection& projection, ImVec2 position)
	{
		return { position.x * projection.Scale[0] + projection.Translate[0], position.y * projection.Scale[1] + projection.Translate[1] };
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("ImGui: the projection maps the display rectangle to clip space with +Y up")
	{
		const ImGuiProjection projection = ComputeImGuiProjection({ 0.0f, 0.0f }, { 1280.0f, 720.0f });
		const ImVec2 topLeft = Project(projection, { 0.0f, 0.0f });
		const ImVec2 bottomRight = Project(projection, { 1280.0f, 720.0f });
		CHECK(topLeft.x == doctest::Approx(-1.0f));
		CHECK(topLeft.y == doctest::Approx(1.0f));
		CHECK(bottomRight.x == doctest::Approx(1.0f));
		CHECK(bottomRight.y == doctest::Approx(-1.0f));

		// A display that does not start at the origin (multi-monitor coordinates).
		const ImGuiProjection offset = ComputeImGuiProjection({ -200.0f, 100.0f }, { 400.0f, 300.0f });
		const ImVec2 start = Project(offset, { -200.0f, 100.0f });
		const ImVec2 end = Project(offset, { 200.0f, 400.0f });
		const ImVec2 center = Project(offset, { 0.0f, 250.0f });
		CHECK(start.x == doctest::Approx(-1.0f));
		CHECK(start.y == doctest::Approx(1.0f));
		CHECK(end.x == doctest::Approx(1.0f));
		CHECK(end.y == doctest::Approx(-1.0f));
		CHECK(center.x == doctest::Approx(0.0f));
		CHECK(center.y == doctest::Approx(0.0f));
	}

	TEST_CASE("ImGui: clip rectangles become framebuffer scissors")
	{
		std::optional<ImGuiScissor> scissor = ComputeImGuiScissor({ 10.0f, 20.0f, 110.0f, 70.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480);
		REQUIRE(scissor);
		CHECK(scissor->MinX == 10);
		CHECK(scissor->MinY == 20);
		CHECK(scissor->MaxX == 110);
		CHECK(scissor->MaxY == 70);

		// Display position offset and a framebuffer scale of 2 (Retina).
		scissor = ComputeImGuiScissor({ 110.0f, 70.0f, 160.0f, 95.0f }, { 100.0f, 50.0f }, { 2.0f, 2.0f }, 640, 480);
		REQUIRE(scissor);
		CHECK(scissor->MinX == 20);
		CHECK(scissor->MinY == 40);
		CHECK(scissor->MaxX == 120);
		CHECK(scissor->MaxY == 90);
	}

	TEST_CASE("ImGui: scissors are clamped to the framebuffer, empty ones are skipped")
	{
		// Partly outside: clamped to the actual framebuffer (the display size may lag a resize).
		std::optional<ImGuiScissor> scissor = ComputeImGuiScissor({ -50.0f, -10.0f, 900.0f, 100.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480);
		REQUIRE(scissor);
		CHECK(scissor->MinX == 0);
		CHECK(scissor->MinY == 0);
		CHECK(scissor->MaxX == 640);
		CHECK(scissor->MaxY == 100);

		CHECK_FALSE(ComputeImGuiScissor({ 700.0f, 10.0f, 800.0f, 20.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480));
		CHECK_FALSE(ComputeImGuiScissor({ 50.0f, 50.0f, 50.0f, 80.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480));
		CHECK_FALSE(ComputeImGuiScissor({ 80.0f, 50.0f, 40.0f, 80.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480));
		CHECK_FALSE(ComputeImGuiScissor({ 10.0f, 10.0f, 20.0f, 20.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 0, 0));
		// Sub-pixel rectangles round to nothing.
		CHECK_FALSE(ComputeImGuiScissor({ 10.2f, 10.0f, 10.8f, 20.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480));

		const float nan = std::numeric_limits<float>::quiet_NaN();
		CHECK_FALSE(ComputeImGuiScissor({ nan, 0.0f, 100.0f, 100.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, 640, 480));
	}
}
