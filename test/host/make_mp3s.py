"""make_mp3s.py CBR.mp3 VBR.mp3 COVER.jpg OUT_DIR: MP3s with every kind of ID3 tag, from two untagged ones."""
import struct, sys
cbr, vbr, cover = (open(p, "rb").read() for p in sys.argv[1:4])
out = sys.argv[4]

def ss(n): return bytes((n >> s) & 127 for s in (21, 14, 7, 0))
def tag(ver, frames, flags=0): return b"ID3" + bytes([ver, 0, flags]) + ss(len(frames)) + frames
def f3(i, b): return i + struct.pack(">I", len(b)) + b"\0\0" + b
def f4(i, b, fl=0): return i + ss(len(b)) + bytes([0, fl]) + b
def f2(i, b): return i + struct.pack(">I", len(b))[1:] + b
def w(name, *parts): open(f"{out}/{name}", "wb").write(b"".join(parts))
u16 = lambda s: b"\1" + s.encode("utf-16")                      # with BOM
apic = b"\0image/jpeg\0\3\0" + cover

# v2.3, UTF-16, numeric genre, padding, cover after a back cover
w("v23.mp3", tag(3, f3(b"TIT2", u16("Jóga – 音楽")) + f3(b"TPE1", u16("Björk")) + f3(b"TALB", u16("Homogenic")) +
  f3(b"TCON", b"\0(17)") + f3(b"TRCK", b"\x002/10") + f3(b"TYER", b"\x001997") + f3(b"APIC", b"\0image/jpeg\0\4\0NOTTHEFRONT") + f3(b"APIC", apic) + bytes(500)), cbr)
# as Windows Media Player leaves them: the album's number between others of its own
wm = lambda name, b: f3(b"PRIV", name + b"\0" + b)
w("wm.mp3", tag(3, wm(b"WM/MediaClassPrimaryID", bytes(16)) + f3(b"TALB", b"\0Wide") + wm(b"WM/WMCollectionID", bytes(range(1, 17))) + wm(b"WM/WMContentID", bytes([9] * 16))), cbr)
w("wm0.mp3", tag(3, wm(b"WM/WMCollectionID", bytes(16)) + wm(b"WM/WMCollectionID", b"short") + wm(b"WM/WMCollectionID", bytes(99))), cbr)
# v2.4, UTF-8, two values, unsynchronised picture frame with a data length
un = cover.replace(b"\xff\x00", b"\xff\x00\x00").replace(b"\xff\xe0", b"\xff\x00\xe0")
un = bytearray()
for i, c in enumerate(apic):
    un.append(c)
    if c == 255 and i + 1 < len(apic) and (apic[i + 1] >= 0xE0 or apic[i + 1] == 0): un.append(0)
w("v24.mp3", tag(4, f4(b"TIT2", b"\3" + "Été".encode()) + f4(b"TPE1", b"\3First\0Second") + f4(b"TPE2", b"\3Various") +
  f4(b"TALB", b"\3Album") + f4(b"TCON", b"\3" + b"Synthpop") + f4(b"TRCK", b"\x007") + f4(b"TDRC", b"\3" + b"2003-05-06") + f4(b"APIC", ss(len(apic)) + bytes(un), 3)), vbr)
# old iTunes: v2.4 with plain instead of syncsafe sizes
w("itunes.mp3", tag(4, b"TIT2" + struct.pack(">I", 200) + b"\0\0" + b"\0" + b"x" * 199 + f4(b"TPE1", b"\3Plain")), cbr)
# v2.2 with a whole-tag unsync flag
fr = f2(b"TT2", b"\0Old") + f2(b"TP1", b"\0Timer") + f2(b"PIC", b"\0JPG\3\0" + cover)
w("v22.mp3", tag(2, fr.replace(b"\xff", b"\xff\x00"), 0x80), cbr)
# ID3v1.1 only, Latin-1
v1 = b"TAG" + "Señor".encode("latin-1").ljust(30) + b"Los Uno".ljust(30, b"\0") + b"LP".ljust(30, b"\0") + b"1999" + bytes(28) + b"\0\5" + bytes([8])
w("v1.mp3", cbr, v1)
# no tags; junk before the first frame, a damaged stretch in the middle, cut off at the end
w("junk.mp3", bytes(range(256)) * 3, cbr[:40000], b"\xff\xfb" * 300, cbr[40000:-100])
w("not.mp3", b"\xff\xfbhello" * 4000)
w("short.mp3", b"ID3\4\0\0\x7f\x7f\x7f\x7f")
