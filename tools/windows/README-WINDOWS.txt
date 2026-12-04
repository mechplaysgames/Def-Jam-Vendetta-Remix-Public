DEF JAM VENDETTA FOR WINDOWS - EARLY TEST BUILD
===============================================

Def Jam Vendetta (PlayStation 2, USA, SLUS-20639) recompiled to run natively,
with no emulator. This is the first Windows test build. It has been run under
Proton on Linux, but not yet on a real Windows PC: you may be the first.

You need your own copy of the game disc. None of the game's files are included.


WHAT YOU NEED
-------------
- Windows 10 or 11, 64-bit
- A graphics card with OpenGL 4.5 (any NVIDIA or AMD card from the last
  ten years, or recent Intel graphics)
- Your disc dumped as an .iso or .chd file (the USA disc; the .iso is exactly
  2,216,034,304 bytes). A .chd is turned into an .iso in the game folder
  first, which takes a few minutes and 2.2 GB of space.
- About 3 GB of free space, plus 2.2 GB more if the .iso is on another drive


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

Please do not attach or share any game files.


NOT IN THIS BUILD YET
---------------------
- The optional extras (re-made movies, hi-res textures): their tools are
  Linux-only for now
