# Prismfall

An original falling-blocks puzzle game made with the Melaphyre engine, built entirely through the
editor's command layer (CLI) by an AI agent.

Glossy, gem-coloured cubes fall into a 10 × 20 well framed in gunmetal and teal/pink neon. Fit the
falling four-square shapes together: every full row flashes white, flattens away, and the rows above
drop. The more rows you clear at once, the more points you score. Every 10 rows the level rises and
the pieces fall faster. The game ends when a new piece has no room to appear.

## How to play

| Action | Keys |
|--------|------|
| Move left / right (hold to slide) | Left / Right arrows, or A / D |
| Rotate clockwise | Up arrow, X or W |
| Rotate counter-clockwise | Z or Q |
| Soft drop (hold) | Down arrow or S |
| Hard drop | Space |
| Pause / resume | P or Escape |
| Restart | R (any time), Enter after game over |

- In the editor: `play.start` (or Play in a windowed editor).
- Exported build (Windows): run `Prismfall.exe` in the export folder
  (`J:/MyGameEngine/build/exports/Prismfall`). Health check: `Prismfall.exe --headless --frames 600`
  (exit code 0). In-game self-test: `Prismfall.exe --test --headless --scene Assets/Scenes/SelfTest.scene`
  (exit code = number of failures).

## Rules

- Well: 10 columns × 20 visible rows (two hidden rows above for spawning and kicks).
- Seven pieces of four squares (I, O, T, S, Z, J, L shapes), dealt from a shuffled bag of all
  seven, so no shape stays away for long. The next piece is shown in the NEXT panel; a translucent
  ghost shows where the falling piece will land.
- A piece appears at the top centre (columns 4–6, the bar in 4–7, the square in 5–6). If it
  overlaps blocks there, the game is over (also if a piece locks entirely above the well).
- Rotation turns the shape about its box; when the turned shape collides it tries the kicks
  (0,0), (−1,0), (+1,0), (−2,0), (+2,0), (0,+1) in that order, so pieces turn next to walls.
- Gravity: one row every `(0.8 − 0.007·(level−1))^(level−1)` seconds (1 s at level 1, 0.79 s at
  level 2, …, never faster than one row per frame). Soft drop moves a row every 0.04 s.
- A grounded piece locks after 0.5 s; moving or turning it resets that delay (up to 15 times).
  A hard drop locks at once.
- Full rows clear (a 0.3 s flash), then the rows above fall.
- Score: 1 per soft-dropped row, 2 per hard-dropped row; clears give 100 / 300 / 500 / 800 × level
  for 1 / 2 / 3 / 4 rows (SINGLE, DOUBLE, TRIPLE, QUAD), shown as a callout.
- Level = 1 + lines ÷ 10 (integer division).

## Scene and scripts

`Assets/Scenes/Main.scene` (start scene):

| Entity | What it is |
|--------|------------|
| Main Camera | Perspective (38°), slightly above the well, looking down 6° so cube tops show |
| Key Light, Fill Light, Rim Light, Sky Light, Post-processing | Warm key light with soft shadows, blue fill, pink rim, studio HDRI (Poly Haven `studio_small_09`, CC0) for reflections, bloom, SSAO, PBR Neutral tonemapping |
| Arena | Static scenery: well back, grid lines, gunmetal frame, neon strips and caps, stats and next panels, floor, backdrop, pause overlay |
| HUD | Screen texts (title, score/level/lines, next label, controls help, message, callout), each kept on its 3D panel by `UIAnchor.lua` |
| Game | `Game.lua` with the block prefab, the materials and the sound clips as properties |

`Assets/Scenes/SelfTest.scene` is a copy of Main with a `Self Test` entity (`Tests/SelfTest.lua`).

Scripts (`Assets/Scripts`):

- `PrismLogic.lua` — the rules with no engine calls: shapes and rotations, collision, kicks,
  locking, row clearing, scoring, levels, gravity, the 7-bag, text boards for tests.
- `Game.lua` — the game behaviour: state machine (playing, clearing, paused, over), input with
  auto-repeat, gravity and lock delay, drawing (a pool of 212 block instances of
  `Assets/Prefabs/Block.prefab`: 200 well cells, the piece, its ghost, the next piece), HUD,
  callouts, camera dip on hard drops, sounds. Test hooks: `Snapshot()`, `DebugSetBoard(rows)`,
  `DebugSetQueue(kinds)`, `DebugSpawn(kind)`, `DebugSetLines(n)`, `Restart()`.
- `UIAnchor.lua` — pins a screen text to the screen position of a world point and scales its font
  with the window height (works at 16:9, 4:3, 1080p, ...).
- `Tests/LogicTests.lua` — 14 unit tests of the rules (`require("Scripts.Tests.LogicTests").Run()`).
- `Tests/SelfTest.lua` — in-game test run for exported builds; quits with the failure count.

Materials (`Assets/Materials`): one per piece — Coral (I), Saffron (O), Mint (T), Azure (S),
Orchid (Z), Rose (J), Lime (L) — plus Stone, Ghost (transparent), Flash (white glow), Gunmetal,
NeonTeal, NeonPink, WellBack, GridLine, Panel, Floor, Backdrop, Overlay.
Sounds (`Assets/Audio`, synthesized for this game): move, rotate, lock, harddrop, clear, quad,
levelup, gameover, pause.

## Tests and results

Edit mode:
- `lua.exec {"code": "return require('Scripts.Tests.LogicTests').Run()", "context": "edit"}` →
  14 passed, 0 failed.

Play mode (`play.start {"paused": true}`, injected input with `input.sequence`, state from
`Game:Snapshot()` via `lua.exec`): 18/18 checks passed —

| # | Check | Result |
|---|-------|--------|
| 1 | Spawn: playing, piece at the top centre, next chosen, score 0, level 1 | pass |
| 2 | Left, Left, Right → one column left; holding Right auto-repeats to the wall (T: x = 8) | pass |
| 3 | Up / X rotate clockwise, Z counter-clockwise | pass |
| 4 | Wall kicks: T with its stem in column 1 turns (kicked +1); vertical bar in column 10 turns flat (kicked −1) | pass |
| 5 | Gravity at level 1: 0 rows after 0.5 s, 1 after 1 s, 2 after 2 s | pass |
| 6 | Soft drop: 20 frames held → 9 rows, +9 points | pass |
| 7 | Hard drop: lands at once, +2 per row (36), next piece spawns | pass |
| 8 | QUAD: vertical bar completes 4 rows → +800, lines 4, rows above fall | pass |
| 9 | DOUBLE at 9 lines → +300, lines 11, level 2, gravity 1.0 s → 0.793 s | pass |
| 10 | Pause: 150 frames frozen, input ignored, PAUSED + overlay; P resumes | pass |
| 11 | Game over when the next piece cannot spawn; frozen; GAME OVER + overlay | pass |
| 12 | Restart with Enter after game over, and with R during play | pass |
| 13 | HUD texts equal the game's score / level / lines; callout names the clear | pass |
| 14 | No warnings or errors in the log during the run | pass |

Bot play (a heuristic player in the test driver that reads `Snapshot()` and sends only key
sequences): 100 pieces → 37 lines, level 4, score 12,646, no script errors. Natural top-out
(hard drop every piece in place): game over after 10 pieces, Enter restarts.

Export: `build.export {"outputDir": "J:/MyGameEngine/build/exports/Prismfall"}` (Dist) — verification
exit code 0 after 300 frames; the game's log shows `Starting scene 'Main'` and `New game`.
`build.run` `--headless --frames 600` → exit 0; `--test --headless --scene Assets/Scenes/SelfTest.scene`
→ 7/7 self-test checks, `Test run finished: 0 failure(s)`, exit 0.

Known limits: in the headless editor the offline audio engine never retires one-shot sounds, so
after 256 sound effects in one play session it warns and drops new sounds (the exported game with
an audio device is not affected by this test-only issue).
