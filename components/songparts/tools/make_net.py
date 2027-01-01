#!/usr/bin/env python3
"""The model for where there is no Core ML: python3 tools/make_net.py Ear8.mlpackage ear8.net

It takes the very weights out of what make_model.py made, 8-bit numbers and all, and puts them in the order in which songparts/net.h reads them. So both say
the same, up to rounding. Needs a Mac with Xcode, which writes the model out as text, and Python 3, and nothing else.

The file, little-endian: "EARNET1\\0", how many tables (32 bits), 0. For each table its kind, rows, columns and place in the file (32 bits each), each
beginning at a multiple of 64. Kind 0: 32-bit floats, row by row. Kind 1, weights: a float for each row that its numbers are multiplied by, then 16 rows at a
time, column by column, as 8-bit numbers; missing rows are 0."""
import array, os, re, struct, subprocess, sys, tempfile

def main(package, out):
    with tempfile.TemporaryDirectory() as d:
        subprocess.run(['xcrun', 'coremlcompiler', 'compile', package, d], check=True, stdout=subprocess.DEVNULL)
        c = [os.path.join(d, n) for n in os.listdir(d) if n.endswith('.mlmodelc')][0]
        text, blob = open(os.path.join(c, 'model.mil')).read(), open(os.path.join(c, 'weights', 'weight.bin'), 'rb').read()

    def bytes_at(at, n):                                     # a header of 64 bytes stands before each: where it is and how long
        magic, _, size, where = struct.unpack_from('<IIQQ', blob, at)
        assert magic == 0xDEADBEEF and size == n, (at, n)
        return blob[where:where + n]
    halves = lambda b: array.array('f', struct.unpack('<%de' % (len(b) // 2), b))
    def size(shape):
        n = 1
        for i in shape: n *= i
        return n

    floats, weights, places = {}, {}, []
    FILE = r'tensor<(\w+), \[([\d, ]+)\]>\(BLOBFILE\(path = string\("[^"]*"\), offset = uint64\((\d+)\)\)\)'
    for line in text.splitlines():
        name = re.search(r'\[name = string\("(\w+)"\)', line)
        if 'constexpr_blockwise_shift_scale' in line:
            a = re.search(r'data = ' + FILE, line)
            shape = [int(i) for i in a[2].split(',')]
            data = array.array('b', bytes_at(int(a[3]), size(shape)))
            s = re.search(r'scale = ' + FILE, line)
            scale = halves(bytes_at(int(s[3]), 2 * size([int(i) for i in s[2].split(',')]))) if s else array.array('f', [float.fromhex(re.search(r'scale = .*?(-?0x[0-9a-f.]+p[-+]\d+)', line)[1])])
            if len(shape) == 2: weights[name[1]] = (shape, data, scale)
            elif len(shape) == 4: places.append((shape, data, scale))       # what the distance of two places adds; those with 5 are masks
        elif ' = const()' in line and 'BLOBFILE' in line:
            a = re.search(r'val = ' + FILE, line)
            if a[1] == 'fp16':
                shape = [int(i) for i in a[2].split(',')]
                floats[name[1]] = (shape, halves(bytes_at(int(a[3]), 2 * size(shape))))

    tables = []
    def plain(name, rows=None):
        shape, v = floats[name + '_to_fp16']
        rows = rows or 1
        tables.append((0, rows, len(v) // rows, v.tobytes()))
    def weight(name):
        (o, i), w, s = weights[name + '_to_fp16_quantized']
        assert len(s) == o
        b = bytearray(s.tobytes())
        b += bytes(-len(b) % 64)
        for p in range(0, o, 16):
            rows = [w[r * i:(r + 1) * i] if r < o else array.array('b', bytes(i)) for r in range(p, p + 16)]
            part = bytearray(16 * i)
            for k, r in enumerate(rows): part[k::16] = r.tobytes()
            b += part
        tables.append((1, o, i, bytes(b)))
    def both(name): weight(name + '_weight'); plain(name + '_bias')
    def norm(name): plain(name + '_weight'); plain(name + '_bias')

    plain('b_mean'); plain('b_by'); weight('b_stretch')
    plain('p_a_patch_embed_proj_weight', 128); plain('p_a_patch_embed_proj_bias'); norm('p_a_patch_embed_norm')
    for l, blocks in enumerate((2, 2, 12, 2)):
        for b in range(blocks):
            n = 'p_a_layers_%d_blocks_%d_' % (l, b)
            norm(n + 'layernorm_before')
            for q in ('query', 'key', 'value'): both(n + 'attention_self_' + q)
            shape, v, s = places.pop(0)
            assert shape == [1, 4 << l, 64, 64] and len(s) == 1
            tables.append((0, shape[1], 4096, array.array('f', [x * s[0] for x in v]).tobytes()))
            both(n + 'attention_output_dense'); norm(n + 'layernorm_after'); both(n + 'intermediate_dense'); both(n + 'output_dense')
        if l < 3: norm('p_a_layers_%d_downsample_norm' % l); weight('p_a_layers_%d_downsample_reduction_weight' % l)
    norm('p_a_norm'); both('p_p_linear1'); both('p_p_linear2')
    assert not places

    at = 16 + 16 * len(tables)
    with open(out, 'wb') as f:
        f.write(struct.pack('<8sII', b'EARNET1', len(tables), 0))
        for k, r, c, b in tables:
            at += -at % 64
            f.write(struct.pack('<IIII', k, r, c, at))
            at += len(b)
        for _, _, _, b in tables: f.write(bytes(-f.tell() % 64)); f.write(b)
    print('%s: %d tables, %.1f MB' % (out, len(tables), os.path.getsize(out) / 1e6))

if len(sys.argv) != 3: sys.exit(__doc__)
main(sys.argv[1], sys.argv[2])
