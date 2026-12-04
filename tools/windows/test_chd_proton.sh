#!/usr/bin/env bash
# Checks the Windows launcher's .chd support under Proton, in a scratch folder (your game folder is not changed):
#
#   bash tools/windows/test_chd_proton.sh "path/to/Def Jam - Vendetta (USA).chd"
#
# Needs a finished Windows build (tools/windows/build_windows.sh). The launcher turns the .chd into an .iso with
# chd2iso_native.exe and extracts it, as it would for a Windows player. The result is compared with the
# checksums of the USA disc in iso/hashes.txt (if you have them) and written to release/windows/chd_test.txt.
# Needs about 5 GB of free space in ~/.cache/djv-win/chdtest; delete that folder afterwards.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$ROOT/release/windows"
W="${DJV_WIN_WORK:-$HOME/.cache/djv-win}"
T="$W/chdtest"
OUTF="$SRC/chd_test.txt"
die() { printf '\nERROR: %s\n' "$*" >&2; echo "failed: $*" > "$OUTF"; exit 1; }
CHD="$(readlink -f "${1:-}" 2>/dev/null)"
[[ -f "$CHD" && "$CHD" == *.chd ]] || die "give the path to your .chd"
for f in DefJamLauncher.exe chd2iso_native.exe; do [[ -f "$SRC/$f" ]] || die "$f is missing: build the Windows version first"; done

PROTON="${DJV_PROTON:-}"
STEAMDIR=""
if [[ -z "$PROTON" ]]; then
  for d in "$HOME/.steam/steam" "$HOME/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
    for c in "$d"/compatibilitytools.d/*/proton "$d"/steamapps/common/Proton*/proton; do
      [[ -x "$c" ]] && PROTON="$c"
    done
    [[ -n "$PROTON" ]] && { STEAMDIR="$d"; break; }
  done
fi
[[ -n "$PROTON" ]] || die "no Proton found in the Steam folders"

rm -rf "$T" && mkdir -p "$T" "$W/pfx" || die "cannot make $T"
cp -f "$SRC/DefJamLauncher.exe" "$SRC/chd2iso_native.exe" "$T/"
cd "$T"
echo "==> Setting up from the .chd under Proton (several minutes)"
T0=$(date +%s)
env STEAM_COMPAT_DATA_PATH="$W/pfx" STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAMDIR:-$HOME/.steam/steam}" SteamGameId=djvtest SteamAppId=0 \
  timeout 1800 "$PROTON" run DefJamLauncher.exe --setup "Z:$CHD" > setup_run.log 2>&1
CODE=$?
ISO="iso/Def Jam - Vendetta (USA).iso"
{
  echo ".chd test, $(date '+%Y-%m-%d %H:%M'), $(( $(date +%s) - T0 )) s, launcher exit code $CODE"
  echo "--- install.log (last lines) ---"
  tail -6 install.log 2>/dev/null
  echo "--- result ---"
  if [[ -f "$ISO" ]]; then
    echo "iso size: $(stat -c %s "$ISO") (the USA disc is 2216034304)"
    REF="$(awk 'length($1)==40{print $1; exit}' "$ROOT/iso/hashes.txt" 2>/dev/null)"
    SUM="$(sha1sum "$ISO" | cut -d' ' -f1)"
    echo "iso sha1: $SUM"
    [[ -n "$REF" ]] && { [[ "$SUM" == "$REF" ]] && echo "sha1 MATCHES iso/hashes.txt" || echo "sha1 DIFFERS from iso/hashes.txt ($REF)"; }
  else
    echo "no iso was made"
  fi
  [[ -f disc/SLUS_206.39 ]] && echo "disc extracted: yes ($(find disc -type f | wc -l) files)" || echo "disc extracted: NO"
  echo "Delete $T when you are done with it."
} | tee "$OUTF"
