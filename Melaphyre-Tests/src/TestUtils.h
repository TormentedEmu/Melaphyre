#pragma once

#include "Melaphyre/Core/Base.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {
	class PackageArchive;
}

namespace Melaphyre::Tests {

	inline constexpr std::string_view ChildProcessFlag = "--mp-test-child";
	// When this environment variable is set, Melaphyre-Tests stands in for Melaphyre-Runtime (export
	// tests copy it into an engine build; the exporter starts it with runtime arguments, so the mode
	// cannot be an argument). Values: FakeRuntimeCurrent, FakeRuntimeOther, FakeRuntimeOld.
	inline constexpr std::string_view FakeRuntimeVariable = "MELAPHYRE_TEST_FAKE_RUNTIME";
	// --version reports this build's identity; a game run exits 0 without doing anything (no report).
	inline constexpr std::string_view FakeRuntimeCurrent = "current";
	// --version reports the identity of other sources.
	inline constexpr std::string_view FakeRuntimeOther = "other";
	// --version is an unknown option (exit code 2): a runtime from before build identities.
	inline constexpr std::string_view FakeRuntimeOld = "old";

	void SetExecutablePath(const char* argv0);
	const std::filesystem::path& GetExecutablePath();

	// Whether a run with these doctest arguments (argv without the program name) may include the test
	// suite `suite`: false when a --test-suite-exclude filter matches it, when --test-suite filters exist
	// and none matches it, or for listing/help runs. Lets runs without a suite skip its expensive setup
	// (a GPU device, the .NET runtime).
	bool MayRunSuite(std::span<const std::string_view> arguments, std::string_view suite);
	// doctest's filter syntax: '*' and '?' wildcards, case-insensitive.
	bool MatchesWildcard(std::string_view text, std::string_view pattern);
	// Whether dxc can run (Renderer/ShaderCompiler.h). Tests that compile surface shaders return early
	// without it, saying so, the way GPU tests skip without a device; the test run prints "[dxc]" with
	// the compiler it found, so a run that skipped them shows it.
	bool HasShaderCompiler();

	// Sets an environment variable for its lifetime (child processes inherit it) and restores the
	// previous state afterwards. Main thread only, like Platform::SetEnv.
	class ScopedEnvironmentVariable
	{
	public:
		ScopedEnvironmentVariable(std::string name, std::string_view value);
		~ScopedEnvironmentVariable();

		ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
		ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;
	private:
		std::string m_Name;
		std::optional<std::string> m_Previous;
	};

	// Mounts a package archive over a folder for its lifetime, so a failing check never leaves it mounted.
	class ScopedMount
	{
	public:
		ScopedMount(std::filesystem::path root, Ref<PackageArchive> archive);
		~ScopedMount();

		ScopedMount(const ScopedMount&) = delete;
		ScopedMount& operator=(const ScopedMount&) = delete;
	private:
		std::filesystem::path m_Root;
	};

	// A fresh, empty directory under the system temporary directory, removed on destruction.
	class TemporaryDirectory
	{
	public:
		explicit TemporaryDirectory(std::string_view name = "MelaphyreTest");
		~TemporaryDirectory();

		TemporaryDirectory(const TemporaryDirectory&) = delete;
		TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

		const std::filesystem::path& GetPath() const { return m_Path; }
		std::filesystem::path operator/(const std::filesystem::path& relative) const { return m_Path / relative; }
	private:
		std::filesystem::path m_Path;
	};

}
