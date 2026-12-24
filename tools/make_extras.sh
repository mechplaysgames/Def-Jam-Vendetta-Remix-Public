#!/usr/bin/env bash
# Make the optional extras from YOUR OWN disc: re-made movies, 60 fps movies, hi-res images, button prompts.
# Nothing is downloaded except two free upscaling tools; every picture and movie is made on this PC from the
# files setup_recomp.sh extracted from your disc. Run from the normal desktop session (it uses the graphics card).
#
#   tools/make_extras.sh             everything below, in order
#   tools/make_extras.sh tools       download Real-ESRGAN and RIFE into tools/ (about 550 MB unpacked)
#   tools/make_extras.sh movies      re-make all movies 4x and make their 60 fps versions (hours; about 12 GB)
#   tools/make_extras.sh textures    upscale the images captured so far, then make the button prompts
#
# Movies need no playing: they come straight off the disc. Hi-res images only exist for what the game has drawn
# while "Capture" was on (launcher: Extras, Capture), so capture first: visit the menus and play a fight with
# each fighter you care about. Everything is safe to stop with Ctrl+C and start again; finished work is kept.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
STEP="${1:-all}"
ESRGAN_URL="https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-ubuntu.zip"
RIFE_URL="https://github.com/nihui/rife-ncnn-vulkan/releases/download/20221029/rife-ncnn-vulkan-20221029-ubuntu.zip"

say() { printf '\n==> %s\n' "$*"; }
have() { command -v "$1" >/dev/null 2>&1; }
need() { for t in "$@"; do have "$t" || { echo "'$t' is not installed. Install it and run this again."; exit 1; }; done; }

fetch_tools() {
  need curl unzip
  if [[ ! -x tools/realesrgan/realesrgan-ncnn-vulkan ]]; then
    say "Downloading Real-ESRGAN (upscaler)"
    mkdir -p tools/realesrgan
    curl -L --fail -o tools/realesrgan/realesrgan.zip "$ESRGAN_URL" || { echo "download failed: $ESRGAN_URL"; exit 1; }
    unzip -q -o tools/realesrgan/realesrgan.zip -d tools/realesrgan && rm -f tools/realesrgan/realesrgan.zip
    chmod +x tools/realesrgan/realesrgan-ncnn-vulkan
  fi
  if [[ -z "$(find tools/Rife -maxdepth 2 -type f -name rife-ncnn-vulkan 2>/dev/null | sed -n 1p)" ]]; then
    say "Downloading RIFE (makes the in-between pictures for 60 fps)"
    mkdir -p tools/Rife
    curl -L --fail -o tools/Rife/rife.zip "$RIFE_URL" || { echo "download failed: $RIFE_URL"; exit 1; }
    unzip -q -o tools/Rife/rife.zip -d tools/Rife && rm -f tools/Rife/rife.zip
    chmod +x tools/Rife/*/rife-ncnn-vulkan
  fi
  echo "tools ready: tools/realesrgan, tools/Rife"
}

movies() {
  need ffmpeg ffprobe python3
  [[ -d disc ]] || { echo "disc/ not found: run setup_recomp.sh first"; exit 1; }
  fetch_tools
  say "Re-making the movies (the long part; progress in movies_hd/remake.log)"
  tools/movies/remake_all.sh || echo "some movies failed: run this again to retry them"
  say "Making 60 fps versions (progress in movies_hd/smooth.log)"
  tools/movies/smooth_all.sh || echo "some movies failed: run this again to retry them"
  echo "movies: $(ls movies_hd/*.h264 2>/dev/null | grep -vc '\.x2\.') re-made, $(ls movies_hd/*.x2.h264 2>/dev/null | wc -l) at 60 fps"
}

# Steps that need ImageMagick or Pillow run here when this session has them, otherwise inside the build
# distrobox (image-based systems such as Bazzite have neither on the host).
in_box() {
  local check="$1"; shift
  if bash -c "$check" >/dev/null 2>&1; then
    "$@"
  elif have distrobox && distrobox list 2>/dev/null | grep -qw ps2dev; then
    distrobox enter ps2dev -- bash -c "cd \"$ROOT\" && { $check >/dev/null 2>&1 || sudo dnf install -y ImageMagick python3-pillow dejavu-sans-fonts; } && $(printf '%q ' "$@")"
  else
    echo "This step needs ImageMagick and Python Pillow (packages: ImageMagick, python3-pillow). Install them and run this again."
    return 1
  fi
}

textures() {
  if ! ls textures_dump/2d/*.png textures_dump/3d/*.png >/dev/null 2>&1; then
    echo "No captured images yet. In the launcher open Extras, set Capture to \"Next run only\", then visit the"
    echo "menus and play a fight with each fighter you want sharper. Quit and run this again."
    return 0
  fi
  fetch_tools
  for set in 2d 3d; do
    ls textures_dump/$set/*.png >/dev/null 2>&1 || continue
    say "Hi-res images, $set set: $(ls textures_dump/$set | wc -l) captured"
    in_box "command -v magick || command -v convert" env SET=$set tools/textures/upscale_textures.sh prep || return 1
    SET=$set tools/textures/upscale_textures.sh ai || return 1
    in_box "command -v magick || command -v convert" env SET=$set tools/textures/upscale_textures.sh merge || return 1
  done
  say "Button prompts (Xbox and Switch sets)"
  in_box "python3 -c 'import PIL'" python3 tools/prompts/make_prompts.py . ||
    echo "prompts skipped: they need the menu images captured (main menu and a fighter-select screen)"
  echo "hi-res images: $(ls textures_hd 2>/dev/null | wc -l) in textures_hd"
}

[[ -f /run/.containerenv ]] && echo "Note: this is running inside a container. The upscalers need the graphics card; if they fail, run it from the normal desktop session."
case "$STEP" in
  tools) fetch_tools ;;
  movies) movies ;;
  textures) textures ;;
  all) movies; textures ;;
  *) echo "usage: tools/make_extras.sh [tools|movies|textures]"; exit 1 ;;
esac
say "Done. The launcher's Picture page shows what was found."
