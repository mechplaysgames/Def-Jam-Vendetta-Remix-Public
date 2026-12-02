#!/usr/bin/env bash
# Make 60 fps versions of every re-made movie (run on the PC itself; uses the GPU).
#   tools/movies/smooth_all.sh            # every movie in movies_hd/index.txt without an .x2. file yet
#   tools/movies/smooth_all.sh EABIG T01  # only these
# One movie at a time via smooth_movie.sh; safe to stop (Ctrl+C) and start again. Progress: movies_hd/smooth.log
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
LOG="movies_hd/smooth.log"
say() { echo "$(date +%H:%M:%S) $*" | tee -a "$LOG"; }
finish() { python3 tools/movies/index_refine.py . 2>&1 | tee -a "$LOG"; }
trap finish EXIT
mapfile -t NAMES < <(grep -v '^#' movies_hd/index.txt | awk '{print $5}' | grep '\.h264$' | grep -v '\.x2\.h264$' | sed 's/\.h264$//' | sort -u)
TODO=()
for n in "${NAMES[@]}"; do
  if [[ $# -gt 0 ]]; then
    keep=0; for want in "$@"; do [[ "$want" == "$n" ]] && keep=1; done
    [[ $keep == 1 ]] || continue
  elif [[ -f "movies_hd/$n.x2.h264" ]] && grep -q " $n.x2.h264\$" movies_hd/index.txt; then
    continue
  fi
  TODO+=("$n")
done
say "start: ${#TODO[@]} movies to make 60 fps (of ${#NAMES[@]})"
START=$SECONDS; DONE=0; FAILED=()
for n in "${TODO[@]}"; do
  T0=$SECONDS
  if tools/movies/smooth_movie.sh "$n" > "movies_hd/smooth_last.log" 2>&1; then
    DONE=$((DONE + 1)); say "[$DONE/${#TODO[@]}] $n done in $((SECONDS - T0))s"
  else
    FAILED+=("$n"); say "[fail] $n: $(tail -1 movies_hd/smooth_last.log)"
  fi
done
say "finished: $DONE made, ${#FAILED[@]} failed (${FAILED[*]:-none}) in $(((SECONDS - START) / 60)) min."
