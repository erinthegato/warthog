#!/usr/bin/env python3
"""Makes the radio voices from scratch with a simple speech-like synth (no recordings, no AI voice service).

    python3 tools/make_radio_voices.py      (needs numpy and ffmpeg)

The voices are not real words: they are made-up syllables with the pitch, rhythm and vowel sounds of
someone talking, squeezed through a radio, so they sound like radio chatter under the text that the
game shows on the radio box. Writes, all 22050 Hz mono Vorbis loops like the game's other sounds:
  voice_calm.ogg     a steady, even voice (the tower, the tanker, your wingman)
  voice_urgent.ogg   a quick, clipped voice with noise behind it (the JTAC on the ground, the helicopters)
  voice_deep.ogg     a low, smooth voice (Magic, the AWACS, and you)
The game plays one of them while a message is being spoken, at a pitch that suits who is talking.
Uses the building blocks of make_weapon_sounds.py. The random numbers are seeded.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_weapon_sounds as ws  # noqa: E402

RATE = ws.RATE
rng = np.random.default_rng(4410)

# vowel sounds as their first three formants (Hz), roughly an adult speaker's
VOWELS = [
    (730, 1090, 2440),   # "ah"
    (530, 1840, 2480),   # "eh"
    (270, 2290, 3010),   # "ee"
    (570, 840, 2410),    # "aw"
    (300, 870, 2240),    # "oo"
    (660, 1720, 2410),   # "a" as in cat
    (490, 1350, 1690),   # "er"
    (440, 1020, 2240),   # "uh"
]


def babble(seconds, f0, syl=(0.09, 0.2), word_gap=0.35, pause=(0.12, 0.3), lilt=0.12):
    """made-up talking: a voice buzz shaped by sliding vowel formants, with consonant hisses and taps.
    f0 the voice's pitch (Hz); syl the shortest and longest syllable; word_gap the chance of a short
    break after a syllable; lilt how much the pitch rises and falls."""
    n = int(seconds * RATE)
    f1 = np.zeros(n)
    f2 = np.zeros(n)
    f3 = np.zeros(n)
    amp = np.zeros(n)
    pitch = np.zeros(n)
    hiss = np.zeros(n)     # where the s, sh and f sounds go
    tap = np.zeros(n)      # where the t, k and p sounds go
    i = int(0.08 * RATE)
    phrase_pos = 0.0
    while i < n - int(0.25 * RATE):
        d = int(rng.uniform(*syl) * RATE)
        v = VOWELS[rng.integers(len(VOWELS))]
        j = min(i + d, n)
        f1[i:j], f2[i:j], f3[i:j] = v
        # loud in the middle of the syllable, quick to start and stop
        k = np.arange(j - i) / max(j - i - 1, 1)
        amp[i:j] = np.clip(np.minimum(k / 0.15, (1 - k) / 0.3), 0, 1) * rng.uniform(0.65, 1.0)
        # the pitch drifts up through a phrase and falls at its end
        pitch[i:j] = f0 * (1 + lilt * np.sin(phrase_pos * 1.7) + rng.uniform(-0.04, 0.04))
        phrase_pos += 1
        # a consonant in front of some syllables
        c = rng.random()
        if c < 0.3:
            h = int(rng.uniform(0.03, 0.07) * RATE)
            hiss[max(i - h, 0):i] = rng.uniform(0.4, 0.9)
        elif c < 0.55:
            tap[i:min(i + int(0.012 * RATE), n)] = rng.uniform(0.6, 1.0)
        i = j
        r = rng.random()
        if r < word_gap:
            i += int(rng.uniform(0.03, 0.09) * RATE)
        if r < 0.07:   # the end of a sentence: the pitch falls and there is a pause
            if i > 0:
                pitch[max(i - d, 0):i] *= 0.85
            i += int(rng.uniform(*pause) * RATE)
            phrase_pos = 0.0
    pitch[pitch == 0] = f0
    # smooth the slides between vowels and the pitch, the way a mouth moves
    for a in (f1, f2, f3):
        a[a == 0] = 500
    f1, f2, f3 = (ws.lowpass(a, 30) for a in (f1, f2, f3))
    pitch = ws.lowpass(pitch, 12)
    amp = ws.lowpass(amp, 60)
    # the voice buzz: a saw wave at the voice's pitch, a little rough
    ph = np.cumsum(pitch * (1 + 0.01 * ws.lowpass(rng.uniform(-1, 1, n), 40))) / RATE
    buzz = 2 * (ph % 1.0) - 1
    buzz = ws.lowpass(buzz, 3500) + ws.noise(n) * 0.03
    voice = (ws.bandpass(buzz, f1, q=5) * 1.0 + ws.bandpass(buzz, f2, q=7) * 0.6
             + ws.bandpass(buzz, f3, q=8) * 0.3) * amp
    cons = ws.bandpass(ws.noise(n), 4200, q=1.2) * ws.lowpass(hiss, 200) * 0.25
    cons += ws.bandpass(ws.noise(n), 1800, q=1) * ws.lowpass(tap, 400) * 0.5
    return voice + cons


def radio(x, low=380, high=2700, drive=2.5):
    """squeeze it into a radio: only the middle of the sound, a bit overdriven"""
    y = x
    for _ in range(3):
        y = ws.highpass(y, low)
    for _ in range(3):
        y = ws.lowpass(y, high)
    y = ws.soft_clip(y / (np.max(np.abs(y)) + 1e-9), drive)
    # the overdrive adds some fizz on top: a radio's small speaker loses most of it again
    return ws.lowpass(ws.lowpass(y, high * 1.4), high * 1.4)


def loop_ends(x, k=0.04):
    """fade both ends to nothing so the loop has no click (the voice starts and ends between words)"""
    m = int(k * RATE)
    x = x - np.mean(x)
    x[:m] *= np.linspace(0, 1, m)
    x[-m:] *= np.linspace(1, 0, m)
    return x


def calm():
    return loop_ends(radio(babble(4.0, 118, syl=(0.1, 0.21), word_gap=0.35, lilt=0.1)))


def urgent():
    """quick and clipped, a little higher, with the noise of a battle behind it"""
    n = int(4.0 * RATE)
    v = babble(4.0, 142, syl=(0.07, 0.15), word_gap=0.2, pause=(0.08, 0.16), lilt=0.16)
    t = np.arange(n) / RATE
    rumble = ws.lowpass(ws.brown(n), 300) * 0.25
    for s in rng.uniform(0.2, 3.8, 5):   # a few distant thumps
        rumble += ws.lowpass(ws.noise(n), 250) * ws.env(np.maximum(t - s, 0), 0.005, 0.12) * (t >= s) * 1.2
    v = v / (np.max(np.abs(v)) + 1e-9) + rumble * 0.3
    return loop_ends(radio(v, drive=3.5))


def deep():
    """low and smooth, like a controller on a big, clean radio"""
    return loop_ends(radio(babble(4.0, 96, syl=(0.11, 0.22), word_gap=0.4, lilt=0.07), low=300, high=3000, drive=1.8))


def main():
    os.makedirs(ws.OUT, exist_ok=True)
    ws.save("voice_calm", calm(), -17)
    ws.save("voice_urgent", urgent(), -16)
    ws.save("voice_deep", deep(), -17)


if __name__ == "__main__":
    main()
