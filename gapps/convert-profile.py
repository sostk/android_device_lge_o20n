#!/usr/bin/env python3
"""convert.py <apk> <out.prof>: the speed profile inside a Google app (assets/dexopt/baseline.prof, version 010) as the version
015 that Android 15's compiler reads at build time. Lists of called classes (inline caches) are left out."""
import struct, sys, zipfile, zlib

class R:
    def __init__(s, b): s.b, s.i = b, 0
    def u(s, f):
        v = struct.unpack_from('<' + f, s.b, s.i); s.i += struct.calcsize('<' + f)
        return v[0] if len(v) == 1 else v

def read(apk):
    z = zipfile.ZipFile(apk); d = z.read('assets/dexopt/baseline.prof')
    assert d[:8] == b'pro\0' + b'010\0', d[:8]
    n, size, packed = struct.unpack_from('<BII', d, 8)
    r = R(zlib.decompress(d[17:17 + packed])); assert len(r.b) == size
    dexes = []
    for _ in range(n):
        klen, classes, hot, crc, methods = r.u('HHIII'); key = r.b[r.i:r.i + klen].decode(); r.i += klen
        dexes.append(dict(key=key, classes=classes, hot=hot, crc=crc, methods=methods))
    for x in dexes:
        end, m, x['hotm'] = r.i + x['hot'], 0, []
        while r.i < end:
            diff, caches = r.u('HH'); m += diff; x['hotm'].append(m)
            for _ in range(caches):
                _, k = r.u('HB')
                if k not in (6, 7):
                    for _ in range(k): _, c = r.u('BB'); r.i += 2 * c
        assert r.i == end
        x['cls'] = r.u('%dH' % x['classes']) if x['classes'] else ()
        if x['classes'] == 1: x['cls'] = (x['cls'],)
        k = (2 * x['methods'] + 7) // 8; x['bits'] = r.b[r.i:r.i + k]; r.i += k
    assert r.i == len(r.b), (r.i, len(r.b))
    dex = {}
    for e in z.namelist():
        if e.startswith('classes') and e.endswith('.dex'):
            h = z.read(e)[:0x70]; types, methods = struct.unpack_from('<I', h, 0x40)[0], struct.unpack_from('<I', h, 0x58)[0]
            dex[z.getinfo(e).CRC] = (e, types, methods)
    return dexes, dex

def main(apk, out):
    dexes, dex = read(apk); files, cls, met, hot = [], b'', b'', 0
    for x in dexes:
        if x['crc'] not in dex: sys.exit('%s: %s is not in this app' % (apk, x['key']))
        name, types, methods = dex[x['crc']]; assert methods == x['methods'], name
        i = len(files); key = ('base.apk' if name == 'classes.dex' else 'base.apk!' + name).encode()
        files.append(struct.pack('<IIIH', x['crc'], types, methods, len(key)) + key)
        if x['cls']: cls += struct.pack('<HH%dH' % len(x['cls']), i, len(x['cls']), *x['cls'])
        enc, last = b'', 0
        for m in x['hotm']: enc += struct.pack('<HH', m - last, 0); last = m
        body = struct.pack('<H', 1 | 2 | 4) + x['bits'] + enc
        met += struct.pack('<HI', i, len(body)) + body; hot += len(x['hotm'])
    parts = [(0, struct.pack('<H', len(files)) + b''.join(files), False), (2, cls, True), (3, met, True)]
    at, info, data = 12 + 16 * len(parts), b'', b''
    for t, raw, zipped in parts:
        b = zlib.compress(raw) if zipped else raw
        info += struct.pack('<IIII', t, at, len(b), len(raw) if zipped else 0); at += len(b); data += b
    open(out, 'wb').write(b'pro\0' + b'015\0' + struct.pack('<I', len(parts)) + info + data)
    print('%s: %d code files, %d classes, %d often used methods' % (apk.split('/')[-1], len(files), sum(len(x['cls']) for x in dexes), hot))

main(*sys.argv[1:3])
