---
name: networking
description: Work on Melaphyre's multiplayer networking (ENet) - the transport, wire protocol and Value codec, NetworkSession (handshake, peers, limits), NetworkSystem replication (spawns, scene-placed entities, ownership, snapshots, interpolation), the NetworkIdentity/NetworkTransform components, the Lua Network API and C# Network class, the network.* editor commands and the runtime's --server/--host/--connect - and write deterministic network tests (memory transport, loopback UDP, two scenes, two processes). Use when making a game multiplayer or changing anything under Melaphyre/src/Melaphyre/Networking or Platform/ENet.
---

# Networking

Contract: `Docs/Architecture.md` §4.19. Design, wire format, limits and choices:
`Docs/Design/Networking.md` (read §5 before touching a message, §7 before touching anything a peer
sends). Lua: `Docs/ScriptingAPI.md` "Multiplayer"; C#: the `csharp-plugins` skill and the design's §8.2.

## Where things are

| File | What |
|------|------|
| `Networking/NetworkTransport.h` | The transport interface (connections, channels, events); `CreateUdpTransport()` |
| `Platform/ENet/ENetTransport.cpp` | The only file that includes ENet (`Melaphyre/vendor/enet`, trimming notes in vendor/README.md) |
| `Networking/NetworkCodec.*` | `NetworkWriter`/`NetworkReader` (varints, finite floats, UTF-8), Value codec with limits |
| `Networking/NetworkProtocol.*` | Message types, disconnect reasons, `Encode*`/`Decode*`, snapshot packets ≤ 1,100 bytes |
| `Networking/NetworkSession.*` | Roles, handshake, peer table, rate limits, handshake deadlines, host-local delivery; no scene |
| `Networking/NetworkSystem.*` | `ISceneSystem` (order −90): ticks, spawns/binds, ownership, snapshots, interpolation, events |
| `Networking/NetworkInterpolation.*` | `TransformBuffer` (32 samples) and `NetworkClock` |
| `Networking/NetworkComponents.h`, `NetworkComponentRegistration.cpp` | `NetworkIdentity` (+ methods), `NetworkTransform` |
| `Scripting/Lua/Bindings/NetworkBindings.cpp`, `Scripting/ScriptNetworkBridge.*` | `Network.*`, the three callbacks |
| `Plugins/PluginNetworkBridge.*`, `Melaphyre-ScriptCore/Source/Network.cs` | C# `Network`, `Plugin.OnPeer*`/`OnNetworkMessage` |
| `Melaphyre-Editor/src/Commands/Builtin/NetworkCommands.cpp` | `network.status/start/connect/disconnect/launchClient` |
| `Melaphyre-Runtime/src/RuntimeApp.cpp`, `RuntimeLayer.cpp` | `--server`, `--host`, `--connect`, `--port`, `--quit-on-disconnect` |

## Rules

- **The server decides.** Only the server spawns (`Network.Spawn`), destroys (= despawn), moves
  replicated transforms and changes owners. Clients send inputs and requests as messages; a server
  checks every value it receives (`type(data) == "table"`, numbers clamped) even from an entity's owner.
- **Everything a peer sends is untrusted.** Decoders never trust a length, count or tag; a malformed
  message disconnects that peer with `MalformedData` and a warning naming it, and changes nothing else.
  A client validates what a server sends the same way. A new message type needs: encode/decode in
  `NetworkProtocol`, a round-trip test, a truncation-at-every-byte test, and the channel check in
  `IsExpectedChannel`.
- **Limits are real time.** `NetworkSystem` passes `Platform::GetTime()` to `NetworkSession::Update`:
  handshake deadlines and messages-per-second hold while the editor steps frames back to back. Ticks,
  snapshots and interpolation run on the scene's unscaled game time.
- **Sessions belong to their scene**: `Scene.Load`, leaving Play mode or the scene's runtime stop ends
  them (`NetworkSystem::OnRuntimeStop`, a bounded wait so the reason arrives).
- **Bind 127.0.0.1** in tests, samples and local sessions (the default `Network.BindAddress`): `0.0.0.0`
  accepts other machines and raises a Windows Firewall prompt. Clients of a `127.x.x.x` server bind
  127.0.0.1 themselves (`GetLocalAddress` tests it).

## Recipes

**Make a game multiplayer** (Lua): a prefab whose root has `NetworkIdentity` (+ `NetworkTransform` to
replicate its transform); the server spawns one per client in `OnPeerConnected(peer)`,
`Network.Spawn(prefab, position, nil, peer)`; the owner sends input
(`identity:SendToServer("Move", {x = .., y = ..}, false)`, at most once per fixed step); the server
receives it in the entity's `OnNetworkEntityMessage` (only the owner's reach it; scene-wide messages
arrive as `OnNetworkMessage`, from any peer) and moves it. Complete example: `Projects/NetArena` (README explains each piece).

**Run it**: `Melaphyre-Runtime --project P --no-graphics --server` and `--connect 127.0.0.1` (or
`--host`); in the editor: `play.start`, `network.start {"mode": "server", "port": 0, "address":
"127.0.0.1"}`, `network.launchClient {}`, `play.wait {"until": "#Network.GetPeers() == 1", ...}`
(the `editor-control` skill).

**Add a NetworkIdentity method**: an `Invoke...` in `NetworkComponentRegistration.cpp` (use
`PrepareCall`), the behaviour in `NetworkSystem`, a test through `FindMethod(...)->Invoke`, the Lua
test in `Melaphyre-Tests/Lua/Networking/`, the FeatureTest `Networking` suite, and regenerate the Lua
docs (the `lua-api` skill).

## Testing

| Level | Where | How |
|-------|-------|-----|
| Codec, protocol | `Networking/NetworkCodecTests.cpp` | Bytes in, bytes out; every malformed form |
| Session | `NetworkSessionTests.cpp` | `MemoryNetwork`/`MemoryTransport` (deterministic, inject any bytes), explicit `now` |
| UDP | `NetworkSessionTests.cpp` | ENet on 127.0.0.1, port 0, `RunUntil(done, step, maxSteps)` with 1 ms polls |
| Replication | `NetworkReplicationTests.cpp` | Two running scenes (`Pair`), `SetPollWait(1)`, `SetSessionClock` for deadlines |
| Lua, C# | `Lua/Networking/*.test.lua`, FeatureTest `Networking`, `DotNet` plugin tests | |
| Editor | `Editor/NetworkCommandTests.cpp` | `EditorFixture`, `network.launchClient` joins for real |
| Processes | `Runtime/RuntimeTests.cpp`, `Runtime/SampleGameTests.cpp` (suite `SampleGames`) | `ReserveLoopbackPort()`, two `Process::Run` threads |

- Nothing sleeps: waits are bounded frame loops (`RunUntil`, `StepUntil`) in which each poll may wait
  up to 1 ms for a datagram. Deadlines only bound failures.
- Two processes need the same asset IDs: run the project once first (it writes the `.meta` files), and
  both need `--frame-rate 60` (test runs are uncapped, and game-time timeouts would expire while the
  other process starts).
- A server on port 0 cannot tell another process its port: reserve one with `ReserveLoopbackPort()`.
- `Network.TickRate`-driven code needs frames: after a call, step until the effect arrives instead of
  asserting the next frame.
- Logged warnings are part of the contract (`LogCapture`): every refused peer names its address and
  the reason.
