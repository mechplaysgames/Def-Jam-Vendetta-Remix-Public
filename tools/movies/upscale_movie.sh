#!/usr/bin/env bash
# Upscale one unpacked movie 4x with Real-ESRGAN (run on the PC itself; it uses the graphics card).
#   tools/movies/upscale_movie.sh INTRO
# Reads movies_hd/work/<NAME>/in/*.png, writes movies_hd/work/<NAME>/out/*.jpg, then a "done" marker.
set -euo pipefail
NAME="${1:-INTRO}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$ROOT/movies_hd/work/$NAME"
[[ -d "$WORK/in" ]] || { echo "no frames in $WORK/in"; exit 1; }
mkdir -p "$WORK/out"
rm -f "$WORK/upscale.done"
cd "$ROOT/tools/realesrgan"
echo "==> upscaling $(ls "$WORK/in" | wc -l) frames of $NAME (progress is printed per frame)"
time ./realesrgan-ncnn-vulkan -i "$WORK/in" -o "$WORK/out" -n realesr-animevideov3 -s 4 -f jpg -j 4:4:4
echo "$(ls "$WORK/out" | wc -l) frames" > "$WORK/upscale.done"
echo "==> done: $(cat "$WORK/upscale.done")."
