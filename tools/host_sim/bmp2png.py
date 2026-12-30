#!/usr/bin/env python3
import sys, os, struct, zlib

def png(path, w, h, rows):
    raw = b''.join(b'\x00' + r for r in rows)
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    out += chunk(b'IDAT', zlib.compress(raw, 9))
    out += chunk(b'IEND', b'')
    open(path, 'wb').write(out)

def bmp(path):
    d = open(path, 'rb').read()
    off = struct.unpack_from('<I', d, 10)[0]
    w, h = struct.unpack_from('<ii', d, 18)
    bpp = struct.unpack_from('<H', d, 28)[0]
    row = (w * 3 + 3) & ~3
    rows = []
    for y in range(h - 1, -1, -1):
        line = d[off + y * row: off + y * row + w * 3]
        rows.append(bytes([line[i + 2] for i in range(0, len(line), 3)] +
                          [line[i + 1] for i in range(0, len(line), 3)] +
                          [line[i] for i in range(0, len(line), 3)]))
    # rebuild RGB rows properly
    rgb = []
    for y in range(h - 1, -1, -1):
        line = d[off + y * row: off + y * row + w * 3]
        r = bytearray()
        for i in range(0, w * 3, 3):
            r += bytes((line[i + 2], line[i + 1], line[i]))
        rgb.append(bytes(r))
    png(path[:-4] + '.png', w, h, rgb)

for f in sys.argv[1:]:
    for n in sorted(os.listdir(f)):
        if n.endswith('.bmp'):
            bmp(os.path.join(f, n))
