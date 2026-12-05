#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Editor/NotificationCenter.h"

// Toast notifications (Docs/Design/Editor.md §19, §25.1): lifetimes with a fixed time step, hover
// pause, the visible limit, and editor.notify.

using namespace Melaphyre;

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: notifications expire by severity, pause while hovered and keep five")
	{
		NotificationCenter center;
		const uint64_t info = center.Post({ NotificationSeverity::Info, "Saved", "Main.scene", 0.0f, {}, false });
		const uint64_t error = center.Post({ NotificationSeverity::Error, "Build failed", "see the console", 0.0f, {}, false });
		const uint64_t custom = center.Post({ NotificationSeverity::Warning, "", "short", 1.0f, {}, false });
		REQUIRE(center.GetActive().size() == 3);
		CHECK(center.GetActive()[0].Duration == 4.0f);
		CHECK(center.GetActive()[1].Duration == 0.0f); // errors stay
		CHECK(center.GetActive()[2].Duration == 1.0f);

		center.SetHovered(info, true);
		for (int i = 0; i < 60 * 5; i++)
			center.Update(1.0f / 60.0f);
		// The custom one expired after 1 s, the hovered info toast did not age, the error stays.
		REQUIRE(center.GetActive().size() == 2);
		CHECK(center.GetActive()[0].ID == info);
		CHECK(center.GetActive()[1].ID == error);
		CHECK(center.GetActive()[0].Age == 0.0f);
		center.SetHovered(info, false);
		for (int i = 0; i < 60 * 5; i++)
			center.Update(1.0f / 60.0f);
		REQUIRE(center.GetActive().size() == 1);
		CHECK(center.GetActive()[0].ID == error);
		CHECK(NotificationCenter::GetOpacity(center.GetActive()[0]) == 1.0f);

		center.Dismiss(error);
		CHECK(center.GetActive().empty());
		static_cast<void>(custom);

		// Oldest first out beyond the limit.
		for (int i = 0; i < 7; i++)
			center.Post({ NotificationSeverity::Info, "", std::to_string(i), 0.0f, {}, false });
		REQUIRE(center.GetActive().size() == NotificationCenter::MaxVisible);
		CHECK(center.GetActive().front().Specification.Message == "2");
		const uint64_t version = center.GetVersion();
		center.Update(std::numeric_limits<float>::quiet_NaN()); // ignored
		CHECK(center.GetVersion() == version);
		center.DismissAll();
		CHECK(center.GetActive().empty());
	}

	TEST_CASE("Editor: editor.notify posts a toast and logs it")
	{
		Tests::EditorFixture fixture(false);
		fixture.Call("editor.notify", Json{ { "message", "Level built" }, { "title", "Agent" }, { "severity", "success" }, { "durationSeconds", 2 } });
		const auto& active = fixture.GetEditor().GetNotifications().GetActive();
		REQUIRE(active.size() == 1);
		CHECK(active[0].Specification.Severity == NotificationSeverity::Success);
		CHECK(active[0].Specification.Title == "Agent");
		CHECK(active[0].Duration == 2.0f);
		fixture.Fail("editor.notify", Json{ { "message", "x" }, { "durationSeconds", 100 } }, ErrorCode::InvalidParams);
	}
}
