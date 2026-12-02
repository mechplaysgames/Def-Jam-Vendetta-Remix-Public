#!/usr/bin/env python3
"""Minimal CHD v5 (CD) -> ISO extractor. No chdman needed.

Supports codecs cdlz / cdzl / cdfl (FLAC via system libFLAC.so.8 + ctypes),
uncompressed and self-referencing hunks. Writes MODE1 user data (2048 B/sector)
for a single-track data disc and verifies every hunk's CRC16 from the CHD map
(using ecc.so to regenerate stripped sync/ECC before the check).

usage: chd2iso.py IN.chd OUT.iso [--scan] [--no-verify]
"""
import ctypes, lzma, os, struct, sys, time, zlib, binascii

FRAME = 2448; SECTOR = 2352; SUB = 96
HERE = os.path.dirname(os.path.abspath(__file__))

# ---------------- bit reader / huffman (libchdr compatible) ----------------
class Bits:
    def __init__(s, data): s.d = data; s.pos = 0  # bit position
    def read(s, n):
        if n == 0: return 0
        v = 0
        for _ in range(n):
            byte = s.pos >> 3
            b = (s.d[byte] >> (7 - (s.pos & 7))) & 1 if byte < len(s.d) else 0
            v = (v << 1) | b; s.pos += 1
        return v
    def peek(s, n):
        p = s.pos; v = s.read(n); s.pos = p; return v

class Huff:
    def __init__(s, numcodes, maxbits): s.n = numcodes; s.maxbits = maxbits
    def import_rle(s, br):
        nb = 5 if s.maxbits >= 16 else 4 if s.maxbits >= 8 else 3
        lens = []
        while len(lens) < s.n:
            v = br.read(nb)
            if v != 1: lens.append(v)
            else:
                v = br.read(nb)
                if v == 1: lens.append(v)
                else:
                    rep = br.read(nb) + 3
                    lens.extend([v] * rep)
        lens = lens[:s.n]
        histo = [0] * 33
        for l in lens: histo[l] += 1
        cur = 0
        for cl in range(32, 0, -1):
            nxt = (cur + histo[cl]) >> 1; histo[cl] = cur; cur = nxt
        s.lut = [None] * (1 << s.maxbits)
        for sym, l in enumerate(lens):
            if l == 0: continue
            code = histo[l]; histo[l] += 1
            base = code << (s.maxbits - l)
            for k in range(1 << (s.maxbits - l)): s.lut[base + k] = (sym, l)
    def decode(s, br):
        sym, l = s.lut[br.peek(s.maxbits)]; br.pos += l; return sym

# ---------------- CHD header + map ----------------
def open_chd(path):
    f = open(path, 'rb'); h = f.read(124)
    assert h[:8] == b'MComprHD', 'not a CHD'
    ver = struct.unpack('>I', h[12:16])[0]; assert ver == 5, f'CHD v{ver} unsupported'
    codecs = [h[16 + i*4:20 + i*4] for i in range(4)]
    logical, mapoff, metaoff, hunkbytes, unitbytes = struct.unpack('>QQQII', h[32:64])
    rawsha1 = h[64:84]
    hunks = (logical + hunkbytes - 1) // hunkbytes
    f.seek(mapoff); mh = f.read(16)
    mapbytes = struct.unpack('>I', mh[0:4])[0]
    firstoffs = int.from_bytes(mh[4:10], 'big')
    lengthbits, selfbits, parentbits = mh[12], mh[13], mh[14]
    br = Bits(f.read(mapbytes))
    hf = Huff(16, 8); hf.import_rle(br)
    comp = []; rep = 0; last = 0
    for _ in range(hunks):
        if rep: comp.append(last); rep -= 1; continue
        v = hf.decode(br)
        if v == 7: comp.append(last); rep = 2 + hf.decode(br)
        elif v == 8: comp.append(last); rep = 2 + 16 + (hf.decode(br) << 4); rep += hf.decode(br)
        else: comp.append(v); last = v
    ents = []; cur = firstoffs; last_self = 0; last_parent = 0
    for i, c in enumerate(comp):
        length = 0; off = cur; crc = None
        if c <= 3: length = br.read(lengthbits); cur += length; crc = br.read(16)
        elif c == 4: length = hunkbytes; cur += length; crc = br.read(16)
        elif c == 5: off = last_self = br.read(selfbits)
        elif c == 6: off = last_parent = br.read(parentbits)
        elif c in (9, 10):
            if c == 10: last_self += 1
            c = 5; off = last_self
        elif c == 11: c = 6; off = last_parent = (i * hunkbytes) // unitbytes
        elif c in (12, 13):
            if c == 13: last_parent += hunkbytes // unitbytes
            c = 6; off = last_parent
        ents.append((c, length, off, crc))
    # metadata (tracks)
    meta = []; mo = metaoff
    while mo:
        f.seek(mo); m = f.read(16)
        tag = m[:4]; ln = int.from_bytes(m[5:8], 'big'); nxt = int.from_bytes(m[8:16], 'big')
        meta.append((tag, f.read(ln).rstrip(b'\0').decode(errors='replace'))); mo = nxt
    return dict(f=f, codecs=codecs, logical=logical, hunkbytes=hunkbytes, unitbytes=unitbytes,
                hunks=hunks, map=ents, meta=meta, rawsha1=rawsha1)

# ---------------- codecs ----------------
def lzma_raw(data, outlen):
    # chdman: level 9, reduceSize=outlen -> dict = smallest 2<<i / 3<<i >= outlen
    d = 1 << 12
    for i in range(11, 31):
        if outlen <= (2 << i): d = 2 << i; break
        if outlen <= (3 << i): d = 3 << i; break
    dec = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'dict_size': d, 'lc': 3, 'lp': 0, 'pb': 2}])
    out = dec.decompress(data, outlen)
    if len(out) != outlen: raise ValueError(f'lzma short {len(out)}/{outlen}')
    return out

def zlib_raw(data, outlen):
    d = zlib.decompressobj(-15); out = d.decompress(data, outlen)
    if len(out) != outlen: raise ValueError(f'zlib short {len(out)}/{outlen}')
    return out

_flac = None
def flac_decode(data, nsamples, blocksize):
    """Decode headerless CHD FLAC stream -> big-endian 16-bit stereo bytes; returns (bytes, consumed)."""
    global _flac
    if _flac is None: _flac = FlacLib()
    return _flac.decode(data, nsamples, blocksize)

class FlacLib:
    def __init__(s):
        # whichever FLAC library the system has (the stream-decoder calls used here are the same in all of them)
        import ctypes.util
        L = None
        for name in (ctypes.util.find_library('FLAC'), 'libFLAC.so.14', 'libFLAC.so.12', 'libFLAC.so.8'):
            if not name: continue
            try: L = ctypes.CDLL(name); break
            except OSError: pass
        if L is None:
            raise SystemExit('This .chd has FLAC-compressed parts and no FLAC library was found. '
                             'Install it (package "flac-libs", "libflac" or "flac") or use an .iso dump.')
        s.L = L
        L.FLAC__stream_decoder_new.restype = ctypes.c_void_p
        for fn in ('FLAC__stream_decoder_delete', 'FLAC__stream_decoder_finish', 'FLAC__stream_decoder_process_until_end_of_stream'):
            getattr(L, fn).argtypes = [ctypes.c_void_p]
        L.FLAC__stream_decoder_get_decode_position.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint64)]
        s.READ = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), ctypes.POINTER(ctypes.c_size_t), ctypes.c_void_p)
        s.WRITE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.POINTER(ctypes.c_int32)), ctypes.c_void_p)
        s.ERR = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p)
        L.FLAC__stream_decoder_init_stream.argtypes = [ctypes.c_void_p, s.READ] + [ctypes.c_void_p]*4 + [s.WRITE, ctypes.c_void_p, s.ERR, ctypes.c_void_p]
    def decode(s, data, nsamples, blocksize):
        L = s.L
        # synthesize fLaC + STREAMINFO (as libchdr flac_decoder_reset does)
        hdr = bytearray(b'fLaC\x80\x00\x00\x22')
        si = bytearray(34)
        struct.pack_into('>HH', si, 0, blocksize, blocksize)
        # sample rate 44100 (20 bits), channels-1 = 1 (3 bits), bps-1 = 15 (5 bits), total samples 0
        v = (44100 << 44) | (1 << 41) | (15 << 36)
        si[10:18] = v.to_bytes(8, 'big')
        stream = bytes(hdr + si) + data
        st = {'pos': 0, 'out': bytearray(), 'hdrlen': len(hdr) + len(si)}
        def rd(dec, buf, nbytes, cd):
            n = min(nbytes[0], len(stream) - st['pos'])
            if n <= 0: nbytes[0] = 0; return 2  # END_OF_STREAM
            ctypes.memmove(buf, stream[st['pos']:st['pos'] + n], n); st['pos'] += n; nbytes[0] = n; return 0
        def wr(dec, frame, buffers, cd):
            # FLAC__Frame header: blocksize is first uint32
            bs = ctypes.cast(frame, ctypes.POINTER(ctypes.c_uint32))[0]
            l = buffers[0]; r = buffers[1]; o = st['out']
            for i in range(bs): o += struct.pack('>hh', l[i], r[i])
            return 0 if len(o) < nsamples * 4 else 1  # ABORT once we have enough
        def er(dec, status, cd): pass
        cbr, cbw, cbe = s.READ(rd), s.WRITE(wr), s.ERR(er)
        d = L.FLAC__stream_decoder_new()
        L.FLAC__stream_decoder_init_stream(d, cbr, None, None, None, None, cbw, None, cbe, None)
        L.FLAC__stream_decoder_process_until_end_of_stream(d)
        L.FLAC__stream_decoder_finish(d); L.FLAC__stream_decoder_delete(d)
        out = bytes(st['out'][:nsamples * 4])
        if len(out) != nsamples * 4: raise ValueError('flac short')
        return out, None

def cd_decompress(kind, src, frames, ecclib):
    destlen = frames * FRAME
    if kind in (b'cdlz', b'cdzl'):
        cb = 2 if destlen < 65536 else 3
        eb = (frames + 7) // 8
        clen = int.from_bytes(src[eb:eb + cb], 'big'); hb = eb + cb
        base = (lzma_raw if kind == b'cdlz' else zlib_raw)(src[hb:hb + clen], frames * SECTOR)
        sub = zlib_raw(src[hb + clen:], frames * SUB)
        eccmap = src[:eb]
    elif kind == b'cdfl':
        bs = frames * SECTOR // 4
        while bs > 2048: bs //= 2
        base, _ = flac_decode(src, frames * SECTOR // 4, bs)
        sub = None  # subcode follows FLAC data; not needed for ISO output
        eccmap = bytes((frames + 7) // 8)
    else:
        raise ValueError(f'codec {kind} unsupported')
    out = bytearray(destlen)
    for i in range(frames):
        out[i*FRAME:i*FRAME + SECTOR] = base[i*SECTOR:(i+1)*SECTOR]
        if sub is not None: out[i*FRAME + SECTOR:(i+1)*FRAME] = sub[i*SUB:(i+1)*SUB]
    if ecclib is not None:
        for i in range(frames):
            if eccmap[i // 8] & (1 << (i % 8)):
                ecclib.regen(out, i * FRAME)
    return bytes(out), sub is not None

class Ecc:
    def __init__(s):
        s.L = ctypes.CDLL(os.path.join(HERE, 'ecc.so'))
        s.L.ecc_regen.argtypes = [ctypes.c_char_p]
    def regen(s, buf, off):
        tmp = ctypes.create_string_buffer(bytes(buf[off:off + SECTOR]), SECTOR)
        s.L.ecc_regen(tmp); buf[off:off + SECTOR] = tmp.raw

# ---------------- main ----------------
def main():
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    scan = '--scan' in sys.argv; verify = '--no-verify' not in sys.argv
    chd = open_chd(a[0])
    print('codecs', chd['codecs'], 'hunks', chd['hunks'], 'hunkbytes', chd['hunkbytes'])
    for t, m in chd['meta']: print('meta', t, m)
    counts = {}
    for c, *_ in chd['map']: counts[c] = counts.get(c, 0) + 1
    names = {0: 'c0', 1: 'c1', 2: 'c2', 3: 'c3', 4: 'none', 5: 'self', 6: 'parent'}
    print('hunk types', {(chd['codecs'][k].decode() if k < 4 else names[k]): v for k, v in counts.items()})
    if scan: return
    tracks = [m for t, m in chd['meta'] if t in (b'CHT2', b'CHTR')]
    assert len(tracks) == 1 and 'TYPE:MODE1' in tracks[0], f'expected one MODE1 data track: {tracks}'
    frames_total = int(tracks[0].split('FRAMES:')[1].split()[0])
    # TYPE:MODE1 (cooked) stores 2048 user bytes at frame offset 0; MODE1_RAW stores full 2352 (user data at 16)
    uoff = 16 if 'MODE1_RAW' in tracks[0] else 0
    print('user data offset in frame:', uoff)
    fpb = chd['hunkbytes'] // FRAME
    ecclib = Ecc() if verify else None
    f = chd['f']; cache = {}
    def get(i):
        if i in cache: return cache[i], None, True
        c, length, off, crc = chd['map'][i]
        if c <= 3:
            f.seek(off); raw, hassub = cd_decompress(chd['codecs'][c], f.read(length), fpb, ecclib)
        elif c == 4:
            f.seek(off); raw = f.read(chd['hunkbytes']); hassub = True
        elif c == 5:
            raw, _, hassub = get(off); crc = None
        else:
            raise SystemExit('parent CHD hunks not supported')
        cache[i] = raw
        if len(cache) > 2048: cache.pop(next(iter(cache)))
        return raw, crc, hassub
    part = a[1] + '.part'   # written here and renamed when complete, so a failed run leaves no broken ISO
    out = open(part, 'wb'); bad = 0; t0 = time.time(); written = 0
    for i in range(chd['hunks']):
        raw, crc, hassub = get(i)
        if verify and crc is not None and hassub and binascii.crc_hqx(raw, 0xFFFF) != crc:
            bad += 1; print(f'CRC mismatch hunk {i}', flush=True)
        for fr in range(fpb):
            if written >= frames_total: break
            out.write(raw[fr*FRAME + uoff: fr*FRAME + uoff + 2048]); written += 1
        if i % 5000 == 0:
            el = time.time() - t0
            print(f'{i}/{chd["hunks"]} hunks  {el:.0f}s  eta {el / max(i,1) * (chd["hunks"]-i):.0f}s  bad={bad}', flush=True)
    out.close()
    if bad:
        os.remove(part); raise SystemExit(f'{bad} parts of the .chd failed their checksum: the file is damaged')
    os.replace(part, a[1])
    print(f'DONE sectors={written} bytes={written*2048} bad_hunks={bad} time={time.time()-t0:.0f}s', flush=True)

if __name__ == '__main__':
    main()
