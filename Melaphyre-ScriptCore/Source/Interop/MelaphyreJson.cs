using System;
using System.Globalization;
using System.Numerics;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Melaphyre.Interop
{
	/// <summary>
	/// JSON in the engine's shapes (ValueToJson in Reflection/ValueSerialization.cpp): vectors are
	/// arrays, rotations [x, y, z, w] (Euler degrees [x, y, z] are read too), entities decimal strings.
	/// </summary>
	internal static class MelaphyreJson
	{
		public const int MaxDepth = 64;

		/// <summary>
		/// New options. System.Text.Json caches type metadata in its options, so each plugin owns its
		/// own instance (dropped with the plugin): cached plugin types must not keep a collectible load
		/// context alive. The converters are new instances too, so the serializer never shares one
		/// cache between the options of two plugins.
		/// </summary>
		public static JsonSerializerOptions CreateOptions() => new()
		{
			IncludeFields = true,
			MaxDepth = MaxDepth,
			Converters =
			{
				new Vector2Converter(),
				new Vector3Converter(),
				new Vector4Converter(),
				new QuaternionConverter(),
				new EntityConverter()
			}
		};

		/// <summary>The options of the plugin whose code is running, else a fresh instance.</summary>
		public static JsonSerializerOptions Current => PluginContext.Current?.JsonOptions ?? CreateOptions();

		/// <summary>Reads an array of exactly <c>values.Length</c> numbers.</summary>
		public static void ReadNumbers(ref Utf8JsonReader reader, scoped Span<float> values, string typeName)
		{
			if (reader.TokenType != JsonTokenType.StartArray)
				throw new JsonException($"{typeName}: expected an array of {values.Length} numbers");
			int count = 0;
			while (reader.Read() && reader.TokenType != JsonTokenType.EndArray)
			{
				if (reader.TokenType != JsonTokenType.Number || count >= values.Length)
					throw new JsonException($"{typeName}: expected an array of {values.Length} numbers");
				values[count++] = reader.GetSingle();
			}
			if (count != values.Length)
				throw new JsonException($"{typeName}: expected an array of {values.Length} numbers");
		}

		public static void WriteNumbers(Utf8JsonWriter writer, ReadOnlySpan<float> values)
		{
			writer.WriteStartArray();
			foreach (float value in values)
				writer.WriteNumberValue(value);
			writer.WriteEndArray();
		}

		/// <summary>The engine's Euler convention (Math::EulerDegreesToQuat: glm's quat(vec3), Rz * Ry * Rx).</summary>
		public static Quaternion FromEulerDegrees(float x, float y, float z)
		{
			float toRadians = MathF.PI / 180.0f;
			float cx = MathF.Cos(x * toRadians * 0.5f);
			float cy = MathF.Cos(y * toRadians * 0.5f);
			float cz = MathF.Cos(z * toRadians * 0.5f);
			float sx = MathF.Sin(x * toRadians * 0.5f);
			float sy = MathF.Sin(y * toRadians * 0.5f);
			float sz = MathF.Sin(z * toRadians * 0.5f);
			return new Quaternion(
				sx * cy * cz - cx * sy * sz,
				cx * sy * cz + sx * cy * sz,
				cx * cy * sz - sx * sy * cz,
				cx * cy * cz + sx * sy * sz);
		}
	}

	internal sealed class Vector2Converter : JsonConverter<Vector2>
	{
		public override Vector2 Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			Span<float> values = stackalloc float[2];
			MelaphyreJson.ReadNumbers(ref reader, values, nameof(Vector2));
			return new Vector2(values[0], values[1]);
		}

		public override void Write(Utf8JsonWriter writer, Vector2 value, JsonSerializerOptions options) => MelaphyreJson.WriteNumbers(writer, [value.X, value.Y]);
	}

	internal sealed class Vector3Converter : JsonConverter<Vector3>
	{
		public override Vector3 Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			Span<float> values = stackalloc float[3];
			MelaphyreJson.ReadNumbers(ref reader, values, nameof(Vector3));
			return new Vector3(values[0], values[1], values[2]);
		}

		public override void Write(Utf8JsonWriter writer, Vector3 value, JsonSerializerOptions options) => MelaphyreJson.WriteNumbers(writer, [value.X, value.Y, value.Z]);
	}

	internal sealed class Vector4Converter : JsonConverter<Vector4>
	{
		public override Vector4 Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			Span<float> values = stackalloc float[4];
			MelaphyreJson.ReadNumbers(ref reader, values, nameof(Vector4));
			return new Vector4(values[0], values[1], values[2], values[3]);
		}

		public override void Write(Utf8JsonWriter writer, Vector4 value, JsonSerializerOptions options) => MelaphyreJson.WriteNumbers(writer, [value.X, value.Y, value.Z, value.W]);
	}

	internal sealed class QuaternionConverter : JsonConverter<Quaternion>
	{
		public override Quaternion Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			if (reader.TokenType != JsonTokenType.StartArray)
				throw new JsonException("Quaternion: expected Euler degrees [x, y, z] or [x, y, z, w]");
			Span<float> values = stackalloc float[4];
			int count = 0;
			while (reader.Read() && reader.TokenType != JsonTokenType.EndArray)
			{
				if (reader.TokenType != JsonTokenType.Number || count >= values.Length)
					throw new JsonException("Quaternion: expected Euler degrees [x, y, z] or [x, y, z, w]");
				values[count++] = reader.GetSingle();
			}
			return count switch
			{
				3 => MelaphyreJson.FromEulerDegrees(values[0], values[1], values[2]),
				4 => new Quaternion(values[0], values[1], values[2], values[3]),
				_ => throw new JsonException("Quaternion: expected Euler degrees [x, y, z] or [x, y, z, w]")
			};
		}

		public override void Write(Utf8JsonWriter writer, Quaternion value, JsonSerializerOptions options) => MelaphyreJson.WriteNumbers(writer, [value.X, value.Y, value.Z, value.W]);
	}

	internal sealed class EntityConverter : JsonConverter<Entity>
	{
		public override Entity Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			switch (reader.TokenType)
			{
				case JsonTokenType.Null:
					return default;
				case JsonTokenType.Number when reader.TryGetUInt64(out ulong number):
					return new Entity(number);
				case JsonTokenType.String when ulong.TryParse(reader.GetString(), NumberStyles.None, CultureInfo.InvariantCulture, out ulong id):
					return new Entity(id);
				default:
					throw new JsonException("Entity: expected an entity ID (a decimal string)");
			}
		}

		public override void Write(Utf8JsonWriter writer, Entity value, JsonSerializerOptions options) => writer.WriteStringValue(value.ID.ToString(CultureInfo.InvariantCulture));
	}
}
