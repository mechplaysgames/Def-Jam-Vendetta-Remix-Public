# Changelog

Changes that matter to someone playing or testing. Newest first. Developer detail is in
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## v0.2.10-test, 2026-12-24

- New: the launcher has a new look: an underground ring before the doors open. Every setting is still there, now on five
  pages (Picture, Sound, Controls, Game, Extras), with your achievements and stats under Record
- New: each achievement you have lights one of the 24 lamps over the ring, and all of them come on when you press Play
- New: your own cover picture hangs in the arena as the fight poster, or fills the window as before (Extras, Backdrop)
- New: the launcher works with a controller's left stick, volumes can be dragged with the mouse, and its text is sharp at
  every window size
- Fixed: a cover picture saved as `cover.jpg` was never shown, only `cover.png`
- Faster: the work the PS2's vertex processor did now takes about a quarter of the time (measured in a fight at the Junkyard,
  the busiest stage tested), so fights leave the processor more room. Nothing should look different

## v0.2.9-test, 2026-12-23

- New: on Linux, AMD cards that can't run the main renderer with their normal driver now switch to one that can (zink,
  OpenGL on Vulkan), after a quick test at the start. Not tried on a real AMD card yet: see "AMD cards on Linux" in
  [TESTING.md](TESTING.md). Nothing changes for NVIDIA cards
- Changed: the readme for Windows no longer says that any AMD card works, and has recommended PC specs
- New: 21:9 and 32:9 ultrawide, under ASPECT in the launcher and the settings panel. The view of the arena gets wider,
  and menus, health bars and movies keep their shape. On 32:9 the health bars stay nearer the middle, where you can
  read them during a fight
- Fixed: in widescreen, pausing moved the health bars toward the middle, and with three or four fighters they stayed
  there after the pause
- Fixed: in widescreen, the health bars and submission meters of players 3 and 4 weren't at the edges of the screen
- New: when a fight drops frames, the game writes a short note about it into `slowdowns.log`: the stage, the time, and
  what it was waiting for (the graphics card, the processor, or the window). Nothing to switch on, nothing shows on
  screen, and REPORT A PROBLEM includes the file
- Fixed: light beams over the ring were turned away from the camera, so they looked thin and lopsided
- Fixed: the game's math now rounds the way a PS2 does. The same difference left players stuck in corners in another
  game ported with the same tools
- Fixed: starting Story over with the same fighter (as a new user), without finishing the first run, kept that run's
  girlfriend history. It could block Ride or Die in the new run, or give New Girl for a girl you already had

## v0.2.8-test, 2026-12-22

- Fixed: switching on a controller during play could crash the game or the launcher, mostly with several controllers or
  with Steam's virtual ones beside them
- Fixed: on computers whose graphics card can't use the main renderer, some Story cutscenes had a strip of colored
  garbage along the bottom, and all of them were squeezed a little
- Fixed: Story team fights were scored against your partner, so winning one didn't count in your stats or unlock
  achievements such as Method Broken and Red Alert
- Fixed: wins by pin were saved as knockouts, and wins by submission as pins. The stats now use the game's own
  result and count submissions too. Wins saved before this version stay as they were
- Fixed: the fight time in your stats also counted time spent in the menus between fights

## v0.2.7-test, 2026-12-22

- New: two to four players, each with their own controller and vibration. Until now the game was only ever told about one
  controller, so nobody else could join. See "Two to four players" in [GUIDE.md](GUIDE.md)
- New: with one controller, the keyboard can play player 2 (launcher: More options > Keyboard plays)
- New: when no window can be opened (no screen, or a graphics driver without OpenGL 3.3), the launcher and the game now
  say so instead of crashing
- Fixed: F1 opened a developer window behind the settings panel, which stayed over the game afterwards
- Changed: the game's window is called "Def Jam Vendetta"
- Fixed: the menus filled `run.log` with one endless line about the memory card
- Fixed: Battle matches with three or four fighters no longer count in your stats and achievements. Player 2 can be
  your team mate there, so a team mate going down was counted as your win

## v0.2.6-test, 2026-12-21

- Fixed: the settings backup said it failed (and old copies piled up) when there was no `achievements.cfg` or
  `controls.cfg` yet; the memory-card backup had the same problem without a second card
- Fixed: automated test runs no longer make backups of your saves and settings (they could push your real
  backups out of the last 5)
- Fixed: losing a Story girl fight as your girlfriend now counts as changing girlfriends for Ride or Die
- Fixed: a text helper the game uses on some screens (around the memory card checks) was handed no text and
  then read leftover bytes; it now gets an empty text, as on a PS2. This also removes about 250 lines of
  "vsprintf error" from `run.log` per session
- New: achievements. 24 to earn: beat each of 16 Story opponents (from Drake and Steel up to the bosses), land a Blazin'
  move as each of Briggs, Tank, Proof and Spider, win a fight while you're in danger, beat Story mode, win a
  girl fight as the new girl, and beat Story without ever changing girlfriends. A gold pop-up shows each one, and
  ACHIEVEMENTS in the settings panel (F1) lists them with your wins. Kept in `achievements.cfg`, backed up with
  your settings
- New in the launcher (More options): **Achievements**, a page with all 24, which you have and when you got
  them; **Restore a backup**, which puts back one of the last 5 copies of your saves or settings (what is there
  now is kept as a new backup first, so it can be undone); **Open folder** for the game folder, screenshots or
  saves; **Achievement pop-ups** on or off; and **Hide the mouse in full screen** (on by default, moving the
  mouse shows it for 2 seconds)
- New in the launcher (More options): **Stats**, a page with your wins and losses, winning streaks, wins by pin and
  by knockout, Blazin' moves landed, time fought and wins with each fighter, counted from this version on
- New: **Recording mode** (More options and the settings panel) keeps the FPS counter, pop-ups, notes and mouse
  pointer off the screen while you record
- Faster: VU1 handing geometry to the GS no longer clears a 64 KB buffer and copies byte by byte every time
  (about 22,000 times a second in a Face Club fight). That is about 15% less VU1 work on the game thread there,
  more headroom against the game slowing down in busy fights (`PS2X_XGKICK_SLOW=1` brings back the old way)
- New: `tools/test/smoke_test.sh`, a 4-minute automatic check (a fight on a test memory card, PASS or FAIL)
  run before each release
- New cheats: **Player 2 infinite health** for practice, and **Training numbers**, which show both fighters'
  health, the cap it recovers to and momentum at the top of the screen during a fight
- New: `launcher.cfg` and `controls.cfg` are copied to `settings_backup/` at every start when they have changed
  (the last 5 copies are kept), like the memory cards in `saves_backup/`
- Test runs started by the development runner always use a test memory card, never your saves

## v0.2.5-test, 2026-12-05

- Fixed: Grimeyville on the top resolution step ("4K + smoothest") no longer falls to a few frames per second for
  seconds at a time. From "4K + smoother edges" up, the picture is no longer drawn at double height (both steps
  already draw more rows than a 4K screen has), which halves the work; Grimeyville at the top step now holds 60
  on an RTX 4090
- When the graphics card cannot keep up, the game now slows a little instead of letting frames pile up, which
  showed as long stretches at a few frames per second while the game ran on underneath
  (`PS2X_GPU_MAXQUEUE`, default 2 frames; 0 turns it off)

## v0.2.4-test, 2026-12-04

- New: a Cheats page in the settings panel (F1, then CHEATS): Unlock everything, Infinite health and Full
  momentum for player 1 (Blazin' always ready), and Story scene select, the game's hidden debug Story mode
  (pick the story scene, money and language). Cheats last until the game is closed
- New: the launcher tells you when a newer version is out. It asks GitHub once when it opens; a bar over the
  picture opens the download page (click it, or press U). Nothing is downloaded or installed by itself.
  "Check for updates" on the More options page turns it off
- Automated tests no longer change your settings file

## v0.2.3-test, 2026-12-04

- New look for the launcher: your cover on the left, a solid panel on the right with the PLAY bar, PICTURE and
  SOUND AND FEEL sections (volume and level bars, a vibration strength strip, switches), a short explanation of
  the selected setting, and a status bar with the disc, your controller and the version
- The launcher opens at twice its old size (1920 x 1200) where the screen has room, and smaller on smaller
  screens; `PS2X_LAUNCHER_SCALE=<number>` picks the size
- The launcher ships its own fonts (Anton and Fira Sans, SIL Open Font License) in `tools/launcher/fonts/`
- The Controls page works with the mouse; the launcher's status bar no longer shows a microphone or an RGB
  controller as the game controller
- Fixed: in 16:9 the after-fight summary screen is centred again ("FINAL GRADE" and the grade were pulled
  towards the screen edges like the fight's health bars)
- The Windows launcher is smaller (its debug information is no longer included)

## v0.2.2-test, 2026-12-03

- New: button mapping. A Controls page in the launcher and in the settings panel (F1) sets the key and
  controller button for each PS2 button. Changes made while playing work at once
- Fixed: the top resolution step ("4K + smoothest") no longer slows down on Da Bridge. Every frame there made the
  game wait for the graphics card over a palette it never needed back from it
- New: controller vibration, on by default (VIBRATION in the settings panel, or the launcher's Options page).
  The motors stop by themselves if the game stops or closes
- New: on a Steam Deck the launcher picks handheld settings the first time it starts (sharp 16:9 full screen at
  3x, Xbox-style button prompts). HANDHELD SETTINGS on the Extras page puts them back at any time
- Windows: `.chd` discs now work. Crash reports (`crash.log` and `crash.dmp` in the game folder) are added but
  not yet seen in a real crash. Under Proton a fight now holds 60 frames per second; the sound still falls
  behind in fights
- Fixed: some vector maths the game runs on the PS2's VU0 unit (divide, square root, float-to-whole-number)
  now gives the PS2's results for zero and out-of-range numbers instead of PC ones
- New: separate volume for the music and movies and for the sound effects, and four vibration strengths
  (settings panel and the launcher's new Options page)
- New: F12 saves a screenshot to `screenshots/`; an FPS counter can be shown in the corner
- New: the game pauses and goes quiet while its window is in the background (alt-tab); can be turned off
- New: Skip intro movies starts the game at the title screen
- New: the memory card is copied to `saves_backup/` at every start (the last 5 copies are kept)
- New: REPORT A PROBLEM in the launcher zips the logs, settings and a short description of the PC (no game files)
  and opens the report page
- Known: on the top resolution step ("4K + smoothest") Grimeyville drops well below 60 frames per second at
  times; the step below holds full speed there
- Known: in 16:9 the text on the after-fight summary screen sits a little left of centre

## v0.2.1-test, 2026-12-03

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
