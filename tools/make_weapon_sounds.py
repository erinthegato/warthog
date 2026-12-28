#!/usr/bin/env python3
"""Makes the weapon sounds from scratch with simple synths: noise, oscillators, envelopes and filters.

    python3 tools/make_weapon_sounds.py      (needs numpy and ffmpeg)

Writes snd/gun.ogg, gun_hit.ogg, rocket.ogg, missile.ogg, release.ogg and explosion.ogg
(22050 Hz mono Vorbis, like the game's other sounds). The random numbers are seeded, so running it
again makes the same sounds.
"""
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np

RATE = 22050
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "snd")
rng = np.random.default_rng(1977)


# ---------------------------------------------------------------- building blocks

def t_axis(seconds):
    return np.arange(int(seconds * RATE)) / RATE


def noise(n):
    return rng.uniform(-1, 1, n)


def brown(n):
    """deep rumbly noise"""
    x = np.cumsum(rng.uniform(-1, 1, n))
    x -= lowpass(x, 3)            # take out the slow wander
    return x / (np.max(np.abs(x)) + 1e-9)


def lowpass(x, cutoff):
    """one-pole low-pass; cutoff can be a number or one value per sample"""
    c = np.broadcast_to(np.asarray(cutoff, float), x.shape)
    a = 1 - np.exp(-2 * np.pi * c / RATE)
    y = np.empty_like(x)
    acc = 0.0
    for i in range(len(x)):
        acc += a[i] * (x[i] - acc)
        y[i] = acc
    return y


def highpass(x, cutoff):
    return x - lowpass(x, cutoff)


def bandpass(x, centre, q=2.0):
    """resonant band-pass (a biquad); centre can change per sample"""
    f = np.broadcast_to(np.asarray(centre, float), x.shape)
    y = np.empty_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(len(x)):
        w = 2 * np.pi * min(f[i], RATE * 0.45) / RATE
        al = np.sin(w) / (2 * q)
        cw = np.cos(w)
        a0 = 1 + al
        b0, b2 = al / a0, -al / a0
        a1, a2 = -2 * cw / a0, (1 - al) / a0
        yi = b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1 = x1, x[i]
        y2, y1 = y1, yi
        y[i] = yi
    return y


def env(t, attack, decay):
    """quick rise, then an exponential fall (decay = seconds to fall to about a third)"""
    e = np.exp(-np.maximum(t - attack, 0) / decay)
    if attack > 0:
        e = np.where(t < attack, t / attack, e)
    return e


def sweep(t, f0, f1, k):
    """a sine whose pitch slides from f0 toward f1"""
    f = f1 + (f0 - f1) * np.exp(-t / k)
    return np.sin(2 * np.pi * np.cumsum(f) / RATE)


def soft_clip(x, drive=1.0):
    return np.tanh(x * drive) / np.tanh(drive)


def finish(x, peak=0.9, fade_in=0.002, fade_out=0.03):
    x = x - np.mean(x)
    n = len(x)
    if fade_in:
        k = int(fade_in * RATE)
        x[:k] *= np.linspace(0, 1, k)
    if fade_out:
        k = int(fade_out * RATE)
        x[-k:] *= np.linspace(1, 0, k)
    return x / (np.max(np.abs(x)) + 1e-9) * peak


def save(name, x, loud_db):
    """loud_db: how loud on average (dB below full scale), to sit right next to the game's other sounds"""
    rms = np.sqrt(np.mean(x ** 2)) + 1e-9
    x = x * (10 ** (loud_db / 20) / rms)
    if np.max(np.abs(x)) > 0.97:
        x = soft_clip(x / 0.97, 1.0) * 0.97
    pcm = (np.clip(x, -1, 1) * 32000).astype(np.int16)
    with tempfile.TemporaryDirectory() as d:
        wav = os.path.join(d, name + ".wav")
        with wave.open(wav, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(pcm.tobytes())
        out = os.path.join(OUT, name + ".ogg")
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", wav, "-c:a", "libvorbis", "-q:a", "5", out], check=True)
    print(f"{name}.ogg  {len(x) / RATE:.2f} s")


# ---------------------------------------------------------------- the sounds

def gun():
    """GAU-8: about 65 rounds a second, so the shots blur into a deep buzzing BRRRT.
    One second with exactly 65 shots, and each shot's tail wraps round, so it loops without a click.
    A small speaker (the Vita's, a laptop's) plays almost nothing below 150 Hz, so besides the deep
    thump each round has a short mid-range bark, and the buzz has harmonics up into the kHz:
    that is what makes the gun cut through the engines."""
    n = RATE
    shots = 65
    out = np.zeros(n)
    t = t_axis(0.06)
    bark_rng = np.random.default_rng(65)      # its own numbers, so the other sounds keep theirs
    for k in range(shots):
        start = int(k * n / shots + rng.uniform(-6, 6)) % n
        e = env(t, 0.0006, 0.007)
        crack = noise(len(t)) * e
        thump = np.sin(2 * np.pi * (95 + rng.uniform(-6, 6)) * t) * env(t, 0.001, 0.012) * 1.0
        f = 240 + bark_rng.uniform(-15, 15)
        bark = sum(np.sin(2 * np.pi * f * h * t + h) / h for h in (1, 2, 3, 5)) * env(t, 0.0008, 0.006) * 1.3
        shot = crack * rng.uniform(0.8, 1.0) + thump + bark
        idx = (start + np.arange(len(t))) % n
        out[idx] += shot
    # the buzz: a hard-edged tone at the firing rate, shaped into a few mid-range bands
    tt = t_axis(1.0)
    saw = sum(np.sin(2 * np.pi * 65 * h * tt + 0.3 * h) / h ** 0.8 for h in range(1, 40))
    # filter two copies end to end and keep the second, so the filters have settled at the loop point
    two = np.concatenate([out, out])
    saw2 = np.concatenate([saw, saw])
    buzz = bandpass(saw2, 330, 1.2) + bandpass(saw2, 780, 1.5) * 0.7 + bandpass(saw2, 1600, 2.0) * 0.35
    two = lowpass(two, 3500) + buzz * 0.55 + lowpass(saw2, 160) * 0.5
    two = lowpass(two, 4500)
    out = soft_clip(two[n:], 1.6)
    return out - np.mean(out)


def gun_hit():
    """30 mm rounds landing: a ripple of sharp cracks over half a second, with a dull thud under them."""
    dur = 0.75
    n = int(dur * RATE)
    out = np.zeros(n)
    t = t_axis(0.12)
    for k in range(34):
        at = int(rng.uniform(0, 0.45) ** 1.3 * RATE / 0.45 ** 0.3)
        at = min(at, n - len(t))
        crack = bandpass(noise(len(t)), rng.uniform(900, 2200), 1.2) * env(t, 0.0005, 0.012) * 2.5
        pop = np.sin(2 * np.pi * rng.uniform(70, 110) * t) * env(t, 0.002, 0.03)
        out[at:at + len(t)] += (crack + pop) * rng.uniform(0.5, 1.0)
    tt = t_axis(dur)
    out += lowpass(brown(n), 300) * env(tt, 0.02, 0.18) * 0.6
    out = soft_clip(out, 1.5)
    return finish(out, 0.9)


def rocket():
    """a pair of rockets leaving the pod: a pop, then a hissing whoosh that falls away."""
    dur = 1.2
    tt = t_axis(dur)
    n = len(tt)
    out = np.zeros(n)
    for delay in (0.0, 0.07):          # two rockets, one just after the other
        d = int(delay * RATE)
        t = tt[:n - d]
        pop = noise(len(t)) * env(t, 0.0005, 0.015) * 1.5
        centre = 600 + 2400 * np.exp(-t / 0.25)
        whoosh = bandpass(noise(len(t)), centre, 1.4) * env(t, 0.01, 0.35) * 3
        roar = lowpass(noise(len(t)), 900) * env(t, 0.005, 0.25) * 1.2
        out[d:] += pop + whoosh + roar
    out = soft_clip(out, 1.3)
    return finish(out, 0.9, fade_out=0.08)


def missile():
    """a Maverick coming off the rail: a deep ignition thump, then a roaring motor that rushes away."""
    dur = 2.2
    t = t_axis(dur)
    n = len(t)
    thump = sweep(t, 120, 40, 0.05) * env(t, 0.002, 0.08) * 1.5
    crack = noise(n) * env(t, 0.0008, 0.02)
    motor_cut = 2600 * np.exp(-t / 0.7) + 350
    motor = lowpass(noise(n), motor_cut) * env(t, 0.04, 0.9) * 2.2
    rasp = bandpass(noise(n), 180 + 120 * np.exp(-t / 0.5), 3) * env(t, 0.05, 0.7) * 2.0
    out = soft_clip(thump + crack + motor + rasp, 1.2)
    return finish(out, 0.9, fade_out=0.3)


def release():
    """the bomb rack letting go: a heavy clunk with a short metal ring."""
    dur = 0.5
    t = t_axis(dur)
    n = len(t)
    clunk = np.sin(2 * np.pi * 85 * t) * env(t, 0.001, 0.035) * 1.6
    hit = bandpass(noise(n), 1400, 1.0) * env(t, 0.0005, 0.01) * 2
    ring = sum(np.sin(2 * np.pi * f * t + p) * env(t, 0.001, dcy) * a
               for f, p, dcy, a in ((523, 0.3, 0.09, 0.30), (1187, 1.1, 0.06, 0.22), (1904, 2.0, 0.04, 0.15), (2771, 0.7, 0.03, 0.10)))
    rattle = bandpass(noise(n), 3000, 2) * env(t - 0.06, 0.002, 0.02) * (t > 0.06) * 0.6
    out = soft_clip(clunk + hit + ring + rattle, 1.3)
    return finish(out, 0.85, fade_out=0.05)


def explosion():
    """a big bomb going off: a crack, a deep boom and a long rolling rumble."""
    dur = 3.0
    t = t_axis(dur)
    n = len(t)
    crack = lowpass(noise(n), 5000) * env(t, 0.0005, 0.03) * 1.6
    boom = sweep(t, 75, 28, 0.25) * env(t, 0.004, 0.45) * 1.8
    # the rumble: deep noise that swells and falls, with slow lumps in it
    lumps = 0.6 + 0.4 * lowpass(rng.uniform(-1, 1, n), 4) / 0.05
    lumps = np.clip(lumps, 0.2, 1.6)
    rumble = lowpass(brown(n), 450 * np.exp(-t / 1.2) + 90) * env(t, 0.03, 0.9) * lumps * 2.2
    debris = bandpass(noise(n), 700, 0.8) * env(t, 0.01, 0.25) * 0.8
    out = soft_clip(crack + boom + rumble + debris, 1.3)
    return finish(out, 0.95, fade_out=0.6)


def main():
    """python3 tools/make_weapon_sounds.py [names...]: only those are written (all are still made,
    in order, so each keeps its random numbers)"""
    only = set(sys.argv[1:])
    os.makedirs(OUT, exist_ok=True)
    # the gun is 3 dB louder than it first was (-8 to -5): its peaks are rounded off, so it is denser.
    # Since v0.72 its sound also has a mid-range bark and buzz, so it is far louder on small speakers.
    for name, fn, loud in (("gun", gun, -5), ("gun_hit", gun_hit, -17), ("rocket", rocket, -15),
                           ("missile", missile, -15), ("release", release, -19), ("explosion", explosion, -12)):
        x = fn()
        if not only or name in only:
            save(name, x, loud)


if __name__ == "__main__":
    sys.exit(main())
