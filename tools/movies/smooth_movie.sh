#!/usr/bin/env bash
# Make a 60 fps version of a re-made movie with RIFE frame interpolation (run on the PC itself; uses the GPU).
#   tools/movies/smooth_movie.sh INTRO          # movies_hd/INTRO.h264 -> movies_hd/INTRO.x2.h264 + index line
# Needs rife-ncnn-vulkan unpacked anywhere under tools/ (https://github.com/nihui/rife-ncnn-vulkan/releases).
# The game plays an .x2. file two pictures per original picture (moviehd3_patch.py). To go back to the 30 fps
# file, run with PS2X_MOVIE_60=0 (launcher: Extras, 60 fps movies).
set -euo pipefail
NAME="$1"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
RIFE="$(find tools -maxdepth 3 -type f -name rife-ncnn-vulkan -not -path 'tools/PS2Recomp/*' | sed -n 1p)"
[[ -n "$RIFE" ]] || { echo "rife-ncnn-vulkan not found under tools/"; exit 1; }
SRC="movies_hd/$NAME.h264"
[[ -f "$SRC" ]] || { echo "$SRC not found (re-make the movie first)"; exit 1; }
LINE="$(grep " $NAME.h264\$" movies_hd/index.txt | sed -n 1p)"
[[ -n "$LINE" ]] || { echo "$NAME.h264 is not in movies_hd/index.txt"; exit 1; }
read -r FP W H FRAMES _ <<<"$LINE"
WORK="movies_hd/work/$NAME.x2"
rm -rf "$WORK"; mkdir -p "$WORK/in" "$WORK/out"
echo "==> unpacking $FRAMES pictures"
ffmpeg -v error -y -f h264 -i "$SRC" -frames:v "$FRAMES" -q:v 1 -start_number 0 "$WORK/in/%06d.jpg" </dev/null
echo "==> interpolating (RIFE ${MODEL:-rife-v4.6})"
RDIR="$(dirname "$RIFE")"
( cd "$RDIR" && time ./rife-ncnn-vulkan -i "$ROOT/$WORK/in" -o "$ROOT/$WORK/out" -m "${MODEL:-rife-v4.6}" -n "$((FRAMES * 2))" -f %08d.jpg -j 4:4:4 )
N="$(ls "$WORK/out" | wc -l)"
echo "==> packing $N pictures"
ENCODERS="$(ffmpeg -hide_banner -encoders 2>/dev/null)"
if grep -q " libx264 " <<<"$ENCODERS"; then ENC=(-c:v libx264 -preset "${PRESET:-veryfast}" -crf "${CRF:-16}")
elif grep -q " h264_nvenc " <<<"$ENCODERS"; then ENC=(-c:v h264_nvenc -preset p5 -rc constqp -qp "${QP:-18}")
else ENC=(-c:v libopenh264 -b:v 40M); fi
# (sed, not "head -1": head closes the pipe early, which pipefail treats as a failure)
FIRST="$(ls "$WORK/out" | sed -n 1p)"; START="$((10#${FIRST%.*}))"; DIGITS="${#FIRST}"; DIGITS="$((DIGITS - 4))"
ffmpeg -v error -y -framerate 60000/1001 -start_number "$START" -i "$WORK/out/%0${DIGITS}d.jpg" -frames:v "$((FRAMES * 2))" \
  "${ENC[@]}" -pix_fmt yuv420p -g 60 -bf 0 -f h264 "movies_hd/$NAME.x2.h264.tmp"
mv -f "movies_hd/$NAME.x2.h264.tmp" "movies_hd/$NAME.x2.h264"
grep -v " $NAME.x2.h264\$" movies_hd/index.txt > movies_hd/index.txt.tmp || true
echo "$FP $W $H $((FRAMES * 2)) $NAME.x2.h264" >> movies_hd/index.txt.tmp
mv -f movies_hd/index.txt.tmp movies_hd/index.txt
rm -rf "$WORK"
echo "==> done: movies_hd/$NAME.x2.h264 ($((FRAMES * 2)) pictures)."
