using System;
using System.Collections.Generic;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// The project's audio buses (Docs/Design/AudioMixer.md): volumes in decibels with fades, mute, solo and the
	/// buses' effect parameters, for settings menus and game moments. Changes belong to the running game (they
	/// survive scene loads) and are reset when play stops in the editor. Methods throw
	/// <see cref="InvalidOperationException"/> for unknown buses, effects and parameters.
	/// </summary>
	public static class AudioMixer
	{
		/// <summary>Volumes at or below this many decibels are silent.</summary>
		public const float MinVolume = -80.0f;

		/// <summary>The loudest volume a bus can have, in decibels.</summary>
		public const float MaxVolume = 20.0f;

		/// <summary>The buses in the order of the project's settings (Master first).</summary>
		public static IReadOnlyList<string> GetBuses()
		{
			JsonElement buses = Invoke("GetBuses");
			var result = new List<string>(buses.GetArrayLength());
			foreach (JsonElement bus in buses.EnumerateArray())
				result.Add(bus.GetString() ?? string.Empty);
			return result;
		}

		/// <summary>True when the mixer has a bus with this name.</summary>
		public static bool HasBus(string bus) => Invoke("HasBus", bus).GetBoolean();

		/// <summary>The bus's volume in decibels (moving while a fade runs).</summary>
		public static float GetVolume(string bus) => Invoke("GetVolume", bus).GetSingle();

		/// <summary>Sets the bus's volume in decibels (clamped to <see cref="MinVolume"/>..<see cref="MaxVolume"/>), at once or over <paramref name="fadeSeconds"/> of unscaled time.</summary>
		public static void SetVolume(string bus, float decibels, float fadeSeconds = 0.0f) => Invoke("SetVolume", bus, decibels, fadeSeconds);

		/// <summary>True when the bus is muted.</summary>
		public static bool IsMuted(string bus) => Invoke("IsMuted", bus).GetBoolean();

		/// <summary>Mutes or unmutes the bus (and so everything under it).</summary>
		public static void SetMuted(string bus, bool muted) => Invoke("SetMuted", bus, muted);

		/// <summary>True when the bus is soloed.</summary>
		public static bool IsSoloed(string bus) => Invoke("IsSoloed", bus).GetBoolean();

		/// <summary>Solos the bus: while any bus is soloed, only soloed buses, their parents and children are heard.</summary>
		public static void SetSoloed(string bus, bool soloed) => Invoke("SetSoloed", bus, soloed);

		/// <summary>The linear gain a sound on the bus gets from the mixer (its and its parents' volumes, mutes and solos).</summary>
		public static float GetEffectiveGain(string bus) => Invoke("GetEffectiveGain", bus).GetSingle();

		/// <summary>How many effects the bus has.</summary>
		public static int GetEffectCount(string bus) => Invoke("GetEffectCount", bus).GetInt32();

		/// <summary>An effect parameter ("Enabled" 0 or 1, "Cutoff" in hertz, "Feedback", "Wet", "Dry") of the bus's effect at <paramref name="effect"/> (0 = the first).</summary>
		public static float GetEffectParameter(string bus, int effect, string parameter) => Invoke("GetEffectParameter", bus, effect, parameter).GetSingle();

		/// <summary>Changes an effect parameter (see <see cref="GetEffectParameter"/>); values are clamped to their range.</summary>
		public static void SetEffectParameter(string bus, int effect, string parameter, float value) => Invoke("SetEffectParameter", bus, effect, parameter, value);

		/// <summary>The linear gain of a volume in decibels (0 dB = 1, -6 dB ≈ 0.5, <see cref="MinVolume"/> and below = 0).</summary>
		public static float DecibelsToLinear(float decibels)
		{
			if (!(decibels > MinVolume))
				return 0.0f;
			return MathF.Pow(10.0f, MathF.Min(decibels, MaxVolume) / 20.0f);
		}

		/// <summary>The volume in decibels of a linear gain (a 0 to 1 slider); 0 and below = <see cref="MinVolume"/>.</summary>
		public static float LinearToDecibels(float linear)
		{
			if (!(linear > 0.0f))
				return MinVolume;
			return Math.Clamp(20.0f * MathF.Log10(linear), MinVolume, MaxVolume);
		}

		private static JsonElement Invoke(string function, params object?[] arguments)
		{
			string result = Native.InvokeEngineJson($"AudioMixer.{function}", JsonSerializer.Serialize(arguments, MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}
	}
}
