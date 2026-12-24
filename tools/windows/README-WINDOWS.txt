DEF JAM VENDETTA FOR WINDOWS - EARLY TEST BUILD
===============================================

Def Jam Vendetta (PlayStation 2, USA, SLUS-20639) recompiled to run natively,
with no emulator. The Windows version is experimental. We have run it under Proton
on Linux, but not yet on a real Windows PC.

You need your own copy of the game disc. None of the game's files are included.


WHAT YOU NEED
-------------
- Windows 10 or 11, 64-bit
- An NVIDIA GeForce GTX 950 or newer. See GRAPHICS CARDS below for AMD
  and Intel.
- Your disc dumped as an .iso or .chd file (the USA disc; the .iso is exactly
  2,216,034,304 bytes). A .chd is turned into an .iso in the game folder
  first, which takes a few minutes and 2.2 GB of space.
- About 3 GB of free space, or 5 GB if your disc file is a .chd or is on
  another drive


RECOMMENDED PC
--------------
For 1080p or 1440p:  NVIDIA RTX 2060, Ryzen 5 5600 or Core i5-12400,
                     16 GB of memory
For 4K:              NVIDIA RTX 3080, the same processor or faster,
                     16 GB of memory

These are estimates: the game has only been measured on one PC, with an
RTX 4090, on Linux.

The launcher starts at "4K + smoother edges". On a card below an RTX 3080,
set Resolution (Picture page) to 2K or 1080p before you play, or to 720p on
the oldest cards. The step called just "4K" is not lighter than
"4K + smoother edges".


GRAPHICS CARDS
--------------
The fast renderer needs OpenGL 4.5 and a feature called fragment shader
interlock. Without it the game still starts, but the processor draws the
picture, which was far too slow to play in our tests.

- NVIDIA: GTX 950 or newer has it. The laptop GTX 950M and 960M do not.
- AMD: probably too slow to play. We found no sign that AMD's Windows
  driver offers this feature to OpenGL games. Nobody has tried it yet.
- Intel: recent Intel graphics have it, but the game is untested there, and
  built-in graphics may be too slow.

To check yours, start the game once and open run.log in this folder. The line
"fragment shader interlock is required; using the CPU renderer" means your
card can't use the fast renderer.


SETTING IT UP
-------------
1. Unzip this folder anywhere you can write to, for example your Desktop or
   Documents. Not inside "Program Files".
2. Open DefJamLauncher.exe.
   Windows may say "Windows protected your PC", because this program is not
   signed. Click "More info", then "Run anyway".
3. The launcher looks for your .iso on the computer. If it finds it, press
   Enter. If not, drag the .iso onto the window, or press Enter to pick it.
4. It sets up the disc (a few seconds to a few minutes). The first row then
   says PLAY.


PLAYING
-------
- F1, or both sticks pressed in on a controller: settings while playing
  (the game pauses)
- F11 or a double click: fullscreen on and off
- Keyboard: arrows to move, Z X C V for the face buttons, Enter for Start
- Saves are kept in the folder disc\mc0. Copy that folder to back them up.

More in GUIDE.md (written for the Linux version; almost all of it applies).


WHAT TO LOOK FOR
----------------
The main open question: is the sound clean during a fight?
Under Proton a fight now holds 60 frames per second, but the sound falls
behind and probably crackles. We do not know yet whether that happens on
real Windows.
Please tell us either way.

Also useful: does the launcher find your .iso, does the disc setup finish,
do the movies play, does saving work, and anything that looks or sounds wrong.


REPORTING
---------
https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues

Please include:
- your Windows version and graphics card
- what happened, and where in the game
- run.log from this folder (it is replaced every time the game starts, so
  copy it right after the problem)
- slowdowns.log, if a fight ran slowly

Please do not attach or share any game files.


NOT IN THIS BUILD YET
---------------------
- The optional extras (re-made movies, hi-res textures): their tools are
  Linux-only for now
