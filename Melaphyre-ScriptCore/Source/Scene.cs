using System.Collections.Generic;
using System.Numerics;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// The active scene: the scene whose callback is running, else the playing scene, else (in the
	/// editor) the edited scene.
	/// </summary>
	public static class Scene
	{
		/// <summary>The scene's name.</summary>
		public static string Name => Invoke("GetName").GetString() ?? string.Empty;

		/// <summary>The entities without a parent, in order.</summary>
		public static IReadOnlyList<Entity> RootEntities => EngineFunctions.ReadEntities(Invoke("GetRootEntities"));

		/// <summary>Creates an entity at the root of the hierarchy.</summary>
		public static Entity CreateEntity(string name = "Entity") => CreateEntity(name, default);

		/// <summary>Creates an entity as the last child of <paramref name="parent"/> (a default handle creates a root).</summary>
		public static Entity CreateEntity(string name, Entity parent) => new(Native.CreateEntity(name, parent.ID));

		/// <summary>The first entity with this name in hierarchy order, or null (also when no scene is active).</summary>
		public static Entity? FindEntityByName(string name)
		{
			ulong id = Native.FindEntityByName(name);
			return id != 0 ? new Entity(id) : null;
		}

		/// <summary>Every entity with the tag, in hierarchy order.</summary>
		public static IReadOnlyList<Entity> FindEntitiesWithTag(string tag) => EngineFunctions.ReadEntities(Invoke("FindEntitiesWithTag", tag));

		/// <summary>Every entity with the component ("Light", "Rigidbody", ...), in hierarchy order.</summary>
		public static IReadOnlyList<Entity> FindEntitiesWithComponent(string component) => EngineFunctions.ReadEntities(Invoke("FindEntitiesWithComponent", component));

		/// <summary>
		/// Copies a prefab ("Assets/Prefabs/Crate.prefab", or an asset ID) into the scene, placed like the
		/// prefab unless a position or rotation (relative to the parent) is given; its Lua behaviours run
		/// OnCreate before this returns.
		/// </summary>
		public static Entity Instantiate(string prefab, Vector3? position = null, Quaternion? rotation = null, Entity? parent = null) =>
			EngineFunctions.ReadEntity(Invoke("Instantiate", prefab, position, rotation, parent)) ?? default;

		/// <summary>
		/// Switches to another scene (a path such as "Assets/Scenes/Level2.scene", a scene name such as
		/// "Level2", or an asset ID) at the end of the frame, in a game or in the editor's Play mode. The last
		/// request of a frame wins.
		/// </summary>
		public static void Load(string scene) => Invoke("Load", scene);

		private static JsonElement Invoke(string function, params object?[] arguments) => EngineFunctions.Invoke($"Scene.{function}", arguments);
	}
}
