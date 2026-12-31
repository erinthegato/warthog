#!/usr/bin/env python3
"""Make the radio voice clips (snd/rv_<name>.ogg) for Warthog.

Each line in tools/radio_lines.py is spoken once, saved as a mono 22050 Hz Ogg Vorbis file:

    norman  (your calls, low)   Piper en_US-norman-medium
    hfc     (tower / own calls) Piper en_US-hfc_male-medium
    lessac  (Magic, AWACS)      Piper en_US-lessac-medium
    cole    (wingman)           Deepgram aura-2-orion-en    (needs DEEPGRAM_API_KEY)
    colin   (wingman)           Deepgram aura-2-odysseus-en (needs DEEPGRAM_API_KEY)
                                (Deepgram has no cole or colin models; orion and odysseus are the
                                closest calm male voices: "Calm, Polite" and "Calm, Smooth")

Lines whose voice has no key or model are skipped here and reported at the end; the game plays
the old chatter loop for them until the clips exist.

Usage:
    python3 tools/make_radio_tts.py            # make every clip that can be made
    python3 tools/make_radio_tts.py --check    # list what exists and what is missing, make nothing

Piper:   PIPER_BIN (default: piper on PATH), PIPER_DIR (default: /tmp/pipervoices; models
         en_US-<voice>-medium.onnx are read from here).  ffmpeg: FFMPEG (default: ffmpeg on PATH).
Deepgram: DEEPGRAM_API_KEY.  The key is read from the environment only, never from a file.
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

PIPER_MODELS = {"norman": "en_US-norman-medium.onnx", "hfc": "en_US-hfc_male-medium.onnx", "lessac": "en_US-lessac-medium.onnx"}
DEEPGRAM_MODELS = {"cole": "aura-2-orion-en", "colin": "aura-2-odysseus-en"}


def lines():
    out = subprocess.run([sys.executable, os.path.join(HERE, "radio_lines.py"), "--say"],
                         capture_output=True, text=True, check=True).stdout
    for row in out.splitlines():
        name, voice, say = row.split("|", 2)
        voice = "cole" if voice == "dg_cole" else "colin" if voice == "dg_colin" else voice
        yield name, voice, say


def piper():
    return os.environ.get("PIPER_BIN") or shutil.which("piper")


def piper_dir():
    return os.environ.get("PIPER_DIR", "/tmp/pipervoices")


def ffmpeg():
    return os.environ.get("FFMPEG") or shutil.which("ffmpeg")


def synth_piper(voice, say, wav):
    model = os.path.join(piper_dir(), PIPER_MODELS[voice])
    if not os.path.exists(model):
        return False
    r = subprocess.run([piper(), "-m", model, "-f", wav], input=say + "\n", text=True,
                       capture_output=True)
    return r.returncode == 0 and os.path.exists(wav) and os.path.getsize(wav) > 44


def synth_deepgram(voice, say, out):
    key = deepgram_key()
    if not key:
        return False
    # Deepgram takes 8000/16000/24000/44100/48000 Hz for linear16; ffmpeg resamples to 22050 below
    url = "https://api.deepgram.com/v1/speak?model=" + DEEPGRAM_MODELS[voice] + "&encoding=linear16&sample_rate=16000"
    req = urllib.request.Request(url, data=json.dumps({"text": say}).encode(), method="POST",
                                 headers={"Authorization": "Token " + key, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            data = r.read()
    except Exception as e:  # noqa: BLE001
        sys.stderr.write("deepgram %s: %s\n" % (voice, e))
        return False
    if len(data) < 100:
        return False
    with open(out, "wb") as f:
        f.write(data)
    return True


def to_ogg(src, ogg):
    tmp = ogg + ".part.ogg"
    r = subprocess.run([ffmpeg(), "-y", "-loglevel", "error", "-i", src, "-ac", "1", "-ar", "22050",
                        "-af", "silenceremove=start_periods=1:start_silence=0.05:start_threshold=-45dB,"
                               "areverse,silenceremove=start_periods=1:start_silence=0.05:start_threshold=-45dB,areverse,"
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
    todo = list(lines())
    have = {n for n, _, _ in todo if os.path.exists(os.path.join(SND, "rv_%s.ogg" % n)) and os.path.getsize(os.path.join(SND, "rv_%s.ogg" % n)) > 0}
    missing = [n for n, _, _ in todo if n not in have]
    print("%d lines, %d clips already there, %d missing" % (len(todo), len(have), len(missing)))
    if check:
        for n, v, _ in todo:
            if n not in have:
                print("  missing %-18s %s" % (n, v))
        return
    piper_bin, ff = piper(), ffmpeg()
    ready = set(PIPER_MODELS) if (piper_bin and ff) else set()
    for v in list(ready):
        if not os.path.exists(os.path.join(piper_dir(), PIPER_MODELS[v])):
            ready.discard(v)
    done, skipped = 0, {}
    tmpdir = tempfile.mkdtemp(prefix="rvtts")
    total = 0
    for n, v, say in todo:
        ogg = os.path.join(SND, "rv_%s.ogg" % n)
        if n in have:
            total += os.path.getsize(ogg)
            continue
        src = os.path.join(tmpdir, n + ".src")
        ok = False
        if v in PIPER_MODELS:
            ok = v in ready and synth_piper(v, say, src)
        elif v in DEEPGRAM_MODELS:
            ok = synth_deepgram(v, say, src)
        if ok:
            ok = to_ogg(src, ogg)
        if ok:
            done += 1
            total += os.path.getsize(ogg)
        else:
            skipped.setdefault(v, []).append(n)
    shutil.rmtree(tmpdir, ignore_errors=True)
    print("made %d clips, %d bytes in snd/rv_*.ogg (%d lines)" % (done, total, len(have) + done))
    for v, names in sorted(skipped.items()):
        why = "no DEEPGRAM_API_KEY" if v in DEEPGRAM_MODELS else "no piper/ffmpeg or model"
        print("SKIPPED %s (%s): %d lines: %s" % (v, why, len(names), " ".join(names)))


if __name__ == "__main__":
    main()
