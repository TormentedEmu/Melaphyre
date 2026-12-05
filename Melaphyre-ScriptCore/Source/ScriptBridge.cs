using System;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// Functions Lua scripts call with <c>Plugins.Call("Name", ...)</c>. Arguments arrive as JSON values
	/// (numbers, strings, booleans, arrays and objects; vectors as arrays, entities as ID strings); the
	/// returned value is converted to JSON and then to Lua values. Exceptions raise a Lua error in the
	/// calling script. Register them from a plugin callback (usually <see cref="Plugin.OnLoad"/>).
	/// </summary>
	public static class ScriptBridge
	{
		/// <summary>Registers a function; names are unique across plugins ("MyPlugin.Score").</summary>
		/// <exception cref="ArgumentException">Invalid name, or the name is taken.</exception>
		/// <exception cref="InvalidOperationException">Not called from a plugin callback.</exception>
		public static void Register(string name, string description, Func<JsonElement[], object?> function)
		{
			ArgumentNullException.ThrowIfNull(name);
			ArgumentNullException.ThrowIfNull(function);
			LoadedPlugin owner = PluginContext.Current ?? throw new InvalidOperationException("ScriptBridge.Register must be called from a plugin callback (for example OnLoad)");
			int handlerId = HandlerTable.AddFunction(owner, name, function);
			try
			{
				Native.RegisterScriptFunction(owner.ID, name, description ?? string.Empty, handlerId);
			}
			catch
			{
				HandlerTable.Remove(handlerId);
				throw;
			}
		}

		/// <summary>Registers a function without a description.</summary>
		public static void Register(string name, Func<JsonElement[], object?> function) => Register(name, string.Empty, function);
	}
}
