# Def Jam Vendetta on Linux: player's guide

A plain guide to playing the game and using its add-ons. The developer notes are in `docs/DEVELOPMENT.md`.

Commands in this guide are typed in the normal Bazzite terminal, opened in the game folder.

## Starting the game

The first time, the launcher needs your disc. It searches the computer for the disc file and shows what it
found; press Enter to use it, press O to choose a different file, or drag an `.iso` / `.chd` onto the window.
Extracting takes a few minutes, and after that the lights come up and the first line reads PLAY.

Double-click `DefJamLauncher` in the game folder (or run `./DefJamLauncher`). Pick your settings and choose
**PLAY**. The launcher remembers your choices. It works with the mouse, the keyboard, or a controller (D-pad or left
stick, A to select, B to go back).

The settings are on five pages: **Picture**, **Sound**, **Controls**, **Game** and **Extras**. **Record** has your
achievements and stats; each achievement lights one of the 24 lamps over the ring. The Picture page:

| Launcher row | What it does | Good value |
|---|---|---|
| Resolution | How much detail the picture is drawn with, named by the screen it fills: 2K, 4K, and two steps above 4K that smooth the edges further. | 4K + smoother edges |
| Display | Fullscreen or a window. | Fullscreen |
| Screen shape | 16:9 fills a widescreen TV with a wider view of the ring, and 21:9 and 32:9 do the same on an ultrawide monitor. 4:3 is the original shape. | The shape of your screen |
| Sharpening | Crisper crowd, floor and clothing. | Strong |
| Renderer | GPU is the fast, sharp one. Software is the slow reference picture. | GPU |
| Hi-res images, Hi-res movies, 60 fps movies | The [add-ons](#the-add-ons), once you have made them. | On |

Whatever you pick, the picture is fitted to your screen, so a 4K screen always gets a 3840 x 2160 picture;
the row sets how much detail goes into it. "2K" on a 4K screen is a 2K picture enlarged.

The top step, "4K + smoothest", needs the most from the graphics card. On an RTX 4090 it holds full speed on every
stage tried, Grimeyville included. On a slower card, if the frame rate dips, pick a lower step: the game now slows
a little rather than stuttering badly when the card cannot keep up.

## Controls

A controller works as on the console. These are the default keys:

| Key | Button |
|---|---|
| Arrows or W A S D | D-pad |
| X or Space | Cross |
| C | Circle |
| Z | Square |
| V | Triangle |
| Q / E | L1 / R1 |
| Left Shift / Right Shift | L2 / R2 |
| Enter | Start |
| Tab | Select |
| F11, or double-click the mouse | Fullscreen on or off |
| F1 | Settings panel |

### Two to four players

Connect a controller for each player. The first one to press a button is player 1. Every other controller joins as the
next free player when it presses a button by itself, so pressing Start where the game says "PRESS START" is enough.
Tag Team and Free For All take up to four players; the computer plays the fighters nobody picks. In a tag team match you
can also share a side against the computer.

**One controller and a keyboard:** set **Keyboard plays** to Player 2 under Controls in the launcher. The controller
is then player 1 and the keyboard player 2. Otherwise the keyboard plays player 1, together with the first controller.

All controllers use the same button mapping. If one disconnects during a fight the game pauses; press a button on it
once it is back. To swap players, unplug the controllers and press a button on player 1's first.

### Changing the buttons

Open **Controls**, **Keys and buttons** in the launcher, or Controls in the settings panel while playing. Each PS2 button has a keyboard key
and a controller button. Choose a row with Cross / Enter, then press the key or controller button you want for it;
waiting 5 seconds cancels. Triangle / Delete clears a row, and **Reset to defaults** brings back the table above.
A key or button can only do one thing, so giving it to a new row takes it off the old one.

Changes made while playing work at once. They are saved in `controls.cfg` in the game folder; delete that file to
go back to the defaults. F1, F2, F3, F11 and F12 cannot be mapped. The settings panel itself always uses the D-pad or
arrows, A / Enter and B / Backspace, so a mapping can never lock you out of it.

### Vibration

A controller that can rumble does so when the game asks for it, each player's own. Set how strongly (Off, Low, Medium, Full) with
**VIBRATION** in the settings panel or on the launcher's Controls page.

### Steam Deck

The first time the launcher starts on a Steam Deck it picks settings for the Deck's screen: full screen, 16:9,
sharp, Xbox-style button prompts and a lower resolution step. **HANDHELD SETTINGS** on the Extras page puts them
back if you have changed them. The game has not been tried on a real Deck. Its AMD graphics
should get the fast renderer through zink, but how fast that runs is not known yet (see
[AMD cards on Linux](TESTING.md#amd-cards-on-linux)).

## Changing settings while playing

Press **F1**, or click both analog sticks in at once (**L3+R3**).

- **Change at once:** Display, Sharpening, Music and movies volume, Sound effects volume, Sound effect filter,
  Vibration, FPS counter, Pause in the background.
- **Next time the game starts:** Skip intro movies (the EA logo and the intro).
- **Change after a restart** (marked with `*` once changed): Resolution, Aspect, Hi-res images, Hi-res movies,
  60 fps movies, Button prompts. Choose **Restart game to apply** and the game starts again with them.

Two things to know:

- The game is paused while the panel is open, and carries on where it stopped when you close it.
- Restart and Quit lose anything you have not saved, so they ask for a second press.

The launcher has the same volume and vibration settings on its Sound and Controls pages. It also has:

- **Game:** FPS counter, Pause in the background, Skip intro movies, **Hide the mouse in full screen** (on
  by default; moving the mouse shows it for 2 seconds), **Achievement pop-ups** (off still earns them, just
  quietly), **Recording mode** (keeps the FPS counter, pop-ups, notes and mouse pointer off the screen; also in the
  settings panel) and **Unlock everything**.
- **Record:** **Achievements** (all 24, which ones you have and when you got them) and **Stats** (wins and losses,
  streaks, pins, knockouts, submissions, time fought and wins with each fighter). Left and right switch between them.
- **Extras:** **Restore a backup** (see [Saving](#saving)) and **Open folder** (left / right picks the game folder, your
  screenshots or your saves, Enter opens it in your file manager), Report a problem, Check for updates, and
  **Backdrop**: put a cover picture in `launcher_art/` as `cover.png` or `cover.jpg` and it hangs beside the ring as the
  fight poster; Backdrop can also show it over the whole window.

### Cheats

**CHEATS** in the settings panel opens a page of switches. They last until the game is closed.

- **Unlock everything:** every fighter, costume, stage and gallery picture for the profile you are using. The
  game keeps them if it saves your profile while this is on. (The launcher's Game page has the same switch,
  to have it on from the start.)
- **Infinite health:** player 1, the fighter on the left, never runs out of health.
- **Player 2 infinite health:** the fighter on the right never runs out either, for practising combos and
  finishers on them.
- **Full momentum:** player 1's momentum bar stays full, so Blazin' is always ready (flick the right stick).
- **Training numbers:** both fighters' health (and the most it can be), the cap it recovers to, and momentum
  (0 to 100), shown at the top of the screen during a fight. Health comes back over time, but only up to the
  cap, and the cap only goes down; a fighter whose health is empty is in danger.
- **Story scene select:** the game's hidden debug Story mode. Switch it on, then choose Story: a screen lets
  you pick the story scene, your money and the language.

### Achievements

24 achievements, counted from player 1's side. A gold pop-up appears when you unlock one, and **ACHIEVEMENTS** in
the settings panel lists them all with the number of fights you have won:

| Achievement | How |
|---|---|
| Drake Dropped, Steel Bent, D-Mob's Down | Beat Drake, Steel and D-Mob in Story mode |
| Picked Pockets, Melted, House Cleaned | Beat Pockets, Snowman and House in Story mode |
| Method Broken, Red Alert, N.O.R.E. No More, Ludicrous | Beat Method Man, Redman, N.O.R.E. and Ludacris in Story mode |
| Dog Days, Murray's Moment, West Coast Down, Capone Caught | Beat DMX, Keith Murray, WC and Capone in Story mode |
| Ghost Busted, Face Off | Beat Ghostface Killah and Scarface in Story mode |
| Briggs / Tank / Proof / Spider Is Blazin' | Land a Blazin' move as that fighter (any mode): fill the bar, flick the right stick, then grab and flick it again |
| Never Say Die | Win a fight while you're in danger (your health bar is empty) |
| The Top of the Card | Beat Story mode (take down D-Mob in the Def Jam tournament) |
| New Girl | In a Story girl fight, pick the new girl and win, so she becomes your girlfriend |
| Ride or Die | Beat Story mode without ever changing girlfriends, defending her in at least one girl fight |

Fights with Infinite health, Player 2 infinite health or Full momentum on do not count. They are kept in
`achievements.cfg` in the game folder and backed up with your settings in `settings_backup/`.

### Updates

When the launcher opens it asks GitHub whether a newer version is out. If one is, a yellow bar at the top
says so; click it or press **U** to open its download page. Nothing is downloaded or installed by itself.
**Check for updates** on the Extras page turns this off.

### Screenshots, the FPS counter and the background pause

- **F12** saves a screenshot of the game to `screenshots/` in the game folder, at the size it is on your screen
  (a 4K fullscreen game gives a 4K picture). The settings panel and the FPS counter are not in it.
- **FPS COUNTER** shows frames per second in the top-left corner: green at full speed, yellow and red below it.
- **PAUSE IN THE BACKGROUND** (on unless you turn it off) pauses the game and its sound while another window is in
  front, for example after alt-tab, and carries on when you come back. If the game window is visible but not
  in front, it says PAUSED; click it to carry on.

## The add-ons

Each one has a switch on the launcher's Picture page (Button letters is on Controls), and each can be turned off without deleting anything.

| Add-on | What you get | Lives in | Switch |
|---|---|---|---|
| Hi-res images | Sharper menu text, icons and fighter textures | `textures_hd/` | Hi-res images |
| Hi-res movies | Every movie re-made at four times the detail | `movies_hd/` | Hi-res movies |
| 60 fps movies | Smoother motion in those movies | `movies_hd/` (files with `.x2.` in the name) | 60 fps movies |
| Sound effect filter | Sound effects blended the way the console did, slightly softer | built in | SFX filter |
| Button prompts | Xbox or Switch button letters in the menus instead of PlayStation symbols | `textures_prompts/` | Buttons |
| Unlock all | Every fighter, costume, stage and gallery picture available without earning them | built in | Unlock all |

With a switch off, the game shows or plays the original from the disc (or, for 60 fps movies, the re-made movie
at its original 30 fps).

Unlock all lasts for the run and does not touch your memory card by itself. If you save a user record while it
is on, that record keeps everything unlocked for good, so leave it off if you want to earn them in Story mode.

Button prompts go by where a button sits on the pad, not by its letter: the bottom button always selects. So
the bottom button shows as A on the Xbox set and as B on the Switch set. If the prompt pictures are ever lost,
`python3 tools/prompts/make_prompts.py` makes them again from the hi-res images.

## Making the extras from scratch

`tools/make_extras.sh` downloads the two upscaling tools and makes everything in one go: the re-made movies, their
60 fps versions, hi-res images from whatever has been captured, and the button prompts. The sections below are the
individual steps it runs.

## Giving more fighters hi-res textures

Only fighters that have been captured and upscaled look sharper. To add more:

1. In the launcher, open **Extras** and set **Capture** to "Next run only". Choose **PLAY**.
2. Play one fight with each fighter you want. The game saves every image it draws into `textures_dump/`.
   It runs a little slower while capturing. Quit when done; Capture switches itself off.
3. Upscale what was captured. This uses the graphics card and can take a while:

   ```
   tools/textures/upscale_textures.sh
   SET=3d tools/textures/upscale_textures.sh
   ```

   The first line does text and icons, the second does fighters, rings and crowd.

   Each line runs three steps: split the images, upscale them, join them again. The first and last need the
   ImageMagick program. If the terminal says it is missing, the steps can be run one at a time by adding
   `prep`, `ai` or `merge` to the end of the line; only `ai` needs your graphics card, so the other two can
   be run on any machine that has ImageMagick.
4. Start the game. New images in `textures_hd/` are picked up automatically.

If one upscaled image looks wrong, delete just that file from `textures_hd/` and the original comes back.

## Re-making movies

All 93 movies are already re-made and all have 60 fps versions, so you should not need these. They are safe to
stop with Ctrl+C and start again; finished movies are skipped.

```
tools/movies/remake_all.sh     # re-make any movie not done yet
tools/movies/smooth_all.sh     # make 60 fps versions of any movie without one
```

## Saving

The game saves by itself to a memory card kept in the folder `disc/mc0/`, the same way it did on the PS2.

- Make a user in **User Setup** (press Start on that screen) and pick it before you play.
- A new user is written to the card after its first finished match, not when you create it. If you quit before
  then, the user is gone.
- Every time the game starts it copies `disc/mc0/` to `saves_backup/<date and time>/` (only when something has
  changed since the last copy) and keeps the last 5.
- **To go back to one:** in the launcher, Extras, **Restore a backup**. Pick a date and press Enter twice.
  What is there now is first kept as a new backup, so a restore can always be undone the same way.
- Your settings get the same: `launcher.cfg`, `controls.cfg` and `achievements.cfg` are copied to `settings_backup/<date and time>/`
  when they have changed, the last 5 kept. **Restore a backup** puts them back the same way (restoring settings
  also brings back the achievements from that date).
- To keep your saves somewhere else as well, copy the folder `disc/mc0/` somewhere safe.

## If something goes wrong

| What you see | What to do |
|---|---|
| Slow motion or sound hiccups | Lower Resolution one step. The game notes each slowdown in a fight in `slowdowns.log`, with what held it up. |
| A movie looks wrong | Turn off 60 fps movies first, then Hi-res movies, to find which version is at fault. |
| Text or a texture looks wrong | Turn off Hi-res images to confirm, then delete that one file from `textures_hd/`. |
| The game closes by itself | Keep the file `crash.log` that appears in the game folder. It says what happened. |
| The launcher says "files missing" | The disc image in `iso/`, the folder `disc/`, or the game build is gone. |

`run.log` in the game folder holds the messages from the last run. `slowdowns.log` keeps the slowdowns of every run: the
stage, the time, how many of the 60 pictures a second were made, and what the game was waiting for. With an NVIDIA card
(or AMD on Linux) it also says how busy the card was; on NVIDIA, how much of that was other programs, without their names.

**Reporting a problem:** on the launcher's Extras page, **REPORT A PROBLEM** puts `run.log`, `crash.log`,
`slowdowns.log`, your settings and a short description of your PC (system, processor, memory, graphics card) into
`problem_report_<date>.zip` in the game folder, and opens the page for a new report. Attach the zip there. It has
no game files in it.

## What is in the game folder

| Item | What it is | Safe to delete? |
|---|---|---|
| `iso/`, `disc/` | Your copy of the game disc, and inside `disc/` your saves | No, the game needs both |
| `disc/mc0/` | The memory card with your saves | No |
| `saves_backup/` | The last 5 copies of your saves, made at each start | Yes, but they are your safety net |
| `settings_backup/` | The last 5 copies of your settings, button mapping and achievements | Yes |
| `achievements.cfg` | Your achievements and number of fights won | Only to start them over |
| `screenshots/` | Your F12 screenshots | Yes |
| `problem_report_*.zip` | Problem reports you made | Yes, once sent |
| `movies_hd/` | Re-made movies | Only if you want the originals back for good |
| `textures_hd/` | Hi-res images | Only if you want the originals back for good |
| `textures_dump/` | Captured images, the input for upscaling | Yes, after upscaling |
| `textures_hd_work/`, `textures_hd_work3d/` | Upscaling work files | Yes, but the next upscale redoes everything |
| `tools/` | The game build and the upscaling programs | No |
| `launcher_art/` | Your cover picture for the launcher | Your choice |
| `launcher.cfg` | Your settings | Yes; settings return to the defaults |
| `claude_ctl/` | Screenshots and control files for automated testing | Yes |
| `run.log`, `crash.log` | Messages from the last run, and crash reports | Yes |
| `slowdowns.log` | Notes on fights that dropped frames | Yes |
