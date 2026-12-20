# The A-10 model

`a10.blend` is the A-10 the game draws, with its 11 weapon pylons (hardpoints) and the starter weapons.
Open it in Blender (version 4.2 or newer) to look at it or change it.

![front](previews/a10_front_quarter.jpg)
![weapons underneath](previews/a10_underside_weapons.jpg)
![the weapon set](previews/weapons.jpg)

## What is in the file

- **A10** collection: the plane, in parts that move on their own in the game:
  `A10_Body`, `A10_Wing`, `A10_Pylons`, `A10_Gun` (the GAU-8's 7 barrels), `A10_Flap_L/R`,
  `A10_Aileron_L/R`, `A10_Elevator`, `A10_Rudder_L/R`, `A10_Canopy`, `A10_Gear`.
  Keep these names: the exporter looks for them.
- **Hardpoints**: `HP_01` to `HP_11`, the arrows under each pylon where a weapon hangs.
  Station 1 is the left wing tip, 6 is under the middle of the body, 11 is the right wing tip.
  Each has a `store` property (in the Object properties, Custom Properties) that says what hangs there
  when the game starts: `MK82`, `GBU12`, `AGM65`, `LAU68`, `AIM9X2`, `ECM`, `TGP`, or empty.
- **Weapons**: one object per weapon. Its origin (the orange dot) is the point that hangs on the pylon.
  Properties: `store_id`, `short_name`, `full_name`, `mass_kg`.
- **Loadout preview**: copies of the weapons on the pylons, only so you can see the loadout in Blender.
- **Hinges and lights**: the points the moving parts turn about, and where the outside lights are.

Blender's axes here: X is right, Y is forward (the nose), Z is up. One unit is one metre.
Colours come from the materials, so give new faces one of the existing materials (or a new material
with a plain colour). Smooth faces are drawn smooth in the game, flat faces are drawn flat.

## Putting your changes in the game

After you save the .blend, run this from the repository folder:

    blender --background models/a10.blend --python tools/blender/export_a10.py

It writes `src/a10_data.c` and `src/a10_data.h` and prints how many triangles each part has.
Keep the whole plane near 2,500 triangles so it runs well on the Vita.

To render the preview pictures again:

    blender --background models/a10.blend --python tools/blender/render_previews.py

`tools/blender/build_a10.py` is the script that made the model from scratch. Running it again
overwrites `a10.blend`, so only use it if you want to start over.

(If you don't have Blender, `pip install bpy` gives you Blender as a Python module, and
`python tools/blender/export_a10.py` works the same.)
