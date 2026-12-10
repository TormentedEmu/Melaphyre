using System;
using System.Collections.Generic;
using System.Numerics;
using System.Text.Json;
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
		public string Name
		{
			get => Native.GetEntityName(ID);
			set => Invoke("SetName", value);
		}

		/// <summary>The entity's tag ("Untagged" when it has none of its own).</summary>
		public string Tag
		{
			get => Invoke("GetTag").GetString() ?? string.Empty;
			set => Invoke("SetTag", value);
		}

		/// <summary>The entity's layer, 0 to 31.</summary>
		public int Layer
		{
			get => Invoke("GetLayer").GetInt32();
			set => Invoke("SetLayer", value);
		}

		/// <summary>
		/// Whether the entity itself is switched on (its parents may still be off, see
		/// <see cref="IsActiveInHierarchy"/>). Setting it runs its Lua behaviours' OnEnable or OnDisable at once.
		/// </summary>
		public bool IsActive
		{
			get => Invoke("IsActive").GetBoolean();
			set => Invoke("SetActive", value);
		}

		/// <summary>Whether the entity and all its parents are switched on.</summary>
		public bool IsActiveInHierarchy => Invoke("IsActiveInHierarchy").GetBoolean();

		/// <summary>The parent, or null for a root. Setting it keeps the entity where it is in the world (<see cref="SetParent"/>).</summary>
		public Entity? Parent
		{
			get => EngineFunctions.ReadEntity(Invoke("GetParent"));
			set => SetParent(value);
		}

		/// <summary>The children, in order.</summary>
		public IReadOnlyList<Entity> Children => EngineFunctions.ReadEntities(Invoke("GetChildren"));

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

		/// <summary>Position relative to the parent.</summary>
		public Vector3 LocalPosition
		{
			get => ReadVector(Invoke("GetLocalTransform").GetProperty("Position"));
			set => Invoke("SetLocalPosition", value);
		}

		/// <summary>Rotation relative to the parent.</summary>
		public Quaternion LocalRotation
		{
			get
			{
				JsonElement value = Invoke("GetLocalTransform").GetProperty("Rotation");
				return new Quaternion(value[0].GetSingle(), value[1].GetSingle(), value[2].GetSingle(), value[3].GetSingle());
			}
			set => Invoke("SetLocalRotation", value);
		}

		/// <summary>Scale relative to the parent.</summary>
		public Vector3 LocalScale
		{
			get => ReadVector(Invoke("GetLocalTransform").GetProperty("Scale"));
			set => Invoke("SetLocalScale", value);
		}

		/// <summary>Where the entity looks: the world direction of its -Z.</summary>
		public Vector3 Forward => Vector3.Transform(-Vector3.UnitZ, Rotation);

		/// <summary>The world direction of the entity's +X.</summary>
		public Vector3 Right => Vector3.Transform(Vector3.UnitX, Rotation);

		/// <summary>The world direction of the entity's +Y.</summary>
		public Vector3 Up => Vector3.Transform(Vector3.UnitY, Rotation);

		/// <summary>
		/// Moves the entity below another one (null: to the root), keeping its place in the world or, without
		/// <paramref name="keepWorldTransform"/>, its place relative to the parent.
		/// </summary>
		public void SetParent(Entity? parent, bool keepWorldTransform = true) => Invoke("SetParent", parent, keepWorldTransform);

		/// <summary>The first child with the name, or null; a path ("Model/Armature") names a child of a child.</summary>
		public Entity? FindChild(string path) => EngineFunctions.ReadEntity(Invoke("FindChild", path));

		/// <summary>The nearest descendant with the name, or null.</summary>
		public Entity? FindDescendant(string name) => EngineFunctions.ReadEntity(Invoke("FindDescendant", name));

		/// <summary>The component of the entity or of its first descendant that has it, or null; inactive descendants count when asked for.</summary>
		public ComponentProxy? GetComponentInChildren(string component, bool includeInactive = false) =>
			EngineFunctions.ReadEntity(Invoke("FindComponentInChildren", component, includeInactive)) is Entity owner ? new ComponentProxy(owner, component) : null;

		/// <summary>The component of the entity or of its nearest ancestor that has it, or null.</summary>
		public ComponentProxy? GetComponentInParent(string component) =>
			EngineFunctions.ReadEntity(Invoke("FindComponentInParent", component)) is Entity owner ? new ComponentProxy(owner, component) : null;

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

		private static Vector3 ReadVector(JsonElement value) => new(value[0].GetSingle(), value[1].GetSingle(), value[2].GetSingle());

		private JsonElement Invoke(string function, params object?[] arguments)
		{
			var all = new object?[arguments.Length + 1];
			all[0] = this;
			arguments.CopyTo(all, 1);
			return EngineFunctions.Invoke($"Entity.{function}", all);
		}

		/// <inheritdoc/>
		public override string ToString() => $"Entity({ID})";
	}
}
