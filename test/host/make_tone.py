"""make_tone.py OUT.wav SECONDS [RATE] [CHANNELS]: sweeps, noise and pauses, so frames differ and VBR varies."""
import math, random, struct, sys, wave

secs = int(sys.argv[2])
rate = int(sys.argv[3]) if len(sys.argv) > 3 else 44100
ch = int(sys.argv[4]) if len(sys.argv) > 4 else 2
random.seed(1)
b = bytearray()
for i in range(rate * secs):
    t = i / rate
    v = 6000 * math.sin(2 * math.pi * (300 + 20 * t) * t) * (1 if int(t) % 2 else .1)
    v += random.randrange(-2000, 2000) * (int(t / 3) % 2)
    b += struct.pack("<h", int(v)) * ch
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(ch)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(bytes(b))
