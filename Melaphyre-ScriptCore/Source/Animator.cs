using System;
using System.Numerics;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// Typed access to an entity's Animator component (Docs/Design/Animation.md §10.1): its fields and the
	/// methods the engine registers for it (states, parameters, crossfades, bones, root motion). Every call
	/// goes through <see cref="ComponentProxy.Invoke(string, object?[])"/>; failures (no controller, an
	/// unknown state or parameter, a scene that is not playing) throw <see cref="InvalidOperationException"/>.
	/// </summary>
	public sealed class Animator
	{
		/// <summary>Wraps an Animator component proxy.</summary>
		/// <exception cref="ArgumentException">The proxy is not an Animator.</exception>
		public Animator(ComponentProxy component)
		{
			ArgumentNullException.ThrowIfNull(component);
			if (component.Name != "Animator")
				throw new ArgumentException($"Animator: the component is a {component.Name}, not an Animator", nameof(component));
			Component = component;
		}

		/// <summary>The Animator of an entity, or null when it has none.</summary>
		public static Animator? Of(Entity entity) => entity.GetComponent("Animator") is ComponentProxy proxy ? new Animator(proxy) : null;

		/// <summary>The underlying component proxy.</summary>
		public ComponentProxy Component { get; }

		/// <summary>Multiplies the speed of every state (0 to 100).</summary>
		public float Speed
		{
			get => Component.Get<float>("Speed");
			set => Component.Set("Speed", value);
		}

		/// <summary>"Off", "Apply" or "Manual".</summary>
		public string RootMotion
		{
			get => Component.Get<string>("RootMotion") ?? "Off";
			set => Component.Set("RootMotion", value);
		}

		/// <summary>Switches to a state at once.</summary>
		public void Play(string state, float normalizedTime = 0.0f) => Component.Invoke("Play", state, normalizedTime);

		/// <summary>Blends to a state over <paramref name="duration"/> seconds.</summary>
		public void CrossFade(string state, float duration, float normalizedTime = 0.0f) => Component.Invoke("CrossFade", state, duration, normalizedTime);

		/// <summary>Sets a Float parameter.</summary>
		public void SetFloat(string name, float value) => Component.Invoke("SetFloat", name, value);

		/// <summary>The value of a Float parameter.</summary>
		public float GetFloat(string name) => Component.Invoke<float>("GetFloat", name);

		/// <summary>Sets an Int parameter.</summary>
		public void SetInteger(string name, long value) => Component.Invoke("SetInteger", name, value);

		/// <summary>The value of an Int parameter.</summary>
		public long GetInteger(string name) => Component.Invoke<long>("GetInteger", name);

		/// <summary>Sets a Bool parameter.</summary>
		public void SetBool(string name, bool value) => Component.Invoke("SetBool", name, value);

		/// <summary>The value of a Bool parameter.</summary>
		public bool GetBool(string name) => Component.Invoke<bool>("GetBool", name);

		/// <summary>Sets a Trigger parameter; the next transition that tests it consumes it.</summary>
		public void SetTrigger(string name) => Component.Invoke("SetTrigger", name);

		/// <summary>Clears a Trigger parameter no transition consumed.</summary>
		public void ResetTrigger(string name) => Component.Invoke("ResetTrigger", name);

		/// <summary>The current state (a crossfade's source).</summary>
		public string CurrentState => Component.Invoke<string>("GetCurrentState") ?? string.Empty;

		/// <summary>A running crossfade's destination, or an empty string.</summary>
		public string NextState => Component.Invoke<string>("GetNextState") ?? string.Empty;

		/// <summary>Whether a crossfade is running.</summary>
		public bool IsInTransition => Component.Invoke<bool>("IsInTransition");

		/// <summary>The current state's time in clip lengths (not wrapped).</summary>
		public float NormalizedTime => Component.Invoke<float>("GetNormalizedTime");

		/// <summary>Whether the controller has a state of that name.</summary>
		public bool HasState(string state) => Component.Invoke<bool>("HasState", state);

		/// <summary>The first entity named <paramref name="name"/> below the Animator, or null.</summary>
		public Entity? GetBone(string name)
		{
			JsonElement bone = Component.Invoke("GetBone", name);
			return bone.ValueKind == JsonValueKind.Null ? null : bone.Deserialize<Entity>(MelaphyreJson.Current);
		}

		/// <summary>Parents <paramref name="entity"/> to a bone, keeping its local transform as the offset.</summary>
		public void Attach(Entity entity, string bone) => Component.Invoke("Attach", entity, bone);

		/// <summary>The root motion of the last update in world space (zero with RootMotion "Off").</summary>
		public Vector3 DeltaPosition => Component.Invoke<Vector3>("GetDeltaPosition");

		/// <summary>The root rotation of the last update about the entity's up axis.</summary>
		public Quaternion DeltaRotation => Component.Invoke<Quaternion>("GetDeltaRotation");

		/// <inheritdoc/>
		public override string ToString() => $"Animator({Component.Entity})";
	}
}
