#!/usr/bin/env python3
"""Makes the ground sounds from scratch with simple synths (no recordings, no voice service).

    python3 tools/make_ground_sounds.py      (needs numpy and ffmpeg)

Writes snd/car.ogg: the base pickup's small diesel at idle, one second that loops without a click.
The game plays it faster as the engine revs. Uses the building blocks of make_weapon_sounds.py.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_weapon_sounds as ws  # noqa: E402

RATE = ws.RATE
rng = np.random.default_rng(4242)


def car():
    """four cylinders at idle: 30 firing pulses a second, each a dull knock with a little rattle.
    Every partial is a whole number of cycles in the one second, so the loop joins up."""
    n = RATE
    t = ws.t_axis(1.0)
    fire = 30
    out = np.zeros(n)
    pulse_t = ws.t_axis(0.03)
    for k in range(fire):
        start = int(k * n / fire + rng.uniform(-20, 20)) % n
        knock = np.sin(2 * np.pi * 62 * pulse_t) * ws.env(pulse_t, 0.001, 0.008)
        clatter = rng.uniform(-1, 1, len(pulse_t)) * ws.env(pulse_t, 0.0005, 0.004) * 0.35
        idx = (start + np.arange(len(pulse_t))) % n
        out[idx] += (knock + clatter) * rng.uniform(0.85, 1.0)
    body = sum(np.sin(2 * np.pi * fire * h * t + h * 0.7) / h ** 1.3 for h in range(1, 8))
    two = np.concatenate([out, out]) + np.concatenate([body, body]) * 0.5
    two = ws.lowpass(two, 1400)
    out = ws.soft_clip(two[n:] * 1.4, 1.2)
    return out - np.mean(out)


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("car", car(), -16)


if __name__ == "__main__":
    sys.exit(main())
