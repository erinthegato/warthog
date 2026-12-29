"""render_f18_previews.py - pictures of models/f18/f18.blend (or F18_BLEND) into F18_PREVIEWS
(default models/previews/f18). F18_SAMPLES sets the quality, F18_SHOTS a comma list of shot names.
    python -I tools/blender/render_f18_previews.py
"""
import math
import os

import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.environ.get("F18_PREVIEWS") or os.path.join(REPO, "models", "previews", "f18")
BLEND = os.environ.get("F18_BLEND") or os.path.join(REPO, "models", "f18", "f18.blend")
GROUND = -2.0


def look_at(cam, target):
    d = Vector(target) - cam.location
    cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()


def main():
    bpy.ops.wm.open_mainfile(filepath=BLEND)
    scene = bpy.context.scene
    os.makedirs(OUT, exist_ok=True)
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = int(os.environ.get("F18_SAMPLES", "48"))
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
    bg.inputs["Color"].default_value = (0.42, 0.58, 0.82, 1)
    bg.inputs["Strength"].default_value = 0.8
    scene.world = world
    sun_data = bpy.data.lights.new("Sun", "SUN")
    sun_data.energy = 3.6
    sun_data.angle = math.radians(3)
    sun = bpy.data.objects.new("Sun", sun_data)
    sun.rotation_euler = (math.radians(45), math.radians(12), math.radians(-30))
    scene.collection.objects.link(sun)

    bpy.ops.mesh.primitive_plane_add(size=400, location=(0, 0, GROUND))
    ground = bpy.context.active_object
    gm = bpy.data.materials.new("Deck")
    gm.use_nodes = True
    gm.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.05, 0.05, 0.055, 1)
    gm.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.85
    ground.data.materials.append(gm)

    cam_data = bpy.data.cameras.new("Cam")
    cam = bpy.data.objects.new("Cam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    def set_loadout(on):
        for ob in bpy.data.collections["Loadout"].objects:
            ob.hide_render = not on

    def set_ground(on):
        ground.hide_render = not on

    # name, camera place, look at, lens, weapons, ground, orthographic scale (0 = perspective)
    shots = [
        ("01_front_quarter", (14.0, 17.0, 2.5), (0, 0.5, -0.3), 38, True, True, 0),
        ("02_rear_quarter", (-13.0, -17.0, 5.0), (0, -1.0, 0.0), 38, True, True, 0),
        ("03_side", (-40.0, 0.0, -0.4), (0, 0, -0.4), 0, True, True, 21),
        ("04_top", (0.0, 0.0, 40.0), None, 0, True, False, 25),
        ("05_front", (0.0, 40.0, -0.2), (0, 0, -0.2), 0, True, True, 15),
        ("06_underside_weapons", (8.5, 10.0, -1.6), (0, 0.0, -0.6), 30, True, True, 0),
        ("07_cockpit_close", (3.6, 9.0, 2.2), (0, 3.6, 0.6), 50, False, True, 0),
        ("08_clean_no_weapons", (-14.0, 15.0, 6.0), (0, 0.0, -0.2), 38, False, True, 0),
        ("09_back", (0.0, -40.0, 0.3), (0, 0, 0.3), 0, False, True, 15),
    ]
    want = os.environ.get("F18_SHOTS")
    for name, loc, target, lens, weap, gnd, ortho in shots:
        if want and name not in want.split(","):
            continue
        set_loadout(weap)
        set_ground(gnd)
        cam.location = loc
        if ortho:
            cam_data.type = "ORTHO"
            cam_data.ortho_scale = ortho
        else:
            cam_data.type = "PERSP"
            cam_data.lens = lens
        if target is None:
            cam.rotation_euler = (0, 0, math.radians(90))   # straight down, nose to the right
        else:
            look_at(cam, target)
        scene.render.filepath = os.path.join(OUT, name + ".jpg")
        bpy.ops.render.render(write_still=True)
        print("wrote", scene.render.filepath)


if __name__ == "__main__":
    main()
