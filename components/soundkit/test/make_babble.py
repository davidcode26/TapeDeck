#!/usr/bin/env python3
"""make_babble.py out.wav seconds: a busy cafe's worth of people talking at once (macOS voices, 48 kHz mono)."""
import array, os, subprocess, sys, tempfile, wave

out, secs = sys.argv[1], int(sys.argv[2])
TEXTS = [
    "So I told him the train was already gone and we would have to wait another hour for the next one.",
    "Could I have a flat white and one of those almond pastries please, and the bill when you get a moment.",
    "The meeting moved to Thursday, nobody told the design team, and now the whole schedule has to change again.",
    "My sister is painting the kitchen yellow this weekend whether the landlord agrees with it or not.",
    "They say it will rain until Sunday, which is a shame because we were planning to walk along the coast.",
    "I read the first three chapters and honestly I still have no idea who the main character is supposed to be.",
]
installed = [l[:20].strip() for l in subprocess.run(["say", "-v", "?"], capture_output=True, text=True).stdout.splitlines() if " en_" in l]
voices = [v for v in ("Daniel", "Karen", "Moira", "Rishi", "Samantha", "Tessa") if v in installed] or [None]
n = secs * 48000
mix = [0.0] * n
with tempfile.TemporaryDirectory() as d:
    jobs = []
    for i, t in enumerate(TEXTS):
        v = voices[i % len(voices)]
        jobs.append(subprocess.Popen(["say", *(["-v", v] if v else []), "-r", str(165 + 9 * i), "-o", f"{d}/{i}.aiff", t]))
    for j in jobs:
        if j.wait():
            sys.exit("say failed")
    for i in range(len(TEXTS)):
        subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16@48000", "-c", "1", f"{d}/{i}.aiff", f"{d}/{i}.wav"], check=True)
        with wave.open(f"{d}/{i}.wav") as w:
            a = array.array("h", w.readframes(w.getnframes()))
        for k in range(n):                                    # each repeats, starting somewhere else
            mix[k] += a[(k + i * 31000) % len(a)]
peak = max(map(abs, mix)) or 1
with wave.open(out, "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes(array.array("h", (int(x / peak * 30000) for x in mix)).tobytes())
