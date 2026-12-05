using System;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// Editor commands contributed by plugins. They appear in the editor's command registry with their
	/// JSON schema, so the editor, the command line, JSON-RPC and MCP clients can run them. Register
	/// them from a plugin callback (usually <see cref="Plugin.OnLoad"/>); they are removed when the
	/// plugin unloads.
	/// </summary>
	public static class EditorCommands
	{
		/// <summary>The schema of a command without parameters.</summary>
		public const string NoParameters = "{\"type\":\"object\",\"properties\":{}}";

		/// <summary>
		/// Registers a command. <paramref name="name"/> is the action: a lowercase letter followed by
		/// letters and digits ("bake"); the command appears as "plugin.&lt;plugin&gt;.&lt;action&gt;"
		/// ("plugin.myPlugin.bake"). <paramref name="parameterSchemaJson"/> is a JSON Schema object
		/// describing the parameters; <paramref name="handler"/> receives them as a JSON object and
		/// returns a value that is converted to JSON (null for none). Exceptions thrown by the handler
		/// become the command's error.
		/// </summary>
		/// <exception cref="ArgumentException">Invalid name or schema, or the name is taken.</exception>
		/// <exception cref="InvalidOperationException">Not called from a plugin callback.</exception>
		public static void Register(string name, string description, string parameterSchemaJson, Func<JsonElement, object?> handler)
		{
			ArgumentNullException.ThrowIfNull(name);
			ArgumentNullException.ThrowIfNull(handler);
			LoadedPlugin owner = PluginContext.Current ?? throw new InvalidOperationException("EditorCommands.Register must be called from a plugin callback (for example OnLoad)");
			int handlerId = HandlerTable.AddCommand(owner, name, handler);
			try
			{
				Native.RegisterEditorCommand(owner.ID, name, description ?? string.Empty, string.IsNullOrWhiteSpace(parameterSchemaJson) ? NoParameters : parameterSchemaJson, handlerId);
			}
			catch
			{
				HandlerTable.Remove(handlerId);
				throw;
			}
		}

		/// <summary>Registers a command without parameters.</summary>
		public static void Register(string name, string description, Func<JsonElement, object?> handler) => Register(name, description, NoParameters, handler);
	}
}
