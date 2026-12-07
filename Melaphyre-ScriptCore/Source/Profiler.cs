using Melaphyre.Interop;

using System;
using System.Collections.Generic;

namespace Melaphyre
{
	/// <summary>
	/// Markers around your own code in the engine's profiler (the editor's Profiler window, the profiler.*
	/// commands, Melaphyre-Runtime --profile), the recording switch and the last frame's times. Samples nest
	/// and must end in the callback that began them: the engine ends the ones a callback leaves open (with a
	/// warning naming the plugin). Main thread only, like the rest of the API.
	/// </summary>
	public static class Profiler
	{
		// The engine's limit of samples open at once (Profiler::MaxUserSampleDepth).
		private const int MaxOpenSamples = 64;

		// Sample names to the engine's scopes, registered on first use.
		private static readonly Dictionary<string, uint> s_Markers = new();

		/// <summary>Starts a sample named <paramref name="name"/> (1 to 256 bytes of UTF-8).</summary>
		/// <exception cref="InvalidOperationException">The name is invalid, or more than 64 samples are open.</exception>
		public static void BeginSample(string name) => Native.BeginProfilerSample(Marker(name), name);

		/// <summary>
		/// Ends the innermost open sample; with a name, only if that is the innermost one.
		/// </summary>
		/// <exception cref="InvalidOperationException">No sample is open in this callback, or another is innermost.</exception>
		public static void EndSample(string? name = null)
		{
			if (!Native.TryEndProfilerSample(name == null ? Native.NoProfilerScope : Marker(name), out string error))
				throw new InvalidOperationException(name == null ? $"Profiler.EndSample: {error}" : $"Profiler.EndSample(\"{name}\"): {error}");
		}

		/// <summary>Runs <paramref name="action"/> inside a sample; the sample ends even when it throws.</summary>
		public static void Sample(string name, Action action)
		{
			ArgumentNullException.ThrowIfNull(action);
			BeginSample(name);
			bool completed = false;
			try
			{
				action();
				completed = true;
			}
			finally
			{
				End(name, completed);
			}
		}

		/// <summary>Runs <paramref name="function"/> inside a sample and returns its result.</summary>
		public static T Sample<T>(string name, Func<T> function)
		{
			ArgumentNullException.ThrowIfNull(function);
			BeginSample(name);
			bool completed = false;
			try
			{
				T result = function();
				completed = true;
				return result;
			}
			finally
			{
				End(name, completed);
			}
		}

		/// <summary>Whether the profiler records frames; set it to start or stop recording.</summary>
		public static bool Enabled
		{
			get
			{
				Native.GetProfilerState(out bool enabled, out _, out _);
				return enabled;
			}
			set => Native.SetProfilerEnabled(value);
		}

		/// <summary>Milliseconds of the main thread's last recorded frame; null while nothing was recorded.</summary>
		public static double? LastCpuFrameTime
		{
			get
			{
				Native.GetProfilerState(out _, out double cpu, out _);
				return double.IsNaN(cpu) ? null : cpu;
			}
		}

		/// <summary>Milliseconds of the GPU's passes in the last frame whose timings are in; null without GPU timings.</summary>
		public static double? LastGpuFrameTime
		{
			get
			{
				Native.GetProfilerState(out _, out _, out double gpu);
				return double.IsNaN(gpu) ? null : gpu;
			}
		}

		private static uint Marker(string name)
		{
			ArgumentNullException.ThrowIfNull(name);
			if (s_Markers.TryGetValue(name, out uint scope))
				return scope;
			scope = Native.RegisterProfilerScope(name, Native.ProfilerScopeMarker);
			if (scope == Native.NoProfilerScope)
				throw new ArgumentException($"Profiler: '{name}' is not a usable sample name (1 to 256 bytes, and at most 10000 different names)", nameof(name));
			s_Markers[name] = scope;
			return scope;
		}

		// Ends a Sample's sample: a mismatch is an error after a normal return, but must not replace the
		// exception an action threw. After a throw, samples the action left open inside it end first (as
		// Lua's Profiler.Sample does).
		private static void End(string name, bool completed)
		{
			if (completed)
			{
				EndSample(name);
				return;
			}
			uint scope = Marker(name);
			for (int attempt = 0; attempt <= MaxOpenSamples; attempt++)
			{
				if (Native.TryEndProfilerSample(scope, out _))
					return;
				// Something else is innermost: end it and try again (nothing open: done).
				if (!Native.TryEndProfilerSample(Native.NoProfilerScope, out _))
					return;
			}
		}
	}
}
