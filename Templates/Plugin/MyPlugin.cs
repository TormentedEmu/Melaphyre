using System.Text.Json;
using Melaphyre;

namespace MyPlugin
{
	/// <summary>
	/// The plugin's entry point: the engine creates one instance of every class derived from
	/// <see cref="Plugin"/> in this assembly and calls its lifecycle methods on the main thread.
	/// </summary>
	public sealed class Entry : Plugin
	{
		public override void OnLoad()
		{
			// Lua scripts call this with Plugins.Call("MyPlugin.Hello").
			ScriptBridge.Register("MyPlugin.Hello", "Returns a greeting.", _ => $"Hello from {Name}");

			// The editor, the command line and AI agents run this as "plugin.<plugin>.spawnMarker" (the
			// plugin's name with a lowercase first letter).
			EditorCommands.Register("spawnMarker", "Creates an entity named after the 'name' parameter.",
				"""{ "type": "object", "properties": { "name": { "type": "string" } } }""",
				SpawnMarker);

			Log.Info("Loaded");
		}

		public override void OnUnload()
		{
			// Release what the plugin holds (threads, timers, static events) so it can be reloaded.
		}

		public override void OnUpdate(float deltaTime)
		{
		}

		private static object SpawnMarker(JsonElement parameters)
		{
			string name = parameters.TryGetProperty("name", out JsonElement value) ? value.GetString() ?? "Marker" : "Marker";
			Entity entity = Scene.CreateEntity(name);
			return new { Id = entity };
		}
	}
}
