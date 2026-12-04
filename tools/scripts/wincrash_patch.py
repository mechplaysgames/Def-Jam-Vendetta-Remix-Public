#!/usr/bin/env python3
"""Crash report on Windows too (crash.log, crash.dmp): adds tools/windows/ps2x_wincrash.cpp to the runtime.

crashlog_patch.py's report is Linux only (signals, backtrace, /proc). The Windows file uses an
unhandled-exception filter instead and also provides PS2X_CRASH_TEST there.
Run again after editing ps2x_wincrash.cpp.  Usage: wincrash_patch.py <PS2Recomp root>   (after crashlog_patch.py)
"""
import shutil
import sys
from pathlib import Path

root = Path(sys.argv[1])
repo = Path(__file__).resolve().parents[2]
rt = root / "ps2xRuntime"
shutil.copyfile(repo / "tools/windows/ps2x_wincrash.cpp", rt / "src/lib/ps2_wincrash.cpp")

cm = rt / "CMakeLists.txt"
c = cm.read_text()
if "src/lib/ps2_wincrash.cpp" not in c:
    anchor = "    src/lib/ps2_audio.cpp\n"
    assert c.count(anchor) == 1
    c = c.replace(anchor, anchor + "    src/lib/ps2_wincrash.cpp\n", 1)
    cm.write_text(c)

p = rt / "src/lib/ps2_runtime.cpp"
s = p.read_text()
old = "#else\nvoid ps2xCrashTestPoll(double) {}\n"
if old in s:
    s = s.replace(old, "#elif !defined(_WIN32) // Windows: ps2_wincrash.cpp\nvoid ps2xCrashTestPoll(double) {}\n", 1)
    p.write_text(s)
s = p.read_text()
old = "#elif !defined(_WIN32) // Windows: ps2_wincrash.cpp\nvoid ps2xCrashTestPoll(double) {}\n#endif\n"
if old in s:  # the game loop calls it further down, so Windows needs the declaration
    s = s.replace(old, old[:-len("#endif\n")] + "#else\nvoid ps2xCrashTestPoll(double now); // ps2_wincrash.cpp\n#endif\n", 1)
    p.write_text(s)
print("wincrash_patch: ok")
