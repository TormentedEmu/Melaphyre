#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Plugins/DotNetHost.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Scene.h"

#include <doctest/doctest.h>

// The plugin manager's behaviour that needs no runtime: disabled project plugins, a missing runtime and
// the context scene.

namespace Melaphyre::Tests {

	namespace {

		// Restarts the plugin manager with another specification and a project with two plugin projects,
		// restoring both afterwards.
		class ScopedPluginManager
		{
		public:
			explicit ScopedPluginManager(PluginManagerSpecification specification)
				: m_Directory("MelaphyrePluginManager"), m_PreviousSpecification(PluginManager::GetSpecification()), m_PreviousProject(Project::GetActive())
			{
				Result<Ref<Project>> project = Project::Create(m_Directory.GetPath(), "Plugged");
				REQUIRE(project.IsOk());
				for (std::string_view name : { "Alpha", "Beta" })
				{
					const std::filesystem::path file = (*project)->GetPluginsDirectory() / name / (std::string(name) + ".csproj");
					REQUIRE(FileSystem::CreateDirectories(file.parent_path()).IsOk());
					REQUIRE(FileSystem::WriteText(file, "<Project Sdk=\"Microsoft.NET.Sdk\" />").IsOk());
				}
				Project::SetActive(*project);
				specification.DotNetDirectory = m_Directory / "NoDotNet";
				PluginManager::SetSpecification(specification);
			}

			~ScopedPluginManager()
			{
				Project::SetActive(m_PreviousProject);
				PluginManager::SetSpecification(m_PreviousSpecification);
				PluginManager::LoadProjectPlugins();
			}

			ScopedPluginManager(const ScopedPluginManager&) = delete;
			ScopedPluginManager& operator=(const ScopedPluginManager&) = delete;
		private:
			TemporaryDirectory m_Directory;
			PluginManagerSpecification m_PreviousSpecification;
			Ref<Project> m_PreviousProject;
		};

	}

	TEST_SUITE("Plugins")
	{
		TEST_CASE("Plugins: disabled project plugins are neither listed nor loaded")
		{
			PluginManagerSpecification specification;
			specification.ProjectPlugins = false;
			ScopedPluginManager manager(specification);
			ScriptLogCapture log;
			PluginManager::LoadProjectPlugins();
			CHECK(PluginManager::GetPlugins().empty());
			CHECK_FALSE(PluginManager::ReloadChangedPlugins());
			PluginManager::Update();
			CHECK(PluginManager::GetPlugins().empty());
			CHECK(log.Count("plugins are unavailable") == 0);
		}

		TEST_CASE("Plugins: without a runtime the project's plugins are reported once and the engine runs on")
		{
			// The DotNet suite starts the process's runtime, which cannot be stopped; this case covers the
			// processes without one (the unit tests, builds without .NET support).
			if (DotNetHost::IsRunning())
			{
				MESSAGE("the .NET runtime runs in this process; covered by runs without the DotNet suite");
				return;
			}
			ScopedPluginManager manager({});
			ScriptLogCapture log;
			PluginManager::LoadProjectPlugins();
			const std::vector<PluginInfo>& plugins = PluginManager::GetPlugins();
			REQUIRE(plugins.size() == 2);
			for (const PluginInfo& plugin : plugins)
			{
				CHECK(plugin.Status == PluginStatus::Unavailable);
				CHECK_FALSE(plugin.IsLoaded());
				CHECK_FALSE(plugin.Error.empty());
			}
			CHECK(log.Count("C# plugins are unavailable") == 1);
			CHECK(log.Contains({ "Not loaded: Alpha, Beta" }));
			// Change checks stay quiet once the failure was reported.
			PluginManager::Update();
			CHECK(log.Count("C# plugins are unavailable") == 1);
			CHECK(PluginStatusToString(plugins.front().Status) == "Unavailable");
		}

		TEST_CASE("Plugins: the context scene follows callbacks, playing scenes and the edit scene")
		{
			REQUIRE(PluginManager::GetContextScene() == nullptr);
			Ref<Scene> edit = CreateRef<Scene>("Edit");
			PluginManager::SetEditScene(edit);
			CHECK(PluginManager::GetContextScene() == edit.get());

			Scene playing("Playing");
			playing.OnRuntimeStart();
			CHECK(PluginManager::IsAnySceneRunning());
			CHECK(PluginManager::GetContextScene() == &playing);
			{
				Scene other("Other");
				PluginManager::ContextSceneScope scope(&other);
				CHECK(PluginManager::GetContextScene() == &other);
				{
					PluginManager::ContextSceneScope inner(nullptr);
					CHECK(PluginManager::GetContextScene() == nullptr);
				}
				CHECK(PluginManager::GetContextScene() == &other);
			}
			playing.OnRuntimeStop();
			CHECK_FALSE(PluginManager::IsAnySceneRunning());
			CHECK(PluginManager::GetContextScene() == edit.get());

			// The manager does not keep the edit scene alive.
			edit.reset();
			CHECK(PluginManager::GetContextScene() == nullptr);
		}
	}

}
