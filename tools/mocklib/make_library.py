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
# ---- where the files go: the shape of a large real library that grew over many years, in numbers only
# Not one folder an album under one an artist. Counted in such a library of 39,398 songs in 7,936 folders, by how many folders are above:
#   - at the top 587 folders. Nearly all hold only folders: 342 one, 105 two, 54 three, ... one 117. Eight hold songs, one of them 770
#   - below those 1,282, nearly all albums: a fifth with one song, half with 10 to 14. One holds 2,559 folders and 1,910 loose songs
#   - in that one, 448 are albums; the others an artist's, holding only folders (1,755 one, 165 two, ... one 126) and some pictures
#   - below those 3,281 albums, and here are the small ones: 1,916 with one song, a mean of under 5. 108 hold discs instead or as well
#   - 192 discs, 71 of them empty, and a few with empty folders in them
#   - songs by how many folders are above them: 1: 2 %, 2: 37 %, 3: 17 %, 4: 38 %, 5: 4 %
#   - file names: 44 % "07 Title", half with no number ("Artist - Title", "Title"), a few "107 Title", "1-07 Title", "07. Title"; a quarter
#     with _ for spaces; and a third as many files that are no songs: 4,000 beside songs, 10,000 pictures in the folders above them
EDGES = ((1, 1), (2, 2), (3, 4), (5, 9), (10, 14), (15, 19), (20, 24), (25, 29), (30, 39), (40, 49), (50, 59), (60, 90))   # songs in a folder
PER = {2: (200, 33, 55, 184, 601, 150, 36, 15, 1, 0, 1, 1), 3: (21, 13, 23, 65, 193, 72, 33, 16, 16, 8, 2, 8),             # by folders above
         4: (1916, 162, 163, 258, 487, 125, 60, 13, 9, 7, 4, 3), 5: (23, 1, 7, 8, 17, 10, 17, 14, 14, 2, 0, 0)}
def few(weights):
    k = R.choices([k for k, _ in weights], [w for _, w in weights])[0]
    return R.randint(*k) if isinstance(k, tuple) else k
def size(above): return R.randint(*R.choices(EDGES, PER[above])[0])
# folders in a folder that has any
TOPS = ((1, 342), (2, 105), (3, 54), (4, 31), (5, 11), ((6, 7), 22), ((8, 10), 5), ((11, 15), 4), ((16, 25), 2))
ARTISTS = ((1, 1755), (2, 165), (3, 84), (4, 50), (5, 18), ((6, 7), 21), ((8, 10), 15), ((11, 15), 6), ((16, 25), 8), ((26, 50), 1))
DISCS = ((1, 58), (2, 40), (3, 2), (4, 5), ((6, 13), 3))

# a name a card can hold as it is: FAT and exFAT drop spaces and dots at the end of a name, so none is left there, not by the cutting either
def safe(s, most=60): return "".join(c if c.isalnum() or c in " .-()&',_" else "_" for c in s)[:most].strip(" .") or "_"

class Dir:
    def __init__(self, up, kind, want=0, name=None):
        self.up, self.kind, self.want, self.name, self.used, self.style, self.made = up, kind, want, name, set(), None, False
        self.above = up.above + 1 if up else 0                # how many folders are above a song in it
        self.pictures = 0
    def depth(self): return self.above
def unique(d, name, ext=""):                                # a card takes A and a for one name
    base, k = name, 1
    while (name + ext).lower() in d.used: k += 1; name = "%s (%d)" % (base, k)
    d.used.add((name + ext).lower())
    return name + ext
def under(text): return text.replace(" ", "_") if R.random() < .24 else text

root = Dir(None, "root", name="Music")
slots, empty, folders = [], [], []                          # the folders that get songs, in the order they are filled; those that get none
def songs_in(up, kind, n, name=None): d = Dir(up, kind, max(1, int(n)), name); slots.append(d); return d
N = len(songs) + len(copies)
part = N / 39398.0
def times(n): return max(1, int(round(n * part)))

def album(up):                                              # 4 above, in an artist's folder in the big one: songs, or discs, or both
    if R.random() >= 108 / 3281.0: return songs_in(up, "album", size(4))
    a = songs_in(up, "album", size(4)) if R.random() < 48 / 108.0 else Dir(up, "album")
    how = R.choice(("CD%d", "Disc %d", "CD %d"))
    for i in range(few(DISCS)):
        r = R.random()
        if r < .59: songs_in(a, "disc", size(5), how % (i + 1))
        else:
            d = Dir(a, "disc", name=how % (i + 1)); empty.append(d)
            if r > .96: empty.extend(Dir(d, "disc", name="Scans %d" % (k + 1)) for k in range(R.randint(2, 3)))
    return a
def artist(n=0):                                            # in the big one: an artist's folder with albums in it, and pictures
    a = Dir(big, "artist"); folders.append(a)
    if R.random() < 22 / 2124.0: slots.append(a); a.want = size(3)                    # a few with loose songs too
    for _ in range(n or few(ARTISTS)): album(a)
    a.pictures = R.randint(1, 9) if R.random() < .9 else 0
def a_top(n=0):                                             # at the top: a folder with an album or a few
    t = Dir(root, "artist")
    for _ in range(n or few(TOPS)): songs_in(t, "album", size(2))

big_top = Dir(root, "fixed", name="Collection")
big = songs_in(big_top, "fixed", 1910 * part, "Albums")      # 1,910 loose songs, and beside them some 2,500 folders
for _ in range(times(448)): songs_in(big, "album", size(3))                           # albums straight in it, 3 above
for _ in range(times(2110)): artist()
artist(times(126))
for name, n in (("Soundtracks", 6), ("Series", 3), ("Live", 1), ("Radio", 1)):          # and the few beside it that hold folders too
    d = Dir(big_top, "fixed", name=name)
    for _ in range(times(n)): songs_in(d, "album", size(3))
for _ in range(times(574)): a_top()
t = Dir(root, "fixed", name="Compilations")
for _ in range(times(117)): songs_in(t, "album", size(2))
for n, name in ((770, "Singles"), (149, "Mixes"), (22, "Unsorted"), (17, "New"), (12, "From the Radio"), (7, "Keep"), (3, "Demos"), (1, "Test")):
    songs_in(root, "fixed", n * part, name)                                             # 1 above
for name in ("Incoming", "Old"): empty.append(Dir(root, "fixed", name=name))
many = [d for d in slots if d.want >= 5 and d.kind != "fixed"]                          # the counts above give about as many songs as there are:
while sum(d.want for d in slots) < N and len(many) > N // 20: R.choice(many).want += 1   # the rest goes to albums, or comes from them
while sum(d.want for d in slots) < N: a_top()
left = sum(d.want for d in slots) - N
while left > 0:
    d = R.choice(many)
    if d.want > 5: d.want -= 1; left -= 1

def name_of(d, s):                                          # a folder is named when its first song comes, after that song
    if d.up: name_of(d.up, s)
    if d.name: return
    artist, by, alb, y = s[0], s[1], s[2], s[7]
    if d.kind == "artist": text = by
    else: text = few(((alb, 50), ("%s - %s" % (by, alb), 30), ("%s (%d)" % (alb, y) if y else alb, 10), ("%s - %d - %s" % (by, y, alb) if y else alb, 10)))
    d.name = unique(d.up, under(safe(text)))
def path_of(d): return os.path.join(path_of(d.up), d.name) if d.up else os.path.join(out, d.name)
STYLES = (("%(no)02d %(title)s", 440), ("%(artist)s - %(title)s", 300), ("%(title)s", 215), ("1%(no)02d %(title)s", 15), ("1-%(no)02d %(title)s", 14), ("%(no)02d. %(title)s", 13))
BESIDE_IN = {3: .6, 4: .18, 5: .4}                          # how many of the folders with songs have any, by folders above
BESIDE = ("cover.jpg", "folder.jpg", "back.jpg", "front.png", "list.m3u", "info.nfo", "check.sfv", "notes.txt", "booklet.jpg", "disc.png")

made, bytes_, beside = 0, 0, 0
def write(d, s, ext):
    global made, bytes_, beside
    name_of(d, s)
    here = path_of(d)
    if not d.made:
        os.makedirs(here, exist_ok=True)
        d.made = True
        d.style = few(STYLES)
        d.under = R.random() < .24
        for n in R.sample(BESIDE, R.randint(1, 8)) if R.random() < BESIDE_IN.get(d.above, 0) else ():   # what is no song: nothing in it, so it takes no room
            open(os.path.join(here, unique(d, n)), "wb").close(); beside += 1
    text = safe(d.style % {"no": s[3], "title": s[5], "artist": s[0]}, 80)
    if d.under: text = text.replace(" ", "_")
    text = text[:max(8, 236 - len(here) + len(out))].strip(" .")                          # a deck takes paths of up to 255 bytes
    b = flac(s) if ext == "flac" else mp3(s)
    with open(os.path.join(here, unique(d, text, "." + ext)), "wb") as f: f.write(b)
    made += 1; bytes_ += len(b)
todo = [(s, "mp3" if R.random() < .96 else "flac") for s in songs] + list(copies)             # nearly all of it MP3, as such a library is
at = 0
for d in slots:
    for s, ext in todo[at:at + d.want]: write(d, s, ext)
    at += d.want
for i in range(int(202 * part)): open(os.path.join(path_of(big), unique(big, "picture %d.jpg" % i)), "wb").close(); beside += 1
for d in empty + folders:                                   # folders with nothing in them, and the pictures in an artist's folder
    name_of(d, R.choice(songs))
    os.makedirs(path_of(d), exist_ok=True)
    for i in range(d.pictures): open(os.path.join(path_of(d), unique(d, R.choice(("artist", "photo", "live", "logo")) + " %d.jpg" % (i + 1))), "wb").close(); beside += 1

# ---- four that play: soundscapes, which a deck makes up as it plays them, so they take no room
d = os.path.join(out, "Music", "Playable")
os.makedirs(d, exist_ok=True)
for name, scene, more in (("Mock Brook", "brook", "flow = 0.45\nbubbles = 1\n"), ("Mock Rain", "rain", "rain = 0.45\nleaves = 0.6\n"), ("Mock Storm", "rain", "rain = 0.8\nthunder = 0.6\n"), ("Mock Waves", "surf", "size = 0.55\nperiod = 12.5\n")):
    with open(os.path.join(d, name + ".scape"), "w") as f: f.write("scene = %s\ntitle = %s\nlength = 10 min\nfade = 5\n%s" % (scene, name, more))
mock["playable"] = "Mock Brook"
mock["big_folder"] = "Collection/Albums"                     # the one with thousands of names in it

# every file and folder as of one moment, on an even second: a card keeps time in steps of two seconds, and a deck reads a file again whose time changed
WHEN = 1767225600                                           # 2026-01-01 00:00 UTC
for d, _, files in os.walk(os.path.join(out, "Music"), topdown=False):
    for n in files: os.utime(os.path.join(d, n), (WHEN, WHEN))
    os.utime(d, (WHEN, WHEN))

with open(os.path.join(out, "mock.txt"), "w") as f:
    f.write("songs=%d\n" % (made + 4))
    for k, v in mock.items(): f.write("%s=%s\n" % (k, v))
artists = len({s[1] for s in songs}); albums = len({(s[1], s[2]) for s in songs})
folders = sum(len(ds) for _, ds, _ in os.walk(os.path.join(out, "Music")))
print("%d files, %.1f MB, in %d folders, %d of them at the top, with %d files that are no songs: %d artists, %d albums, %d genres, %d copies; and 4 soundscapes that play"
      % (made, bytes_ / 1e6, folders, len(os.listdir(os.path.join(out, "Music"))), beside, artists, albums, len(G_NAMES), len(copies)))
