using System.Numerics;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>The result of a successful raycast.</summary>
	public readonly struct RaycastHit
	{
		/// <summary>Creates a hit (results come from <see cref="Physics.Raycast(Vector3, Vector3, float, out RaycastHit, uint)"/>).</summary>
		public RaycastHit(Entity entity, Vector3 point, Vector3 normal, float distance)
		{
			Entity = entity;
			Point = point;
			Normal = normal;
			Distance = distance;
		}

		/// <summary>The entity whose collider was hit.</summary>
		public Entity Entity { get; }

		/// <summary>The hit point in world space.</summary>
		public Vector3 Point { get; }

		/// <summary>The surface normal at the hit point.</summary>
		public Vector3 Normal { get; }

		/// <summary>Distance from the ray's origin to the hit point.</summary>
		public float Distance { get; }
	}

	/// <summary>Queries of the playing scene's physics world.</summary>
	public static class Physics
	{
		/// <summary>A layer mask that includes every physics layer.</summary>
		public const uint AllLayers = 0xFFFFFFFFu;

		/// <summary>
		/// Casts a ray and reports the closest collider hit within <paramref name="maxDistance"/>. Colliders
		/// added this frame appear after the next fixed step. Throws when the scene does not play with physics.
		/// </summary>
		public static bool Raycast(Vector3 origin, Vector3 direction, float maxDistance, out RaycastHit hit, uint layerMask = AllLayers)
			=> Native.Raycast(origin, direction, maxDistance, layerMask, out hit);

		/// <summary>True when the ray hits a collider within <paramref name="maxDistance"/>.</summary>
		public static bool Raycast(Vector3 origin, Vector3 direction, float maxDistance, uint layerMask = AllLayers)
			=> Native.Raycast(origin, direction, maxDistance, layerMask, out _);
	}
}
