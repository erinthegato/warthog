#!/usr/bin/env python3
"""Makes the ground crew's sound from scratch with simple synths.

    python3 tools/make_crew_sounds.py      (needs numpy and ffmpeg)

Writes snd/pump.ogg, 22050 Hz mono Vorbis like the game's other sounds: the fuel truck's pump
humming while fuel rushes down the hose, two seconds that loop without a click.
(The truck's engine uses car.ogg played slower, the cart's lift uses hydraulic.ogg.)
Uses the building blocks of make_weapon_sounds.py. The random numbers are seeded.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_weapon_sounds as ws  # noqa: E402

RATE = ws.RATE


def looped(make, seconds):
    """makes 2 lengths and keeps the second, so filters have settled and both ends match"""
    n = int(seconds * RATE)
    x = make(2 * n)
    return x[n:] - np.mean(x[n:])


def pump():
    """an electric motor hum with its harmonics, a little wobble, and the hiss of fuel flowing"""
    def make(n):
        t = np.arange(n) / RATE
        hum = np.zeros(n)
        for k, a in ((1, 0.5), (2, 0.35), (3, 0.18), (5, 0.08)):
            hum += np.sin(2 * np.pi * 100 * k * t) * a     # 100 Hz: whole cycles in the loop
        hum *= 0.85 + 0.15 * np.sin(2 * np.pi * 4 * t)
        whine = np.sin(2 * np.pi * 1300 * t) * 0.05
        flow = ws.bandpass(ws.noise(n), 700, q=0.7) * 0.9 + ws.lowpass(ws.brown(n), 200) * 0.6
        gurgle = ws.bandpass(ws.noise(n), 260, q=4) * (0.6 + 0.4 * np.sin(2 * np.pi * 3 * t)) * 0.7
        return ws.soft_clip(hum * 0.6 + whine + flow + gurgle, 1.3)
    return looped(make, 2.0)


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("pump", pump(), -20)


if __name__ == "__main__":
    main()
