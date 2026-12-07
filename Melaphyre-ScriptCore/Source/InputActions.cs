using System;
using System.Collections.Generic;
using System.Numerics;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>What an interactive rebind is doing (<see cref="InputActions.StartRebind"/>).</summary>
	public enum InputRebindStatus
	{
		/// <summary>No rebind was started in this scene.</summary>
		None,
		/// <summary>Waiting for the player to press a control.</summary>
		Waiting,
		/// <summary>The slot was rebound (and saved for the player).</summary>
		Completed,
		/// <summary>The cancel control was pressed, or <see cref="InputActions.CancelRebind"/> was called.</summary>
		Cancelled
	}

	/// <summary>One rebindable control of an input action, as menus show it.</summary>
	/// <param name="Slot">The slot (0 = the first): the bindings' parts in order.</param>
	/// <param name="Binding">The binding the slot belongs to (0 = the first).</param>
	/// <param name="Composite">"None", "Axis" or "Vector2".</param>
	/// <param name="Part">The composite part ("Up", "Negative", ...) or "".</param>
	/// <param name="Path">The control the slot reads, the player's override when there is one ("Keyboard/Space").</param>
	/// <param name="DefaultPath">The control the project's settings give the slot.</param>
	/// <param name="Overridden">True when the player rebound the slot.</param>
	/// <param name="DisplayName">A label for menus ("Space", "Gamepad A").</param>
	/// <param name="Modifier">A button that must be held for the binding to act, or "".</param>
	public sealed record InputBindingSlot(int Slot, int Binding, string Composite, string Part, string Path, string DefaultPath, bool Overridden, string DisplayName, string Modifier);

	/// <summary>
	/// The named input actions of the project's Input settings (Docs/Design/InputActions.md), read by name
	/// ("Map/Action", or "Action" for the first map that has it) in the context scene, which evaluates them at
	/// the start of every frame. Methods throw <see cref="InvalidOperationException"/> while no scene plays or
	/// for unknown actions and maps.
	/// </summary>
	public static class InputActions
	{
		/// <summary>True while the action is held: a button, or an axis or stick moved at least halfway.</summary>
		public static bool IsPressed(string action) => Invoke("IsPressed", action).GetBoolean();

		/// <summary>True in the frame the action became pressed (also for a tap between two frames).</summary>
		public static bool WasPressedThisFrame(string action) => Invoke("WasPressedThisFrame", action).GetBoolean();

		/// <summary>True in the frame the action stopped being pressed.</summary>
		public static bool WasReleasedThisFrame(string action) => Invoke("WasReleasedThisFrame", action).GetBoolean();

		/// <summary>Button actions: how far the strongest control is pressed (0 to 1); Value actions: the axis; Vector2 actions: the length.</summary>
		public static float ReadValue(string action) => Invoke("ReadValue", action).GetSingle();

		/// <summary>Vector2 actions: the vector (+Y up); other actions: (<see cref="ReadValue"/>, 0).</summary>
		public static Vector2 ReadVector2(string action)
		{
			JsonElement vector = Invoke("ReadVector2", action);
			return new Vector2(vector[0].GetSingle(), vector[1].GetSingle());
		}

		/// <summary>"Button", "Value" or "Vector2".</summary>
		public static string GetActionType(string action) => Invoke("GetActionType", action).GetString() ?? "Button";

		/// <summary>Enables an action map; its actions read input from the next frame.</summary>
		public static void EnableMap(string map) => Invoke("EnableMap", map);

		/// <summary>Disables an action map: its actions read nothing at once.</summary>
		public static void DisableMap(string map) => Invoke("DisableMap", map);

		/// <summary>True when the action map is enabled.</summary>
		public static bool IsMapEnabled(string map) => Invoke("IsMapEnabled", map).GetBoolean();

		/// <summary>The action's rebindable slots with their current and default controls.</summary>
		public static IReadOnlyList<InputBindingSlot> GetBindings(string action)
		{
			JsonElement slots = Invoke("GetBindings", action);
			var result = new List<InputBindingSlot>(slots.GetArrayLength());
			foreach (JsonElement slot in slots.EnumerateArray())
			{
				result.Add(new InputBindingSlot(
					slot.GetProperty("Slot").GetInt32(),
					slot.GetProperty("Binding").GetInt32(),
					slot.GetProperty("Composite").GetString() ?? "None",
					slot.GetProperty("Part").GetString() ?? "",
					slot.GetProperty("Path").GetString() ?? "",
					slot.GetProperty("DefaultPath").GetString() ?? "",
					slot.GetProperty("Overridden").GetBoolean(),
					slot.GetProperty("DisplayName").GetString() ?? "",
					slot.GetProperty("Modifier").GetString() ?? ""));
			}
			return result;
		}

		/// <summary>Rebinds a slot to a control path ("Keyboard/J"), saved for the player; the project's own path removes the override.</summary>
		public static void SetBindingOverride(string action, int slot, string path) => Invoke("SetBindingOverride", action, slot, path);

		/// <summary>Gives a slot its project control back.</summary>
		public static void RemoveBindingOverride(string action, int slot) => Invoke("RemoveBindingOverride", action, slot);

		/// <summary>Removes the player's overrides of one action, or of every action when <paramref name="action"/> is null.</summary>
		public static void ResetBindingOverrides(string? action = null) => Invoke("ResetBindingOverrides", action);

		/// <summary>
		/// Waits for the next control the player presses that the slot accepts and makes it the slot's override.
		/// <paramref name="cancelPath"/>: the control that cancels ("" = none); <paramref name="devices"/>: accepted
		/// devices ("Keyboard", "Mouse", "Gamepad"; none = every device). Poll <see cref="RebindStatus"/>.
		/// </summary>
		public static void StartRebind(string action, int slot, string cancelPath = "Keyboard/Escape", params string[] devices) =>
			Invoke("StartRebind", action, slot, cancelPath, devices.Length == 0 ? null : devices);

		/// <summary>Cancels a waiting rebind.</summary>
		public static void CancelRebind() => Invoke("CancelRebind");

		/// <summary>The state of the last rebind of the context scene.</summary>
		public static InputRebindStatus RebindStatus => Enum.Parse<InputRebindStatus>(Invoke("GetRebindState").GetProperty("Status").GetString() ?? "None");

		/// <summary>The control the last rebind chose, or null unless <see cref="RebindStatus"/> is Completed.</summary>
		public static string? RebindPath
		{
			get
			{
				JsonElement path = Invoke("GetRebindState").GetProperty("Path");
				return path.ValueKind == JsonValueKind.String ? path.GetString() : null;
			}
		}

		private static JsonElement Invoke(string function, params object?[] arguments)
		{
			string result = Native.InvokeEngineJson($"InputActions.{function}", JsonSerializer.Serialize(arguments, MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}
	}
}
