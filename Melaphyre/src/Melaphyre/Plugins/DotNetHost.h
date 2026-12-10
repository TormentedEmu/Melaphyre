#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Plugins/PluginInterop.h"

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace Melaphyre {

	struct DotNetHostSpecification
	{
		// Melaphyre.ScriptCore.dll (built into <bin>/<Config>/DotNet/).
		std::filesystem::path ScriptCoreAssembly;
		// Its runtime configuration; empty: Melaphyre.ScriptCore.runtimeconfig.json next to the assembly.
		std::filesystem::path RuntimeConfig;
	};

	// The process's .NET runtime, hosted through nethost and hostfxr, and the interop handshake with
	// Melaphyre.ScriptCore (Docs/Design/CSharpPlugins.md §3). The runtime cannot be unloaded or restarted:
	// once started it lives until the process exits (plugins unload through collectible load contexts
	// instead). Main thread only.
	class DotNetHost
	{
	public:
		// Starts the runtime with the runtime configuration, loads ScriptCore and exchanges the interop
		// tables (`nativeApi` is copied by the managed side). Starting again with the same assembly
		// repeats only the handshake; another assembly is an error. Without .NET support in the build,
		// or without an installed runtime, an error explains what is missing.
		static Result<void> Start(const DotNetHostSpecification& specification, const Interop::NativeApi& nativeApi);
		static bool IsRunning();

		// The managed table (valid while IsRunning()).
		static const Interop::ManagedApi& GetManagedApi();
		// Whether ScriptCore's table has this engine's version and size and every entry (checked before use).
		static bool IsValidManagedApi(const Interop::ManagedApi& api);
		// The hostfxr library in use and the ScriptCore assembly (empty before the first Start()).
		static const std::filesystem::path& GetHostFxrPath();
		static const std::filesystem::path& GetScriptCoreAssembly();

		// A .NET runtime shipped with a game (GameExporter's BundleDotNet) lies in this folder next to its
		// ScriptCore, laid out like an installation (host/fxr, shared); it is then the one that is used.
		static constexpr std::string_view BundledRuntimeFolder = "Runtime";
		// The hostfxr library that runs plugins with this ScriptCore: the bundled runtime's, else the one
		// DOTNET_ROOT or the installation gives. Fails when there is none, or without .NET support.
		static Result<std::filesystem::path> FindHostFxr(const std::filesystem::path& scriptCoreAssembly);

		// Calls ScriptCore's Initialize entry point again with these tables and returns its status
		// (Interop::InitializeOk, InitializeFailed or InitializeVersionMismatch). A rejected handshake
		// changes nothing on the managed side. Requires IsRunning().
		static int32_t Handshake(const Interop::NativeApi& nativeApi, uint32_t nativeApiSize, Interop::ManagedApi& managedApi, uint32_t managedApiSize);

		// Whether this build supports C# plugins (MP_HAS_DOTNET: a .NET SDK was found at build time).
		static constexpr bool IsSupported()
		{
#if defined(MP_HAS_DOTNET)
			return true;
#else
			return false;
#endif
		}
	};

}
