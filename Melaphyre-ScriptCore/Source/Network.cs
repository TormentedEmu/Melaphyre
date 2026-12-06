using System;
using System.Numerics;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>Statistics of one connection (<see cref="Network.GetStats(uint)"/>).</summary>
	public sealed class NetworkStats
	{
		/// <summary>Smoothed round-trip time in milliseconds (0 for a host's own client).</summary>
		public uint Rtt { get; init; }

		/// <summary>Packet loss of reliable packets, 0 to 1.</summary>
		public float Loss { get; init; }

		/// <summary>Bytes of packets sent to the peer.</summary>
		public ulong BytesSent { get; init; }

		/// <summary>Bytes of packets received from the peer.</summary>
		public ulong BytesReceived { get; init; }

		/// <summary>Packets sent to the peer (every kind).</summary>
		public ulong MessagesSent { get; init; }

		/// <summary>Packets received from the peer.</summary>
		public ulong MessagesReceived { get; init; }

		/// <summary>Messages of the peer the server dropped (for an entity it does not own).</summary>
		public ulong Rejected { get; init; }
	}

	/// <summary>
	/// Multiplayer sessions of the playing scene (Docs/Design/Networking.md §8.2), like Lua's Network
	/// namespace: a server (dedicated, or a host with its own client) and its clients. Plugins hear
	/// <see cref="Plugin.OnPeerConnected(uint)"/>, <see cref="Plugin.OnPeerDisconnected(uint, string)"/> and
	/// <see cref="Plugin.OnNetworkMessage(uint, string, JsonElement, Entity?)"/>. Failures (the wrong role, an
	/// unknown peer, data that cannot be sent, a scene that is not playing) throw
	/// <see cref="InvalidOperationException"/>. Message data travels as JSON: numbers, strings, booleans,
	/// arrays and objects (entities as their ID strings, which are not translated between peers: send
	/// <see cref="NetworkIdentity.NetworkId"/> values instead).
	/// </summary>
	public static class Network
	{
		/// <summary>"Offline", "Connecting", "Client", "Server" or "Host".</summary>
		public static string State => GetState().GetProperty("state").GetString() ?? "Offline";

		/// <summary>Whether this side is a server (or a host).</summary>
		public static bool IsServer => GetState().GetProperty("isServer").GetBoolean();

		/// <summary>Whether this side is a client (or a host, which is also its own client).</summary>
		public static bool IsClient => GetState().GetProperty("isClient").GetBoolean();

		/// <summary>Whether this side is a host: a server with a local client.</summary>
		public static bool IsHost => GetState().GetProperty("isHost").GetBoolean();

		/// <summary>Servers: listening; clients: connected and synchronized with the server.</summary>
		public static bool IsConnected => GetState().GetProperty("isConnected").GetBoolean();

		/// <summary>This side's peer ID: 0 on servers and hosts, the server's number on a connected client, else null.</summary>
		public static uint? LocalPeer
		{
			get
			{
				JsonElement peer = GetState().GetProperty("localPeer");
				return peer.ValueKind == JsonValueKind.Number ? peer.GetUInt32() : null;
			}
		}

		/// <summary>The port a server listens on, or the port a client connects to; 0 offline.</summary>
		public static int Port => GetState().GetProperty("port").GetInt32();

		/// <summary>Network ticks since the session started.</summary>
		public static ulong Tick => GetState().GetProperty("tick").GetUInt64();

		/// <summary>Listens for clients and returns the bound port (null arguments: the project's Network settings; port 0: a free one).</summary>
		public static int StartServer(int? port = null, int? maxClients = null, string? address = null) => Invoke("StartServer", port, maxClients, address).GetInt32();

		/// <summary>Like <see cref="StartServer"/>, with a local client in this game (a listen server).</summary>
		public static int StartHost(int? port = null, int? maxClients = null, string? address = null) => Invoke("StartHost", port, maxClients, address).GetInt32();

		/// <summary>Connects to a server; <see cref="Plugin.OnPeerConnected(uint)"/> (peer 0) or OnPeerDisconnected follows.</summary>
		public static void Connect(string address, int? port = null) => Invoke("Connect", address, port);

		/// <summary>Ends the session at once (no callbacks follow on this side).</summary>
		public static void Disconnect() => Invoke("Disconnect");

		/// <summary>Servers: disconnects a client (reason "Kicked").</summary>
		public static void Kick(uint peer) => Invoke("Kick", peer);

		/// <summary>Sends a message: servers to a client, clients to the server (peer 0). Reliable by default.</summary>
		public static void Send(uint peer, string name, object? data = null, bool reliable = true) => Invoke("Send", peer, name, data, reliable);

		/// <summary>Servers: sends a message to every client (a host's own client too).</summary>
		public static void Broadcast(string name, object? data = null, bool reliable = true) => Invoke("Broadcast", name, data, reliable);

		/// <summary>
		/// Servers: instantiates a prefab (a path such as "Assets/Prefabs/Player.prefab", or an asset ID) whose
		/// root has a NetworkIdentity and spawns it on every client, owned by <paramref name="owner"/> (0: the server).
		/// </summary>
		public static Entity Spawn(string prefab, Vector3? position = null, Quaternion? rotation = null, uint owner = 0)
		{
			string id = Invoke("Spawn", prefab, position, rotation, owner).GetString() ?? "0";
			return new Entity(ulong.Parse(id, System.Globalization.CultureInfo.InvariantCulture));
		}

		/// <summary>Servers: the connected clients' peer IDs (0 first on a host); clients: { 0 } once connected.</summary>
		public static uint[] GetPeers() => Invoke("GetPeers").Deserialize<uint[]>(MelaphyreJson.Current) ?? Array.Empty<uint>();

		/// <summary>Statistics of a connection (clients: peer 0, the server), or null for an unknown peer.</summary>
		public static NetworkStats? GetStats(uint peer)
		{
			JsonElement stats = Invoke("GetStats", peer);
			if (stats.ValueKind != JsonValueKind.Object)
				return null;
			return new NetworkStats
			{
				Rtt = stats.GetProperty("rtt").GetUInt32(),
				Loss = stats.GetProperty("loss").GetSingle(),
				BytesSent = stats.GetProperty("bytesSent").GetUInt64(),
				BytesReceived = stats.GetProperty("bytesReceived").GetUInt64(),
				MessagesSent = stats.GetProperty("messagesSent").GetUInt64(),
				MessagesReceived = stats.GetProperty("messagesReceived").GetUInt64(),
				Rejected = stats.GetProperty("rejected").GetUInt64()
			};
		}

		private static JsonElement GetState() => Invoke("State");

		private static JsonElement Invoke(string function, params object?[] arguments)
		{
			string result = Native.InvokeNetworkJson(function, JsonSerializer.Serialize(arguments, MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}
	}
}
