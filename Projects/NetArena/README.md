# Net Arena

A small multiplayer game that shows Melaphyre's networking: players join a server, each gets a capsule
in a walled arena, and they race for the coin the server places. Your own player is blue, everyone
else is orange; the scores are in the top right corner. A dedicated server, a player's host and the
clients all run the same project.

## Play

On one machine (the project's **Network ▸ Bind Address** is 127.0.0.1, the default, so nothing leaves it):

```sh
B=build/windows-msvc/bin/Debug
$B/Melaphyre-Runtime --project Projects/NetArena/NetArena.mproj --host                     # a player hosts
$B/Melaphyre-Runtime --project Projects/NetArena/NetArena.mproj --connect 127.0.0.1         # a second player joins
```

Or start both windows without options and press **H** in one (host) and **J** in the other (join).
A dedicated server has no window and no player of its own:

```sh
$B/Melaphyre-Runtime --project Projects/NetArena/NetArena.mproj --no-graphics --server
```

| Action | Keys |
|--------|------|
| Move | WASD or the arrow keys (or a gamepad's left stick) |
| Host a game (offline) | H |
| Join 127.0.0.1 (offline) | J |

To play across a network, set **Project Settings ▸ Network ▸ Bind Address** to 0.0.0.0 (every network of
the server's machine; the operating system may ask to allow it through the firewall), open UDP port 7777,
and join with `--connect <server address>`. There is no encryption or login: play with people you trust.

## How it is built

- `Assets/Scripts/Game.lua` (on the "Game" entity) runs on every side. On the server it spawns
  `Assets/Prefabs/Player.prefab` for each client in `OnPeerConnected`, owned by that client
  (`Network.Spawn(prefab, position, nil, peer)`); the prefab's `NetworkIdentity.DestroyWithOwner`
  removes the player when its client leaves. The server spawns one `Coin.prefab` at a time, gives the
  point to the first player within reach, destroys the coin (which despawns it everywhere) and sends the
  scores to every client with `Network.Broadcast("Scores", ...)`.
- `Assets/Scripts/Player.lua`: the owner sends its input to the server (`NetworkIdentity:SendToServer`,
  unreliable, when it changes and every few fixed steps while held). The server reads it in the player's
  `OnNetworkEntityMessage`, which only the owner's messages reach (a scene-wide `Network.Send` from another
  client arrives as `OnNetworkMessage` and moves nobody), checks the values, moves the player, and the
  `NetworkTransform` shows the move on the clients, interpolated about 0.1 s behind.
  Clients never move players themselves: the server decides.
- `Assets/Scripts/Coin.lua`: the coin has a `NetworkIdentity` but no `NetworkTransform`: the spawn
  message places it and every side spins it on its own.
- The scene, the prefabs, the materials, the HUD (a canvas with three texts) and the settings were made
  with the editor's commands (`entity.create`, `prefab.create`, `material.create`, `ui.create`,
  `lua.attach`, `project.setSettings`, `scene.save`); the game was play-tested in the editor with
  `network.start` and `network.launchClient` (a headless client process that joins Play mode).

## Test

`Assets/Scenes/SelfTest.scene` is `Main.scene` with `Assets/Scripts/Tests/SelfTest.lua`. Two game
players run it at once, a dedicated server and a client, on a free port:

```sh
$B/Melaphyre-Runtime --project Projects/NetArena/NetArena.mproj --scene Assets/Scenes/SelfTest.scene --test --no-graphics --frame-rate 60 --server --port 7790
$B/Melaphyre-Runtime --project Projects/NetArena/NetArena.mproj --scene Assets/Scenes/SelfTest.scene --test --no-graphics --frame-rate 60 --connect 127.0.0.1:7790 --quit-on-disconnect
```

The client checks its own player, steers it to two coins and waits for the server's scores, then
reports its failures to the server. The server checks the join and the scores from its side and quits
with every failure as its exit code; its shutdown ends the client's run. `python Scripts/test.py` runs
the pair in its "Sample games" suite (Melaphyre-Tests' `SampleGames` suite, which reserves the port).
