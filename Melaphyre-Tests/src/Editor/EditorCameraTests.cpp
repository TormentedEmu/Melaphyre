#include <doctest/doctest.h>

#include "Viewport/EditorCamera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

// The Scene view camera (Docs/Design/Editor.md §15.2, §25.1): orbit, look, pan, dolly and fly maths,
// framing, axis alignment with fixed-step transitions, and the projections for the renderer and
// ImGuizmo.

using namespace Melaphyre;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float epsilon = 1e-3f)
	{
		return glm::length(a - b) <= epsilon;
	}

	bool Near(float a, float b, float epsilon = 1e-3f)
	{
		return std::abs(a - b) <= epsilon;
	}

	EditorCamera MakeCamera()
	{
		EditorCamera camera;
		camera.SetViewportSize(800, 600);
		camera.SetPivot(glm::vec3(0.0f));
		camera.SetDistance(10.0f);
		camera.SetRotation(0.0f, 0.0f);
		return camera;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor camera: yaw 0 and pitch 0 look along -Z from behind the pivot")
	{
		EditorCamera camera = MakeCamera();
		CHECK(Near(camera.GetForward(), glm::vec3(0.0f, 0.0f, -1.0f)));
		CHECK(Near(camera.GetPosition(), glm::vec3(0.0f, 0.0f, 10.0f)));
		CHECK(Near(camera.GetRight(), glm::vec3(1.0f, 0.0f, 0.0f)));
		CHECK(Near(camera.GetUp(), glm::vec3(0.0f, 1.0f, 0.0f)));
		const glm::mat4 view = camera.GetViewMatrix();
		CHECK(Near(glm::vec3(view * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)), glm::vec3(0.0f, 0.0f, -10.0f)));
	}

	TEST_CASE("Editor camera: orbit keeps the pivot, look keeps the eye")
	{
		EditorCamera camera = MakeCamera();
		camera.Orbit(glm::vec2(-360.0f, 0.0f)); // 0.25 degrees per pixel: +90 degrees of yaw
		CHECK(Near(camera.GetYaw(), 90.0f));
		CHECK(Near(camera.GetPivot(), glm::vec3(0.0f)));
		CHECK(Near(camera.GetPosition(), glm::vec3(10.0f, 0.0f, 0.0f)));

		const glm::vec3 eye = camera.GetPosition();
		camera.Look(glm::vec2(0.0f, 120.0f)); // look down 30 degrees
		CHECK(Near(camera.GetPitch(), -30.0f));
		CHECK(Near(camera.GetPosition(), eye));
		CHECK(Near(camera.GetDistance(), 10.0f));

		// Pitch never flips over the top.
		camera.Orbit(glm::vec2(0.0f, 100000.0f));
		CHECK(camera.GetPitch() >= -90.0f);
		CHECK(camera.GetPitch() < -89.0f);
	}

	TEST_CASE("Editor camera: pan moves the point under the cursor with the mouse")
	{
		EditorCamera camera = MakeCamera();
		// The pivot projects to the viewport centre; panning 100 px right moves the scene 100 px right.
		camera.Pan(glm::vec2(100.0f, 0.0f));
		const std::optional<glm::vec2> origin = camera.WorldToScreen(glm::vec3(0.0f));
		REQUIRE(origin);
		CHECK(Near(origin->x, 500.0f, 0.05f));
		CHECK(Near(origin->y, 300.0f, 0.05f));
	}

	TEST_CASE("Editor camera: dolly towards the pivot or the cursor, fly speed and fly")
	{
		EditorCamera camera = MakeCamera();
		camera.Dolly(1.0f);
		CHECK(Near(camera.GetDistance(), 9.0f));
		camera.Dolly(-1.0f);
		CHECK(Near(camera.GetDistance(), 10.0f));

		// Zoom to cursor: the point under the cursor stays there.
		const glm::vec2 cursor(600.0f, 200.0f);
		const Ray before = camera.ScreenPointToRay(cursor);
		const glm::vec3 point = before.GetPoint(*before.Intersect(Plane::FromPointNormal(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f))));
		camera.Dolly(3.0f, cursor);
		const std::optional<glm::vec2> after = camera.WorldToScreen(point);
		REQUIRE(after);
		CHECK(Near(after->x, cursor.x, 0.1f));
		CHECK(Near(after->y, cursor.y, 0.1f));

		camera.SetFlySpeed(1.0f);
		camera.AdjustFlySpeed(1.0f);
		CHECK(Near(camera.GetFlySpeed(), 1.2f));
		camera.AdjustFlySpeed(-1000.0f);
		CHECK(Near(camera.GetFlySpeed(), EditorCamera::MinFlySpeed));
		camera.SetFlySpeed(1.0f);
		const glm::vec3 start = camera.GetPosition();
		camera.Fly(glm::vec3(0.0f, 0.0f, 1.0f), 0.5f, false); // 5 m/s forward for 0.5 s
		CHECK(Near(camera.GetPosition(), start + camera.GetForward() * 2.5f));
		camera.Fly(glm::vec3(1.0f, 0.0f, 0.0f), 0.5f, true); // boost: x4
		CHECK(Near(camera.GetPosition(), start + camera.GetForward() * 2.5f + camera.GetRight() * 10.0f));
	}

	TEST_CASE("Editor camera: input routing through OnUpdate")
	{
		EditorCamera camera = MakeCamera();
		EditorCameraInput input;
		input.Orbit = true;
		input.MouseDelta = glm::vec2(-40.0f, 0.0f);
		camera.OnUpdate(1.0f / 60.0f, input);
		CHECK(Near(camera.GetYaw(), 10.0f));

		input = {};
		input.Look = true;
		input.Wheel = 1.0f; // RMB + wheel changes the fly speed, not the distance
		camera.SetFlySpeed(1.0f);
		camera.OnUpdate(1.0f / 60.0f, input);
		CHECK(Near(camera.GetFlySpeed(), 1.2f));
		CHECK(Near(camera.GetDistance(), 10.0f));

		input = {};
		input.Wheel = 2.0f;
		camera.OnUpdate(1.0f / 60.0f, input);
		CHECK(Near(camera.GetDistance(), 8.1f));
	}

	TEST_CASE("Editor camera: Frame fits bounds and AlignTo looks along an axis, with exact end states")
	{
		EditorCamera camera = MakeCamera();
		const AABB box(glm::vec3(4.0f, 0.0f, -1.0f), glm::vec3(6.0f, 2.0f, 1.0f));
		camera.Frame(box, true);
		CHECK(camera.IsTransitioning());
		for (int i = 0; i < 30; i++)
			camera.OnUpdate(1.0f / 60.0f, {});
		CHECK_FALSE(camera.IsTransitioning());
		CHECK(Near(camera.GetPivot(), glm::vec3(5.0f, 1.0f, 0.0f)));
		// The bounding sphere fits the vertical field of view with a 10 % margin.
		const float radius = glm::length(box.GetExtents());
		CHECK(Near(camera.GetDistance(), radius * 1.1f / std::sin(glm::radians(30.0f))));

		camera.AlignTo(glm::vec3(0.0f, -1.0f, 0.0f), false); // top view (pitch clamped just short of -90)
		CHECK(camera.GetPitch() < -89.0f);
		camera.AlignTo(glm::vec3(1.0f, 0.0f, 0.0f), true);
		camera.FinishTransition();
		CHECK(Near(camera.GetForward(), glm::vec3(1.0f, 0.0f, 0.0f)));
		CHECK(Near(camera.GetPivot(), glm::vec3(5.0f, 1.0f, 0.0f)));

		// User input ends a transition at its target.
		camera.Frame(AABB(glm::vec3(-1.0f), glm::vec3(1.0f)), true);
		EditorCameraInput input;
		input.Wheel = 1.0f;
		camera.OnUpdate(1.0f / 60.0f, input);
		CHECK_FALSE(camera.IsTransitioning());
		CHECK(Near(camera.GetPivot(), glm::vec3(0.0f)));

		// Invalid bounds are ignored.
		camera.Frame(AABB(), true);
		CHECK_FALSE(camera.IsTransitioning());
	}

	TEST_CASE("Editor camera: orthographic keeps the visible size and the ray direction")
	{
		EditorCamera camera = MakeCamera();
		const float halfHeight = 10.0f * std::tan(glm::radians(30.0f));
		camera.SetOrthographic(true);
		CHECK(Near(camera.GetOrthographicSize(), halfHeight));
		const Ray ray = camera.ScreenPointToRay(glm::vec2(400.0f, 0.0f));
		CHECK(Near(ray.Direction, camera.GetForward()));
		const glm::vec3 top = ray.GetPoint(*ray.Intersect(Plane::FromPointNormal(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f))));
		CHECK(Near(top, glm::vec3(0.0f, halfHeight, 0.0f)));
		camera.Dolly(1.0f);
		CHECK(Near(camera.GetOrthographicSize(), halfHeight * 0.9f));
		camera.SetOrthographic(false);
		CHECK(Near(camera.GetDistance(), 9.0f));
	}

	TEST_CASE("Editor camera: the gizmo projection matches the renderer's screen mapping and is conventional")
	{
		EditorCamera camera = MakeCamera();
		camera.SetRotation(-25.0f, 40.0f);
		const RenderCamera render = camera.GetRenderCamera();
		const glm::mat4 gizmo = camera.GetGizmoProjection();
		const glm::mat4 view = camera.GetViewMatrix();
		for (const glm::vec3& point : { glm::vec3(1.0f, 2.0f, -3.0f), glm::vec3(-2.0f, 0.5f, 1.0f), glm::vec3(0.0f) })
		{
			const glm::vec4 a = render.Projection * render.View * glm::vec4(point, 1.0f);
			const glm::vec4 b = gizmo * view * glm::vec4(point, 1.0f);
			const glm::vec2 renderNdc = glm::vec2(a) / a.w;
			const glm::vec2 gizmoNdc = glm::vec2(b) / b.w;
			CHECK(glm::length(renderNdc - gizmoNdc) <= 1e-4f);
		}
		// Conventional depth: in front of the camera z/w is in [0, 1], behind it clip w is negative.
		const glm::vec4 front = gizmo * view * glm::vec4(camera.GetPivot(), 1.0f);
		CHECK(front.z / front.w > 0.0f);
		CHECK(front.z / front.w < 1.0f);
		const glm::vec4 behind = gizmo * view * glm::vec4(camera.GetPosition() - camera.GetForward() * 5.0f, 1.0f);
		CHECK(behind.w < 0.0f);
		CHECK(behind.z < 0.001f);
		CHECK_FALSE(camera.WorldToScreen(camera.GetPosition() - camera.GetForward() * 5.0f).has_value());
	}

	TEST_CASE("Editor camera: ScreenPointToRay passes through the pixel's world point")
	{
		EditorCamera camera = MakeCamera();
		camera.SetRotation(-15.0f, -60.0f);
		camera.SetPivot(glm::vec3(2.0f, 1.0f, -3.0f));
		const glm::vec3 point(3.0f, 0.5f, -2.0f);
		const std::optional<glm::vec2> pixel = camera.WorldToScreen(point);
		REQUIRE(pixel);
		const Ray ray = camera.ScreenPointToRay(*pixel);
		const glm::vec3 toPoint = glm::normalize(point - ray.Origin);
		CHECK(Near(glm::normalize(ray.Direction), toPoint, 1e-4f));
	}

	TEST_CASE("Editor camera: non-finite values are ignored")
	{
		EditorCamera camera = MakeCamera();
		const float nan = std::numeric_limits<float>::quiet_NaN();
		camera.SetPivot(glm::vec3(nan));
		camera.SetDistance(nan);
		camera.SetRotation(nan, nan);
		camera.SetFieldOfView(nan);
		camera.Dolly(nan);
		camera.Fly(glm::vec3(nan), 1.0f, false);
		CHECK(Near(camera.GetPosition(), glm::vec3(0.0f, 0.0f, 10.0f)));
		camera.SetDistance(-5.0f);
		CHECK(camera.GetDistance() == EditorCamera::MinDistance);
		camera.SetViewportSize(0, 0); // ignored: keeps the last size
		CHECK(camera.GetViewportWidth() == 800);
	}
}
