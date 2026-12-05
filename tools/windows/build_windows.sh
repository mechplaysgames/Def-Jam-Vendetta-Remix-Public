#!/usr/bin/env bash
# EXPERIMENT: try to compile the game program for Windows, from Linux, with MinGW-w64 (GCC for Windows).
#
#   bash tools/windows/build_windows.sh          run this in a normal terminal (not inside a container)
#
# This is a compile test, not a working port: it builds as much as it can (ninja -k 0), then writes a summary
# of every error to release/windows/summary.txt so the Linux-only parts that need porting can be listed.
# Needs an existing normal build (the generated game code) and distrobox. It creates a Fedora container called
# "djv-win" and compiles in ~/.cache/djv-win; nothing in the normal build is touched.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
OUT="$ROOT/release/windows"
W="${DJV_WIN_WORK:-$HOME/.cache/djv-win}"
BOX="${DJV_WIN_BOX:-djv-win}"
say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; echo "failed: $*" > "$OUT/status.txt"; exit 1; }
mkdir -p "$OUT"

if [[ "${1:-}" != inner ]]; then
  [[ -f /run/.containerenv || -f /.dockerenv ]] && die "run this in a normal terminal, not inside a container"
  command -v distrobox >/dev/null || die "distrobox is needed"
  [[ -f tools/PS2Recomp/ps2xRuntime/src/runner/register_functions.cpp ]] || die "do a normal build first"
  echo "starting" > "$OUT/status.txt"
  if ! distrobox list 2>/dev/null | grep -qw "$BOX"; then
    say "Creating the build box \"$BOX\" (Fedora container; your system itself is not changed)"
    distrobox create --yes --name "$BOX" --image registry.fedoraproject.org/fedora-toolbox:latest || die "could not create the distrobox"
  fi
  echo "building" > "$OUT/status.txt"
  distrobox enter "$BOX" -- bash "$ROOT/tools/windows/build_windows.sh" inner 2>&1 | tee "$OUT/console.log"
  # ---- if a Windows program came out, try it under Proton (DJV_WIN_NOTEST=1 skips this)
  if [[ -f "$OUT/ps2EntryRunner.exe" && "${DJV_WIN_NOTEST:-0}" != 1 ]]; then
    PROTON="${DJV_PROTON:-}"
    if [[ -z "$PROTON" ]]; then
      for d in "$HOME/.steam/steam" "$HOME/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
        for c in "$d"/compatibilitytools.d/*/proton "$d"/steamapps/common/Proton*/proton; do
          [[ -x "$c" ]] && PROTON="$c"
        done
        [[ -n "$PROTON" ]] && { STEAMDIR="$d"; break; }
      done
    fi
    if [[ -z "$PROTON" ]]; then
      echo "no Proton found (looked in the Steam folders); the Windows program was not run" | tee -a "$OUT/summary.txt"
    elif [[ ! -f disc/SLUS_206.39 ]]; then
      echo "disc/ is missing; the Windows program was not run" | tee -a "$OUT/summary.txt"
    else
      SECS="${DJV_WIN_TEST_SECS:-240}"
      say "Running the Windows program under Proton for $SECS seconds as a check (a window opens; it closes by itself)"
      echo "proton: $PROTON" | tee -a "$OUT/summary.txt"
      mkdir -p "$W/pfx"
      PENV=(env STEAM_COMPAT_DATA_PATH="$W/pfx" STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAMDIR:-$HOME/.steam/steam}" SteamGameId=djvtest SteamAppId=0)
      cd "$OUT"   # from here on everything runs in the Windows package folder, the way a Windows user has it
      # automated testing: the game reads presses and screenshot requests from claude_ctl/ in its own folder
      [[ -L claude_ctl ]] || { rm -rf claude_ctl; ln -s ../../claude_ctl claude_ctl; }
      if [[ -f DefJamLauncher.exe ]]; then
        rm -f launcher_check.png
        "${PENV[@]}" timeout 90 "$PROTON" run DefJamLauncher.exe --selftest launcher_check.png > launcher_check.log 2>&1
        [[ -f launcher_check.png ]] && echo "launcher window: drawn (launcher_check.png)" | tee -a summary.txt || echo "launcher window: NOT drawn" | tee -a summary.txt
        if [[ ! -f disc/SLUS_206.39 && -f "$ROOT/iso/Def Jam - Vendetta (USA).iso" ]]; then
          say "Disc setup by the Windows launcher (several minutes)"
          echo "setup $(date +%s)" > status.txt
          T0=$(date +%s)
          "${PENV[@]}" timeout 1500 "$PROTON" run DefJamLauncher.exe --setup "Z:$(readlink -f "$ROOT/iso/Def Jam - Vendetta (USA).iso")" > setup_run.log 2>&1
          echo "disc setup exit code: $? after $(( $(date +%s) - T0 )) s; last line: $(tail -1 install.log 2>/dev/null)" | tee -a summary.txt
        fi
      fi
      if [[ ! -f disc/SLUS_206.39 ]]; then
        echo "no disc in the Windows folder; the game was not run" | tee -a summary.txt
        echo "done" > status.txt; exit 0
      fi
      # The game's own messages go to game.log through a small batch file.
      printf '%s\r\n' '@echo off' 'ps2EntryRunner.exe disc/SLUS_206.39 > game.log 2>&1' 'echo exit code %errorlevel% >> game.log' > run_test.bat
      # DJV_WIN_CONFIGS: space-separated "name" or "name:VAR=value[,VAR=value]"; each is one run of $SECS seconds.
      for cfg in ${DJV_WIN_CONFIGS:-default}; do
        name="${cfg%%:*}"; extra=(); [[ "$cfg" == *:* ]] && IFS=, read -r -a extra <<< "${cfg#*:}"
        echo "run \"$name\" ${extra[*]}" | tee -a "$OUT/summary.txt"
        echo "testing $(date +%s) $name" > "$OUT/status.txt"
        "${PENV[@]}" \
          PS2X_RENDERER=gpu PS2X_PERF_LOG=1 PS2X_FIELD_DISPLAY=1 PS2X_GPU_SCALE="${DJV_WIN_SCALE:-10}" PS2X_FULLSCREEN=1 PS2X_WIDESCREEN=1 PS2X_ASPECT=16:9 \
          PS2X_SHOTS=3600:1 PS2X_SHOT_W=1280 PS2X_CD_IMAGE="iso/Def Jam - Vendetta (USA).iso" \
          PROTON_LOG=1 PROTON_LOG_DIR="$OUT" "${extra[@]}" \
          timeout --signal=TERM --kill-after=10 "$SECS" "$PROTON" run cmd.exe /c run_test.bat > "$OUT/test_run.log" 2>&1
        echo "  exit code: $? (124 means it ran the whole time)" | tee -a "$OUT/summary.txt"
        pkill -f 'ps2EntryRunner\.exe' 2>/dev/null; sleep 3
        cp -f "$OUT/game.log" "$OUT/game_$name.log" 2>/dev/null
      done
    fi
  fi
  echo "done" > "$OUT/status.txt"
  say "Finished. The result is in release/windows/summary.txt"
  exit 0
fi

# -------------------------------------------------------------------- inside the build box
if ! command -v x86_64-w64-mingw32-g++ >/dev/null || ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
  say "Installing the Windows cross-compiler (first time only)"
  sudo dnf install -y -q mingw64-gcc-c++ mingw64-winpthreads-static mingw64-filesystem cmake ninja-build git python3 unzip binutils \
    || { echo "installing the tools failed"; exit 1; }
fi
x86_64-w64-mingw32-g++ --version | head -1
TC="$(ls /usr/share/mingw/toolchain-mingw64.cmake 2>/dev/null)"
[[ -n "$TC" ]] || { echo "the MinGW CMake toolchain file is missing"; exit 1; }
BUILD="$W/build"; LDF="-static -static-libgcc -static-libstdc++"; OBJDUMP=x86_64-w64-mingw32-objdump; WCXX=x86_64-w64-mingw32-g++
if [[ "${DJV_WIN_TOOLCHAIN:-gcc}" == clang ]]; then
  # llvm-mingw: Clang with libc++, whose locks, condition variables and thread-local storage use the native
  # Windows ones (GCC's MinGW runtime emulates them, which is slower). Downloaded once into the work folder.
  LM="$W/llvm-mingw"
  if [[ ! -x "$LM/bin/x86_64-w64-mingw32-clang++" ]]; then
    say "Downloading llvm-mingw (first time only)"
    URL="$(curl -fsSL https://api.github.com/repos/mstorsjo/llvm-mingw/releases/latest | grep -o 'https://[^"]*-ucrt-ubuntu-[0-9.]*-x86_64\.tar\.xz' | sed -n 1p)"
    [[ -n "$URL" ]] || { echo "could not find the llvm-mingw download"; exit 1; }
    echo "$URL"
    curl -fL --progress-bar "$URL" -o "$W/llvm-mingw.tar.xz" || { echo "download failed"; exit 1; }
    mkdir -p "$LM" && tar -xJf "$W/llvm-mingw.tar.xz" -C "$LM" --strip-components=1 || { echo "unpacking failed"; exit 1; }
  fi
  "$LM/bin/x86_64-w64-mingw32-clang++" --version | head -1
  TC="$W/toolchain-clang.cmake"
  cat > "$TC" <<EOF
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $LM/bin/x86_64-w64-mingw32-clang)
set(CMAKE_CXX_COMPILER $LM/bin/x86_64-w64-mingw32-clang++)
set(CMAKE_RC_COMPILER $LM/bin/x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH $LM/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
EOF
  BUILD="$W/build-clang"; LDF="-static"; OBJDUMP="$LM/bin/x86_64-w64-mingw32-objdump"; WCXX="$LM/bin/x86_64-w64-mingw32-clang++"
fi
JOBS="${JOBS:-$(n=$(nproc); echo $(( n > 16 ? 16 : n )))}"
mkdir -p "$W"

# raylib has functions named like Win32 ones (CloseWindow, ShowCursor, PlaySound). The link line lists user32
# before raylib, so the game's calls would bind to the Win32 functions and then clash with raylib's. Marking the
# names undefined and naming raylib's library first makes the linker take raylib's.
RL="$BUILD/_deps/raylib-build/raylib/libraylib.a"
configure() {
cmake -S "$ROOT/tools/PS2Recomp" -B "$BUILD" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TC" \
  -DCMAKE_BUILD_TYPE=Release -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF -DPS2X_BUILD_RECOMP=OFF -DPS2X_BUILD_ANALYZER=OFF \
  -DPS2X_ENABLE_LTO=OFF -DPS2X_ENABLE_AGRESSIVE_LOGS=OFF -DPS2X_SHOW_WINDOWS_CONSOLE="${DJV_WIN_CONSOLE:-OFF}" \
  -DCMAKE_C_FLAGS="-march=x86-64-v2" -DCMAKE_CXX_FLAGS="-march=x86-64-v2" \
  -DCMAKE_EXE_LINKER_FLAGS="$1" > "$W/configure.log" 2>&1
}
say "Configuring for Windows"
if [[ ! -f "$RL" ]]; then
  configure "$LDF" && cmake --build "$BUILD" --target raylib -j"$JOBS" > "$W/raylib.log" 2>&1
fi
configure "$LDF -Wl,-u,CloseWindow -Wl,-u,ShowCursor -Wl,-u,PlaySound $RL"
CFG=$?
{
  echo "Windows compile test, $(date '+%Y-%m-%d %H:%M')"
  echo "toolchain: ${DJV_WIN_TOOLCHAIN:-gcc}, build folder $BUILD"
  echo "configure exit code: $CFG"
} > "$OUT/summary.txt"
if [[ $CFG -ne 0 ]]; then
  { echo; echo "--- configure failed; last lines ---"; grep -n -i -B2 -A12 'CMake Error' "$W/configure.log" | head -120; tail -25 "$W/configure.log"; } >> "$OUT/summary.txt"
  cat "$OUT/summary.txt"; exit 1
fi

say "Compiling everything it can (errors do not stop it)"
cmake --build "$BUILD" --target ps2EntryRunner -j"$JOBS" -- -k 0 > "$W/build.log" 2>&1
RC=$?
{
  echo "build exit code: $RC (0 means a Windows program was produced)"
  echo "last progress line: $(grep -o '^\[[0-9]*/[0-9]*\]' "$W/build.log" | tail -1)"
  echo "build steps that failed: $(grep -c '^FAILED:' "$W/build.log")"
  echo
  echo "--- failed steps ---"
  grep '^FAILED:' "$W/build.log" | cut -c1-220 | sort | uniq -c | sort -rn | head -60
  echo
  echo "--- error messages, most frequent first (paths shortened) ---"
  grep -E '(error|fatal error):|undefined reference|undefined symbol|duplicate symbol|cannot find' "$W/build.log" \
    | sed -E 's#/[^ :]*/(ps2xRuntime|_deps)/#\1/#g; s#:[0-9]+:[0-9]+:#:#' | cut -c1-260 | sort | uniq -c | sort -rn | head -150
  echo
  echo "--- files with errors ---"
  grep -E '(error|fatal error):' "$W/build.log" | sed -E 's#/[^ :]*/(ps2xRuntime|_deps)/#\1/#g' | cut -d: -f1 | sort | uniq -c | sort -rn | head -60
  echo
  if [[ -f "$BUILD/ps2xRuntime/ps2EntryRunner.exe" ]]; then
    cp -f "$BUILD/ps2xRuntime/ps2EntryRunner.exe" "$OUT/ps2EntryRunner.exe"
    cp -f "$BUILD"/ps2xRuntime/*.dll "$OUT/" 2>/dev/null
    for d in libwinpthread-1.dll libgcc_s_seh-1.dll libstdc++-6.dll; do   # only if the static link left a dependency on them
      "$OBJDUMP" -p "$OUT/ps2EntryRunner.exe" | grep -q "DLL Name: $d" && cp -f "/usr/x86_64-w64-mingw32/sys-root/mingw/bin/$d" "$OUT/"
    done
    echo "PRODUCED: ps2EntryRunner.exe, $(stat -c %s "$OUT/ps2EntryRunner.exe") bytes"
    "$OBJDUMP" -p "$OUT/ps2EntryRunner.exe" | awk '/DLL Name/{print "  needs "$3}'
  else
    rm -f "$OUT/ps2EntryRunner.exe"
    echo "no Windows program produced"
  fi
} >> "$OUT/summary.txt"
head -c 600000 "$W/build.log" > "$OUT/build_head.log"
if [[ -f "$OUT/ps2EntryRunner.exe" ]]; then
  say "Building the Windows launcher"
  if "$WCXX" -O2 -s -std=c++17 -static -mwindows -o "$OUT/DefJamLauncher.exe" \
       "$ROOT/tools/launcher/launcher.cpp" "$ROOT/tools/launcher/launcher_win.cpp" -I "$BUILD/_deps/raylib-src/src" "$RL" \
       -lopengl32 -lgdi32 -lwinmm -lcomdlg32 -lshell32 -ladvapi32 -lurlmon > "$W/launcher.log" 2>&1; then
    echo "PRODUCED: DefJamLauncher.exe, $(stat -c %s "$OUT/DefJamLauncher.exe") bytes" | tee -a "$OUT/summary.txt"
  else
    rm -f "$OUT/DefJamLauncher.exe"
    { echo "launcher build FAILED:"; grep -E 'error|undefined|multiple definition' "$W/launcher.log" | sed -E 's#/[^ :]*/tools/launcher/##' | cut -c1-240 | head -40; } | tee -a "$OUT/summary.txt"
  fi
fi
if [[ -f "$OUT/ps2EntryRunner.exe" ]]; then
  # chd2iso_native.exe turns a .chd disc image into the .iso the launcher sets up from. It uses libchdr
  # (BSD-3-Clause, with its bundled LZMA, zlib (miniz), zstd and FLAC decoders), fetched once at a fixed commit.
  say "Building the .chd converter"
  LIBCHDR_COMMIT=72db197125ab29f1ef3bec4066884ec0e10851c8
  CH="$W/libchdr"
  if [[ "$(git -C "$CH" rev-parse HEAD 2>/dev/null)" != "$LIBCHDR_COMMIT" ]]; then
    rm -rf "$CH"
    git clone -q https://github.com/rtissera/libchdr "$CH" && git -C "$CH" checkout -q "$LIBCHDR_COMMIT" \
      && git -C "$CH" submodule update -q --init --recursive || echo "could not fetch libchdr" >> "$OUT/summary.txt"
  fi
  WCC="${WCXX%++}"; [[ "$WCC" == *clang ]] || WCC="${WCXX%g++}gcc"
  CHINC=(-I "$CH/include"); for d in "$CH"/deps/lzma-*/include "$CH"/deps/miniz-* "$CH"/deps/zstd-*/lib; do CHINC+=(-I "$d"); done
  if [[ -f "$CH/unity.c" ]] && \
     "$WCC" -O2 -c "${CHINC[@]}" "$CH/unity.c" -o "$W/chdr_unity.o" > "$W/chd2iso.log" 2>&1 && \
     "$WCXX" -O2 -std=c++17 -static -I "$CH/include" -o "$OUT/chd2iso_native.exe" \
       "$ROOT/tools/chd2iso/chd2iso_native.cpp" "$W/chdr_unity.o" >> "$W/chd2iso.log" 2>&1; then
    cp -f "$CH/LICENSE.txt" "$OUT/libchdr-LICENSE.txt"
    echo "PRODUCED: chd2iso_native.exe, $(stat -c %s "$OUT/chd2iso_native.exe") bytes" | tee -a "$OUT/summary.txt"
  else
    rm -f "$OUT/chd2iso_native.exe"
    { echo "chd2iso build FAILED:"; grep -E 'error|undefined' "$W/chd2iso.log" | cut -c1-240 | head -20; } | tee -a "$OUT/summary.txt"
  fi
fi
sed -n '1,45p' "$OUT/summary.txt"
echo "inner build finished"
