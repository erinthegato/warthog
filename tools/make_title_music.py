#!/usr/bin/env python3
"""Makes the main menu's music from scratch with simple synths: a tense, tactical loop.

    python3 tools/make_title_music.py      (needs numpy and ffmpeg)

Writes snd/music_title.ogg (44100 Hz stereo Vorbis). D minor, 100 beats a minute, 32 bars
(76.8 seconds) that loop without a seam: every note and the echo that rings after it wrap round
from the end to the start. The random numbers are seeded, so running it again makes the same music.

The parts: a low drone and a slow pad underneath, a pulsing sixteenth-note bass line, war drums
(deep toms, a kick and a snare), ticking hats, a brass call over the top, and swells of noise
before the big moments.
"""
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np

RATE = 44100
BPM = 100
BEAT = 60.0 / BPM
BAR = 4 * BEAT
BARS = 32
LEN = int(round(BARS * BAR * RATE))
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "snd")
rng = np.random.default_rng(2027)


def hz(note):
    """note names like 'D2', 'A#3', 'Bb1'"""
    names = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
    n = names[note[0]]
    rest = note[1:]
    if rest[0] == "#":
        n += 1; rest = rest[1:]
    elif rest[0] == "b":
        n -= 1; rest = rest[1:]
    midi = 12 * (int(rest) + 1) + n
    return 440.0 * 2 ** ((midi - 69) / 12)


def t_axis(seconds):
    return np.arange(int(seconds * RATE)) / RATE


def spectrum_filter(x, gain_of_freq):
    """filter a whole signal at once in the frequency domain (circular, so loops stay seamless)"""
    X = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    return np.fft.irfft(X * gain_of_freq(f), len(x))


def lowpass_gain(fc, order=2):
    return lambda f: 1 / np.sqrt(1 + (f / fc) ** (2 * order))


def highpass_gain(fc, order=2):
    return lambda f: 1 / np.sqrt(1 + (fc / np.maximum(f, 1e-3)) ** (2 * order))


def band_gain(lo, hi, order=2):
    return lambda f: highpass_gain(lo, order)(f) * lowpass_gain(hi, order)(f)


def additive(freq, t, bright, decay_per_harm=0.0, detune=0.0, phase=None):
    """a saw-like tone built from its harmonics (no aliasing). bright: how fast the harmonics fall
    away (1 = a full saw, 2 = mellow). decay_per_harm makes high harmonics die sooner, like a pluck."""
    out = np.zeros_like(t)
    top = int(min(60, 9000 / freq))
    for h in range(1, top + 1):
        a = 1.0 / h ** bright
        if decay_per_harm:
            a = a * np.exp(-t * decay_per_harm * h)
        ph = 0 if phase is None else phase * h
        out += a * np.sin(2 * np.pi * freq * (1 + detune) * h * t + ph)
    return out


def env_adsr(t, a, d, s, r, length):
    e = np.where(t < a, t / max(a, 1e-4), s + (1 - s) * np.exp(-(t - a) / max(d, 1e-4)))
    rel = np.clip((t - length) / max(r, 1e-4), 0, 1)
    return e * (1 - rel) * (t < length + r)


class Mix:
    def __init__(self):
        self.L = np.zeros(LEN)
        self.R = np.zeros(LEN)

    def put(self, sig, at, pan=0.0, gain=1.0):
        """add a sound starting at 'at' seconds; anything past the end wraps to the start"""
        start = int(round(at * RATE)) % LEN
        idx = (start + np.arange(len(sig))) % LEN
        gl = gain * np.cos((pan + 1) * np.pi / 4)
        gr = gain * np.sin((pan + 1) * np.pi / 4)
        np.add.at(self.L, idx, sig * gl)
        np.add.at(self.R, idx, sig * gr)


def bar_t(bar, beat=0.0):
    return bar * BAR + beat * BEAT


# ---------------------------------------------------------------- the instruments

def kick():
    t = t_axis(0.5)
    f = 42 + 90 * np.exp(-t / 0.04)
    body = np.sin(2 * np.pi * np.cumsum(f) / RATE) * np.exp(-t / 0.22)
    click = rng.uniform(-1, 1, len(t)) * np.exp(-t / 0.004) * 0.3
    return body + click


def tom(pitch=1.0, length=1.2):
    """a big war drum: a low thud that sags in pitch, with a slap of skin noise on top"""
    t = t_axis(length)
    f = (70 + 70 * np.exp(-t / 0.05)) * pitch
    body = np.sin(2 * np.pi * np.cumsum(f) / RATE) * np.exp(-t / 0.35)
    skin = rng.uniform(-1, 1, len(t)) * np.exp(-t / 0.03)
    skin = spectrum_filter(skin, band_gain(150, 1500))
    return body + skin * 0.6


def snare():
    t = t_axis(0.45)
    tone = np.sin(2 * np.pi * 190 * t) * np.exp(-t / 0.05)
    noise = spectrum_filter(rng.uniform(-1, 1, len(t)), band_gain(1500, 7000)) * np.exp(-t / 0.12)
    return tone * 0.6 + noise * 1.4


def hat(open_=False):
    t = t_axis(0.3 if open_ else 0.06)
    n = spectrum_filter(rng.uniform(-1, 1, len(t)), highpass_gain(7000, 3))
    return n * np.exp(-t / (0.08 if open_ else 0.015))


def pulse_bass(note, length):
    """the sixteenth-note pulse: a plucked saw an octave over a sub sine"""
    t = t_axis(length + 0.05)
    f = hz(note)
    pluck = additive(f, t, 0.9, decay_per_harm=4.0)
    sub = np.sin(2 * np.pi * f / 2 * t) * 0.35
    e = env_adsr(t, 0.003, 0.08, 0.35, 0.03, length)
    return (pluck * 0.7 + sub) * e


def pad(notes, length):
    """a slow, dark string pad: detuned mellow saws that swell in and fade"""
    t = t_axis(length + 1.5)
    out = np.zeros_like(t)
    for n in notes:
        f = hz(n)
        for dt in (-0.004, 0.0, 0.005):
            out += additive(f, t, 1.6, detune=dt, phase=rng.uniform(0, 6.28))
    e = env_adsr(t, 1.2, 1.0, 0.9, 1.4, length)
    return out * e / (3 * len(notes))


def drone(length):
    t = t_axis(length)
    f = hz("D1")
    wob = 1 + 0.002 * np.sin(2 * np.pi * 0.11 * t)
    x = np.sin(2 * np.pi * f * np.cumsum(wob) / RATE) + 0.4 * np.sin(2 * np.pi * 2 * f * np.cumsum(wob) / RATE + 1.0)
    x += 0.15 * additive(f * 2, t, 2.2)
    return x


def brass(note, length):
    """a horn call: a saw whose upper harmonics open up after the start, with a little vibrato"""
    t = t_axis(length + 0.4)
    f = hz(note)
    vib = 1 + 0.004 * np.sin(2 * np.pi * 5.2 * t) * np.clip(t / 0.4, 0, 1)
    phase = 2 * np.pi * f * np.cumsum(vib) / RATE
    out = np.zeros_like(t)
    open_ = np.clip(t / 0.12, 0, 1)
    for h in range(1, int(min(40, 6000 / f)) + 1):
        a = (1.0 / h ** 1.1) * (open_ ** (0.3 * h))
        out += a * np.sin(h * phase)
    e = env_adsr(t, 0.05, 0.3, 0.8, 0.35, length)
    return out * e


def riser(length):
    """a swell of airy noise before a big moment"""
    t = t_axis(length)
    n = rng.uniform(-1, 1, len(t))
    n = spectrum_filter(n, band_gain(800, 9000))
    return n * (t / length) ** 3


def boom():
    """a deep hit that lands on the first beat after a riser"""
    t = t_axis(2.5)
    f = 30 + 40 * np.exp(-t / 0.15)
    x = np.sin(2 * np.pi * np.cumsum(f) / RATE) * np.exp(-t / 0.8)
    n = spectrum_filter(rng.uniform(-1, 1, len(t)), lowpass_gain(400)) * np.exp(-t / 0.4)
    return x + n * 0.8


# ---------------------------------------------------------------- the score

# the chord under each bar (4 bars a phrase): D minor, Bb, F, C... and a darker turn with Gm and A
CHORDS = [
    ["D3", "F3", "A3"], ["D3", "F3", "A3"], ["Bb2", "D3", "F3"], ["C3", "E3", "G3"],
    ["D3", "F3", "A3"], ["D3", "F3", "A3"], ["G2", "Bb2", "D3"], ["A2", "C#3", "E3"],
]
BASS_ROOT = ["D2", "D2", "Bb1", "C2", "D2", "D2", "G1", "A1"]
# the pulse's pattern in sixteenths: root, root, octave, root ... (0 = root, 1 = octave up, 2 = fifth)
PULSE = [0, 0, 1, 0, 0, 2, 0, 1, 0, 0, 1, 0, 2, 0, 1, 0]


def up(note, steps):
    """a note moved up by octaves (steps = 12) or a fifth (7)"""
    names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    f = hz(note)
    midi = int(round(69 + 12 * np.log2(f / 440))) + steps
    return names[midi % 12] + str(midi // 12 - 1)


# the brass call: (bar within the phrase, beat, note, beats long)
CALL = [(0, 0, "D4", 1.5), (0, 1.5, "A3", 0.5), (0, 2, "D4", 1), (0, 3, "F4", 1),
        (1, 0, "E4", 2.5), (1, 2.5, "D4", 0.5), (1, 3, "C4", 1),
        (2, 0, "D4", 3), (3, 0, "A3", 1), (3, 1, "C4", 1), (3, 2, "E4", 2)]
CALL2 = [(0, 0, "A4", 1.5), (0, 1.5, "G4", 0.5), (0, 2, "F4", 1), (0, 3, "E4", 1),
         (1, 0, "D4", 2), (1, 2, "F4", 1), (1, 3, "G4", 1),
         (2, 0, "A4", 3), (3, 0, "Bb4", 1.5), (3, 1.5, "A4", 0.5), (3, 2, "C#4", 2)]


def section(bar):
    """0 intro, 1 pulse, 2 full, 3 breakdown, 4 climax"""
    if bar < 4: return 0
    if bar < 12: return 1
    if bar < 20: return 2
    if bar < 24: return 3
    return 4


def compose():
    pads = Mix()      # goes through more echo
    dry = Mix()       # drums and pulse: less echo
    lead = Mix()

    pads.put(drone(LEN / RATE), 0, 0, 0.2)
    for bar in range(BARS):
        sec = section(bar)
        ch = CHORDS[bar % 8]
        root = BASS_ROOT[bar % 8]
        # the pad: every bar, softer in the intro, an octave of air added in the climax
        notes = ch + ([up(ch[0], 12)] if sec == 4 else [])
        pads.put(pad(notes, BAR), bar_t(bar), 0, 0.5 if sec in (0, 3) else 0.42)

        # the pulse
        if sec != 0:
            for k, p in enumerate(PULSE):
                n = root if p == 0 else up(root, 12 if p == 1 else 7)
                g = 0.30 if sec in (1, 3) else 0.38
                if sec == 3: g *= 0.6 + 0.4 * (k / 16)
                dry.put(pulse_bass(n, BEAT / 4 * 0.8), bar_t(bar, k / 4), (-0.15 if k % 2 else 0.15), g)
        elif bar >= 2:   # the pulse sneaks in during the intro, every other eighth
            for k in range(0, 16, 2):
                dry.put(pulse_bass(root, BEAT / 4 * 0.7), bar_t(bar, k / 4), 0, 0.12 + 0.05 * (bar - 2) + 0.01 * k)

        # ticking hats: a clock in the intro and breakdown, busier when it is full
        for k in range(16):
            if sec in (0, 3) and k % 4 == 2:
                dry.put(hat(), bar_t(bar, k / 4), 0.4, 0.10)
            elif sec in (1,) and k % 2 == 1:
                dry.put(hat(), bar_t(bar, k / 4), 0.4, 0.12)
            elif sec in (2, 4):
                dry.put(hat(k % 8 == 6), bar_t(bar, k / 4), 0.4, 0.14 if k % 2 else 0.08)

        # war drums
        if sec in (1, 2, 4):
            dry.put(tom(1.0), bar_t(bar, 0), -0.2, 0.55)
            dry.put(tom(1.0), bar_t(bar, 2.5), -0.2, 0.45)
            if bar % 2 == 1:
                dry.put(tom(1.3, 0.8), bar_t(bar, 3.25), 0.3, 0.35)
                dry.put(tom(1.15, 0.8), bar_t(bar, 3.5), 0.1, 0.4)
                dry.put(tom(1.0, 0.8), bar_t(bar, 3.75), -0.1, 0.45)
        if sec in (2, 4):
            for b in (0, 1.5, 2.5):
                dry.put(kick(), bar_t(bar, b), 0, 0.7)
            for b in (1, 3):
                dry.put(snare(), bar_t(bar, b), 0.05, 0.42)
        if sec == 3 and bar == 23:   # a snare roll building out of the breakdown
            for k in range(16):
                dry.put(snare(), bar_t(bar, k / 4), 0.05, 0.06 + 0.3 * (k / 15) ** 2)

    # the brass calls: in the full section and twice in the climax
    for start, call, g in ((12, CALL, 0.3), (16, CALL2, 0.3), (24, CALL, 0.36), (28, CALL2, 0.38)):
        for b, beat, note, beats in call:
            sig = brass(note, beats * BEAT * 0.95)
            lead.put(sig, bar_t(start + b, beat), -0.25, g)
            if start >= 24:   # doubled an octave down in the climax
                lead.put(brass(up(note, -12), beats * BEAT * 0.95), bar_t(start + b, beat), 0.25, g * 0.6)

    # swells into the big moments, and a deep hit as each one lands
    for land in (4, 12, 24):
        dry.put(riser(BAR * 2), bar_t(land - 2), 0, 0.18)
        dry.put(boom(), bar_t(land), 0, 0.6)
    return pads, dry, lead


def echo_room(L, R, seconds, wet):
    """a big dark hall: the sound convolved with fading noise, done round the loop so the echo of
    the last bar rings on into the first"""
    n = len(L)
    ir_len = int(seconds * RATE)
    t = np.arange(ir_len) / RATE
    outs = []
    for side, x in enumerate((L, R)):
        ir = np.zeros(n)
        tail = rng.uniform(-1, 1, ir_len) * np.exp(-t / (seconds / 5))
        tail = spectrum_filter(tail, lowpass_gain(3500, 1))
        tail[: int(0.02 * RATE)] = 0           # a short gap before the room answers
        ir[:ir_len] = tail / np.sqrt(np.sum(tail ** 2))
        y = np.fft.irfft(np.fft.rfft(x) * np.fft.rfft(ir), n)
        outs.append(x + y * wet)
    return outs


def main():
    pads, dry, lead = compose()
    pl, pr = echo_room(pads.L, pads.R, 3.0, 0.9)
    dl, dr = echo_room(dry.L, dry.R, 1.6, 0.35)
    ll, lr = echo_room(lead.L, lead.R, 2.4, 0.7)
    L = pl + dl + ll
    R = pr + dr + lr
    # take out the rumble nobody can hear, then round off the peaks
    # and lift the middle a little, so small speakers (the Vita's own) carry the tune and the drums' snap
    presence = lambda f: highpass_gain(28, 2)(f) * (1 + 0.9 * highpass_gain(700, 1)(f)) * (1 - 0.35 * lowpass_gain(90, 2)(f))
    L = spectrum_filter(L, presence)
    R = spectrum_filter(R, presence)
    peak = max(np.max(np.abs(L)), np.max(np.abs(R)))
    L, R = L / peak, R / peak
    rms = np.sqrt(np.mean((L ** 2 + R ** 2) / 2))
    g = 0.19 / rms                              # as loud on average as the old menu music
    L = np.tanh(L * g * 1.2) / 1.2
    R = np.tanh(R * g * 1.2) / 1.2
    pcm = (np.clip(np.stack([L, R], 1), -1, 1) * 30000).astype(np.int16)
    os.makedirs(OUT, exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        wav = os.path.join(d, "music_title.wav")
        with wave.open(wav, "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(pcm.tobytes())
        out = os.path.join(OUT, "music_title.ogg")
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", wav, "-c:a", "libvorbis", "-q:a", "4", out], check=True)
    print(f"music_title.ogg  {LEN / RATE:.1f} s, rms {np.sqrt(np.mean(pcm.astype(float) ** 2)) / 32768:.3f}")


if __name__ == "__main__":
    sys.exit(main())
