"""make_big.py SONG.mp3 DIR: 20,000 tiny tagged MP3s, 400 artists x 5 albums x 10 songs in 8 genres."""
import os, random, struct, sys

audio = open(sys.argv[1], "rb").read()
audio = audio[audio.index(b"\xff\xfb"):][:2600]
random.seed(3)
words = ("Midnight Static Summer Neon Paper Velvet Signal Harbour Ghost Radio Copper Moon Glass River "
         "Electric Winter Satellite Echo Parade Avenue Cassette Lantern").split()
genres = ["Rock", "Pop", "Jazz", "Electronic", "Folk", "Soul", "Metal", "Ambient"]


def frame(i, s):
    b = b"\3" + s.encode()
    return i + struct.pack(">I", len(b)) + b"\0\0" + b


def two():
    return " ".join(random.sample(words, 2))


for a in range(400):
    artist = f"{two()} {a:03d}"
    for b in range(5):
        album = f"{two()} {a:03d}-{b}"
        d = f"{sys.argv[2]}/Library/{artist}/{album}"
        os.makedirs(d)
        for t in range(10):
            fr = (frame(b"TIT2", f"{two()} {t}") + frame(b"TPE1", artist) + frame(b"TALB", album) +
                  frame(b"TCON", genres[a % 8]) + frame(b"TRCK", f"{t + 1}/10"))
            size = bytes((len(fr) >> s) & 127 for s in (21, 14, 7, 0))
            with open(f"{d}/{t + 1:02d}.mp3", "wb") as f:
                f.write(b"ID3\3\0\0" + size + fr + audio)
