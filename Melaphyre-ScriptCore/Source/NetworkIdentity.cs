using System;

namespace Melaphyre
{
	/// <summary>
	/// Typed access to an entity's NetworkIdentity component (Docs/Design/Networking.md §6.1): its network ID
	/// and owner, and the entity messages and ownership the engine registers for it. Every call goes through
	/// <see cref="ComponentProxy.Invoke(string, object?[])"/>; failures (the wrong role, an entity this side
	/// does not own, a scene that is not playing) throw <see cref="InvalidOperationException"/>.
	/// </summary>
	public sealed class NetworkIdentity
	{
		/// <summary>Wraps a NetworkIdentity component proxy.</summary>
		/// <exception cref="ArgumentException">The proxy is not a NetworkIdentity.</exception>
		public NetworkIdentity(ComponentProxy component)
		{
			ArgumentNullException.ThrowIfNull(component);
			if (component.Name != "NetworkIdentity")
				throw new ArgumentException($"NetworkIdentity: the component is a {component.Name}, not a NetworkIdentity", nameof(component));
			Component = component;
		}

		/// <summary>The NetworkIdentity of an entity, or null when it has none.</summary>
		public static NetworkIdentity? Of(Entity entity) => entity.GetComponent("NetworkIdentity") is ComponentProxy proxy ? new NetworkIdentity(proxy) : null;

		/// <summary>The underlying component proxy.</summary>
		public ComponentProxy Component { get; }

		/// <summary>The entity's network ID while a session runs (the same on every peer); 0 when it is not networked.</summary>
		public uint NetworkId => Component.Get<uint>("NetworkId");

		/// <summary>The peer that owns the entity (0: the server).</summary>
		public uint Owner => Component.Get<uint>("Owner");

		/// <summary>Whether this side owns the entity.</summary>
		public bool IsOwner => Component.Invoke<bool>("IsOwner");

		/// <summary>Clients: sends a message to this entity's handlers on the server (owners only).</summary>
		public void SendToServer(string name, object? data = null, bool reliable = true) => Component.Invoke("SendToServer", name, data, reliable);

		/// <summary>Servers: sends a message to this entity's handlers on every client.</summary>
		public void SendToClients(string name, object? data = null, bool reliable = true) => Component.Invoke("SendToClients", name, data, reliable);

		/// <summary>Servers: sends a message to this entity's handlers on its owner.</summary>
		public void SendToOwner(string name, object? data = null, bool reliable = true) => Component.Invoke("SendToOwner", name, data, reliable);

		/// <summary>Servers: gives the entity to a peer (0: the server).</summary>
		public void SetOwner(uint peer) => Component.Invoke("SetOwner", peer);
	}
}
