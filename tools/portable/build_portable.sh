#!/usr/bin/env bash
# Build a portable copy of the game program and the launcher: one that runs on older Linux systems too.
#
#   bash tools/portable/build_portable.sh          run this in a normal terminal (not inside a container)
#
# The normal build links against whatever the build system has, so it only runs on systems at least as new.
# This one is compiled inside an Ubuntu 22.04 container (glibc 2.35) with GCC 13, with the C++ library and a
# small FFmpeg (MPEG-2 and H.264 decoding only) built into the program. What it still needs from the system
# is glibc 2.35 or newer and the graphics driver, which every desktop from 2022 on has.
#
# Needs: an existing normal build (the generated game code in tools/PS2Recomp/ps2xRuntime), and distrobox.
# Result: release/portable/ps2EntryRunner and release/portable/DefJamLauncher, log in release/portable/build.log.
# The compile itself happens in ~/.cache/djv-portable (FFmpeg cannot be built in a path with spaces).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
OUT="$ROOT/release/portable"
W="${DJV_PORTABLE_WORK:-$HOME/.cache/djv-portable}"
BOX="${DJV_PORTABLE_BOX:-djv-portable}"
FF_VER=7.1.1
say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; echo "failed: $*" > "$OUT/status.txt"; exit 1; }
mkdir -p "$OUT"

if [[ "${1:-}" != inner ]]; then
  # ------------------------------------------------------------------ on the host
  [[ -f /run/.containerenv || -f /.dockerenv ]] && die "run this in a normal terminal, not inside a container"
  command -v distrobox >/dev/null || die "distrobox is needed"
  [[ -f tools/PS2Recomp/ps2xRuntime/src/runner/register_functions.cpp ]] || die "do a normal build first (install.sh or setup_recomp.sh)"
  echo "starting" > "$OUT/status.txt"
  if ! distrobox list 2>/dev/null | grep -qw "$BOX"; then
    say "Creating the build box \"$BOX\" (Ubuntu 22.04 container; your system itself is not changed)"
    distrobox create --yes --name "$BOX" --image docker.io/library/ubuntu:22.04 || die "could not create the distrobox"
  fi
  # Side check (DJV_CHD_CHECK=1): convert the .chd disc dump on this system and compare the result with the known disc.
  CHD="$(ls "$ROOT"/*.chd 2>/dev/null | sed -n 1p)"
  if [[ "${DJV_CHD_CHECK:-0}" == 1 && -n "$CHD" ]]; then
    ( T="$W/chd_check.iso"; mkdir -p "$W"; rm -f "$T" "$T.part"
      V=(); command -v gcc >/dev/null || V=(--no-verify)
      echo "converting $CHD on $(. /etc/os-release; echo "$PRETTY_NAME") ${V[*]}"
      if python3 tools/chd2iso/chd2iso.py "$CHD" "$T" "${V[@]}" 2>&1 | tail -5; then
        echo "size: $(stat -c %s "$T") (expected 2216034304)"
        echo "sha1: $(sha1sum "$T" | cut -d' ' -f1) (expected 410e9e2dd1c31a8a952d94dd9b26c6d44e00f7eb)"
      else echo "conversion FAILED"; fi
      rm -f "$T" "$T.part"; echo "chd check finished" ) > "$OUT/chd_check.log" 2>&1 &
  fi
  echo "building" > "$OUT/status.txt"
  set +e
  distrobox enter "$BOX" -- bash "$ROOT/tools/portable/build_portable.sh" inner 2>&1 | tee "$OUT/build.log"
  RC=${PIPESTATUS[0]}
  set -e
  [[ $RC -eq 0 && -x "$OUT/ps2EntryRunner" && -x "$OUT/DefJamLauncher" ]] || die "the build failed (see release/portable/build.log)"

  if [[ "${DJV_PORTABLE_NOTEST:-0}" != 1 && -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]]; then
    say "Checking the launcher draws"
    "$OUT/DefJamLauncher" --selftest "$OUT/launcher_check.png" > "$OUT/launcher_check.log" 2>&1 && echo "launcher ok" || echo "launcher check FAILED"
    if [[ -f disc/SLUS_206.39 ]]; then
      SECS="${DJV_PORTABLE_TEST_SECS:-150}"
      say "Running the portable game for $SECS seconds as a check (a window opens; it closes by itself)"
      echo "testing" > "$OUT/status.txt"
      set +e
      PS2X_FIELD_DISPLAY=1 PS2X_RENDERER=gpu PS2X_GPU_SCALE=4 PS2X_WIDESCREEN=1 PS2X_ASPECT=16:9 \
      PS2X_SHOTS=3600:1 PS2X_SHOT_W=1280 PS2X_CD_IMAGE="$ROOT/iso/Def Jam - Vendetta (USA).iso" \
        timeout "$SECS" "$OUT/ps2EntryRunner" disc/SLUS_206.39 > "$OUT/test_run.log" 2>&1
      echo "game check exit code: $? (124 means it ran the whole time)" | tee -a "$OUT/build.log"
      set -e
    fi
  fi
  echo "done" > "$OUT/status.txt"
  say "Done: release/portable/ps2EntryRunner and release/portable/DefJamLauncher"
  exit 0
fi

# -------------------------------------------------------------------- inside the build box
export DEBIAN_FRONTEND=noninteractive
if ! command -v g++-13 >/dev/null || ! command -v cmake >/dev/null || ! command -v nasm >/dev/null; then
  say "Installing the build tools (first time only)"
  sudo apt-get update -q
  sudo apt-get install -y -q software-properties-common
  sudo add-apt-repository -y ppa:ubuntu-toolchain-r/test
  sudo apt-get update -q
  sudo apt-get install -y -q g++-13 cmake ninja-build git pkg-config nasm make curl xz-utils python3 binutils \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev \
    libgl1-mesa-dev libopengl-dev libglx-dev libxkbcommon-dev libwayland-dev wayland-protocols \
    libasound2-dev libpulse-dev
fi
export CC=gcc-13 CXX=g++-13
JOBS="${JOBS:-$(n=$(nproc); echo $(( n > 16 ? 16 : n )))}"
mkdir -p "$W"

FFP="$W/ffprefix"
FF_CFG=2   # raise this when the FFmpeg options below change
if [[ ! -f "$FFP/.built-$FF_VER-$FF_CFG" ]]; then
  say "Building a small FFmpeg $FF_VER (MPEG-2 and H.264 decoders)"
  # hevc is switched on only because FFmpeg 7.1's H.264 code does not link without it
  rm -rf "$W/ffmpeg-$FF_VER" "$FFP"
  curl -fL "https://ffmpeg.org/releases/ffmpeg-$FF_VER.tar.xz" | tar -xJ -C "$W"
  ( cd "$W/ffmpeg-$FF_VER"
    ./configure --prefix="$FFP" --cc=gcc-13 --disable-everything --disable-programs --disable-doc --disable-network \
      --disable-autodetect --disable-shared --enable-static --enable-pic --disable-avdevice --disable-avfilter \
      --enable-decoder=mpeg2video,mpeg1video,h264,hevc --enable-parser=mpegvideo,h264 > "$W/ffmpeg-configure.log" 2>&1
    make -j"$JOBS" > "$W/ffmpeg-make.log" 2>&1
    make install >> "$W/ffmpeg-make.log" 2>&1 && touch "$FFP/.built-$FF_VER-$FF_CFG" ) || { tail -30 "$W/ffmpeg-configure.log" "$W/ffmpeg-make.log"; exit 1; }
fi

say "Configuring"
# Static FFmpeg libraries depend on each other, so they go in a group at the end of the link line.
FFLIBS="-Wl,--start-group $FFP/lib/libavformat.a $FFP/lib/libavcodec.a $FFP/lib/libswscale.a $FFP/lib/libswresample.a $FFP/lib/libavutil.a -Wl,--end-group -lm -lpthread"
MARCH="${PS2X_MARCH:-x86-64-v2}"
PKG_CONFIG_PATH="$FFP/lib/pkgconfig" cmake -S "$ROOT/tools/PS2Recomp" -B "$W/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF -DPS2X_ENABLE_LTO=OFF -DPS2X_ENABLE_AGRESSIVE_LOGS=OFF \
  -DCMAKE_C_FLAGS="-march=$MARCH" -DCMAKE_CXX_FLAGS="-march=$MARCH" \
  -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc" \
  -DCMAKE_CXX_STANDARD_LIBRARIES="$FFLIBS" > "$W/cmake-configure.log" 2>&1 || { tail -40 "$W/cmake-configure.log"; exit 1; }

say "Compiling the game (a long compile: 10 to 30 minutes the first time)"
if ! cmake --build "$W/build" --target ps2EntryRunner -j"$JOBS" > "$W/build_game.log" 2>&1; then
  echo "compile FAILED: $(grep -c 'error' "$W/build_game.log") error lines; the first ones:"
  grep -n -m 25 -B2 -A6 'error' "$W/build_game.log" | cut -c1-400
  tail -15 "$W/build_game.log" | cut -c1-400
  exit 1
fi
cp -f "$W/build/ps2xRuntime/ps2EntryRunner" "$OUT/ps2EntryRunner"

say "Building the launcher"
D="$W/build/_deps"
g++-13 -O2 -std=c++17 -static-libstdc++ -static-libgcc -o "$OUT/DefJamLauncher" "$ROOT/tools/launcher/launcher.cpp" \
  -I "$D/raylib-src/src" "$D/raylib-build/raylib/libraylib.a" -lm -lpthread -lOpenGL -lGLX -lrt -ldl
strip "$OUT/ps2EntryRunner" "$OUT/DefJamLauncher"

say "What the two programs need from the system"
for b in ps2EntryRunner DefJamLauncher; do
  echo "$b: $(stat -c %s "$OUT/$b") bytes"
  objdump -p "$OUT/$b" | awk '/NEEDED/{printf "  needs %s\n",$2}'
  echo "  newest glibc symbol: $(objdump -T "$OUT/$b" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"
  objdump -T "$OUT/$b" | grep -q 'GLIBCXX_' && echo "  WARNING: still uses the system C++ library" || true
done
echo "inner build finished"
