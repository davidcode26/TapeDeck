"""Songs with lyrics in their tags, written by hand from the formats' specifications. Usage: ref.m4a out_dir"""
import struct, sys
ref, out = sys.argv[1:]
ss = lambda n: bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127])
def id3(ver, frames, flags=0):
    b = b"".join(k + (ss(len(d)) if ver == 4 else struct.pack(">I", len(d)) if ver == 3 else struct.pack(">I", len(d))[1:]) + (b"\0\0" if ver > 2 else b"") + d for k, d in frames)
    if flags & 0x80: b = b.replace(b"\xff", b"\xff\0")
    return b"ID3" + bytes([ver, 0, flags]) + ss(len(b)) + b
def put(name, data): open(f"{out}/{name}", "wb").write(data)
u16 = lambda s: b"\xff\xfe" + s.encode("utf-16-le")
LRC = "[00:01.50]Björk sings\r\n[00:03.00]日本\r\n[00:04.00]"
put("uslt_lrc.mp3", id3(3, [(b"TIT2", b"\0x"), (b"USLT", b"\x01eng" + u16("desc") + b"\0\0" + u16(LRC))]))
put("uslt_plain.mp3", id3(4, [(b"USLT", b"\x03eng\0" + "One\nTwo é".encode())]))
put("uslt_latin.mp3", id3(3, [(b"USLT", b"\0engd\0caf\xe9 \xff\xe0\nb")], 0x80))
put("ult.mp3", id3(2, [(b"ULT", b"\0eng\0old\ntag")]))
t = lambda *a: b"".join(s.encode() + b"\0" + struct.pack(">I", ms) for s, ms in a)
put("sylt.mp3", id3(3, [(b"USLT", b"\0eng\0plain"), (b"SYLT", b"\x03eng\x02\x01\0" + t(("First", 1500), ("", 2500), ("Second", 61003)))]))
put("sylt_syl.mp3", id3(4, [(b"SYLT", b"\x03eng\x02\x01d\0" + t(("Hel", 1000), ("lo ", 1200), ("you", 1400), ("\nNew", 5000), (" line", 5300)))]))
put("sylt_u16.mp3", id3(3, [(b"SYLT", b"\x01eng\x02\x01" + u16("") + b"\0\0" + u16("Zwölf") + b"\0\0" + struct.pack(">I", 7000))]))
put("sylt_frames.mp3", id3(3, [(b"SYLT", b"\x03eng\x01\x01\0" + t(("x", 9))), (b"USLT", b"\0eng\0fallback")]))
put("none.mp3", id3(3, [(b"TIT2", b"\0x")]))
# M4A: Apple's file with its own udta blanked and iTunes-style lyrics added to moov
d = open(ref, "rb").read(); box = lambda k, b: struct.pack(">I", len(b) + 8) + k + b; o = b""; p = 0
lyr = box(b"udta", box(b"meta", b"\0\0\0\0" + box(b"hdlr", bytes(8) + b"mdirappl" + bytes(9)) + box(b"ilst", box(b"\xa9nam", box(b"data", b"\0\0\0\1\0\0\0\0T")) + box(b"\xa9lyr", box(b"data", b"\0\0\0\1\0\0\0\0" + LRC.replace("\r\n", "\r").encode())))))
while p < len(d):
    n, k = struct.unpack(">I4s", d[p:p + 8]); n = n or len(d) - p
    if n == 1: n = struct.unpack(">Q", d[p + 8:p + 16])[0]
    b = d[p:p + n]; p += n
    if k == b"moov": b = box(b"moov", b[8:].replace(b"udta", b"free") + lyr)
    o += b
assert b"\xa9lyr" in o; put("lyr.m4a", o)
# Opus: the reader ignores page checksums
def page(seq, gran, pkt, flags):
    seg = []; n = len(pkt)
    while n >= 255: seg.append(255); n -= 255
    seg.append(n); return b"OggS\0" + bytes([flags]) + struct.pack("<qIII", gran, 7, seq, 0) + bytes([len(seg)]) + bytes(seg) + pkt
def opus(*tags):
    c = b"OpusTags" + struct.pack("<I", 1) + b"v" + struct.pack("<I", len(tags)) + b"".join(struct.pack("<I", len(x.encode())) + x.encode() for x in tags)
    return page(0, 0, b"OpusHead\1\2" + struct.pack("<HIhB", 312, 48000, 0, 0), 2) + page(1, 0, c, 0) + page(2, 1272, b"\xfc123", 4)
put("both.opus", opus("TITLE=x", "UNSYNCEDLYRICS=u", "lyrics=plain", "SyncedLyrics=" + LRC, "LYRICS=again"))
put("plain.opus", opus("LYRICS=One\nTwo"))
put("none.opus", opus("TITLE=LYRICS=no"))
