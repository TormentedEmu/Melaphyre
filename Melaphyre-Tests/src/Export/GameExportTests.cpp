#include <doctest/doctest.h>

#include "Runtime/GameTestUtils.h"
#include "TestUtils.h"

#include "Commands/JsonSchema.h"
#include "Export/ExportJson.h"
#include "Export/GameExporter.h"
#include "Melaphyre/Asset/AssetRegistry.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/BuildInfo.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <algorithm>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

// Game export (Melaphyre-Editor/src/Export, Docs/Design/RemoteControl.md §5.14): the structure with a
// stand-in engine build, the safety rules for output folders, the runtime's build identity, and end to
// end with the real runtime (verification has to prove the game ran).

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

	// The frame on which the check script quits: after the verification runs in these tests (30 frames).
	constexpr uint32_t CheckQuitFrame = 40;

	// Checks what the exported game can load on its third frame, then quits with the number of problems
	// on frame CheckQuitFrame.
	constexpr std::string_view CheckScript = R"(local Check = {}
function Check:OnStart() self.frames = 0; self.failures = 0 end
function Check:OnUpdate(dt)
	self.frames = self.frames + 1
	if self.frames == 3 then
		local material = Assets.Load("Assets/Materials/Red.mat")
		if not material or math.abs(material.baseColor.r - 1) > 1e-4 or math.abs(material.baseColor.g) > 1e-4 then self.failures = self.failures + 1 end
		local helper = require("Scripts.Helper")
		if helper.Answer() ~= 42 then self.failures = self.failures + 1 end
		if Scene.name ~= "Main" then self.failures = self.failures + 1 end
	end
	if self.frames == 40 then Application.Quit(self.failures) end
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

	bool IsSharedLibrary(const std::filesystem::path& path)
	{
		const std::string name = FileSystem::ToUTF8(path.filename());
		return name.ends_with(".dll") || name.ends_with(".dylib") || name.ends_with(".so") || name.find(".so.") != std::string::npos;
	}

	// A stand-in engine build: a runtime (by default the real one, which reports this build's identity;
	// this test executable for the fake runtime modes of TestUtils.h) with the shared libraries next to
	// it, resources (with editor resources), a shared library of its own and a file that is not shipped.
	struct FakeEngineBuild
	{
		TemporaryDirectory Directory{ "MelaphyreFakeBuild" };

		explicit FakeEngineBuild(const std::filesystem::path& runtime = GetRuntimeExecutable())
		{
			std::error_code error;
			std::filesystem::copy_file(runtime, Directory / GameExporter::GetRuntimeFileName(), error);
			REQUIRE_MESSAGE(!error, error.message());
			// The AddressSanitizer runtime in ASan builds: the copy must start like the original.
			for (const auto& entry : std::filesystem::directory_iterator(runtime.parent_path()))
			{
				if (entry.is_regular_file() && IsSharedLibrary(entry.path()))
				{
					std::filesystem::copy_file(entry.path(), Directory / entry.path().filename(), error);
					REQUIRE_MESSAGE(!error, error.message());
				}
			}
			Write("Resources/Fonts/Inter/Inter.ttf", "font");
			Write("Resources/Editor/Fonts/Icons.ttf", "editor font");
			Write("Resources/Scripting/melaphyre.d.lua", "annotations");
			Write("Resources/HDRI/README.md", "sources");
			Write("Resources/HDRI/sky.hdr", "sky");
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
		CHECK_FALSE(defaults->BundleDotNet);
		CHECK(defaults->Verify);
		CHECK(defaults->VerifyFrames == 120);
		Result<ExportOptions> given = ExportJson::ParseOptions(Json{ { "outputDir", absolute }, { "configuration", "Release" }, { "clean", true }, { "bundleDotNet", true }, { "verify", false }, { "verifyFrames", 30 } });
		REQUIRE(given.IsOk());
		CHECK(given->Configuration == ExportConfiguration::Release);
		CHECK(given->Clean);
		CHECK(given->BundleDotNet);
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
		report.ArchiveBytes = 900;
		report.Assets = { { "Assets/Hero.glb", AssetType::Model, 500 }, { "Assets/A.png", AssetType::Texture2D, 200 }, { "Assets/B.png", AssetType::Texture2D, 100 }, { "Assets/Notes.txt", AssetType::None, 10 } };
		const Json unverified = ExportJson::Report(report);
		CHECK(unverified["executable"] == absolute + "/Space Rocks.exe");
		CHECK(unverified["sizeBytes"] == 1234);
		CHECK(unverified["fileCount"] == 7);
		CHECK(unverified["configuration"] == "Dist");
		CHECK(unverified["plugins"] == Json::array({ "Gameplay" }));
		CHECK(unverified["verification"].is_null());
		CHECK(unverified["archiveBytes"] == 900);
		CHECK(unverified["dotNet"].is_null());
		CHECK(unverified["assets"]["largest"].size() == 4);
		CHECK(unverified["assets"]["largest"][0] == Json{ { "path", "Assets/Hero.glb" }, { "type", "Model" }, { "bytes", 500 } });
		CHECK(unverified["assets"]["byType"][1] == Json{ { "type", "Texture2D" }, { "files", 2 }, { "bytes", 300 } });
		CHECK(unverified["assets"]["byType"][2]["type"] == "Other");

		ExportVerification verification;
		verification.Passed = false;
		verification.Frames = 30;
		verification.Run.ExitCode = 3;
		verification.Run.Output = { "line one", "line two" };
		verification.Run.Log = std::vector<std::string>{ "[info] [App] Starting scene 'Main'" };
		verification.Problems = { "the game exited with code 3" };
		report.Verification = verification;
		const Json verified = ExportJson::Report(report);
		CHECK(verified["verification"]["passed"] == false);
		CHECK(verified["verification"]["exitCode"] == 3);
		CHECK(verified["verification"]["output"].size() == 2);
		CHECK(verified["verification"]["log"].size() == 1);
		CHECK(verified["verification"]["problems"] == Json::array({ "the game exited with code 3" }));
		CHECK(verified["verification"]["report"].is_null());
		CHECK(verified["verification"]["framesRun"].is_null());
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
		CHECK(steps == std::vector<std::string>{ "validate", "prepare", "runtime", "resources", "project", "shaders", "assets", "plugins", "verify" });

		CHECK(report->Executable == target / GameExporter::GetExecutableName("Space Rocks"));
		CHECK(std::filesystem::file_size(report->Executable) == std::filesystem::file_size(GetRuntimeExecutable()));
		CHECK(report->Identity == GetBuildInfo().Identity);
		CHECK_FALSE(report->Verification.has_value());
		CHECK(report->Plugins.empty());
		CHECK(report->Configuration == ExportConfiguration::Dist);

		const std::vector<std::filesystem::path> files = ListFiles(target);
		auto has = [&files](std::string_view relative) { return std::find(files.begin(), files.end(), std::filesystem::path(FileSystem::FromUTF8(relative)).make_preferred()) != files.end(); };
		CHECK(has(GameExporter::MarkerFileName));
		CHECK(has("Resources/Fonts/Inter/Inter.ttf"));
		CHECK_FALSE(has("Resources/Editor/Fonts/Icons.ttf"));
		CHECK(has("Resources/HDRI/sky.hdr"));
		CHECK_FALSE(has("Resources/Scripting/melaphyre.d.lua"));
		CHECK_FALSE(has("Resources/HDRI/README.md"));
		CHECK_FALSE(has("notes.txt"));
#if defined(MP_PLATFORM_WINDOWS)
		CHECK(has("helper.dll"));
#elif defined(MP_PLATFORM_MACOS)
		CHECK(has("libhelper.dylib"));
#else
		CHECK(has("libhelper.so"));
#endif
		CHECK(has("Game/Game.mproj"));
		// The assets travel in one archive (Docs/Design/AssetPipeline.md §5.1), not as loose files.
		CHECK(has("Game/Assets.mpak"));
		CHECK_FALSE(has("Game/AssetRegistry.yaml"));
		CHECK_FALSE(has("Game/Assets/Scenes/Main.scene"));
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(target / "Game" / "Assets.mpak");
		REQUIRE(archive.IsOk());
		for (std::string_view entry : { "AssetRegistry.yaml", "Assets/Scenes/Main.scene", "Assets/Scripts/Check.lua", "Assets/Materials/Red.mat" })
		{
			INFO(entry);
			CHECK((*archive)->Find(entry) != nullptr);
		}
		for (const PackageEntry& entry : (*archive)->GetEntries())
		{
			INFO(entry.Path);
			CHECK_FALSE(entry.Path.ends_with(".meta"));
			CHECK((*archive)->Read(entry).IsOk());
		}
		CHECK(report->ArchivedFiles == (*archive)->GetEntries().size() - 1 - report->CookedAssets);
		CHECK(report->ArchiveBytes > 0);
		// What takes the space: every file of Assets/ once, the largest first.
		REQUIRE(report->Assets.size() >= 4);
		uint64_t assetBytes = 0;
		for (size_t i = 0; i < report->Assets.size(); i++)
		{
			assetBytes += report->Assets[i].Bytes;
			CHECK((i == 0 || report->Assets[i - 1].Bytes >= report->Assets[i].Bytes));
		}
		CHECK(assetBytes > 0);
		CHECK(assetBytes < report->ArchiveBytes);
		const auto scene = std::find_if(report->Assets.begin(), report->Assets.end(), [](const ExportedAsset& asset) { return asset.Path == "Assets/Scenes/Main.scene"; });
		REQUIRE(scene != report->Assets.end());
		CHECK(scene->Type == AssetType::Scene);
		CHECK_FALSE(has("DotNet/Melaphyre.ScriptCore.dll"));
		for (const std::filesystem::path& file : files)
		{
			INFO(file.string());
			CHECK(file.extension() != ".meta");
		}
		CHECK(report->FileCount == files.size());
		CHECK(report->SizeBytes > 0);

		// The registry lists the assets by path (the runtime reads it instead of .meta files).
		VirtualFileSystem::Mount(target / "Game", *archive);
		Result<AssetRegistry> registry = AssetRegistry::LoadFromFile(target / "Game" / "AssetRegistry.yaml");
		VirtualFileSystem::Unmount(target / "Game");
		REQUIRE(registry.IsOk());
		for (std::string_view path : { "Assets/Scenes/Main.scene", "Assets/Scripts/Check.lua", "Assets/Scripts/Helper.lua", "Assets/Materials/Red.mat" })
		{
			INFO(path);
			CHECK(registry->FindByExactPath(path) != nullptr);
		}
		Result<ExportMarker> marker = GameExporter::ReadMarker(target);
		REQUIRE(marker.IsOk());
		CHECK(marker->Game == "Space Rocks");
		CHECK(marker->Identity == GetBuildInfo().Identity);
		CHECK(marker->Configuration == "Dist");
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
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(output / "Build" / "Game" / "Assets.mpak");
		REQUIRE(archive.IsOk());
		Result<ScopedBuffer> text = (*archive)->Read(*(*archive)->Find("AssetRegistry.yaml"));
		REQUIRE(text.IsOk());
		Result<AssetRegistry> registry = AssetRegistry::Deserialize(std::string_view(reinterpret_cast<const char*>(text->Data()), static_cast<size_t>(text->Size())));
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
		const std::filesystem::path stale = target / "Game" / "Old.lua";
		REQUIRE(FileSystem::WriteText(stale, "return {}").IsOk());

		project.Write("Assets/Scripts/New.lua", "return {}\n");
		REQUIRE(GameExporter::Export(*loaded, FakeBuildOptions(build, target)).IsOk());
		const auto archived = [&](std::string_view entry) {
			Result<Ref<PackageArchive>> archive = PackageArchive::Open(target / "Game" / "Assets.mpak");
			return archive.IsOk() && (*archive)->Find(entry) != nullptr;
		};
		CHECK(archived("Assets/Scripts/New.lua"));
		CHECK(FileSystem::Exists(stale));

		ExportOptions clean = FakeBuildOptions(build, target);
		clean.Clean = true;
		REQUIRE(GameExporter::Export(*loaded, clean).IsOk());
		CHECK_FALSE(FileSystem::Exists(stale));
		CHECK(archived("Assets/Scripts/New.lua"));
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

	TEST_CASE("Export: a runtime built from other sources, or without a build identity, is refused")
	{
		TestGameProject project;
		WriteSmallGame(project);
		const Ref<Project> loaded = LoadProject(project);
		// This test executable as the runtime: its fake runtime modes answer --version (TestUtils.h).
		FakeEngineBuild build(GetExecutablePath());
		TemporaryDirectory output("MelaphyreExport");
		const std::string rebuild = "python Scripts/build.py --config Dist --target Melaphyre-Runtime";

		{
			ScopedEnvironmentVariable fake(std::string(FakeRuntimeVariable), FakeRuntimeOther);
			ExportFailure failure;
			Result<ExportReport> report = GameExporter::Export(*loaded, FakeBuildOptions(build, output / "Other"), &failure);
			REQUIRE(report.IsError());
			INFO(report.GetError());
			CHECK(failure.Kind == ExportErrorKind::BuildFailed);
			CHECK(failure.Step == "validate");
			// Both identities and the exact rebuild command.
			CHECK(report.GetError().find("0.0.1+0123456789ab") != std::string::npos);
			CHECK(report.GetError().find(std::string(GetBuildInfo().Identity)) != std::string::npos);
			CHECK(report.GetError().find(rebuild) != std::string::npos);
			CHECK(failure.Hint.find(rebuild) != std::string::npos);
			// Refused before anything was written.
			CHECK_FALSE(FileSystem::Exists(output / "Other"));
		}
		{
			ScopedEnvironmentVariable fake(std::string(FakeRuntimeVariable), FakeRuntimeOld);
			ExportOptions options = FakeBuildOptions(build, output / "Old");
			options.Configuration = ExportConfiguration::Release;
			ExportFailure failure;
			Result<ExportReport> report = GameExporter::Export(*loaded, options, &failure);
			REQUIRE(report.IsError());
			INFO(report.GetError());
			CHECK(failure.Kind == ExportErrorKind::BuildFailed);
			CHECK(report.GetError().find("no usable build identity") != std::string::npos);
			CHECK(report.GetError().find("python Scripts/build.py --config Release --target Melaphyre-Runtime") != std::string::npos);
			CHECK_FALSE(FileSystem::Exists(output / "Old"));
		}
		{
			// The same identity is accepted.
			ScopedEnvironmentVariable fake(std::string(FakeRuntimeVariable), FakeRuntimeCurrent);
			Result<ExportReport> report = GameExporter::Export(*loaded, FakeBuildOptions(build, output / "Current"));
			REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
			CHECK(report->Identity == GetBuildInfo().Identity);
		}
		Result<ReportedBuild> runtime = GameExporter::QueryRuntimeBuild(GetRuntimeExecutable());
		REQUIRE_MESSAGE(runtime.IsOk(), (runtime.IsOk() ? std::string() : runtime.GetError()));
		CHECK(runtime->Identity == GetBuildInfo().Identity);
		CHECK(GameExporter::QueryRuntimeBuild(output / "Missing.exe").IsError());
	}

	TEST_CASE("Export: verification fails for a runtime that exits 0 without a report")
	{
		TestGameProject project;
		WriteSmallGame(project);
		FakeEngineBuild build(GetExecutablePath());
		TemporaryDirectory output("MelaphyreExport");
		ScopedEnvironmentVariable fake(std::string(FakeRuntimeVariable), FakeRuntimeCurrent);

		ExportOptions options = FakeBuildOptions(build, output / "Build");
		options.Verify = true;
		options.VerifyFrames = 30;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options);
		REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
		REQUIRE(report->Verification.has_value());
		const ExportVerification& verification = *report->Verification;
		// Exit code 0, yet nothing proves the game ran.
		CHECK(verification.Run.ExitCode == 0);
		CHECK_FALSE(verification.Passed);
		CHECK_FALSE(verification.Report.has_value());
		INFO(JoinLines(verification.Problems));
		REQUIRE(verification.Problems.size() == 1);
		CHECK(verification.Problems[0].find("wrote no verification report") != std::string::npos);
		const Json json = ExportJson::Report(*report);
		CHECK(json["verification"]["passed"] == false);
		CHECK(json["verification"]["report"].is_null());
		CHECK(json["verification"]["framesRun"].is_null());
		CHECK(json["verification"]["problems"].size() == 1);
	}

	TEST_CASE("Export: an exported game runs headless from its own folder and proves it with its report")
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
		INFO(JoinLines(verification.Run.Output));
		INFO(JoinLines(verification.Problems));
		CHECK(verification.Passed);
		CHECK(verification.Problems.empty());
		CHECK(verification.Run.ExitCode == 0);
		CHECK(verification.Frames == 30);

		// The game's own report proves the run: this build, this game, its start scene, every frame.
		REQUIRE(verification.Report.has_value());
		const VerificationReport& proof = *verification.Report;
		CHECK(proof.Build.Identity == GetBuildInfo().Identity);
		CHECK(proof.Game == "Small Game");
		CHECK(proof.StartScene == "Assets/Scenes/Main.scene");
		CHECK(proof.StartSceneLoaded);
		CHECK(proof.StartSceneName == "Main");
		CHECK(proof.Frames == 30);
		CHECK(proof.RequestedFrames == 30);
		CHECK(proof.ScriptFaults == 0);
		CHECK(proof.EngineErrors == 0);
		CHECK_FALSE(proof.QuitRequested);

		// The game's log comes back too (Dist games print nothing, so it is the only evidence).
		REQUIRE(verification.Run.Log.has_value());
		CHECK(LogContains(*verification.Run.Log, "Starting scene 'Main'"));
		CHECK(LogContains(*verification.Run.Log, "Verification report written"));
		const Json json = ExportJson::Report(*report);
		CHECK(json["identity"] == std::string(GetBuildInfo().Identity));
		CHECK(json["verification"]["framesRun"] == 30);
		CHECK(json["verification"]["report"]["startScene"]["loaded"] == true);
		CHECK(json["verification"]["report"]["build"]["identity"] == std::string(GetBuildInfo().Identity));
		CHECK(json["verification"]["log"].size() == verification.Run.Log->size());
		CHECK(FileSystem::Exists(target / "Resources" / "Fonts"));
		CHECK_FALSE(FileSystem::Exists(target / "Resources" / "Editor"));

		// A test run of the exported game reports through its exit code; the runtime never writes .meta files.
		GameRunOptions runOptions;
		runOptions.Timeout = std::chrono::seconds(300);
		Result<GameRunResult> run = GameExporter::RunGame(report->Executable, { "--test", "--headless" }, runOptions);
		REQUIRE(run.IsOk());
		REQUIRE(run->Log.has_value());
		INFO(JoinLines(*run->Log));
		CHECK(run->ExitCode == 0);
		CHECK(LogContains(*run->Log, "Application.Quit(0) was called"));
		CHECK(LogContains(*run->Log, "Test run finished: 0 failure(s)"));
		for (const std::filesystem::path& file : ListFiles(target))
		{
			INFO(file.string());
			CHECK(file.extension() != ".meta");
		}

		// A game that quits before the requested frames did not prove that it runs them.
		ExportOptions longer = options;
		longer.VerifyFrames = CheckQuitFrame + 20;
		Result<ExportReport> quitEarly = GameExporter::Export(*LoadProject(project), longer);
		REQUIRE(quitEarly.IsOk());
		REQUIRE(quitEarly->Verification.has_value());
		CHECK_FALSE(quitEarly->Verification->Passed);
		CHECK(quitEarly->Verification->Run.ExitCode == 0);
		INFO(JoinLines(quitEarly->Verification->Problems));
		REQUIRE(quitEarly->Verification->Problems.size() == 1);
		CHECK(quitEarly->Verification->Problems[0].find(fmt::format("of {} frames: it called Application.Quit(0)", CheckQuitFrame + 20)) != std::string::npos);
	}

	TEST_CASE("Export: surface shaders ship compiled and the game renders them without a compiler")
	{
		if (!Tests::HasShaderCompiler())
			return;
		if (!AssetImporterRegistry::FindByName("SurfaceShader"))
			AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
		TestGameProject project("Shader Game");
		WriteSmallGame(project);
		project.Write("Assets/Shaders/Glow.hlsl", "#pragma property color GlowColor = (0, 1, 0, 1)\nvoid Surface(SurfaceInput input, inout SurfaceOutput output)\n{\n\toutput.Emission = GlowColor.rgb;\n}\n");
		project.Write("Assets/Materials/Red.mat", "FileVersion: 2\nMaterial:\n  ShadingModel: Unlit\n  Shader: Assets/Shaders/Glow.hlsl\n  BaseColor: [1, 0, 0, 1]\n");
		// The game loads the shader (headless runs draw nothing): a module the check script requires.
		project.Write("Assets/Scripts/Helper.lua", "local shader = Assets.Load(\"Assets/Shaders/Glow.hlsl\")\nlocal Helper = {}\nfunction Helper.Answer() return shader and Assets.Load(\"Assets/Materials/Red.mat\"):HasParameter(\"GlowColor\") and 42 or 0 end\nreturn Helper\n");
		TemporaryDirectory output("MelaphyreExport");
		const std::filesystem::path target = output / "Shader Game Build";

		ExportOptions options;
		options.OutputDirectory = target;
		options.Configuration = ExportConfiguration::Debug;
		options.RuntimeDirectory = GetRuntimeExecutable().parent_path();
		options.VerifyFrames = 10;
		Result<ExportReport> report = GameExporter::Export(*LoadProject(project), options);
		REQUIRE_MESSAGE(report.IsOk(), (report.IsOk() ? std::string() : report.GetError()));
		REQUIRE(report->Verification.has_value());
		INFO(JoinLines(report->Verification->Run.Output));
		CHECK(report->Verification->Passed);
		REQUIRE(report->Verification->Report.has_value());
		CHECK(report->Verification->Report->EngineErrors == 0);

		// The compiled shader is in the game's archive, where the VFS serves <game>/Library/ShaderCache;
		// nothing of the compiler's work folders is, and nothing is loose.
		const std::filesystem::path archiveFile = target / "Game" / "Assets.mpak";
		Result<Ref<PackageArchive>> archive = PackageArchive::Open(archiveFile);
		REQUIRE(archive.IsOk());
		std::vector<std::string> shaders;
		for (const PackageEntry& entry : (*archive)->GetEntries())
		{
			if (entry.Path.ends_with(".mpshader"))
				shaders.push_back(entry.Path);
			CHECK(entry.Path.find("ShaderCache/Build") == std::string::npos);
			CHECK(entry.Path.find("ShaderCache/Engine") == std::string::npos);
		}
		REQUIRE(shaders.size() == 1);
		CHECK(shaders[0].starts_with("Library/ShaderCache/"));
		for (const std::filesystem::path& file : ListFiles(target))
			CHECK(file.extension() != ".mpshader");

		// A test run of the export: the shader comes from the cache (exported games never compile).
		GameRunOptions runOptions;
		runOptions.Timeout = std::chrono::seconds(300);
		Result<GameRunResult> run = GameExporter::RunGame(report->Executable, { "--test", "--headless" }, runOptions);
		REQUIRE(run.IsOk());
		REQUIRE(run->Log.has_value());
		INFO(JoinLines(*run->Log));
		CHECK(run->ExitCode == 0);
		CHECK_FALSE(LogContains(*run->Log, "no compiled shader"));

		// Without the cache the game cannot draw the shader, although dxc is installed here, and says so: the
		// archive written again without it.
		{
			std::vector<std::pair<std::string, ScopedBuffer>> kept;
			for (const PackageEntry& entry : (*archive)->GetEntries())
			{
				if (entry.Path == shaders[0])
					continue;
				Result<ScopedBuffer> bytes = (*archive)->Read(entry);
				REQUIRE(bytes.IsOk());
				kept.emplace_back(entry.Path, std::move(*bytes));
			}
			PackageArchiveWriter writer;
			REQUIRE(writer.Begin(archiveFile).IsOk());
			for (const auto& [path, bytes] : kept)
				REQUIRE(writer.Add(path, bytes.GetSpan(), true).IsOk());
			REQUIRE(writer.Finish().IsOk());
		}
		Result<GameRunResult> missing = GameExporter::RunGame(report->Executable, { "--test", "--headless" }, runOptions);
		REQUIRE(missing.IsOk());
		REQUIRE(missing->Log.has_value());
		INFO(JoinLines(*missing->Log));
		CHECK(missing->ExitCode != 0);
		CHECK(LogContains(*missing->Log, "no compiled shader"));

		// A shader with errors fails the export and names the file and line.
		project.Write("Assets/Shaders/Glow.hlsl", "void Surface(SurfaceInput input, inout SurfaceOutput output)\n{\n\toutput.Emission = Nope;\n}\n");
		Result<ExportReport> broken = GameExporter::Export(*LoadProject(project), options);
		REQUIRE(broken.IsError());
		CHECK(broken.GetError().find("Assets/Shaders/Glow.hlsl:3:") != std::string::npos);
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
		const ExportVerification& verification = *report->Verification;
		CHECK_FALSE(verification.Passed);
		CHECK(verification.Run.ExitCode == 1);
		REQUIRE(verification.Run.Log.has_value());
		CHECK(LogContains(*verification.Run.Log, "deliberate fault"));
		REQUIRE(verification.Report.has_value());
		CHECK(verification.Report->ScriptFaults == 1);
		CHECK(verification.Report->EngineErrors == 1);
		INFO(JoinLines(verification.Problems));
		CHECK(LogContains(verification.Problems, "exited with code 1"));
		CHECK(LogContains(verification.Problems, "1 script fault(s)"));

		// A start scene that does not exist: the report says it never loaded.
		project.Write("Game.mproj", "FileVersion: 1\nProject:\n  Name: No Scene\n  StartScene: Assets/Scenes/Missing.scene\n  AssetDirectory: Assets\n");
		Result<ExportReport> missing = GameExporter::Export(*LoadProject(project), options);
		REQUIRE(missing.IsOk());
		REQUIRE(missing->Verification.has_value());
		CHECK_FALSE(missing->Verification->Passed);
		REQUIRE(missing->Verification->Report.has_value());
		CHECK_FALSE(missing->Verification->Report->StartSceneLoaded);
		CHECK(LogContains(missing->Verification->Problems, "the start scene 'Assets/Scenes/Missing.scene' did not load"));

		CHECK(GameExporter::RunGame(output / "Missing.exe", {}).IsError());
	}

	TEST_CASE("Export: a run's log file is the one its arguments name, else the user log file")
	{
		TemporaryDirectory output("MelaphyreExport");
		const std::filesystem::path executable = output / GameExporter::GetExecutableName("Space Rocks");
		const std::optional<std::filesystem::path> given = GameExporter::GetLogFile(executable, { "--headless", "--log-file", "Logs/run.log" });
		REQUIRE(given.has_value());
		CHECK(*given == output / "Logs/run.log");
		const std::filesystem::path absolute = output / "Elsewhere" / "a.log";
		CHECK(GameExporter::GetLogFile(executable, { "--log-file=" + FileSystem::ToUTF8(absolute) }) == absolute);
		const std::optional<std::filesystem::path> fallback = GameExporter::GetLogFile(executable, { "--headless" });
		REQUIRE(fallback.has_value());
		CHECK(fallback->filename() == "Space Rocks.log");
		CHECK(*fallback == Log::GetDefaultFilePath("Space Rocks"));
	}
}
