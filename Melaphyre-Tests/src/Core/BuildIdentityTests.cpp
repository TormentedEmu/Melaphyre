#include <doctest/doctest.h>

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "TestUtils.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// The generator of the build identity (cmake/GenerateBuildInfo.cmake), run over a small git repository
// that has the engine's folder names.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	class IdentityRepository
	{
	public:
		IdentityRepository()
		{
			std::filesystem::create_directories(m_Source);
			Git({ "init", "--quiet" });
			Write("Melaphyre/Engine.cpp", "int Engine();\n");
			Write("Scripts/build.py", "print('build')\n");
			Commit("First");
		}

		void Write(std::string_view file, std::string_view text)
		{
			const std::filesystem::path path = m_Source / FileSystem::FromUTF8(file);
			std::filesystem::create_directories(path.parent_path());
			REQUIRE(FileSystem::WriteTextAtomic(path, text).IsOk());
		}

		void Commit(std::string_view message)
		{
			Git({ "add", "--all" });
			Git({ "commit", "--quiet", "--message", std::string(message) });
		}

		void Git(std::vector<std::string> arguments)
		{
			// The machine's own git settings (identity, signing, hooks, line ends) must not matter.
			std::vector<std::string> all = { "-c", "user.name=Test", "-c", "user.email=test@example.invalid", "-c", "commit.gpgsign=false", "-c", "core.autocrlf=false", "-c", "core.hooksPath=" };
			all.insert(all.end(), arguments.begin(), arguments.end());
			Run(FileSystem::FromUTF8(MP_TEST_GIT_EXECUTABLE), all);
		}

		// Runs the generator and returns the value of `name` ("Identity") in the header it wrote.
		std::string Generate(std::string_view name = "Identity")
		{
			Run(FileSystem::FromUTF8(MP_TEST_CMAKE_EXECUTABLE),
				{ "-DMP_SOURCE_DIR=" + FileSystem::ToUTF8(m_Source), "-DMP_OUTPUT=" + FileSystem::ToUTF8(GetHeader()), "-DMP_VERSION=1.2.3",
					"-DMP_GIT_EXECUTABLE=" + std::string(MP_TEST_GIT_EXECUTABLE), "-P", std::string(MP_SOURCE_DIR) + "/cmake/GenerateBuildInfo.cmake" });
			Result<std::string> header = FileSystem::ReadText(GetHeader());
			REQUIRE(header.IsOk());
			const std::string start = std::string(name) + " = \"";
			const size_t begin = header->find(start);
			REQUIRE(begin != std::string::npos);
			return header->substr(begin + start.size(), header->find('"', begin + start.size()) - begin - start.size());
		}

		std::filesystem::path GetHeader() const { return m_Directory / "BuildIdentity.h"; }
	private:
		void Run(const std::filesystem::path& executable, const std::vector<std::string>& arguments)
		{
			ProcessRunOptions options;
			options.WorkingDirectory = m_Source;
			options.Timeout = std::chrono::minutes(1);
			Result<ProcessResult> result = Process::Run(executable, arguments, options);
			REQUIRE_MESSAGE(result.IsOk(), (result.IsOk() ? std::string() : result.GetError()));
			REQUIRE_MESSAGE(result->ExitCode == 0, result->StdErr);
		}
	private:
		TemporaryDirectory m_Directory{ "MelaphyreBuildIdentity" };
		std::filesystem::path m_Source = m_Directory / "Source";
	};

	bool HasGit()
	{
		if (!std::string_view(MP_TEST_GIT_EXECUTABLE).empty())
			return true;
		MESSAGE("git was not found when the build was configured");
		return false;
	}

}

TEST_SUITE("Core")
{
	TEST_CASE("Build identity: a commit that changes no engine file keeps it")
	{
		if (!HasGit())
			return;
		IdentityRepository repository;
		const std::string identity = repository.Generate();
		CHECK(identity.starts_with("1.2.3+"));
		CHECK(identity.size() == std::string_view("1.2.3+").size() + 12);
		const std::string commit = repository.Generate("Commit");
		CHECK(commit.size() == 40);

		std::filesystem::last_write_time(repository.GetHeader(), std::filesystem::last_write_time(repository.GetHeader()) - std::chrono::hours(1));
		const std::filesystem::file_time_type written = std::filesystem::last_write_time(repository.GetHeader());
		repository.Write("Scripts/build.py", "print('changed')\n");
		CHECK(repository.Generate() == identity);
		repository.Commit("Scripts only");
		CHECK(repository.Generate() == identity);
		// The header is not even rewritten, so nothing is built again.
		const bool untouched = std::filesystem::last_write_time(repository.GetHeader()) == written;
		CHECK(untouched);
		CHECK(repository.Generate("Commit") == commit);

		// Engine sources that return to what they were have the identity they had.
		repository.Write("Melaphyre/Engine.cpp", "int Engine(int);\n");
		repository.Commit("Engine");
		CHECK(repository.Generate() != identity);
		CHECK(repository.Generate("Commit") != commit);
		repository.Write("Melaphyre/Engine.cpp", "int Engine();\n");
		repository.Commit("Engine back");
		CHECK(repository.Generate() == identity);
	}

	TEST_CASE("Build identity: uncommitted and new engine files change it")
	{
		if (!HasGit())
			return;
		IdentityRepository repository;
		const std::string clean = repository.Generate();

		repository.Write("Melaphyre/Engine.cpp", "int Engine(float);\n");
		const std::string changed = repository.Generate();
		CHECK(changed.starts_with(clean + ".dirty."));
		// The same changes on top of another commit with the same engine sources are the same build.
		repository.Write("Docs/Readme.md", "Hello\n");
		repository.Git({ "add", "Docs" });
		repository.Git({ "commit", "--quiet", "--message", "Docs only" });
		CHECK(repository.Generate() == changed);

		repository.Write("Melaphyre/Added.cpp", "int Added();\n");
		const std::string added = repository.Generate();
		CHECK(added.starts_with(clean + ".dirty."));
		CHECK(added != changed);

		repository.Commit("Engine");
		CHECK(repository.Generate().find(".dirty.") == std::string::npos);
	}

	TEST_CASE("Build identity: without a commit it is unknown")
	{
		if (!HasGit())
			return;
		IdentityRepository repository;
		const std::string identity = repository.Generate();
		// No commit yet: there is nothing to name.
		repository.Git({ "checkout", "--quiet", "--orphan", "empty" });
		CHECK(repository.Generate() == "1.2.3+unknown");
		CHECK(repository.Generate() != identity);
	}
}
