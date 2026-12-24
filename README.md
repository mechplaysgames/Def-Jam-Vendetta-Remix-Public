# Def Jam Vendetta Remix

**Def Jam Vendetta** (PlayStation 2, USA, SLUS-20639) recompiled to run natively on Linux and Windows, with
no emulator. Built with [PS2Recomp](https://github.com/ran-j/PS2Recomp).

[![Latest release](https://img.shields.io/github/v/release/mechplaysgames/Def-Jam-Vendetta-Remix-Public?include_prereleases&label=latest%20release)](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases)
[![License: GPL v3](https://img.shields.io/badge/license-GPL%20v3-blue)](LICENSE)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows%20(experimental)-informational)

> **You need your own copy of the game disc.** None of the game's files are included here, and none ever will be.

| | | |
|---|---|---|
| ![A fight at 4K in widescreen](docs/screenshots/fight.jpg) | ![Close-up during a fight](docs/screenshots/closeup.jpg) | ![The in-game settings panel](docs/screenshots/settings.jpg) |

## Testers wanted

Two to four player matches are new in v0.2.7-test, and so far they have only been tried with simulated controllers.
If you have two or more real controllers, please play a match and tell us:

- Did every player join with a press of Start, and did each controller move the right fighter?
- Did vibration go to the right controller?
- What happened when you unplugged a controller and plugged it back in?
- Your system (Linux or Windows), your graphics card and which controllers you used.

Only have one controller? The keyboard can be player 2 (launcher: Controls > Keyboard plays). Reports from real
Windows PCs, AMD or Intel graphics cards and the Steam Deck help just as much, also when everything works.

**[Tell us how it went](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues/new/choose)**, and see
[TESTING.md](TESTING.md) for more to try.

## Quick start (Linux)

1. Download `defjam-vendetta-linux-x86_64.tar.gz` from the
   [latest release](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases) and unpack it anywhere.
2. Open `DefJamLauncher` in the unpacked `DefJamVendetta` folder.
3. Point it at your disc: press Enter to use the one it finds, or drag your `.iso` / `.chd` onto the window.
   It extracts the disc (a few minutes), then the top row turns into **PLAY**.

Windows, terminal installs and older systems are covered under [Install](#install).

## Features

**Looks and runs**
- Native 60 fps, drawn at up to 4K and beyond, in 16:9 widescreen, 21:9 and 32:9 ultrawide, or the original 4:3
- Optional extras made on your own PC from your own disc: movies re-made at four times the detail and at 60 fps,
  and sharper text and textures
- Steam Deck aware: handheld settings are picked automatically the first time

**Play your way**
- A launcher set at the ringside, with a lamp over the ring for each achievement you have and your own cover art as the
  fight poster, and an in-game settings panel (F1, or press both sticks in)
- One to four players, keyboard and controllers, button mapping, Xbox / Switch button prompts, and four vibration strengths
- Separate music and sound-effect volume, skip intro movies, pause when the window loses focus, and no mouse
  pointer over the game in full screen

**Extras**
- **Achievements:** 24 to earn, from beating each Story opponent to landing a Blazin' move with every story
  fighter, with gold pop-ups (can be turned off) and an achievements page in the game and in the launcher
- **Cheats:** unlock everything, infinite health for either fighter, full momentum, the game's hidden Story
  scene select, and training numbers on screen
- **Stats** in the launcher: wins and losses, streaks, pins, knockouts and submissions, and wins with each fighter
- F12 screenshots, an FPS counter, and a recording mode that keeps everything extra off the screen

**Peace of mind**
- Your memory card and your settings are backed up at every start (the last 5 copies are kept), and the
  launcher can put any of them back in two presses
- Open the game folder, your screenshots or your saves straight from the launcher
- The launcher tells you when a new version is out (nothing is downloaded by itself)
- REPORT A PROBLEM in the launcher bundles the logs for a bug report, with no game files

## Status

**Early test build.** Battle mode plays at full speed and saving works on the machine it was developed on
(Bazzite, NVIDIA). Story mode has been played to the end once, more than one player is new, and Windows has only been run under Proton.
New test builds come out **once a week**; see the [changelog](CHANGELOG.md) for what each one changed.

## Install

### What you need

| | |
|---|---|
| System | 64-bit Linux (glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36, Bazzite, SteamOS 3.5 or newer), or Windows 10/11 (experimental) |
| Graphics | NVIDIA GeForce GTX 950 or newer. AMD and Intel: see [Graphics cards](#graphics-cards) |
| Space | Windows: about 3 GB, or 5 GB if your disc file is a `.chd` or on another drive. Linux: about 10 GB |
| Game | Your own Def Jam Vendetta (USA) disc, dumped as `.iso` or `.chd` |

### Recommended PC for Windows

| | Minimum | For 1080p or 1440p | For 4K |
|---|---|---|---|
| Graphics | NVIDIA GTX 950 | NVIDIA RTX 2060 | NVIDIA RTX 3080 |
| Processor | Not known yet | Ryzen 5 5600 or Core i5-12400 | The same or faster |
| Memory | Not known yet | 16 GB | 16 GB |
| **Resolution** in the launcher | 720p | 1080p or 2K | 4K + smoother edges |

**These are estimates.** The game has only been measured on one PC (RTX 4090, Ryzen 9 7900X, on Linux), and nobody has
reported from a real Windows PC yet. If yours is slower or faster than this suggests, please
[tell us](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues/new/choose).

The launcher starts at "4K + smoother edges". On a card below the 4K column, set **Resolution** to 2K or 1080p before you
play. The step called just "4K" is not lighter than "4K + smoother edges".

### Graphics cards

The fast renderer needs OpenGL 4.5 and a feature called fragment shader interlock. Without it the game still starts,
but the processor draws the picture, which was far too slow to play in our tests.

| Card | What to expect |
|---|---|
| NVIDIA GTX 950 or newer | Has the feature. Tested on an RTX 4090 only. The laptop GTX 950M and 960M are an older design without it |
| AMD on Linux | **New in v0.2.9 and not tried on a real card yet:** the game switches to zink (OpenGL on Vulkan) by itself, which should give an RX Vega, RX 5000 or newer, a Ryzen with Vega or newer graphics, and the Steam Deck the fast renderer. Please [tell us how it goes](TESTING.md#amd-cards-on-linux). An RX 400 or 500 is probably too slow |
| AMD on Windows | **Probably too slow to play.** We found no sign that AMD's Windows driver offers the feature to OpenGL games |
| Intel | Recent Intel graphics have the feature, but the game is untested there, and built-in graphics may be too slow |

To check yours, start the game once and open `run.log` in the game folder. The line "fragment shader interlock is
required; using the CPU renderer" means your card can't use the fast renderer.

### Linux, the easy way

See [Quick start](#quick-start-linux) above.

### Linux, from a terminal

```bash
git clone https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public.git
cd Def-Jam-Vendetta-Remix-Public
./install.sh "/path/to/Def Jam - Vendetta (USA).iso"
```

The installer extracts your disc, downloads the ready-made game program if your system can run it, and adds
**Def Jam Vendetta** to your applications menu. On older systems it builds the game from source instead, which
takes 10 to 30 minutes and may first ask you to install build tools.

### Windows (experimental)

Download `defjam-vendetta-windows-x86_64.zip` from the
[release page](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases), unzip it, open
`DefJamLauncher.exe` and give it your `.iso` or `.chd`. Details are in
[tools/windows/README-WINDOWS.txt](tools/windows/README-WINDOWS.txt), which is also inside the zip.
Reports from real Windows PCs are very welcome.

### Optional extras

For the sharper movies and textures, run `tools/make_extras.sh` after installing (Linux only for now). It takes
several hours of graphics-card time, so it is best left overnight. Each extra can be turned off in the launcher.

## Guides

| Guide | For |
|---|---|
| [GUIDE.md](GUIDE.md) | Playing: the launcher, controls, settings, cheats, achievements and the extras |
| [TESTING.md](TESTING.md) | Testing: what to try, known issues, and how to report a problem |
| [CHANGELOG.md](CHANGELOG.md) | What changed in each release |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | Developing: how the recompilation works and what every fix does |

## Known issues

- **Windows:** only run under Proton so far. A fight holds 60 fps at "4K + smoother edges", but the sound falls
  behind during fights and probably crackles.
- **Hardware:** only tested on an NVIDIA card. AMD cards on Linux, the Steam Deck included, get
  the fast renderer in a new way that nobody has tried on a real card yet, AMD on Windows is probably too slow, and Intel
  is untested. See [Graphics cards](#graphics-cards).
- **Two to four players** is new and less tested than playing alone.

## Reporting a problem

Use **REPORT A PROBLEM** in the launcher, or
[open an issue](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues) and attach `run.log`
from the game folder. Please do not attach or link game files.

## License and credits

The source in this repository is licensed under the GNU GPL, version 3 ([LICENSE](LICENSE)), the license of
PS2Recomp, which this project modifies. Thanks to the PS2Recomp authors, and to the Real-ESRGAN and RIFE projects
that the optional extras use. The launcher's fonts (Sedgwick Ave Display, Barlow Condensed and Fira Sans) are under the SIL Open Font License.

Def Jam Vendetta is © Electronic Arts / AKI Corporation. This project is not affiliated with or endorsed by them.
