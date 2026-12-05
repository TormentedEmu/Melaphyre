using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// The keyboard of the running application. Answers are stable for the whole frame; without an
	/// application window (headless tools) no key is down.
	/// </summary>
	public static class Input
	{
		private const int QueryDown = 0;
		private const int QueryPressedThisFrame = 1;
		private const int QueryReleasedThisFrame = 2;

		/// <summary>True while the key is held down.</summary>
		public static bool GetKey(Key key) => Native.GetKey(key, QueryDown);

		/// <summary>True in the frame the key was pressed.</summary>
		public static bool GetKeyDown(Key key) => Native.GetKey(key, QueryPressedThisFrame);

		/// <summary>True in the frame the key was released.</summary>
		public static bool GetKeyUp(Key key) => Native.GetKey(key, QueryReleasedThisFrame);
	}
}
