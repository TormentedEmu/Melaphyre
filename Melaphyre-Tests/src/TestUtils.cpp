#include "TestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/UUID.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::Tests {

	namespace {

		std::filesystem::path s_ExecutablePath;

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
