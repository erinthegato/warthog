#!/usr/bin/env python3
"""Makes the extra flying sounds from scratch with simple synths (no recordings, no voice service).

    python3 tools/make_polish_sounds.py      (needs numpy and ffmpeg)

Writes, all 22050 Hz mono Vorbis like the game's other sounds:
  rush.ogg       air tearing past the canopy at high speed (loop)
  gear_air.ogg   the low roar of the wheels hanging out in the airflow (loop)
  hydraulic.ogg  the hydraulic pump whining while the gear moves (loop)
  gear_lock.ogg  the heavy clunk when the gear locks up or down
  radio.ogg      quiet radio hiss under a voice on the radio (loop)
  radio_on.ogg   the radio squelch opening: a click and a burst of static
  radio_off.ogg  the squelch closing: a short "kssht" tail
Uses the building blocks of make_weapon_sounds.py. The random numbers are seeded.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_weapon_sounds as ws  # noqa: E402

RATE = ws.RATE
rng = np.random.default_rng(1983)


def looped(make, seconds):
    """makes 2 lengths and keeps the second, so filters have settled and both ends match"""
    n = int(seconds * RATE)
    x = make(2 * n)
    return x[n:] - np.mean(x[n:])


def slow_wobble(n, rate_hz, depth, seed):
    """a gentle random swell, made from a few slow sines that fit the loop length"""
    r = np.random.default_rng(seed)
    t = np.arange(n) / RATE
    w = np.zeros(n)
    for k in range(1, 4):
        f = round(rate_hz * k * n / RATE) / (n / RATE)    # a whole number of cycles in the loop
        w += np.sin(2 * np.pi * f * t + r.uniform(0, 6.28)) / k
    return 1 + depth * w / np.max(np.abs(w))


def rush():
    """bright hissing noise with a soft whistle, swelling a little, 3 s loop"""
    def make(n):
        x = ws.noise(n)
        hiss = ws.highpass(ws.lowpass(x, 5200), 900)
        roar = ws.lowpass(ws.brown(n), 700) * 0.5
        whistle = ws.bandpass(ws.noise(n), 2300, q=9) * 0.6
        return (hiss + roar + whistle) * slow_wobble(n, 0.7, 0.25, 7)
    return looped(make, 3.0)


def gear_air():
    """deep rumble with a hollow tone from the wheel wells, 2 s loop"""
    def make(n):
        x = ws.lowpass(ws.brown(n), 260)
        hollow = ws.bandpass(ws.noise(n), 180, q=5) * 0.7
        flutter = 1 + 0.25 * np.sin(2 * np.pi * 11 * np.arange(n) / RATE)
        return (x + hollow) * flutter * slow_wobble(n, 1.0, 0.2, 11)
    return looped(make, 2.0)


def hydraulic():
    """an electric-hydraulic pump: a buzzy whine at 410 Hz with its overtones, plus fluid hiss.
    1 s loop, every tone a whole number of cycles so the loop joins up."""
    n = RATE
    t = ws.t_axis(1.0)
    f = 410
    whine = sum(np.sin(2 * np.pi * f * h * t + h) / h ** 1.1 for h in range(1, 9))
    ripple = 1 + 0.18 * np.sin(2 * np.pi * 37 * t)            # the pump's pistons
    hiss = ws.bandpass(np.concatenate([ws.noise(n), ws.noise(n)]), 3000, q=1.5)[n:] * 0.35
    out = ws.lowpass(np.concatenate([whine * ripple, whine * ripple]), 2600)[n:] * 0.5 + hiss
    return out - np.mean(out)


def gear_lock():
    """a big metal clunk: a low thump, a ringing knock and a rattle settling"""
    t = ws.t_axis(0.9)
    thump = ws.sweep(t, 120, 45, 0.05) * ws.env(t, 0.002, 0.09)
    knock = ws.bandpass(ws.noise(len(t)), 900, q=6) * ws.env(t, 0.0005, 0.03) * 1.6
    ring = (np.sin(2 * np.pi * 1730 * t) + 0.6 * np.sin(2 * np.pi * 2610 * t)) * ws.env(t, 0.001, 0.12) * 0.12
    rattle = ws.highpass(ws.noise(len(t)), 1500) * ws.env(t - 0.05, 0.01, 0.06) * (t > 0.05) * 0.25
    x = thump * 1.3 + knock + ring + rattle
    return ws.finish(ws.soft_clip(x, 1.5), fade_out=0.1)


def radio():
    """the quiet hiss of an open radio channel, thin like a headset, 2 s loop"""
    def make(n):
        x = ws.bandpass(ws.noise(n), 1800, q=0.8)
        crackle = np.zeros(n)
        pops = rng.integers(0, n, n // 900)
        crackle[pops] = rng.uniform(-1, 1, len(pops)) * 3
        crackle = ws.bandpass(crackle, 2500, q=2)
        return x + crackle
    return looped(make, 2.0)


def radio_on():
    """the squelch opening: a sharp click, then a short burst of static that settles to a hiss"""
    t = ws.t_axis(0.22)
    n = len(t)
    click = ws.bandpass(ws.noise(n), 2200, q=3) * ws.env(t, 0.0003, 0.004) * 3
    burst = ws.bandpass(ws.noise(n), 1700, q=0.9) * (0.25 + 0.75 * ws.env(t, 0.003, 0.05))
    beep = np.sin(2 * np.pi * 1250 * t) * ((t > 0.01) & (t < 0.07)) * 0.25
    return ws.finish(click + burst + beep, fade_out=0.04)


def radio_off():
    """the squelch closing: a rushing "kssht" that cuts off"""
    t = ws.t_axis(0.3)
    n = len(t)
    up = np.minimum(1, t / 0.03)
    shh = ws.bandpass(ws.noise(n), 2400, q=0.7) * up * ws.env(t, 0.0, 0.15)
    shh *= np.where(t > 0.24, np.exp(-(t - 0.24) / 0.008), 1)
    click = ws.bandpass(ws.noise(n), 1500, q=3) * np.exp(-np.abs(t - 0.245) / 0.002) * 1.5
    return ws.finish(shh * 1.4 + click, fade_out=0.01)


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("rush", rush(), -20)
    ws.save("gear_air", gear_air(), -18)
    ws.save("hydraulic", hydraulic(), -22)
    ws.save("gear_lock", gear_lock(), -14)
    ws.save("radio", radio(), -26)
    ws.save("radio_on", radio_on(), -18)
    ws.save("radio_off", radio_off(), -19)


if __name__ == "__main__":
    sys.exit(main())
