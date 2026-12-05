#include <doctest/doctest.h>

#include "Runtime/GameTestUtils.h"
#include "TestUtils.h"

#include "Commands/JsonSchema.h"
#include "Export/ExportJson.h"
#include "Export/GameExporter.h"
#include "Melaphyre/Asset/AssetRegistry.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"

#include <algorithm>
#include <string>
#include <vector>

// Game export (Melaphyre-Editor/src/Export, Docs/Design/RemoteControl.md §5.14): the structure with a
// stand-in engine build, the safety rules for output folders, and end to end with the real runtime.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr std::string_view SceneWithMaterial = R"(FileVersion: 1
Scene: Main
Entities:
  - Entity: 1001
    EntityInfo: { Name: Main Camera, Tag: MainCamera }
    Transform: { Translation: [0, 1, 5] }
    Camera: { Primary: true }
  - Entity: 1002
    EntityInfo: { Name: Crate }
    MeshRenderer: { Mesh: Builtin/Cube, Materials: [Assets/Materials/Red.mat] }
    Script:
      Scripts:
        - { Script: !asset Assets/Scripts/Check.lua, Properties: { } }
)";

	// Checks what the exported game can load, then quits with the number of problems.
	constexpr std::string_view CheckScript = R"(local Check = {}
function Check:OnStart() self.frames = 0 end
function Check:OnUpdate(dt)
	self.frames = self.frames + 1
	if self.frames < 3 then return end
	local failures = 0
	local material = Assets.Load("Assets/Materials/Red.mat")
	if not material or math.abs(material.baseColor.r - 1) > 1e-4 or math.abs(material.baseColor.g) > 1e-4 then failures = failures + 1 end
	local helper = require("Scripts.Helper")
	if helper.Answer() ~= 42 then failures = failures + 1 end
	if Scene.name ~= "Main" then failures = failures + 1 end
	Application.Quit(failures)
end
return Check
)";

	constexpr std::string_view HelperModule = R"(local Helper = {}
function Helper.Answer() return 42 end
return Helper
)";

	constexpr std::string_view RedMaterial = "FileVersion: 1\nMaterial:\n  BaseColor: [1, 0, 0, 1]\n  Roughness: 0.5\n";

	void WriteSmallGame(const TestGameProject& project)
	{
		project.Write("Assets/Scenes/Main.scene", SceneWithMaterial);
		project.Write("Assets/Scripts/Check.lua", CheckScript);
		project.Write("Assets/Scripts/Helper.lua", HelperModule);
		project.Write("Assets/Materials/Red.mat", RedMaterial);
	}

	Ref<Project> LoadProject(const TestGameProject& project)
	{
		Result<Ref<Project>> loaded = Project::Load(project.GetDirectory());
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? std::string() : loaded.GetError()));
		return *loaded;
	}

	// A stand-in engine build: a fake runtime, resources (with editor resources) and a shared library.
	struct FakeEngineBuild
	{
		TemporaryDirectory Directory{ "MelaphyreFakeBuild" };

		FakeEngineBuild()
		{
			Write(GameExporter::GetRuntimeFileName(), "runtime");
			Write("Resources/Fonts/Inter/Inter.ttf", "font");
			Write("Resources/Editor/Fonts/Icons.ttf", "editor font");
#if defined(MP_PLATFORM_WINDOWS)
			Write("helper.dll", "library");
#elif defined(MP_PLATFORM_MACOS)
			Write("libhelper.dylib", "library");
#else
			Write("libhelper.so", "library");
#endif
			Write("notes.txt", "not shipped");
		}

		void Write(std::string_view relative, std::string_view text) const
		{
			const std::filesystem::path path = Directory / FileSystem::FromUTF8(relative);
			REQUIRE(FileSystem::CreateDirectories(path.parent_path()).IsOk());
			REQUIRE(FileSystem::WriteText(path, text).IsOk());
		}
	};

	ExportOptions FakeBuildOptions(const FakeEngineBuild& build, const std::filesystem::path& output)
	{
		ExportOptions options;
		options.OutputDirectory = output;
		options.RuntimeDirectory = build.Directory.GetPath();
		options.Verify = false;
		return options;
	}

	std::vector<std::filesystem::path> ListFiles(const std::filesystem::path& directory)
	{
		std::vector<std::filesystem::path> files;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
		{
			if (entry.is_regular_file())
				files.push_back(entry.path().lexically_relative(directory));
		}
		std::sort(files.begin(), files.end());
		return files;
	}

	bool LogContains(const std::vector<std::string>& lines, std::string_view text)
	{
		for (const std::string& line : lines)
		{
			if (line.find(text) != std::string::npos)
				return true;
		}
		return false;
	}

	std::string JoinLines(const std::vector<std::string>& lines)
	{
		std::string text;
		for (const std::string& line : lines)
			text += line + "\n";
		return text;
	}

}

TEST_SUITE("Export")
{
	TEST_CASE("Export: executable names are safe on every file system")
	{
#if defined(MP_PLATFORM_WINDOWS)
		const std::string suffix = ".exe";
#else
		const std::string suffix;
#endif
		CHECK(GameExporter::GetExecutableName("Space Rocks") == "Space Rocks" + suffix);
		CHECK(GameExporter::GetExecutableName("A/B:C*D?") == "A_B_C_D_" + suffix);
		CHECK(GameExporter::GetExecutableName("  .Hidden.  ") == "Hidden" + suffix);
		CHECK(GameExporter::GetExecutableName("") == "Game_" + suffix);
		CHECK(GameExporter::GetExecutableName("...") == "Game_" + suffix);
		CHECK(GameExporter::GetExecutableName("con") == "con_" + suffix);
		CHECK(GameExporter::GetExecutableName("COM1.game") == "COM1_.game" + suffix);
		CHECK(GameExporter::GetExecutableName("resources") == "resources_" + suffix);
		CHECK(GameExporter::GetExecutableName("Caf\xC3\xA9") == "Caf\xC3\xA9" + suffix);
		CHECK(GameExporter::GetExecutableName(std::string("Tab\tName")) == "Tab_Name" + suffix);
	}

	TEST_CASE("Export: configuration names round-trip")
	{
		for (ExportConfiguration configuration : { ExportConfiguration::Dist, ExportConfiguration::Release, ExportConfiguration::Debug })
			CHECK(ExportConfigurationFromString(ExportConfigurationToString(configuration)) == configuration);
		CHECK_FALSE(ExportConfigurationFromString("dist").has_value());
		CHECK(ExportErrorKindToString(ExportErrorKind::NotAllowed) == "NotAllowed");
	}

	TEST_CASE("Export: build.export parameters become options and reports become its result")
	{
		const Schema schema = ExportJson::ParameterSchema();
		CHECK(SchemaValidator::CheckSubset(schema.ToJson()).empty());
		CHECK(SchemaValidator::Validate(schema.ToJson(), Json{ { "outputDir", "C:/Games/Out" } }).empty());
		CHECK_FALSE(SchemaValidator::Validate(schema.ToJson(), Json{ { "outputDir", "C:/Games/Out" }, { "verifyFrames", 0 } }).empty());

#if defined(MP_PLATFORM_WINDOWS)
		const std::string absolute = "C:/Games/Space Rocks";
#else
		const std::string absolute = "/tmp/Space Rocks";
#endif
		Result<ExportOptions> defaults = ExportJson::ParseOptions(Json{ { "outputDir", absolute } });
		REQUIRE(defaults.IsOk());
		CHECK(defaults->OutputDirectory == FileSystem::FromUTF8(absolute));
		CHECK(defaults->Configuration == ExportConfiguration::Dist);
		CHECK_FALSE(defaults->Clean);
		CHECK(defaults->Verify);
		CHECK(defaults->VerifyFrames == 120);
		Result<ExportOptions> given = ExportJson::ParseOptions(Json{ { "outputDir", absolute }, { "configuration", "Release" }, { "clean", true }, { "verify", false }, { "verifyFrames", 30 } });
		REQUIRE(given.IsOk());
		CHECK(given->Configuration == ExportConfiguration::Release);
		CHECK(given->Clean);
		CHECK_FALSE(given->Verify);
		CHECK(given->VerifyFrames == 30);
		for (const Json& invalid : { Json::array(), Json{ { "outputDir", "relative/folder" } }, Json{ { "outputDir", absolute }, { "configuration", "Debug" } }, Json{ { "outputDir", absolute }, { "verifyFrames", 10001 } }, Json{ { "outputDir", absolute }, { "clean", "yes" } }, Json::object() })
		{
			INFO(JsonUtils::Dump(invalid));
			CHECK(ExportJson::ParseOptions(invalid).IsError());
		}

		ExportReport report;
		report.Executable = FileSystem::FromUTF8(absolute) / "Space Rocks.exe";
		report.OutputDirectory = FileSystem::FromUTF8(absolute);
		report.SizeBytes = 1234;
		report.FileCount = 7;
		report.DurationSeconds = 2.5;
		report.Plugins = { "Gameplay" };
		const Json unverified = ExportJson::Report(report);
		CHECK(unverified["executable"] == absolute + "/Space Rocks.exe");
		CHECK(unverified["sizeBytes"] == 1234);
		CHECK(unverified["fileCount"] == 7);
		CHECK(unverified["configuration"] == "Dist");
		CHECK(unverified["plugins"] == Json::array({ "Gameplay" }));
		CHECK(unverified["verification"].is_null());

		ExportVerification verification;
		verification.Passed = false;
		verification.Frames = 30;
		verification.Run.ExitCode = 3;
		verification.Run.Log = { "line one", "line two" };
		report.Verification = verification;
		const Json verified = ExportJson::Report(report);
		CHECK(verified["verification"]["passed"] == false);
		CHECK(verified["verification"]["exitCode"] == 3);
		CHECK(verified["verification"]["log"].size() == 2);
		CHECK(ExportJson::VerificationData(verification)["exitCode"] == 3);

		ExportFailure failure;
		failure.Kind = ExportErrorKind::BuildFailed;
		failure.Step = "plugins";
		failure.Log = "error CS1002";
		const Json data = ExportJson::FailureData(failure, "the plugin 'Gameplay' did not build");
		CHECK(data["step"] == "plugins");
		CHECK(data["detail"] == "the plugin 'Gameplay' did not build");
		CHECK(data["log"] == "error CS1002");
		CHECK_FALSE(data.contains("path"));
	}

	TEST_CASE("Export: the game folder has the runtime, resources, project, assets and registry")
	{
		TestGameProject project("Space Rocks");
		WriteSmallGame(project);
		FakeEngineBuild build;
		TemporaryDirectory output("MelaphyreExport");
		const std::filesystem::path target = output / "Build";

		std::vector<std::string> steps;
		ExportOptions options = FakeBuildOptions(build, target);
		auto recordStep = [&steps](std::string_view step, float progress) {
			CHECK(progress >= 0.0f);
			CHECK(progress <= 1.0f);
			if (steps.empty() || steps.back() != step)
				steps.emplace_back(step);
		};
		options.OnProgress = recordStep;
		ExportFailure failure;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options, &failure);
		REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
		CHECK(failure.Kind == ExportErrorKind::None);
		CHECK(steps == std::vector<std::string>{ "validate", "prepare", "runtime", "resources", "project", "assets", "registry", "plugins", "verify" });

		CHECK(report->Executable == target / GameExporter::GetExecutableName("Space Rocks"));
		CHECK(FileSystem::ReadText(report->Executable).ValueOr(std::string()) == "runtime");
		CHECK_FALSE(report->Verification.has_value());
		CHECK(report->Plugins.empty());
		CHECK(report->Configuration == ExportConfiguration::Dist);

		const std::vector<std::filesystem::path> files = ListFiles(target);
		auto has = [&files](std::string_view relative) { return std::find(files.begin(), files.end(), std::filesystem::path(FileSystem::FromUTF8(relative)).make_preferred()) != files.end(); };
		CHECK(has(GameExporter::MarkerFileName));
		CHECK(has("Resources/Fonts/Inter/Inter.ttf"));
		CHECK_FALSE(has("Resources/Editor/Fonts/Icons.ttf"));
		CHECK_FALSE(has("notes.txt"));
#if defined(MP_PLATFORM_WINDOWS)
		CHECK(has("helper.dll"));
#elif defined(MP_PLATFORM_MACOS)
		CHECK(has("libhelper.dylib"));
#else
		CHECK(has("libhelper.so"));
#endif
		CHECK(has("Game/Game.mproj"));
		CHECK(has("Game/AssetRegistry.yaml"));
		CHECK(has("Game/Assets/Scenes/Main.scene"));
		CHECK(has("Game/Assets/Scripts/Check.lua"));
		CHECK(has("Game/Assets/Materials/Red.mat"));
		CHECK_FALSE(has("DotNet/Melaphyre.ScriptCore.dll"));
		for (const std::filesystem::path& file : files)
		{
			INFO(file.string());
			CHECK(file.extension() != ".meta");
		}
		CHECK(report->FileCount == files.size());
		CHECK(report->SizeBytes > 0);

		// The registry lists the assets by path (the runtime reads it instead of .meta files).
		Result<AssetRegistry> registry = AssetRegistry::LoadFromFile(target / "Game" / "AssetRegistry.yaml");
		REQUIRE(registry.IsOk());
		for (std::string_view path : { "Assets/Scenes/Main.scene", "Assets/Scripts/Check.lua", "Assets/Scripts/Helper.lua", "Assets/Materials/Red.mat" })
		{
			INFO(path);
			CHECK(registry->FindByExactPath(path) != nullptr);
		}
		const std::string marker = FileSystem::ReadText(target / GameExporter::MarkerFileName).ValueOr(std::string());
		CHECK(marker.find("Game: Space Rocks") != std::string::npos);
	}

	TEST_CASE("Export: the open asset database provides the registry and the build is found by configuration")
	{
		TestGameProject project;
		WriteSmallGame(project);
		const Ref<Project> loaded = LoadProject(project);
		EditorAssetManagerSpecification specification;
		specification.ProjectDirectory = loaded->GetProjectDirectory();
		specification.WatchFiles = false;
		EditorAssetManager assets(specification);
		assets.Scan();

		FakeEngineBuild build;
		TemporaryDirectory output("MelaphyreExport");
		ExportOptions options = FakeBuildOptions(build, output / "Build");
		options.Assets = &assets;
		REQUIRE(GameExporter::Export(*loaded, options).IsOk());
		Result<AssetRegistry> registry = AssetRegistry::LoadFromFile(output / "Build" / "Game" / "AssetRegistry.yaml");
		REQUIRE(registry.IsOk());
		CHECK(registry->GetRecordCount() == assets.GetRegistry().GetRecordCount());
		CHECK(registry->FindByExactPath("Assets/Materials/Red.mat") != nullptr);

		// The tests run from bin/<Configuration>/, next to the runtime of the same configuration.
		const std::filesystem::path testDirectory = GetRuntimeExecutable().parent_path();
		const std::optional<ExportConfiguration> configuration = ExportConfigurationFromString(FileSystem::ToUTF8(testDirectory.filename()));
		REQUIRE(configuration.has_value());
		Result<std::filesystem::path> found = GameExporter::FindRuntimeDirectory(*configuration);
		REQUIRE(found.IsOk());
		CHECK(std::filesystem::equivalent(*found, testDirectory));
		for (ExportConfiguration other : { ExportConfiguration::Dist, ExportConfiguration::Release, ExportConfiguration::Debug })
		{
			Result<std::filesystem::path> directory = GameExporter::FindRuntimeDirectory(other);
			if (directory.IsOk())
				CHECK(FileSystem::Exists(*directory / GameExporter::GetRuntimeFileName()));
			else
				CHECK(directory.GetError().find("python Scripts/build.py --config") != std::string::npos);
		}
	}

	TEST_CASE("Export: output folders inside the project, around it or not made by an export are refused")
	{
		TestGameProject project;
		WriteSmallGame(project);
		const Ref<Project> loaded = LoadProject(project);
		FakeEngineBuild build;
		TemporaryDirectory output("MelaphyreExport");

		auto expectRefused = [&](const std::filesystem::path& target, ExportErrorKind kind, std::string_view fragment) {
			ExportFailure failure;
			Result<ExportReport> report = GameExporter::Export(*loaded, FakeBuildOptions(build, target), &failure);
			REQUIRE(report.IsError());
			INFO(report.GetError());
			CHECK(report.GetError().find(fragment) != std::string::npos);
			CHECK(failure.Kind == kind);
		};

		expectRefused(project.GetDirectory() / "Build", ExportErrorKind::NotAllowed, "is inside the project");
		expectRefused(project.GetDirectory(), ExportErrorKind::NotAllowed, "is inside the project");
		expectRefused(project.GetDirectory().parent_path(), ExportErrorKind::NotAllowed, "contains the project");
		CHECK_FALSE(FileSystem::Exists(project.GetDirectory() / "Build"));

		// A folder with files of its own is never written to or cleaned.
		const std::filesystem::path foreign = output / "Documents";
		REQUIRE(FileSystem::CreateDirectories(foreign).IsOk());
		REQUIRE(FileSystem::WriteText(foreign / "letter.txt", "keep me").IsOk());
		expectRefused(foreign, ExportErrorKind::NotAllowed, "holds no earlier export");
		ExportOptions cleanOptions = FakeBuildOptions(build, foreign);
		cleanOptions.Clean = true;
		ExportFailure failure;
		CHECK(GameExporter::Export(*loaded, cleanOptions, &failure).IsError());
		CHECK(failure.Kind == ExportErrorKind::NotAllowed);
		CHECK(failure.Step == "prepare");
		CHECK(ListFiles(foreign) == std::vector<std::filesystem::path>{ "letter.txt" });

		const std::filesystem::path file = output / "file.bin";
		REQUIRE(FileSystem::WriteText(file, "x").IsOk());
		expectRefused(file, ExportErrorKind::NotAllowed, "is a file");

		// The engine build must be complete, and verification frames in range.
		ExportOptions missingRuntime = FakeBuildOptions(build, output / "A");
		missingRuntime.RuntimeDirectory = output / "NoBuild";
		CHECK(GameExporter::Export(*loaded, missingRuntime, &failure).IsError());
		CHECK(failure.Kind == ExportErrorKind::BuildFailed);
		ExportOptions frames = FakeBuildOptions(build, output / "B");
		frames.Verify = true;
		frames.VerifyFrames = 0;
		CHECK(GameExporter::Export(*loaded, frames, &failure).IsError());
		CHECK(failure.Kind == ExportErrorKind::NotAllowed);
		frames.VerifyFrames = GameExporter::MaxVerifyFrames + 1;
		CHECK(GameExporter::Export(*loaded, frames, &failure).IsError());
		CHECK_FALSE(FileSystem::Exists(output / "A"));
		CHECK_FALSE(FileSystem::Exists(output / "B"));

		// C# plugins need an engine build with .NET support (the stand-in has no DotNet folder).
		project.Write("Plugins/Gameplay/Gameplay.csproj", "<Project Sdk=\"Microsoft.NET.Sdk\" />\n");
		CHECK(GameExporter::Export(*loaded, FakeBuildOptions(build, output / "C"), &failure).IsError());
		CHECK(failure.Kind == ExportErrorKind::BuildFailed);
		CHECK(failure.Step == "validate");
	}

	TEST_CASE("Export: exporting again updates a previous export and Clean removes stale files")
	{
		TestGameProject project;
		WriteSmallGame(project);
		const Ref<Project> loaded = LoadProject(project);
		FakeEngineBuild build;
		TemporaryDirectory output("MelaphyreExport");
		const std::filesystem::path target = output / "Build";

		REQUIRE(GameExporter::Export(*loaded, FakeBuildOptions(build, target)).IsOk());
		const std::filesystem::path stale = target / "Game" / "Assets" / "Old.lua";
		REQUIRE(FileSystem::WriteText(stale, "return {}").IsOk());

		project.Write("Assets/Scripts/New.lua", "return {}\n");
		REQUIRE(GameExporter::Export(*loaded, FakeBuildOptions(build, target)).IsOk());
		CHECK(FileSystem::Exists(target / "Game" / "Assets" / "Scripts" / "New.lua"));
		CHECK(FileSystem::Exists(stale));

		ExportOptions clean = FakeBuildOptions(build, target);
		clean.Clean = true;
		REQUIRE(GameExporter::Export(*loaded, clean).IsOk());
		CHECK_FALSE(FileSystem::Exists(stale));
		CHECK(FileSystem::Exists(target / "Game" / "Assets" / "Scripts" / "New.lua"));
		CHECK(FileSystem::Exists(target / GameExporter::MarkerFileName));
	}

	TEST_CASE("Export: a cancelled export stops and says so")
	{
		TestGameProject project;
		WriteSmallGame(project);
		FakeEngineBuild build;
		TemporaryDirectory output("MelaphyreExport");
		ExportOptions options = FakeBuildOptions(build, output / "Build");
		int polls = 0;
		auto cancelAfterPreparing = [&polls] { return ++polls > 3; };
		options.IsCancelled = cancelAfterPreparing;
		ExportFailure failure;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options, &failure);
		REQUIRE(report.IsError());
		CHECK(failure.Kind == ExportErrorKind::Cancelled);
		CHECK(report.GetError() == "the export was cancelled");
	}

	TEST_CASE("Export: an exported game runs headless from its own folder")
	{
		TestGameProject project("Small Game");
		WriteSmallGame(project);
		TemporaryDirectory output("MelaphyreExport");
		const std::filesystem::path target = output / "Small Game Build";

		ExportOptions options;
		options.OutputDirectory = target;
		options.Configuration = ExportConfiguration::Debug;
		options.RuntimeDirectory = GetRuntimeExecutable().parent_path();
		options.VerifyFrames = 30;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options);
		REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
		REQUIRE(report->Verification.has_value());
		const ExportVerification& verification = *report->Verification;
		INFO(JoinLines(verification.Run.Log));
		CHECK(verification.Passed);
		CHECK(verification.Run.ExitCode == 0);
		CHECK(verification.Frames == 30);
		// The game quits itself after its checks (frame 3): the verification run ends there.
		CHECK(LogContains(verification.Run.Log, "Application.Quit(0) was called"));
		CHECK(LogContains(verification.Run.Log, "Starting scene 'Main'"));
		CHECK(FileSystem::Exists(target / "Resources" / "Fonts"));
		CHECK_FALSE(FileSystem::Exists(target / "Resources" / "Editor"));

		// A test run of the exported game reports through its exit code; the runtime never writes .meta files.
		Result<GameRunResult> run = GameExporter::RunGame(report->Executable, { "--test", "--headless" }, std::chrono::seconds(300));
		REQUIRE(run.IsOk());
		INFO(JoinLines(run->Log));
		CHECK(run->ExitCode == 0);
		CHECK(LogContains(run->Log, "Test run finished: 0 failure(s)"));
		for (const std::filesystem::path& file : ListFiles(target))
		{
			INFO(file.string());
			CHECK(file.extension() != ".meta");
		}
	}

	TEST_CASE("Export: verification reports a game that fails")
	{
		TestGameProject project;
		project.Write("Assets/Scripts/Faulty.lua", "local Faulty = {}\nfunction Faulty:OnUpdate(dt) error(\"deliberate fault\") end\nreturn Faulty\n");
		project.WriteScriptScene("Main", "Assets/Scripts/Faulty.lua");
		TemporaryDirectory output("MelaphyreExport");

		ExportOptions options;
		options.OutputDirectory = output / "Build";
		options.Configuration = ExportConfiguration::Debug;
		options.RuntimeDirectory = GetRuntimeExecutable().parent_path();
		options.VerifyFrames = 5;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options);
		REQUIRE(report.IsOk());
		REQUIRE(report->Verification.has_value());
		CHECK_FALSE(report->Verification->Passed);
		CHECK(report->Verification->Run.ExitCode == 1);
		CHECK(LogContains(report->Verification->Run.Log, "deliberate fault"));

		CHECK(GameExporter::RunGame(output / "Missing.exe", {}, std::chrono::seconds(10)).IsError());
	}
}
