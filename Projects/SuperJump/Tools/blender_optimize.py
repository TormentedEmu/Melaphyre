"""Runs INSIDE Blender: make one static model cheaper to draw and smaller on disk.

    blender -b --factory-startup --python blender_optimize.py -- in.glb out.glb TRIANGLES TEXTURE_SIZE [noweld]

prepare_assets.py calls this once per prop. Image-to-3D generators return dense meshes (10-60 thousand
triangles) with 2048 px textures; a platformer draws dozens of copies, so each prop is reduced to a
triangle budget and its textures to TEXTURE_SIZE. The engine can reduce models at import too (their Max
Triangles and Texture Max Size settings); doing it here also keeps the files under Assets/ small.
"""
import sys

import bpy

# Everything after "--" on the command line belongs to this script, not to Blender.
arguments = sys.argv[sys.argv.index("--") + 1:]
source, target, triangles, texture_size = arguments[0], arguments[1], int(arguments[2]), int(arguments[3])
weld = "noweld" not in arguments[4:]

# Start from an empty file so nothing from Blender's default scene (cube, light, camera) is exported.
bpy.ops.wm.read_factory_settings(use_empty=True)
# A glTF file stores a vertex once per UV island it belongs to, so the mesh arrives cut along every texture
# seam. merge_vertices welds those copies again (Blender keeps the UVs per face corner). Without it the
# simplifier treats each island as a separate sheet and tears spikes and cracks along the seams.
# ("noweld" skips this for meshes made of many loose pieces, such as the grass platform's tufts: welded,
# the simplifier protects every tuft's outline and takes all the triangles out of the body instead.)
bpy.ops.import_scene.gltf(filepath=source, merge_vertices=weld)

for mesh_object in [o for o in bpy.data.objects if o.type == "MESH"]:
    # A polygon with n corners is n - 2 triangles.
    before = sum(len(p.vertices) - 2 for p in mesh_object.data.polygons)
    bpy.context.view_layer.objects.active = mesh_object
    mesh_object.select_set(True)
    if before > triangles:
        # The Decimate modifier ("Collapse") merges edges while keeping the UVs, so the textures still fit.
        modifier = mesh_object.modifiers.new("Decimate", "DECIMATE")
        modifier.ratio = triangles / before
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    if weld:
        # The file's own normals belong to vertices that no longer exist: drop them and let Blender compute
        # smooth ones for the new surface (the normal map adds the fine detail back).
        bpy.ops.mesh.customdata_custom_splitnormals_clear()
        for polygon in mesh_object.data.polygons:
            polygon.use_smooth = True
    after = sum(len(p.vertices) - 2 for p in mesh_object.data.polygons)
    print(f"[optimize] {mesh_object.name}: {before} -> {after} triangles")

# Textures: a quarter of the pixels is plenty for props seen from a few metres away.
for image in bpy.data.images:
    if image.size[0] > texture_size:
        image.scale(texture_size, texture_size)

# No tangents: the engine generates them on import (MikkTSpace), which matches its normal mapping.
bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", export_image_format="JPEG",
                          export_image_quality=90, export_tangents=False, export_animations=False,
                          export_yup=True, export_apply=True)
