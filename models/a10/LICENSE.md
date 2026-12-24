# The A-10 model: credit and license

The A-10 in this folder, and the A-10 the game draws, is based on:

**"A-10 Thunderbolt II - Free"** by **bohmerang**
https://skfb.ly/oLXBn

licensed under **Creative Commons Attribution-NonCommercial-ShareAlike 4.0** (CC BY-NC-SA 4.0):
http://creativecommons.org/licenses/by-nc-sa/4.0/

## What was changed

The original was remade in a flat, low-poly style to run on the PS Vita, by
`tools/blender/convert_bohmerang_a10.py`:

- 47,944 triangles were cut to about 3,200 (the plane with its gear down). The fuselage, engines,
  gear pods, gun and canopy were rebuilt as plain 6- to 12-sided tubes that follow the
  original's outline slice by slice; the other parts were cut down. Small detail pieces and the
  cockpit interior were left out, the wheels were replaced with plain 8-sided ones, and the left
  side was made a mirror copy of the cut-down right side.
- The paint texture and its normal, metal and roughness maps are not used: the plane is one
  plain grey instead, with clear glass and black wheels and intakes. The wings are smooth shaded.
- The front (nose, cockpit area, gun bay and nose gear) was rebuilt as one smooth, smooth-shaded
  shape following the original outline; the small broken pieces under the nose were left out and
  the landing gear got plain new legs: a strut and fork for the nose wheel, and a strut, axle and
  brace for each main wheel, in place of the cut-down struts.
- The plane was split into its moving parts (flaps, ailerons, elevators, rudders, canopy, gun, gear),
  and the hardpoint points, hinges and lights were added.
- The weapons hung on the pylons are our own (made by `tools/blender/build_a10.py`), not part of
  bohmerang's model.

## What this license covers

These files are adapted from bohmerang's model, so they are shared under the same license,
CC BY-NC-SA 4.0:

- `models/a10/a10.blend`
- the A-10 parts in `src/a10_data.c` (made from `a10.blend` by `tools/blender/export_a10.py`)
- the preview pictures of the plane in `models/previews/`

That means: give credit as above, **don't use them to make money** (nothing that uses this model may be
sold), and share anything you make from them under the same license.

The rest of Warthog (the game's code, sounds and tools) is not covered by this license.

The original `A-10.blend` is not in this repository. To run the conversion again, download it from
the link above and put it at `models/a10/source/A-10.blend`.
