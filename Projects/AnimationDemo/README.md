# Animation Demo

A small third-person scene that shows Melaphyre's skeletal animation, built through the editor's
command layer. A mannequin walks, runs, jumps and swings a sword. Its feet never slide: the walk and
run clips' root motion moves its CharacterController. A second mannequin dances in place, and a
glowing ring bobs on tweens.

![Running past the dancer](Screenshots/02_run.png)

## How to play

| Action | Keyboard and mouse | Gamepad |
|--------|--------------------|---------|
| Move (relative to the camera) | WASD or arrow keys | Left stick |
| Run (hold) | Shift | Right bumper |
| Jump | Space | A |
| Sword attack | F or left mouse button | X |
| Orbit the camera | Q / E | Right stick |

- Editor: open the `Projects/AnimationDemo` folder and press Play (`play.start`).
- Game player: `build/<preset>/bin/Debug/Melaphyre-Runtime --project Projects/AnimationDemo/AnimationDemo.mproj`.
- Self-test: add `--test --headless --scene Assets/Scenes/SelfTest.scene` (the exit code is the number
  of failures). `Scripts/test.py`'s "Sample games" suite and the CTest entry
  `Sample games: AnimationDemo` run it.

## How it is made

- `Assets/Models/UAL1_Standard_RM.glb` is the player's model. In this "root motion" variant, the clips
  move the `root` joint forward. `UAL1_Standard.glb` has the same clips in place and is the dancer's
  model. Each model root has an `Animator`, and each skinned mesh's bones are entities.
- `Assets/Animation/Player.controller`:
  - Parameters: `Speed` (Float), `Grounded` (Bool), `Jump` and `Attack` (Triggers).
  - States: Idle, Walk, Run (`Jog_Fwd_Loop`), JumpStart, Airborne, Land and Attack (`Sword_Attack`).
  - Idle, Walk and Run crossfade by `Speed` (thresholds 0.1 and 0.6). Any state goes to JumpStart on
    `Jump` and to Attack on `Attack`; Land waits for `Grounded`; Land and Attack leave on exit time.
- `Assets/Animation/Dancer.controller`: a single state that plays `Dance_Loop`.
- `Assets/Scripts/Player.lua` uses `RootMotion = "Manual"`:
  - It sets the parameters in `OnUpdate`.
  - In `OnLateUpdate`, it moves the CharacterController by `animator:GetDeltaPosition()` plus gravity.
    A jump keeps the speed it had at take-off.
  - At start, it instantiates `Assets/Prefabs/Sword.prefab` and attaches it with
    `animator:Attach(sword, "hand_r")`. The prefab's own transform is its grip in the hand, and its
    parts have no colliders, so the sword cannot push its owner.
- The other scripts:
  - `FollowCamera.lua`: the trailing camera.
  - `Hud.lua`: the state readout, and a title that fades in through a colour tween.
  - `Beacon.lua`: yoyo tweens on position, rotation and light intensity.
  - `Tests/SelfTest.lua`: the in-game test. It drives the player with `Drive`, `PressJump` and
    `PressAttack`, and checks states, root-motion distances, the jump, the sword in the hand, the
    dancer and the tweens.

## Credits

The mannequin and its animations are the Universal Animation Library [Standard] by Quaternius,
released under CC0 (`Assets/Models/Credits.txt`). The rest of the project was made for Melaphyre.
