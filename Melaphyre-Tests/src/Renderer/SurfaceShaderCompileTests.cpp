#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "TestUtils.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/ShaderCompiler.h"
#include "Melaphyre/Renderer/ShaderSourceTable.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Surface shaders through the real compiler (dxc, which every build of the engine has): import, errors
// with lines, the cache, compiling without a compiler, hot reload (Docs/Design/Materials.md §4, §10).

namespace {

	constexpr std::string_view Glow = R"hlsl(// Glows in a colour.
#pragma property color GlowColor = (0, 1, 0, 1)
#pragma property float Strength = 2 range(0, 10)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Emission = GlowColor.rgb * Strength;
}
)hlsl";

	constexpr std::string_view Broken = R"hlsl(#pragma property float Strength = 1

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Emission = UndefinedThing * Strength;
}
)hlsl";

	void EnsureImporter()
	{
		if (!AssetImporterRegistry::FindByName("SurfaceShader"))
			AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
	}

	void ProcessFileChanges(EditorAssetManager& manager)
	{
		manager.PollFileChanges();
		manager.PollFileChanges();
		manager.Update();
	}

	Ref<SurfaceShader> LoadShader(EditorAssetManager& manager, std::string_view path)
	{
		Result<AssetHandle> handle = manager.ResolveReference(path);
		REQUIRE(handle.IsOk());
		return manager.GetAsset<SurfaceShader>(*handle);
	}

	ImportContext MakeContext(const TestProject& project, std::string_view path, AssetHandle handle)
	{
		ImportContext context;
		context.SourcePath = project.GetPath(path);
		context.AssetPath = std::string(path);
		context.ProjectDirectory = project.GetDirectory();
		context.Handle = handle;
		return context;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("Shader compiler: dxc is found and the embedded engine sources hold the templates")
	{
		if (!Tests::HasShaderCompiler())
			return;
		bool forward = false;
		bool surface = false;
		for (const ShaderSourceEntry& entry : GetEngineShaderSources())
		{
			forward = forward || entry.Path == "Scene/ForwardPBR.hlsl";
			surface = surface || entry.Path == "Include/Surface.hlsli";
			CHECK(!entry.Text.empty());
		}
		CHECK(forward);
		CHECK(surface);
		CHECK(ShaderCompiler::GetSurfaceJobs().size() == SurfaceProgramCount);
		CHECK(ShaderCompiler::GetEngineSourceHash() != 0);

		TemporaryDirectory directory("MelaphyreShaderSources");
		Result<std::filesystem::path> extracted = ShaderCompiler::ExtractEngineSources(directory.GetPath());
		REQUIRE(extracted.IsOk());
		CHECK(FileSystem::Exists(*extracted / "Include" / "Surface.hlsli"));
		// A second call finds the finished folder and leaves it alone.
		const std::filesystem::path include = *extracted / "Include" / "Surface.hlsli";
		const std::filesystem::file_time_type marked = std::filesystem::last_write_time(include) - std::chrono::hours(1);
		std::filesystem::last_write_time(include, marked);
		CHECK(*ShaderCompiler::ExtractEngineSources(directory.GetPath()) == *extracted);
		// Compared into a bool: doctest would print the two times, and libc++ formats file times with
		// floating-point to_chars, which macOS 13.0 lacks.
		const bool untouched = std::filesystem::last_write_time(include) == marked;
		CHECK(untouched);

		// A changed file makes the folder invalid: it is moved aside (never deleted in place) and the
		// sources are written again; nothing else is left behind.
		REQUIRE(FileSystem::WriteText(include, "// changed\n").IsOk());
		Result<std::filesystem::path> repaired = ShaderCompiler::ExtractEngineSources(directory.GetPath());
		REQUIRE(repaired.IsOk());
		CHECK(*repaired == *extracted);
		CHECK(FileSystem::ReadText(include).GetValue().find("SurfaceInput") != std::string::npos);
		size_t folders = 0;
		for (const auto& entry : std::filesystem::directory_iterator(directory.GetPath() / "Engine"))
			folders += entry.is_directory() ? 1 : 0;
		CHECK(folders == 1);

		// One deadline covers every program: a budget nobody can meet times every program out, and the
		// importer turns their identical messages into one diagnostic.
		TemporaryDirectory work("MelaphyreShaderDeadline");
		REQUIRE(FileSystem::WriteText(work.GetPath() / "UserSurface.hlsl", "void Surface(SurfaceInput i, inout SurfaceOutput o) {}\n").IsOk());
		const std::vector<ShaderCompileJob> jobs = ShaderCompiler::GetSurfaceJobs();
		const std::vector<ShaderCompileOutput> outputs = ShaderCompiler(*ShaderCompiler::FindCompiler()).Compile(jobs, *repaired, work.GetPath(), work.GetPath(), std::chrono::milliseconds(1));
		REQUIRE(outputs.size() == jobs.size());
		std::vector<SurfaceShaderDiagnostic> diagnostics;
		for (const ShaderCompileOutput& output : outputs)
		{
			CHECK_FALSE(output.Succeeded);
			CHECK(output.TimedOut);
			SurfaceShaderImporter::ParseCompilerMessages(output.Messages, "Assets/A.hlsl", diagnostics);
		}
		REQUIRE(diagnostics.size() == 1);
		CHECK(diagnostics[0].Message.find("did not finish") != std::string::npos);

		// Within the normal budget every program compiles and passes validation.
		const std::vector<ShaderCompileOutput> compiled = ShaderCompiler(*ShaderCompiler::FindCompiler()).Compile(jobs, *repaired, work.GetPath(), work.GetPath());
		for (const ShaderCompileOutput& output : compiled)
		{
			INFO(output.Messages);
			CHECK(output.Succeeded);
			CHECK(ShaderCompiler::ValidatePixelProgram(output.Spirv).IsOk());
		}
	}

	TEST_CASE("Surface shader import compiles every program once and reuses the cache")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		TestProject project;
		project.WriteText("Assets/Shaders/Glow.hlsl", Glow);
		std::filesystem::path cache;
		{
			Ref<EditorAssetManager> manager = project.CreateManager();
			Ref<SurfaceShader> shader = LoadShader(*manager, "Assets/Shaders/Glow.hlsl");
			REQUIRE(shader);
			INFO(fmt::format("{}", fmt::join(shader->FormatErrors(), "\n")));
			REQUIRE(shader->IsCompiled());
			for (size_t index = 0; index < SurfaceProgramCount; index++)
				CHECK(shader->GetProgram(static_cast<SurfaceProgram>(index)).size() > 5);
			CHECK(shader->GetProperties().size() == 2);
			CHECK(shader->GetConstantSize() == 32);
			Result<AssetHandle> handle = manager->ResolveReference("Assets/Shaders/Glow.hlsl");
			REQUIRE(handle.IsOk());
			cache = SurfaceShaderImporter::GetCachePath(project.GetDirectory(), *handle);
			CHECK(FileSystem::Exists(cache));
			// The compiler's work folder (wrapper, outputs) is removed after compiling.
			CHECK(std::filesystem::is_empty(project.GetPath("Library/ShaderCache/Build")));
		}

		// Another editor session: the cache matches, dxc does not run (the cache is not written again).
		// (An hour back: a zero time means "unchanged" to Windows.)
		const std::filesystem::file_time_type marked = std::filesystem::last_write_time(cache) - std::chrono::hours(1);
		std::error_code error;
		std::filesystem::last_write_time(cache, marked, error);
		REQUIRE(!error);
		Ref<EditorAssetManager> manager = project.CreateManager();
		Ref<SurfaceShader> cached = LoadShader(*manager, "Assets/Shaders/Glow.hlsl");
		REQUIRE(cached);
		CHECK(cached->IsCompiled());
		const bool reused = std::filesystem::last_write_time(cache) == marked; // a bool: macOS 13.0 cannot print file times
		CHECK(reused);
	}

	TEST_CASE("Surface shader import reports compile errors with the file and line and still imports")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		TestProject project;
		project.WriteText("Assets/Shaders/Broken.hlsl", Broken);
		Ref<EditorAssetManager> manager = project.CreateManager();
		LogCapture log;
		Ref<SurfaceShader> shader = LoadShader(*manager, "Assets/Shaders/Broken.hlsl");
		REQUIRE(shader);
		CHECK(!shader->IsCompiled());
		CHECK(shader->GetProperties().size() == 1); // the declarations are still known
		REQUIRE(!shader->GetErrors().empty());
		const std::string errors = fmt::format("{}", fmt::join(shader->FormatErrors(), "\n"));
		INFO(errors);
		CHECK(shader->GetErrors()[0].Line == 5);
		CHECK(shader->GetErrors()[0].Message.find("UndefinedThing") != std::string::npos);
		CHECK(shader->FormatErrors()[0].starts_with("Assets/Shaders/Broken.hlsl:5:"));
		CHECK(log.Contains("Assets/Shaders/Broken.hlsl: line 5", LogLevel::Error));
		const AssetHandle handle = *manager->ResolveReference("Assets/Shaders/Broken.hlsl");
		CHECK(!FileSystem::Exists(SurfaceShaderImporter::GetCachePath(project.GetDirectory(), handle)));

		// Declaration problems stop before dxc and name their line too.
		project.WriteText("Assets/Shaders/Declarations.hlsl", "#pragma property float Speed = fast\nvoid Surface(SurfaceInput input, inout SurfaceOutput output) {}\n");
		Ref<SurfaceShader> declarations = LoadShader(*manager, "Assets/Shaders/Declarations.hlsl");
		REQUIRE(declarations);
		REQUIRE(declarations->GetErrors().size() == 1);
		CHECK(declarations->GetErrors()[0].Line == 1);
		CHECK(!project.Exists(fmt::format("Library/ShaderCache/Build/{}", static_cast<uint64_t>(*manager->ResolveReference("Assets/Shaders/Declarations.hlsl")))));
	}

	TEST_CASE("Surface shader import without compiling uses only a matching cache")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		TestProject project;
		project.WriteText("Assets/Shaders/Glow.hlsl", Glow);
		const SurfaceShaderImporter importer;
		const AssetHandle handle = 777001;

		ImportContext noCache = MakeContext(project, "Assets/Shaders/Glow.hlsl", handle);
		noCache.AllowCompilation = false;
		Result<Ref<Asset>> missing = importer.RunImport(noCache);
		REQUIRE(missing.IsOk());
		const Ref<SurfaceShader> uncompiled = std::static_pointer_cast<SurfaceShader>(*missing);
		CHECK(!uncompiled->IsCompiled());
		CHECK(uncompiled->FormatErrors()[0].find("no compiled shader") != std::string::npos);
		CHECK(noCache.HasErrors());

		ImportContext compile = MakeContext(project, "Assets/Shaders/Glow.hlsl", handle);
		Result<Ref<Asset>> compiled = importer.RunImport(compile);
		REQUIRE(compiled.IsOk());
		REQUIRE(std::static_pointer_cast<SurfaceShader>(*compiled)->IsCompiled());

		ImportContext cached = MakeContext(project, "Assets/Shaders/Glow.hlsl", handle);
		cached.AllowCompilation = false;
		Result<Ref<Asset>> fromCache = importer.RunImport(cached);
		REQUIRE(fromCache.IsOk());
		CHECK(std::static_pointer_cast<SurfaceShader>(*fromCache)->IsCompiled());

		// An edited source no longer matches the cache.
		project.WriteText("Assets/Shaders/Glow.hlsl", std::string(Glow) + "\n// edited\n");
		ImportContext stale = MakeContext(project, "Assets/Shaders/Glow.hlsl", handle);
		stale.AllowCompilation = false;
		CHECK(!std::static_pointer_cast<SurfaceShader>(*importer.RunImport(stale))->IsCompiled());

		// Without a project there is no cache to compile into.
		ImportContext outside = MakeContext(project, "Assets/Shaders/Glow.hlsl", handle);
		outside.ProjectDirectory.clear();
		CHECK(!std::static_pointer_cast<SurfaceShader>(*importer.RunImport(outside))->IsCompiled());
		// An unreadable file fails the import.
		ImportContext gone = MakeContext(project, "Assets/Shaders/Gone.hlsl", handle);
		CHECK(importer.RunImport(gone).IsError());
	}

	TEST_CASE("Surface shader hot reload: an edit recompiles and replaces the asset")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		TestProject project;
		project.WriteText("Assets/Shaders/Glow.hlsl", Glow);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle handle = *manager->ResolveReference("Assets/Shaders/Glow.hlsl");
		Ref<SurfaceShader> before = manager->GetAsset<SurfaceShader>(handle);
		REQUIRE(before);
		REQUIRE(before->IsCompiled());
		const uint64_t version = manager->GetAssetVersion(handle);

		// A broken edit: the asset is replaced by one with diagnostics.
		project.WriteText("Assets/Shaders/Glow.hlsl", Broken);
		ProcessFileChanges(*manager);
		Ref<SurfaceShader> broken = manager->GetAsset<SurfaceShader>(handle);
		REQUIRE(broken);
		CHECK(broken != before);
		CHECK(!broken->IsCompiled());
		CHECK(manager->GetAssetVersion(handle) > version);

		// Fixed again, with a new property.
		const std::string fixed = std::string(Glow) + "#pragma property float Extra = 3\n";
		project.WriteText("Assets/Shaders/Glow.hlsl", fixed);
		ProcessFileChanges(*manager);
		Ref<SurfaceShader> after = manager->GetAsset<SurfaceShader>(handle);
		REQUIRE(after);
		CHECK(after->IsCompiled());
		REQUIRE(after->FindProperty("Extra"));
		CHECK(after->FindProperty("Extra")->Default.x == 3.0f);
		CHECK(after->GetProgram(SurfaceProgram::ForwardLitOpaque).size() > 5);
	}
}
