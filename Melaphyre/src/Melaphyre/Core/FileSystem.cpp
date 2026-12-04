#include "mppch.h"
#include "FileSystem.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Unicode.h"

#include <cerrno>
#include <fstream>
#include <system_error>
#include <type_traits>

namespace Melaphyre {

	namespace {

		// errno describes why the last fstream open failed (the standard libraries we support set it).
		std::string DescribeErrno(int error)
		{
			return error != 0 ? std::generic_category().message(error) : std::string("unknown error");
		}

		Result<uint64_t> GetReadableFileSize(const std::filesystem::path& path)
		{
			std::error_code error;
			const std::filesystem::file_status status = std::filesystem::status(path, error);
			if (status.type() == std::filesystem::file_type::not_found)
				return Error("'{}' does not exist", path);
			if (error)
				return Error("Cannot access '{}': {}", path, error.message());
			if (std::filesystem::is_directory(status))
				return Error("'{}' is a directory, not a file", path);

			const uintmax_t size = std::filesystem::file_size(path, error);
			if (error)
				return Error("Cannot determine the size of '{}': {}", path, error.message());
			return static_cast<uint64_t>(size);
		}

		// Native paths are UTF-8 on POSIX and UTF-16 on Windows. Templates, so that only the branch
		// for the platform's character type is instantiated.
		template<typename Char>
		std::string NativeToUTF8(const std::basic_string<Char>& native)
		{
			if constexpr (std::is_same_v<Char, char>)
				return native;
			else
				return Unicode::ToUTF8(native);
		}

		template<typename Char = std::filesystem::path::value_type>
		std::basic_string<Char> UTF8ToNative(std::string_view text)
		{
			if constexpr (std::is_same_v<Char, char>)
				return std::string(text);
			else
				return Unicode::ToWide(text);
		}

		Result<void> ReadExactly(const std::filesystem::path& path, char* destination, uint64_t size)
		{
			errno = 0;
			std::ifstream stream(path, std::ios::binary);
			if (!stream)
				return Error("Cannot open '{}' for reading: {}", path, DescribeErrno(errno));

			if (size > 0 && !stream.read(destination, static_cast<std::streamsize>(size)))
				return Error("Cannot read '{}': only {} of {} bytes could be read", path, stream.gcount(), size);
			return {};
		}

	}

	Result<std::string> FileSystem::ReadText(const std::filesystem::path& path)
	{
		Result<uint64_t> size = GetReadableFileSize(path);
		if (!size)
			return Error(size.GetError());

		// A corrupt or enormous file must produce an error, not an exception.
		std::string text;
		try
		{
			text.resize(static_cast<size_t>(*size));
		}
		catch (const std::bad_alloc&)
		{
			return Error("Cannot read '{}': not enough memory for {} bytes", path, *size);
		}
		if (Result<void> read = ReadExactly(path, text.data(), *size); !read)
			return Error(read.GetError());

		constexpr std::string_view ByteOrderMark = "\xEF\xBB\xBF";
		if (text.starts_with(ByteOrderMark))
			text.erase(0, ByteOrderMark.size());
		return text;
	}

	Result<ScopedBuffer> FileSystem::ReadBinary(const std::filesystem::path& path)
	{
		Result<uint64_t> size = GetReadableFileSize(path);
		if (!size)
			return Error(size.GetError());

		ScopedBuffer buffer;
		try
		{
			buffer = ScopedBuffer(*size);
		}
		catch (const std::bad_alloc&)
		{
			return Error("Cannot read '{}': not enough memory for {} bytes", path, *size);
		}
		if (Result<void> read = ReadExactly(path, buffer.As<char>(), *size); !read)
			return Error(read.GetError());
		return buffer;
	}

	Result<void> FileSystem::WriteText(const std::filesystem::path& path, std::string_view text)
	{
		return WriteBinary(path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
	}

	Result<void> FileSystem::WriteBinary(const std::filesystem::path& path, std::span<const uint8_t> data)
	{
		if (IsDirectory(path))
			return Error("Cannot write '{}': it is a directory", path);

		errno = 0;
		std::ofstream stream(path, std::ios::binary | std::ios::trunc);
		if (!stream)
			return Error("Cannot open '{}' for writing: {}", path, DescribeErrno(errno));

		stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
		stream.close();
		if (!stream)
			return Error("Cannot write {} bytes to '{}' (is the disk full?)", data.size(), path);
		return {};
	}

	Result<void> FileSystem::WriteTextAtomic(const std::filesystem::path& path, std::string_view text)
	{
		return WriteBinaryAtomic(path, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
	}

	bool FileSystem::Exists(const std::filesystem::path& path)
	{
		std::error_code error;
		return std::filesystem::exists(path, error);
	}

	bool FileSystem::IsDirectory(const std::filesystem::path& path)
	{
		std::error_code error;
		return std::filesystem::is_directory(path, error);
	}

	Result<void> FileSystem::CreateDirectories(const std::filesystem::path& path)
	{
		if (path.empty())
			return Error("Cannot create a directory with an empty path");

		std::error_code error;
		std::filesystem::create_directories(path, error);
		if (error)
			return Error("Cannot create directory '{}': {}", path, error.message());
		if (!IsDirectory(path))
			return Error("Cannot create directory '{}': a file with that name exists", path);
		return {};
	}

	Result<std::filesystem::path> FileSystem::GetExecutableDirectory()
	{
		Result<std::filesystem::path> executable = GetExecutablePath();
		if (!executable)
			return executable;
		return executable->parent_path();
	}

	Result<std::filesystem::path> FileSystem::GetResourcesDirectory()
	{
		if (std::optional<std::string> overridden = Platform::GetEnv("MELAPHYRE_RESOURCES"); overridden && !overridden->empty())
		{
			std::error_code error;
			std::filesystem::path directory = std::filesystem::absolute(FromUTF8(*overridden), error);
			if (error)
				return Error("MELAPHYRE_RESOURCES ('{}') is not a valid path: {}", *overridden, error.message());
			return directory;
		}

		Result<std::filesystem::path> executableDirectory = GetExecutableDirectory();
		if (!executableDirectory)
			return executableDirectory;
		return *executableDirectory / "Resources";
	}

	std::string FileSystem::ToUTF8(const std::filesystem::path& path)
	{
		return NativeToUTF8(path.native());
	}

	std::filesystem::path FileSystem::FromUTF8(std::string_view text)
	{
		return std::filesystem::path(UTF8ToNative(text));
	}

}
