"""Lay out Level1 from the tables below, through the editor's command layer.

    python Tools/build_level.py            # print the batch as JSON
    python Tools/build_level.py --run      # send it to the project's editor (a headless one starts if none runs)

Everything the editor's window can do is also a command (entity.create, prefab.instantiate, ...), so a
level can be described as data and placed in one go. The script only fills the entity "Level": open
Assets/Scenes/Level1.scene, delete the old "Level" entity if there is one, run this, then save the scene.
Moving things by hand in the editor afterwards is fine; running the script again starts over from the tables.

Positions are [x, y, z] in metres: +Y is up, the level runs towards -Z, and a platform's position is the
middle of the surface you stand on.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

PROJECT = Path(__file__).resolve().parent.parent
PREFABS = "Assets/Prefabs/"
MODELS = "Assets/Models/"

# ---------------------------------------------------------------------------------------------- platforms
# (prefab, name, position, scale). Scaling a platform's root scales its model and its collider together.
PLATFORMS = [
    # A: the meadow. Wide islands and small gaps to learn running and jumping.
    ("Platforms/PlatformGrass", "Start Island", [0, 0, 0], [2.4, 1, 2.4]),
    ("Platforms/PlatformGrass", "Meadow 1", [0, 0, -9], None),
    ("Platforms/PlatformGrass", "Meadow 2", [2.8, 0.9, -15], None),
    ("Platforms/PlatformGrass", "Meadow 3", [-1.6, 1.8, -21.2], None),
    # B: stone steps that climb, with a side platform hiding the first gem.
    ("Platforms/PlatformStone", "Stone Terrace", [0, 2.6, -27.5], [1.5, 1, 1.5]),
    ("Platforms/PlatformStone", "Stone Step 1", [3.4, 3.4, -34], [0.65, 1, 0.65]),
    ("Platforms/PlatformStone", "Stone Step 2", [0, 4.2, -38.6], [0.65, 1, 0.65]),
    ("Platforms/PlatformStone", "Stone Step 3", [-3.4, 5.0, -43.2], [0.65, 1, 0.65]),
    ("Platforms/PlatformStone", "Gem Ledge", [7.6, 4.2, -38.6], [0.55, 1, 0.55]),
    ("Platforms/PlatformStone", "Stone Landing", [0, 5.0, -49.5], None),
    # C: after the three moving platforms (see MOVERS) comes a rest island.
    ("Platforms/PlatformGrass", "Rest Island", [0, 8.2, -80.5], [1.5, 1, 1.5]),
    # D: a metal walkway full of hazards.
    *[("Platforms/PlatformMetal", f"Walkway {i + 1}", [0, 8.2, round(-86.6 - 3.38 * i, 2)], None) for i in range(6)],
    ("Platforms/PlatformStone", "Launch Pad", [0, 8.2, -109], None),
    # E: up with the bounce pad, past the spike blobs, to the goal.
    ("Platforms/PlatformGrass", "High Island", [0, 13.2, -116.5], [1.4, 1, 1.4]),
    ("Platforms/PlatformGrass", "Blob Garden", [0, 13.2, -126], [1.3, 1, 2.2]),
    ("Platforms/PlatformWood", "Last Step 1", [2.6, 13.9, -134.8], None),
    ("Platforms/PlatformWood", "Last Step 2", [-1.2, 14.6, -140.3], None),
    ("Platforms/PlatformGrass", "Goal Island", [0, 15.3, -148.3], [2.2, 1, 2.2]),
]

# Moving platforms: (name, start position, Mover properties). All three take 7.2 s for a round trip
# (2 x (duration + pause)) and "phase" shifts them against each other: the lift is down when the ferry
# passes the middle, and the shuttle waits while the lift is up. A missed hop costs one round, never more.
MOVERS = [
    ("Ferry", [-4, 5.0, -55], {"offset": [8, 0, 0], "duration": 3.0, "pause": 0.6}),
    ("Lift", [0, 5.0, -61], {"offset": [0, 3.2, 0], "duration": 2.7, "pause": 0.9, "phase": 0.25}),
    ("Shuttle", [0, 8.2, -67], {"offset": [0, 0, -7], "duration": 2.2, "pause": 1.4, "phase": 0.75}),
]

# ---------------------------------------------------------------------------------------------- pickups
COINS = [
    [0, 1, -1.2], [0, 1, -2.7], [0, 1, -4.2], [0, 1.9, -5.8], [0, 1, -9],                    # start, first gap
    [1.4, 2.4, -12.1], [2.8, 1.9, -15], [0.6, 3.3, -18.2], [-1.6, 2.8, -21.2],              # meadow
    [-1.5, 3.6, -26], [1.5, 3.6, -26], [0, 3.6, -29],                                       # stone terrace
    [3.4, 4.4, -34], [0, 5.2, -38.6], [-3.4, 6.0, -43.2], [0, 6.0, -49.5],                  # stone steps
    [-2, 6.1, -55], [0, 6.1, -55], [2, 6.1, -55],                                           # over the ferry
    [0, 7.0, -61], [0, 8.4, -61],                                                           # up the lift
    [0, 9.3, -68.5], [0, 9.3, -71], [0, 9.3, -73.5],                                        # along the shuttle
    [-1.2, 9.2, -80.5], [1.2, 9.2, -80.5],                                                  # rest island
    [0.9, 9.2, -88], [-0.9, 9.2, -91.5], [0, 9.2, -93.4], [0, 9.2, -97.4], [0, 10.4, -103],  # walkway
    [0, 14.2, -116.5], [-1.5, 14.2, -118], [1.5, 14.2, -118],                               # high island
    [0, 14.2, -123], [0, 14.2, -126], [0, 14.2, -129],                                      # blob garden
    [2.6, 14.9, -134.8], [-1.2, 15.6, -140.3],                                              # last steps
    [-2, 16.3, -146.5], [0, 16.3, -146.5], [2, 16.3, -146.5],                               # goal island
]
GEMS = [
    [7.6, 5.4, -38.6],       # on the side ledge of the stone steps
    [0, 11.9, -61],          # above the lift: jump at the top
    [2.0, 15.0, -112.2],     # beside the bounce pad's arc: steer right in the air
]

# ---------------------------------------------------------------------------------------------- hazards
# (prefab, name, position, per-instance script properties {script: {property: value}}).
HAZARDS = [
    ("Hazards/SpikeTrap", "Spikes Left", [-0.85, 8.2, -88], {}),
    ("Hazards/SpikeTrap", "Spikes Right", [0.85, 8.2, -91.5], {}),
    ("Hazards/SawBlade", "Saw", [-1.5, 9.0, -95.4], {"Mover": {"offset": [3, 0, 0], "duration": 1.5, "pause": 0.35}}),
    ("Hazards/SpikedBall", "Swinging Ball", [0, 14.3, -99.6], {"Pendulum": {"angle": 52, "period": 3.4}}),
    ("Hazards/SpikeTrap", "Spikes Middle", [0, 8.2, -103], {}),
    ("Hazards/SpikeBlob", "Blob 1", [-1.6, 13.2, -124.3], {"Mover": {"offset": [3.2, 0, 0], "duration": 2.0, "pause": 0.5, "faceTravel": True}}),
    ("Hazards/SpikeBlob", "Blob 2", [1.6, 13.2, -127.7], {"Mover": {"offset": [-3.2, 0, 0], "duration": 2.0, "pause": 0.5, "faceTravel": True}}),
]

# ---------------------------------------------------------------------------------------------- the rest
# (prefab, name, position, rotation in degrees or None).
SPECIAL = [
    ("Level/Checkpoint", "Checkpoint 1", [0.6, 2.6, -27.2], None),
    ("Level/Checkpoint", "Checkpoint 2", [0.6, 8.2, -80.2], None),
    ("Level/BouncePad", "Bounce Pad", [0, 8.2, -109.6], None),
    ("Level/Goal", "Goal", [0, 15.3, -149.6], None),
    ("Level/Crate", "Crate 1", [-3.1, 0, -2.6], [0, 20, 0]),
    ("Level/Crate", "Crate 2", [1.9, 8.2, -82.3], [0, -15, 0]),
]

# Scenery straight from the models: (model, name, position, yaw in degrees, uniform scale). No colliders.
SCENERY = [
    ("tree", "Tree 1", [-3.8, 0, 3.3], 20, 4.2),
    ("tree", "Tree 2", [3.9, 0, 3.6], 140, 3.4),
    ("rocks", "Rocks 1", [3.3, 0, -2.7], 0, 2.6),
    ("rocks", "Rocks 2", [2.2, 2.6, -29.6], 90, 2.2),
    ("tree", "Tree 3", [-2.4, 2.6, -29.4], 200, 3.8),
    ("tree", "Tree 4", [-2.2, 8.2, -82.2], 60, 4.4),
    ("rocks", "Rocks 3", [-2.0, 8.2, -79], 180, 2.0),
    ("tree", "Tree 5", [-2.5, 13.2, -118.4], 300, 3.0),
    ("rocks", "Rocks 4", [2.0, 13.2, -115], 45, 2.0),
    ("tree", "Tree 6", [-3.2, 15.3, -150.9], 100, 5.2),
    ("tree", "Tree 7", [3.3, 15.3, -150.3], 250, 4.4),
    ("rocks", "Rocks 5", [3.4, 15.3, -146.2], 10, 2.4),
]


def build_steps():
    """One editor.batch step per entity. "${id.path}" in a later step reads an earlier step's result."""
    steps = [{"id": "level", "method": "entity.create", "params": {"name": "Level"}}]
    counter = 0

    def group(name):
        steps.append({"id": name, "method": "entity.create", "params": {"name": name, "parent": "${level.id}"}})
        return "${" + name + ".id}"

    def place(prefab, name, position, parent, rotation=None, scale=None):
        nonlocal counter
        counter += 1
        params = {"prefab": prefab, "name": name, "position": position, "parent": parent}
        if rotation:
            params["rotation"] = rotation
        if scale:
            params["scale"] = scale
        steps.append({"id": f"e{counter}", "method": "prefab.instantiate", "params": params})
        return "${e" + str(counter) + ".id}"

    def set_properties(entity, script, values):
        for name, value in values.items():
            steps.append({"method": "lua.setProperty", "params": {
                "entities": [entity], "script": f"Assets/Scripts/{script}.lua", "property": name, "value": value}})

    platforms = group("Platforms")
    for prefab, name, position, scale in PLATFORMS:
        place(PREFABS + prefab + ".prefab", name, position, platforms, scale=scale)
    for name, position, mover in MOVERS:
        set_properties(place(PREFABS + "Platforms/MovingPlatform.prefab", name, position, platforms), "Mover", mover)

    pickups = group("Pickups")
    for index, position in enumerate(COINS):
        place(PREFABS + "Pickups/Coin.prefab", f"Coin {index + 1}", position, pickups)
    for index, position in enumerate(GEMS):
        place(PREFABS + "Pickups/Gem.prefab", f"Gem {index + 1}", position, pickups)

    hazards = group("Hazards")
    for prefab, name, position, scripts in HAZARDS:
        entity = place(PREFABS + prefab + ".prefab", name, position, hazards)
        for script, values in scripts.items():
            set_properties(entity, script, values)

    special = group("Gameplay")
    for prefab, name, position, rotation in SPECIAL:
        place(PREFABS + prefab + ".prefab", name, position, special, rotation=rotation)

    scenery = group("Scenery")
    for model, name, position, yaw, size in SCENERY:
        place(MODELS + model + ".glb", name, position, scenery, rotation=[0, yaw, 0], scale=[size, size, size])

    return steps


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--run", action="store_true", help="send the batch to the project's editor")
    parser.add_argument("--cli", default=str(PROJECT.parents[1] / "Scripts" / "melaphyre.py"),
                        help="the engine's Scripts/melaphyre.py (it finds the built melaphyre CLI)")
    arguments = parser.parse_args()

    batch = {"fileVersion": 1, "undoName": "Build Level", "steps": build_steps()}
    if not arguments.run:
        json.dump(batch, sys.stdout, indent=1)
        return 0
    file = PROJECT / "Library" / "build_level.json"          # Library/ is the editor's scratch folder
    file.parent.mkdir(exist_ok=True)
    file.write_text(json.dumps(batch), encoding="utf-8")
    print(f"{len(batch['steps'])} steps -> {file}")
    return subprocess.run([sys.executable, arguments.cli, "batch", str(file), "--project", str(PROJECT)]).returncode


if __name__ == "__main__":
    sys.exit(main())
