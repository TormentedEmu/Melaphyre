using System;

namespace Melaphyre.Interop
{
	/// <summary>
	/// The plugin whose code runs on this thread (set around every callback and handler): logs carry its
	/// name, registrations belong to it, and JSON uses its options.
	/// </summary>
	internal static class PluginContext
	{
		[ThreadStatic]
		private static LoadedPlugin? t_Current;

		public static LoadedPlugin? Current => t_Current;

		public static Scope Enter(LoadedPlugin plugin)
		{
			LoadedPlugin? previous = t_Current;
			t_Current = plugin;
			return new Scope(previous);
		}

		public readonly struct Scope : IDisposable
		{
			private readonly LoadedPlugin? m_Previous;

			public Scope(LoadedPlugin? previous)
			{
				m_Previous = previous;
			}

			public void Dispose() => t_Current = m_Previous;
		}
	}
}
