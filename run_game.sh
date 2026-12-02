#!/usr/bin/env bash
# Launch the recompiled game on the HOST (needs the NVIDIA driver), even if run from the distrobox.
cd "$(dirname "$0")"
if [[ -f /run/.containerenv || -f /.dockerenv ]]; then
  if command -v distrobox-host-exec >/dev/null; then
    # distrobox-host-exec does not forward the environment; pass PS2X_* settings explicitly
    mapfile -t fwd < <(env | grep -E '^PS2X_[A-Z0-9_]+=')
    exec distrobox-host-exec env "${fwd[@]}" bash "$PWD/run_game.sh" "$@"
  fi
  echo "Run this from the Bazzite terminal, not the container."; exit 1
fi
echo "==> running (log: run.log) - close the window or Ctrl+C to stop"
# Boot from disc/ so the runtime's cdRoot is the extracted disc; give it the ISO for raw sector reads.
# Def Jam renders 512x224 double-buffered frames for interlaced output
export PS2X_FIELD_DISPLAY="${PS2X_FIELD_DISPLAY:-1}"
# Default to the GPU renderer at 5x (2560x2240 internal), enough to fill a 4K screen
export PS2X_RENDERER="${PS2X_RENDERER:-gpu}"
export PS2X_GPU_SCALE="${PS2X_GPU_SCALE:-10}"
# True 16:9: wider 3D view, shown at 16:9 (the 2D HUD is stretched)
export PS2X_WIDESCREEN="${PS2X_WIDESCREEN:-1}"
export PS2X_ASPECT="${PS2X_ASPECT:-16:9}"
export PS2X_CD_IMAGE="${PS2X_CD_IMAGE:-$PWD/iso/Def Jam - Vendetta (USA).iso}"
tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner disc/SLUS_206.39 "$@" > run.log 2>&1
echo "==> exited with code $?. Last lines of run.log:"
grep -vE '^INFO' run.log | tail -8
