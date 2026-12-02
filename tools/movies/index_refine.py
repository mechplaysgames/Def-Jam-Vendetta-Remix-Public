#!/usr/bin/env python3
"""Add exact fingerprints to movies_hd/index.txt for movies that share their 256 KiB fingerprint.

Some story cutscenes open with the same shot in all four hero versions, so their fingerprints are equal.
For each such group this follows the streams in 64 KiB steps (as the game does, see moviehd2_patch.py)
and, at every step where the group splits further, writes one line per set of movies that are still alike,
keyed by their running hash and naming the last movie of the set. Those lines end in the word 'refine' and are rebuilt on
every run.   usage: index_refine.py [game folder]   (needs the disc/ files)
"""
import collections, glob, os, struct, sys
root = sys.argv[1] if len(sys.argv) > 1 else "."
index = os.path.join(root, "movies_hd", "index.txt")
lines = [l.rstrip("\n") for l in open(index)]
keep = [l for l in lines if not l.rstrip().endswith(" refine")]
entries = [l.split() for l in keep if l and not l.startswith("#")]
groups = collections.defaultdict(list)
for e in entries:
    groups[e[0]].append(e)
# A movie that also has a 60 fps file (NAME.x2.h264) is played from that one: leave its 30 fps line out here.
for fp in list(groups):
    have_x2 = {e[4][:-len(".x2.h264")] for e in groups[fp] if e[4].endswith(".x2.h264")}
    groups[fp] = [e for e in groups[fp] if not (e[4].endswith(".h264") and not e[4].endswith(".x2.h264") and e[4][:-len(".h264")] in have_x2)]
paths = {os.path.splitext(os.path.basename(p))[0].upper(): p
         for p in glob.glob(os.path.join(root, "disc", "**", "*"), recursive=True) if p.upper().endswith(".MPC")}

def fed_stream(path):
    d = open(path, "rb").read()
    i = 0
    out = bytearray()
    while i + 8 <= len(d):
        tag = d[i:i + 4]
        size = struct.unpack("<I", d[i + 4:i + 8])[0]
        if size < 8 or i + size > len(d):
            break
        if tag == b"MPCh":
            out += d[i + 8:i + size] + bytes((-(size - 8)) % 16)
        i += size
    return bytes(out)

M = 0xFFFFFFFFFFFFFFFF
def fnv(h, data):
    for b in data:
        h = ((h ^ b) * 1099511628211) & M
    return h

extra = []
for fp, members in sorted(groups.items()):
    if len(members) < 2:
        continue
    streams, missing = {}, False
    for e in members:
        name = e[4].split(".", 1)[0].upper()
        if name not in paths:
            print(f"[refine] {name}: no disc file, group {fp} left as it is")
            missing = True
            break
        streams[e[4]] = fed_stream(paths[name])
    if missing:
        continue
    order = [e[4] for e in members]  # the last one listed is the file the game starts with
    hashes = {k: fnv(1469598103934665603, v[:262144]) for k, v in streams.items()}
    pos, classes = 262144, 1
    while classes < len(order):
        nxt = pos + 65536
        live = [k for k in order if len(streams[k]) >= nxt]
        if len(live) < 2:
            break
        for k in live:
            hashes[k] = fnv(hashes[k], streams[k][pos:nxt])
        pos = nxt
        by_hash = collections.OrderedDict()
        for k in live:
            by_hash.setdefault(hashes[k], []).append(k)
        if len(by_hash) > classes:
            # the group has split further: one line per set of movies that are still the same, pointing at
            # the last of them, so the file playing is only left when the stream is no longer one of its set
            classes = len(by_hash)
            for h, ks in by_hash.items():
                e = next(m for m in members if m[4] == ks[-1])
                extra.append(f"{h:016x} {e[1]} {e[2]} {e[3]} {ks[-1]} {pos} {len(ks)} refine")
    print(f"[refine] {fp}: {len(members)} movies, {classes} told apart by {pos} bytes")
open(index + ".tmp", "w").write("\n".join(keep + extra) + "\n")
os.replace(index + ".tmp", index)
print(f"[refine] {len(extra)} exact fingerprints written")
