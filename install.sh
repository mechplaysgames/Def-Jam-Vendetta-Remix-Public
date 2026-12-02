#!/usr/bin/env bash
# Def Jam Vendetta for Linux: one-step install.
#
#   ./install.sh "/path/to/Def Jam - Vendetta (USA).iso"       (a .chd works too)
#
# You need your own dump of the USA disc (SLUS-20639). Nothing is installed outside this folder except a menu
# shortcut. What it does:
#   1. links your disc dump into this folder and extracts it;
#   2. downloads the ready-made game program from the release page if this system can run it,
#      otherwise builds the game from source (on Bazzite / Fedora Atomic inside a distrobox it sets up);
#   3. adds "Def Jam Vendetta" to your applications menu.
# Run it again at any time: finished steps are skipped. BUILD=1 ./install.sh ... forces a build from source.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"; cd "$ROOT"
REPO="mechplaysgames/Def-Jam-Vendetta-Remix-Public"
PKG="defjam-vendetta-linux-x86_64.tar.gz"
GAME="tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner"
CHD="$ROOT/Def Jam - Vendetta (USA).chd"
ISO="$ROOT/iso/Def Jam - Vendetta (USA).iso"
BOX=ps2dev
PKGS="cmake ninja-build gcc-c++ git python3 libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libXext-devel mesa-libGL-devel libxkbcommon-devel wayland-devel alsa-lib-devel pulseaudio-libs-devel ffmpeg-free-devel pkgconf-pkg-config"

say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nSTOPPED: %s\n' "$*"; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }
atomic() { [[ -e /run/ostree-booted ]]; }   # Bazzite, Silverblue, Kinoite...: no compilers on the host

# ---------- 1. the disc ----------
DISC_ARG="${1:-}"
if [[ ! -f "$ISO" && ! -e "$ISO" && ! -f "$CHD" && ! -e "$CHD" ]]; then
  [[ -n "$DISC_ARG" ]] || die "give the path to your disc dump:  ./install.sh \"/path/to/Def Jam - Vendetta (USA).iso\""
  [[ -f "$DISC_ARG" ]] || die "file not found: $DISC_ARG"
  SRC="$(readlink -f "$DISC_ARG")"
  case "${SRC,,}" in
    *.iso) mkdir -p "$ROOT/iso"; ln -s "$SRC" "$ISO" ;;
    *.chd) ln -s "$SRC" "$CHD" ;;
    *) die "the disc dump must be an .iso or .chd file" ;;
  esac
  say "Using your disc dump: $SRC"
fi

in_box() { distrobox enter "$BOX" -- bash -c "cd \"$ROOT\" && $*"; }
make_box() {
  have distrobox || die "distrobox is needed on this system to build. Install it, then run this again."
  if ! distrobox list 2>/dev/null | grep -qw "$BOX"; then
    say "Creating the build box \"$BOX\" (a container; your system itself is not changed)"
    distrobox create --yes --name "$BOX" --image registry.fedoraproject.org/fedora-toolbox:latest || die "could not create the distrobox"
  fi
  say "Installing the build tools inside \"$BOX\""
  in_box "rpm -q cmake gcc-c++ ffmpeg-free-devel >/dev/null 2>&1 || sudo dnf install -y $PKGS" || die "installing the build tools failed"
}

if [[ ! -f disc/SYSTEM.CNF ]]; then
  say "Extracting your disc (a few minutes)"
  if [[ -e "$CHD" && ! -e "$ISO" ]] && ! have gcc; then
    # a .chd needs a small helper compiled first
    if atomic; then make_box; in_box "bash setup_recomp.sh disc" || die "extracting the disc failed"
    else die "a .chd needs gcc to unpack. Install gcc (or convert the dump to .iso) and run this again."; fi
  else
    have python3 || die "python3 is needed. Install it and run this again."
    bash setup_recomp.sh disc || die "extracting the disc failed (is this the USA disc, SLUS-20639?)"
  fi
fi
[[ -f disc/SLUS_206.39 ]] || die "this is not the USA disc (SLUS-20639): disc/SLUS_206.39 is missing"

# ---------- 2. the game program ----------
runs_here() { [[ -x "$GAME" && -x DefJamLauncher ]] && ! ldd "$GAME" DefJamLauncher 2>&1 | grep -q "not found"; }
if ! runs_here && [[ "${BUILD:-0}" != 1 ]]; then
  say "Looking for the ready-made program on the release page"
  URL="$(curl -fsSL "https://api.github.com/repos/$REPO/releases" 2>/dev/null | grep -o "https://[^\"]*/$PKG" | sed -n 1p)"
  if [[ -n "$URL" ]] && curl -fL --progress-bar -o "$PKG.part" "$URL"; then
    mv -f "$PKG.part" "$PKG"; tar -xzf "$PKG" && rm -f "$PKG"
    if runs_here; then echo "ready-made program installed"
    else
      echo "The ready-made program needs newer system libraries than this system has:"
      ldd "$GAME" DefJamLauncher 2>&1 | grep "not found" | sort -u | sed 's/^/   /'
      echo "Building from source instead."
      rm -f "$GAME" DefJamLauncher
    fi
  else
    rm -f "$PKG.part"; echo "No ready-made program available. Building from source instead."
  fi
fi
if ! runs_here; then
  say "Building the game from source (a long compile: 10 to 30 minutes)"
  if atomic; then
    make_box
    in_box "bash setup_recomp.sh" || die "the build failed. See build_recomp.log, project/recomp.log or build_game.log."
  else
    for t in git cmake g++ python3; do have "$t" || die "build tools are missing. Install the packages listed under Setup in docs/DEVELOPMENT.md, then run this again."; done
    bash setup_recomp.sh || die "the build failed. See build_recomp.log, project/recomp.log or build_game.log."
  fi
  [[ -x "$GAME" && -x DefJamLauncher ]] || die "the build finished without producing the game program"
  echo
  echo "Built from source. Fights will be slow until the one-time step in TESTING.md, \"Full speed\"."
fi

# ---------- 3. menu shortcut ----------
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$APPS"
cat > "$APPS/defjam-vendetta-recomp.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Def Jam Vendetta
Comment=PS2 game recompiled for Linux
Exec="$ROOT/DefJamLauncher"
Path=$ROOT
Terminal=false
Categories=Game;
EOF
have update-desktop-database && update-desktop-database "$APPS" >/dev/null 2>&1

say "Installed. Start \"Def Jam Vendetta\" from your applications menu, or run ./DefJamLauncher here."
echo "Controls and settings: GUIDE.md.   Sharper movies and textures (optional): tools/make_extras.sh"
