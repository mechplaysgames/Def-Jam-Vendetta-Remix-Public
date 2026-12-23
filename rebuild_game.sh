#!/usr/bin/env bash
# Recompile the ELF -> copy generated code into the runtime -> build ps2EntryRunner.
# Run INSIDE the ps2dev distrobox. Then run the game from the Bazzite terminal:
#   tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner elf/SLUS_206.39 > run.log 2>&1
set -euo pipefail
cd "$(dirname "$0")"
RT=tools/PS2Recomp/ps2xRuntime
BUILD=tools/PS2Recomp/out/build
# this project's own runtime files (the renderer; an empty VU1 table until programs have been translated)
cp -f tools/gpu/gs_gpu_renderer.h "$RT/include/runtime/gs/gs_gpu_renderer.h"
cmp -s tools/input/ps2x_controls.h "$RT/include/ps2x_controls.h" || cp -f tools/input/ps2x_controls.h "$RT/include/ps2x_controls.h"
cmp -s tools/input/ps2x_players.h "$RT/include/ps2x_players.h" || cp -f tools/input/ps2x_players.h "$RT/include/ps2x_players.h"
cmp -s tools/launcher/ps2x_window_check.h "$RT/include/ps2x_window_check.h" || cp -f tools/launcher/ps2x_window_check.h "$RT/include/ps2x_window_check.h"
cmp -s tools/launcher/ps2x_aspect.h "$RT/include/ps2x_aspect.h" || cp -f tools/launcher/ps2x_aspect.h "$RT/include/ps2x_aspect.h"
cmp -s tools/input/ps2x_rumble.cpp "$RT/src/lib/ps2_rumble.cpp" || cp -f tools/input/ps2x_rumble.cpp "$RT/src/lib/ps2_rumble.cpp"
cmp -s tools/perf/ps2x_slowdown.cpp "$RT/src/lib/ps2_slowdown.cpp" || cp -f tools/perf/ps2x_slowdown.cpp "$RT/src/lib/ps2_slowdown.cpp"
cmp -s tools/gpu/gs_gpu_renderer.cpp "$RT/src/lib/gs/gs_gpu_renderer.cpp" || cp -f tools/gpu/gs_gpu_renderer.cpp "$RT/src/lib/gs/gs_gpu_renderer.cpp"
if [[ ! -f "$RT/src/lib/vu/vu1_aot_generated.cpp" && ! -f vu1_dump/index.txt ]]; then
  EMPTY="$(mktemp -d)"; : > "$EMPTY/index.txt"
  python3 tools/vu1aot/gen_vu1_aot.py "$EMPTY" "$RT/src/lib/vu/vu1_aot_generated.cpp"; rm -rf "$EMPTY"
fi
echo "==> building the recompiler (log: build_recomp.log)"
cmake --build "$BUILD" --target ps2_recomp -j"${JOBS:-4}" > build_recomp.log 2>&1 || { echo "==> recompiler build FAILED (see build_recomp.log)"; exit 1; }
echo "==> recompiling (log: project/recomp.log)"
rm -rf project/output.new && sed 's#^output = .*#output = "project/output.new/"#' project/config.toml > project/.config.run.toml
tools/PS2Recomp/out/build/ps2xRecomp/ps2_recomp project/.config.run.toml > project/recomp.log 2>&1 || { tail -20 project/recomp.log; exit 1; }
grep -E "Functions processed|Warnings:" project/recomp.log
echo "==> syncing generated code into runtime"
# remove previously generated sources (keep runtime's own files), then copy fresh ones
if [[ -f project/.generated_files ]]; then
  while read -r f; do [[ -n "$f" ]] && rm -f "$RT/src/runner/$f"; done < project/.generated_files
fi
( cd project/output.new && ls *.cpp ) > project/.generated_files
cp -f project/output.new/*.cpp "$RT/src/runner/"
cp -f project/output.new/*.h "$RT/include/"
rm -rf project/output && mv project/output.new project/output
python3 tools/scripts/widescreen_patch.py tools/PS2Recomp
python3 tools/scripts/storyselect_patch.py tools/PS2Recomp
if [[ -f vu1_dump/index.txt ]]; then
  echo "==> translating VU1 microcode (vu1_dump -> native code)"
  GEN=$RT/src/lib/vu/vu1_aot_generated.cpp
  python3 tools/vu1aot/gen_vu1_aot.py vu1_dump "$GEN.new"
  if cmp -s "$GEN.new" "$GEN"; then rm -f "$GEN.new"; else mv -f "$GEN.new" "$GEN"; fi
fi
echo "==> building ps2EntryRunner (log: build_game.log)"
cmake "$BUILD" > /dev/null   # re-glob sources
if cmake --build "$BUILD" --target ps2EntryRunner -j"${JOBS:-4}" > build_game.log 2>&1; then
  tools/launcher/build_launcher.sh || echo "==> launcher build failed (the game itself is fine)"
  echo "==> OK. Start the game with:  ./DefJamLauncher  (or ./run_game.sh)"
else
  echo "==> build FAILED: $(grep -c 'error:' build_game.log) errors (see build_game.log)"; exit 1
fi
