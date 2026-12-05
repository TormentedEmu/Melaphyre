using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;

namespace Melaphyre.Interop
{
	/// <summary>
	/// Editor command and script function handlers by ID. Native code knows only the IDs; the delegates
	/// stay here and are dropped when their plugin unloads (a stored delegate would keep the plugin's
	/// collectible context alive).
	/// </summary>
	internal static class HandlerTable
	{
		private sealed class Handler
		{
			public Handler(LoadedPlugin owner, string name, Func<JsonElement, object?>? command, Func<JsonElement[], object?>? function)
			{
				Owner = owner;
				Name = name;
				Command = command;
				Function = function;
			}

			public LoadedPlugin Owner { get; }
			public string Name { get; }
			public Func<JsonElement, object?>? Command { get; }
			public Func<JsonElement[], object?>? Function { get; }
		}

		private static readonly Dictionary<int, Handler> s_Handlers = new();
		private static int s_NextId = 1;

		public static int AddCommand(LoadedPlugin owner, string name, Func<JsonElement, object?> command) => Add(new Handler(owner, name, command, null));

		public static int AddFunction(LoadedPlugin owner, string name, Func<JsonElement[], object?> function) => Add(new Handler(owner, name, null, function));

		public static void Remove(int id) => s_Handlers.Remove(id);

		public static void RemovePlugin(LoadedPlugin plugin)
		{
			foreach (int id in s_Handlers.Where(entry => entry.Value.Owner == plugin).Select(entry => entry.Key).ToList())
				s_Handlers.Remove(id);
		}

		/// <summary>The error object of a failed call: {"exception": type name or "", "message": text}.</summary>
		public static string DescribeFailure(string exceptionType, string message) =>
			JsonSerializer.Serialize(new Dictionary<string, string> { ["exception"] = exceptionType, ["message"] = message });

		/// <summary>
		/// Runs a handler: (1, the JSON result), or (0, error object) when it failed, or (-1, error
		/// object) for an unknown ID.
		/// </summary>
		public static (int Status, string Text) Invoke(int id, string argumentsJson)
		{
			if (!s_Handlers.TryGetValue(id, out Handler? handler))
				return (-1, DescribeFailure(string.Empty, $"no plugin handler has the ID {id}"));

			JsonElement arguments;
			try
			{
				string text = string.IsNullOrWhiteSpace(argumentsJson) ? (handler.Command != null ? "{}" : "[]") : argumentsJson;
				using JsonDocument document = JsonDocument.Parse(text, new JsonDocumentOptions { MaxDepth = MelaphyreJson.MaxDepth });
				// A clone outlives the document, so handlers may keep the values.
				arguments = document.RootElement.Clone();
			}
			catch (JsonException exception)
			{
				return (0, DescribeFailure(string.Empty, $"the arguments of '{handler.Name}' are not valid JSON: {exception.Message}"));
			}

			LoadedPlugin owner = handler.Owner;
			using PluginContext.Scope scope = PluginContext.Enter(owner);
			object? result;
			try
			{
				if (handler.Command != null)
				{
					result = handler.Command(arguments);
				}
				else
				{
					if (arguments.ValueKind != JsonValueKind.Array)
						return (0, DescribeFailure(string.Empty, $"the arguments of '{handler.Name}' must be a JSON array"));
					result = handler.Function!(arguments.EnumerateArray().ToArray());
				}
			}
			catch (Exception exception)
			{
				Native.Log(LogLevel.Error, $"Plugin '{owner.Name}': '{handler.Name}' threw {exception}");
				return (0, DescribeFailure(exception.GetType().Name, exception.Message));
			}

			try
			{
				return (1, JsonSerializer.Serialize(result, owner.JsonOptions));
			}
			catch (Exception exception) when (exception is JsonException or NotSupportedException or InvalidOperationException or ArgumentException)
			{
				return (0, DescribeFailure(exception.GetType().Name, $"the result of '{handler.Name}' cannot be converted to JSON: {exception.Message}"));
			}
		}

		private static int Add(Handler handler)
		{
			// IDs are never reused, so a stale ID can never reach another plugin's handler.
			if (s_NextId == int.MaxValue)
				throw new InvalidOperationException("too many plugin handlers were registered in this process");
			int id = s_NextId++;
			s_Handlers.Add(id, handler);
			return id;
		}
	}
}
