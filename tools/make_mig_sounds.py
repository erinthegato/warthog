#!/usr/bin/env python3
"""Makes the enemy jet and AIM-9 sounds from scratch with simple synths.

    python3 tools/make_mig_sounds.py      (needs numpy and ffmpeg)

Writes, all 22050 Hz mono Vorbis like the game's other sounds:
  mig.ogg      an enemy fighter's jet engine roaring past (loop)
  growl.ogg    the AIM-9's seeker searching: a low buzzing growl (loop)
  tone.ogg     the AIM-9's seeker locked on: a high steady tone (loop)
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


def mig():
    """a fighter's afterburning roar with a turbine whine on top, 2 s loop"""
    def make(n):
        t = np.arange(n) / RATE
        roar = ws.lowpass(ws.brown(n), 500) * 1.6 + ws.bandpass(ws.noise(n), 1100, q=0.7) * 0.9
        crackle = ws.bandpass(ws.noise(n), 2500, q=1) * (0.6 + 0.4 * np.sin(2 * np.pi * 7 * t))
        whine = np.sin(2 * np.pi * 3150 * t) * 0.06 + np.sin(2 * np.pi * 4720 * t) * 0.03
        return ws.soft_clip(roar + crackle * 0.5 + whine, 1.4)
    return looped(make, 2.0)


def growl():
    """the seeker's growl: a buzzy low note warbling a little, 1 s loop"""
    def make(n):
        t = np.arange(n) / RATE
        f = 420 + 25 * np.sin(2 * np.pi * 6 * t)
        ph = 2 * np.pi * np.cumsum(f) / RATE
        buzz = np.sign(np.sin(ph)) * 0.35 + np.sin(ph * 2) * 0.2
        return ws.lowpass(buzz, 2200) + ws.lowpass(ws.noise(n), 1200) * 0.05
    return looped(make, 1.0)


def tone():
    """locked on: a clean, high, steady tone, 1 s loop (1200 Hz fits a whole number of waves)"""
    t = np.arange(RATE) / RATE
    return np.sin(2 * np.pi * 1200 * t) * 0.6 + np.sin(2 * np.pi * 2400 * t) * 0.12


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("mig", mig(), -15)
    ws.save("growl", growl(), -20)
    ws.save("tone", tone(), -21)


if __name__ == "__main__":
    main()
