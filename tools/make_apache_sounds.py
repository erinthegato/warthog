#!/usr/bin/env python3
"""Makes the AH-64D Apache's sounds from scratch with simple synths (no recordings, no voices).

    python3 tools/make_apache_sounds.py      (needs numpy and ffmpeg)

Writes, all 22050 Hz mono Vorbis like the game's other sounds:
  ah_rotor.ogg   inside the Apache: four blades slapping about 19 times a second, the two
                 turbines' whine and the gearbox's hum (loop)
  chaingun.ogg   the M230 30 mm chain gun: a slow, heavy thump-thump-thump, about 10 rounds
                 a second (loop)
  hellfire.ogg   a Hellfire leaving its rail: a pop, then a sharp rushing roar that fades away
Uses the building blocks of make_weapon_sounds.py. The random numbers are seeded.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_weapon_sounds as ws  # noqa: E402

RATE = ws.RATE
rng = np.random.default_rng(6464)


def looped(make, seconds):
    """makes 2 lengths and keeps the second, so filters have settled and both ends match"""
    n = int(seconds * RATE)
    x = make(2 * n)
    return x[n:] - np.mean(x[n:])


def ah_rotor():
    """2 s loop. Four blades at 4.875 turns a second pass overhead 19.5 times a second (39 per loop),
    each a short low slap; the whines are whole numbers of cycles per loop, so the loop has no click."""
    def make(n):
        t = np.arange(n) / RATE
        bps = 19.5
        phase = (t * bps) % 1.0
        thump = np.exp(-phase / 0.028)
        # every other blade a touch louder, as the real ones never match exactly
        accent = 1.0 + 0.18 * np.sign(np.sin(np.pi * t * bps))
        slap = ws.lowpass(ws.noise(n), 520) * thump * accent * 2.4
        body = ws.lowpass(ws.brown(n), 95) * (0.7 + 0.3 * thump)
        # the turbines (a rising, airy whine) and the main gearbox (a steady hum with an edge)
        turb = (np.sin(2 * np.pi * 2210 * t) * 0.05 + np.sin(2 * np.pi * 4420 * t) * 0.02
                + ws.bandpass(ws.noise(n), 3300, q=4) * 0.07)
        gear = sum(np.sin(2 * np.pi * f * t) * a for f, a in ((390, 0.06), (780, 0.035), (1170, 0.02)))
        hiss = ws.highpass(ws.noise(n), 2500) * 0.03
        return ws.soft_clip(slap + body + turb + gear + hiss, 1.25)
    return looped(make, 2.0)


def chaingun():
    """the M230: about 625 rounds a minute, so each shot stands on its own: 26 shots in a 2.5 s loop.
    Each round is a deep boom, a sharp crack and the bolt's metal clank. As with the A-10's gun, a
    mid-range bark carries it through small speakers that play nothing deep."""
    n = int(2.5 * RATE)
    shots = 26
    out = np.zeros(n)
    t = ws.t_axis(0.22)
    for k in range(shots):
        start = int(k * n / shots + rng.uniform(-30, 30)) % n
        crack = ws.noise(len(t)) * ws.env(t, 0.0005, 0.006) * 1.2
        boom = ws.sweep(t, 150 + rng.uniform(-10, 10), 60, 0.03) * ws.env(t, 0.001, 0.05) * 1.6
        f = 300 + rng.uniform(-20, 20)
        bark = sum(np.sin(2 * np.pi * f * h * t + h) / h for h in (1, 2, 3, 4)) * ws.env(t, 0.001, 0.018) * 1.1
        tc = np.maximum(t - 0.045, 0)
        clank = ws.bandpass(ws.noise(len(t)), 2300, q=6) * np.where(t < 0.045, 0, np.exp(-tc / 0.012)) * 1.5
        tail = ws.lowpass(ws.noise(len(t)), 700) * ws.env(t, 0.003, 0.07) * 0.5
        shot = crack + boom + bark + clank + tail
        idx = (start + np.arange(len(t))) % n
        out[idx] += shot * rng.uniform(0.85, 1.0)
    two = np.concatenate([out, out])
    two = ws.lowpass(two, 5000)
    out = ws.soft_clip(two[n:], 1.5)
    return out - np.mean(out)


def hellfire():
    """the rail's latch pops, the motor lights with a crack, and a hissing roar rushes off ahead"""
    t = ws.t_axis(2.0)
    n = len(t)
    pop = ws.sweep(t, 220, 80, 0.02) * ws.env(t, 0.0005, 0.03)
    tl = np.maximum(t - 0.06, 0)
    light = np.where(t < 0.06, 0, 1.0)
    crack = ws.noise(n) * light * np.exp(-tl / 0.025) * 1.4
    roar_cut = 4200 * np.exp(-tl / 0.45) + 500
    roar = ws.lowpass(ws.noise(n), roar_cut) * light * np.minimum(tl / 0.02, 1) * np.exp(-tl / 0.6) * 2.4
    hiss = ws.bandpass(ws.noise(n), 2600 * np.exp(-tl / 0.8) + 900, q=1.5) * light * np.exp(-tl / 0.5) * 1.2
    thump = ws.sweep(t, 110, 45, 0.06) * light * np.exp(-tl / 0.12) * 1.2
    out = ws.soft_clip(pop * 0.8 + crack + roar + hiss + thump, 1.3)
    return ws.finish(out, 0.9, fade_out=0.4)


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("ah_rotor", ah_rotor(), -17)
    ws.save("chaingun", chaingun(), -12)
    ws.save("hellfire", hellfire(), -13)


if __name__ == "__main__":
    main()
