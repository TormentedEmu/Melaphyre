#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre::Tests {

	inline constexpr std::string_view ChildProcessFlag = "--mp-test-child";

	void SetExecutablePath(const char* argv0);
	const std::filesystem::path& GetExecutablePath();

	// Whether a run with these doctest arguments (argv without the program name) may include the test
	// suite `suite`: false when a --test-suite-exclude filter matches it, when --test-suite filters exist
	// and none matches it, or for listing/help runs. Lets runs without a suite skip its expensive setup
	// (a GPU device, the .NET runtime).
	bool MayRunSuite(std::span<const std::string_view> arguments, std::string_view suite);
	// doctest's filter syntax: '*' and '?' wildcards, case-insensitive.
	bool MatchesWildcard(std::string_view text, std::string_view pattern);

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
