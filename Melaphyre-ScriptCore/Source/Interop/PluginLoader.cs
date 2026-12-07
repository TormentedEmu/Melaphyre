using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Reflection.Metadata;
using System.Runtime.CompilerServices;
using System.Runtime.Loader;
using System.Text.Json;

namespace Melaphyre.Interop
{
	internal enum PluginCallback
	{
		SceneStart,
		SceneStop,
		Update,
		FixedUpdate
	}

	/// <summary>The kinds of ManagedApi.OnNetworkEvent (NetworkEvent... in PluginInterop.h).</summary>
	internal enum NetworkEventKind
	{
		PeerConnected = 0,
		PeerDisconnected = 1,
		Message = 2
	}

	/// <summary>
	/// Loads plugin assemblies into collectible contexts, dispatches the lifecycle callbacks and unloads
	/// them with a verified collection. Main thread only (the engine calls it from there).
	/// </summary>
	internal static class PluginLoader
	{
		// Unloading waits for this many full collections before it reports a leaked context.
		private const int MaxUnloadCollections = 10;

		private static readonly List<LoadedPlugin> s_Plugins = new();
		// Dispatch iterates a snapshot, so a callback that changes the plugin list cannot break it.
		private static LoadedPlugin[] s_Snapshot = Array.Empty<LoadedPlugin>();
		private static int s_RunningScenes;

		/// <summary>Loads a plugin under the engine's ID; failures throw with a message naming the plugin.</summary>
		public static void Load(int id, string assemblyPath, string name)
		{
			if (string.IsNullOrWhiteSpace(name))
				name = Path.GetFileNameWithoutExtension(assemblyPath);
			if (id <= 0 || s_Plugins.Exists(plugin => plugin.ID == id))
				throw new PluginException($"Plugin '{name}': the plugin ID {id} is invalid or in use");
			if (string.IsNullOrWhiteSpace(assemblyPath) || !File.Exists(assemblyPath))
				throw new PluginException($"Plugin '{name}': the assembly '{assemblyPath}' does not exist");

			(string? failure, WeakReference? context) = TryLoad(Path.GetFullPath(assemblyPath), name, id);
			if (failure is null)
				return;
			// The failed load released everything it created, and the exception (whose stack trace
			// references the plugin's code) is gone: wait so a failed load leaks nothing.
			if (context != null)
				WaitForUnload(context, name);
			throw new PluginException(failure);
		}

		// Loads the plugin; on failure returns the message and the context to wait for. NoInlining: the
		// exception must not stay reachable from the caller's frame.
		[MethodImpl(MethodImplOptions.NoInlining)]
		private static (string? Failure, WeakReference? Context) TryLoad(string assemblyPath, string name, int id)
		{
			WeakReference? context = null;
			try
			{
				LoadInContext(assemblyPath, name, id, ref context);
				return (null, null);
			}
			catch (Exception exception)
			{
				return (exception is PluginException ? exception.Message : $"Plugin '{name}': {exception}", context);
			}
		}

		/// <summary>Unloads one plugin: 1 when its context was collected, 0 when it is still referenced, -1 for an unknown ID.</summary>
		public static int Unload(int id)
		{
			LoadedPlugin? plugin = s_Plugins.Find(candidate => candidate.ID == id);
			if (plugin is null)
				return -1;
			string name = plugin.Name;
			WeakReference context = Teardown(plugin);
			plugin = null;
			return WaitForUnload(context, name) ? 1 : 0;
		}

		/// <summary>Unloads every plugin, last loaded first; true when every context was collected.</summary>
		public static bool UnloadAll()
		{
			var contexts = new List<(WeakReference Context, string Name)>();
			while (s_Plugins.Count > 0)
			{
				LoadedPlugin plugin = s_Plugins[^1];
				contexts.Add((Teardown(plugin), plugin.Name));
			}
			bool collected = true;
			foreach ((WeakReference context, string name) in contexts)
				collected &= WaitForUnload(context, name);
			return collected;
		}

		public static void Dispatch(PluginCallback callback, float deltaTime)
		{
			if (callback == PluginCallback.SceneStart)
				s_RunningScenes++;
			else if (callback == PluginCallback.SceneStop)
				s_RunningScenes = Math.Max(0, s_RunningScenes - 1);

			foreach (LoadedPlugin plugin in s_Snapshot)
			{
				foreach (PluginInstance instance in plugin.Instances)
				{
					// Stops pair with starts: an instance loaded after its scene started gets none.
					if (callback != PluginCallback.SceneStop || instance.ActiveScenes > 0)
						Invoke(plugin, instance, callback, deltaTime);
				}
			}
		}

		/// <summary>Delivers a network event of the playing scene to every instance that takes part in it.</summary>
		public static void DispatchNetwork(NetworkEventKind kind, uint peer, string name, string dataJson, ulong target)
		{
			foreach (LoadedPlugin plugin in s_Snapshot)
			{
				foreach (PluginInstance instance in plugin.Instances)
				{
					if (instance.Faulted || !instance.Loaded || instance.ActiveScenes == 0)
						continue;
					using PluginContext.Scope scope = PluginContext.Enter(plugin);
					try
					{
						switch (kind)
						{
							case NetworkEventKind.PeerConnected:
								instance.Plugin.OnPeerConnected(peer);
								break;
							case NetworkEventKind.PeerDisconnected:
								instance.Plugin.OnPeerDisconnected(peer, name);
								break;
							case NetworkEventKind.Message:
							{
								using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(dataJson) ? "null" : dataJson);
								instance.Plugin.OnNetworkMessage(peer, name, document.RootElement.Clone(), target == 0 ? null : new Entity(target));
								break;
							}
						}
					}
					catch (Exception exception)
					{
						instance.Faulted = true;
						Native.Log(LogLevel.Error, $"Plugin '{plugin.Name}' ({instance.TypeName}): On{kind} threw {exception}\nIts scene callbacks are disabled until the plugin is reloaded.");
					}
				}
			}
		}

		/// <summary>Engine events: "JointBreak" (a joint of the scene broke).</summary>
		public static void DispatchEngineEvent(string name, string dataJson)
		{
			if (name != "JointBreak")
				return;
			JointBreak jointBreak;
			using (JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(dataJson) ? "{}" : dataJson))
			{
				JsonElement data = document.RootElement;
				ulong connected = ulong.Parse(data.GetProperty("ConnectedBody").GetString() ?? "0", System.Globalization.CultureInfo.InvariantCulture);
				jointBreak = new JointBreak(
					new Entity(ulong.Parse(data.GetProperty("Entity").GetString() ?? "0", System.Globalization.CultureInfo.InvariantCulture)),
					data.GetProperty("Joint").GetString() ?? string.Empty,
					connected == 0 ? null : new Entity(connected),
					data.GetProperty("Force").GetSingle(),
					data.GetProperty("Torque").GetSingle());
			}
			foreach (LoadedPlugin plugin in s_Snapshot)
			{
				foreach (PluginInstance instance in plugin.Instances)
				{
					if (instance.Faulted || !instance.Loaded || instance.ActiveScenes == 0)
						continue;
					using PluginContext.Scope scope = PluginContext.Enter(plugin);
					try
					{
						instance.Plugin.OnJointBreak(jointBreak);
					}
					catch (Exception exception)
					{
						instance.Faulted = true;
						Native.Log(LogLevel.Error, $"Plugin '{plugin.Name}' ({instance.TypeName}): OnJointBreak threw {exception}\nIts scene callbacks are disabled until the plugin is reloaded.");
					}
				}
			}
		}

		[MethodImpl(MethodImplOptions.NoInlining)]
		private static void LoadInContext(string assemblyPath, string name, int id, ref WeakReference? contextReference)
		{
			PluginLoadContext context;
			try
			{
				context = new PluginLoadContext(name, assemblyPath);
			}
			catch (Exception exception) when (exception is InvalidOperationException or ArgumentException)
			{
				throw new PluginException($"Plugin '{name}': its dependencies cannot be resolved ({exception.Message})", exception);
			}

			var plugin = new LoadedPlugin(id, name, context);
			Add(plugin);
			try
			{
				Assembly assembly = LoadAssembly(context, assemblyPath, name);
				foreach (Type type in FindPluginTypes(assembly, assemblyPath, name))
				{
					var instance = new PluginInstance(Instantiate(type, name), type.FullName ?? type.Name);
					instance.Plugin.Name = name;
					plugin.Instances.Add(instance);
					using (PluginContext.Enter(plugin))
					{
						uint profilerScope = Native.RegisterProfilerScope($"{name}.{instance.TypeName}.OnLoad", Native.ProfilerScopePluginCallback);
						ulong token = Native.BeginProfilerCallback(profilerScope);
						try
						{
							instance.Plugin.OnLoad();
						}
						catch (Exception exception)
						{
							throw new PluginException($"Plugin '{name}': {instance.TypeName}.OnLoad threw {exception}", exception);
						}
						finally
						{
							Native.EndProfilerCallback(profilerScope, token, name);
						}
					}
					instance.Loaded = true;
				}
			}
			catch (Exception)
			{
				contextReference = Teardown(plugin);
				throw;
			}

			// A plugin that loads while scenes play joins them.
			for (int scene = 0; scene < s_RunningScenes; scene++)
			{
				foreach (PluginInstance instance in plugin.Instances)
					Invoke(plugin, instance, PluginCallback.SceneStart, 0.0f);
			}
		}

		private static Assembly LoadAssembly(PluginLoadContext context, string assemblyPath, string name)
		{
			try
			{
				return context.LoadPluginAssembly();
			}
			catch (BadImageFormatException exception)
			{
				throw new PluginException($"Plugin '{name}': '{assemblyPath}' is not a .NET assembly ({exception.Message})", exception);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or FileLoadException)
			{
				throw new PluginException($"Plugin '{name}': '{assemblyPath}' cannot be read ({exception.Message})", exception);
			}
		}

		private static List<Type> FindPluginTypes(Assembly assembly, string assemblyPath, string name)
		{
			Type[] types;
			try
			{
				types = assembly.GetTypes();
			}
			catch (ReflectionTypeLoadException exception)
			{
				string reasons = string.Join("; ", exception.LoaderExceptions.Where(loader => loader != null).Select(loader => loader!.Message).Distinct());
				throw new PluginException($"Plugin '{name}': types of '{assemblyPath}' cannot be loaded ({reasons})", exception);
			}

			List<Type> plugins = types
				.Where(type => type.IsClass && !type.IsAbstract && !type.ContainsGenericParameters && typeof(Plugin).IsAssignableFrom(type))
				.OrderBy(type => type.FullName, StringComparer.Ordinal)
				.ToList();
			if (plugins.Count == 0)
				throw new PluginException($"Plugin '{name}': '{assemblyPath}' contains no class derived from Melaphyre.Plugin");
			return plugins;
		}

		private static Plugin Instantiate(Type type, string name)
		{
			try
			{
				return (Plugin)Activator.CreateInstance(type, nonPublic: true)!;
			}
			catch (MissingMethodException exception)
			{
				throw new PluginException($"Plugin '{name}': {type.FullName} needs a parameterless constructor", exception);
			}
			catch (TargetInvocationException exception)
			{
				Exception cause = exception.InnerException ?? exception;
				throw new PluginException($"Plugin '{name}': the constructor of {type.FullName} threw {cause}", cause);
			}
		}

		// Calls OnSceneStop (while scenes play) and OnUnload, drops the plugin's handlers and registrations
		// and starts unloading its context. NoInlining: no reference into the context may survive in the
		// caller's frame while it waits for the collection.
		[MethodImpl(MethodImplOptions.NoInlining)]
		private static WeakReference Teardown(LoadedPlugin plugin)
		{
			for (int i = plugin.Instances.Count - 1; i >= 0; i--)
			{
				PluginInstance instance = plugin.Instances[i];
				if (!instance.Loaded)
					continue;
				for (int scene = instance.ActiveScenes; scene > 0; scene--)
					Invoke(plugin, instance, PluginCallback.SceneStop, 0.0f);
				using (PluginContext.Enter(plugin))
				{
					uint profilerScope = Native.RegisterProfilerScope($"{plugin.Name}.{instance.TypeName}.OnUnload", Native.ProfilerScopePluginCallback);
					ulong token = Native.BeginProfilerCallback(profilerScope);
					try
					{
						instance.Plugin.OnUnload();
					}
					catch (Exception exception)
					{
						Native.Log(LogLevel.Error, $"Plugin '{plugin.Name}' ({instance.TypeName}): OnUnload threw {exception}");
					}
					finally
					{
						Native.EndProfilerCallback(profilerScope, token, plugin.Name);
					}
				}
			}

			HandlerTable.RemovePlugin(plugin);
			Native.UnregisterPlugin(plugin.ID);
			s_Plugins.Remove(plugin);
			s_Snapshot = s_Plugins.ToArray();
			return plugin.Release();
		}

		private static bool WaitForUnload(WeakReference context, string name)
		{
			ClearFrameworkCaches();
			for (int i = 0; i < MaxUnloadCollections && context.IsAlive; i++)
			{
				GC.Collect();
				GC.WaitForPendingFinalizers();
			}
			if (!context.IsAlive)
				return true;
			Native.Log(LogLevel.Warning, $"Plugin '{name}' was unloaded, but its assembly is still referenced after {MaxUnloadCollections} garbage collections, so its memory is not reclaimed. Something outside the plugin keeps a reference: a static event or delegate, a running thread or timer, or a cached object of one of its types.");
			return false;
		}

		// Framework libraries cache reflection data of the types they handle, the plugin's included
		// (System.Text.Json keeps serializer accessors for a while), which keeps its context alive. Their
		// hot-reload handlers (MetadataUpdateHandlerAttribute) clear those caches.
		private static void ClearFrameworkCaches()
		{
			foreach (Assembly assembly in AssemblyLoadContext.Default.Assemblies)
			{
				foreach (MetadataUpdateHandlerAttribute handler in assembly.GetCustomAttributes<MetadataUpdateHandlerAttribute>())
				{
					MethodInfo? clearCache = handler.HandlerType.GetMethod("ClearCache", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static, [typeof(Type[])]);
					try
					{
						clearCache?.Invoke(null, [null]);
					}
					catch (TargetInvocationException exception)
					{
						Native.Log(LogLevel.Warning, $"Melaphyre.ScriptCore: clearing the caches of {assembly.GetName().Name} failed: {exception.InnerException?.Message ?? exception.Message}");
					}
				}
			}
		}

		private static void Add(LoadedPlugin plugin)
		{
			s_Plugins.Add(plugin);
			s_Snapshot = s_Plugins.ToArray();
		}

		private static void Invoke(LoadedPlugin plugin, PluginInstance instance, PluginCallback callback, float deltaTime)
		{
			if (instance.Faulted || !instance.Loaded)
				return;
			using PluginContext.Scope scope = PluginContext.Enter(plugin);
			// The profiler times the callback under the plugin's name, and ends the markers it leaves open.
			if (!instance.ProfilerScopes.TryGetValue(callback, out uint profilerScope))
			{
				profilerScope = Native.RegisterProfilerScope($"{plugin.Name}.{instance.TypeName}.On{callback}", Native.ProfilerScopePluginCallback);
				instance.ProfilerScopes[callback] = profilerScope;
			}
			ulong token = Native.BeginProfilerCallback(profilerScope);
			try
			{
				switch (callback)
				{
					case PluginCallback.SceneStart:
						instance.ActiveScenes++;
						instance.Plugin.OnSceneStart();
						break;
					case PluginCallback.SceneStop:
						instance.ActiveScenes = Math.Max(0, instance.ActiveScenes - 1);
						instance.Plugin.OnSceneStop();
						break;
					case PluginCallback.Update:
						instance.Plugin.OnUpdate(deltaTime);
						break;
					case PluginCallback.FixedUpdate:
						instance.Plugin.OnFixedUpdate(deltaTime);
						break;
				}
			}
			catch (Exception exception)
			{
				instance.Faulted = true;
				Native.Log(LogLevel.Error, $"Plugin '{plugin.Name}' ({instance.TypeName}): On{callback} threw {exception}\nIts scene callbacks are disabled until the plugin is reloaded.");
			}
			finally
			{
				Native.EndProfilerCallback(profilerScope, token, plugin.Name);
			}
		}
	}
}
