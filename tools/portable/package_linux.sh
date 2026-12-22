#!/usr/bin/env bash
# Make the Linux release file from a portable build (tools/portable/build_portable.sh).
#
#   bash tools/portable/package_linux.sh       make release/defjam-vendetta-linux-x86_64.tar.gz
#
# It holds the files committed in this repository (HEAD) plus the two built programs, in a DefJamVendetta folder.
# Only committed files go in, so nothing made from the disc can. It stops if tracked files have uncommitted
# changes, or if the launcher was built with another version number than tools/launcher/launcher.cpp has.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
SRC="${DJV_PORTABLE_OUT:-$ROOT/release/portable}"
OUT="$ROOT/release/defjam-vendetta-linux-x86_64.tar.gz"
NAME=DefJamVendetta
GAME=tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }
[[ -x "$SRC/ps2EntryRunner" && -x "$SRC/DefJamLauncher" ]] || die "build the portable version first (tools/portable/build_portable.sh)"
[[ -z "$(git status --porcelain --untracked-files=no)" ]] || die "there are uncommitted changes; commit them first"
VERSION="$(sed -n 's/^#define DJV_VERSION "\([^"]*\)".*/\1/p' tools/launcher/launcher.cpp)"
[[ -n "$VERSION" ]] || die "no DJV_VERSION in tools/launcher/launcher.cpp"
[[ "$(grep -acF "$VERSION" "$SRC/DefJamLauncher")" -gt 0 ]] || die "the launcher was not built as $VERSION; run build_portable.sh again"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
git archive --prefix="$NAME/" HEAD | tar -x -C "$STAGE"
rm -f "$STAGE/$NAME/claude_runner.sh"   # a development helper, not in the public repository
install -D -m 755 "$SRC/DefJamLauncher" "$STAGE/$NAME/DefJamLauncher"
install -D -m 755 "$SRC/ps2EntryRunner" "$STAGE/$NAME/$GAME"
mkdir -p "$(dirname "$OUT")"
# the DefJamVendetta/ folder has to come first: install.sh looks at the first name in the file
tar -c --sort=name --owner=root:0 --group=root:0 -C "$STAGE" "$NAME" | gzip -9 > "$OUT"
echo "$VERSION: $(stat -c %s "$OUT") bytes  $OUT"
sha256sum "$OUT" | cut -d' ' -f1 | sed 's/^/sha256 /'
