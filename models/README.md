# The A-10 model

`a10/a10.blend` is the A-10 the game draws, with its 11 weapon pylons (hardpoints) and the starter weapons.
It is based on "A-10 Thunderbolt II - Free" by bohmerang (https://skfb.ly/oLXBn), CC BY-NC-SA 4.0,
cut down for the PS Vita: see [a10/LICENSE.md](a10/LICENSE.md).
Open it in Blender (version 4.2 or newer) to look at it or change it.

![front](previews/a10_front_quarter.jpg)
![weapons underneath](previews/a10_underside_weapons.jpg)
![from above](previews/a10_top.jpg)
![the weapon set](previews/weapons.jpg)

## What is in the file

- **A10** collection: the plane, in parts that move on their own in the game:
  `A10_Body` (with the cockpit inside), `A10_Wing` (with the engines), `A10_Pylons`, `A10_Gun`,
  `A10_Flap_L/R`, `A10_Aileron_L/R`, `A10_Elevator`, `A10_Rudder_L/R`, `A10_Canopy` (the part that opens),
  `A10_Glass` (the windscreen), `A10_Gear`. Keep these names: the exporter looks for them.
- **Hardpoints**: `HP_01` to `HP_11`, the arrows under each pylon where a weapon hangs.
  Station 1 is the left wing tip, 6 is under the middle of the body, 11 is the right wing tip.
  Each has a `store` property (in the Object properties, Custom Properties) that says what hangs there
  when the game starts: `MK82`, `GBU12`, `AGM65`, `LAU68`, `AIM9X2`, `ECM`, `TGP`, or empty.
- **Weapons**: one object per weapon. Its origin (the orange dot) is the point that hangs on the pylon.
  Properties: `store_id`, `short_name`, `full_name`, `mass_kg`.
- **Loadout preview**: copies of the weapons on the pylons, only so you can see the loadout in Blender.
- **Hinges and lights**: the points the moving parts turn about, and where the outside lights are.

Blender's axes here: X is right, Y is forward (the nose), Z is up. One unit is one metre.

The plane is one uniform grey, no texture: it uses the material `LP Grey`, with `LP Black` for
the wheels, the engine intakes and the cockpit under the canopy, and `LP Glass` (clear) for the
canopy and windscreen. Each material's `game_colour` property is the colour the game draws (for
the glass, the faint shine the game adds on top of what is behind it). Most faces are flat, so
each face is one shade in the game too; the wings, flaps and ailerons are smooth. The weapons use plain
colours as well.

## Putting your changes in the game

After you save the .blend, run this from the repository folder:

    blender --background models/a10/a10.blend --python tools/blender/export_a10.py

It writes `src/a10_data.c` and `src/a10_data.h` and prints how many triangles each part has.
(A part with a `game_texture` material would also write the paint the game loads, `tex/a10_skin.bin`.)
Keep the whole plane under about 4,000 triangles so it runs well on the Vita; it has about 3,200. The front (nose, cockpit area, gun bay and nose gear) was rebuilt as one smooth shape, and all three wheels have plain new legs.

### The PC's finer A-10

The PC version draws a higher-detail copy of the same plane for planes close to the camera:

    blender --background --python tools/blender/make_a10_pc.py -- --previews

It smooths every part with a subdivision surface (sharp edges stay sharp), builds round wheels, the GAU-8's
seven barrels, engine fans and antennas, smooths the weapons, and writes `src/pc/a10_pc_data.c`
(about 24,000 triangles for the plane; flat stretches are merged back so laptops keep up). Only the PC build uses that file; the Vita keeps `src/a10_data.c`.
Run it again after changing `a10/a10.blend` and running `export_a10.py`. Its pictures are in `previews/pc/`.
It is bohmerang's model too, under the same licence.

To render the preview pictures again:

    blender --background models/a10/a10.blend --python tools/blender/render_previews.py

## Making it again from bohmerang's original

`tools/blender/convert_bohmerang_a10.py` made `a10/a10.blend` from the original `A-10.blend`
(not in this repository: download it from the link above and put it at `models/a10/source/A-10.blend`).
It splits off the moving parts, paints the pieces (grey, with clear glass and black wheels and intakes), smooths the wings, and makes the low-poly shapes:
the fuselage, engines, gear pods, gun and canopy become 6- to 12-sided tubes that follow the
original's outline slice by slice, and the rest is cut down part by part. It adds the hardpoints and
weapons. Running it again overwrites `a10/a10.blend`.

`tools/blender/build_a10.py` made the first, all-made-by-script A-10; the converter still uses its weapons.

(If you don't have Blender, `pip install bpy` gives you Blender as a Python module, and the scripts
work the same with `python tools/blender/<script>.py`.)
