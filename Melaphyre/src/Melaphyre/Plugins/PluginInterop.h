#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The binary interface between the engine and Melaphyre.ScriptCore (Docs/Design/CSharpPlugins.md §4):
// two tables of C function pointers with blittable parameters only. Native code never holds managed
// references and managed code never keeps a native pointer beyond a call; strings travel as UTF-8 with
// explicit lengths, and strings returned to the caller go through a WriteStringFn so no allocation
// crosses the boundary.
//
// The managed mirror is Melaphyre-ScriptCore/Source/Interop/NativeApi.cs and ManagedApi.cs. Both
// sides must declare the same fields in the same order: change them together and bump InteropVersion.
// The handshake (ScriptCore's Host.Initialize) rejects tables whose Version or Size differ.

namespace Melaphyre::Interop {

	inline constexpr uint32_t InteropVersion = 4;

	// UTF-8 text, not null-terminated. Length is in bytes; Data may be null when Length is 0.
	struct InteropString
	{
		const char* Data = nullptr;
		int32_t Length = 0;
	};

	// Receives a string from the callee: `context` is the caller's, `data` is valid during the call only.
	using WriteStringFn = void (*)(void* context, const char* data, int32_t length);

	// Status codes of the int32_t-returning NativeApi functions (plain integers: they cross the ABI).
	inline constexpr int32_t StatusOk = 1;
	inline constexpr int32_t StatusFailed = 0;            // see the error text written through the call's WriteStringFn
	inline constexpr int32_t StatusInvalidEntity = -1;    // no such entity in the context scene (or it is being destroyed)
	inline constexpr int32_t StatusUnknownComponent = -2; // no component type with that name that plugins may use
	inline constexpr int32_t StatusNoScene = -3;          // no context scene, or (Raycast) the scene runs without physics
	inline constexpr int32_t StatusInvalidArgument = -4;  // malformed string, null pointer, out-of-range value

	// The `kind` values of ManagedApi::OnNetworkEvent.
	inline constexpr int32_t NetworkEventPeerConnected = 0;
	inline constexpr int32_t NetworkEventPeerDisconnected = 1; // name: the reason ("ServerShutdown", ...)
	inline constexpr int32_t NetworkEventMessage = 2;          // name and JSON data; target: an entity or 0

	// The `query` values of NativeApi::GetKey.
	inline constexpr int32_t KeyQueryDown = 0;
	inline constexpr int32_t KeyQueryPressedThisFrame = 1;
	inline constexpr int32_t KeyQueryReleasedThisFrame = 2;

	// Functions the managed side calls. Every function runs on the main thread except Log, which any
	// thread may call. Entity IDs are UUIDs; 0 is "no entity". The scene is the context scene
	// (PluginManager::GetContextScene()): the scene whose callback is running, else the running
	// scene, else the editor's edit scene.
	struct NativeApi
	{
		uint32_t Version = InteropVersion;
		uint32_t Size = sizeof(NativeApi);

		// Writes to the client log; `level` is a LogLevel (Trace = 0 ... Critical = 5).
		void (*Log)(int32_t level, InteropString message);

		// --- Scene -----------------------------------------------------------------------------------
		// The new entity's ID, or 0 with the reason written (no scene, invalid parent).
		uint64_t (*CreateEntity)(InteropString name, uint64_t parent, void* context, WriteStringFn writeError);
		// Destroys the entity and its children (at the end of the frame while the scene runs).
		int32_t (*DestroyEntity)(uint64_t id);
		// The first entity with this name in hierarchy order, or 0 (also without a scene).
		uint64_t (*FindEntityByName)(InteropString name);
		int32_t (*IsEntityValid)(uint64_t id);
		int32_t (*GetEntityName)(uint64_t id, void* context, WriteStringFn write);

		// --- Transform fast path (world space) ---------------------------------------------------------
		int32_t (*GetPosition)(uint64_t id, float* xyz);
		int32_t (*SetPosition)(uint64_t id, const float* xyz);
		int32_t (*GetRotation)(uint64_t id, float* xyzw);
		int32_t (*SetRotation)(uint64_t id, const float* xyzw);

		// --- Components through reflection (values as JSON: ValueToJson / ValueFromJson) ---------------
		int32_t (*HasComponent)(uint64_t id, InteropString component);
		int32_t (*AddComponent)(uint64_t id, InteropString component, void* context, WriteStringFn writeError);
		int32_t (*RemoveComponent)(uint64_t id, InteropString component, void* context, WriteStringFn writeError);
		// Every serialized field as a JSON object ({"Intensity": 2.0, "Color": [1, 1, 1], ...}).
		int32_t (*GetComponentJson)(uint64_t id, InteropString component, void* context, WriteStringFn write);
		// Applies an object of field values; nothing changes when one of them is invalid.
		int32_t (*SetComponentFieldsJson)(uint64_t id, InteropString component, InteropString json, void* context, WriteStringFn writeError);
		// Calls a MethodInfo with a JSON array of arguments; on success writes the JSON result (null for
		// methods without one), on failure the error.
		int32_t (*InvokeComponentMethodJson)(uint64_t id, InteropString component, InteropString method, InteropString argumentsJson, void* context, WriteStringFn writeResult);

		// --- Input, time, physics ----------------------------------------------------------------------
		// 1 or 0 for `query` (KeyQueryDown, ...); StatusInvalidArgument for unknown keys or queries.
		// Without an input state (headless tools) no key is down.
		int32_t (*GetKey)(int32_t key, int32_t query);
		// The context scene's clock (zeros without a scene). Any pointer may be null.
		void (*GetTime)(double* time, float* deltaTime, float* fixedDeltaTime);
		// The closest hit: 1 (entity, point xyz, normal xyz, distance written), 0 (no hit), or
		// StatusNoScene when the context scene does not run physics.
		int32_t (*Raycast)(const float* origin, const float* direction, float maxDistance, uint32_t layerMask, uint64_t* entity, float* pointNormalDistance);

		// --- Extension points (PluginRegistry) ---------------------------------------------------------
		// Registers a handler of plugin `pluginId` (managed handler table index `handlerId`).
		int32_t (*RegisterEditorCommand)(int32_t pluginId, InteropString name, InteropString description, InteropString parameterSchemaJson, int32_t handlerId, void* context, WriteStringFn writeError);
		int32_t (*RegisterScriptFunction)(int32_t pluginId, InteropString name, InteropString description, int32_t handlerId, void* context, WriteStringFn writeError);
		// Drops every command and function of the plugin (when it unloads or fails to load).
		int32_t (*UnregisterPlugin)(int32_t pluginId);

		// --- Networking (Docs/Design/Networking.md §8.2) ------------------------------------------------
		// Calls a function of the context scene's network ("State", "StartServer", "StartHost", "Connect",
		// "Disconnect", "Kick", "Send", "Broadcast", "Spawn", "GetPeers", "GetStats") with a JSON array of
		// arguments; on success writes the JSON result, on failure the error.
		int32_t (*InvokeNetworkJson)(InteropString function, InteropString argumentsJson, void* context, WriteStringFn writeResult);

		// --- Engine services (PluginEngineFunctions.h) ---------------------------------------------------
		// Calls "<Service>.<Function>" of the context scene ("InputActions.IsPressed", ...) with a JSON array
		// of arguments; on success writes the JSON result, on failure the error.
		int32_t (*InvokeEngineJson)(InteropString function, InteropString argumentsJson, void* context, WriteStringFn writeResult);

		// --- Profiler (Docs/Design/Profiler.md §10) -------------------------------------------------------
		// A profiler scope for `name` (1 to 256 bytes): `kind` ProfilerScopePluginCallback for the engine's
		// timing of a plugin callback, ProfilerScopeMarker for a Profiler.BeginSample marker; ProfilerNoScope
		// for an invalid name or kind.
		uint32_t (*ProfilerRegisterScope)(InteropString name, int32_t kind);
		// Around one plugin callback: times it as `scope` and makes it the extent of its markers. Begin
		// returns a token for End; End ends the markers the callback left open and returns how many (low 32
		// bits) with the outermost one's scope (high 32 bits): only when there were any does the caller pass
		// them to ProfilerReportUnclosed with the plugin's name (once per plugin and marker). Nothing on this
		// path allocates.
		uint64_t (*ProfilerBeginCallback)(uint32_t scope);
		uint64_t (*ProfilerEndCallback)(uint32_t scope, uint64_t token);
		void (*ProfilerReportUnclosed)(uint64_t ended, InteropString plugin);
		// Profiler.BeginSample / EndSample: a ProfilerSample* status (EndSample with `scope` ProfilerNoScope
		// ends the innermost sample); ProfilerDescribeSampleStatus writes the reason for a failure.
		int32_t (*ProfilerBeginSample)(uint32_t scope);
		int32_t (*ProfilerEndSample)(uint32_t scope);
		void (*ProfilerDescribeSampleStatus)(int32_t status, void* context, WriteStringFn writeMessage);
		// The open samples (for Profiler.Sample), and ending those above a depth taken in the same callback
		// (never below the callback's own).
		uint32_t (*ProfilerGetSampleDepth)();
		uint32_t (*ProfilerCloseSamples)(uint32_t depth);
		// Whether the profiler records, and the last frame's CPU and GPU milliseconds (NaN when unknown);
		// any pointer may be null. StatusOk, or StatusFailed off the main thread (as SetEnabled).
		int32_t (*ProfilerGetState)(int32_t* enabled, double* lastCpuMilliseconds, double* lastGpuMilliseconds);
		int32_t (*ProfilerSetEnabled)(int32_t enabled);
	};

	// The `kind` values of NativeApi::ProfilerRegisterScope.
	inline constexpr int32_t ProfilerScopePluginCallback = 0;
	inline constexpr int32_t ProfilerScopeMarker = 1;
	inline constexpr uint32_t ProfilerNoScope = 0xFFFFFFFFu;
	// What ProfilerBeginSample / ProfilerEndSample return.
	inline constexpr int32_t ProfilerSampleOk = 0;
	inline constexpr int32_t ProfilerSampleNotOpen = 1;      // EndSample: no sample is open in this callback
	inline constexpr int32_t ProfilerSampleNameMismatch = 2; // EndSample(name): another sample is innermost
	inline constexpr int32_t ProfilerSampleTooDeep = 3;      // BeginSample: MaxUserSampleDepth are open
	inline constexpr int32_t ProfilerSampleInvalidName = 4;  // not a marker scope
	inline constexpr int32_t ProfilerSampleWrongThread = 5;  // not the main thread

	// Indices of the NativeApi functions, for call statistics (NativeApi.h).
	enum class NativeApiEntry : uint32_t
	{
		Log = 0,
		CreateEntity,
		DestroyEntity,
		FindEntityByName,
		IsEntityValid,
		GetEntityName,
		GetPosition,
		SetPosition,
		GetRotation,
		SetRotation,
		HasComponent,
		AddComponent,
		RemoveComponent,
		GetComponentJson,
		SetComponentFieldsJson,
		InvokeComponentMethodJson,
		GetKey,
		GetTime,
		Raycast,
		RegisterEditorCommand,
		RegisterScriptFunction,
		UnregisterPlugin,
		InvokeNetworkJson,
		InvokeEngineJson,
		ProfilerRegisterScope,
		ProfilerBeginCallback,
		ProfilerEndCallback,
		ProfilerReportUnclosed,
		ProfilerBeginSample,
		ProfilerEndSample,
		ProfilerDescribeSampleStatus,
		ProfilerGetSampleDepth,
		ProfilerCloseSamples,
		ProfilerGetState,
		ProfilerSetEnabled,
		Count
	};

	inline constexpr size_t NativeApiEntryCount = static_cast<size_t>(NativeApiEntry::Count);
	static_assert(sizeof(NativeApi) == 2 * sizeof(uint32_t) + NativeApiEntryCount * sizeof(void*), "NativeApiEntry must list every NativeApi function");

	// Functions native code calls. Each one catches every managed exception (logged with the plugin's
	// name) before returning.
	struct ManagedApi
	{
		uint32_t Version = 0;
		uint32_t Size = 0;

		// Loads a plugin assembly into its own collectible load context under the ID the engine chose
		// (> 0, unused), creates its Plugin classes and calls OnLoad. 1 on success; 0 with the reason
		// written.
		int32_t (*LoadPlugin)(int32_t pluginId, InteropString assemblyPath, InteropString name, void* context, WriteStringFn writeError);
		// Calls OnUnload, drops the plugin's handlers and unloads its context. 1: the context was
		// collected; 0: something still references it (a warning names the plugin); -1: unknown ID.
		int32_t (*UnloadPlugin)(int32_t pluginId);
		// Unloads every plugin; 1 when every context was collected.
		int32_t (*UnloadAllPlugins)();
		// Lifecycle of the running scenes, forwarded to every plugin.
		void (*OnSceneStart)();
		void (*OnSceneStop)();
		void (*OnUpdate)(float deltaTime);
		void (*OnFixedUpdate)(float fixedDeltaTime);
		// Calls a registered handler with JSON arguments (an object for editor commands, an array for
		// script functions). 1: the JSON result was written. 0 (the handler failed) and -1 (unknown
		// handler): the JSON object {"exception": "<type name or empty>", "message": "..."} was written.
		int32_t (*InvokeHandler)(int32_t handlerId, InteropString argumentsJson, void* context, WriteStringFn writeResult);
		// A network event of the context scene (NetworkEvent... kinds), forwarded to every plugin.
		void (*OnNetworkEvent)(int32_t kind, uint32_t peer, InteropString name, InteropString dataJson, uint64_t target);
		// An engine event of the context scene ("JointBreak", PluginPhysicsBridge.h) with its data as a JSON
		// object, forwarded to every plugin.
		void (*OnEngineEvent)(InteropString name, InteropString dataJson);
	};

	// ScriptCore's entry point (Melaphyre.Interop.Host.Initialize): validates the native table, keeps a
	// copy and fills the managed one. 0 on success; -2 when a table's Version or Size does not match.
	using InitializeFn = int32_t (*)(const NativeApi* nativeApi, uint32_t nativeApiSize, ManagedApi* managedApi, uint32_t managedApiSize);

	inline constexpr int32_t InitializeOk = 0;
	inline constexpr int32_t InitializeFailed = -1;
	inline constexpr int32_t InitializeVersionMismatch = -2;

	inline InteropString ToInteropString(std::string_view text)
	{
		// Longer strings are cut at 2 GiB; nothing the engine sends comes close.
		const size_t length = text.size() < static_cast<size_t>(INT32_MAX) ? text.size() : static_cast<size_t>(INT32_MAX);
		return InteropString{ text.data(), static_cast<int32_t>(length) };
	}

	// Appends to the std::string passed as `context`.
	inline void AppendToString(void* context, const char* data, int32_t length)
	{
		if (context && data && length > 0)
			static_cast<std::string*>(context)->append(data, static_cast<size_t>(length));
	}

}
