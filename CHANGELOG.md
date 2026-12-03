# Changelog

Changes that matter to someone playing or testing. Newest first. Developer detail is in
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Unreleased

- Fixed: the game could freeze in the middle of a fight, most often on The Warehouse (a fault in how the
  recompiled code resumed a function that calls itself)
- Fixed: fighter close-ups on The Warehouse stage (intros and the victory shot) were over-lit, with white, flat
  skin. Comparisons with overflowed numbers now work the way the PS2 does them
- Checked: Story mode saves its progress

## v0.2.0-test, 2026-12-02

- First Windows test build: a zip with the launcher and the game. The launcher finds or takes your `.iso` and
  sets up the disc itself. Only run under Proton so far
- The game now pauses while the in-game settings panel is open

## v0.1.1-test, 2026-12-02

- The ready-made program is now a portable build: it needs only glibc 2.35 or newer (Ubuntu 22.04, Debian 12,
  Fedora 36, SteamOS 3.5 and newer) where the earlier one needed a system as new as Fedora 43. Only run on
  Bazzite so far
- Guide: saves are in `disc/mc0/` (the guide named the wrong folder), with a short section on saving and backing up
- Checked: saving and loading a user in Battle mode works
- Added this changelog, a bug report form, and screenshots on the front page

## v0.1.0-test, updated 2026-12-02

- The launcher sets up the disc itself: it searches the computer for the disc file, or takes one dragged onto
  the window or picked from a file chooser
- Disc setup no longer stops on systems with a different FLAC library, and a half-written disc file is no longer
  mistaken for a finished one
- Fullscreen now covers the whole screen including the taskbar
- A double click switches fullscreen on and off (F11 still works)

## v0.1.0-test, 2026-12-02

First public test version.

- Native GPU renderer, 60 fps, resolution steps from the PS2 original up to beyond 4K
- 16:9 widescreen with a corrected HUD and menus, or the original 4:3
- Launcher, and an in-game settings panel (F1, or both sticks pressed in)
- Optional extras made on your own PC from your own disc with `tools/make_extras.sh`: re-made movies, 60 fps
  movies, hi-res text and textures
- Xbox and Switch button prompts
- Sound-effect filter switch, unlock-all switch, crash reports (`crash.log`)
- One-command install (`install.sh`) with a ready-made program for Bazzite and Fedora 43 or newer
