# Networking — design

Implementation-ready design for Architecture §4.19: multiplayer games with a dedicated or listen
server. Decisions are recorded with their reasons; items under §12 are the limits of this version
(also in `Docs/Roadmap.md` *Known gaps*).

## 1. Goals and non-goals

Goals:

- **Client-server, server-authoritative.** The server owns the game state: it spawns and destroys the
  networked entities, moves them and sends their state to the clients. Clients send messages (inputs,
  requests) and show what the server says.
- **Dedicated servers** (a headless `Melaphyre-Runtime --no-graphics`, Architecture §4.16) and
  **listen servers** (a player hosts: server and local client in one process, "host" mode).
- **One API from every language**: Lua (`Network` namespace, behaviour callbacks), C# plugins
  (`Melaphyre.Network`, `Plugin` callbacks), the editor's `network.*` commands for AI agents.
- **Untrusted input never crashes or corrupts a peer**: every byte a remote peer sends is validated;
  malformed data disconnects that peer with a logged reason.
- **Testable without a GPU and without timing assumptions**: loopback tests on `127.0.0.1`, tests that
  poll with bounded frame counts, an in-memory transport for the protocol tests.

Non-goals (with the reason):

- Peer-to-peer, NAT punch-through, relays, matchmaking and lobbies: they need infrastructure the engine
  does not have; a dedicated server or a host with a reachable port covers the first games.
- Encryption and authentication: traffic is plain UDP. Games must not send secrets; a later version can
  add DTLS-like encryption at the transport (§12).
- Lag compensation, rollback and full client-side prediction: game-specific and large; the replication
  model (§6) leaves room for them.
- Delta compression against acknowledged snapshots, interest management (per-client relevancy) and
  bandwidth shaping: snapshots carry changed state with redundancy instead (§6.4), which suits small
  games (tens of networked entities).
- Networked scene changes and sessions that outlive a scene: a session belongs to its scene (§3.4).
- IPv6: ENet 1.3 is IPv4-only.

## 2. Transport: ENet

**Choice: vendor ENet 1.3.18** (MIT, about 6,000 lines of C, Windows/Linux/macOS) rather than writing
reliability on the engine's socket layer.

- The socket layer (`Platform/*/…Socket.cpp`) offers loopback **TCP** streams for the editor's JSON-RPC
  server; it has no UDP. Writing UDP sockets plus sequencing, acknowledgements, retransmission with RTT
  estimation, fragmentation, flow control, connection handshake, timeouts and ping would be a large,
  risky subsystem whose bugs only show under packet loss.
- ENet provides exactly that: connection handshake with 32-bit connect data, up to 255 channels, reliable
  ordered and unreliable sequenced packets per channel, fragmentation, RTT and packet-loss statistics,
  graceful disconnects with 32-bit reason data, timeouts. It has been used by games for two decades.
- Reviewed for this vendoring (§9.1): every incoming command checks its length against the datagram,
  fragment offsets and totals are bounded by `maximumPacketSize`, and a peer's undelivered data is
  bounded by `maximumWaitingData`, so remote peers cannot make it read out of bounds or allocate
  without limit once those two are set.
- Trimmed: the range coder (`compress.c`, packet compression is not used) and every build script; the
  engine builds its own `enet` target (`Melaphyre/vendor/CMakeLists.txt`) with the feature macros
  upstream's configure probes find on Linux (macOS: `unix.c` defines its own). No local changes.
- Upstream publishes no checksum: the official tarball (`enet.bespin.org`) and the GitHub tag `v1.3.18`
  (commit `2662c0de09e3`) were downloaded separately and their sources compared byte for byte
  (`Melaphyre/vendor/README.md`).

ENet's headers include `<winsock2.h>` on Windows, so ENet is used by one file only,
`Platform/ENet/ENetTransport.cpp`, behind the engine's `NetworkTransport` interface (§3.1): OS headers
stay under `src/Platform/` and the protocol above it is tested with an in-memory transport.

`enet_initialize` (WSAStartup and `timeBeginPeriod(1)` on Windows) runs when the first transport opens
and `enet_deinitialize` when the last one closes: processes that never network (the editor in most
sessions, tools) never pay for it.

## 3. Architecture

```
Scripting ─┐  Network namespace, OnPeerConnected/OnPeerDisconnected/OnNetworkMessage/OnNetworkEntityMessage
Plugins  ──┤  Melaphyre.Network (NativeApi.InvokeNetworkJson, ManagedApi.OnNetworkEvent)
Editor   ──┤  network.* commands, launching client processes
Runtime  ──┘  --server / --host / --connect / --port / --quit-on-disconnect
             │
NetworkSystem (ISceneSystem, one per running scene)        Networking module
  replication: spawn/bind/despawn/owner, snapshots, interpolation, events to handlers
NetworkSession (no scene): roles, handshake, peers, limits, rate limits, statistics
NetworkProtocol + NetworkCodec: message and Value encoding with limits
NetworkTransport (interface) ── ENetTransport (Platform/ENet) │ MemoryTransport (tests)
```

Module dependencies: Networking → Core, Reflection, Scene, Asset, Project. Scripting, Plugins, the editor
and the runtime depend on Networking; Networking depends on none of them (events leave through
`INetworkEventHandler`, like physics contacts and UI events).

### 3.1 `NetworkTransport`

A message-oriented connection layer: `Listen(address, port, maxConnections, limits)`,
`Connect(address, port, connectData)`, `Send(connection, channel, bytes, reliable)`,
`Disconnect(connection, reason, mode: Now|AfterQueued)`, `Poll(event)`, `Flush()`, `GetPort()`,
`GetStatistics(connection)`, `GetAddress(connection)`, `GetLocalAddress()`, `KeepAlive()` (acknowledge
and answer pings, events wait for the next `Poll`; ENet: `enet_host_service` without an event). Events: `Connected(connection, connectData)`, `Disconnected(connection,
reasonData)`, `Received(connection, channel, bytes)`. Connections are opaque 32-bit handles; the transport
never interprets payloads. `CreateUdpTransport()` returns the ENet implementation;
`Melaphyre-Tests` has `MemoryTransport` pairs (deterministic, can inject any bytes).

ENet configuration: channel 0 reliable ordered, 1 and 2 unreliable sequenced; `maximumPacketSize` =
`MaxMessageSize` + 1 KiB (headers), `maximumWaitingData` = 4 × that (at least 256 KiB); peer timeouts
from `Network.Timeout`; `peerCount` = `MaxClients` + 4 spare slots so a full server can still answer
"server full" instead of staying silent. Servers bind the project's `BindAddress`: by default `127.0.0.1`,
this machine only, which never raises a firewall prompt; `0.0.0.0` accepts other machines. Clients bind an
ephemeral port,
on `127.0.0.1` when the server is on this machine (`127.x.x.x`).

### 3.2 `NetworkSession`

Owns a transport and the peer table; knows nothing about scenes. `StartServer`, `StartHost` (server plus
a local client that never touches the transport), `Connect`, `Stop`, `Kick`, `Send`, `Broadcast`, and
`Update(now)` which drains the transport (at most 4,096 events per call, so a flood cannot stall a frame)
and returns `NetworkSessionEvent`s: `PeerConnected`, `PeerDisconnected(reason)`, `Message`, and on
clients `Welcome`, `Spawn`, `Bind`, `Despawn`, `Owner`, `Snapshot`, `Ready`. Time is passed in (`now`,
seconds), so handshake timeouts and rate limits are deterministic in tests; `NetworkSystem` passes real
time (`Platform::GetTime`), because those limits are about other processes, which run in real time even
when the editor steps frames back to back (`play.wait`). Ticks, snapshots and interpolation run on the
scene's unscaled game time.

Peer IDs: the server numbers clients from 1 upwards and never reuses a number within a session; 0 is the
server (and the host's own local client). A client learns its ID from `Welcome`.

### 3.3 `NetworkSystem`

One per running scene (Order −90: after the UI and the scripts' frame start, before plugins), dormant
until a script, command or command-line option starts a role. Per frame:

1. `OnBeginFrame`: advance the tick accumulator by the frame's **unscaled** time (`Network.TickRate`,
   at most 4 ticks per frame, the rest dropped); when at least one tick is due, `Update` the session and
   apply its events: spawn/bind/despawn/owner changes, snapshot samples, then deliver connection events
   and messages to the event handlers (scripts, plugins) in arrival order. Clients then interpolate every
   `NetworkTransform` (every frame, ticks or not).
2. `OnPostUpdate` (after scripts, physics, animation and the final transform update): on a frame with a
   tick, a server whose send accumulator (`Network.SendRate`) is due builds one snapshot; queued packets
   are flushed.

Unscaled time keeps a session alive while the game's time scale is 0. A paused editor Play session runs
no frames; the editor calls `NetworkSystem::KeepAlive()` each editor frame instead (a paused headless
editor wakes every 50 ms while a session runs), which lets the transport acknowledge and answer pings
without delivering anything: what peers send waits for the next frame (bounded by ENet's waiting-data
limit), and nobody times out while an agent inspects a paused game.

### 3.4 Sessions and scenes

A session belongs to the scene whose system started it and ends when that scene stops (graceful
disconnect, reason `ServerShutdown`): in the editor when Play stops, in the runtime at `Scene.Load` or
quit. The runtime applies its command-line role to every scene it starts. Carrying a session across
`Scene.Load` (networked scene management) is future work (§12).

## 4. Roles and handshake

| Role | `isServer` | `isClient` | `localPeer` |
|------|-----------|-----------|-------------|
| Offline | false | false | −1 |
| Server (dedicated) | true | false | 0 |
| Host (listen server) | true | true | 0 |
| Client | false | true | assigned (≥ 1) once connected |

1. The client connects with ENet connect data = `ProtocolVersion` (1). The server refuses another value
   (`ProtocolMismatch`). The connection is *pending* for at most 5 s (`HandshakeTimeout`).
2. The client sends `Hello { protocol, game name, game version }` (the project's `Name` and `Version`).
   The server refuses another game or version (`GameMismatch`) and refuses when `MaxClients` clients are
   connected (`ServerFull`).
3. The server assigns the peer ID and sends `Welcome { peer, tickRate, sendRate, tick }`, one `Bind` per
   scene-placed networked entity, one `Spawn` per spawned entity, then `Ready`. Only then do the server's
   scripts get `OnPeerConnected(peer)`.
4. The client, on `Ready`, destroys its scene-placed networked entities the server did not bind (the
   server destroyed them before this client joined) and its scripts get `OnPeerConnected(0)`.

A pending peer may only send `Hello`; anything else, a second `Hello`, or a server-only message from a
client disconnects it (`MalformedData`). A host's local client "connects" at the first tick after
`StartHost`: the host's scripts get `OnPeerConnected(0)` like every other client's.

Disconnect reasons travel in ENet's 32-bit disconnect data; scripts see names:

| Code | Name | When |
|------|------|------|
| 1 | `Disconnected` | `Network.Disconnect()` by the other side |
| 2 | `ServerShutdown` | the server stopped (or its scene did) |
| 3 | `Kicked` | `Network.Kick` |
| 4 | `ProtocolMismatch` | another engine protocol version |
| 5 | `GameMismatch` | another game, or another `Project.Version` |
| 6 | `ServerFull` | `MaxClients` reached |
| 7 | `MalformedData` | bytes that do not decode, or a message the sender may not send |
| 8 | `RateLimited` | more messages than `MaxMessagesPerSecond` |
| 9 | `HandshakeTimeout` | no valid `Hello` within 5 s |
| — | `Timeout` | local: the peer stopped answering (no code received) |
| — | `ConnectFailed` | local: the connection attempt never completed |

Unknown codes read as `Disconnected` (a peer's data is never trusted to name anything else).

## 5. Wire format

Every ENet packet holds exactly one message: a `u8` type and its body. Integers are unsigned LEB128
varints (at most 10 bytes; longer or overflowing encodings are malformed), signed ones zigzag-encoded;
floats are IEEE-754 little-endian and must be finite; strings are a varint byte length plus UTF-8 that
must be valid. A message that ends early, or has bytes left over, is malformed.

| Type | Message | Direction, channel | Body |
|------|---------|-------------------|------|
| 1 | Hello | C→S, 0 | protocol, game name (≤ 128 bytes), game version (≤ 64) |
| 2 | Welcome | S→C, 0 | peer, tick rate, send rate, tick |
| 3 | Spawn | S→C, 0 | network ID, prefab handle (u64), owner, transform |
| 4 | Bind | S→C, 0 | network ID, scene entity ID (u64), owner, transform |
| 5 | Despawn | S→C, 0 | network ID |
| 6 | Owner | S→C, 0 | network ID, owner |
| 7 | Snapshot | S→C, 1 | tick, count, entries |
| 8 | Message | both, 0 or 2 | flags, [target network ID], name, Value |
| 9 | Ready | S→C, 0 | — |

- Channel 0 (reliable, ordered) carries everything whose order matters: a `Spawn` always arrives before
  messages that mention the entity. Snapshots use channel 1 and unreliable messages channel 2, both
  unreliable *sequenced* (a late packet is dropped rather than delivered out of order), apart so inputs
  never make snapshots look old.
- **Transform** (Spawn, Bind, snapshot entries): a `u8` mask (position, rotation, scale, active state
  present, active value) and the present fields: position and scale as 3 × f32 (local transform), rotation
  as 4 × i16 (unit quaternion × 32767, renormalized on receipt; under 0.01° error).
- **Snapshots** are split into packets of at most 1,100 bytes (one MTU), each a valid snapshot of the
  same tick, so a lost datagram loses only its entities. Unreliable packets larger than a datagram (user
  messages) travel as unreliable fragments (`ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT`): ENet drops the whole
  packet when one fragment is lost; without the flag ENet 1.3 would send them as reliable fragments,
  retransmitted and holding up the channel.
- **Message** flags: bit 0 = entity-targeted (a network ID follows). The name is 1–64 bytes without
  control characters.
- **Values** (the reflection `Value`, §5.1) are a `u8` type tag and its data.

### 5.1 Value encoding

| Tag | Type | Data |
|-----|------|------|
| 0 | None | — |
| 1 | Bool | u8 0 or 1 (other values are malformed) |
| 2 | Int | zigzag varint |
| 3 | Float | f64 |
| 4 | String | varint length + UTF-8 |
| 5–8 | Vec2, Vec3, Vec4, Quat | 2, 3, 4, 4 × f32 |
| 9, 10 | Color3, Color4 | 3, 4 × f32 |
| 11 | Enum | zigzag varint |
| 12 | Entity | varint network ID (0 = none) |
| 13 | Asset | u64 handle + u8 asset type |
| 14 | Array | varint count + Values |
| 15 | Map | varint count + (string key + Value) pairs; keys unique |

Entities travel as network IDs: the sender maps its entity to the ID (an entity without a
`NetworkIdentity` is an error at the call, so nothing silently becomes nil), the receiver maps the ID
back to its own copy (unknown IDs become a missing entity, `nil` in Lua). Assets travel as handles: both
sides run the same project, and an asset is a reference into the receiver's own assets, never data.

Limits (decoding and encoding): depth 16, 4,096 Values per message, strings up to `MaxMessageSize`.

## 6. Replication

### 6.1 Components

| Component | Fields (defaults) | Notes |
|-----------|-------------------|-------|
| `NetworkIdentity` | `NetworkId`, `Owner` (read-only, set while a session runs; 0 = not networked, the server), `DestroyWithOwner: true`, `ReplicateActive: true` | Methods `IsOwner()`, `SendToServer(Name, Data, Reliable)`, `SendToClients(...)`, `SendToOwner(...)`, `SetOwner(Peer)` |
| `NetworkTransform` | `SyncPosition: true`, `SyncRotation: true`, `SyncScale: false`, `Interpolate: true` | Needs a `NetworkIdentity` on the same entity; replicates the local transform |

Both live in the Networking module (`NetworkComponents.h`), registered through reflection: scene files,
prefabs, the Inspector, Lua, C# and remote control come for free (Architecture §4.4).

### 6.2 Spawning

- `Network.Spawn(prefab, position?, rotation?, owner?)` (server or host): instantiates the prefab, whose
  root must have a `NetworkIdentity`, assigns the next network ID and the owner, and sends `Spawn` (prefab
  handle and transform) to every connected client; clients that join later get it in their join
  sequence. Clients instantiate the same prefab from their own project (an asset of type Prefab, checked)
  and make a dynamic `Rigidbody` kinematic, so their physics never fights the snapshots.
- Destroying a networked entity on the server despawns it everywhere (`OnEntityDestroyed` → `Despawn`).
  `Scene.Instantiate` alone does not replicate: `Network.Spawn` is the one place that decides what clients
  see and who owns it.
- **Scene-placed** networked entities (a `NetworkIdentity` in the scene file) exist on every side
  already: when a server starts, each gets a network ID (hierarchy order) and joining clients get
  `Bind { ID, entity UUID }`, matched by the UUID both sides loaded from the same scene file.
- When a client disconnects, the server destroys the entities it owned that have `DestroyWithOwner`, and
  gives the others back to the server (owner 0, `Owner` sent).

### 6.3 Ownership and messages

Ownership decides who may speak for an entity: `identity:SendToServer(...)` is accepted only from the
owner. The server checks it again: a message from another peer is dropped with a warning (and counted
in the peer's statistics) rather than disconnecting, because ownership may have changed while it
travelled. Messages for unknown network IDs are dropped silently (the entity may have just been destroyed).

Scene messages (`Network.Send`, `Network.Broadcast`) reach every behaviour that implements
`OnNetworkMessage(peer, name, data)`; any peer may send one, so a script checks `peer`. Entity messages
reach only the behaviours of that entity, as `OnNetworkEntityMessage(peer, name, data)`: a separate
callback, so a client's scene-wide message never reaches code written for owner-checked entity messages
(C# plugins get one callback with the target entity, null for scene messages). On a host
the local client receives what the server sends to every client or to peer 0, at the next tick, so the
same client code serves hosts and remote players.

### 6.4 Snapshots

Every `SendRate` tick the server samples each networked entity with a `NetworkTransform` (or with
`ReplicateActive`), in network-ID order. An entity goes into a snapshot when its state changed in one of
the last three snapshots (redundancy against loss) and otherwise once per second (staggered by ID), so a
client converges after a lost packet without acknowledgements or per-client state. One snapshot is built
per send tick and sent to every client.

### 6.5 Interpolation

Clients keep up to 32 samples per entity (server time = tick ÷ tick rate) and show the state at
`server time − InterpolationDelay` (default 0.1 s: three snapshots at 30 Hz), interpolating position and
scale linearly and rotation spherically, holding the newest sample when they run out (no extrapolation).
The client's estimate of the server time follows the snapshots with a small correction per snapshot and
jumps when it is more than 0.25 s off. `Interpolate = false` shows the newest sample. The owner's entity
is interpolated too (no prediction; §12).

## 7. Security

- **Untrusted input**: everything a client sends; a client also validates what a server sends (a hostile
  server must not crash it). Decoding never trusts a length, count or tag; every failure names the peer
  and the reason in a warning, disconnects the peer with `MalformedData` and changes nothing else.
- **Memory bounds**: ENet's `maximumPacketSize` and `maximumWaitingData` per peer, `MaxClients` (+4
  pending slots), the Value limits, 32 samples per interpolated entity.
- **CPU bounds**: `MaxMessagesPerSecond` per client (a token bucket with one second of burst, in real
  time; exceeded → `RateLimited`), at most 4,096 transport events per tick, at most 4 ticks per frame.
  After a stall (a paused editor, a slow frame) the burst covers the time since the previous update, so a
  steady stream that piled up is no flood; over any longer span the rate holds.
- **Counters that cannot wrap into trouble**: peer IDs, network IDs and transport connection handles skip
  0 and the IDs in use when they wrap (`AllocateNetworkId`): a client never becomes peer 0 (the server,
  exempt from ownership checks and kicks) and a spawn never reuses a live ID. Ticks are 64-bit.
- **Bounded transforms**: clients refuse positions and scales beyond ±10¹² (`NetworkMaxCoordinate`, the
  physics APIs' bound) as malformed; servers leave non-finite values out of what they send (with one
  warning per entity) and clamp the rest, so one bad transform never disconnects every client.
- **Clean logs**: a Hello's game name and version, like message names, must not hold control characters
  (C0, DEL, C1): no forged log lines or terminal escapes from a refused client.
- **Consistent callbacks**: a client dropped in the same batch that accepted its Hello (a valid Hello
  followed by garbage) is never announced, so `OnPeerConnected` never runs for a peer that is gone, and its
  `OnPeerDisconnected` is not reported either. Sending to, spawning for or kicking a peer that left earlier
  in the same frame's events is dropped instead of raising, so a handler answering a message from a client
  that disconnected right after it is never faulted.
- **Scripts in the middle**: instantiating (spawns), activating (snapshots, bindings) and event handlers
  run scripts, which may end or replace the session or remove a `NetworkIdentity`; the system checks a
  session generation and the components afterwards and stops or destroys the half-made entity.
- **Never code over the wire**: messages carry data Values; spawns name prefab assets of the receiver's own
  project. Lua sources, bytecode and C# assemblies are never sent.
- **Ownership** is enforced on the server (§6.3); only the server spawns, destroys, moves and changes owners.
- **Not provided**: confidentiality and integrity (no encryption), authentication, protection against
  floods of spoofed connection attempts (ENet keeps a slot for each until it times out). Servers on the
  internet need these from the platform until a later version adds them.

## 8. API

### 8.1 Lua

`Network` namespace:

| Member | Kind | Notes |
|--------|------|-------|
| `StartServer(port?, maxClients?, address?): integer` | function | defaults from the project; returns the bound port (0 asks for an ephemeral one) |
| `StartHost(port?, maxClients?, address?): integer` | function | server plus local client |
| `Connect(address, port?)` | function | asynchronous: `OnPeerConnected(0)` or `OnPeerDisconnected(0, reason)` follows |
| `Disconnect()` | function | stops any role; peers get `ServerShutdown` or `Disconnected` |
| `Kick(peer)` | function | server only |
| `Send(peer, name, data?, reliable?)` | function | server → client, client → server (`peer` 0); reliable by default |
| `Broadcast(name, data?, reliable?)` | function | server → every client (the host's local client too) |
| `Spawn(prefab, position?, rotation?, owner?): Entity` | function | server only (§6.2) |
| `GetPeers(): integer[]` | function | server: the clients (0 first on a host); client: `{0}` once connected |
| `GetStats(peer): NetworkStats\|nil` | function | `rtt` (ms), `loss` (0–1), bytes and messages each way, `rejected` |
| `state`, `isServer`, `isClient`, `isHost`, `isConnected`, `localPeer`, `port`, `tick` | read-only properties | |

Behaviour callbacks: `OnPeerConnected(peer)`, `OnPeerDisconnected(peer, reason)`,
`OnNetworkMessage(peer, name, data)` (scene-wide) and `OnNetworkEntityMessage(peer, name, data)` (the
entity's own, §6.3); `NetworkIdentity` methods through reflection (§6.1). Errors at the
call raise Lua errors (wrong role, unknown peer, a value that cannot be sent, a full limit).

### 8.2 C#

`Melaphyre.Network` mirrors the Lua namespace (`StartServer`, `StartHost`, `Connect`, `Disconnect`,
`Kick`, `Send`, `Broadcast`, `Spawn`, `Peers`, `GetStats`, `State`, `IsServer`, ...); `Plugin` gains
`OnPeerConnected(uint peer)`, `OnPeerDisconnected(uint peer, string reason)` and
`OnNetworkMessage(uint peer, string name, JsonElement data, Entity? target)`; `NetworkIdentity` is a typed
wrapper over its component proxy (like `Animator`). The interop gains one native entry,
`InvokeNetworkJson(function, argumentsJson)`, and one managed entry, `OnNetworkEvent`, with values as
component JSON (`InteropVersion` 2).

### 8.3 Editor and command line

- `network.status` (state, port, tick, local peer, networked entities, peers with statistics, why the
  last session ended; Offline outside Play mode), `network.start {mode: server|host, port, maxClients,
  address}`, `network.connect {address, port}`, `network.disconnect`: Play mode only (the session belongs
  to the play scene). `network.launchClient {address, port, scene, frames}` starts `Melaphyre-Runtime
  --project <project> --no-graphics --no-plugins --quit-on-disconnect --connect <address>:<port>` with
  its log in `Library/Logs/NetworkClient-<editor process>-<n>.log` and returns its process ID, so an
  agent can test a server in Play mode against a real second process. The editor does not track the
  process: it ends when its connection ends (`play.stop` ends the server) or after `frames` frames.
- `Melaphyre-Runtime --server`, `--host`, `--connect ADDRESS[:PORT]`, `--port N` start that role in every
  scene the runtime starts (before the scene's first frame); `--quit-on-disconnect` ends a client's run
  when its connection ends (exit code 0 when the server closed it, 1 otherwise).

### 8.4 Project settings (`Network` section)

| Setting | Default | Range |
|---------|---------|-------|
| `Port` | 7777 | 0–65535 (0 = ephemeral) |
| `BindAddress` | `127.0.0.1` (this machine only; `0.0.0.0`: every network) | an IPv4 address |
| `MaxClients` | 16 | 1–1024 |
| `TickRate` | 60 | 1–240 Hz |
| `SendRate` | 30 | 1–`TickRate` Hz |
| `InterpolationDelay` | 0.1 | 0–1 s |
| `Timeout` | 10 | 1–120 s |
| `MaxMessageSize` | 16384 | 256–262144 bytes |
| `MaxMessagesPerSecond` | 240 | 1–10000 |

The tick rate is independent of the physics `FixedTimestep`; a dedicated server's frame rate
(`Player.HeadlessFrameRate`, GettingStarted "Dedicated servers") should be at least the tick rate, or
ticks fall behind (at most four run per frame).

## 9. Tests

- **Codec and protocol** (`Melaphyre-Tests/src/Networking/`): round trips of every Value type and message;
  malformed input — truncation at every byte, bad tags, overlong varints, non-finite floats, invalid UTF-8,
  duplicate keys, depth and element limits, trailing bytes — is rejected, never asserted.
- **Session over `MemoryTransport`**: handshake, protocol and game mismatches, server full, malformed data,
  rate limits and handshake timeouts disconnect with the right reason and a warning; host-mode local delivery.
- **Loopback** (ENet on `127.0.0.1`, ephemeral ports, server and client in one process): connection,
  reliable and unreliable messages, statistics, disconnect reasons; frames are stepped with bounded counts
  (each poll may wait up to 1 ms for a datagram instead of spinning; nothing sleeps).
- **Replication** (two running scenes in one process): spawn on connect, late joiners, despawn, owner
  disconnect, scene-placed binding, ownership checks, interpolation converging on the server's transform;
  the interpolation buffer and clock as pure unit tests.
- **Scripting and plugins**: `Melaphyre-Tests/Lua/Networking/*.test.lua` (every bound member), FeatureTest
  `Networking` suite (`--api-coverage`), C# plugin tests for `Melaphyre.Network` and the callbacks.
- **Editor**: `network.*` through the `CommandRegistry`.
- **Processes**: a headless server and a headless client (`--no-graphics --test --frame-rate 60`) on a
  reserved loopback port; the `NetArena` sample's self-test the same way ("Sample games").

None needs a GPU; every socket binds `127.0.0.1`.

### 9.1 Reviewing ENet

Read for this design: `protocol.c` (incoming command dispatch, connect, the four send handlers, fragment
reassembly), `peer.c` (incoming command queueing, waiting-data accounting), `host.c` (creation, bind),
`unix.c`/`win32.c` (socket calls). Findings: lengths and fragment bounds are checked against the datagram
and `maximumPacketSize`; waiting data per peer is checked before each allocation (so it can exceed the
limit by one packet); `WSAECONNRESET` (ICMP port unreachable on Windows) reads as "no data"; sockets are
created without `SO_REUSEADDR`, so a second server on a port fails to bind instead of sharing it.

## 10. Implementation map

| Piece | Where |
|-------|-------|
| Transport interface, ENet implementation | `Networking/NetworkTransport.h`, `Platform/ENet/ENetTransport.cpp` |
| Byte writer/reader, Value codec, protocol messages | `Networking/NetworkCodec.*`, `Networking/NetworkProtocol.*` |
| Session | `Networking/NetworkSession.*` |
| Components, methods | `Networking/NetworkComponents.h`, `Networking/NetworkComponentRegistration.cpp` |
| Scene system, interpolation | `Networking/NetworkSystem.*`, `Networking/NetworkInterpolation.*` |
| Settings | `Project/Project.h` (`NetworkSettings`) |
| Lua | `Scripting/Lua/Bindings/NetworkBindings.cpp`, `Scripting/ScriptNetworkBridge.*` |
| C# | `Plugins/NativeApi.cpp`, `Plugins/PluginNetworkBridge.*`, `Melaphyre-ScriptCore/Source/Network.cs` |
| Editor | `Melaphyre-Editor/src/Commands/Builtin/NetworkCommands.cpp` |
| Runtime | `Melaphyre-Runtime/src/RuntimeApp.cpp`, `RuntimeLayer.cpp` |

## 11. Choices considered and rejected

- **Sessions owned by the engine (one per process)** would survive scene changes, but tests need a server
  and a client in one process and the editor needs the session to end with Play; a session per scene does
  both, and carrying it across scenes can come later without changing the API.
- **Client-authoritative transforms** for the owner would feel immediate, but break the server's authority;
  inputs as messages plus (future) prediction keep the server in charge.
- **Full snapshots every send**: simplest, but grows with every idle entity; changed-with-redundancy plus a
  slow refresh costs little more code and converges after loss.
- **Entity UUIDs as network IDs**: free for scene-placed entities, but 9–10 bytes per entity per snapshot;
  compact server-assigned IDs plus `Bind` cost one message per scene entity at join time.

## 12. Limits of this version

No encryption or authentication; IPv4 only; sessions end with their scene (no networked `Scene.Load`); no
client-side prediction, lag compensation or rollback; no interest management or delta compression; host
names resolve synchronously in `Connect` (use IP addresses for no stall); at most 1,024 clients per
server. C# message data is JSON whose entities are ID strings, not translated between peers.
`network.launchClient` runs the project from source without C# plugins; the editor has no network panel
(the `network.*` commands and Project Settings ▸ Network only).
