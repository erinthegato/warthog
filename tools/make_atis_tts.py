#!/usr/bin/env python3
"""Make the ATIS voice clips (snd/rv_atis_*.ogg) with the Deepgram speech API.

The ATIS is the recorded airfield information that loops on the ground. It uses Deepgram voice
"electra" (model aura-2-electra-en): Deepgram's own description is "Professional, Engaging,
Knowledgeable ... IVR", the closest to a flat, automatic announcement voice. A narrow radio filter
and a light bit-crush are added so it sounds like a recorded loop, not a person.

Needs DEEPGRAM_API_KEY in the environment (never a file). Without it this script makes nothing and
says so; the game stays silent for the ATIS until the clips exist.

Usage:
    python3 tools/make_atis_tts.py            make the clips
    python3 tools/make_atis_tts.py --check    list which clips exist and which are missing
    FFMPEG=/path/to/ffmpeg python3 tools/make_atis_tts.py
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.request

def deepgram_key():
    # the Freebuff project secret can arrive as Deepgram; DEEPGRAM_API_KEY is the usual name
    return os.environ.get("DEEPGRAM_API_KEY") or os.environ.get("Deepgram") or ""


HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SND = os.path.join(ROOT, "snd")

ATIS_MODEL = "aura-2-electra-en"   # Deepgram "electra": the IVR / announcement voice
ATIS_LINES = {
    "atis_weather_clear": "Anvil information. Weather is clear. Ceiling unlimited. Visibility one zero miles. Wind calm. Altimeter two nine nine two.",
    "atis_weather_rain": "Anvil information. Weather is rain. Ceiling two thousand. Visibility three miles. Wind two seven zero at one zero. Altimeter two nine nine two.",
    "atis_weather_fog": "Anvil information. Weather is fog. Ceiling five hundred. Visibility one mile. Wind calm. Altimeter two nine nine two.",
    "atis_runway": "Anvil information. Landing and departing runway zero eight. Wind zero nine zero at five. Altimeter two nine nine two. Advise on initial contact you have information alpha.",
}


def ffmpeg():
    return os.environ.get("FFMPEG") or shutil.which("ffmpeg")


def synth(say, out):
    key = deepgram_key()
    if not key:
        return False
    # Deepgram takes 8000/16000/24000/44100/48000 Hz for linear16; ffmpeg resamples to 22050 below
    url = "https://api.deepgram.com/v1/speak?model=" + ATIS_MODEL + "&encoding=linear16&sample_rate=16000"
    req = urllib.request.Request(url, data=json.dumps({"text": say}).encode(), method="POST",
                                 headers={"Authorization": "Token " + key, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            data = r.read()
    except Exception as e:  # noqa: BLE001
        sys.stderr.write("deepgram: %s\n" % e)
        return False
    if len(data) < 100:
        return False
    with open(out, "wb") as f:
        f.write(data)
    return True


def to_ogg(src, ogg):
    tmp = ogg + ".part.ogg"
    # the radio filter: phone band, a light bit-crush (the "robot" edge), then a normal level
    r = subprocess.run([ffmpeg(), "-y", "-loglevel", "error", "-i", src, "-ac", "1", "-ar", "22050",
                        "-af", "highpass=f=300,lowpass=f=3400,acrusher=bits=8:mode=log:mix=0.25,"
                               "loudnorm=I=-17:TP=-1.5:LRA=11",
                        "-c:a", "libvorbis", "-q:a", "3", "-f", "ogg", tmp], capture_output=True)
    if r.returncode != 0 or not os.path.exists(tmp) or os.path.getsize(tmp) < 500:
        if os.path.exists(tmp):
            os.remove(tmp)
        return False
    os.replace(tmp, ogg)
    return True


def main():
    check = "--check" in sys.argv[1:]
    have = [n for n in ATIS_LINES if os.path.exists(os.path.join(SND, "rv_%s.ogg" % n)) and os.path.getsize(os.path.join(SND, "rv_%s.ogg" % n)) > 0]
    missing = [n for n in ATIS_LINES if n not in have]
    print("%d ATIS lines, %d clips there, %d missing" % (len(ATIS_LINES), len(have), len(missing)))
    if check:
        for n in ATIS_LINES:
            print("  %-20s %s" % (n, "there" if n in have else "missing"))
        return
    if not deepgram_key():
        print("No DEEPGRAM_API_KEY in this environment: no ATIS clips made.")
        for n in ATIS_LINES:
            print("  needs a key: %s" % n)
        return
    if not ffmpeg():
        print("No ffmpeg (set FFMPEG or install ffmpeg): no ATIS clips made.")
        return
    tmpdir = tempfile.mkdtemp(prefix="atistts")
    made = 0
    for n, say in ATIS_LINES.items():
        ogg = os.path.join(SND, "rv_%s.ogg" % n)
        if n in have:
            continue
        src = os.path.join(tmpdir, n + ".src")
        if synth(say, src) and to_ogg(src, ogg):
            made += 1
            print("made %s (%d bytes)" % (os.path.basename(ogg), os.path.getsize(ogg)))
    shutil.rmtree(tmpdir, ignore_errors=True)
    print("made %d ATIS clips with %s" % (made, ATIS_MODEL))


if __name__ == "__main__":
    main()
