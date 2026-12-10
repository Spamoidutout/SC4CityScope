# Minimal DBPF 1.x reader (index 7.0), with QFS decompression. Usage: dbpf_read.py file.dat [outdir]
import struct, sys, os

def qfs(data):
    # QFS/RefPack: header 0x10FB + 3-byte big-endian size
    pos = 2 if data[0] & 0x01 == 0 else 5
    size = (data[pos] << 16) | (data[pos + 1] << 8) | data[pos + 2]
    pos += 3
    out = bytearray()
    while pos < len(data):
        b0 = data[pos]
        if b0 < 0x80:
            b1 = data[pos + 1]; pos += 2
            plain = b0 & 3; n = ((b0 & 0x1C) >> 2) + 3; off = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = data[pos + 1], data[pos + 2]; pos += 3
            plain = b1 >> 6; n = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = data[pos + 1], data[pos + 2], data[pos + 3]; pos += 4
            plain = b0 & 3; n = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            plain = ((b0 & 0x1F) << 2) + 4; n = 0; off = 0; pos += 1
        else:
            plain = b0 & 3; n = 0; off = 0; pos += 1
        out += data[pos:pos + plain]; pos += plain
        for _ in range(n):
            out.append(out[-off])
        if b0 >= 0xFC:
            break
    return bytes(out[:size])

def read(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'DBPF'
    count, ioff, isize = struct.unpack_from('<III', d, 36)
    recs = []
    for i in range(count):
        t, g, inst, off, size = struct.unpack_from('<IIIII', d, ioff + i * 20)
        recs.append([t, g, inst, d[off:off + size]])
    # directory of compressed files
    for r in recs:
        if r[0] == 0xE86B1EEF:
            dirdata = r[3]
            comp = {struct.unpack_from('<III', dirdata, k)[:3] for k in range(0, len(dirdata), 16)}
            for r2 in recs:
                if (r2[0], r2[1], r2[2]) in comp and r2[3][4:6] == b'\x10\xfb':
                    r2[3] = qfs(r2[3][4:])
    return recs

if __name__ == '__main__':
    recs = read(sys.argv[1])
    out = sys.argv[2] if len(sys.argv) > 2 else None
    for t, g, i, data in recs:
        print('%08X %08X %08X %6d %r' % (t, g, i, len(data), data[:40]))
        if out:
            os.makedirs(out, exist_ok=True)
            open(os.path.join(out, '%08X_%08X_%08X.bin' % (t, g, i)), 'wb').write(data)
