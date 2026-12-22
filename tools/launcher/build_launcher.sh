#!/usr/bin/env bash
# Build the launcher (inside the ps2dev distrobox, after the game build has produced raylib).
set -euo pipefail
cd "$(dirname "$0")/../.."
B=tools/PS2Recomp/out/build/_deps
g++ -O2 -std=c++17 -o DefJamLauncher tools/launcher/launcher.cpp -I "$B/raylib-src/src" \
    "$B/raylib-build/raylib/libraylib.a" -lm -lpthread -lOpenGL -lGLX -lrt -ldl
echo "==> built ./DefJamLauncher"
# Smoke test: draw each launcher page once and save a picture (skipped when there is no display).
# Inside the distrobox the window is opened on the host, which has the graphics driver.
# distrobox-host-exec does not pass the display settings on, so they are given to it explicitly
onhost() {
  if [[ -f /run/.containerenv ]] && command -v distrobox-host-exec >/dev/null; then
    distrobox-host-exec env DISPLAY="${DISPLAY:-:0}" WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-}" XAUTHORITY="${XAUTHORITY:-}" XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-}" "$@"
  else "$@"; fi
}
onhost "$PWD/DefJamLauncher" --selftest launcher_preview.png > launcher_selftest.log 2>&1 && echo "==> preview: launcher_preview.png" || echo "==> preview skipped (no display, or the launcher failed: see launcher_selftest.log)"
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_extras.png extras > /dev/null 2>&1 || true
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_setup.png setup > /dev/null 2>&1 || true
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_controls.png controls > /dev/null 2>&1 || true
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_options.png options > /dev/null 2>&1 || true
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_achievements.png achievements > /dev/null 2>&1 || true
onhost "$PWD/DefJamLauncher" --selftest launcher_preview_restore.png restore > /dev/null 2>&1 || true
onhost env PS2X_LAUNCHER_FAKE_UPDATE=v0.2.4-test "$PWD/DefJamLauncher" --selftest launcher_preview_update.png > /dev/null 2>&1 || true
