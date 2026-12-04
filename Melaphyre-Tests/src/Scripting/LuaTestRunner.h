#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Melaphyre::Tests {

	struct LuaTestResult
	{
		std::string Suite;
		std::string Name;
		bool Passed = true;
		std::string Message;
		std::filesystem::path File; // where the failure happened (absolute when inside the Lua test folder)
		int Line = 0;
	};

	struct LuaTestRun
	{
		std::vector<LuaTestResult> Results;
		std::string LoadError; // the file or the harness could not run
		// API coverage of the run (when recorded): counts per coverage id and their labels.
		std::vector<uint32_t> Coverage;
		std::vector<std::string> CoverageLabels;
	};

	// Melaphyre-Tests/Lua (MP_TEST_LUA_DIR).
	std::filesystem::path GetLuaTestDirectory();
	// Every *.test.lua file below the Lua test folder, sorted.
	std::vector<std::filesystem::path> FindLuaTestFiles();

	// Runs one Lua test file in a fresh playing scene (fixed step 1/60 s, random seed 0, input by
	// injection only). Every script below Lua/Scripts is available as Assets/Scripts/<path>.
	LuaTestRun RunLuaTestFile(const std::filesystem::path& file, bool recordCoverage = false);

}
