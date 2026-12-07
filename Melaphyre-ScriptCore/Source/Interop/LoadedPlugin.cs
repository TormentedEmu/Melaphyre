using System;
using System.Collections.Generic;
using System.Text.Json;

namespace Melaphyre.Interop
{
	/// <summary>One Plugin subclass instance of a loaded plugin.</summary>
	internal sealed class PluginInstance
	{
		public PluginInstance(Plugin plugin, string typeName)
		{
			Plugin = plugin;
			TypeName = typeName;
		}

		public Plugin Plugin { get; }
		public string TypeName { get; }
		// OnLoad returned: the instance gets OnUnload when the plugin unloads.
		public bool Loaded { get; set; }
		// A scene callback threw: no more scene callbacks until the plugin is reloaded.
		public bool Faulted { get; set; }
		// Scenes that delivered OnSceneStart without OnSceneStop yet; they are stopped at unload.
		public int ActiveScenes { get; set; }
		// The profiler's scope of each scene callback ("MyPlugin.Rules.OnUpdate"), registered on first use.
		public Dictionary<PluginCallback, uint> ProfilerScopes { get; } = new();
	}

	/// <summary>A plugin assembly loaded into its own collectible context.</summary>
	internal sealed class LoadedPlugin
	{
		public LoadedPlugin(int id, string name, PluginLoadContext context)
		{
			ID = id;
			Name = name;
			Context = context;
		}

		public int ID { get; }
		public string Name { get; }
		public PluginLoadContext? Context { get; private set; }
		public List<PluginInstance> Instances { get; } = new();
		// Owned by this plugin: System.Text.Json caches the plugin's types in it.
		public JsonSerializerOptions JsonOptions { get; private set; } = MelaphyreJson.CreateOptions();

		/// <summary>Drops every reference into the plugin's context and starts unloading it.</summary>
		public WeakReference Release()
		{
			var reference = new WeakReference(Context);
			Instances.Clear();
			JsonOptions = MelaphyreJson.CreateOptions();
			Context?.Unload();
			Context = null;
			return reference;
		}
	}
}
