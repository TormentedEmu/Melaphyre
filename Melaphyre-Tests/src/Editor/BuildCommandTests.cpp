#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Runtime/GameTestUtils.h"

#include "Export/GameExporter.h"

#include "Melaphyre/Core/FileSystem.h"

// build.export and build.run through the command registry: a project exported to a temporary folder,
// verified headless and started again; the folder safety rules and the failure reports.

using namespace Melaphyre;

namespace {

	std::string PathText(const std::filesystem::path& path)
	{
		return path.generic_string();
	}

	bool LogContains(const Json& log, std::string_view fragment)
	{
		for (const Json& line : log)
		{
			if (line.is_string() && line.get<std::string>().find(fragment) != std::string::npos)
				return true;
		}
		return false;
	}

	Json ExportParams(const std::filesystem::path& output, int verifyFrames = 10)
	{
		return Json{ { "outputDir", PathText(output) }, { "runtimeDirectory", PathText(Tests::GetRuntimeExecutable().parent_path()) }, { "verifyFrames", verifyFrames } };
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: build.export exports and verifies the project, build.run starts the export")
	{
		Tests::EditorFixture fixture(true, "3DStarter");
		fixture.CreateEntity(Json{ { "name", "Crate" }, { "preset", "Cube" } });
		fixture.Call("scene.save");
		Tests::TemporaryDirectory output("MelaphyreBuildCommand");
		const std::filesystem::path target = output / "Game Build";

		const Json report = fixture.Call("build.export", ExportParams(target));
		CHECK(report["outputDir"] == PathText(target));
		CHECK(FileSystem::Exists(target / GameExporter::MarkerFileName));
		CHECK(FileSystem::Exists(target / "Game" / "Assets" / "Scenes" / "Main.scene"));
		REQUIRE(report["verification"].is_object());
		CHECK(report["verification"]["passed"] == true);
		CHECK(report["verification"]["frames"] == 10);
		CHECK(report["sizeBytes"].get<uint64_t>() > 0);

		// build.run defaults to that export.
		const Json run = fixture.Call("build.run", Json{ { "args", Json::array({ "--headless", "--frames", "3" }) }, { "wait", true }, { "timeoutSeconds", 300 } });
		CHECK(run["executable"] == report["executable"]);
		CHECK(run["exitCode"] == 0);
		CHECK(run["timedOut"] == false);
		CHECK(LogContains(run["output"], "Starting scene 'Main'"));

		// Exporting again into the marked folder works; clean empties it first.
		Json again = ExportParams(target, 2);
		again["clean"] = true;
		again["verify"] = false;
		CHECK(fixture.Call("build.export", again)["verification"].is_null());
	}

	TEST_CASE("Editor: build.export refuses unsafe folders and reports failed builds and verifications")
	{
		Tests::EditorFixture fixture;
		Tests::TemporaryDirectory output("MelaphyreBuildCommand");

		fixture.Fail("build.export", Json{ { "outputDir", "relative/folder" } }, ErrorCode::InvalidParams);
		fixture.Fail("build.export", ExportParams(fixture.GetProjectDirectory() / "Build"), ErrorCode::NotAllowed);
		REQUIRE(FileSystem::CreateDirectories(output / "Occupied").IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(output / "Occupied" / "notes.txt", "user data").IsOk());
		fixture.Fail("build.export", ExportParams(output / "Occupied"), ErrorCode::NotAllowed);
		CHECK(FileSystem::Exists(output / "Occupied" / "notes.txt")); // never touched

		Json noRuntime = ExportParams(output / "NoRuntime");
		noRuntime["runtimeDirectory"] = PathText(output.GetPath());
		const CommandError missing = fixture.Fail("build.export", noRuntime, ErrorCode::BuildFailed);
		CHECK(missing.Data.contains("step"));

		// A game whose scripts fail its headless run.
		fixture.WriteAsset("Assets/Scripts/Faulty.lua", "local Faulty = {}\nfunction Faulty:OnUpdate(dt) error(\"deliberate fault\") end\nreturn Faulty\n");
		fixture.CreateEntity(Json{ { "name", "Broken" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ "Broken" }) }, { "script", "Assets/Scripts/Faulty.lua" } });
		fixture.Call("scene.save");
		const CommandError failed = fixture.Fail("build.export", ExportParams(output / "Faulty", 5), ErrorCode::BuildVerificationFailed);
		CHECK(failed.Data["exitCode"] != 0);
		CHECK(LogContains(failed.Data["log"], "deliberate fault"));

		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Fail("build.export", ExportParams(output / "Playing"), ErrorCode::WrongPlayMode);
		fixture.Call("play.stop");
	}

	TEST_CASE("Editor: build.run starts exported games only")
	{
		Tests::EditorFixture fixture;
		Tests::TemporaryDirectory folder("MelaphyreBuildCommand");
		fixture.Fail("build.run", Json::object(), ErrorCode::NotFound); // nothing exported yet
		fixture.Fail("build.run", Json{ { "executable", PathText(folder / "Missing.exe") } }, ErrorCode::NotFound);
		// Any other program is refused, even when it exists.
		fixture.Fail("build.run", Json{ { "executable", PathText(Tests::GetRuntimeExecutable()) } }, ErrorCode::NotAllowed);
		fixture.Fail("build.run", Json{ { "executable", "relative.exe" } }, ErrorCode::InvalidValue);
	}
}
