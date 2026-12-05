# Def Jam Vendetta for Linux

**Def Jam Vendetta** (PlayStation 2, USA, SLUS-20639) recompiled to run natively on Linux, with no emulator.
Built with [PS2Recomp](https://github.com/ran-j/PS2Recomp).

> **You need your own copy of the game disc.** None of the game's files are included here.

**Status: early test build.** Battle mode plays at full speed on the machine it was developed on, and saving
and loading a user works there. Story mode and two players are barely tested. Reports are welcome; see
[TESTING.md](TESTING.md).

## What you get

| | | |
|---|---|---|
| ![A fight at 4K in widescreen](docs/screenshots/fight.jpg) | ![Close-up during a fight](docs/screenshots/closeup.jpg) | ![The in-game settings panel](docs/screenshots/settings.jpg) |


- Runs natively at 60 fps, drawn at up to 4K and beyond, in 16:9 widescreen or the original 4:3
- A launcher, and an in-game settings panel (F1, or both sticks pressed in on a controller)
- Keyboard and controller support with button mapping, and optional Xbox and Switch button prompts
- Optional extras made on your own PC from your own disc: movies re-made at four times the detail and at
  60 fps, and sharper text and textures
- Cheats (unlock everything, infinite health, full momentum, the hidden story scene select), a launcher that tells
  you when a new version is out, and crash reports to send when something goes wrong

## Install

You need 64-bit Linux, a graphics card with OpenGL 4.5, about 10 GB of free space, and your disc dumped as an
`.iso` or `.chd` file.

**The easy way** (most Linux systems from 2022 on: Ubuntu 22.04, Debian 12, Fedora 36, Bazzite, SteamOS 3.5, or newer):

1. Download `defjam-vendetta-linux-x86_64.tar.gz` from the
   [release page](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases) and unpack it anywhere.
2. Open `DefJamLauncher` in the unpacked `DefJamVendetta` folder.
3. The launcher looks for your disc file on the computer. Press Enter to use the one it found, or drag your
   `.iso` / `.chd` onto the window, or press Enter to pick it. It extracts the disc (a few minutes) and
   the first row turns into **PLAY**.

**Windows (experimental, first test build):** download `defjam-vendetta-windows-x86_64.zip` from the
release page, unzip it, open `DefJamLauncher.exe` and give it your `.iso`. Details and what to look for are in
[tools/windows/README-WINDOWS.txt](tools/windows/README-WINDOWS.txt), which is also inside the zip. It has only
been run under Proton so far, where the sound falls behind in fights; reports from real Windows PCs are very welcome.

**From a terminal (any recent Linux):**

```bash
git clone https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public.git
cd Def-Jam-Vendetta-Remix-Public
./install.sh "/path/to/Def Jam - Vendetta (USA).iso"
```

The installer extracts your disc, downloads the ready-made game program if your system can run it, and adds
**Def Jam Vendetta** to your applications menu. On older systems it builds the game from source
instead, which takes 10 to 30 minutes and may first ask you to install build tools.

## Using it

| Guide | For |
|---|---|
| [GUIDE.md](GUIDE.md) | Playing: the launcher, controls, settings, the extras and how to turn each off |
| [TESTING.md](TESTING.md) | Testing: what to try, known issues, and how to report a problem |
| [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) | Developing: how the recompilation works and what every fix does |

For the optional sharper movies and textures, run `tools/make_extras.sh` after installing. It takes several hours
of graphics-card time, so it is best left overnight.

## Known issues

- On the top resolution step ("4K + smoothest") Grimeyville drops well below 60 frames per second at times, even
  on an RTX 4090. The step below holds full speed there.
- Windows: only run under Proton so far, not yet on a real Windows PC. There a fight now holds 60 frames per second
  at "4K + smoother edges", but the sound falls behind during fights and probably crackles.
  The optional extras are Linux-only for now.
- Only tested on Bazzite with an NVIDIA card. The ready-made program is built to run on other distributions
  (glibc 2.35 or newer), but that and AMD or Intel cards are untested.
- Story mode (including saving its progress) and two players are barely tested.

Found something? [Open an issue](https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues) and attach
`run.log`. Please do not attach or link game files.

## License and credits

The source in this repository is licensed under the GNU GPL, version 3 ([LICENSE](LICENSE)), the license of
PS2Recomp, which this project modifies. Thanks to the PS2Recomp authors, and to the Real-ESRGAN and RIFE projects
that the optional extras use.

Def Jam Vendetta is © Electronic Arts / AKI Corporation. This project is not affiliated with or endorsed by them.
