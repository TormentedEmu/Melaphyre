#pragma once

#include <miniaudio.h>

namespace Melaphyre {

	// miniaudio's virtual file system over std::filesystem (private to the Audio module). The default
	// VFS opens char paths with CreateFileA/fopen, which on Windows read them in the active code page,
	// so UTF-8 paths with non-ASCII characters fail; this one treats every path as UTF-8 on every OS.
	// Read-only. Stateless and safe on resource-manager job threads (each file handle is used by one
	// thread at a time).
	struct MiniaudioFileSystem
	{
		ma_vfs_callbacks Callbacks; // must stay the first member: miniaudio casts ma_vfs* to it

		MiniaudioFileSystem();

		ma_vfs* GetVFS() { return this; }
	};

}
