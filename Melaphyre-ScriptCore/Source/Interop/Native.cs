using System;
using System.Numerics;

namespace Melaphyre.Interop
{
	/// <summary>
	/// The engine's function table and typed wrappers around it. Every wrapper (except logging) checks
	/// that it runs on the main thread and turns status codes into exceptions, which the boundary
	/// (<see cref="Host"/>) or the plugin's own code handles.
	/// </summary>
	internal static unsafe class Native
	{
		private static NativeApi s_Api;
		private static int s_MainThreadId;
		private static volatile bool s_Initialized;

		public static void Initialize(in NativeApi api)
		{
			s_Api = api;
			s_MainThreadId = Environment.CurrentManagedThreadId;
			s_Initialized = true;
		}

		public static bool IsMainThread => Environment.CurrentManagedThreadId == s_MainThreadId;

		private static ref readonly NativeApi Api
		{
			get
			{
				if (!s_Initialized)
					throw new InvalidOperationException("Melaphyre.ScriptCore is not hosted by the engine (the Melaphyre API works inside plugins only)");
				if (!IsMainThread)
					throw new InvalidOperationException($"the Melaphyre API must be used on the main thread (called from managed thread {Environment.CurrentManagedThreadId})");
				return ref s_Api;
			}
		}

		// --- Logging (any thread) ----------------------------------------------------------------------

		public static void Log(LogLevel level, string message)
		{
			if (!s_Initialized)
				return;
			using var text = new Utf8Buffer(message);
			s_Api.Log((int)level, text.Value);
		}

		/// <summary>
		/// Reports a failure of this assembly itself (never a plugin's) from a catch block at the native
		/// boundary. It must not throw: an exception leaving an UnmanagedCallersOnly method ends the process.
		/// </summary>
		public static void ReportInternalError(string action, Exception exception)
		{
			try
			{
				Log(LogLevel.Error, $"Melaphyre.ScriptCore: unexpected error while {action}: {exception}");
			}
			catch (Exception)
			{
				// Logging itself failed (out of memory): the engine still sees the failure through the
				// status the boundary method returns, so there is nothing more to do here.
			}
		}

		// --- Scene ---------------------------------------------------------------------------------------

		public static ulong CreateEntity(string name, ulong parent)
		{
			using var text = new Utf8Buffer(name);
			using var error = new StringReceiver();
			ulong id = Api.CreateEntity(text.Value, parent, error.Context, StringReceiver.Writer);
			if (id == 0)
				throw new InvalidOperationException($"Scene.CreateEntity: {(error.IsEmpty ? "the entity could not be created" : error.Value)}");
			return id;
		}

		public static void DestroyEntity(ulong id) => Check(Api.DestroyEntity(id), "Entity.Destroy");

		public static ulong FindEntityByName(string name)
		{
			using var text = new Utf8Buffer(name);
			return Api.FindEntityByName(text.Value);
		}

		public static bool IsEntityValid(ulong id) => s_Initialized && Api.IsEntityValid(id) == Status.Ok;

		public static string GetEntityName(ulong id)
		{
			using var name = new StringReceiver();
			Check(Api.GetEntityName(id, name.Context, StringReceiver.Writer), "Entity.Name");
			return name.Value;
		}

		// --- Transforms -------------------------------------------------------------------------------

		public static Vector3 GetPosition(ulong id)
		{
			float* xyz = stackalloc float[3];
			Check(Api.GetPosition(id, xyz), "Entity.Position");
			return new Vector3(xyz[0], xyz[1], xyz[2]);
		}

		public static void SetPosition(ulong id, Vector3 position)
		{
			float* xyz = stackalloc float[3] { position.X, position.Y, position.Z };
			Check(Api.SetPosition(id, xyz), "Entity.Position");
		}

		public static Quaternion GetRotation(ulong id)
		{
			float* xyzw = stackalloc float[4];
			Check(Api.GetRotation(id, xyzw), "Entity.Rotation");
			return new Quaternion(xyzw[0], xyzw[1], xyzw[2], xyzw[3]);
		}

		public static void SetRotation(ulong id, Quaternion rotation)
		{
			float* xyzw = stackalloc float[4] { rotation.X, rotation.Y, rotation.Z, rotation.W };
			Check(Api.SetRotation(id, xyzw), "Entity.Rotation");
		}

		// --- Components -----------------------------------------------------------------------------

		public static bool HasComponent(ulong id, string component)
		{
			using var name = new Utf8Buffer(component);
			int status = Api.HasComponent(id, name.Value);
			if (status == Status.Ok || status == Status.Failed)
				return status == Status.Ok;
			Check(status, "Entity.HasComponent", UnknownComponent(component));
			return false;
		}

		public static void AddComponent(ulong id, string component)
		{
			using var name = new Utf8Buffer(component);
			using var error = new StringReceiver();
			Check(Api.AddComponent(id, name.Value, error.Context, StringReceiver.Writer), "Entity.AddComponent", ErrorOr(error, UnknownComponent(component)));
		}

		public static void RemoveComponent(ulong id, string component)
		{
			using var name = new Utf8Buffer(component);
			using var error = new StringReceiver();
			Check(Api.RemoveComponent(id, name.Value, error.Context, StringReceiver.Writer), "Entity.RemoveComponent", ErrorOr(error, UnknownComponent(component)));
		}

		public static string GetComponentJson(ulong id, string component)
		{
			using var name = new Utf8Buffer(component);
			using var json = new StringReceiver();
			Check(Api.GetComponentJson(id, name.Value, json.Context, StringReceiver.Writer), "ComponentProxy.Get", ErrorOr(json, UnknownComponent(component)));
			return json.Value;
		}

		public static void SetComponentFieldsJson(ulong id, string component, string fieldsJson)
		{
			using var name = new Utf8Buffer(component);
			using var fields = new Utf8Buffer(fieldsJson);
			using var error = new StringReceiver();
			Check(Api.SetComponentFieldsJson(id, name.Value, fields.Value, error.Context, StringReceiver.Writer), "ComponentProxy.Set", ErrorOr(error, UnknownComponent(component)));
		}

		public static string InvokeComponentMethodJson(ulong id, string component, string method, string argumentsJson)
		{
			using var name = new Utf8Buffer(component);
			using var methodName = new Utf8Buffer(method);
			using var arguments = new Utf8Buffer(argumentsJson);
			using var result = new StringReceiver();
			Check(Api.InvokeComponentMethodJson(id, name.Value, methodName.Value, arguments.Value, result.Context, StringReceiver.Writer), "ComponentProxy.Invoke", ErrorOr(result, UnknownComponent(component)));
			return result.Value;
		}

		// --- Networking --------------------------------------------------------------------------------

		/// <summary>Calls a network function of the context scene; returns its JSON result.</summary>
		public static string InvokeNetworkJson(string function, string argumentsJson)
		{
			using var name = new Utf8Buffer(function);
			using var arguments = new Utf8Buffer(argumentsJson);
			using var result = new StringReceiver();
			Check(Api.InvokeNetworkJson(name.Value, arguments.Value, result.Context, StringReceiver.Writer), $"Network.{function}", result.IsEmpty ? null : result.Value);
			return result.Value;
		}

		// --- Engine services ----------------------------------------------------------------------------

		/// <summary>Calls "Service.Function" of the context scene ("InputActions.IsPressed"); returns its JSON result.</summary>
		public static string InvokeEngineJson(string function, string argumentsJson)
		{
			using var name = new Utf8Buffer(function);
			using var arguments = new Utf8Buffer(argumentsJson);
			using var result = new StringReceiver();
			Check(Api.InvokeEngineJson(name.Value, arguments.Value, result.Context, StringReceiver.Writer), function, result.IsEmpty ? null : result.Value);
			return result.Value;
		}

		// --- Profiler (Docs/Design/Profiler.md §10) ----------------------------------------------------------

		public const int ProfilerScopePluginCallback = 0;
		public const int ProfilerScopeMarker = 1;
		public const uint NoProfilerScope = 0xFFFFFFFF;

		/// <summary>The profiler's scope for a name; <see cref="NoProfilerScope"/> for an invalid name.</summary>
		public static uint RegisterProfilerScope(string name, int kind)
		{
			using var text = new Utf8Buffer(name);
			return Api.ProfilerRegisterScope(text.Value, kind);
		}

		// What ProfilerBeginSample / ProfilerEndSample return (PluginInterop.h).
		public const int ProfilerSampleOk = 0;

		public static ulong BeginProfilerCallback(uint scope) => Api.ProfilerBeginCallback(scope);

		/// <summary>
		/// Ends a callback's profiler scope and the markers it left open. Allocates nothing unless markers were
		/// left open: only then is the plugin's name encoded for the warning.
		/// </summary>
		public static void EndProfilerCallback(uint scope, ulong token, string plugin)
		{
			ulong ended = Api.ProfilerEndCallback(scope, token);
			if (ended == 0)
				return;
			using var text = new Utf8Buffer(plugin);
			Api.ProfilerReportUnclosed(ended, text.Value);
		}

		/// <summary>Begins a marker sample: <see cref="ProfilerSampleOk"/> or a failure status (no allocation).</summary>
		public static int BeginProfilerSample(uint scope) => Api.ProfilerBeginSample(scope);

		/// <summary>Ends a sample (<see cref="NoProfilerScope"/>: the innermost): a status, as BeginProfilerSample.</summary>
		public static int EndProfilerSample(uint scope) => Api.ProfilerEndSample(scope);

		/// <summary>Why a profiler sample call failed (built only for the failure).</summary>
		public static string DescribeProfilerSampleStatus(int status)
		{
			using var receiver = new StringReceiver();
			Api.ProfilerDescribeSampleStatus(status, receiver.Context, StringReceiver.Writer);
			return ErrorOr(receiver, "the sample call failed");
		}

		public static uint GetProfilerSampleDepth() => Api.ProfilerGetSampleDepth();

		public static uint CloseProfilerSamples(uint depth) => Api.ProfilerCloseSamples(depth);

		public static void GetProfilerState(out bool enabled, out double lastCpuMilliseconds, out double lastGpuMilliseconds)
		{
			int on = 0;
			double cpu = double.NaN;
			double gpu = double.NaN;
			if (Api.ProfilerGetState(&on, &cpu, &gpu) != Status.Ok)
				throw new InvalidOperationException("the profiler is used from the main thread only");
			enabled = on != 0;
			lastCpuMilliseconds = cpu;
			lastGpuMilliseconds = gpu;
		}

		public static void SetProfilerEnabled(bool enabled)
		{
			if (Api.ProfilerSetEnabled(enabled ? 1 : 0) != Status.Ok)
				throw new InvalidOperationException("the profiler is used from the main thread only");
		}

		// --- Input, time, physics -----------------------------------------------------------------------

		public static bool GetKey(Key key, int query)
		{
			int status = Api.GetKey((int)key, query);
			if (status == Status.InvalidArgument)
				throw new ArgumentOutOfRangeException(nameof(key), key, "not a key code");
			return status == 1;
		}

		public static void GetTime(out double time, out float deltaTime, out float fixedDeltaTime)
		{
			double t = 0.0;
			float dt = 0.0f;
			float fixedDt = 0.0f;
			Api.GetTime(&t, &dt, &fixedDt);
			time = t;
			deltaTime = dt;
			fixedDeltaTime = fixedDt;
		}

		public static bool Raycast(Vector3 origin, Vector3 direction, float maxDistance, uint layerMask, out RaycastHit hit)
		{
			float* from = stackalloc float[3] { origin.X, origin.Y, origin.Z };
			float* towards = stackalloc float[3] { direction.X, direction.Y, direction.Z };
			float* pointNormalDistance = stackalloc float[7];
			ulong entity = 0;
			int status = Api.Raycast(from, towards, maxDistance, layerMask, &entity, pointNormalDistance);
			if (status == Status.NoScene)
				throw new InvalidOperationException("Physics.Raycast needs a running scene with physics");
			if (status != Status.Ok)
			{
				hit = default;
				return false;
			}
			hit = new RaycastHit(new Entity(entity),
				new Vector3(pointNormalDistance[0], pointNormalDistance[1], pointNormalDistance[2]),
				new Vector3(pointNormalDistance[3], pointNormalDistance[4], pointNormalDistance[5]),
				pointNormalDistance[6]);
			return true;
		}

		// --- Extension points -------------------------------------------------------------------------

		public static void RegisterEditorCommand(int pluginId, string name, string description, string parameterSchemaJson, int handlerId)
		{
			using var nameText = new Utf8Buffer(name);
			using var descriptionText = new Utf8Buffer(description);
			using var schema = new Utf8Buffer(parameterSchemaJson);
			using var error = new StringReceiver();
			if (Api.RegisterEditorCommand(pluginId, nameText.Value, descriptionText.Value, schema.Value, handlerId, error.Context, StringReceiver.Writer) != Status.Ok)
				throw new ArgumentException($"EditorCommands.Register('{name}'): {ErrorOr(error, "the command could not be registered")}");
		}

		public static void RegisterScriptFunction(int pluginId, string name, string description, int handlerId)
		{
			using var nameText = new Utf8Buffer(name);
			using var descriptionText = new Utf8Buffer(description);
			using var error = new StringReceiver();
			if (Api.RegisterScriptFunction(pluginId, nameText.Value, descriptionText.Value, handlerId, error.Context, StringReceiver.Writer) != Status.Ok)
				throw new ArgumentException($"ScriptBridge.Register('{name}'): {ErrorOr(error, "the function could not be registered")}");
		}

		public static void UnregisterPlugin(int pluginId)
		{
			if (s_Initialized)
				Api.UnregisterPlugin(pluginId);
		}

		// --- Helpers ----------------------------------------------------------------------------------

		private static string UnknownComponent(string component) => $"there is no component named '{component}'";

		private static string ErrorOr(StringReceiver error, string fallback) => error.IsEmpty ? fallback : error.Value;

		private static void Check(int status, string what, string? error = null)
		{
			switch (status)
			{
				case Status.Ok:
					return;
				case Status.InvalidEntity:
					throw new InvalidOperationException($"{what}: the entity does not exist (it was destroyed, or belongs to another scene)");
				case Status.NoScene:
					throw new InvalidOperationException($"{what}: no scene is active");
				case Status.UnknownComponent:
				case Status.InvalidArgument:
					throw new ArgumentException($"{what}: {error ?? "invalid argument"}");
				default:
					throw new InvalidOperationException($"{what}: {error ?? "the operation failed"}");
			}
		}
	}
}
