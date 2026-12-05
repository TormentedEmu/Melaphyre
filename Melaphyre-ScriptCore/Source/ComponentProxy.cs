using System;
using System.Collections.Generic;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// Access to one component of an entity through the engine's reflection: fields by their
	/// serialized (PascalCase) names, values as JSON. Vectors and colors are arrays
	/// (<see cref="System.Numerics.Vector3"/> converts), rotations Euler degrees or [x, y, z, w]
	/// (<see cref="System.Numerics.Quaternion"/> converts), enums names, entity references decimal
	/// strings (<see cref="Melaphyre.Entity"/> converts). Every call reads or writes the live component.
	/// </summary>
	public sealed class ComponentProxy
	{
		internal ComponentProxy(Entity entity, string name)
		{
			Entity = entity;
			Name = name;
		}

		/// <summary>The entity the component belongs to.</summary>
		public Entity Entity { get; }

		/// <summary>The component's registered name ("Light", "Rigidbody", ...).</summary>
		public string Name { get; }

		/// <summary>Every serialized field as a JSON object.</summary>
		public JsonElement GetFields()
		{
			string json = Native.GetComponentJson(Entity.ID, Name);
			using JsonDocument document = JsonDocument.Parse(json);
			return document.RootElement.Clone();
		}

		/// <summary>The value of <paramref name="field"/> converted to <typeparamref name="T"/>.</summary>
		/// <exception cref="KeyNotFoundException">The component has no such field.</exception>
		public T? Get<T>(string field)
		{
			JsonElement fields = GetFields();
			if (!fields.TryGetProperty(field, out JsonElement value))
				throw new KeyNotFoundException($"{Name} has no field '{field}'");
			return value.Deserialize<T>(MelaphyreJson.Current);
		}

		/// <summary>Sets one field; invalid values throw <see cref="ArgumentException"/> and change nothing.</summary>
		public void Set(string field, object? value)
		{
			ArgumentNullException.ThrowIfNull(field);
			var fields = new Dictionary<string, object?> { [field] = value };
			Native.SetComponentFieldsJson(Entity.ID, Name, JsonSerializer.Serialize(fields, MelaphyreJson.Current));
		}

		/// <summary>
		/// Sets the fields of an object (anonymous objects work: <c>new { Intensity = 2.0f }</c>); when one
		/// value is invalid nothing changes.
		/// </summary>
		public void SetFields(object fields)
		{
			ArgumentNullException.ThrowIfNull(fields);
			Native.SetComponentFieldsJson(Entity.ID, Name, JsonSerializer.Serialize(fields, fields.GetType(), MelaphyreJson.Current));
		}

		/// <summary>Calls a component method (for example Rigidbody "AddForce") and returns its JSON result.</summary>
		public JsonElement Invoke(string method, params object?[] arguments)
		{
			ArgumentNullException.ThrowIfNull(method);
			string result = Native.InvokeComponentMethodJson(Entity.ID, Name, method, JsonSerializer.Serialize(arguments ?? Array.Empty<object?>(), MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}

		/// <summary>Calls a component method and converts its result to <typeparamref name="T"/>.</summary>
		public T? Invoke<T>(string method, params object?[] arguments) => Invoke(method, arguments).Deserialize<T>(MelaphyreJson.Current);

		/// <inheritdoc/>
		public override string ToString() => $"{Name}({Entity})";
	}
}
