using System;
using System.Text.Json;

namespace Melaphyre
{
	/// <summary>
	/// Typed access to an entity's LODGroup component (Docs/Design/Instancing.md §5): the group shows one level of
	/// detail at a time, chosen per view by its size on screen. Fields go through
	/// <see cref="ComponentProxy.Get{T}(string)"/> and <see cref="ComponentProxy.Set(string, object?)"/>, methods through
	/// <see cref="ComponentProxy.Invoke(string, object?[])"/>; the levels themselves are the "Levels" field (an array of
	/// records with ScreenRelativeHeight and Renderers).
	/// </summary>
	public sealed class LODGroup
	{
		/// <summary>Wraps a LODGroup component proxy.</summary>
		/// <exception cref="ArgumentException">The proxy is not a LODGroup.</exception>
		public LODGroup(ComponentProxy component)
		{
			ArgumentNullException.ThrowIfNull(component);
			if (component.Name != "LODGroup")
				throw new ArgumentException($"LODGroup: the component is a {component.Name}, not a LODGroup", nameof(component));
			Component = component;
		}

		/// <summary>The LODGroup of an entity, or null when it has none.</summary>
		public static LODGroup? Of(Entity entity) => entity.GetComponent("LODGroup") is ComponentProxy proxy ? new LODGroup(proxy) : null;

		/// <summary>The underlying component proxy.</summary>
		public ComponentProxy Component { get; }

		/// <summary>-1: the level is chosen by the group's size on screen; else always this level (past the last: none).</summary>
		public int ForceLOD
		{
			get => Component.Get<int>("ForceLOD");
			set => Component.Set("ForceLOD", value);
		}

		/// <summary>The object's largest extent in the entity's space.</summary>
		public float Size
		{
			get => Component.Get<float>("Size");
			set => Component.Set("Size", value);
		}

		/// <summary>The number of levels.</summary>
		public int LevelCount => Component.Get<JsonElement>("Levels").GetArrayLength();

		/// <summary>The level the main camera shows now; -1 when none (the group is culled, or there is no main camera).</summary>
		public int CurrentLOD => Component.Invoke("GetCurrentLOD").GetInt32();

		/// <summary>Sets <see cref="Size"/> and the reference point from the bounds of every level's meshes; false when no renderer has a mesh.</summary>
		public bool RecalculateBounds() => Component.Invoke("RecalculateBounds").GetBoolean();
	}
}
