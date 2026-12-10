using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// Strings, numbers and booleans that persist between runs, per project: the same store as Lua's
	/// <c>Prefs</c> (Unity's PlayerPrefs). Saved by <see cref="Save"/>, when Play stops and when the
	/// application exits. Keys have at most 256 bytes. Methods throw
	/// <see cref="System.InvalidOperationException"/> when no scene is active or a value cannot be stored.
	/// </summary>
	public static class Prefs
	{
		/// <summary>The stored string, or <paramref name="fallback"/> when there is none.</summary>
		public static string? GetString(string key, string? fallback = null)
		{
			JsonElement value = Invoke("GetString", key);
			return value.ValueKind == JsonValueKind.Null ? fallback : value.GetString();
		}

		/// <summary>Stores a string (at most 1 MiB).</summary>
		public static void SetString(string key, string value) => Invoke("SetString", key, value);

		/// <summary>The stored number, or <paramref name="fallback"/> when there is none.</summary>
		public static double GetNumber(string key, double fallback = 0.0)
		{
			JsonElement value = Invoke("GetNumber", key);
			return value.ValueKind == JsonValueKind.Null ? fallback : value.GetDouble();
		}

		/// <summary>Stores a finite number.</summary>
		public static void SetNumber(string key, double value) => Invoke("SetNumber", key, value);

		/// <summary>The stored boolean, or <paramref name="fallback"/> when there is none.</summary>
		public static bool GetBool(string key, bool fallback = false)
		{
			JsonElement value = Invoke("GetBool", key);
			return value.ValueKind == JsonValueKind.Null ? fallback : value.GetBoolean();
		}

		/// <summary>Stores a boolean.</summary>
		public static void SetBool(string key, bool value) => Invoke("SetBool", key, value);

		/// <summary>Whether a value is stored under the key.</summary>
		public static bool HasKey(string key) => Invoke("HasKey", key).GetBoolean();

		/// <summary>Removes the key's value.</summary>
		public static void DeleteKey(string key) => Invoke("DeleteKey", key);

		/// <summary>Removes every value.</summary>
		public static void DeleteAll() => Invoke("DeleteAll");

		/// <summary>Writes the values to the player's file now.</summary>
		public static void Save() => Invoke("Save");

		private static JsonElement Invoke(string function, params object?[] arguments) => EngineFunctions.Invoke($"Prefs.{function}", arguments);
	}
}
