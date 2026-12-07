using System.Numerics;
using System.Text.Json;
using Melaphyre;

namespace FeatureTestPlugin
{
	/// <summary>
	/// Functions the FeatureTest's Lua tests call with Plugins.Call (Assets/Scripts/FeatureTest/Suites/Plugins.lua):
	/// they exercise the managed API (Scene, Entity, ComponentProxy, Physics, Input, Time, Log) on the playing
	/// scene and report the plugin's lifecycle.
	/// </summary>
	public sealed class Entry : Plugin
	{
		private int m_SceneStarts;
		private int m_Updates;
		private int m_FixedUpdates;
		private float m_LastDeltaTime;

		public override void OnLoad()
		{
			ScriptBridge.Register("FeatureTest.Add", "Adds two numbers.", Add);
			ScriptBridge.Register("FeatureTest.Echo", "Returns its arguments as an array.", arguments => arguments);
			ScriptBridge.Register("FeatureTest.Stats", "The plugin's lifecycle counters.", Stats);
			ScriptBridge.Register("FeatureTest.SpawnLight", "Creates a point light entity at a position.", SpawnLight);
			ScriptBridge.Register("FeatureTest.ReadLight", "Reads a light's intensity and type.", ReadLight);
			ScriptBridge.Register("FeatureTest.Push", "Changes a rigidbody's velocity through its AddForce method.", Push);
			ScriptBridge.Register("FeatureTest.Raycast", "Casts a ray and returns what it hit.", Raycast);
			ScriptBridge.Register("FeatureTest.Find", "Finds an entity by name.", Find);
			ScriptBridge.Register("FeatureTest.Glow", "Sets a renderer's surface shader parameter and reads it back.", Glow);
			Log.Info("FeatureTest plugin loaded");
		}

		public override void OnSceneStart() => m_SceneStarts++;

		public override void OnUpdate(float deltaTime)
		{
			m_Updates++;
			m_LastDeltaTime = deltaTime;
		}

		public override void OnFixedUpdate(float fixedDeltaTime) => m_FixedUpdates++;

		private static object? Add(JsonElement[] arguments) => arguments[0].GetDouble() + arguments[1].GetDouble();

		private object Stats(JsonElement[] arguments) => new
		{
			SceneStarts = m_SceneStarts,
			Updates = m_Updates,
			FixedUpdates = m_FixedUpdates,
			LastDeltaTime = m_LastDeltaTime,
			FixedDeltaTime = Time.FixedDeltaTime,
			Elapsed = Time.Elapsed,
			SpaceHeld = Input.GetKey(Key.Space),
		};

		private static object SpawnLight(JsonElement[] arguments)
		{
			Entity entity = Scene.CreateEntity(arguments[0].GetString() ?? "Plugin Light");
			entity.Position = PluginJson.Deserialize<Vector3>(arguments[1]);
			entity.AddComponent("Light").SetFields(new { Type = "Point", Intensity = 2.5f, Range = 12.0f });
			return entity;
		}

		private static object? ReadLight(JsonElement[] arguments)
		{
			Entity entity = new(ulong.Parse(arguments[0].GetString() ?? "0"));
			ComponentProxy? light = entity.GetComponent("Light");
			if (light == null)
				return null;
			return new { Intensity = light.Get<float>("Intensity"), Type = light.Get<string>("Type"), Name = entity.Name, Position = entity.Position };
		}

		private static object? Push(JsonElement[] arguments)
		{
			Entity entity = new(ulong.Parse(arguments[0].GetString() ?? "0"));
			ComponentProxy? body = entity.GetComponent("Rigidbody");
			if (body == null)
				return false;
			body.Invoke("AddForce", PluginJson.Deserialize<Vector3>(arguments[1]), "VelocityChange");
			return true;
		}

		private static object? Raycast(JsonElement[] arguments)
		{
			Vector3 origin = PluginJson.Deserialize<Vector3>(arguments[0]);
			Vector3 direction = PluginJson.Deserialize<Vector3>(arguments[1]);
			if (!Physics.Raycast(origin, direction, (float)arguments[2].GetDouble(), out RaycastHit hit))
				return null;
			return new { Entity = hit.Entity, hit.Distance };
		}

		// MeshRenderer's surface shader parameters through reflection (Docs/Design/Materials.md §7).
		private static object? Glow(JsonElement[] arguments)
		{
			Entity entity = new(ulong.Parse(arguments[0].GetString() ?? "0"));
			ComponentProxy? renderer = entity.GetComponent("MeshRenderer");
			if (renderer == null)
				return null;
			renderer.Invoke("SetMaterialParameter", "Speed", arguments[1].GetDouble());
			return renderer.Invoke<float>("GetMaterialFloat", "Speed");
		}

		private static object? Find(JsonElement[] arguments)
		{
			Entity? entity = Scene.FindEntityByName(arguments[0].GetString() ?? string.Empty);
			return entity;
		}
	}
}
