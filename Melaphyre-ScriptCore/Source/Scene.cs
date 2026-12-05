using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// The active scene: the scene whose callback is running, else the playing scene, else (in the
	/// editor) the edited scene.
	/// </summary>
	public static class Scene
	{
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
	}
}
