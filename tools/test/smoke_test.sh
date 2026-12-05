#!/usr/bin/env bash
# Smoke test before a release: starts the game on a fresh test memory card (never your saves), goes to a Battle
# fight by itself, lets the test player fight for a while, and reports PASS or FAIL with the reasons.
#
#   bash tools/test/smoke_test.sh              in a normal terminal, from anywhere; about 4 minutes
#   SCALE=10 FIGHT=180 bash tools/test/smoke_test.sh     resolution step and fight length in seconds
#
# Leave the PC alone while it runs: the game window opens and its controller input comes from this script.
# Result: claude_ctl/smoke/<date and time>/ with report.txt, run.log and screenshots of each step; the last line
# printed is PASS or FAIL. Needs a normal build (./install.sh or ./rebuild_game.sh) and the disc set up.
#
# Checks: the game ran the whole time (no crash, no hang that ended it, nothing new in crash.log); a fight came on
# screen and the test player fought in it; the frame rate during the fight; the game kept up (guest vsyncs).
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
SCALE="${SCALE:-4}"
FIGHT="${FIGHT:-120}"
GAME=tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner
ISO="iso/Def Jam - Vendetta (USA).iso"
die() { printf '\nERROR: %s\n' "$*" >&2; exit 2; }
[[ -x "$GAME" ]] || die "the game is not built ($GAME): run ./install.sh or ./rebuild_game.sh first"
[[ -f disc/SLUS_206.39 && -f "$ISO" ]] || die "the disc is not set up (disc/SLUS_206.39 and $ISO)"
[[ -f /run/.containerenv || -f /.dockerenv ]] && die "run this in a normal terminal, not inside a container"

STAMP="$(date +%Y-%m-%d_%H-%M-%S)"
OUT="claude_ctl/smoke/$STAMP"
CARD="$OUT/mc0"
mkdir -p "$CARD" claude_ctl/shots
# keep the last 5 test folders
ls -1d claude_ctl/smoke/*/ 2>/dev/null | head -n -5 | xargs -r rm -rf
REPORT="$OUT/report.txt"
say() { printf '%s\n' "$*" | tee -a "$REPORT"; }

# presses go through claude_ctl/pad.txt ("<seq> <button> <hold ms> <gap ms>"); the game only takes lines with a
# higher number than any it has seen, so carry on from the last one in the file
SEQ=$(awk 'END { print ($1 + 0) }' claude_ctl/pad.txt 2>/dev/null || echo 0)
press() { SEQ=$((SEQ + 1)); echo "$SEQ $1 60 60" >> claude_ctl/pad.txt; sleep "${2:-1}"; }
SHOTSEQ=$(awk 'END { print ($1 + 0) }' claude_ctl/shot.txt 2>/dev/null || echo 0)
shot() # shot <name>: one screenshot, copied to the test folder
{
  local before after f
  before=$(ls claude_ctl/shots | wc -l)
  SHOTSEQ=$((SHOTSEQ + 1)); echo "$SHOTSEQ 1" > claude_ctl/shot.txt
  for _ in $(seq 40); do after=$(ls claude_ctl/shots | wc -l); [[ $after -gt $before ]] && break; sleep 0.25; done
  sleep 0.5
  f=$(ls -t claude_ctl/shots | head -1)
  [[ -n "$f" ]] && mv "claude_ctl/shots/$f" "$OUT/$1.png"
}

echo 1 > claude_ctl/bot.txt   # the test player only acts while a fight is on screen
CRASH_BEFORE=$(wc -l < crash.log 2>/dev/null || echo 0)
RUN_SECS=$((75 + FIGHT))
say "Smoke test $STAMP: resolution step ${SCALE}x, fight ${FIGHT} s, test card $CARD"

env PS2X_RENDERER=gpu PS2X_PERF_LOG=1 PS2X_FIELD_DISPLAY=1 PS2X_CD_IMAGE="$ROOT/$ISO" PS2X_MC_ROOT="$CARD" \
    PS2X_TEST_BOT=1 PS2X_SKIP_INTRO=1 PS2X_FOCUS_PAUSE=0 PS2X_GPU_SCALE="$SCALE" PS2X_ASPECT=16:9 PS2X_WIDESCREEN=1 \
    PS2X_SHOTS=3600:1 PS2X_SHOT_W=1280 \
    timeout --signal=TERM --kill-after=10 "$RUN_SECS" "$GAME" disc/SLUS_206.39 > "$OUT/run.log" 2>&1 &
PID=$!

# the way to a Battle fight on a fresh card: title, main menu, Battle, Singles, player 1 without a user ID
# ("No user record", Continue), the first fighters and the first stage (a screenshot of each step, for when it
# goes another way)
sleep 30;               shot 01_title
press start 4;          shot 02_main_menu
press right 1; press cross 4; shot 03_choose_match
press cross 4;          shot 04_user_setup
press start 3;          shot 05_user_id
press down 1; press cross 4; shot 06_no_user_record
press cross 3;          shot 07_fighters
press cross 3; press cross 4; shot 08_stage
press cross 25;         shot 09_fight
for i in $(seq 1 $((FIGHT / 30))); do sleep 30; shot "$(printf '10_fight_%02d' "$i")"; done

wait "$PID"; EXIT=$?
echo 0 > claude_ctl/bot.txt
LOG="$OUT/run.log"
CRASH_AFTER=$(wc -l < crash.log 2>/dev/null || echo 0)

FAIL=0
check() { if [[ "$1" == ok ]]; then say "  ok    $2"; else say "  FAIL  $2"; FAIL=1; fi; }
say ""
[[ $EXIT -eq 124 ]] && check ok "ran the whole ${RUN_SECS} s" || check bad "the game ended early (exit code $EXIT; see run.log)"
[[ $CRASH_AFTER -eq $CRASH_BEFORE ]] && check ok "nothing new in crash.log" || check bad "crash.log has a new report"
FIGHTS=$(grep -ac '^\[testbot\] fight on screen' "$LOG")
[[ $FIGHTS -ge 1 ]] && check ok "a fight came on screen ($FIGHTS)" || check bad "no fight came on screen (see the screenshots for where it stopped)"
[[ $(grep -ac '^\[testbot\] playing' "$LOG") -ge 1 ]] && check ok "the test player was on" || check bad "the test player did not start"
# frame rate and the game's own pace, from the fight on (the perf log prints every 5 seconds)
FROM=$(grep -an '^\[testbot\] fight on screen' "$LOG" | head -1 | cut -d: -f1)
if [[ -n "$FROM" ]]; then
  read -r N MIN AVG LOW < <(tail -n +"$FROM" "$LOG" | grep -ao 'host_fps=[0-9.]*' | cut -d= -f2 |
    awk '{n++; s+=$1; if (min=="" || $1<min) min=$1; if ($1<55) low++} END {printf "%d %s %.1f %d\n", n, (min==""?0:min), (n?s/n:0), low}')
  read -r GN GMIN < <(tail -n +"$FROM" "$LOG" | grep -ao 'guest_vps=[0-9.]*' | cut -d= -f2 |
    awk '{n++; if (min=="" || $1<min) min=$1} END {printf "%d %s\n", n, (min==""?0:min)}')
  say "        frame rate in the fight: average $AVG, lowest $MIN, $LOW of $N readings below 55"
  [[ $N -ge 3 && $(awk -v a="$AVG" 'BEGIN{print (a>=55)}') -eq 1 ]] && check ok "frame rate held (average 55 or more)" \
    || check bad "frame rate low in the fight (average $AVG)"
  [[ $GN -ge 3 && $(awk -v g="$GMIN" 'BEGIN{print (g>=50)}') -eq 1 ]] && check ok "the game kept its pace (lowest $GMIN vsyncs a second)" \
    || check bad "the game itself slowed down (lowest $GMIN vsyncs a second)"
fi
UNDER=$(grep -ao 'audio_underruns=+[0-9]*' "$LOG" | cut -d+ -f2 | awk '{s+=$1} END {print s+0}')
say "        sound: $UNDER short gaps (audio underruns) in the whole run"
say ""
[[ $FAIL -eq 0 ]] && say "PASS  ($OUT)" || say "FAIL  ($OUT: report.txt, run.log and the step screenshots)"
exit $FAIL
