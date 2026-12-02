#!/usr/bin/env python3
"""Pull the MPEG-2 video stream out of an EA .MPC movie (Def Jam Vendetta).

The file is a chain of chunks: 4-byte tag, 4-byte little-endian size (including the
8-byte header). 'MPCh' chunks carry the video elementary stream; 'SCHl'/'SCCl'/'SCDl'
are the audio. usage: mpc_extract.py <in.MPC> <out.m2v>

Prints the movie's fingerprint as the game computes it (moviehd_patch.py): FNV-1a 64 of the first
256 KiB of what the game feeds its decoder, which is each chunk's payload padded with zeros to a
multiple of 16 bytes.
"""
import struct, sys
src, dst = sys.argv[1], sys.argv[2]
d = open(src, "rb").read()
i = 0
video = bytearray()
fed = bytearray()
counts = {}
while i + 8 <= len(d):
    tag = d[i:i + 4]
    size = struct.unpack("<I", d[i + 4:i + 8])[0]
    if size < 8 or i + size > len(d) or not all(32 <= c < 127 for c in tag):
        break
    counts[tag.decode()] = counts.get(tag.decode(), 0) + 1
    if tag == b"MPCh":
        video += d[i + 8:i + size]
        if len(fed) < 262144:
            fed += d[i + 8:i + size] + bytes((-(size - 8)) % 16)
    i += size
open(dst, "wb").write(video)
h = 1469598103934665603
for b in fed[:262144]:
    h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
print(f"{src}: {counts}, {len(video)} video bytes, stopped at {i}/{len(d)}")
print(f"fingerprint {h:016x} frames {counts.get('MPCh', 0)}")
