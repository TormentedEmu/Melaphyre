"""Turn the raw Super Jump art kit into the files under Assets/ (models, textures, UI images).

    python Tools/prepare_assets.py --source <folder of the art kit> [--blender "C:/.../blender.exe"]

You only need this script when the source art changes: its results are already in Assets/, and the art kit is
not in the repository. It shows the
usual steps between "an artist (or a generator) made a file" and "the game can afford to load it":

1. Props      Blender reduces each mesh to a triangle budget and its textures to 1024 px (blender_optimize.py).
2. Character  The textures shrink and the clips lose their root lift (the game moves the character itself);
              the mesh, the skeleton and the rest of the Run/Idle/Jump clips are copied untouched.
3. UI         Buttons, icons and banners are copied as PNG, because they need their transparency.

Requires Python 3.10+ with Pillow, and Blender 4.2 or newer for step 1.
"""
import argparse
import io
import json
import shutil
import struct
import subprocess
from pathlib import Path

from PIL import Image

PROJECT = Path(__file__).resolve().parent.parent
ASSETS = PROJECT / "Assets"

# Prop name -> triangle budget. Things the level repeats many times (coins, platforms) get the smallest ones.
PROPS = {
    "platform_grass": 12000, "platform_stone": 9000, "platform_metal": 8000, "platform_wood": 7000,
    "bounce_pad": 9000, "checkpoint_flag": 6000, "goal_ring": 9000, "coin": 4000, "gem": 3000,
    "crate": 5000, "rocks": 6000, "tree": 9000,
    "spike_trap": 8000, "saw_blade": 8000, "spiked_ball": 10000, "enemy_spikeblob": 12000,
}
# Meshes made of many loose pieces simplify better without welding their texture seams (see blender_optimize.py).
NO_WELD = {"platform_grass"}
TEXTURE_SIZE = 1024

# UI images, by sub-folder of the kit's UI folder.
UI_IMAGES = {
    "": ["logo"],
    "Banners": ["banner_game_over", "banner_level_complete"],
    "Buttons": ["button_play", "button_quit", "button_restart", "button_resume", "button_menu"],
    "Icons": ["icon_coin", "icon_gem", "icon_heart", "icon_heart_empty", "icon_clock", "icon_star", "icon_star_empty"],
    "Panels": ["hud_pill", "panel"],
}


def find_blender():
    """The newest Blender under Program Files (Windows), or whatever 'blender' is on PATH."""
    found = sorted(Path("C:/Program Files/Blender Foundation").glob("Blender */blender.exe"))
    return str(found[-1]) if found else shutil.which("blender")


def optimize_prop(blender, source, target, triangles, weld=True):
    """Step 1: run blender_optimize.py on one prop."""
    script = Path(__file__).with_name("blender_optimize.py")
    result = subprocess.run([blender, "-b", "--factory-startup", "--python", str(script), "--",
                             str(source), str(target), str(triangles), str(TEXTURE_SIZE)] + ([] if weld else ["noweld"]),
                            capture_output=True, text=True)
    if result.returncode != 0 or not target.exists():
        raise RuntimeError(f"Blender failed on {source.name}:\n{result.stdout[-2000:]}\n{result.stderr[-2000:]}")
    for line in result.stdout.splitlines():
        if line.startswith("[optimize]"):
            print("  " + line)


def remove_animation_channels(document, node_name, path):
    """Drop every animation channel that drives `path` ("translation", "rotation", "scale") of one node.

    The Jump clip lifts the "Root" joint half a metre. In the game the PlayerController script moves the
    character through the air, so that lift would be added on top: the clip must keep the pose only.
    """
    nodes = [node.get("name") for node in document["nodes"]]
    for animation in document.get("animations", []):
        kept = [channel for channel in animation["channels"]
                if not (nodes[channel["target"]["node"]] == node_name and channel["target"]["path"] == path)]
        # Channels point at samplers by index: rebuild the sampler list for the channels that stay.
        samplers = []
        for channel in kept:
            samplers.append(animation["samplers"][channel["sampler"]])
            channel["sampler"] = len(samplers) - 1
        animation["channels"], animation["samplers"] = kept, samplers


def shrink_glb_textures(source, target, size, strip_channels=()):
    """Step 2: rewrite a GLB with smaller textures and leave every other byte (mesh, skin, clips) alone.

    A GLB is a 12-byte header, a JSON chunk and one binary chunk. The JSON's "bufferViews" are slices of
    the binary chunk; an image is one of those slices. We rebuild the binary chunk view by view, swapping
    the image slices for re-encoded ones, and fix the offsets.
    """
    data = source.read_bytes()
    json_length = struct.unpack_from("<I", data, 12)[0]
    document = json.loads(data[20:20 + json_length])
    binary_start = 20 + json_length + 8
    binary_length = struct.unpack_from("<I", data, 20 + json_length)[0]
    binary = data[binary_start:binary_start + binary_length]

    for strip in strip_channels:
        remove_animation_channels(document, *strip)

    image_of_view = {image["bufferView"]: image for image in document.get("images", []) if "bufferView" in image}
    rebuilt = bytearray()
    for index, view in enumerate(document["bufferViews"]):
        start = view.get("byteOffset", 0)
        chunk = binary[start:start + view["byteLength"]]
        if index in image_of_view:
            picture = Image.open(io.BytesIO(chunk)).convert("RGB")
            if max(picture.size) > size:
                picture = picture.resize((size, size), Image.LANCZOS)
            encoded = io.BytesIO()
            picture.save(encoded, "JPEG", quality=90)
            chunk = encoded.getvalue()
            image_of_view[index]["mimeType"] = "image/jpeg"
        rebuilt += b"\0" * (-len(rebuilt) % 4)          # every view starts on a 4-byte boundary
        view["byteOffset"], view["byteLength"] = len(rebuilt), len(chunk)
        rebuilt += chunk
    rebuilt += b"\0" * (-len(rebuilt) % 4)
    document["buffers"][0]["byteLength"] = len(rebuilt)

    text = json.dumps(document, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)                     # JSON is padded with spaces, binary with zeros
    total = 12 + 8 + len(text) + 8 + len(rebuilt)
    target.write_bytes(struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<I4s", len(text), b"JSON") + text
                       + struct.pack("<I4s", len(rebuilt), b"BIN\0") + bytes(rebuilt))


def megabytes(path):
    return f"{path.stat().st_size / 2**20:.1f} MB"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", required=True, help="the folder of the raw art kit (not in the repository)")
    parser.add_argument("--blender", default=find_blender(), help="blender executable")
    parser.add_argument("--only", nargs="*", help="prop names to redo (default: everything)")
    arguments = parser.parse_args()
    kit = Path(arguments.source)

    models = ASSETS / "Models"
    models.mkdir(parents=True, exist_ok=True)
    for name, triangles in PROPS.items():
        if arguments.only and name not in arguments.only:
            continue
        source, target = kit / "Models" / f"{name}.glb", models / f"{name}.glb"
        print(f"{name}: {megabytes(source)}")
        optimize_prop(arguments.blender, source, target, triangles, weld=name not in NO_WELD)
        print(f"  -> {megabytes(target)}")

    if not arguments.only or "heroine" in arguments.only:
        source, target = kit / "Models" / "heroine.glb", models / "heroine.glb"
        shrink_glb_textures(source, target, TEXTURE_SIZE, strip_channels=[("Root", "translation")])
        print(f"heroine: {megabytes(source)} -> {megabytes(target)} (textures, and no root lift in the clips)")

    if arguments.only:
        return

    ui = ASSETS / "UI"
    ui.mkdir(parents=True, exist_ok=True)
    for folder, names in UI_IMAGES.items():
        for name in names:
            shutil.copyfile(kit / "UI" / folder / f"{name}.png", ui / f"{name}.png")
    # The menu background is a photo-like picture without transparency: JPEG is five times smaller.
    Image.open(kit / "Backgrounds" / "menu_background.png").convert("RGB").save(ui / "menu_background.jpg", quality=88)
    print(f"ui: {sum(len(names) for names in UI_IMAGES.values()) + 1} images")


if __name__ == "__main__":
    main()
