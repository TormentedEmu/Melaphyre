using System.Collections.Generic;
using System.Globalization;
using System.Text.Json;

namespace Melaphyre.Interop
{
	/// <summary>Calls the engine's JSON functions ("Service.Function", PluginEngineFunctions.h) and reads their results.</summary>
	internal static class EngineFunctions
	{
		public static JsonElement Invoke(string function, params object?[] arguments)
		{
			string result = Native.InvokeEngineJson(function, JsonSerializer.Serialize(arguments, MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}

		/// <summary>An entity's ID (a decimal string), or null.</summary>
		public static Entity? ReadEntity(JsonElement value) =>
			value.ValueKind == JsonValueKind.Null ? null : new Entity(ulong.Parse(value.GetString() ?? "0", NumberStyles.None, CultureInfo.InvariantCulture));

		/// <summary>A list of entity IDs.</summary>
		public static IReadOnlyList<Entity> ReadEntities(JsonElement list)
		{
			var entities = new List<Entity>(list.GetArrayLength());
			foreach (JsonElement element in list.EnumerateArray())
			{
				if (ReadEntity(element) is Entity entity)
					entities.Add(entity);
			}
			return entities;
		}
	}
}
