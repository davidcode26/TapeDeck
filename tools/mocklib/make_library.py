#!/usr/bin/env python3
"""Makes a made-up music library the size and shape of a large real one: python3 tools/mocklib/make_library.py FOLDER [SONGS] [SEED]

It writes FOLDER/Music/<artist>/<album>/<nn title>.flac or .mp3: tens of thousands of files of a few hundred bytes each. Each has real tags
(title, artist, album, album artist, genre, track number, year) and says how long it is, but holds no sound, so the whole library takes a few
megabytes. Four songs in FOLDER/Music/Playable can be played: soundscapes, text files that a deck makes into sound itself, to time what happens
when a song is tapped.

Every name is invented, and the same SEED gives the same library. What it is shaped like, with 39,000 songs:
about 1,700 artists, most with a handful of songs and a few with hundreds; about 3,500 albums, among them compilations in numbered series,
soundtracks and albums whose name several artists use; 60 genres as files really spell them, some songs with none; years from 1956 on,
most from the last 40; four songs in a hundred twice, as another file of the same recording.

FOLDER/mock.txt lists names to ask for (the artist with most albums, a series of compilations, ...): test/perf reads it.
Python 3 and nothing else. Nothing here is copied from anybody's library.
"""
import os, random, struct, sys

out = sys.argv[1]
SONGS = int(sys.argv[2]) if len(sys.argv) > 2 else 39000
R = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)

# ---- names
ON = "b br c ch d dr f fl g gr h j k kl l m n p pr r s sh sl st t th tr v w z".split()
MID = "a e i o u ai ea ee io oo ou y".split()
END = ["", "", "n", "r", "s", "l", "m", "x", "nd", "rt", "ck", "ll", "ss", "th", "ne", "ra", "lo", "na"]
def word(lo=1, hi=3): return "".join(R.choice(ON) + R.choice(MID) for _ in range(R.randint(lo, hi))) + R.choice(END)
def cap(s): return s[:1].upper() + s[1:]
THINGS = "Night Light River Signal Glass Engine Garden Summer Winter Machine Heart Echo Mirror Static Paper Silver Golden Velvet Ocean Desert Radio Motor Shadow Neon Harbor Circuit Planet Thunder Honey Marble".split()
def artist_name():
    k = R.random()
    if k < .35: return cap(word(2, 3))
    if k < .55: return "The " + cap(word(1, 2)) + "s"
    if k < .75: return cap(word(1, 2)) + " " + cap(word(2, 3))                      # a person
    if k < .9:  return cap(word(1, 2)) + " " + R.choice(THINGS)
    return R.choice(THINGS) + " " + R.choice(THINGS) + " " + R.choice(["Club", "Unit", "Orchestra", "Trio", "Sound", "Project"])
def title_name():
    k = R.random()
    if k < .3: return cap(word(1, 3))
    if k < .6: return R.choice(THINGS) + " " + cap(word(1, 2))
    if k < .8: return cap(word(1, 2)) + " in the " + R.choice(THINGS)
    return " ".join(cap(word(1, 2)) for _ in range(R.randint(2, 4)))

# Genres as files spell them, the common ones first, and how much of a library each is
GENRES = [("Rock", 9), ("Electronic", 8), ("Pop", 7), ("Soundtrack", 6), ("Alternative", 5), ("Classical", 5), ("Jazz", 4), ("Hip-Hop", 3.5), ("Ambient", 3.5),
          ("Trance", 3), ("House", 3), ("Indie Rock", 3), ("Folk", 2.5), ("Metal", 2.5), ("Drum & Bass", 2.5), ("Downtempo", 2.5), ("Synthpop", 2), ("New Wave", 2),
          ("Techno", 2), ("Trip-Hop", 2), ("Punk", 1.8), ("Country", 1.8), ("Blues", 1.5), ("Soul", 1.5), ("Funk", 1.5), ("Reggae", 1.3), ("R&B", 1.3), ("Disco", 1.2),
          ("Chillout", 1.2), ("Video Game", 1.2), ("Hard Rock", 1.1), ("Classic Rock", 1.1), ("Progressive Rock", 1), ("Celtic", 1), ("Latin", 1), ("World", 1),
          ("New Age", .9), ("Dubstep", .8), ("Breakbeat", .8), ("Industrial", .8), ("Grunge", .7), ("Psychedelic Rock", .7), ("Gospel", .6), ("Opera", .6), ("Baroque", .6),
          ("Big Band", .5), ("Swing", .5), ("Bossa Nova", .5), ("Christmas", .5), ("Children's", .4), ("Rap", .4), ("Heavy Metal", .4), ("Death Metal", .3),
          ("Bebop", .3), ("Medieval", .2), ("Choral", .2), ("Indian", .2), ("African", .2), ("Comedy", .2), ("Polka", .1)]
G_NAMES, G_WEIGHTS = [g for g, _ in GENRES], [w for _, w in GENRES]
def year(): return max(1956, min(2026, int(2026 - R.expovariate(1 / 17))))        # most from the last 40 years

# ---- artists, albums, songs
songs = []                                                   # (artist, album artist, album, no, of, title, genre, year, ms)
def album(artist, name, genre, y, by=None, tracks=None):
    n = tracks or max(1, min(40, int(R.lognormvariate(2.3, .45))))
    for i in range(n):
        g = genre if R.random() < .93 else R.choice(G_NAMES)
        if R.random() < .04: g = ""                          # a file that doesn't say
        ms = int(max(35, min(1500, R.lognormvariate(5.4, .42))) * 1000)
        songs.append((by[i % len(by)] if by else artist, artist, name, i + 1, n, title_name(), g, y if R.random() < .9 else 0, ms))

mock = {}
# The ones a search asks for by name
many = "The " + cap(word(2, 2)) + "s"                        # an artist with many albums
for i in range(24): album(many, title_name(), "Rock", 1969 + i * 2)
mock["artist_many"] = many
two = cap(word(2, 3)) + " " + cap(word(2, 2))               # one with two styles
for i in range(9): album(two, title_name(), "Drum & Bass" if i % 2 else "Ambient", 2001 + i * 2)
mock["artist_two_styles"] = two
series = "Late " + R.choice(THINGS) + " Sessions"          # compilations in a numbered series: found by words of the name
guests = [artist_name() for _ in range(300)]
for i in range(22): album("Various Artists", "%s %d" % (series, i + 1), "Downtempo", 1999 + i, by=R.sample(guests, 18), tracks=18)
mock["album_words"] = series.lower()
chill = "Deep " + cap(word(2, 2)) + " Chilled"
for i in range(6): album("Various Artists", "%s Vol. %d" % (chill, i + 1), "Chillout", 2001 + i, by=R.sample(guests, 30), tracks=30)
mock["album_words_2"] = chill.lower()
film = cap(word(2, 3))                                       # one name, several albums: a film, its sequel's score, a game
for who, kind, g in ((artist_name(), "Original Motion Picture Soundtrack", "Soundtrack"), (artist_name(), "Original Motion Picture Soundtrack", "Soundtrack"), (artist_name(), "Original Game Soundtrack", "Video Game")):
    album(who, "%s (%s)" % (film, kind), g, year(), tracks=R.randint(16, 28))
mock["album_name"] = film
mock["genre"] = "Soundtrack"

# and everybody else: a few with hundreds of songs, most with a handful
while len(songs) < SONGS * .96:
    a = artist_name()
    g = R.choices(G_NAMES, G_WEIGHTS)[0]
    y = year()
    for i in range(max(1, min(30, int(R.paretovariate(1.6))))):
        if len(songs) >= SONGS * .96: break
        name = title_name() if R.random() < .97 else R.choice(["Greatest Hits", "Live", "Remixes", "The Best Of", "Singles"])
        if g in ("Soundtrack", "Video Game") and R.random() < .6: name += " (Original %s Soundtrack)" % ("Game" if g == "Video Game" else "Motion Picture")
        album(a, name, g, min(2026, y + i * R.randint(1, 3)))
songs = songs[:int(SONGS * .96)]
copies = [(s, R.choice(["mp3", "flac"])) for s in R.sample(songs, SONGS - len(songs))]      # the same recording as another file

# ---- files
def comment(k, v): b = ("%s=%s" % (k, v)).encode(); return struct.pack("<I", len(b)) + b
def flac(s):
    artist, by, alb, no, of, title, genre, y, ms = s
    rate = 44100
    info = struct.pack(">HH", 4096, 4096) + bytes(6) + struct.pack(">Q", rate << 44 | 1 << 41 | 15 << 36 | ms * rate // 1000) + bytes(16)
    tags = [comment("TITLE", title), comment("ARTIST", artist), comment("ALBUM", alb), comment("ALBUMARTIST", by), comment("TRACKNUMBER", "%d/%d" % (no, of))]
    if genre: tags.append(comment("GENRE", genre))
    if y: tags.append(comment("DATE", str(y)))
    vc = struct.pack("<I", 7) + b"mocklib" + struct.pack("<I", len(tags)) + b"".join(tags)
    return b"fLaC" + bytes([0]) + struct.pack(">I", len(info))[1:] + info + bytes([0x84]) + struct.pack(">I", len(vc))[1:] + vc
def ss(n): return bytes((n >> k) & 127 for k in (21, 14, 7, 0))
def frame(i, text): b = b"\3" + text.encode(); return i + ss(len(b)) + b"\0\0" + b
def mp3(s):
    artist, by, alb, no, of, title, genre, y, ms = s
    f = frame(b"TIT2", title) + frame(b"TPE1", artist) + frame(b"TALB", alb) + frame(b"TPE2", by) + frame(b"TRCK", "%d/%d" % (no, of))
    if genre: f += frame(b"TCON", genre)
    if y: f += frame(b"TDRC", str(y))
    # MPEG-1 layer III, 128 kbit/s, 44.1 kHz, stereo, 417 bytes a frame: the first one has a Xing header that says how many frames the song has
    body = bytearray(417)
    body[0:4] = b"\xff\xfb\x90\x00"
    body[36:40] = b"Xing"
    struct.pack_into(">III", body, 40, 3, ms * 441 // 11520, ms * 16)
    silent = b"\xff\xfb\x90\x00" + bytes(413)
    return b"ID3\4\0\0" + ss(len(f)) + f + bytes(body) + silent + silent           # two more, so that a reader finds its footing
def safe(s): return "".join(c if c.isalnum() or c in " .-()&'," else "_" for c in s).strip(" .")[:60] or "_"

made, bytes_ = 0, 0
def write(s, ext, extra=""):
    global made, bytes_
    d = os.path.join(out, "Music", safe(s[1]), safe(s[2]) + extra)
    os.makedirs(d, exist_ok=True)
    b = flac(s) if ext == "flac" else mp3(s)
    with open(os.path.join(d, "%02d %s.%s" % (s[3], safe(s[5]), ext)), "wb") as f: f.write(b)
    made += 1; bytes_ += len(b)
for s in songs: write(s, "flac" if R.random() < .55 else "mp3")
for s, ext in copies: write(s, ext, " (copy)")

# ---- four that play: soundscapes, which a deck makes up as it plays them, so they take no room
d = os.path.join(out, "Music", "Playable")
os.makedirs(d, exist_ok=True)
for name, scene, more in (("Mock Brook", "brook", "flow = 0.45\nbubbles = 1\n"), ("Mock Rain", "rain", "rain = 0.45\nleaves = 0.6\n"), ("Mock Storm", "rain", "rain = 0.8\nthunder = 0.6\n"), ("Mock Waves", "surf", "size = 0.55\nperiod = 12.5\n")):
    with open(os.path.join(d, name + ".scape"), "w") as f: f.write("scene = %s\ntitle = %s\nlength = 10 min\nfade = 5\n%s" % (scene, name, more))
mock["playable"] = "Mock Brook"

with open(os.path.join(out, "mock.txt"), "w") as f:
    f.write("songs=%d\n" % (made + 4))
    for k, v in mock.items(): f.write("%s=%s\n" % (k, v))
artists = len({s[1] for s in songs}); albums = len({(s[1], s[2]) for s in songs})
print("%d files, %.1f MB: %d artists, %d albums, %d genres, %d copies; and 4 soundscapes that play" % (made, bytes_ / 1e6, artists, albums, len(G_NAMES), len(copies)))
