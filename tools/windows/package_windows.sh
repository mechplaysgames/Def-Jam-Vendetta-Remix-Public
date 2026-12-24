#!/usr/bin/env bash
# Make the Windows test package from a Windows build (tools/windows/build_windows.sh), and optionally try it.
#
#   bash tools/windows/package_windows.sh          make release/defjam-vendetta-windows-x86_64.zip
#   bash tools/windows/package_windows.sh test     ... then unpack it into a fresh folder and run it under Proton
#
# The zip holds the launcher, the game program, the DLLs the game actually loads (found by reading the programs'
# import tables, so nothing extra), the license notices and the guides. It holds no game files.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
SRC="$ROOT/release/windows"
W="${DJV_WIN_WORK:-$HOME/.cache/djv-win}"
NAME="DefJamVendetta-Windows"
ZIP="$ROOT/release/defjam-vendetta-windows-x86_64.zip"
say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }
[[ -f "$SRC/ps2EntryRunner.exe" && -f "$SRC/DefJamLauncher.exe" && -f "$SRC/chd2iso_native.exe" ]] || die "build the Windows version first (tools/windows/build_windows.sh)"
command -v python3 >/dev/null || die "python3 is needed"

say "Collecting the files"
STAGE="$W/package/$NAME"
rm -rf "$W/package"
mkdir -p "$STAGE/licenses"
python3 - "$SRC" "$STAGE" <<'PY'
import os, shutil, struct, sys
src, out = sys.argv[1], sys.argv[2]
have = {f.lower(): f for f in os.listdir(src) if f.lower().endswith('.dll')}

def imports(path):
    """DLL names in a PE file's import and delay-import tables."""
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    assert d[pe:pe + 4] == b'PE\0\0', path
    nsec, optsz = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from('<H', d, opt)[0]
    dirs = opt + (112 if magic == 0x20b else 96)
    secs = [struct.unpack_from('<8sIIII', d, opt + optsz + 40 * i) for i in range(nsec)]
    def off(rva):
        for _, vsize, va, rsize, raw in secs:
            if va <= rva < va + max(vsize, rsize):
                return rva - va + raw
        return None
    def cstr(o):
        return d[o:d.index(b'\0', o)].decode('ascii', 'replace')
    names = []
    for idx, size, name_at in ((1, 20, 12), (13, 32, 4)):   # import table, delay-import table
        rva = struct.unpack_from('<I', d, dirs + 8 * idx)[0]
        o = off(rva) if rva else None
        while o is not None and o + size <= len(d):
            entry = d[o:o + size]
            if not any(entry):
                break
            n = off(struct.unpack_from('<I', entry, name_at)[0])
            if n is not None:
                names.append(cstr(n))
            o += size
    return names

need, todo = set(), ['ps2EntryRunner.exe', 'DefJamLauncher.exe', 'chd2iso_native.exe']
while todo:
    f = todo.pop()
    for n in imports(os.path.join(src, f)):
        k = n.lower()
        if k in have and k not in need:   # anything not shipped beside the game is part of Windows itself
            need.add(k)
            todo.append(have[k])
for f in ['DefJamLauncher.exe', 'ps2EntryRunner.exe', 'chd2iso_native.exe'] + sorted(have[k] for k in need):
    shutil.copy2(os.path.join(src, f), os.path.join(out, f))
    print(f'  {f:32s} {os.path.getsize(os.path.join(out, f)) / 1e6:7.1f} MB')
print(f'{len(need)} of {len(have)} DLLs are needed')
PY

for f in README.md GUIDE.md TESTING.md CHANGELOG.md LICENSE; do cp "$ROOT/$f" "$STAGE/"; done
cp "$ROOT/tools/windows/README-WINDOWS.txt" "$STAGE/README-WINDOWS.txt"
cp "$ROOT/tools/windows/THIRD-PARTY.txt" "$STAGE/licenses/THIRD-PARTY.txt"
# the launcher's fonts (SIL Open Font License) and their licences
mkdir -p "$STAGE/fonts"
cp "$ROOT"/tools/launcher/fonts/*.ttf "$STAGE/fonts/"
cp "$ROOT"/tools/launcher/fonts/OFL-*.txt "$STAGE/licenses/"
# its arena: our own pictures (tools/launcher/art/src makes them)
mkdir -p "$STAGE/art"
cp "$ROOT"/tools/launcher/art/*.{jpg,frag,txt} "$STAGE/art/"
cp "$SRC/libchdr-LICENSE.txt" "$STAGE/licenses/libchdr-LICENSE.txt"
FF="$W/build/ThirdParty/ffmpeg-prefix/src/ffmpeg_external"
for f in "$FF"/LICENSE* "$FF"/COPYING* "$FF"/README*; do
  [[ -f "$f" ]] && cp "$f" "$STAGE/licenses/ffmpeg-$(basename "$f")"
done
# Windows line endings for the text files, so Notepad shows them properly
for f in "$STAGE"/*.txt "$STAGE"/licenses/*; do
  [[ -f "$f" ]] && sed -i 's/\r\?$/\r/' "$f"
done

say "Writing the zip"
rm -f "$ZIP"
( cd "$W/package" && python3 -c "
import os, sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for base, _, files in os.walk(sys.argv[2]):
        for f in sorted(files):
            p = os.path.join(base, f)
            z.write(p, p)
" "$ZIP" "$NAME" )
ls -l "$ZIP" | awk '{print $5" bytes  "$9}'
sha256sum "$ZIP" | cut -d' ' -f1 | sed 's/^/sha256 /'

[[ "${1:-}" == test ]] || exit 0
set +e   # the checks below report their own results

# ---------------------------------------------------------------- try the package the way a tester would
say "Trying the package in a fresh folder"
T="$W/pkgtest"
rm -rf "$T"; mkdir -p "$T"
python3 -c "import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$ZIP" "$T"
G="$T/$NAME"
LOG="$SRC/pkgtest.log"
: > "$LOG"
PROTON="${DJV_PROTON:-}"
for d in "$HOME/.steam/steam" "$HOME/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
  [[ -n "$PROTON" ]] && break
  for c in "$d"/compatibilitytools.d/*/proton "$d"/steamapps/common/Proton*/proton; do [[ -x "$c" ]] && { PROTON="$c"; STEAMDIR="$d"; }; done
done
[[ -n "$PROTON" ]] || die "no Proton found"
ISO="$ROOT/iso/Def Jam - Vendetta (USA).iso"
[[ -f "$ISO" ]] || die "your ISO is needed for the test"
PENV=(env STEAM_COMPAT_DATA_PATH="$W/pfx" STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAMDIR:-$HOME/.steam/steam}" SteamGameId=djvtest SteamAppId=0)
cd "$G"
ln -s "$ROOT/claude_ctl" claude_ctl   # automated testing only: presses and screenshots
echo "testing package $(date +%s) setup" > "$SRC/status.txt"
"${PENV[@]}" timeout 600 "$PROTON" run DefJamLauncher.exe --setup "Z:$(readlink -f "$ISO")" >> "$LOG" 2>&1
echo "setup exit code: $?; $(tail -1 install.log 2>/dev/null)" | tee -a "$SRC/summary.txt" "$LOG"
[[ -f disc/SLUS_206.39 ]] || die "the disc setup did not finish (see release/windows/pkgtest.log)"
SECS="${DJV_PKG_TEST_SECS:-150}"
say "Starting the game from the package for $SECS seconds (it closes by itself)"
echo "testing $(date +%s) package" > "$SRC/status.txt"
# The game is started bare, without any redirect, the way the launcher does it; it must write run.log itself.
"${PENV[@]}" PS2X_RENDERER=gpu PS2X_PERF_LOG=1 PS2X_FIELD_DISPLAY=1 PS2X_GPU_SCALE=10 PS2X_FULLSCREEN=1 PS2X_WIDESCREEN=1 PS2X_ASPECT=16:9 \
  PS2X_SHOTS=3600:1 PS2X_SHOT_W=1280 PS2X_CD_IMAGE="iso/Def Jam - Vendetta (USA).iso" \
  timeout --signal=TERM --kill-after=10 "$SECS" "$PROTON" run ps2EntryRunner.exe disc/SLUS_206.39 >> "$LOG" 2>&1
echo "game exit code: $? (124 means it ran the whole time)" | tee -a "$SRC/summary.txt" "$LOG"
pkill -f 'ps2EntryRunner\.exe' 2>/dev/null || true
cp -f run.log "$SRC/pkgtest_run.log" 2>/dev/null && echo "run.log written by the game: yes" | tee -a "$SRC/summary.txt" \
  || echo "run.log written by the game: NO" | tee -a "$SRC/summary.txt"
echo "done" > "$SRC/status.txt"
say "Package test finished (release/windows/pkgtest.log, release/windows/pkgtest_run.log)"
