using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>The clock of the active scene (zero when no scene is active).</summary>
	public static class Time
	{
		/// <summary>Scaled seconds since the scene started playing.</summary>
		public static double Elapsed
		{
			get
			{
				Native.GetTime(out double time, out _, out _);
				return time;
			}
		}

		/// <summary>Scaled seconds of the current frame.</summary>
		public static float DeltaTime
		{
			get
			{
				Native.GetTime(out _, out float deltaTime, out _);
				return deltaTime;
			}
		}

		/// <summary>Seconds of one fixed (physics) step.</summary>
		public static float FixedDeltaTime
		{
			get
			{
				Native.GetTime(out _, out _, out float fixedDeltaTime);
				return fixedDeltaTime;
			}
		}
	}
}
