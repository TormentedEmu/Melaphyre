#include "TestUtils.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Plugins/PluginBuilder.h"

#include <doctest/doctest.h>

// Plugin project discovery, source fingerprints, the plugin template and the platform's shared library
// loading: everything of the plugin pipeline that needs no dotnet build and no runtime.

namespace Melaphyre::Tests {

	namespace {

		void WriteFile(const std::filesystem::path& path, std::string_view text)
		{
			REQUIRE(FileSystem::CreateDirectories(path.parent_path()).IsOk());
			REQUIRE(FileSystem::WriteText(path, text).IsOk());
		}

		std::vector<std::string> Names(const std::vector<PluginProject>& projects)
		{
			std::vector<std::string> names;
			for (const PluginProject& project : projects)
				names.push_back(project.Name);
			return names;
		}

		std::filesystem::path TemplateDirectory()
		{
			return std::filesystem::path(MP_SOURCE_DIR) / "Templates" / "Plugin";
		}

	}

	TEST_SUITE("Plugins")
	{
		TEST_CASE("Plugins: plugin projects are discovered in the Plugins folder")
		{
			TemporaryDirectory directory("MelaphyrePluginDiscovery");
			const std::filesystem::path plugins = directory / "Plugins";

			Result<std::vector<PluginProject>> none = PluginBuilder::Discover(plugins);
			REQUIRE(none.IsOk());
			CHECK(none->empty());

			WriteFile(plugins / "Beta" / "Beta.csproj", "<Project />");
			WriteFile(plugins / "Beta" / "Extra.CSPROJ", "<Project />");
			WriteFile(plugins / "Alpha" / "Alpha.csproj", "<Project />");
			WriteFile(plugins / "Alpha" / "Alpha.cs", "");
			WriteFile(plugins / "Docs" / "Readme.txt", "");
			WriteFile(plugins / ".vs" / "Hidden.csproj", "<Project />");
			WriteFile(plugins / "Copy" / "alpha.csproj", "<Project />");
			WriteFile(plugins / "Loose.csproj", "<Project />");

			ScriptLogCapture log;
			Result<std::vector<PluginProject>> projects = PluginBuilder::Discover(plugins);
			REQUIRE(projects.IsOk());
			CHECK(Names(*projects) == std::vector<std::string>{ "Alpha", "Beta", "Extra" });
			CHECK(projects->front().ProjectFile == plugins / "Alpha" / "Alpha.csproj");
			CHECK(projects->front().Directory == plugins / "Alpha");
			CHECK(log.Contains({ "is ignored: another plugin is already named 'alpha'" }));

			// A file where the folder should be is an error, not an empty list.
			CHECK(PluginBuilder::Discover(plugins / "Loose.csproj").IsError());
		}

		TEST_CASE("Plugins: source fingerprints change with the sources only")
		{
			TemporaryDirectory directory("MelaphyrePluginFingerprint");
			const std::filesystem::path plugin = directory / "Plugin";
			WriteFile(plugin / "Plugin.csproj", "<Project />");
			WriteFile(plugin / "Source" / "Plugin.cs", "class A {}");

			const uint64_t original = PluginBuilder::ComputeSourceFingerprint(plugin);
			CHECK(original != 0);
			CHECK(PluginBuilder::ComputeSourceFingerprint(plugin) == original);

			// Build output and IDE folders do not count.
			WriteFile(plugin / "obj" / "project.assets.json", "{}");
			WriteFile(plugin / "bin" / "Debug" / "Plugin.dll", "binary");
			WriteFile(plugin / ".vs" / "state", "x");
			CHECK(PluginBuilder::ComputeSourceFingerprint(plugin) == original);

			WriteFile(plugin / "Source" / "Plugin.cs", "class A { int B; }");
			const uint64_t edited = PluginBuilder::ComputeSourceFingerprint(plugin);
			CHECK(edited != original);
			WriteFile(plugin / "Source" / "More.cs", "");
			CHECK(PluginBuilder::ComputeSourceFingerprint(plugin) != edited);

			CHECK(PluginBuilder::ComputeSourceFingerprint(directory / "Missing") == 0);
		}

		TEST_CASE("Plugins: new plugins are created from the template")
		{
			TemporaryDirectory directory("MelaphyrePluginTemplate");
			const std::filesystem::path plugins = directory / "Plugins";

			Result<PluginProject> created = PluginBuilder::CreateFromTemplate(TemplateDirectory(), plugins, "Demo");
			REQUIRE_MESSAGE(created.IsOk(), (created.IsOk() ? std::string() : created.GetError()));
			CHECK(created->Name == "Demo");
			CHECK(created->ProjectFile == plugins / "Demo" / "Demo.csproj");
			Result<std::string> source = FileSystem::ReadText(plugins / "Demo" / "Demo.cs");
			REQUIRE(source.IsOk());
			CHECK(source->find("Demo.Hello") != std::string::npos);
			CHECK(source->find(PluginBuilder::TemplateToken) == std::string::npos);
			Result<std::string> project = FileSystem::ReadText(created->ProjectFile);
			REQUIRE(project.IsOk());
			CHECK(project->find("Melaphyre.ScriptCore") != std::string::npos);
			CHECK(project->find("<Private>false</Private>") != std::string::npos);

			Result<std::vector<PluginProject>> discovered = PluginBuilder::Discover(plugins);
			REQUIRE(discovered.IsOk());
			CHECK(Names(*discovered) == std::vector<std::string>{ "Demo" });

			Result<PluginProject> again = PluginBuilder::CreateFromTemplate(TemplateDirectory(), plugins, "Demo");
			REQUIRE(again.IsError());
			CHECK(again.GetError().find("already exists") != std::string::npos);
			CHECK(PluginBuilder::CreateFromTemplate(TemplateDirectory(), plugins, "2Demo").IsError());
			CHECK(PluginBuilder::CreateFromTemplate(TemplateDirectory(), plugins, "My Plugin").IsError());
			Result<PluginProject> noTemplate = PluginBuilder::CreateFromTemplate(directory / "NoTemplate", plugins, "Other");
			REQUIRE(noTemplate.IsError());
			CHECK(noTemplate.GetError().find("does not exist") != std::string::npos);
			CHECK_FALSE(FileSystem::Exists(plugins / "Other"));

			CHECK(PluginBuilder::ValidatePluginName("_Tools2").IsOk());
			CHECK(PluginBuilder::ValidatePluginName("").IsError());
			CHECK(PluginBuilder::ValidatePluginName("a.b").IsError());
			CHECK(PluginBuilder::ValidatePluginName(std::string(65, 'a')).IsError());
		}

		TEST_CASE("Plugins: shared libraries load through the platform layer")
		{
#if defined(MP_PLATFORM_WINDOWS)
			const char* library = "kernel32.dll";
			const char* symbol = "GetTickCount";
#elif defined(MP_PLATFORM_MACOS)
			const char* library = "libSystem.B.dylib";
			const char* symbol = "strlen";
#else
			const char* library = "libc.so.6";
			const char* symbol = "strlen";
#endif
			Result<Platform::SharedLibraryHandle> loaded = Platform::LoadSharedLibrary(library);
			REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsOk() ? std::string() : loaded.GetError()));
			CHECK(*loaded != nullptr);
			CHECK(Platform::GetSymbol(*loaded, symbol) != nullptr);
			CHECK(Platform::GetSymbol(*loaded, "MelaphyreNoSuchSymbol") == nullptr);
			CHECK(Platform::GetSymbol(*loaded, nullptr) == nullptr);
			Platform::FreeSharedLibrary(*loaded);

			TemporaryDirectory directory("MelaphyreSharedLibrary");
			Result<Platform::SharedLibraryHandle> missing = Platform::LoadSharedLibrary(directory / "Missing.library");
			REQUIRE(missing.IsError());
			CHECK(missing.GetError().find("Missing.library") != std::string::npos);
			const std::filesystem::path text = directory / "Text.library";
			REQUIRE(FileSystem::WriteText(text, "not a library").IsOk());
			CHECK(Platform::LoadSharedLibrary(text).IsError());
			CHECK(Platform::LoadSharedLibrary({}).IsError());
			CHECK(Platform::GetSymbol(nullptr, symbol) == nullptr);
			Platform::FreeSharedLibrary(nullptr);
		}
	}

}
