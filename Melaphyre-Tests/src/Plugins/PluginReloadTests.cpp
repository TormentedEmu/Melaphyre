#include "Plugins/DotNetTestEnvironment.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Plugins/PluginBuilder.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Project/Project.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

// Project plugins in edit mode: created from Templates/Plugin, built with `dotnet build`, rebuilt and
// reloaded when their sources change (Docs/Design/CSharpPlugins.md §6). Each build takes a few seconds.

namespace Melaphyre::Tests {

	namespace {

		// Makes a new project in a temporary folder the active one and restores the previous project (and
		// its plugins) afterwards.
		class ScopedPluginProject
		{
		public:
			ScopedPluginProject()
				: m_Directory("MelaphyrePluginProject"), m_Previous(Project::GetActive())
			{
				Result<Ref<Project>> project = Project::Create(m_Directory.GetPath(), "PluginProject");
				REQUIRE_MESSAGE(project.IsOk(), (project.IsOk() ? std::string() : project.GetError()));
				m_Project = *project;
				Project::SetActive(m_Project);
			}

			~ScopedPluginProject()
			{
				Project::SetActive(m_Previous);
				PluginManager::LoadProjectPlugins();
			}

			ScopedPluginProject(const ScopedPluginProject&) = delete;
			ScopedPluginProject& operator=(const ScopedPluginProject&) = delete;

			Project& Get() { return *m_Project; }
		private:
			TemporaryDirectory m_Directory;
			Ref<Project> m_Previous;
			Ref<Project> m_Project;
		};

		std::string Hello()
		{
			const PluginCallResult result = PluginManager::GetRegistry().InvokeScriptFunction("Reloadable.Hello", nlohmann::json::array());
			REQUIRE_MESSAGE(result.Succeeded, result.Error);
			return result.Value.get<std::string>();
		}

		void ReplaceInFile(const std::filesystem::path& path, std::string_view from, std::string_view to)
		{
			Result<std::string> text = FileSystem::ReadText(path);
			REQUIRE(text.IsOk());
			const size_t position = text->find(from);
			REQUIRE(position != std::string::npos);
			text->replace(position, from.size(), to);
			REQUIRE(FileSystem::WriteText(path, *text).IsOk());
		}

		const PluginInfo& OnlyPlugin()
		{
			REQUIRE(PluginManager::GetPlugins().size() == 1);
			return PluginManager::GetPlugins().front();
		}

	}

	TEST_SUITE("DotNet")
	{
		TEST_CASE("DotNet: project plugins build from the template, reload when changed and survive failed builds")
		{
			REQUIRE_MESSAGE(PluginManager::IsHostRunning(), DotNetTestEnvironment::GetStatus());
			ScriptLogCapture log;
			ScopedPluginProject project;
			Result<PluginProject> created = PluginBuilder::CreateFromTemplate(std::filesystem::path(MP_SOURCE_DIR) / "Templates" / "Plugin", project.Get().GetPluginsDirectory(), "Reloadable");
			REQUIRE_MESSAGE(created.IsOk(), (created.IsOk() ? std::string() : created.GetError()));
			const std::filesystem::path source = created->Directory / "Reloadable.cs";

			// Build and load; the build output stays out of the plugin's folder.
			PluginManager::LoadProjectPlugins();
			REQUIRE_MESSAGE(OnlyPlugin().Status == PluginStatus::Loaded, OnlyPlugin().Error);
			CHECK(OnlyPlugin().IsLoaded());
			CHECK(FileSystem::Exists(project.Get().GetLibraryDirectory() / "Plugins" / "Reloadable" / "Reloadable.dll"));
			CHECK_FALSE(FileSystem::Exists(created->Directory / "obj"));
			CHECK_FALSE(FileSystem::Exists(created->Directory / "bin"));
			CHECK(Hello() == "Hello from Reloadable");
			const PluginCallResult marker = PluginManager::GetRegistry().InvokeEditorCommand("plugin.reloadable.spawnMarker", nlohmann::json::parse(R"({"name": "Marker"})"));
			CHECK_FALSE(marker.Succeeded); // no scene is active
			CHECK(marker.Error.find("no scene is active") != std::string::npos);
			CHECK_FALSE(PluginManager::ReloadChangedPlugins());

			// A source change rebuilds and reloads; the old version's context is collected.
			const int32_t firstID = OnlyPlugin().ID;
			ReplaceInFile(source, "Hello from", "Goodbye from");
			CHECK(PluginManager::ReloadChangedPlugins());
			REQUIRE_MESSAGE(OnlyPlugin().Status == PluginStatus::Loaded, OnlyPlugin().Error);
			CHECK(OnlyPlugin().ID != firstID);
			CHECK(Hello() == "Goodbye from Reloadable");
			CHECK(log.Count("still referenced") == 0);

			// A failed build keeps the loaded version and reports the compiler's errors.
			ReplaceInFile(source, "Log.Info(\"Loaded\");", "Log.Info(\"Loaded\")");
			CHECK(PluginManager::ReloadChangedPlugins());
			CHECK(OnlyPlugin().Status == PluginStatus::BuildFailed);
			CHECK(OnlyPlugin().IsLoaded());
			CHECK(OnlyPlugin().Error.find("error CS1002") != std::string::npos);
			CHECK(log.Contains({ "Plugin 'Reloadable' failed to build (the previous build stays loaded)", "error CS1002" }));
			CHECK(Hello() == "Goodbye from Reloadable");
			// Nothing changed since: no new attempt.
			CHECK_FALSE(PluginManager::ReloadChangedPlugins());

			// Removing the project unloads the plugin.
			std::error_code error;
			std::filesystem::remove_all(created->Directory, error);
			REQUIRE_FALSE(error);
			CHECK(PluginManager::ReloadChangedPlugins());
			CHECK(PluginManager::GetPlugins().empty());
			CHECK_FALSE(PluginManager::GetRegistry().FindScriptFunction("Reloadable.Hello"));
			CHECK_FALSE(PluginManager::HasLoadedPlugins());
		}
	}

}
