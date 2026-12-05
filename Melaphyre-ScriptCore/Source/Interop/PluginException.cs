using System;

namespace Melaphyre.Interop
{
	/// <summary>An expected failure of a plugin operation; its message is reported as is.</summary>
	internal sealed class PluginException : Exception
	{
		public PluginException(string message)
			: base(message)
		{
		}

		public PluginException(string message, Exception innerException)
			: base(message, innerException)
		{
		}
	}
}
