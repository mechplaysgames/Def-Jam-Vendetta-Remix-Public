# Testing guide

This is an early test build of Def Jam Vendetta (PS2, USA, SLUS-20639) recompiled to run natively on Linux.
Thank you for trying it. This page covers what you need, how to build it, what to look at and how to report.

**No game data is included.** You need your own copy of the game disc. Nothing here works without it.

## What you need

- Your own dump of the USA disc, **SLUS-20639**, as a `.chd` or `.iso`.
  ISO SHA-1: `410e9e2dd1c31a8a952d94dd9b26c6d44e00f7eb` (2,216,034,304 bytes). Other regions will not work.
- 64-bit Linux and an NVIDIA GTX 950 or newer. Developed on Bazzite with an NVIDIA card; other distributions are
  little tested. AMD cards and Intel are untested (see
  [Graphics cards](README.md#graphics-cards)); reports from both are especially welcome.
- About 10 GB of free disk space. Building from source also needs the tools listed in
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#setup).

## Install

**Without a terminal** (most Linux systems from 2022 on: Ubuntu 22.04, Debian 12, Fedora 36, Bazzite, SteamOS 3.5, or newer): download `defjam-vendetta-linux-x86_64.tar.gz` from the
release page, unpack it, and open `DefJamLauncher` in the `DefJamVendetta` folder. The launcher searches your
computer for the disc file (it recognises the USA ISO by its exact size) and offers it; you can also drag the
file onto the window or pick it with Enter. It then extracts the disc and the first row becomes PLAY. If
anything stops, the reason is in `install.log` in that folder.

**With a terminal** (any recent Linux):

```bash
git clone https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public.git
cd Def-Jam-Vendetta-Remix-Public
./install.sh "/path/to/Def Jam - Vendetta (USA).iso"
```

Give it the path to your own disc dump (`.iso` or `.chd`). It then:

1. extracts your disc into the folder;
2. downloads the ready-made game program from the release page, if your system can run it. That program is
   a portable build: it needs only glibc 2.35 or newer and a graphics driver, with everything else built in.
   It has only been run on Bazzite so far, so reports from other systems are welcome. On anything older,
   or with `BUILD=1 ./install.sh ...`, it builds the game from source instead: a long compile, done inside a
   distrobox it sets up on Bazzite / Fedora Atomic, and needing the packages listed in docs/DEVELOPMENT.md elsewhere;
3. adds "Def Jam Vendetta" to your applications menu.

Start the game from the menu or with `./DefJamLauncher`. It is safe to run the installer again; finished steps
are skipped. [GUIDE.md](GUIDE.md) explains the launcher, the controls and the in-game settings panel (F1).

You still need your own disc. The ready-made program contains no art, sound or video.

## AMD cards on Linux

AMD's normal Linux driver lacks a feature the fast renderer needs, but AMD's Vulkan driver has it. From v0.2.9 on, the
game notices this at the start, checks that zink (part of Mesa, the usual Linux graphics drivers) draws correctly
through the Vulkan driver, and then uses it. **Nobody has tried this on a real AMD card yet**, so please tell us how it
goes, the Steam Deck included.

It should work with a Radeon RX Vega, RX 5000 or newer, or a Ryzen with Vega or newer graphics (an RX 400 or 500 lacks
the feature), and Mesa 23.2 or newer. Set **Resolution** (Picture page) to 720p first, play a fight, and raise it if the fight holds 60.

Please send us your card, the frame rate in a fight, whether anything looked wrong, and the lines starting with `[gpu]`
from `run.log`. They say whether zink was used, or why not.

If the picture is wrong, choose **Software** under Picture, Renderer in the launcher, or start it with
`PS2X_ZINK=0 ./DefJamLauncher` (in Steam's launch options: `PS2X_ZINK=0 %command%`) to keep the normal driver.

## Full speed: translate the graphics programs once

This only applies if the game was built from source; the ready-made program already has it.

The game runs small programs on the PS2's vector unit. Out of the box these are interpreted, which works but is
slow. They can be translated to native code, but only from your own copy of the game, so it is a one-time step:

```bash
PS2X_VU1_DUMP=1 ./run_game.sh     # play a fight on each stage you can pick, visit the menus, then quit
./rebuild_game.sh                 # inside the distrobox on Bazzite; picks up vu1_dump/ and rebuilds
```

Before this step, expect slowdown in fights. After it, fights should hold 60.

## Optional extras: sharper movies and textures

The game plays fine without these. They are made on your own PC from your own disc, because the game's art and
video cannot be shared. One command does it:

```bash
tools/make_extras.sh
```

Run it from your normal desktop session, since it uses the graphics card. It downloads two free upscaling tools
(Real-ESRGAN and RIFE, about 550 MB), then:

- **Movies:** re-makes all 93 movies at four times the detail and makes 60 fps versions. No playing needed.
  This is the long part: several hours even on a fast card, and about 12 GB of disk. Leave it overnight.
- **Hi-res text and textures:** upscales whatever the game has drawn while Capture was on. Before running the
  command, open the launcher's Extras page, set Capture to "Next run only", then visit the menus and play a fight
  with each fighter you want sharper. Without a capture this part is skipped.
- **Xbox and Switch button prompts:** made from the captured menu images.

It is safe to stop with Ctrl+C and run again; finished work is kept. `tools/make_extras.sh movies` or
`tools/make_extras.sh textures` runs one part. Afterwards the launcher's Picture page shows what was found, with
a switch for each.

## What to test

- Does it build, and does it start? If not, that is the most useful report of all.
- Menus, Battle mode fights on each stage, Survival, the tutorial movies.
- Two to four players with real controllers (new): joining, vibration on the right controller, unplugging one, and one
  controller with the keyboard as player 2.
- Story mode with each of the four story fighters. (It has been played to the end once. Saves are in `disc/mc0/`.)
- Controllers other than PlayStation-style and 8BitDo pads.
- Resolution steps, widescreen and 4:3, fullscreen and windowed.
- Sound: music, effects, crowd, movie audio.

### Quick automatic check

`bash tools/test/smoke_test.sh` (in a normal terminal, about 4 minutes) starts the game on a fresh test memory
card, never your saves, goes to a Battle fight by itself, lets a test player fight for two minutes and prints
PASS or FAIL: whether the game ran without crashing, a fight came on screen, and the frame rate held. The report,
the log and a screenshot of each step are in `claude_ctl/smoke/<date and time>/`. Leave the PC alone while it
runs. `SCALE=10` tests another resolution step and `FIGHT=180` a longer fight.

## Windows

The Windows build is a separate download, `defjam-vendetta-windows-x86_64.zip`. Its own instructions are in
`README-WINDOWS.txt` inside the zip. The main question for Windows testers: does a fight hold full speed? Under
Proton on Linux fights ran at about 50 frames per second with crackling sound, and we do not yet know whether a
real Windows PC does the same. Please report your Windows version and graphics card, with `run.log`.

## Known issues

- See the known issues in the README.

## Reporting

Open an issue on this repository and include:

- your distribution (or Windows version), graphics card and driver version;
- what you did and what happened, with a screenshot if it is a picture problem;
- `run.log` from the game folder (it is replaced on every start, so copy it right away);
- `crash.log` if there is one;
- `slowdowns.log` if a fight ran slowly (the game writes it by itself);
- for build problems, `build_recomp.log`, `project/recomp.log` or `build_game.log`, whichever the script named.

Please do not attach or link game files, disc images, or the built game program.
