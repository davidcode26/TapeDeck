#!/usr/bin/env python3
"""
Makes a few invented albums, for the Mac app to put on a new card: python3 mac/demo_songs.py FOLDER
build.sh runs it once. The tunes and the names are made up here; the covers are those of the screen tests.
On macOS afconvert makes the files, elsewhere flac.
"""
import array
import math
import os
import random
import struct
import subprocess
import sys
import tempfile
from multiprocessing import Pool

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.abspath(sys.argv[1])
RATE = 44100
ALBUMS = [
    ("Halogen Coast", "Night Ferry", "Synthwave", 1986, ["Harbour Lights", "Last Boat Out", "Salt and Neon", "Lighthouse"]),
    ("The Paper Lanterns", "Slow Sunday", "Jazz", 1961, ["Coffee, Black", "Window Seat", "Rain on Elm Street"]),
    ("Marlow & Finch", "Letters Home", "Folk", 1974, ["The Long Field", "Copper Kettle", "Letters Home", "Winter Coat"]),
    ("Volt Garden", "Greenhouse", "Electronic", 2019, ["Seedling", "Photosynthesis", "Chlorophyll"]),
    ("Ada Quill", "Small Hours", "Piano", 2008, ["Three A.M.", "Blue Room", "Nocturne for No One"]),
]


def tune(seed, seconds):
    """A chord a bar and an arpeggio over it, with a little decay. Stereo, 16 bit."""
    r = random.Random(seed)
    root, beat = r.choice([45, 47, 48, 50, 52]), r.choice([0.24, 0.3, 0.38])
    chords = r.choice([[0, 9, 5, 7], [0, 5, 9, 7], [0, 7, 9, 5]])
    n = seconds * RATE
    left, right = [0.0] * n, [0.0] * n

    def note(at, pitch, length, loud, pan):
        f, start, count = 440 * 2 ** ((pitch - 69) / 12), int(at * RATE), int(length * RATE)
        w = 2 * math.pi * f / RATE
        for i in range(min(count, n - start)):
            e = loud * min(1, i / 300) * math.exp(-3.5 * i / count)
            v = e * (math.sin(w * i) + 0.35 * math.sin(2 * w * i) + 0.12 * math.sin(3 * w * i))
            left[start + i] += v * (1 - pan)
            right[start + i] += v * pan

    bars = int(seconds / (8 * beat))
    for b in range(bars):
        c = root + chords[b % 4]
        tones = [c, c + 4 if chords[b % 4] in (0, 5, 7) else c + 3, c + 7, c + 12]
        for t in tones[:3]:
            note(b * 8 * beat, t, 8 * beat, 0.10, 0.5)
        for k in range(8):
            if r.random() < 0.85:
                note((b * 8 + k) * beat, r.choice(tones) + 12, 2.2 * beat, 0.16, 0.25 + 0.5 * r.random())
    out = array.array("h")
    for i in range(n):
        fade = min(1, (n - i) / RATE)
        out.append(int(max(-1, min(1, left[i] * fade)) * 30000))
        out.append(int(max(-1, min(1, right[i] * fade)) * 30000))
    return out.tobytes()


def tag_flac(path, tags, jpeg):
    """Comments and the cover behind STREAMINFO; the other blocks go."""
    with open(path, "rb") as f:
        d = f.read()
    assert d[:4] == b"fLaC"
    at, info = 4, None
    while True:
        kind, size = d[at], int.from_bytes(d[at + 1:at + 4], "big")
        if kind & 127 == 0:
            info = d[at + 4:at + 4 + size]
        at += 4 + size
        if kind & 128:
            break
    lines = [f"{k}={v}".encode() for k, v in tags.items()]
    text = struct.pack("<I", 4) + b"demo" + struct.pack("<I", len(lines)) + b"".join(struct.pack("<I", len(x)) + x for x in lines)
    blocks = [(0, info), (4, text)]
    if jpeg:
        mime = b"image/jpeg"
        blocks.append((6, struct.pack(">II", 3, len(mime)) + mime + struct.pack(">IIIIII", 0, 0, 0, 24, 0, len(jpeg)) + jpeg))
    head = b"fLaC"
    for i, (kind, b) in enumerate(blocks):
        head += bytes([kind | (128 if i == len(blocks) - 1 else 0)]) + len(b).to_bytes(3, "big") + b
    with open(path, "wb") as f:
        f.write(head + d[at:])


def song(job):
    a, artist, album, genre, year, no, of, title, jpeg = job
    folder = os.path.join(OUT, artist, album)
    path = os.path.join(folder, f"{no:02d} {title}.flac")
    if os.path.exists(path):
        return 0
    os.makedirs(folder, exist_ok=True)
    pcm = tune(f"{artist}{title}", 40 + 7 * no)
    with tempfile.TemporaryDirectory() as t:
        w, x = os.path.join(t, "a.wav"), os.path.join(t, "a.flac")
        with open(w, "wb") as f:
            f.write(b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, RATE, RATE * 4, 4, 16) + b"data" + struct.pack("<I", len(pcm)) + pcm)
        subprocess.run(["afconvert", "-f", "flac", "-d", "flac", w, x] if sys.platform == "darwin" and not os.environ.get("WITH_FLAC") else
                       ["flac", "--silent", "--best", "--no-padding", "-o", x, w], check=True)
        tag_flac(x, {"TITLE": title, "ARTIST": artist, "ALBUM": album, "GENRE": genre, "DATE": year, "TRACKNUMBER": no, "TRACKTOTAL": of}, jpeg)
        with open(x, "rb") as f, open(path, "wb") as o:
            o.write(f.read())
    return 1


def main():
    covers = os.path.join(HERE, "..", "test", "ui", "covers")
    pictures = [open(os.path.join(covers, f), "rb").read() for f in sorted(os.listdir(covers)) if f.endswith(".jpg")]
    jobs = [(a, artist, album, genre, year, i + 1, len(titles), t, pictures[a % len(pictures)] if pictures else None)
            for a, (artist, album, genre, year, titles) in enumerate(ALBUMS) for i, t in enumerate(titles)]
    with Pool() as pool:
        print(sum(pool.map(song, jobs)), "songs made")


if __name__ == "__main__":
    main()
