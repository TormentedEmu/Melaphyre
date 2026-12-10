#include "mppch.h"
#include "DotNetHost.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Unicode.h"

#if defined(MP_HAS_DOTNET)
	#include <coreclr_delegates.h>
	#include <hostfxr.h>
	#include <nethost.h>
#endif

// char_t is wchar_t (UTF-16) on Windows and char (UTF-8) elsewhere, like std::filesystem::path's native
// string type, so paths go to the hosting API as path.c_str().

namespace Melaphyre {

	namespace {

		struct HostData
		{
			bool Running = false;
			Interop::ManagedApi Managed;
			Interop::InitializeFn Initialize = nullptr;
			std::filesystem::path HostFxrPath;
			std::filesystem::path Assembly;
		};

		HostData& GetData()
		{
			static HostData s_Data;
			return s_Data;
		}

		std::filesystem::path ResolveRuntimeConfig(const DotNetHostSpecification& specification)
		{
			if (!specification.RuntimeConfig.empty())
				return specification.RuntimeConfig;
			std::filesystem::path config = specification.ScriptCoreAssembly;
			config.replace_extension(".runtimeconfig.json");
			return config;
		}

		bool IsSameFile(const std::filesystem::path& a, const std::filesystem::path& b)
		{
			std::error_code error;
			return std::filesystem::equivalent(a, b, error);
		}

#if defined(MP_HAS_DOTNET)

		// hostfxr's functions; the library stays loaded for the life of the process (the runtime does).
		struct HostFxr
		{
			hostfxr_initialize_for_runtime_config_fn InitializeForRuntimeConfig = nullptr;
			hostfxr_get_runtime_delegate_fn GetRuntimeDelegate = nullptr;
			hostfxr_close_fn Close = nullptr;
			hostfxr_set_error_writer_fn SetErrorWriter = nullptr;
		};

		HostFxr s_HostFxr;

		std::string ToUTF8(const char_t* text)
		{
			if (!text)
				return {};
	#if defined(MP_PLATFORM_WINDOWS)
			return Unicode::ToUTF8(std::wstring_view(text));
	#else
			return std::string(text);
	#endif
		}

		// hostfxr and hostpolicy report details (missing frameworks, malformed files) through this writer.
		void HOSTFXR_CALLTYPE WriteHostError(const char_t* message)
		{
			MP_CORE_ERROR(".NET host: {}", ToUTF8(message));
		}

		// Routes the hosting layer's error messages into the log for the duration of a scope (the writer
		// is per thread).
		class ScopedErrorWriter
		{
		public:
			ScopedErrorWriter()
				: m_Previous(s_HostFxr.SetErrorWriter(&WriteHostError))
			{
			}

			~ScopedErrorWriter() { s_HostFxr.SetErrorWriter(m_Previous); }

			ScopedErrorWriter(const ScopedErrorWriter&) = delete;
			ScopedErrorWriter& operator=(const ScopedErrorWriter&) = delete;
		private:
			hostfxr_error_writer_fn m_Previous;
		};

		std::string_view DescribeHostError(int32_t code)
		{
			switch (static_cast<uint32_t>(code))
			{
				case 0x80008081u: return "invalid argument";
				case 0x80008082u: return "a hosting component failed to load";
				case 0x80008083u: return "a hosting component is missing";
				case 0x80008085u: return "the .NET installation was not found";
				case 0x80008087u: return "the coreclr library was not found";
				case 0x80008089u: return "the runtime failed to initialize";
				case 0x8000808bu: return "the dependency resolver failed to initialize";
				case 0x8000808cu: return "dependencies could not be resolved";
				case 0x80008093u: return "the runtime configuration file is invalid";
				case 0x80008096u: return "no compatible .NET runtime is installed (install the .NET 10 runtime or newer)";
				case 0x800080a3u: return "the hosting layer is in a state that does not allow this";
				case 0x800080a5u: return "the runtime configuration is incompatible with the runtime already running";
				case 0x80070002u: return "file not found";
				case 0x80131513u: return "method not found";
				case 0x80131522u: return "type not found";
				case 0x8007000bu: return "bad assembly format";
				default: return "hosting error";
			}
		}

		std::string FormatHostError(std::string_view what, int32_t code)
		{
			return fmt::format("{} failed with 0x{:08X} ({})", what, static_cast<uint32_t>(code), DescribeHostError(code));
		}

		template<typename T>
		bool Resolve(Platform::SharedLibraryHandle library, const char* name, T& function)
		{
			function = reinterpret_cast<T>(Platform::GetSymbol(library, name));
			return function != nullptr;
		}

		// The runtime that came with the game, or an empty path.
		std::filesystem::path FindBundledRuntime(const std::filesystem::path& scriptCoreAssembly)
		{
			const std::filesystem::path directory = scriptCoreAssembly.parent_path() / DotNetHost::BundledRuntimeFolder;
			return FileSystem::IsDirectory(directory) ? directory : std::filesystem::path();
		}

		// Finds hostfxr through nethost (bundled, app-local, DOTNET_ROOT, the registered or default install
		// location).
		Result<std::filesystem::path> LocateHostFxr(const std::filesystem::path& assembly)
		{
			const std::filesystem::path bundled = FindBundledRuntime(assembly);
			// With a root, nethost looks nowhere else.
			get_hostfxr_parameters parameters{ sizeof(get_hostfxr_parameters), bundled.empty() ? assembly.c_str() : nullptr, bundled.empty() ? nullptr : bundled.c_str() };
			std::vector<char_t> buffer(1024);
			size_t size = buffer.size();
			int32_t result = get_hostfxr_path(buffer.data(), &size, &parameters);
			if (static_cast<uint32_t>(result) == 0x80008098u && size > buffer.size())
			{
				buffer.resize(size);
				result = get_hostfxr_path(buffer.data(), &size, &parameters);
			}
			if (result != 0 && !bundled.empty())
				return Error("the .NET runtime in '{}' is incomplete: hostfxr was not found ({}). Export the game again", bundled, FormatHostError("get_hostfxr_path", result));
			if (result != 0)
				return Error("the .NET runtime is not installed: hostfxr was not found ({}). Install the .NET 10 runtime or newer, or set DOTNET_ROOT", FormatHostError("get_hostfxr_path", result));
			return std::filesystem::path(buffer.data());
		}

		// Resolves hostfxr's functions; done once per process.
		Result<void> LoadHostFxr(const std::filesystem::path& assembly)
		{
			if (s_HostFxr.InitializeForRuntimeConfig)
				return {};

			Result<std::filesystem::path> located = LocateHostFxr(assembly);
			if (located.IsError())
				return Error(located.GetError());
			const std::filesystem::path& path = *located;
			Result<Platform::SharedLibraryHandle> library = Platform::LoadSharedLibrary(path);
			if (library.IsError())
				return Error("the .NET host library could not be loaded: {}", library.GetError());

			HostFxr functions;
			const bool resolved = Resolve(*library, "hostfxr_initialize_for_runtime_config", functions.InitializeForRuntimeConfig) &&
				Resolve(*library, "hostfxr_get_runtime_delegate", functions.GetRuntimeDelegate) && Resolve(*library, "hostfxr_close", functions.Close) &&
				Resolve(*library, "hostfxr_set_error_writer", functions.SetErrorWriter);
			if (!resolved)
			{
				Platform::FreeSharedLibrary(*library);
				return Error("'{}' is not a usable .NET host library (missing hostfxr functions; the runtime is too old)", path);
			}
			s_HostFxr = functions;
			GetData().HostFxrPath = path;
			return {};
		}

		// Initializes (or joins) the runtime for the configuration and loads ScriptCore's entry point.
		Result<Interop::InitializeFn> LoadEntryPoint(const std::filesystem::path& runtimeConfig, const std::filesystem::path& assembly)
		{
			ScopedErrorWriter errors;

			hostfxr_handle context = nullptr;
			// The framework comes from the same root as hostfxr.
			const std::filesystem::path bundled = FindBundledRuntime(assembly);
			const hostfxr_initialize_parameters parameters{ sizeof(hostfxr_initialize_parameters), nullptr, bundled.c_str() };
			const int32_t initialized = s_HostFxr.InitializeForRuntimeConfig(runtimeConfig.c_str(), bundled.empty() ? nullptr : &parameters, &context);
			// 1 and 2: the runtime already runs and the configuration is compatible with it.
			if (initialized < 0 || initialized > 2 || !context)
			{
				if (context)
					s_HostFxr.Close(context);
				return Error("{} for '{}'", FormatHostError("hostfxr_initialize_for_runtime_config", initialized), runtimeConfig);
			}

			void* delegate = nullptr;
			const int32_t delegated = s_HostFxr.GetRuntimeDelegate(context, hdt_load_assembly_and_get_function_pointer, &delegate);
			s_HostFxr.Close(context);
			if (delegated != 0 || !delegate)
				return Error(FormatHostError("hostfxr_get_runtime_delegate", delegated));

			const auto loadAssembly = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(delegate);
	#if defined(MP_PLATFORM_WINDOWS)
			const char_t* typeName = L"Melaphyre.Interop.Host, Melaphyre.ScriptCore";
			const char_t* methodName = L"Initialize";
	#else
			const char_t* typeName = "Melaphyre.Interop.Host, Melaphyre.ScriptCore";
			const char_t* methodName = "Initialize";
	#endif
			void* entryPoint = nullptr;
			const int32_t loaded = loadAssembly(assembly.c_str(), typeName, methodName, UNMANAGEDCALLERSONLY_METHOD, nullptr, &entryPoint);
			if (loaded != 0 || !entryPoint)
				return Error("{}: Melaphyre.Interop.Host.Initialize could not be loaded from '{}'", FormatHostError("load_assembly_and_get_function_pointer", loaded), assembly);
			return reinterpret_cast<Interop::InitializeFn>(entryPoint);
		}

#endif

		Result<void> Exchange(Interop::InitializeFn initialize, const Interop::NativeApi& nativeApi, Interop::ManagedApi& managed)
		{
			managed = {};
			const int32_t status = initialize(&nativeApi, static_cast<uint32_t>(sizeof(Interop::NativeApi)), &managed, static_cast<uint32_t>(sizeof(Interop::ManagedApi)));
			if (status == Interop::InitializeVersionMismatch)
				return Error("Melaphyre.ScriptCore does not match this engine (interop version {}): rebuild it with the engine", Interop::InteropVersion);
			if (status != Interop::InitializeOk)
				return Error("Melaphyre.ScriptCore failed to initialize (status {})", status);
			if (!DotNetHost::IsValidManagedApi(managed))
				return Error("Melaphyre.ScriptCore returned an incomplete interop table (version {}, size {}; expected version {}, size {})", managed.Version, managed.Size, Interop::InteropVersion, sizeof(Interop::ManagedApi));
			return {};
		}

	}

	Result<void> DotNetHost::Start(const DotNetHostSpecification& specification, const Interop::NativeApi& nativeApi)
	{
		MP_PROFILE_FUNCTION();

		HostData& data = GetData();
		const std::filesystem::path runtimeConfig = ResolveRuntimeConfig(specification);
		if (!FileSystem::Exists(specification.ScriptCoreAssembly))
			return Error("Melaphyre.ScriptCore was not found at '{}'", specification.ScriptCoreAssembly);
		if (!FileSystem::Exists(runtimeConfig))
			return Error("the runtime configuration '{}' does not exist", runtimeConfig);

		if (data.Running)
		{
			if (!IsSameFile(data.Assembly, specification.ScriptCoreAssembly))
				return Error("the .NET runtime already runs Melaphyre.ScriptCore from '{}' and cannot load another copy ('{}')", data.Assembly, specification.ScriptCoreAssembly);
			Interop::ManagedApi managed;
			if (Result<void> exchanged = Exchange(data.Initialize, nativeApi, managed); exchanged.IsError())
				return exchanged;
			data.Managed = managed;
			return {};
		}

#if defined(MP_HAS_DOTNET)
		std::error_code assemblyError;
		std::error_code configError;
		const std::filesystem::path assembly = std::filesystem::absolute(specification.ScriptCoreAssembly, assemblyError);
		const std::filesystem::path config = std::filesystem::absolute(runtimeConfig, configError);
		if (assemblyError || configError)
			return Error("'{}': {}", assemblyError ? specification.ScriptCoreAssembly : runtimeConfig, (assemblyError ? assemblyError : configError).message());
		if (Result<void> loaded = LoadHostFxr(assembly); loaded.IsError())
			return loaded;
		Result<Interop::InitializeFn> initialize = LoadEntryPoint(config, assembly);
		if (initialize.IsError())
			return Error(initialize.GetError());

		Interop::ManagedApi managed;
		if (Result<void> exchanged = Exchange(*initialize, nativeApi, managed); exchanged.IsError())
			return exchanged;
		data.Initialize = *initialize;
		data.Managed = managed;
		data.Assembly = assembly;
		data.Running = true;
		MP_CORE_INFO("C# plugin host started (.NET host {}, {})", data.HostFxrPath, assembly);
		return {};
#else
		static_cast<void>(nativeApi);
		return Error("this engine was built without C# plugin support (no .NET SDK at build time, or MP_ENABLE_DOTNET=OFF)");
#endif
	}

	Result<std::filesystem::path> DotNetHost::FindHostFxr(const std::filesystem::path& scriptCoreAssembly)
	{
#if defined(MP_HAS_DOTNET)
		std::error_code error;
		const std::filesystem::path assembly = std::filesystem::absolute(scriptCoreAssembly, error);
		if (error)
			return Error("'{}': {}", scriptCoreAssembly, error.message());
		return LocateHostFxr(assembly);
#else
		return Error("this engine was built without C# plugin support ('{}' cannot run)", scriptCoreAssembly);
#endif
	}

	bool DotNetHost::IsRunning()
	{
		return GetData().Running;
	}

	bool DotNetHost::IsValidManagedApi(const Interop::ManagedApi& api)
	{
		return api.Version == Interop::InteropVersion && api.Size == sizeof(Interop::ManagedApi) && api.LoadPlugin && api.UnloadPlugin && api.UnloadAllPlugins && api.OnSceneStart && api.OnSceneStop &&
			api.OnUpdate && api.OnFixedUpdate && api.InvokeHandler && api.OnNetworkEvent && api.OnEngineEvent;
	}

	const Interop::ManagedApi& DotNetHost::GetManagedApi()
	{
		MP_CORE_ASSERT(GetData().Running, "DotNetHost::GetManagedApi() before the runtime started");
		return GetData().Managed;
	}

	const std::filesystem::path& DotNetHost::GetHostFxrPath()
	{
		return GetData().HostFxrPath;
	}

	const std::filesystem::path& DotNetHost::GetScriptCoreAssembly()
	{
		return GetData().Assembly;
	}

	int32_t DotNetHost::Handshake(const Interop::NativeApi& nativeApi, uint32_t nativeApiSize, Interop::ManagedApi& managedApi, uint32_t managedApiSize)
	{
		MP_CORE_ASSERT(GetData().Running, "DotNetHost::Handshake() before the runtime started");
		return GetData().Initialize(&nativeApi, nativeApiSize, &managedApi, managedApiSize);
	}

}
