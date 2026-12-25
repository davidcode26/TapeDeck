#!/usr/bin/env python3
"""Tiny Ogg Opus inspector for the host tests (no dependencies).

  oggdump.py caf2pkts CAF OUT    Opus packets from a CoreAudio .caf as <u16 le len><bytes>; prints priming
  oggdump.py check FILE [COVER]  verify pages/CRC/sequence/granules, print header + tags as JSON,
                                 optionally write the embedded cover to COVER
  oggdump.py pkts FILE OUT       audio packets as <u16 le len><bytes>
"""
import base64, json, struct, sys

def crc_table():
    t = []
    for i in range(256):
        r = i << 24
        for _ in range(8):
            r = ((r << 1) ^ 0x04C11DB7) if r & 0x80000000 else (r << 1)
        t.append(r & 0xFFFFFFFF)
    return t
CRC = crc_table()

def ogg_crc(b):
    c = 0
    for x in b:
        c = ((c << 8) ^ CRC[((c >> 24) ^ x) & 0xFF]) & 0xFFFFFFFF
    return c

def pages(data):
    pos = 0
    while pos < len(data):
        assert data[pos:pos + 4] == b"OggS", f"no capture pattern at {pos}"
        flags, gran, serial, seq, crc, nseg = struct.unpack_from("<BqIIIB", data, pos + 5)
        lacing = data[pos + 27:pos + 27 + nseg]
        body = sum(lacing)
        end = pos + 27 + nseg + body
        assert end <= len(data), "truncated page"
        raw = bytearray(data[pos:end]); raw[22:26] = b"\0\0\0\0"
        assert ogg_crc(raw) == crc, f"bad CRC on page {seq}"
        yield dict(flags=flags, granule=gran, serial=serial, seq=seq, lacing=lacing,
                   body=data[pos + 27 + nseg:end], offset=pos)
        pos = end

def packets(data):
    """yields (packet bytes, page) for every packet completed on a page"""
    cur = b""
    for p in pages(data):
        o = 0
        for l in p["lacing"]:
            cur += p["body"][o:o + l]; o += l
            if l < 255:
                yield cur, p
                cur = b""

def check(path, cover_out=None):
    data = open(path, "rb").read()
    pl = list(pages(data))
    assert pl[0]["flags"] & 2 and not any(p["flags"] & 2 for p in pl[1:]), "BOS"
    assert pl[-1]["flags"] & 4 and not any(p["flags"] & 4 for p in pl[:-1]), "EOS only on last page"
    assert [p["seq"] for p in pl] == list(range(len(pl))), "page sequence"
    assert len({p["serial"] for p in pl}) == 1, "serial"
    pk = list(packets(data))
    head, tags = pk[0][0], pk[1][0]
    assert head[:8] == b"OpusHead" and tags[:8] == b"OpusTags"
    _, ver, ch, pre, rate, gain, fam = struct.unpack_from("<8sBBHIhB", head)
    audio_start = pk[1][1]["seq"] + 1
    for p in pl[:audio_start]:
        assert p["granule"] == 0, "header pages must have granule 0"
    grans = [p["granule"] for p in pl[audio_start:]]
    assert grans == sorted(grans), "granules must not decrease"
    # tags
    vlen = struct.unpack_from("<I", tags, 8)[0]
    o = 12 + vlen
    n = struct.unpack_from("<I", tags, o)[0]; o += 4
    out = {}
    for _ in range(n):
        l = struct.unpack_from("<I", tags, o)[0]; o += 4
        k, v = tags[o:o + l].decode().split("=", 1); o += l
        if k == "METADATA_BLOCK_PICTURE":
            b = base64.b64decode(v)
            typ, ml = struct.unpack_from(">II", b); mime = b[8:8 + ml].decode()
            q = 8 + ml; dl = struct.unpack_from(">I", b, q)[0]; q += 4 + dl
            w, h, depth, cols, size = struct.unpack_from(">IIIII", b, q); img = b[q + 20:q + 20 + size]
            assert len(img) == size and img[:2] == b"\xff\xd8"
            if cover_out:
                open(cover_out, "wb").write(img)
            v = f"<type {typ} {mime} {w}x{h} {size} bytes>"
        out[k] = v
    padding = len(tags) - o
    audio = len(pk) - 2
    print(json.dumps(dict(channels=ch, pre_skip=pre, input_rate=rate, pages=len(pl), audio_packets=audio,
                          end_granule=grans[-1], duration_s=round((grans[-1] - pre) / 48000, 4),
                          tags_padding=padding, tags=out), ensure_ascii=False, indent=1))

def write_pkts(pkts, out):
    with open(out, "wb") as f:
        for p in pkts:
            f.write(struct.pack("<H", len(p)) + p)

def caf2pkts(path, out):
    d = open(path, "rb").read()
    assert d[:4] == b"caff"
    pos, chunks = 8, {}
    while pos < len(d):
        typ = d[pos:pos + 4]; size = struct.unpack_from(">q", d, pos + 4)[0]
        if size == -1: size = len(d) - pos - 12
        chunks[typ] = d[pos + 12:pos + 12 + size]; pos += 12 + size
    pakt = chunks[b"pakt"]
    npk, valid, prime, rem = struct.unpack_from(">qqii", pakt)
    sizes, o = [], 24
    for _ in range(npk):
        v = 0
        while True:
            b = pakt[o]; o += 1; v = (v << 7) | (b & 0x7F)
            if not b & 0x80: break
        sizes.append(v)
    data = chunks[b"data"][4:]
    pk, o = [], 0
    for s in sizes:
        pk.append(data[o:o + s]); o += s
    write_pkts(pk, out)
    print(json.dumps(dict(packets=npk, valid_frames=valid, priming=prime, remainder=rem)))

def main():
    cmd = sys.argv[1]
    if cmd == "caf2pkts": caf2pkts(sys.argv[2], sys.argv[3])
    elif cmd == "check": check(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None)
    elif cmd == "pkts":
        data = open(sys.argv[2], "rb").read()
        write_pkts([p for p, _ in list(packets(data))[2:]], sys.argv[3])
    else: sys.exit(__doc__)

if __name__ == "__main__":
    main()
