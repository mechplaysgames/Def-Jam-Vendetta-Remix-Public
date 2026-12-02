#!/usr/bin/env bash
# Re-make every movie on the disc 4x with Real-ESRGAN (run on the PC itself; it uses the graphics card).
#   tools/movies/remake_all.sh              # every .MPC under disc/ that is not in movies_hd/index.txt yet
#   tools/movies/remake_all.sh EABIG T01    # only these
# One movie at a time: pull out the video, unpack the frames, upscale, pack as H.264, add it to the index,
# then delete that movie's working frames. Safe to stop (Ctrl+C) and start again: finished movies are skipped.
# Progress is also written to movies_hd/remake.log.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
MODEL="${MODEL:-realesr-animevideov3}"
LOG="movies_hd/remake.log"
for t in ffmpeg ffprobe python3; do
  command -v "$t" >/dev/null || { echo "'$t' is not installed on this PC"; exit 1; }
done
[[ -x tools/realesrgan/realesrgan-ncnn-vulkan ]] || { echo "tools/realesrgan/realesrgan-ncnn-vulkan is missing"; exit 1; }
mkdir -p movies_hd/work; touch movies_hd/index.txt
say() { echo "$(date +%H:%M:%S) $*" | tee -a "$LOG"; }

mapfile -t ALL < <(find disc -iname '*.MPC' | sort)
TODO=()
for f in "${ALL[@]}"; do
  n="$(basename "$f")"; n="${n%.*}"
  if [[ $# -gt 0 ]]; then
    keep=0; for want in "$@"; do [[ "$want" == "$n" ]] && keep=1; done
    [[ $keep == 1 ]] || continue
  elif grep -q " $n.h264\$" movies_hd/index.txt; then
    continue
  fi
  TODO+=("$f")
done
say "start: ${#TODO[@]} movies to do (of ${#ALL[@]} on the disc)"
START=$SECONDS; DONE=0; FAILED=()
for f in "${TODO[@]}"; do
  n="$(basename "$f")"; n="${n%.*}"; W="movies_hd/work/$n"; T0=$SECONDS
  rm -rf "$W"; mkdir -p "$W/in" "$W/out"
  if python3 tools/movies/mpc_extract.py "$f" "$W/video.m2v" >"$W/extract.log" 2>&1 &&
     ffmpeg -v error -y -i "$W/video.m2v" -start_number 0 "$W/in/%06d.png" </dev/null &&
     (cd tools/realesrgan && ./realesrgan-ncnn-vulkan -i "$ROOT/$W/in" -o "$ROOT/$W/out" -n "$MODEL" -s 4 -f jpg -j 4:4:4) >"$W/upscale.log" 2>&1 &&
     tools/movies/pack_movie.sh "$n" "$f" >"$W/pack.log" 2>&1; then
    DONE=$((DONE + 1))
    say "[$DONE/${#TODO[@]}] $n done in $((SECONDS - T0))s ($(tail -1 "$W/pack.log"))"
    rm -rf "$W"
  else
    FAILED+=("$n")
    say "[fail] $n - see $W/*.log"
  fi
done
python3 tools/movies/index_refine.py . 2>&1 | tee -a "$LOG"
say "finished: $DONE re-made, ${#FAILED[@]} failed (${FAILED[*]:-none}) in $(((SECONDS - START) / 60)) min."
