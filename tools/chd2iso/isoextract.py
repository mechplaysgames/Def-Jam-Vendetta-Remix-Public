#!/usr/bin/env python3
"""Extract an ISO9660 image (PS2 DVD/CD) to a directory. usage: isoextract.py IN.iso OUTDIR"""
import os, struct, sys

def main(iso, outdir):
    f = open(iso, 'rb')
    f.seek(16 * 2048); pvd = f.read(2048)
    assert pvd[1:6] == b'CD001' and pvd[0] == 1, 'no primary volume descriptor'
    print('volume id:', pvd[40:72].decode().strip())
    blk = struct.unpack('<H', pvd[128:130])[0]
    n = 0; total = 0
    def walk(lba, size, path):
        nonlocal n, total
        f.seek(lba * blk); data = f.read(size); i = 0
        while i < len(data):
            ln = data[i]
            if ln == 0:  # records don't cross sector boundaries
                i = (i // blk + 1) * blk; continue
            rec = data[i:i + ln]; i += ln
            elba, esz = struct.unpack('<I', rec[2:6])[0], struct.unpack('<I', rec[10:14])[0]
            flags = rec[25]; nl = rec[32]; name = rec[33:33 + nl]
            if name in (b'\x00', b'\x01'): continue
            name = name.decode('ascii', 'replace').split(';')[0].rstrip('.')
            p = os.path.join(path, name)
            if flags & 2:
                os.makedirs(p, exist_ok=True); walk(elba, esz, p)
            else:
                f.seek(elba * blk); left = esz
                with open(p, 'wb') as o:
                    while left:
                        chunk = f.read(min(left, 1 << 22)); o.write(chunk); left -= len(chunk)
                n += 1; total += esz
    root = pvd[156:190]
    os.makedirs(outdir, exist_ok=True)
    walk(struct.unpack('<I', root[2:6])[0], struct.unpack('<I', root[10:14])[0], outdir)
    print(f'extracted {n} files, {total/1e6:.1f} MB')

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
