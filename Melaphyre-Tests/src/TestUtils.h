#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Melaphyre::Tests {

	inline constexpr std::string_view ChildProcessFlag = "--mp-test-child";

	void SetExecutablePath(const char* argv0);
	const std::filesystem::path& GetExecutablePath();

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
