#include "mppch.h"
#include "MiniaudioFileSystem.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

namespace Melaphyre {

	namespace {

		// The callbacks run inside miniaudio's C code: no exception may leave them. Files are opened through
		// the virtual file system, so streamed clips play from an exported game's archive too.

		VirtualFile* ToFile(ma_vfs_file file)
		{
			return static_cast<VirtualFile*>(file);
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
				Result<Scope<VirtualFile>> file = VirtualFileSystem::Open(FileSystem::FromUTF8(path));
				if (file.IsError())
					return MA_DOES_NOT_EXIST;
				*outFile = file->release(); // owned by miniaudio until OnClose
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
			std::unique_ptr<VirtualFile> owned(ToFile(file));
			return MA_SUCCESS;
		}

		ma_result OnRead(ma_vfs*, ma_vfs_file file, void* destination, size_t sizeInBytes, size_t* bytesRead)
		{
			if (bytesRead)
				*bytesRead = 0;
			if (!file || (!destination && sizeInBytes > 0))
				return MA_INVALID_ARGS;
			const uint64_t total = ToFile(file)->Read(destination, sizeInBytes);
			if (bytesRead)
				*bytesRead = static_cast<size_t>(total);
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
			VirtualFile& virtualFile = *ToFile(file);
			int64_t base = 0;
			if (origin == ma_seek_origin_current)
				base = static_cast<int64_t>(virtualFile.Tell());
			else if (origin == ma_seek_origin_end)
				base = static_cast<int64_t>(virtualFile.GetSize());
			// Positions before the start or past the end are refused (no overflow: sizes are below 2^62).
			if ((offset < 0 && -offset > base) || offset > static_cast<int64_t>(virtualFile.GetSize()))
				return MA_BAD_SEEK;
			return virtualFile.Seek(static_cast<uint64_t>(base + offset)) ? MA_SUCCESS : MA_BAD_SEEK;
		}

		ma_result OnTell(ma_vfs*, ma_vfs_file file, ma_int64* cursor)
		{
			if (!file || !cursor)
				return MA_INVALID_ARGS;
			*cursor = static_cast<ma_int64>(ToFile(file)->Tell());
			return MA_SUCCESS;
		}

		ma_result OnInfo(ma_vfs*, ma_vfs_file file, ma_file_info* info)
		{
			if (!file || !info)
				return MA_INVALID_ARGS;
			info->sizeInBytes = static_cast<ma_uint64>(ToFile(file)->GetSize());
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
