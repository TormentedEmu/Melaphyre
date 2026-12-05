using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>Severity of a log message (the engine's LogLevel).</summary>
	public enum LogLevel
	{
		/// <summary>Detailed diagnostics.</summary>
		Trace = 0,
		/// <summary>Debugging information.</summary>
		Debug,
		/// <summary>Normal progress messages.</summary>
		Info,
		/// <summary>Something unexpected that the plugin handled.</summary>
		Warning,
		/// <summary>A failure.</summary>
		Error,
		/// <summary>A failure the game cannot recover from.</summary>
		Critical
	}

	/// <summary>
	/// Writes to the engine log (the editor console and the log file). Messages logged from a plugin's
	/// callback are prefixed with the plugin's name. Safe to call from any thread.
	/// </summary>
	public static class Log
	{
		/// <summary>Logs at <see cref="LogLevel.Trace"/>.</summary>
		public static void Trace(string message) => Write(LogLevel.Trace, message);

		/// <summary>Logs at <see cref="LogLevel.Debug"/>.</summary>
		public static void Debug(string message) => Write(LogLevel.Debug, message);

		/// <summary>Logs at <see cref="LogLevel.Info"/>.</summary>
		public static void Info(string message) => Write(LogLevel.Info, message);

		/// <summary>Logs at <see cref="LogLevel.Warning"/>.</summary>
		public static void Warning(string message) => Write(LogLevel.Warning, message);

		/// <summary>Logs at <see cref="LogLevel.Error"/>.</summary>
		public static void Error(string message) => Write(LogLevel.Error, message);

		/// <summary>Logs at <see cref="LogLevel.Critical"/>.</summary>
		public static void Critical(string message) => Write(LogLevel.Critical, message);

		/// <summary>Logs <paramref name="message"/> at <paramref name="level"/>.</summary>
		public static void Write(LogLevel level, string message)
		{
			string? plugin = PluginContext.Current?.Name;
			Native.Log(level, plugin is null ? message ?? string.Empty : $"[{plugin}] {message}");
		}
	}
}
