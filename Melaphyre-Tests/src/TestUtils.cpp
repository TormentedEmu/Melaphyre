#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Renderer/ShaderCompiler.h"

#include <doctest/doctest.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace Melaphyre::Tests {

	namespace {

		std::filesystem::path s_ExecutablePath;

		void SplitFilters(std::string_view value, std::vector<std::string_view>& filters)
		{
			while (!value.empty())
			{
				const size_t comma = value.find(',');
				filters.push_back(value.substr(0, comma));
				if (comma == std::string_view::npos)
					break;
				value.remove_prefix(comma + 1);
			}
		}

		bool IsTrueValue(std::string_view value)
		{
			return value.empty() || value == "1" || StringUtils::EqualsIgnoreCase(value, "true") || StringUtils::EqualsIgnoreCase(value, "yes") || StringUtils::EqualsIgnoreCase(value, "on");
		}

	}

	bool MayRunSuite(std::span<const std::string_view> arguments, std::string_view suite)
	{
		constexpr std::array<std::string_view, 13> listingOptions = { "list-test-cases", "ltc", "list-test-suites", "lts", "list-reporters", "lr", "help", "h", "?", "version", "v", "count", "c" };

		std::vector<std::string_view> includes;
		std::vector<std::string_view> excludes;
		for (std::string_view option : arguments)
		{
			// doctest accepts -name, --name and the --dt-name forms.
			if (option.starts_with("--"))
				option.remove_prefix(2);
			else if (option.starts_with("-"))
				option.remove_prefix(1);
			else
				continue;
			if (option.starts_with("dt-"))
				option.remove_prefix(3);

			const size_t equals = option.find('=');
			const std::string_view name = option.substr(0, equals);
			const std::string_view value = equals == std::string_view::npos ? std::string_view() : option.substr(equals + 1);
			if (std::find(listingOptions.begin(), listingOptions.end(), name) != listingOptions.end() && IsTrueValue(value))
				return false;
			if (name == "test-suite" || name == "ts")
				SplitFilters(value, includes);
			else if (name == "test-suite-exclude" || name == "tse")
				SplitFilters(value, excludes);
		}

		const auto matchesSuite = [suite](std::string_view filter) { return MatchesWildcard(suite, filter); };
		if (std::any_of(excludes.begin(), excludes.end(), matchesSuite))
			return false;
		return includes.empty() || std::any_of(includes.begin(), includes.end(), matchesSuite);
	}

	bool HasShaderCompiler()
	{
		static const Result<std::filesystem::path> s_Compiler = ShaderCompiler::FindCompiler();
		if (s_Compiler.IsError())
			MESSAGE("skipped: no shader compiler (" << s_Compiler.GetError() << ")");
		return s_Compiler.IsOk();
	}

	bool MatchesWildcard(std::string_view text, std::string_view pattern)
	{
		size_t textIndex = 0;
		size_t patternIndex = 0;
		size_t starPattern = std::string_view::npos;
		size_t starText = 0;
		while (textIndex < text.size())
		{
			if (patternIndex < pattern.size() && (pattern[patternIndex] == '?' || StringUtils::ToLowerASCII(pattern[patternIndex]) == StringUtils::ToLowerASCII(text[textIndex])))
			{
				textIndex++;
				patternIndex++;
			}
			else if (patternIndex < pattern.size() && pattern[patternIndex] == '*')
			{
				starPattern = patternIndex++;
				starText = textIndex;
			}
			else if (starPattern != std::string_view::npos)
			{
				patternIndex = starPattern + 1;
				textIndex = ++starText;
			}
			else
			{
				return false;
			}
		}
		while (patternIndex < pattern.size() && pattern[patternIndex] == '*')
			patternIndex++;
		return patternIndex == pattern.size();
	}

	void SetExecutablePath(const char* argv0)
	{
		Result<std::filesystem::path> path = FileSystem::GetExecutablePath();
		s_ExecutablePath = path ? *path : std::filesystem::absolute(argv0);
	}

	const std::filesystem::path& GetExecutablePath()
	{
		return s_ExecutablePath;
	}

	ScopedEnvironmentVariable::ScopedEnvironmentVariable(std::string name, std::string_view value)
		: m_Name(std::move(name)), m_Previous(Platform::GetEnv(m_Name))
	{
		const Result<void> set = Platform::SetEnv(m_Name, value);
		REQUIRE_MESSAGE(set.IsOk(), (set.IsOk() ? std::string() : set.GetError()));
	}

	ScopedEnvironmentVariable::~ScopedEnvironmentVariable()
	{
		// Restoring is best effort: a destructor must not fail the test (or throw).
		if (m_Previous)
			static_cast<void>(Platform::SetEnv(m_Name, *m_Previous));
		else
			static_cast<void>(Platform::UnsetEnv(m_Name));
	}

	ScopedMount::ScopedMount(std::filesystem::path root, Ref<PackageArchive> archive)
		: m_Root(std::move(root))
	{
		VirtualFileSystem::Mount(m_Root, std::move(archive));
	}

	ScopedMount::~ScopedMount()
	{
		VirtualFileSystem::Unmount(m_Root);
	}

	TemporaryDirectory::TemporaryDirectory(std::string_view name)
	{
		m_Path = std::filesystem::temp_directory_path() / fmt::format("{}-{:016x}", name, static_cast<uint64_t>(UUID()));
		std::filesystem::create_directories(m_Path);
	}

	TemporaryDirectory::~TemporaryDirectory()
	{
		std::error_code error;
		std::filesystem::remove_all(m_Path, error);
	}

}
