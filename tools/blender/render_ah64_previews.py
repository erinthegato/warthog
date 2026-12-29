"""render_ah64_previews.py - pictures of models/ah64/ah64.blend (or AH64_BLEND) into AH64_PREVIEWS
(default models/previews/ah64). AH64_SAMPLES sets the quality, AH64_SHOTS a comma list of shot names.
    python -I tools/blender/render_ah64_previews.py
"""
import math
import os

import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
OUT = os.environ.get("AH64_PREVIEWS") or os.path.join(REPO, "models", "previews", "ah64")
BLEND = os.environ.get("AH64_BLEND") or os.path.join(REPO, "models", "ah64", "ah64.blend")
GROUND = -1.95


def look_at(cam, target):
    d = Vector(target) - cam.location
    cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()


def main():
    bpy.ops.wm.open_mainfile(filepath=BLEND)
    scene = bpy.context.scene
    os.makedirs(OUT, exist_ok=True)
    # sit it on its wheels the way it parks: a little nose-up about the main wheels' contact line
    cm, ct = bpy.data.objects.get("Contact_Main"), bpy.data.objects.get("Contact_Tail")
    if cm and ct:
        a = cm.location, ct.location
        pitch = math.atan2(a[1].z - a[0].z, a[0].y - a[1].y)
        piv = a[0].copy()
        M = Matrix.Translation(piv) @ Matrix.Rotation(pitch, 4, "X") @ Matrix.Translation(-piv)
        for ob in list(bpy.data.objects):
            if ob.parent is None:
                ob.matrix_world = M @ ob.matrix_world
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = int(os.environ.get("AH64_SAMPLES", "48"))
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
        ("01_front_quarter", (13.0, 15.0, 3.0), (0, -0.5, 0.2), 30, True, True, 0),
        ("02_rear_quarter", (-13.0, -19.0, 5.5), (0, -2.0, 0.4), 32, True, True, 0),
        ("03_side", (-40.0, 0.0, 0.3), (0, -2.0, 0.3), 0, True, True, 19.5),
        ("04_top", (0.0, -1.5, 40.0), None, 0, True, False, 19),
        ("05_front", (0.0, 40.0, 0.3), (0, 0, 0.3), 0, True, True, 15.5),
        ("06_underside_weapons", (6.5, 8.5, -1.3), (0, 0.5, -0.4), 30, True, True, 0),
        ("07_cockpit_close", (3.4, 6.8, 1.6), (0, 2.6, 0.5), 45, False, True, 0),
        ("08_tail_rotor", (-6.0, -12.0, 2.5), (-0.3, -9.0, 1.3), 40, False, True, 0),
        ("09_back", (0.0, -40.0, 0.4), (0, 0, 0.4), 0, False, True, 15.5),
    ]
    want = os.environ.get("AH64_SHOTS")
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
