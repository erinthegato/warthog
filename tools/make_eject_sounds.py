#!/usr/bin/env python3
"""Makes the ejection and crash landing sounds from scratch with simple synths.

    python3 tools/make_eject_sounds.py      (needs numpy and ffmpeg)

Writes, all 22050 Hz mono Vorbis like the game's other sounds:
  scrape.ogg   metal grinding along the runway in a belly landing (loop)
  rotor.ogg    a rescue helicopter's blades thumping (loop)
  eject.ogg    the canopy blowing off, then the seat's rocket roaring away
  chute.ogg    the parachute snapping open: a whoosh and a cloth crack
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


def scrape():
    """a harsh grinding hiss with screeches that come and go, 2 s loop"""
    def make(n):
        t = np.arange(n) / RATE
        grind = ws.bandpass(ws.noise(n), 1400, q=1.5)
        rumble = ws.lowpass(ws.brown(n), 180) * 1.2
        # metal squeals: a few tones that wander, swelling at whole-loop rates
        sq = np.zeros(n)
        for f, rate, ph in ((2900, 1.0, 0.3), (4100, 1.5, 2.1), (3300, 2.5, 4.0)):
            wob = 0.5 + 0.5 * np.sin(2 * np.pi * rate * t + ph)
            sq += np.sin(2 * np.pi * (f * t + 30 * np.sin(2 * np.pi * 3 * t + ph))) * wob ** 3 * 0.18
        crackle = ws.highpass(ws.noise(n), 3000) * (np.random.default_rng(5).random(n) > 0.995) * 3
        return ws.soft_clip(grind * 1.4 + rumble + sq + crackle, 1.6)
    return looped(make, 2.0)


def rotor():
    """the blade slap: two blades at about 5 turns a second makes 10.5 thumps a second, 2 s loop"""
    def make(n):
        t = np.arange(n) / RATE
        bps = 10.5
        phase = (t * bps) % 1.0
        thump = np.exp(-phase / 0.035)
        slap = ws.lowpass(ws.noise(n), 900) * thump * 2.2
        body = ws.lowpass(ws.brown(n), 120) * (0.6 + 0.4 * thump)
        whine = np.sin(2 * np.pi * 1840 * t) * 0.04 + ws.bandpass(ws.noise(n), 6000, q=3) * 0.08
        return ws.soft_clip(slap + body + whine, 1.3)
    return looped(make, 2.0)


def eject():
    """a sharp bang (the canopy charges), a beat, then the rocket's roar fading as it climbs away"""
    t = ws.t_axis(2.4)
    n = len(t)
    bang = (ws.lowpass(ws.noise(n), 2500) + ws.sweep(t, 140, 45, 0.08) * 0.8) * ws.env(t, 0.001, 0.09)
    tr = np.maximum(t - 0.18, 0)
    roar_env = np.where(t < 0.18, 0, np.minimum(tr / 0.03, 1) * np.exp(-tr / 0.55))
    roar = (ws.bandpass(ws.noise(n), 900 - 400 * np.minimum(tr, 1), q=0.8) * 1.3 + ws.lowpass(ws.brown(n), 300)) * roar_env
    wind = ws.highpass(ws.lowpass(ws.noise(n), 3000), 500) * ws.env(t, 0.25, 1.0) * 0.35
    return ws.finish(ws.soft_clip(bang * 1.6 + roar + wind, 1.5), fade_out=0.3)


def chute():
    """the pack whooshing out, then the canopy filling with a loud crack and a flutter"""
    t = ws.t_axis(1.6)
    n = len(t)
    whoosh = ws.bandpass(ws.noise(n), 400 + 2200 * np.minimum(t / 0.5, 1), q=1.2) * np.where(t < 0.55, t / 0.55, np.exp(-(t - 0.55) / 0.05))
    tc = np.maximum(t - 0.55, 0)
    crack = ws.lowpass(ws.noise(n), 1800) * np.where(t < 0.55, 0, np.exp(-tc / 0.05)) * 2.0
    boom = ws.sweep(t, 90, 50, 0.1) * np.where(t < 0.55, 0, np.exp(-tc / 0.15))
    flutter = ws.bandpass(ws.noise(n), 700, q=2) * (0.5 + 0.5 * np.sin(2 * np.pi * 14 * t)) * np.where(t < 0.6, 0, np.exp(-(t - 0.6) / 0.4)) * 0.6
    return ws.finish(ws.soft_clip(whoosh + crack + boom + flutter, 1.4), fade_out=0.2)


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("scrape", scrape(), -16)
    ws.save("rotor", rotor(), -18)
    ws.save("eject", eject(), -13)
    ws.save("chute", chute(), -15)


if __name__ == "__main__":
    main()
