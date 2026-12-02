#!/usr/bin/env bash
# Pack an upscaled movie for the game: movies_hd/work/<NAME>/out/*.jpg -> movies_hd/<NAME>.h264 + index line.
#   tools/movies/pack_movie.sh INTRO disc/INTRO.MPC
set -euo pipefail
NAME="$1"; MPC="$2"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
WORK="movies_hd/work/$NAME"
INFO="$(python3 tools/movies/mpc_extract.py "$MPC" /dev/null | tail -1)"   # fingerprint <fp> frames <n>
FP="$(echo "$INFO" | awk '{print $2}')"; FRAMES="$(echo "$INFO" | awk '{print $4}')"
SIZE="$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0:s=x "$WORK/out/000000.jpg" | tr x ' ')"
# encoder: x264 when this ffmpeg has it, else the graphics card's (NVENC), else OpenH264
ENCODERS="$(ffmpeg -hide_banner -encoders 2>/dev/null)"
if grep -q " libx264 " <<<"$ENCODERS"; then
  ENC=(-c:v libx264 -preset "${PRESET:-veryfast}" -crf "${CRF:-16}")
elif grep -q " h264_nvenc " <<<"$ENCODERS"; then
  ENC=(-c:v h264_nvenc -preset p5 -rc constqp -qp "${QP:-18}")
elif grep -q " libopenh264 " <<<"$ENCODERS"; then
  ENC=(-c:v libopenh264 -b:v 30M)
else
  echo "this ffmpeg has no H.264 encoder (libx264, h264_nvenc or libopenh264)"; exit 1
fi
ffmpeg -v error -y -framerate 30000/1001 -start_number 0 -i "$WORK/out/%06d.jpg" -frames:v "$FRAMES" \
  "${ENC[@]}" -pix_fmt yuv420p -g 30 -bf 0 -f h264 "movies_hd/$NAME.h264.tmp"
mv -f "movies_hd/$NAME.h264.tmp" "movies_hd/$NAME.h264"
touch movies_hd/index.txt
grep -v " $NAME.h264\$" movies_hd/index.txt > movies_hd/index.txt.tmp || true
echo "$FP $SIZE $FRAMES $NAME.h264" >> movies_hd/index.txt.tmp
mv -f movies_hd/index.txt.tmp movies_hd/index.txt
echo "packed $NAME: $FRAMES frames, $SIZE, fingerprint $FP"
