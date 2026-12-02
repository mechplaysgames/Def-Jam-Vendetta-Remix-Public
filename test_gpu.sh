#!/usr/bin/env bash
# One-step GPU renderer test: rebuild in the ps2dev distrobox, then run with the GPU renderer.
# Usage (from the Bazzite terminal):  ./test_gpu.sh [scale]     e.g. ./test_gpu.sh 3
set -uo pipefail
cd "$(dirname "$0")"
SCALE="${1:-1}"
echo "==> rebuilding inside the ps2dev distrobox"
distrobox enter ps2dev -- bash -c "cd \"$PWD\" && ./rebuild_game.sh" || { echo "==> build failed (see build_game.log)"; exit 1; }
echo "==> running with the GPU renderer at ${SCALE}x (F3 switches CPU/GPU picture)"
PS2X_RENDERER=gpu PS2X_GPU_SCALE="$SCALE" PS2X_GPU_TRACE=1 PS2X_PERF_LOG=1 ./run_game.sh
echo "==> GPU renderer messages:"
grep -a "\[gpu\]" run.log | head -40
