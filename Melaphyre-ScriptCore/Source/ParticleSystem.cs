using System;

namespace Melaphyre
{
	/// <summary>
	/// Typed access to an entity's ParticleSystem component (Docs/Design/Particles.md §8): a few common fields and
	/// the methods the engine registers for it (playback, emission, queries). Every call goes through
	/// <see cref="ComponentProxy.Invoke(string, object?[])"/>; methods fail with <see cref="InvalidOperationException"/>
	/// while the scene is not playing. Other fields: <see cref="ComponentProxy.Get{T}(string)"/> and
	/// <see cref="ComponentProxy.Set(string, object?)"/> by their PascalCase names.
	/// </summary>
	public sealed class ParticleSystem
	{
		/// <summary>Wraps a ParticleSystem component proxy.</summary>
		/// <exception cref="ArgumentException">The proxy is not a ParticleSystem.</exception>
		public ParticleSystem(ComponentProxy component)
		{
			ArgumentNullException.ThrowIfNull(component);
			if (component.Name != "ParticleSystem")
				throw new ArgumentException($"ParticleSystem: the component is a {component.Name}, not a ParticleSystem", nameof(component));
			Component = component;
		}

		/// <summary>The ParticleSystem of an entity, or null when it has none.</summary>
		public static ParticleSystem? Of(Entity entity) => entity.GetComponent("ParticleSystem") is ComponentProxy proxy ? new ParticleSystem(proxy) : null;

		/// <summary>The underlying component proxy.</summary>
		public ComponentProxy Component { get; }

		/// <summary>Seconds of one cycle (0.05 to 100000).</summary>
		public float Duration
		{
			get => Component.Get<float>("Duration");
			set => Component.Set("Duration", value);
		}

		/// <summary>Whether the cycle restarts at its end.</summary>
		public bool Looping
		{
			get => Component.Get<bool>("Looping");
			set => Component.Set("Looping", value);
		}

		/// <summary>Particles emitted per second.</summary>
		public float RateOverTime
		{
			get => Component.Get<float>("RateOverTime");
			set => Component.Set("RateOverTime", value);
		}

		/// <summary>Live particles at most (1 to 1000000).</summary>
		public int MaxParticles
		{
			get => Component.Get<int>("MaxParticles");
			set => Component.Set("MaxParticles", value);
		}

		/// <summary>The random seed (0: derived from the entity's ID).</summary>
		public uint Seed
		{
			get => Component.Get<uint>("Seed");
			set => Component.Set("Seed", value);
		}

		/// <summary>Starts the system (from the beginning when stopped) or resumes it when paused.</summary>
		public void Play() => Component.Invoke("Play");

		/// <summary>Freezes the system and its particles until <see cref="Play"/>.</summary>
		public void Pause() => Component.Invoke("Pause");

		/// <summary>Stops emitting; live particles finish their lives unless <paramref name="clear"/>.</summary>
		public void Stop(bool clear = false) => Component.Invoke("Stop", clear);

		/// <summary>Stops, clears, restarts the random stream from the seed and plays.</summary>
		public void Restart() => Component.Invoke("Restart");

		/// <summary>Removes every live particle.</summary>
		public void Clear() => Component.Invoke("Clear");

		/// <summary>Emits <paramref name="count"/> particles now; returns how many were added (fewer when the system is full).</summary>
		public long Emit(long count) => Component.Invoke<long>("Emit", count);

		/// <summary>
		/// Fast-forwards the system by <paramref name="seconds"/>: only the last two lifetimes are simulated, in 1/30 s
		/// steps, coarser for very large MaxParticles; a finish on the way runs the stop action at the next frame.
		/// </summary>
		public void Simulate(float seconds) => Component.Invoke("Simulate", seconds);

		/// <summary>Whether the system plays.</summary>
		public bool IsPlaying => Component.Invoke<bool>("IsPlaying");

		/// <summary>Whether the system is paused.</summary>
		public bool IsPaused => Component.Invoke<bool>("IsPaused");

		/// <summary>Whether the system emits now.</summary>
		public bool IsEmitting => Component.Invoke<bool>("IsEmitting");

		/// <summary>Whether the system plays or still has particles.</summary>
		public bool IsAlive => Component.Invoke<bool>("IsAlive");

		/// <inheritdoc/>
		public override string ToString() => $"ParticleSystem({Component.Entity})";
	}
}
