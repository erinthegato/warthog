"""render_previews.py - renders a few pictures of models/a10/a10.blend into models/previews/.

    blender --background models/a10/a10.blend --python tools/blender/render_previews.py
(or with the "bpy" Python module:  python tools/blender/render_previews.py)
"""
import math
import os
import sys

import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.path.join(REPO, "models", "previews")


def look_at(cam, target):
    d = Vector(target) - cam.location
    cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()


def main():
    if not bpy.data.filepath:
        bpy.ops.wm.open_mainfile(filepath=os.path.join(REPO, "models", "a10", "a10.blend"))
    scene = bpy.context.scene
    os.makedirs(OUT, exist_ok=True)

    # a renderer that works on any computer (no graphics card needed)
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = int(os.environ.get("A10_SAMPLES", "48"))
    try:
        scene.cycles.use_denoising = True
    except Exception:
        pass
    scene.render.resolution_x, scene.render.resolution_y = 1280, 720
    scene.render.image_settings.file_format = "JPEG"
    scene.render.image_settings.quality = 88
    scene.view_settings.view_transform = "Standard"

    world = bpy.data.worlds.new("Sky")
    world.use_nodes = True
    bg = world.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = (0.45, 0.6, 0.8, 1)
    bg.inputs["Strength"].default_value = 0.7
    scene.world = world

    sun_data = bpy.data.lights.new("Sun", "SUN")
    sun_data.energy = 3.5
    sun = bpy.data.objects.new("Sun", sun_data)
    sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(-35))
    scene.collection.objects.link(sun)

    # tarmac under the plane
    bpy.ops.mesh.primitive_plane_add(size=200, location=(0, 0, -1.7))
    ground = bpy.context.active_object
    gm = bpy.data.materials.new("Tarmac")
    gm.use_nodes = True
    gm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.09, 0.09, 0.095, 1)
    ground.data.materials.append(gm)

    cam_data = bpy.data.cameras.new("Cam")
    cam = bpy.data.objects.new("Cam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    def hide_weapon_masters(hide):
        for ob in bpy.data.collections["Weapons"].objects:
            ob.hide_render = hide

    shots = [
        ("a10_front_quarter", (14.0, 15.0, 3.5), (0, 0.5, 0.0), 40, True),
        ("a10_rear_quarter", (-13.0, -15.0, 5.5), (0, -1.0, 0.3), 40, True),
        ("a10_underside_weapons", (9.0, 9.0, -1.2), (0, 0.5, -0.8), 45, True),
        ("a10_top", (0.0, 0.0, 34.0), (0, 0, 0), 38, True),
        ("a10_nose", (5.6, 11.4, 1.5), (0, 6.2, 0.1), 46, True),
    ]
    for name, loc, target, lens, hide in shots:
        hide_weapon_masters(hide)
        ground.hide_render = name == "a10_top"
        cam.location = loc
        cam_data.lens = lens * 0.9
        look_at(cam, target)
        if name == "a10_top":
            cam.rotation_euler = (0, 0, 0)
        scene.render.filepath = os.path.join(OUT, name + ".jpg")
        bpy.ops.render.render(write_still=True)
        print("rendered", name)

    # the weapon set in a row
    hide_weapon_masters(False)
    for c in ("A10", "Hardpoints", "Loadout preview"):
        for ob in bpy.data.collections[c].objects:
            ob.hide_render = True
    ground.location.z = -0.6
    cam.location = (19.5, 6.5, 1.6)
    cam_data.lens = 30
    look_at(cam, (13.6, 0.0, -0.3))
    scene.render.filepath = os.path.join(OUT, "weapons.jpg")
    bpy.ops.render.render(write_still=True)
    print("rendered weapons")


if __name__ == "__main__":
    main()
