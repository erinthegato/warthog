# The A-10 model: credit and license

The A-10 in this folder, and the A-10 the game draws, is based on:

**"A-10 Thunderbolt II - Free"** by **bohmerang**
https://skfb.ly/oLXBn

licensed under **Creative Commons Attribution-NonCommercial-ShareAlike 4.0** (CC BY-NC-SA 4.0):
http://creativecommons.org/licenses/by-nc-sa/4.0/

## What was changed

The original was cut down to run on the PS Vita:

- 47,944 triangles were cut to about 3,900 (the plane with its gear down), by
  `tools/blender/convert_bohmerang_a10.py`. Small detail pieces were left out, the wheels were
  replaced with plain 12-sided ones, and the left side was made a mirror copy of the cut-down right side.
- The 4096 x 4096 paint texture was shrunk to 512 x 512 (`a10_skin_512.png`). The normal, metal and
  roughness maps are not used.
- The plane was split into its moving parts (flaps, ailerons, elevators, rudders, canopy, gun, gear),
  and the hardpoint points, hinges and lights were added.
- The weapons hung on the pylons are our own (made by `tools/blender/build_a10.py`), not part of
  bohmerang's model.

## What this license covers

These files are adapted from bohmerang's model, so they are shared under the same license,
CC BY-NC-SA 4.0:

- `models/a10/a10.blend` and `models/a10/a10_skin_512.png`
- the A-10 parts in `src/a10_data.c` (made from `a10.blend` by `tools/blender/export_a10.py`)
- `tex/a10_skin.bin` (the paint, as the game loads it)
- the preview pictures of the plane in `models/previews/`

That means: give credit as above, **don't use them to make money** (nothing that uses this model may be
sold), and share anything you make from them under the same license.

The rest of Warthog (the game's code, sounds and tools) is not covered by this license.

The original `A-10.blend` is not in this repository. To run the conversion again, download it from
the link above and put it at `models/a10/source/A-10.blend`.
