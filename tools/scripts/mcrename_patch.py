#!/usr/bin/env python3
"""Memory card: sceMcRename keeps the file in its directory.

On a PS2 the second argument of sceMcRename is the entry's new *name*; the file
stays in the directory it is in. The stub resolved it as a path relative to the
current directory ("/"), so Def Jam Vendetta's safe-save sequence
(user0N -> delete.dat, temporary.dat -> user0N, delete delete.dat) moved the
profile out of BASLUS-20639GAMEDATA into the card root and the next boot found
the save data broken. A new name that contains a '/' is still taken as a path.
Also logs open/rename/delete/mkdir ([MC] lines).

usage: mcrename_patch.py <PS2Recomp root>   (idempotent)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp"
s = p.read_text()
if "renameInPlace" in s:
    print("[mcrename] already patched"); sys.exit(0)

def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[mcrename] anchor not found/unique: {old[:70]!r}")
    s = s.replace(old, new)

rep("""                    const std::filesystem::path newHostPath =
                        guestMcPathToHostPath(port, normalizeGuestMcPathLocked(port, newPath));
""", """                    // the new name is an entry name: the file stays in its directory
                    const bool renameInPlace = newPath.find('/') == std::string::npos &&
                                               newPath.find('\\\\') == std::string::npos &&
                                               newPath.find(':') == std::string::npos;
                    const std::filesystem::path newHostPath =
                        renameInPlace ? (oldHostPath.parent_path() / newPath)
                                      : guestMcPathToHostPath(port, normalizeGuestMcPathLocked(port, newPath));
""")
rep("""            setMcCommandResultLocked(kMcCmdRename, result);
""", """            RUNTIME_LOG("[MC] Rename port=" << port << " '" << oldPath << "' -> '" << newPath << "' result=" << result << std::endl);
            setMcCommandResultLocked(kMcCmdRename, result);
""")
rep("""            setMcCommandResultLocked(kMcCmdDelete, result);
""", """            RUNTIME_LOG("[MC] Delete port=" << port << " '" << path << "' result=" << result << std::endl);
            setMcCommandResultLocked(kMcCmdDelete, result);
""")
rep("""            setMcCommandResultLocked(kMcCmdOpen, result);
""", """            RUNTIME_LOG("[MC] Open port=" << port << " '" << path << "' flags=0x" << std::hex << flags << std::dec << " result=" << result << std::endl);
            setMcCommandResultLocked(kMcCmdOpen, result);
""")
p.write_text(s); print("[mcrename] patched")
