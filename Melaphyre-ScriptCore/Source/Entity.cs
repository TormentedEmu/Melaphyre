using System;
using System.Numerics;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>
	/// A handle to an entity of the active scene (the playing scene, or the edited one in the editor),
	/// identified by its UUID. Copying it copies the handle; members other than <see cref="ID"/> and
	/// <see cref="IsValid"/> throw <see cref="InvalidOperationException"/> once the entity is gone.
	/// </summary>
	public readonly struct Entity : IEquatable<Entity>
	{
		/// <summary>Creates a handle for the entity with this UUID (0 is no entity).</summary>
		public Entity(ulong id)
		{
			ID = id;
		}

		/// <summary>The entity's UUID; 0 for the default (null) handle.</summary>
		public ulong ID { get; }

		/// <summary>True while the entity exists in the active scene and is not being destroyed.</summary>
		public bool IsValid => ID != 0 && Native.IsEntityValid(ID);

		/// <summary>The entity's name.</summary>
		public string Name => Native.GetEntityName(ID);

		/// <summary>Position in world space.</summary>
		public Vector3 Position
		{
			get => Native.GetPosition(ID);
			set => Native.SetPosition(ID, value);
		}

		/// <summary>Rotation in world space.</summary>
		public Quaternion Rotation
		{
			get => Native.GetRotation(ID);
			set => Native.SetRotation(ID, value);
		}

		/// <summary>Destroys the entity and its children (at the end of the frame while the scene plays).</summary>
		public void Destroy() => Native.DestroyEntity(ID);

		/// <summary>True when the entity has the component ("Light", "Rigidbody", ...).</summary>
		public bool HasComponent(string component) => Native.HasComponent(ID, component);

		/// <summary>Adds the component (or keeps the existing one) and returns a proxy for it.</summary>
		public ComponentProxy AddComponent(string component)
		{
			Native.AddComponent(ID, component);
			return new ComponentProxy(this, component);
		}

		/// <summary>A proxy for the component, or null when the entity does not have it.</summary>
		public ComponentProxy? GetComponent(string component) => HasComponent(component) ? new ComponentProxy(this, component) : null;

		/// <summary>Removes the component (Transform and the other required components cannot be removed).</summary>
		public void RemoveComponent(string component) => Native.RemoveComponent(ID, component);

		/// <inheritdoc/>
		public bool Equals(Entity other) => ID == other.ID;

		/// <inheritdoc/>
		public override bool Equals(object? obj) => obj is Entity other && Equals(other);

		/// <inheritdoc/>
		public override int GetHashCode() => ID.GetHashCode();

		/// <summary>True for handles of the same entity.</summary>
		public static bool operator ==(Entity left, Entity right) => left.Equals(right);

		/// <summary>True for handles of different entities.</summary>
		public static bool operator !=(Entity left, Entity right) => !left.Equals(right);

		/// <inheritdoc/>
		public override string ToString() => $"Entity({ID})";
	}
}
