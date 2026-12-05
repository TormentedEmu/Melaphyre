#pragma once

#include "TestUtils.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre::Tests {

	// A small game project in a temporary directory for runtime and export tests:
	// <Name>.mproj (start scene Assets/Scenes/Main.scene) plus the files a test writes.
	class TestGameProject
	{
	public:
		explicit TestGameProject(std::string_view name = "Test Game", std::string_view extraProjectYaml = {});

		// Writes a file (parent folders are created) relative to the project directory.
		void Write(std::string_view relativePath, std::string_view contents) const;
		// Writes Assets/Scenes/<name>.scene: a camera and one entity running `script` (an asset path)
		// with the given properties (a YAML flow map, "{ }" for none).
		void WriteScriptScene(std::string_view name, std::string_view script, std::string_view properties = "{ }") const;

		const std::filesystem::path& GetDirectory() const { return m_Directory.GetPath(); }
		std::string GetDirectoryText() const;
	private:
		TemporaryDirectory m_Directory;
	};

	// Melaphyre-Runtime next to the test executable (Melaphyre-Tests depends on it).
	std::filesystem::path GetRuntimeExecutable();
	// Runs an executable and fails the test (REQUIRE) when it cannot start or times out.
	ProcessResult RunProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments, std::chrono::seconds timeout = std::chrono::seconds(300));
	ProcessResult RunRuntime(const std::vector<std::string>& arguments, std::chrono::seconds timeout = std::chrono::seconds(300));

}
