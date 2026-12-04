#include "mppch.h"
#include "MiniaudioFileSystem.h"

#include "Melaphyre/Core/FileSystem.h"

#include <fstream>

namespace Melaphyre {

	namespace {

		// The callbacks run inside miniaudio's C code: no exception may leave them.

		std::filebuf* ToFile(ma_vfs_file file)
		{
			return static_cast<std::filebuf*>(file);
		}

		ma_result OnOpen(ma_vfs*, const char* path, ma_uint32 openMode, ma_vfs_file* outFile)
		{
			if (!outFile)
				return MA_INVALID_ARGS;
			*outFile = nullptr;
			if (!path)
				return MA_INVALID_ARGS;
			if ((openMode & MA_OPEN_MODE_WRITE) != 0)
				return MA_ACCESS_DENIED;

			try
			{
				auto file = std::make_unique<std::filebuf>();
				if (!file->open(FileSystem::FromUTF8(path), std::ios::in | std::ios::binary))
					return MA_DOES_NOT_EXIST;
				*outFile = file.release(); // owned by miniaudio until OnClose
				return MA_SUCCESS;
			}
			catch (const std::exception& exception)
			{
				MP_CORE_ERROR("Audio: cannot open '{}': {}", path, exception.what());
				return MA_ERROR;
			}
		}

		ma_result OnOpenW(ma_vfs*, const wchar_t*, ma_uint32, ma_vfs_file* outFile)
		{
			// The engine only passes UTF-8 paths.
			if (outFile)
				*outFile = nullptr;
			return MA_NOT_IMPLEMENTED;
		}

		ma_result OnClose(ma_vfs*, ma_vfs_file file)
		{
			if (!file)
				return MA_INVALID_ARGS;
			std::unique_ptr<std::filebuf> owned(ToFile(file));
			return owned->close() ? MA_SUCCESS : MA_ERROR;
		}

		ma_result OnRead(ma_vfs*, ma_vfs_file file, void* destination, size_t sizeInBytes, size_t* bytesRead)
		{
			if (bytesRead)
				*bytesRead = 0;
			if (!file || (!destination && sizeInBytes > 0))
				return MA_INVALID_ARGS;

			size_t total = 0;
			char* bytes = static_cast<char*>(destination);
			while (total < sizeInBytes)
			{
				// sgetn takes a signed count: read in pieces that fit.
				const size_t request = std::min<size_t>(sizeInBytes - total, static_cast<size_t>(std::numeric_limits<std::streamsize>::max()));
				const std::streamsize read = ToFile(file)->sgetn(bytes + total, static_cast<std::streamsize>(request));
				if (read <= 0)
					break;
				total += static_cast<size_t>(read);
			}
			if (bytesRead)
				*bytesRead = total;
			return total == 0 && sizeInBytes > 0 ? MA_AT_END : MA_SUCCESS;
		}

		ma_result OnWrite(ma_vfs*, ma_vfs_file, const void*, size_t, size_t* bytesWritten)
		{
			if (bytesWritten)
				*bytesWritten = 0;
			return MA_ACCESS_DENIED;
		}

		ma_result OnSeek(ma_vfs*, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin)
		{
			if (!file)
				return MA_INVALID_ARGS;
			std::ios::seekdir direction = std::ios::beg;
			if (origin == ma_seek_origin_current)
				direction = std::ios::cur;
			else if (origin == ma_seek_origin_end)
				direction = std::ios::end;
			const std::streampos position = ToFile(file)->pubseekoff(static_cast<std::streamoff>(offset), direction, std::ios::in);
			return position == std::streampos(std::streamoff(-1)) ? MA_BAD_SEEK : MA_SUCCESS;
		}

		ma_result OnTell(ma_vfs*, ma_vfs_file file, ma_int64* cursor)
		{
			if (!file || !cursor)
				return MA_INVALID_ARGS;
			const std::streampos position = ToFile(file)->pubseekoff(0, std::ios::cur, std::ios::in);
			if (position == std::streampos(std::streamoff(-1)))
				return MA_ERROR;
			*cursor = static_cast<ma_int64>(std::streamoff(position));
			return MA_SUCCESS;
		}

		ma_result OnInfo(ma_vfs*, ma_vfs_file file, ma_file_info* info)
		{
			if (!file || !info)
				return MA_INVALID_ARGS;
			std::filebuf* buffer = ToFile(file);
			const std::streampos current = buffer->pubseekoff(0, std::ios::cur, std::ios::in);
			const std::streampos end = buffer->pubseekoff(0, std::ios::end, std::ios::in);
			const std::streampos invalid = std::streampos(std::streamoff(-1));
			if (current == invalid || end == invalid || buffer->pubseekpos(current, std::ios::in) == invalid)
				return MA_ERROR;
			info->sizeInBytes = static_cast<ma_uint64>(std::streamoff(end));
			return MA_SUCCESS;
		}

	}

	MiniaudioFileSystem::MiniaudioFileSystem()
	{
		Callbacks.onOpen = OnOpen;
		Callbacks.onOpenW = OnOpenW;
		Callbacks.onClose = OnClose;
		Callbacks.onRead = OnRead;
		Callbacks.onWrite = OnWrite;
		Callbacks.onSeek = OnSeek;
		Callbacks.onTell = OnTell;
		Callbacks.onInfo = OnInfo;
	}

	static_assert(std::is_standard_layout_v<MiniaudioFileSystem>, "miniaudio casts the VFS pointer to its first member");

}
