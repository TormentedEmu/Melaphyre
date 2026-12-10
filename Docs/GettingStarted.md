# Getting started with Melaphyre

This guide takes you from a fresh checkout to a running game: build the engine, open the editor, make
a small scene with the mouse, give it a Lua script, play it, run the sample game and export a game of
your own. It takes about an hour, most of it the first build.

## 1. What you need

Melaphyre builds from source with CMake. Everything else it uses (graphics, physics, audio, Lua, the
editor UI) is vendored in the repository.

### Windows 10 or 11 (64-bit)

- **Visual Studio 2022 or newer** with the *Desktop development with C++* workload. It brings the MSVC
  compiler, CMake and Ninja; the build scripts find it on their own, so any terminal works.
- **Python 3.10 or newer** ([python.org](https://www.python.org/downloads/), tick "Add to PATH").
- The **Vulkan SDK** ([vulkan.lunarg.com](https://vulkan.lunarg.com/sdk/home)): its shader compiler
  (`dxc`) compiles the engine's shaders, and its validation layers check the renderer in debug runs.
- A graphics driver with **Vulkan 1.3** (any current NVIDIA, AMD or Intel driver).
- **Git**, to clone the repository.
- Optional: the **.NET SDK 10 or newer** ([dot.net](https://dotnet.microsoft.com/download)) for C#
  plugins. Without it everything else works.

### Linux (Ubuntu 24.04 or newer)

GCC 13+ or Clang 17+, CMake 3.28+, Ninja, Python 3, the X11 and Wayland development headers, and the
Vulkan loader, validation layers and Mesa's drivers:

```sh
sudo apt-get install g++ cmake ninja-build python3 pkg-config \
    libwayland-dev libxkbcommon-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
    libvulkan1 vulkan-validationlayers mesa-vulkan-drivers
```

- Ubuntu has no package for `dxc`. Take it from the LunarG Vulkan SDK tarball or from Microsoft's
  [DirectXShaderCompiler releases](https://github.com/microsoft/DirectXShaderCompiler/releases)
  (`linux_dxc_*.tar.gz`), and put its `bin` folder on `PATH` (or see the build step below).
- `mesa-vulkan-drivers` includes lavapipe, a software Vulkan device: the engine and its tests run even
  on a machine without a GPU, slowly.
- Optional: the .NET SDK 10 or newer for C# plugins (`dotnet-sdk-10.0` on Ubuntu 26.04; on older
  releases, Microsoft's instructions at [dot.net](https://dotnet.microsoft.com/download)).
- Optional: clang-format 19 or newer, for the code-style check that `Scripts/test.py` runs last.
  Ubuntu 24.04's is older; `pip install clang-format==22.1.3` installs the version the sources are
  formatted with (or skip the check with `--no-format`).

### macOS

macOS 13 or newer builds and passes the test suites in CI on every change (see [CI.md](CI.md)), but
rendering through MoltenVK and the editor's window on a Mac display have not been tried by a person
yet: reports are welcome. You need Xcode's command-line tools, CMake, Ninja, Python 3 and the LunarG
Vulkan SDK (for its `dxc` and the Vulkan loader with MoltenVK).

## 2. Get the code and build it

Clone the repository (GitHub's **Code** button shows its address) and build from its folder:

```sh
git clone <repository address> Melaphyre
cd Melaphyre
python Scripts/build.py
```

On Linux use `python3`. The first build compiles every vendored library and takes a while (5 to 15
minutes); later builds only compile what changed. If CMake reports that it cannot find `dxc`, point it
at the compiler once: `python Scripts/build.py --cmake-arg=-DMP_DXC_EXECUTABLE=/path/to/dxc`.

The programs land in `build/<preset>/bin/Debug/` (`<preset>` is `windows-msvc`, `linux-gcc` or
`linux-clang`):

| Program | What it is |
|---------|------------|
| `Melaphyre-Editor` | the editor |
| `Melaphyre-Runtime` | the game player: runs a project, or an exported game |
| `melaphyre` | a command-line client for the editor (scripts and AI agents use it) |
| `Melaphyre-Tests` | the unit tests |

To check that everything works, run the test suites (this takes several minutes):

```sh
python Scripts/test.py
```

It ends with one PASS, FAIL or SKIP line per suite. SKIP is normal for the GPU suites on a machine
without Vulkan and for the C# suites without the .NET SDK.

Debug builds check a lot and run slower. For smoother play while you work, build Release as well
(`python Scripts/build.py --config Release`) and start the editor from `bin/Release`.

## 3. Open the editor

Start `build/<preset>/bin/Debug/Melaphyre-Editor` (on Windows `Melaphyre-Editor.exe`; double-clicking
it works too). Without a project it shows the **Project Launcher**:

1. Under **New Project**, choose a folder (the folder icon), type a name, pick the **3D Starter**
   template and press **Create Project**. 3D Starter gives you a camera, a sun, a sky and
   post-processing; 3D Platformer gives you a small level to play and change; Empty gives you an empty
   scene.
2. The editor opens the project. Recent projects are listed on the left the next time.

The window is laid out like Unity's:

| Panel | What it does |
|-------|--------------|
| **Hierarchy** (left) | the entities of the scene, as a tree; drag rows to reorder or parent them |
| **Scene** (centre) | the 3D view you edit in |
| **Game** (tab next to Scene) | what the main camera sees, and where the game runs when you play |
| **Inspector** (right) | the components of the selected entity or asset, with their values |
| **Project** (bottom) | the files in your project's `Assets` folder |
| **Console** (tab next to Project) | messages, warnings and errors |

**Window ▸ Layouts** switches to other arrangements, and **Window** reopens any panel you closed. Every
action is in a menu; **Help ▸ Keyboard Shortcuts** lists the keys, and **Edit ▸ Undo** (Ctrl+Z)
undoes any change, including those made by scripts or AI agents through the command line.

## 4. Your first scene

### Look around

In the **Scene** view:

- hold the **right mouse button** and move the mouse to look around; while holding it, **W A S D**
  fly, **Q** and **E** go down and up, Shift is faster, and the wheel changes the flying speed;
- **Alt + left drag** orbits around the point you look at, the **middle button** pans, the **wheel**
  zooms;
- select something and press **F** to frame it.

### Create objects

1. **Entity ▸ 3D Object ▸ Plane** creates a floor. (The Hierarchy's **+** button and its right-click
   menu offer the same list.)
2. **Entity ▸ 3D Object ▸ Cube** creates a cube. Press **F2** in the Hierarchy and name it `Crate`.

New entities appear at the point the Scene view looks at. A cube comes with a **Mesh Renderer** (what
you see) and a **Box Collider** (its shape for physics); the plane with a **Mesh Collider**.

### Move them with the gizmo

Select the crate (click it in the Scene view or in the Hierarchy). The toolbar's tools, also on the
keys **W**, **E** and **R**:

- **Move** (W): drag an arrow to move along one axis (red X, green Y, blue Z), or a square between two
  arrows to move in that plane. Drag the green arrow to lift the crate about three metres above the
  floor.
- **Rotate** (E): drag a ring to turn the crate around that axis. Tilt it a little so the fall is more
  interesting.
- **Scale** (R): drag a handle to stretch along an axis, the centre to scale evenly.

You can also type exact values: the **Transform** in the Inspector shows Position, Rotation (in
degrees) and Scale; drag a number left or right, or click it once and type (Enter or Tab applies,
Escape cancels). Every gizmo drag and every edit is one step for **Undo**.

### Give it a colour

A material says how a surface looks. In the **Project** panel choose **Assets ▸ Create ▸ Material**
(or right-click ▸ Create ▸ Material) and name it `Crate`. The Inspector shows the new material: click
its **Base Color** to pick a colour. Then drag the material from the Project panel onto the crate: in the Scene view
(the crate shows the material while you hold it there, and a label by the cursor says what the drop
will do), onto its row in the Hierarchy, or, with the crate selected, onto **Materials** of its Mesh
Renderer in the Inspector. Dragging something never changes what is selected, so the Inspector stays
on the crate; a click selects the material again.

### Add a component

With the crate selected, press **Add Component** at the bottom of the Inspector (or **Component ▸
Add...**, Ctrl+Shift+A), type `rigid` and press Enter. The **Rigidbody** makes the crate a physics
object: when the game runs, it falls, hits the floor and tumbles. Its Mass, Linear Damping and other
settings are in the Inspector.

A Rigidbody collides with what its **colliders** say: the crate's Box Collider here. On an entity without
one (an empty, an imported model) the Inspector warns that nothing can touch the body: it would fall
through the floor. While an entity is selected, the Scene view outlines its colliders in green.

### Add a Lua script

Scripts give entities behaviour. Make one that lets the crate hop when you press Space:

1. In the **Project** panel, open the `Assets` folder, then **Assets ▸ Create ▸ Lua Script**. Name it
   `Hop` (the file becomes `Assets/Hop.lua`; a `Scripts` folder, made with **Create ▸ Folder**, keeps
   things tidy).
2. Double-click the script. It opens in your code editor (Visual Studio Code by default; choose another
   in **Edit ▸ Preferences ▸ External Tools**). Replace its contents with:

   ```lua
   local Hop = {}

   -- Properties appear in the Inspector, where you can change them per entity.
   Hop.Properties = {
   	impulse = 5.0,
   }

   function Hop:OnStart()
   	self.body = self.entity:GetComponent("Rigidbody")
   end

   function Hop:OnUpdate(dt)
   	if self.body and Input.GetKeyDown(Key.Space) then
   		self.body:AddForce(Vec3(0, self.impulse, 0), "Impulse")
   	end
   end

   return Hop
   ```

   Save the file. The editor notices the change and reloads the script.
3. Drag `Hop.lua` from the Project panel onto the crate (in the Hierarchy, in the Scene view, or onto
   the empty space below the crate's components in the Inspector). The Inspector now shows the script
   with its **Impulse** property.

[ScriptingAPI.md](ScriptingAPI.md) describes the callbacks (`OnStart`, `OnUpdate`,
`OnCollisionEnter`, ...) and every Lua function the engine offers.

### Press Play

Press **Play** (the ▶ button above the views, or Ctrl+P). The editor switches to the **Game** view and
runs the scene: the crate falls onto the floor. Press **Space** to make it hop: the game gets the
keyboard while the Game view has the focus (click into it if you clicked elsewhere). Script errors
appear in the Console with the file and line.

Press **Play** again to stop. Everything returns to how it was before you pressed Play: changes made
while playing are only for that session (the editor tints itself while playing as a reminder).

### Save

**File ▸ Save** (Ctrl+S) saves the scene into `Assets/Scenes/`. Scenes, materials and prefabs are
readable text files, so they work well with version control.

## 5. Run the sample game

`Projects/Prismfall` is a complete falling-blocks game made with Melaphyre, built entirely through the
editor's command layer by an AI agent.

![Prismfall](../Projects/Prismfall/Screenshots/12_gameplay_1080p.png)

- **In the editor**: **File ▸ Open Project...**, choose the `Projects/Prismfall` folder, then press
  Play. Arrow keys move and rotate, Space drops, P pauses (the project's `README.md` has all the keys
  and rules).
- **On its own**, with the game player:

  ```sh
  build/<preset>/bin/Debug/Melaphyre-Runtime --project Projects/Prismfall/Prismfall.mproj
  ```

  Add `--scene Assets/Scenes/SelfTest.scene --test --headless` to run its built-in self-test instead;
  the exit code is the number of failures.

`Projects/SuperJump` is a 3D platformer written as a tutorial: its `README.md` lists the scripts in the order to
read them, each commented for someone new to the engine, from the smallest behaviour to a character
controller, menus and a C# plugin. Open it, press Play, and run and jump with WASD and Space.

`Projects/AnimationDemo` shows skeletal animation: a third-person mannequin that walks, runs, jumps
and swings a sword (WASD or a gamepad; its `README.md` lists the keys and how the controllers and
scripts work), with the same `--scene Assets/Scenes/SelfTest.scene --test --headless` self-test.
To animate a model of your own, import it (a glTF, GLB or FBX file with animations) and drag it into
the scene: it comes with an Animator. Select it and click **Create Controller** in the Animator's
Inspector card: the editor makes an animator controller next to the model with one state per clip and
assigns it, and the card's Play button previews the states. Select the `.controller` file to add
parameters and transitions, and double-click a state's or a parameter's name to rename it (the
transitions follow; scripts that name it, such as `animator:Play("Run")`, are yours to change); Create ▸ Animator Controller (right-click in the Project browser, or the
Assets menu) makes an empty one.

`Projects/NetArena` is a multiplayer game: start one game player with `--host` and another with
`--connect 127.0.0.1` (or press H in one window and J in the other), and race for the coins. Its
`README.md` explains how the server, the players and the messages work; its self-test runs a dedicated
server and a client together (see "Dedicated servers" below).

`Projects/FeatureTest` is one more sample: one scene that uses every component, and Lua tests that
exercise the whole scripting API.

## 6. Export a game

An export is a folder with a game anyone can run without the editor: the game player renamed after
your game, the engine's resources, your assets and any C# plugins.

1. Build the game player in the **Dist** configuration once (optimized, no debug checks):

   ```sh
   python Scripts/build.py --config Dist --target Melaphyre-Runtime
   ```

   Rebuild it whenever you update the engine: an export refuses a player that was built from other
   sources than the editor.
2. In the editor, save your scene, then open **File ▸ Build Settings...** (Ctrl+Shift+B).
3. Choose an **Output Folder** outside your project (empty, or an earlier export), keep the
   configuration **Dist** and press **Build**, or **Build And Run** to start the game right away.
   The export runs the game once without a window to verify it, and reports any problem it found.
4. The folder now holds `<Your Game>.exe` (no extension on Linux). Zip the folder to share it, together
   with [`THIRD-PARTY-NOTICES.md`](../THIRD-PARTY-NOTICES.md), which lists the licences of the
   libraries and fonts it contains.

The game opens with the scene set as **Start Scene** in **Edit ▸ Project Settings... ▸ Scenes**; the
window title, size and other player options are in the **Player** page there.

### Dedicated servers

The same game player (or your exported game) runs as a dedicated server with `--no-graphics`: no
window, no GPU device even on a machine that has one (the log says `graphics: disabled`), and no
rendering. Scripts, physics, plugins and (silent) audio run as usual.

```sh
build/<preset>/bin/Release/Melaphyre-Runtime --project path/to/Game.mproj --no-graphics
"<Your Game>.exe" --no-graphics --frame-rate 30
```

Headless runs are paced at the project's **Headless Frame Rate** (**Project Settings ▸ Player**,
default 60 frames per second, 0 = as fast as possible) unless a script sets
`Application.targetFrameRate`; `--frame-rate N` overrides the project's value for one run. Physics
always steps at the project's **Fixed Timestep** (**Project Settings ▸ Physics**), whatever the frame
rate: a 30 fps server with the default 1/60 s step runs two physics steps per frame, and a frame never
runs more than eight, so keep the headless frame rate at least an eighth of the physics rate (matching
it, 60 for 1/60 s, gives one step per frame).

`--server` makes the run a multiplayer server in every scene it starts. It listens on `--port N`, else
**Project Settings ▸ Network ▸ Port** (7777), at the **Bind Address**: 127.0.0.1 by default, so only this
machine can join (and the firewall never asks); set it to 0.0.0.0 to accept players from other machines
(every network of the machine; the operating system may ask to allow it through its firewall, and the
traffic is not encrypted). Players join with `--connect ADDRESS[:PORT]` (or a script's
`Network.Connect`); `--host` serves and plays in one process. `--quit-on-disconnect` ends a client's run
when its connection ends (exit code 0 when the server closed it), which suits test runs:

```sh
build/<preset>/bin/Release/Melaphyre-Runtime --project path/to/Game.mproj --no-graphics --server
"<Your Game>.exe" --connect 192.168.1.20:7777
```

Scripts tell the roles apart with `Network.isServer` and `Network.isClient` and hear players come and
go in `OnPeerConnected` and `OnPeerDisconnected`: [ScriptingAPI.md, "Multiplayer"](ScriptingAPI.md#multiplayer).

## 7. Where to go next

- [ScriptingAPI.md](ScriptingAPI.md): every Lua function, property and callback, with examples. For a
  character you steer, start with its sections "Moving and turning" and "Gravity, floors and jumping"
  (which component to use, and a whole player script that walks, falls and jumps).
- [Architecture.md](Architecture.md): how the engine is organised, its modules and file formats.
- [EditorCommands.md](EditorCommands.md): the editor's more than 100 commands, which the `melaphyre` CLI, batch
  files and AI agents (through MCP) use to drive the editor.
- [Design/](Design/): in-depth designs of the editor, renderer, physics, audio, assets, scripting,
  C# plugins and networking.
- [CI.md](CI.md): the GitHub Actions workflows and how to run them.
- [Roadmap.md](Roadmap.md): what is done, what is next, and the known gaps.
- [AGENTS.md](../AGENTS.md): the rules for contributing (humans and AI agents): code style, testing,
  review and git workflow. The task recipes in `.claude/skills/` show how to add a component, a Lua
  binding, a render pass and more.
