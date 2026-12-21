#!/usr/bin/env python3
"""Tiny MP4 inspector for Tape Deck host tests (no third-party deps).

  mp4dump.py tree FILE            print the box tree
  mp4dump.py aus FILE OUT         extract raw AAC access units as <u16 len><bytes> records
  mp4dump.py tags FILE            print iTunes-style tags (ilst) as JSON
"""
import json
import struct
import sys

CONTAINERS = {b"moov", b"trak", b"mdia", b"minf", b"stbl", b"udta", b"dinf", b"ilst", b"edts"}


def boxes(data, start, end):
    pos = start
    while pos + 8 <= end:
        size, typ = struct.unpack(">I4s", data[pos:pos + 8])
        hdr = 8
        if size == 1:
            size = struct.unpack(">Q", data[pos + 8:pos + 16])[0]
            hdr = 16
        elif size == 0:
            size = end - pos
        if size < hdr or pos + size > end:
            raise ValueError(f"bad box {typ!r} at {pos} size {size}")
        yield typ, pos, hdr, size
        pos += size


def children(data, typ, pos, hdr, size):
    body = pos + hdr
    if typ == b"meta":
        body += 4  # full box
    return boxes(data, body, pos + size)


def find(data, path, start=0, end=None):
    end = len(data) if end is None else end
    for typ, pos, hdr, size in boxes(data, start, end):
        if typ == path[0]:
            if len(path) == 1:
                return pos, hdr, size
            body = pos + hdr + (4 if typ == b"meta" else 0)
            r = find(data, path[1:], body, pos + size)
            if r:
                return r
    return None


def tree(data, start=0, end=None, depth=0):
    end = len(data) if end is None else end
    for typ, pos, hdr, size in boxes(data, start, end):
        print("  " * depth + f"{typ.decode('latin-1')} @{pos} size={size}")
        if typ in CONTAINERS or typ == b"meta":
            body = pos + hdr + (4 if typ == b"meta" else 0)
            tree(data, body, pos + size, depth + 1)


def full_box_body(data, path):
    pos, hdr, size = find(data, path)
    return pos + hdr + 4, pos + size


def sample_table(data):
    stbl = [b"moov", b"trak", b"mdia", b"minf", b"stbl"]
    b, _ = full_box_body(data, stbl + [b"stsz"])
    fixed, count = struct.unpack(">II", data[b:b + 8])
    sizes = [fixed] * count if fixed else list(struct.unpack(f">{count}I", data[b + 8:b + 8 + 4 * count]))
    b, _ = full_box_body(data, stbl + [b"stsc"])
    n = struct.unpack(">I", data[b:b + 4])[0]
    stsc = [struct.unpack(">III", data[b + 4 + 12 * i:b + 16 + 12 * i]) for i in range(n)]
    r = find(data, stbl + [b"stco"])
    if r:
        b = r[0] + r[1] + 4
        n = struct.unpack(">I", data[b:b + 4])[0]
        offs = list(struct.unpack(f">{n}I", data[b + 4:b + 4 + 4 * n]))
    else:
        b, _ = full_box_body(data, stbl + [b"co64"])
        n = struct.unpack(">I", data[b:b + 4])[0]
        offs = list(struct.unpack(f">{n}Q", data[b + 4:b + 4 + 8 * n]))
    # expand stsc
    out, si = [], 0
    for ci, off in enumerate(offs, start=1):
        spc = 0
        for first, per, _ in stsc:
            if ci >= first:
                spc = per
        for _ in range(spc):
            if si >= len(sizes):
                break
            out.append((off, sizes[si]))
            off += sizes[si]
            si += 1
    return out


def tags(data):
    r = find(data, [b"moov", b"udta", b"meta", b"ilst"])
    result = {}
    if not r:
        return result
    pos, hdr, size = r
    for typ, ipos, ihdr, isize in boxes(data, pos + hdr, pos + size):
        name = typ.decode("latin-1")
        mean = nm = None
        for t2, p2, h2, s2 in boxes(data, ipos + ihdr, ipos + isize):
            body = data[p2 + h2:p2 + s2]
            if t2 == b"mean":
                mean = body[4:].decode()
            elif t2 == b"name":
                nm = body[4:].decode()
            elif t2 == b"data":
                kind = struct.unpack(">I", body[:4])[0]
                payload = body[8:]
                key = f"----:{mean}:{nm}" if name == "----" else name
                if kind == 1:
                    result[key] = payload.decode("utf-8")
                elif kind in (13, 14):
                    result[key] = f"<image {len(payload)} bytes, {'jpeg' if kind == 13 else 'png'}>"
                elif name == "trkn":
                    _, no, total = struct.unpack(">HHH", payload[:6])
                    result[key] = [no, total]
                else:
                    result[key] = payload.hex()
    return result


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    data = open(path, "rb").read()
    if cmd == "tree":
        tree(data)
    elif cmd == "aus":
        with open(sys.argv[3], "wb") as out:
            for off, size in sample_table(data):
                out.write(struct.pack("<H", size) + data[off:off + size])
        print(len(sample_table(data)))
    elif cmd == "tags":
        print(json.dumps(tags(data), indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
