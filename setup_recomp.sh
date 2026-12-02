#!/usr/bin/env bash
# Def Jam Vendetta (USA) - extract disc + prepare PS2Recomp workspace on Linux
# Run from the repository folder:   bash setup_recomp.sh        (everything: disc, PS2Recomp, build)
#                                   bash setup_recomp.sh disc   (only extract the disc)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
CHD="$ROOT/Def Jam - Vendetta (USA).chd"
ISO="$ROOT/iso/Def Jam - Vendetta (USA).iso"
DISC="$ROOT/disc"          # extracted disc filesystem
ELFDIR="$ROOT/elf"         # main executable copy
TOOLS="$ROOT/tools"        # PS2Recomp checkout
PROJ="$ROOT/project"       # config + generated C++ live here
JOBS="$(nproc)"

need() { command -v "$1" >/dev/null 2>&1; }
say()  { printf '\n==> %s\n' "$*"; }

# ---------- 0. dependencies ----------
say "Checking dependencies"
missing=()
REQ=(git cmake g++ python3); [[ "${1:-}" == disc ]] && REQ=(python3)   # extracting the disc needs only python3
for t in "${REQ[@]}"; do need "$t" || missing+=("$t"); done
if ((${#missing[@]})); then
  echo "Missing: ${missing[*]}"
  echo "Bazzite/Fedora Atomic: use a distrobox (fedora-toolbox) and the Fedora line below"
  echo "Debian/Ubuntu: sudo apt install git cmake build-essential ninja-build python3"
  echo "Arch:          sudo pacman -S git cmake base-devel ninja python"
  echo "Fedora:        sudo dnf install git cmake gcc-c++ ninja-build python3 libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libXext-devel mesa-libGL-devel libxkbcommon-devel wayland-devel alsa-lib-devel pulseaudio-libs-devel ffmpeg-free-devel pkgconf-pkg-config"
  exit 1
fi

# ---------- 1. CHD -> ISO ----------
mkdir -p "$ROOT/iso"
ISO_BYTES=2216034304
ISO_SHA1=410e9e2dd1c31a8a952d94dd9b26c6d44e00f7eb
rm -f "$ISO.part"
if [[ -f "$ISO" && ! -L "$ISO" && -e "$CHD" && "$(stat -c %s "$ISO")" != "$ISO_BYTES" ]]; then
  say "Removing an incomplete ISO left by an earlier attempt"
  rm -f "$ISO"
fi
if [[ ! -s "$ISO" ]]; then
  [[ -e "$CHD" ]] || { echo "No disc dump found. Expected '$CHD' or '$ISO'."; exit 1; }
  say "Converting CHD to ISO (bundled tools/chd2iso; several minutes)"
  VERIFY=()
  if [[ ! -f "$ROOT/tools/chd2iso/ecc.so" ]]; then
    # the per-part checksum test needs a small compiled helper; without a compiler the finished ISO is checked instead
    if command -v gcc >/dev/null 2>&1; then gcc -O2 -shared -fPIC -o "$ROOT/tools/chd2iso/ecc.so" "$ROOT/tools/chd2iso/ecc.c"
    else VERIFY=(--no-verify); fi
  fi
  python3 "$ROOT/tools/chd2iso/chd2iso.py" ${VERIFY[@]+"${VERIFY[@]}"} "$CHD" "$ISO"
else
  say "ISO already present, skipping conversion"
fi
ls -lhL "$ISO"
if [[ "$(stat -L -c %s "$ISO")" != "$ISO_BYTES" ]]; then
  echo "This is not the USA disc (SLUS-20639): the ISO should be exactly $ISO_BYTES bytes."
  exit 1
fi
if [[ ! -f "$DISC/SYSTEM.CNF" ]]; then
  say "Checking the ISO (SHA-1)"
  GOT="$(sha1sum "$ISO" | cut -d' ' -f1)"
  if [[ "$GOT" == "$ISO_SHA1" ]]; then echo "ISO matches the known USA disc"
  else echo "Note: this ISO differs from the dump the project was developed with (SHA-1 $GOT). It may still work."; fi
fi

# ---------- 2. ISO -> files ----------
if [[ ! -f "$DISC/SYSTEM.CNF" ]]; then
  say "Extracting ISO filesystem to disc/"
  mkdir -p "$DISC"
  python3 "$ROOT/tools/chd2iso/isoextract.py" "$ISO" "$DISC"
fi
say "SYSTEM.CNF:"; cat "$DISC/SYSTEM.CNF"

# ---------- 3. find the main ELF ----------
BOOT="$(grep -i '^BOOT2' "$DISC/SYSTEM.CNF" | sed -E 's/.*cdrom0:\\?([^;]+).*/\1/I' | tr -d '\r')"
ELF_SRC="$(find "$DISC" -maxdepth 2 -iname "$(basename "${BOOT//\\//}")" | head -n1)"
[[ -n "$ELF_SRC" ]] || { echo "Could not locate boot ELF '$BOOT'"; exit 1; }
mkdir -p "$ELFDIR"
cp -f "$ELF_SRC" "$ELFDIR/"
ELF="$ELFDIR/$(basename "$ELF_SRC")"
say "Main executable: $ELF"
file "$ELF" || true
( cd "$ELFDIR" && sha1sum "$(basename "$ELF")" | tee "$(basename "$ELF").sha1" )

if [[ "${1:-}" == disc ]]; then
  say "Disc ready (iso/, disc/, elf/). Skipping the build, as asked."
  exit 0
fi

# ---------- 4. PS2Recomp ----------
# The exact PS2Recomp revision this project was developed against, plus every fix as one patch.
PS2RECOMP_REV="ccc1655f4fe015b1615eb1a5d63e15acf6d69561"
if [[ ! -d "$TOOLS/PS2Recomp/.git" ]]; then
  say "Cloning PS2Recomp"
  mkdir -p "$TOOLS"
  git clone --recurse-submodules https://github.com/ran-j/PS2Recomp.git "$TOOLS/PS2Recomp"
  git -C "$TOOLS/PS2Recomp" checkout -q "$PS2RECOMP_REV"
  git -C "$TOOLS/PS2Recomp" submodule update --init --recursive
fi
if git -C "$TOOLS/PS2Recomp" apply --check "$ROOT/patches/ps2recomp-djv.patch" 2>/dev/null; then
  say "Applying this project's fixes to PS2Recomp"
  git -C "$TOOLS/PS2Recomp" apply "$ROOT/patches/ps2recomp-djv.patch"
elif git -C "$TOOLS/PS2Recomp" apply --reverse --check "$ROOT/patches/ps2recomp-djv.patch" 2>/dev/null; then
  say "PS2Recomp fixes already applied"
else
  echo "patches/ps2recomp-djv.patch does not apply to tools/PS2Recomp (expected revision $PS2RECOMP_REV)."
  echo "Delete tools/PS2Recomp and run this script again."
  exit 1
fi
# files this project adds to the runtime
RT="$TOOLS/PS2Recomp/ps2xRuntime"
cp -f "$ROOT/tools/gpu/gs_gpu_renderer.h" "$RT/include/runtime/gs/gs_gpu_renderer.h"
cp -f "$ROOT/tools/gpu/gs_gpu_renderer.cpp" "$RT/src/lib/gs/gs_gpu_renderer.cpp"
if [[ ! -f "$RT/src/lib/vu/vu1_aot_generated.cpp" ]]; then
  # no VU1 programs translated yet (see TESTING.md, "Full speed"): an empty table, the interpreter runs them
  EMPTY="$(mktemp -d)"; : > "$EMPTY/index.txt"
  python3 "$ROOT/tools/vu1aot/gen_vu1_aot.py" "$EMPTY" "$RT/src/lib/vu/vu1_aot_generated.cpp"
  rm -rf "$EMPTY"
fi

say "Building PS2Recomp (Release)"
GEN=(); need ninja && GEN=(-G Ninja)
# PS2Recomp only enables SIMD (/arch:AVX2) for MSVC; GCC/Clang need SSE4.1+ explicitly.
# Override with e.g. PS2X_MARCH=native bash setup_recomp.sh
MARCH="${PS2X_MARCH:-x86-64-v2}"
cmake -S "$TOOLS/PS2Recomp" -B "$TOOLS/PS2Recomp/out/build" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF -DPS2X_ENABLE_LTO=OFF -DPS2X_ENABLE_AGRESSIVE_LOGS=OFF \
  -DCMAKE_C_FLAGS="-march=$MARCH" -DCMAKE_CXX_FLAGS="-march=$MARCH"
cmake --build "$TOOLS/PS2Recomp/out/build" -j"$JOBS"

ANALYZER="$(find "$TOOLS/PS2Recomp/out/build" -type f -executable \( -iname 'ps2_analyzer' -o -iname 'ps2xAnalyzer' \) | head -n1)"
RECOMP="$(find "$TOOLS/PS2Recomp/out/build" -type f -executable \( -iname 'ps2_recomp' -o -iname 'ps2xRecomp' \) | head -n1)"
echo "analyzer: ${ANALYZER:-NOT FOUND}"
echo "recomp:   ${RECOMP:-NOT FOUND}"

# ---------- 5. recompile the game and build it ----------
mkdir -p "$PROJ/generated" "$PROJ/ghidra"
say "Recompiling and building the game (rebuild_game.sh)"
"$ROOT/rebuild_game.sh"

say "Done. Start the game with ./DefJamLauncher (or ./run_game.sh). See TESTING.md."
