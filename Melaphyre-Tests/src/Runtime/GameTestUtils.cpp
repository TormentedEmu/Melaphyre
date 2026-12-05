#include "Runtime/GameTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"

#include <doctest/doctest.h>
#include <spdlog/fmt/fmt.h>

namespace Melaphyre::Tests {

	namespace {

		// A camera and one entity with a script: {0} scene name, {1} script path, {2} properties.
		constexpr std::string_view ScriptSceneTemplate = R"(FileVersion: 1
Scene: {0}
Entities:
  - Entity: 1001
    EntityInfo: {{ Name: Main Camera, Tag: MainCamera }}
    Transform: {{ Translation: [0, 1, 5] }}
    Camera: {{ Primary: true }}
  - Entity: 1002
    EntityInfo: {{ Name: Logic }}
    MeshRenderer: {{ Mesh: Builtin/Cube }}
    Script:
      Scripts:
        - {{ Script: !asset {1}, Properties: {2} }}
)";

	}

	TestGameProject::TestGameProject(std::string_view name, std::string_view extraProjectYaml)
		: m_Directory("MelaphyreGame")
	{
		Write("Game.mproj", fmt::format("FileVersion: 1\nProject:\n  Name: {}\n  StartScene: Assets/Scenes/Main.scene\n  AssetDirectory: Assets\nPlayer:\n  Width: 320\n  Height: 180\n{}", name, extraProjectYaml));
	}

	void TestGameProject::Write(std::string_view relativePath, std::string_view contents) const
	{
		const std::filesystem::path path = m_Directory.GetPath() / FileSystem::FromUTF8(relativePath);
		REQUIRE(FileSystem::CreateDirectories(path.parent_path()).IsOk());
		const Result<void> written = FileSystem::WriteText(path, contents);
		REQUIRE_MESSAGE(written.IsOk(), (written.IsOk() ? std::string() : written.GetError()));
	}

	void TestGameProject::WriteScriptScene(std::string_view name, std::string_view script, std::string_view properties) const
	{
		Write(fmt::format("Assets/Scenes/{}.scene", name), fmt::format(ScriptSceneTemplate, name, script, properties));
	}

	std::string TestGameProject::GetDirectoryText() const
	{
		return FileSystem::ToUTF8(m_Directory.GetPath());
	}

	std::filesystem::path GetRuntimeExecutable()
	{
#if defined(MP_PLATFORM_WINDOWS)
		constexpr std::string_view Name = "Melaphyre-Runtime.exe";
#else
		constexpr std::string_view Name = "Melaphyre-Runtime";
#endif
		return GetExecutablePath().parent_path() / Name;
	}

	ProcessResult RunProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments, std::chrono::seconds timeout)
	{
		Result<ProcessResult> result = Process::Run(executable, arguments, executable.parent_path(), timeout);
		REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? std::string() : result.GetError()));
		INFO(result->StdOut << result->StdErr);
		REQUIRE_FALSE(result->TimedOut);
		return std::move(result).GetValue();
	}

	ProcessResult RunRuntime(const std::vector<std::string>& arguments, std::chrono::seconds timeout)
	{
		const std::filesystem::path runtime = GetRuntimeExecutable();
		REQUIRE_MESSAGE(FileSystem::Exists(runtime), "build Melaphyre-Runtime first: " << runtime.string());
		return RunProcess(runtime, arguments, timeout);
	}

}
