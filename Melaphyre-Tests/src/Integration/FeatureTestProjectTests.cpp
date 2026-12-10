#include <doctest/doctest.h>

#include "Runtime/GameTestUtils.h"
#include "TestUtils.h"

#include "Export/GameExporter.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/Reflection.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

// The FeatureTest project (Projects/FeatureTest, Docs/Architecture.md §6): every user-facing component
// appears in its scene, and the exported game passes its own tests. Running the project itself
// (`Melaphyre-Runtime --project Projects/FeatureTest/FeatureTest.mproj --test --headless`) is a suite of
// Scripts/test.py and CTest.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	const std::filesystem::path FeatureTestDirectory = std::filesystem::path(MP_SOURCE_DIR) / "Projects" / "FeatureTest";

#if defined(MP_HAS_DOTNET)
	constexpr bool DotNetSupported = true;
#else
	constexpr bool DotNetSupported = false;
#endif

	std::string JoinLines(const std::vector<std::string>& lines)
	{
		std::string text;
		for (const std::string& line : lines)
			text += line + "\n";
		return text;
	}

}

TEST_SUITE("Integration")
{
	TEST_CASE("FeatureTest: every registered user-facing component appears in the scene")
	{
		const std::filesystem::path scene = FeatureTestDirectory / "Assets" / "Scenes" / "FeatureTest.scene";
		Result<std::string> text = FileSystem::ReadText(scene);
		REQUIRE_MESSAGE(text.IsOk(), (text.IsOk() ? std::string() : text.GetError()));

		std::set<std::string> used;
		const YAML::Node root = YAML::Load(*text);
		REQUIRE(root["Entities"].IsSequence());
		for (const YAML::Node& entity : root["Entities"])
		{
			for (const auto& entry : entity)
				used.insert(entry.first.Scalar());
		}

		const std::vector<const ComponentInfo*>& components = ComponentRegistry::GetAll();
		REQUIRE_FALSE(components.empty());
		for (const ComponentInfo* component : components)
		{
			if (component->HasFlag(ComponentFlags::Hidden))
				continue;
			INFO("add an entity with a " << component->Name << " component to " << scene.string());
			CHECK(used.contains(component->Name));
		}
	}
}

TEST_SUITE("FeatureTest")
{
	// Builds the project's C# plugin, so it needs .NET support (skipped otherwise, like the C# plugin tests).
	TEST_CASE("FeatureTest: the exported game passes its tests" * doctest::skip(!DotNetSupported))
	{
		Result<Ref<Project>> project = Project::Load(FeatureTestDirectory);
		REQUIRE_MESSAGE(project.IsOk(), (project.IsOk() ? std::string() : project.GetError()));
		TemporaryDirectory output("MelaphyreFeatureTestExport");

		ExportOptions options;
		options.OutputDirectory = output / "FeatureTest";
		options.Configuration = ExportConfiguration::Debug;
		options.RuntimeDirectory = GetRuntimeExecutable().parent_path();
		options.VerifyFrames = 60;
		// The plugin runs on the .NET runtime that came with the game.
		options.BundleDotNet = true;
		ExportFailure failure;
		Result<ExportReport> report = GameExporter::Export(**project, options, &failure);
		REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError() + "\n" + failure.Log));
		CHECK(report->Plugins == std::vector<std::string>{ "FeatureTestPlugin" });
		CHECK(FileSystem::Exists(output / "FeatureTest" / "DotNet" / "Melaphyre.ScriptCore.dll"));
		CHECK(FileSystem::Exists(output / "FeatureTest" / "Game" / "Library" / "Plugins" / "FeatureTestPlugin" / "FeatureTestPlugin.dll"));
		REQUIRE_FALSE(report->DotNetVersion.empty());
		const std::filesystem::path bundled = output / "FeatureTest" / "DotNet" / DotNetHost::BundledRuntimeFolder;
		CHECK(FileSystem::IsDirectory(bundled / "shared" / "Microsoft.NETCore.App" / report->DotNetVersion));
		CHECK(FileSystem::IsDirectory(bundled / "host" / "fxr" / report->DotNetVersion));
		REQUIRE(report->Verification.has_value());
		REQUIRE(report->Verification->Run.Log.has_value());
		const std::vector<std::string>& log = *report->Verification->Run.Log;
		const auto usesBundle = [&bundled](const std::string& line) { return line.find("C# plugin host started") != std::string::npos && line.find(FileSystem::ToUTF8(bundled / "host")) != std::string::npos; };
		CHECK(std::any_of(log.begin(), log.end(), usesBundle));
		INFO(JoinLines(report->Verification->Run.Output));
		INFO(JoinLines(report->Verification->Problems));
		CHECK(report->Verification->Passed);
		REQUIRE(report->Verification->Report.has_value());
		CHECK(report->Verification->Report->StartSceneLoaded);
		CHECK(report->Verification->Report->Frames == 60);

		// The whole FeatureTest, with every Lua API member, from the exported folder (runtime asset mode,
		// prebuilt plugin).
		GameRunOptions runOptions;
		runOptions.Timeout = std::chrono::seconds(600);
		Result<GameRunResult> run = GameExporter::RunGame(report->Executable, { "--test", "--headless", "--api-coverage" }, runOptions);
		REQUIRE(run.IsOk());
		INFO(JoinLines(run->Output));
		CHECK(run->ExitCode == 0);
		CHECK_FALSE(run->TimedOut);
	}
}
