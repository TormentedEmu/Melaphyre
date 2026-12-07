using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Melaphyre.Interop
{
	/// <summary>
	/// The entry points native code calls (DotNetHost and the ManagedApi table). Each one catches every
	/// exception: one that reached native frames would terminate the process.
	/// </summary>
	internal static unsafe class Host
	{
		public const uint InteropVersion = 3;

		private const int InitializeOk = 0;
		private const int InitializeFailed = -1;
		private const int InitializeVersionMismatch = -2;

		/// <summary>
		/// The handshake: checks the engine's table, keeps a copy and fills the managed table. Calling it
		/// again (the engine restarted its plugin host) replaces the copy.
		/// </summary>
		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		public static int Initialize(NativeApi* nativeApi, uint nativeApiSize, ManagedApi* managedApi, uint managedApiSize)
		{
			try
			{
				if (nativeApi == null || managedApi == null)
					return InitializeFailed;
				if (nativeApiSize != (uint)sizeof(NativeApi) || nativeApi->Version != InteropVersion || nativeApi->Size != nativeApiSize || managedApiSize != (uint)sizeof(ManagedApi))
					return InitializeVersionMismatch;

				Native.Initialize(*nativeApi);
				*managedApi = new ManagedApi
				{
					Version = InteropVersion,
					Size = (uint)sizeof(ManagedApi),
					LoadPlugin = &LoadPlugin,
					UnloadPlugin = &UnloadPlugin,
					UnloadAllPlugins = &UnloadAllPlugins,
					OnSceneStart = &OnSceneStart,
					OnSceneStop = &OnSceneStop,
					OnUpdate = &OnUpdate,
					OnFixedUpdate = &OnFixedUpdate,
					InvokeHandler = &InvokeHandler,
					OnNetworkEvent = &OnNetworkEvent,
					OnEngineEvent = &OnEngineEvent
				};
				return InitializeOk;
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("initializing", exception);
				return InitializeFailed;
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static int LoadPlugin(int pluginId, InteropString assemblyPath, InteropString name, void* context, WriteStringFn writeError)
		{
			try
			{
				PluginLoader.Load(pluginId, assemblyPath.ToManaged(), name.ToManaged());
				return 1;
			}
			catch (Exception exception)
			{
				WriteString(context, writeError, exception is PluginException ? exception.Message : $"Plugin '{name.ToManaged()}': {exception}");
				return 0;
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static int UnloadPlugin(int pluginId)
		{
			try
			{
				return PluginLoader.Unload(pluginId);
			}
			catch (Exception exception)
			{
				Native.ReportInternalError($"unloading plugin {pluginId}", exception);
				return 0;
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static int UnloadAllPlugins()
		{
			try
			{
				return PluginLoader.UnloadAll() ? 1 : 0;
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("unloading the plugins", exception);
				return 0;
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnSceneStart() => Dispatch(PluginCallback.SceneStart, 0.0f);

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnSceneStop() => Dispatch(PluginCallback.SceneStop, 0.0f);

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnUpdate(float deltaTime) => Dispatch(PluginCallback.Update, deltaTime);

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnFixedUpdate(float fixedDeltaTime) => Dispatch(PluginCallback.FixedUpdate, fixedDeltaTime);

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static int InvokeHandler(int handlerId, InteropString argumentsJson, void* context, WriteStringFn writeResult)
		{
			try
			{
				(int status, string text) = HandlerTable.Invoke(handlerId, argumentsJson.ToManaged());
				WriteString(context, writeResult, text);
				return status;
			}
			catch (Exception exception)
			{
				Native.ReportInternalError($"invoking handler {handlerId}", exception);
				WriteString(context, writeResult, HandlerTable.DescribeFailure(exception.GetType().Name, exception.Message));
				return 0;
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnNetworkEvent(int kind, uint peer, InteropString name, InteropString dataJson, ulong target)
		{
			try
			{
				PluginLoader.DispatchNetwork((NetworkEventKind)kind, peer, name.ToManaged(), dataJson.ToManaged(), target);
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("dispatching a network event", exception);
			}
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
		private static void OnEngineEvent(InteropString name, InteropString dataJson)
		{
			try
			{
				PluginLoader.DispatchEngineEvent(name.ToManaged(), dataJson.ToManaged());
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("dispatching an engine event", exception);
			}
		}

		// Plugin exceptions are handled per instance by the loader; this catches failures of the dispatch itself.
		private static void Dispatch(PluginCallback callback, float deltaTime)
		{
			try
			{
				PluginLoader.Dispatch(callback, deltaTime);
			}
			catch (Exception exception)
			{
				Native.ReportInternalError($"dispatching On{callback}", exception);
			}
		}

		private static void WriteString(void* context, WriteStringFn write, string text)
		{
			if (write == null)
				return;
			try
			{
				using var buffer = new Utf8Buffer(text);
				write(context, buffer.Value.Data, buffer.Value.Length);
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("returning a string to the engine", exception);
			}
		}
	}
}
