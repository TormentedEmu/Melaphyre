using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// JSON in the engine's shapes, for handler arguments and component values: vectors as arrays
	/// (<see cref="System.Numerics.Vector3"/> and friends), rotations as [x, y, z, w] or Euler degrees
	/// (<see cref="System.Numerics.Quaternion"/>), entities as ID strings (<see cref="Entity"/>).
	/// </summary>
	public static class PluginJson
	{
		/// <summary>Converts a JSON value (for example a script function argument) to <typeparamref name="T"/>.</summary>
		/// <exception cref="JsonException">The value does not have the shape of <typeparamref name="T"/>.</exception>
		public static T? Deserialize<T>(JsonElement element) => element.Deserialize<T>(MelaphyreJson.Current);

		/// <summary>Converts a value to JSON text.</summary>
		public static string Serialize<T>(T value) => JsonSerializer.Serialize(value, MelaphyreJson.Current);

		/// <summary>
		/// New serializer options with the engine's converters. The serializer caches every type it sees
		/// in its options: keep the instance in the plugin (never in a static of another assembly), so it
		/// is released when the plugin unloads.
		/// </summary>
		public static JsonSerializerOptions CreateOptions() => MelaphyreJson.CreateOptions();
	}
}
