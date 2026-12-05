#pragma once

#include "Melaphyre/Plugins/PluginInterop.h"

#include <cstdint>
#include <string_view>

namespace Melaphyre::Interop {

	// The engine's side of the interop: the NativeApi table handed to Melaphyre.ScriptCore. Every
	// function validates its input (strings, pointers, entity IDs, JSON) and reports problems through
	// its status and error text, so nothing a plugin passes can crash the engine.
	const NativeApi& GetNativeApi();

	// How often each function was called in this process (any thread), for diagnostics and the test
	// that every entry is exercised.
	uint64_t GetNativeApiCallCount(NativeApiEntry entry);
	std::string_view GetNativeApiEntryName(NativeApiEntry entry);

}
