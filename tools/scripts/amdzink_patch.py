#!/usr/bin/env python3
"""Ask for zink before any window when an AMD card's OpenGL driver can't run the GPU renderer (ps2xGpuPickDriver in
tools/gpu/gs_gpu_renderer.cpp). Linux only.

Usage: amdzink_patch.py <PS2Recomp root>
"""
import sys

p = sys.argv[1] + '/ps2xRuntime/src/main.cpp'
s = open(p).read()
if 'amdzink_patch.py' in s:
    print('already patched')
    sys.exit(0)
for old, new in [
    ('#include "games_database.h"\n', '#include "games_database.h"\n#include "runtime/gs/gs_gpu_renderer.h"\n'),
    ("""    setupTerminateLogger();

    try
""", """    setupTerminateLogger();
    if (const int probe = ps2xGpuPickDriver(argc, argv); probe >= 0) // amdzink_patch.py
        return probe;

    try
"""),
]:
    assert s.count(old) == 1, old
    s = s.replace(old, new)
open(p, 'w').write(s)
print('patched')
