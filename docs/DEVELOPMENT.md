# Developer notes

How the recompilation was done, what each fix does and why, and how to iterate on it. For playing and testing,
see the [README](../README.md), [GUIDE.md](../GUIDE.md) and [TESTING.md](../TESTING.md).

Statically recompiles **Def Jam Vendetta** (PS2, NTSC-U, SLUS-20639) to a native Linux executable with
[PS2Recomp](https://github.com/ran-j/PS2Recomp). No game data is included; `.gitignore` excludes the CHD/ISO,
extracted files, and the game executable.

## Expected input
Place your dump in the repo root as `Def Jam - Vendetta (USA).chd` (or the ISO at `iso/Def Jam - Vendetta (USA).iso`).

| File | SHA-1 |
|---|---|
| ISO (2,216,034,304 bytes) | `410e9e2dd1c31a8a952d94dd9b26c6d44e00f7eb` |
| `SLUS_206.39` (main ELF) | `c02b744d865e36199f644787f0e22ad885ac0e18` |

## Setup
```bash
bash setup_recomp.sh
```
One script does everything: converts CHD → ISO (bundled decoder, no `chdman` needed), extracts the disc to
`disc/`, copies the boot ELF to `elf/`, clones PS2Recomp at the pinned revision into `tools/PS2Recomp`, applies
`patches/ps2recomp-djv.patch`, builds the recompiler, recompiles the game and builds it and the launcher
(`rebuild_game.sh`). Then start `./DefJamLauncher`. [TESTING.md](../TESTING.md) has the step-by-step version,
what to expect and how to report problems.
Requires `git cmake g++ python3` (`ninja` optional), plus the runtime's X11/OpenGL/Wayland/audio and FFmpeg dev packages.

**Bazzite / Fedora Atomic:** build inside a distrobox:
```bash
distrobox create --name ps2dev --image registry.fedoraproject.org/fedora-toolbox:latest
distrobox enter ps2dev
sudo dnf install -y cmake ninja-build gcc-c++ git python3 libX11-devel libXrandr-devel libXinerama-devel \
  libXcursor-devel libXi-devel libXext-devel mesa-libGL-devel libxkbcommon-devel wayland-devel \
  alsa-lib-devel pulseaudio-libs-devel ffmpeg-free-devel pkgconf-pkg-config
```
The script builds with `-march=x86-64-v2` (PS2Recomp only sets SIMD flags for MSVC). Use `PS2X_MARCH=native bash setup_recomp.sh` to match the AVX2 Windows build.

## Tools
- `tools/chd2iso/chd2iso.py` — CHD v5 (CD: cdlz/cdzl/cdfl) → ISO, verifies every hunk CRC. FLAC via system `libFLAC.so.8`.
- `tools/chd2iso/isoextract.py` — pure-Python ISO9660 extractor.

## ELF notes
- Stripped, statically linked MIPS R5900 (eabi64), entry `0x00100008`
- `.text` `0x00100000–0x0021F728` (~1.15 MB); `.bss` ~27.6 MB
- `.vutext` @ `0x0021F730` + 25 `.DVP.overlay` sections → VU1 microcode
- Sony SDK: libgraph, libpad, libmtap, libsd; C++ with exceptions
- TCRF: debug Story Mode flag at `0x0016FF84`

## Runtime patches
`patches/ps2recomp-djv.patch` is every change this project makes to PS2Recomp (revision
`ccc1655f4fe015b1615eb1a5d63e15acf6d69561`), as one diff; `setup_recomp.sh` applies it. The renderer
(`tools/gpu/`) is copied in beside it. `tools/scripts/*_patch.py` are the individual fixes as they were written,
kept as a record of what each one does and why; they were applied one by one to a working tree and do not rebuild
a fresh checkout by themselves. The notes below describe them.

- callback stack floor — crt0 calls `SetupThread(stack=-1, size=0x100000)`, so the 1 MB main stack at `0x1F00000–0x2000000`
  covers the runtime's whole async-callback stack area → `EE invocation stack space exhausted` on boot.
  The patch kept the bottom 256 KB of that range for callbacks; `stackfix_patch.py` replaces that with
  stacks in kernel RAM (`0x40000–0x80000`), because the game does use that deep (fight start / victory
  screen froze when a vblank handler overwrote a live frame of the main thread).
- CD image — the game reads raw disc sectors (starting at the ISO9660 volume descriptor, LBN 0x10), but the
  runtime never sets a CD image path. Adds a `PS2X_CD_IMAGE` environment variable (`run_game.sh` sets it).
- Further fixes, by script name:
  - `sema_patch.py` / `irq_patch.py` / `cdtrace_patch.py` — optional traces: `PS2X_SEMA_TRACE`, `PS2X_IRQ_TRACE`, `PS2X_CD_TRACE`.
  - `ramdump_patch.py` — `PS2X_DUMP_RAM=/path/ram.bin` dumps EE RAM on exit.
  - `cdcb_patch.py` — `sceCdCallback` was a no-op; the CD streaming worker (`0x1F02A8`) waits for it.
  - `cddefer_patch.py` — host reads finish instantly, so the streaming worker finished whole jobs before
    `sub_001B7530` stored the job's completion callback and `MEDIA_SYNC` slot → slot never cleared.
    CD completion callbacks are now delayed like a real drive (`cddefer2_patch.py`: ~0.7 ms of EE time,
    VBlank as fallback) so 1-sector audio streaming isn't throttled to one read per frame.

## Status
**Playable at full speed**: boots, plays the EA BIG logo and the intro cinematic, title screen, menus,
character/stage select, and full Battle-mode matches at a locked 60 vblanks/s with the GPU renderer.
Keyboard and gamepads (incl. 8BitDo) work.

### Launcher, 4K and widescreen

`./DefJamLauncher` (built by `rebuild_game.sh` from `tools/launcher/launcher.cpp`; raylib, our own
artwork) picks resolution scale, windowed/fullscreen, aspect and renderer, remembers them in `launcher.cfg`, and
starts the game. Defaults: GPU renderer at 10x (more than a 4K screen shows, shrunk to fit for smooth edges) and 16:9 widescreen; `run_game.sh`
uses the same defaults. In game, F11 or a double click toggles fullscreen (`PS2X_FULLSCREEN=1` starts in it). Fullscreen is the
window manager's real fullscreen state at the monitor's current mode (`realfullscreen_patch.py`): raylib's
borderless-windowed mode was kept inside the work area by KDE, which left the panel visible under the game.

The launcher's "Picture" page has a switch for each add-on, with the number of files found: hi-res images
(`textures_hd/`, off = `PS2X_TEX_HD=0`), hi-res movies (`movies_hd/`, off = `PS2X_MOVIE_HD=0`), 60 fps movies
(off = `PS2X_MOVIE_60=0`, `moviehd4_patch.py`: an `.x2.` index entry is then played from the 30 fps file of the
same name). Its "Extras" page has "Capture game images" (`PS2X_TEX_DUMP=1` for the next run only; it is not stored) and the performance log.

"Sound effect filter" (`PS2X_SPU2_INTERP=gauss`, `spu2gauss_patch.py`): SPU2 voices are blended from the four
nearest samples with the console's 512-entry weight table (psx-spx, "SPU ADPCM Pitch") instead of a straight line
between two. Only voice sounds (menu and fight effects) pass through it; streamed music and movie sound do not.
Off by default.

`PS2X_WIDESCREEN=1` (`widescreen_patch.py`, applied to the generated code by `rebuild_game.sh`) widens the 3D view
to the shape in `PS2X_ASPECT`, at the two places the PCSX2 community widescreen patch for SLUS-20639 changes (the
projection's height over width, and the angle outside which crowd rows are left out); the 2D HUD is corrected by
PS2X_HUD_SCALE (see below).

The shapes (4:3, 16:9, 21:9, 32:9, native) are in `tools/launcher/ps2x_aspect.h`, which the launcher, the settings panel
and the game share (`rebuild_game.sh` copies it into the runtime; `ultrawide_patch.py` makes the window use it).
`PS2X_ASPECT` takes any `<width>:<height>` from 1:1 to 5:1. "21:9" screens are really 2.33 to 2.40 wide, so on a screen
close to the chosen shape the launcher passes the screen's own size (`3440:1440`) and the picture fills it exactly.

Button prompts (`PS2X_PROMPTS=xbox|switch`, launcher Extras / in-game panel "Button prompts"): the game draws
its prompts from three images (all-buttons atlas `128x128_be5e...`, menu bar `256x256_0e92...`, "tap any button"
`128x64_c6a4...`). `tools/prompts/make_prompts.py` paints letter buttons over the PlayStation symbols in their
hi-res versions and writes one set per style to `textures_prompts/<style>/` (ignored by git: they contain game
art); the renderer loads that folder over `textures_hd` by content hash. Matched by position: Cross = bottom
button (Xbox A, Switch B), Circle = right (B / A), Square = left (X / Y), Triangle = top (Y / X); L1 L2 R1 R2 =
LB LT RB RT or L ZL R ZR; Select / Start = View / Menu or - / +.

Unlock all (`PS2X_UNLOCK_ALL=1`, launcher Extras "Unlock all", `unlockall_patch.py`): the profile in use sits at
0x243100 with one byte per fighter / costume from +0xFC, per stage from +0x138 and per gallery picture from +0x144
(5 x 24). Four times a second the runtime sets the bytes the game's own index tables point at (0x27D610, 0x27D968,
0x27DA08 for fighters; 0x27D908 / 0x27D938 for stages) and the gallery block. Checked: full roster with costumes
and all stages on the select screens. The gallery needs a user record and was not checked. Nothing is written to the
memory card by this, but a user record saved while it is on keeps the unlocks.

In-game settings panel (`tools/menu/ingame_menu.inc`, `ingamemenu_patch.py`): F1, or L3+R3 on a pad, opens a
panel over the game. Fullscreen, sharpening and the sound-effect filter change at once. Resolution, aspect and the
hi-res image / movie switches are written to `launcher.cfg` (shared with the launcher), marked `*`, and take
effect after a restart; "Restart game" starts the same program again with the chosen settings (unsaved progress
is lost). While the panel is open the game is paused and gets no pad or keyboard input (`pause_patch.py`: the EE
scheduler's executor thread sleeps between guest slices, which also stops the IOP and SPU2 since they are
advanced from EE cycles; on resume every scheduled host deadline is moved later by the paused time, and the audio
callback outputs silence meanwhile). Checked 2026-12-02 in a fight: the game clock stopped for the 11.6 s the
panel was open and ran at 60 again afterwards with no catch-up and no audio underruns. A value changed live
(sharpening) shows once the game runs again.
`PS2X_MENU_TEST=<seconds>:<keys>` opens the panel at that time and feeds keys (u d l r, a accept, b back) for checks.

Box art: put your own cover as `launcher_art/cover.png` (or `.jpg`) and it hangs beside the ring as the fight poster.
Extras, "Backdrop" shows it over the whole window instead, slowly drifting with rising embers (`backdrop=1`). The image
is ignored by git.

The arena behind the launcher (`tools/launcher/arena.h`, `tools/launcher/art/`) is our own 3D scene. `art/src/textures.py`
draws the painted things, `art/src/arena.py` models and renders the room with Blender's Python module, once, with the
lights in four groups (moonlight, ring, red, the 24 lamps), and `art/src/mix.py` takes the noise out and writes one JPEG
per group. `arena.frag` adds the four together with live strengths, so each page has its own light, the room stays dark
until the disc is set up, and everything comes on when Play is pressed. `arena.txt` says where the lamps and the poster
are in the picture; the lamps, their beams and the dust are drawn on top. `python3 arena.py <tex> <out> 2560 0` writes only
that file. The full render takes about 15 minutes on 4 cores. If a picture or the shader can't be loaded, the launcher
falls back to plain stage lights. raylib is built without JPEG, so `arena.h` compiles its copy of stb_image for that
(before, a `cover.jpg` was silently ignored).
`./DefJamLauncher --selftest out.png <page>` draws one page and quits; the page names are in `main`.

### Da Bridge sky (VU1 pipeline timing)

The Da Bridge sky was drawn as diagonal streaks in both renderers. The translated VU1 code and the fast interpreter
write results at once and never stall, and one microprogram (image `ae063ec5122699e0`, entry 0x60) depends on the
real pipeline timing. `gen_vu1_aot.py` now marks such programs (`ACCURATE_IMAGES`) and `vu1accurate_patch.py` runs
only those in the pipeline-accurate interpreter; the rest stay native (60 fps at 5x in a Da Bridge fight).
`PS2X_VU1_ACCURATE=1` does it for every program (slow), `PS2X_VU1_FAST_ALL=1` ignores the list, and
`claude_ctl/vu.txt` (`<bits> <hexmask>`) changes bits or flips single programs while the game runs.

### Full vertical detail at high scale (`PS2X_GPU_YMUL`)

The game draws 640x224 frames that the display line-doubles, so at 5x only 1120 of the 2240 output rows were real
(and the doubling repeated sub-rows out of order, a sawtooth on slanted edges). The GPU renderer now scales surfaces
twice as much vertically (`PS2X_GPU_YMUL`, default 2; 1 = square scaling), so every output row is rendered.
Full-height frames (menus) average the extra rows. Frame-buffer video memory roughly doubles.

From 10x on the default is 1: 224 rows times 10 or 12 is already more than a 4K screen's 2160, so doubling only
doubled the work. At 12x (7680 x 5376 with doubling) Grimeyville's heavier camera views took the card a little over a
frame's time, and as nothing made the GS thread wait for the card, frames piled up: the game ran on at 60 (guest
vsyncs, sound) while the window showed 1-20 fps for 10-20 seconds at a time. No readbacks (7 in a 3.5-minute
fight) and 18 GB of video memory free (`GL_NVX_gpu_memory_info`), so neither a sync stall nor memory. With YMUL 1
at 12x: 39 of 41 five-second readings at 59+, lowest 58.0. 4K screenshots side by side showed no difference in
edges.

### XGKICK without the 64 KB clear (`xgkickfast_patch.py`)

The smoke test (`tools/test/smoke_test.sh`) showed a Face Club fight with the test player fighting run at 47-56 guest
vsyncs a second at 4x while the picture stayed at 60, with up to 288 audio underruns; "vu1 time" rose to 60-65% as
the game slowed. Every VU1 program ran natively (native programs/s = calls/s). `PS2X_VU1_PROFILE=1` (in the
translated VU1 code, `gen_vu1_aot.py`) prints the time per program every 5 seconds with the XGKICK part apart: two
programs (entry 0x58 and 0x60, about 11,000 calls a second each) took about 450 ms/s, 275 ms/s of it in XGKICK, and of
that about 185 ms/s was the GS packet itself ("xgkick(GS packet) time" in the perf log). The rest was
`startXgkick`'s `m_xgkick = {}`, which cleared the 64 KB packet buffer every time, and a byte-at-a-time copy with a
modulo per byte. Now only the small fields are reset and a qword that does not wrap is copied with one memcpy.

Same build, same Face Club fight with the test player, field display on: "vu1 time" 43.7% the old way
(`PS2X_XGKICK_SLOW=1`) and 38.3% with the change (45.8% and 37.6% without field display). None of those four runs
slowed down, and a smoke test run afterwards passed (lowest 57.1 vsyncs a second, 2 underruns), so the earlier
slowdown may also have come from something else running on the PC at the time; the change is kept for the headroom.
v0.2.3 and the current build without the test player (the CPU against an idle Briggs) were the same: 40% VU1, 60
vsyncs a second.

### Frame queue limit (`PS2X_GPU_MAXQUEUE`)

After each present the GS thread waits if the card is more than 2 frames behind (`PS2X_GPU_MAXQUEUE`, 0 = off),
so a card too slow for the chosen scale gives a slightly slower game instead of a pile-up that starves the window.
With the old 12x doubling forced on Grimeyville it waited about 1600 times in 3.5 minutes (9 s in all): the window
stayed at 57-60 fps, the game at 55-60 vsyncs a second, with 26 short audio underruns. `PS2X_GPU_TIMING=1` prints
once a second the card's time per shown frame (GL_TIME_ELAPSED between presents, so it includes idle time), the
free video memory and evictions on NVIDIA, and the queue waits.

### `vsprintf` with no format

The game's print-style text helper at 0x1586C0 (and its twin at 0x1587A0) formats into a stack buffer with
`vsprintf` and then walks the result a character at a time; some callers (0x152410, 0x1641AC, 0x16BA50, seen around
the memory card checks) pass no format. On a PS2 the format is then read from address 0, which holds a 0 byte, so
the result is an empty string. The runtime's `vsprintf` used to refuse and leave the buffer untouched, so the game
walked stale stack bytes (and logged "vsprintf error ... Format: 0x0" a few hundred times per session). It now
writes an empty string and logs that once (`LibC.cpp`, in `patches/ps2recomp-djv.patch`).

### Where the "PS2 blur" went (`PS2X_GPU_COPYLOG`)

The classic soft PS2 picture has two causes in this game, and both are already handled. The game draws each frame
640x224 (half height) for a line-doubling display; the GPU renderer draws twice as tall (see `PS2X_GPU_YMUL`). And it
draws alternate frames half a line apart (screen offset 1936 and 1936.5 lines, an interlacing trick); the renderer
uses whole-line offsets, so every frame lands in the same place. The game never copies or blends its finished picture
(so there is no "merge circuit" blur to switch off): it draws straight into one of two buffers (0x0 and 0x40) and
shows it. `PS2X_GPU_COPYLOG=1` logs, once each, every kind of draw that reads a picture the GPU drew, and every screen
offset each drawn surface is used with; that is how this was checked.

### Sharper text and HUD (`PS2X_GPU_TEXSMOOTH`)

Text and HUD art are small point-sampled textures; at 5x every font pixel was a 5-6 pixel block. For point-sampled
textures that are magnified, the GPU renderer takes the dark and light levels from the 4x4 texels around the sample
and, where the contrast is strong (letters, outlines), puts a one-pixel-wide edge at the half-way level of the
bilinear surface: stair-steps become clean slanted edges. Weak contrast (portraits, gradients) stays bilinear.
`PS2X_GPU_TEXSMOOTH=0` restores plain point sampling.

### Movies: deblocking and a better upscale (`PS2X_GPU_DEBLOCK`, `PS2X_GPU_VIDEOFILTER`)

The game copies each 640x448 movie frame straight into the frame buffer; every movie pixel used to become a flat
block. Two steps now apply to such copied-in pictures (nothing drawn over them):

- on upload, while a movie is playing: find the 8-pixel MPEG block grid and smooth small steps across it, smooth
  the half-resolution colour planes, and run a small edge-preserving average on brightness
  (`PS2X_GPU_DEBLOCK`: 0 off, 1 light, 2 default, 3 strong);
- at presentation: Catmull-Rom reconstruction plus sharpening that stays inside the range of the surrounding
  pixels (`PS2X_GPU_VIDEOFILTER`: strength in 1/16, default 8, 0 off).

### Widescreen HUD (`PS2X_HUD_SCALE`)

With `PS2X_WIDESCREEN` the 3D view is 16:9 or wider but 2D art (HUD, menus, text) is laid out for 4:3 and was
stretched. The GPU renderer narrows 2D primitives by `PS2X_HUD_SCALE` (default 4:3 over the shape shown, so 0.75 at 16:9
and 0.56 at 21:9; 1 = off). The software renderer does not do this.
"2D" means drawn without a depth test, not perspective-textured, and narrower than 95% of the screen, so
backgrounds and fades stay full width. Menus are narrowed about the screen centre. In a frame with a 3D scene,
2D pieces in the lower part of the screen are narrowed about the left edge, the centre or the right edge,
whichever third their middle is in, so the health bars stay at the screen edges and the timer stays centred. With
three or four fighters the health bars and meters at the top are pinned too. On screens wider than 2.4:1 the pinned
pieces are at most as far apart as at 2.4:1. Nothing after the pause menu's dark panel is pinned.
`claude_ctl/hud.txt` (`<scale> <mask>`) changes the scale and rule bits while the game runs.

### Sharper enlarged textures: crowd, floor art (`PS2X_GPU_TEXSHARP`, launcher "Sharpening")

Smoothly filtered textures that the game enlarges 2.5x or more (crowd, ring logo, clothing up close) were a wide
blur at 5x. They now use the same contour as text: one brightness-plus-opacity value per texel decides where the
edge is, strong edges are steepened, weak contrast stays bilinear, and the result blends the darkest and lightest
texel colours so no colour fringes appear. `PS2X_GPU_TEXSHARP="<mode> <cap>"`: mode 0 off, 1 uses the 2x2 texels,
2 the 4x4; cap is the largest steepening in 1/8 (0 = up to a one-pixel edge). The launcher's Sharpening option
sets it: Off `0`, Light `1 16`, Medium `1 24`, Strong `2 24` (default), Max `2 0`.
`claude_ctl/tex.txt` changes it while the game runs.

### Exact-size output (`PS2X_GPU_EXACT`)

The renderer used to hand the window a picture at the internal size, which the window then stretched to the
screen with plain bilinear filtering, softening text even at 6x. The window now tells the renderer the size it
will be shown at, the renderer area-filters its surface to exactly that size, and the window draws it 1:1.
6x on a 3840-wide display is then pixel for pixel. `PS2X_GPU_EXACT=0` restores the old path.

### Smoother edges: 8x, 10x and 12x (`PS2X_GPU_SCALE` up to 12)

With the exact-size output, a scale above what the screen can show is supersampling: the renderer draws the
larger surface and area-filters it down. A fight is only 512 PS2 pixels wide, so on a 3840-wide screen 6x is
3072 columns (below the screen) and 12x is 6144 (1.6 samples per pixel); polygon edges that stair-step at 6x
come out smooth. Measured on an RTX 4090 in a fight: 10x holds 59.4-60 fps (one 58.6 reading in 80 s), 12x
59-60 with dips to 57-58; the renderer thread is at about 60% either way (about 36% at 6x). 10x is the default. The launcher's resolution row offers 8x, 10x and 12x after 6x. The row names each step by the screen it fully covers (5x = "2K (2560 x 1440)", 8x = "4K (3840 x 2160)", 10x = "4K + smoother edges"); the renderer only scales by whole numbers, so an exact 3840 x 2160 buffer is not possible, and the picture is fitted to the window size either way. 12x used to be labelled "may slow down": in a Da Bridge fight (fullscreen 4K, 16:9) it averaged 59.0 with 5-second stretches down to 53 and audio underruns, where 10x held 59.8-60. Fixed 2026-12-03, see "Palette loads and GPU readbacks" below.

### Palette loads and GPU readbacks

A palette load (TEX0 with CLD set) makes the GPU renderer write back any GPU-drawn pages the palette lies in, so
the CPU backend reads current data. Each write-back is a readback, which waits for the GPU to finish everything
queued so far, about 3-13 ms at 12x. On Da Bridge every frame had two that were not needed
(`PS2X_GPU_TRACE=1` now prints each readback kind with its total wait in ms, and the palette loads by kind):

- TEX0 writes with CLD=1 for 32-bit textures with CBP 0, which is inside the frame buffer. The GS loads a palette
  only for indexed formats (PSMT8/8H/4/4HL/4HH), and the CPU backend already skipped the others; the GPU side now
  does too.
- 4-bit palettes at CBP 0x3fff, the last block of local memory. The sync took a 256 x 16 box from CBP, and
  `forEachPage` adds the next page for a base that is not page aligned, which wrapped round to page 0, the frame
  buffer. A CSM1 palette is now synced by the blocks it really occupies (64 to 1024 bytes from CBP), a CSM2
  palette by its one row.

With both, a 12x Da Bridge fight makes no readbacks: the GS thread went from about 60% busy to about 33%, "ee waits
on gs" from up to 40% to about 6%, and over 5 minutes 59 of 65 five-second readings were 60.0 fps (the lower ones
were at the fight's start and while full-size screenshots were taken) with one audio underrun.
`PS2X_GPU_CLUTMODE=1` brings back the old box and `=2` the old behaviour for every CLD and format, for comparison.
The blocky, pale far crowd on Da Bridge is the same in all three modes and is the game's own art: low-poly
crowd models with 64 x 64 4-bit skins (bilinear, no mipmaps), which at 1x cover a few pixels each. The same
figures at 1x and in the CPU renderer show the same white tops and raised arms; at 12x their texels are simply
visible. Hi-res images off, sharpening off, and an experiment that left transparent texels out of the bilinear
colour at cut-out edges (with a half-way alpha edge) made no visible difference to them, so nothing was changed.

### Widescreen menus: bars to the screen edges, song box pinned

Two more rules for 2D art in widescreen (bits 64 and 128 of the `PS2X_HUD_SCALE` rule mask, both on by default):

- long pieces (160 px or more) in the top part of the picture that touched the left or right edge of the 4:3
  layout, such as the menu title bars, are continued to the screen edge with their own edge column of texels instead of ending in mid-air;
- the fight HUD is pinned to the screen edges from the first frame of a 3D scene whose upper left and right are
  free of 2D art (a fight) until that 3D scene ends, so a pause menu over the fight leaves it in place; a results
  screen over a 3D backdrop starts with text there and keeps its centred layout;
- a wide box that starts at the left edge in the lower half of the screen (the "now playing" song box), its
  drop shadow and its contents move as one piece to the left screen edge.

Movies and stills are finished 4:3 pictures. On screens wider than 16:9 they are shown as wide as at 16:9, between black
bars.

### Re-made movies (`movies_hd/`, `PS2X_MOVIE_HD`)

A movie can be replaced by an upscaled copy. The runtime fingerprints each movie as it starts (FNV-1a 64 of the
first 262144 bytes fed to the MPEG decoder); if `movies_hd/index.txt` lists that fingerprint
(`<fingerprint> <width> <height> <frames> <file>`), a worker thread decodes the listed H.264 file with libavcodec
and the renderer shows its frame, chosen by the game's own picture counter, in place of the 640x448 one. Sound
and timing stay the game's. `PS2X_MOVIE_HD=0` turns it off.

Making one (needs ffmpeg and [Real-ESRGAN ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN) unpacked in
`tools/realesrgan/`):

    python3 tools/movies/mpc_extract.py disc/INTRO.MPC out.m2v          # video stream, fingerprint, frame count
    # unpack out.m2v to movies_hd/work/INTRO/in/%06d.png with ffmpeg
    tools/movies/upscale_movie.sh INTRO                                 # 4x, on the graphics card
    tools/movies/pack_movie.sh INTRO disc/INTRO.MPC                     # H.264 + index entry

All 93 movies in one go (one at a time, working frames deleted as it goes, safe to stop and restart):

    tools/movies/remake_all.sh            # or: tools/movies/remake_all.sh EABIG T01

Some story cutscenes open with the same shot in all four hero versions, so their first 256 KiB, and with it
their fingerprint, are equal. The stream hash is therefore carried on and looked up every 64 KiB
(`moviehd2_patch.py`), and `tools/movies/index_refine.py` (run by `remake_all.sh`) adds index lines ending in
`refine` for the points where such a group splits. Up to that point the movies are the same pictures; there the
player moves to the right file, starting from the key picture before the current one.

60 fps: `tools/movies/smooth_movie.sh INTRO` (or `smooth_all.sh` for every movie) runs [RIFE](https://github.com/nihui/rife-ncnn-vulkan) over a re-made
movie to add one in-between picture per pair and writes `INTRO.x2.h264`. The game still steps its movie 30 times
a second; for a file with `.x2.` in its name the player shows picture 2N on the first screen refresh of game
picture N and 2N+1 on the second (`moviehd3_patch.py`). Checked on the intro: 16 consecutive screen refreshes
are 16 different pictures with even motion. `PS2X_MOVIE_60=0` (launcher: Extras, 60 fps movies) goes back to 30 fps.

`movies_hd/` is derived from the disc and is not part of this repository.

### Hi-res text and icons (`textures_hd/`, `PS2X_TEX_DUMP`, `PS2X_TEX_HD`)

2D textures (menu font, icons, button prompts, HUD text, portraits) can be replaced by larger versions.

1. Run the game with `PS2X_TEX_DUMP=1` and visit the screens you care about. Every texture drawn is written once
   to `textures_dump/2d/` (drawn without a depth test) or `textures_dump/3d/` as `<w>x<h>_<hash>.png`; the hash
   is of the decoded pixels, so it does not depend on where the game put the texture in memory.
2. `tools/textures/upscale_textures.sh` upscales `textures_dump/2d` 4x into `textures_hd/`. Colour and
   transparency go through Real-ESRGAN separately (most text is plain white with the letter shapes only in the
   transparency channel), each with an 8-pixel repeated-edge border that is cut off again, which stops the
   upscaler drawing a line along letters that touch the edge of their image. The `prep` and `merge` steps need
   ImageMagick; the `ai` step needs the graphics card.
3. On the next start the renderer loads `textures_hd/*_<hash>.png` (2x to 8x the original size) and uses it
   whenever a texture with that hash is drawn: smooth filtering, a 3x3 footprint average when drawn smaller
   than its own size, and no reading across the texture's edge for textures the game samples unfiltered.

Replacements are read from disk and uploaded to the graphics card once, and every texture with that content
then points at the same upload: the game re-sends its textures constantly (a counting score re-sends every digit),
and reading the PNG or uploading 16 times the data on each re-send cost up to 40% of game speed on the results
screen and about 6% in a fight. A 2x, 4x or 8x replacement also carries half-size copies of itself down to the
original size, and a texture drawn smaller than its own size is read from the two nearest copies, blended, so a
fighter across the ring or a crowd member does not shimmer.

3D textures (fighters, ring, crowd) work the same way: `SET=3d tools/textures/upscale_textures.sh` upscales
`textures_dump/3d` with the general-purpose model (`realesrgan-x4plus`), which keeps skin and cloth from looking
painted; 2D art uses the line-art model. Measured at 10x in a fight with 258 replacements (text, HUD, four
fighters, the ring and about twenty crowd members): 60.0 fps, renderer thread at 32-38%.

Only textures that were dumped and upscaled are replaced; everything else is drawn as before.
`PS2X_TEX_HD=0` turns replacements off. `textures_dump/` and `textures_hd/` are derived from the disc and are
not part of this repository.

### Movie audio crackle: the MMI instruction PINTEH (`mmi_pinteh_patch.py`)

Movies with 44.1 kHz sound (the intro, the story cutscenes) had a harsh fizz on top of the music. The game's
mixer converts them to 48 kHz with a SIMD linear resampler (`sub_001E8088`) that pulls the four 16-bit fractions
out of four 16.16 positions with `pinteh $x, $zero, $pos`. The runtime implemented PINTEH (interleave the *even*
halfwords of rt and rs) as a plain high-half unpack, so two of every four output samples were not interpolated
at all and the other two used a neighbour's fraction. PINTH had the same kind of mistake (unused by this game).
Measured against the audio decoded from the disc file: 10 dB too much energy above 16 kHz before, none after,
and the output now matches a clean linear resample (mean error 5 against 74 before, on a signal of about 1700).

### Crash reports (`crash.log`, `crashlog_patch.py`)

If the game dies on a fault (bad memory access, abort, ...) the runtime appends a report to `crash.log` next to
`run.log`: the signal and address, the thread's name, the last guest function called and from where, a native
backtrace and the executable's memory mappings. The addresses resolve with
`addr2line -f -C -e tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner <address>...`. The default action still
runs afterwards. `PS2X_CRASH_TEST=<seconds>` raises a deliberate fault to check the report.

### Memory card: saves no longer "corrupt"

`sceMcRename`'s second argument is the entry's new name, not a path. The stub resolved it from the card root, so the
game's safe-save sequence (`user0N` -> `delete.dat`, `temporary.dat` -> `user0N`) moved the profile out of
`BASLUS-20639GAMEDATA` and the next boot reported broken save data. `mcrename_patch.py` renames in place and logs
open/rename/delete as `[MC]` lines. A card damaged by the old build: move `delete.dat` from the card root back to
`BASLUS-20639GAMEDATA/user00` (and `tmpicon.sys` to `icon.sys`).

### Timing and audio fixes (2026-11-30)

- `cvtws_patch.py`: R5900 `cvt.w.s` truncates toward zero and saturates; the runtime rounded to nearest. Game code
  doing `trunc(x + 0.5)` got double steps (the fight-intro crowd animated at 2x).
- `idleslice_patch.py`: while every EE thread waits, the scheduler now advances in 0.25 ms slices instead of
  sleeping to the next EE deadline, so IOP interrupts reach the EE on time. Before, the EE sound thread's
  ~94 Hz tick arrived up to a frame late, AutoDMA music buffers were refilled late and chunks repeated
  (crackle), and the in-fight crowd ran fast. `PS2X_IDLE_SLICE_US` tunes it (0 = old behaviour).
- `iopsync_patch.py`: IOP time is locked to EE time (RPC handlers no longer push it ahead).
- `spu2sweep_patch.py`: SPU2 voice volume sweeps ramp instead of jumping.

### Math like the PS2's (2026-12-23)

- `eeround_patch.py`: the EE's FPU and VU0 always round toward zero and have no denormals, while the game thread ran with
  the PC's rounding to nearest. The thread now sets both at its start (VU1 already did). `PS2X_EE_ROUND=nearest` brings
  the old rounding back for comparisons. Found in The Punisher, a port made with the same tools, where the player got
  stuck in corners. No visible effect in Def Jam Vendetta is known.
- `double_math_patch.py`: the runtime's `sqrt`, `atan2`, `fabs`, `floor` and other double functions read `$f12` and
  answered in `$f0`, but the PS2 passes a double in `$a0` / `$a1` and returns it in `$v0`, so callers went on with a
  stale `$v0`. In Def Jam Vendetta this hit `0x1A17D0`, which turns the camera's direction into two angles
  (`0x258080` pitch, `0x258084` yaw): both held the direction's -z. The stage code (`0x1A3A58` and 12 others from the
  table at `0x2891C0`) turns the light beams and other flat pieces toward the camera by that yaw, so the beam over the
  Face Club's ring stood 57 degrees off and looked half as wide. It also hit `0x130140`, which scales a vector to
  length 1 and divided by the squared length (no caller found). `PS2X_FLOAT_LIBM=1` brings the old behavior back.

Debug aids added the same day: scripted pad input (`claude_ctl/pad.txt`), screenshots (`PS2X_SHOTS`,
`claude_ctl/shot.txt`), guest call profile (`claude_ctl/prof.txt`), RAM peek, EE timer read rates and
`PS2X_T<n>_SCALE`. Further ad-hoc instrumentation from that session (function hooks and skips, RAM dumps,
SPU2 stems, AutoDMA and SIF DMA traces, `PS2X_EE_CYCLE_SCALE`, `PS2X_IOP_CPI`) was edited in place and has no
script yet; `patches/runtime-snapshot-2026-11-30.patch.gz` is the full `git diff` of the PS2Recomp tree
(base ccc1655) with everything applied (generated game code excluded), as a reference.

Added 2026-12-22 (`fasttest_patch.py`): `PS2X_TEST_DRAW_EVERY=40` makes the CPU renderer draw only 3 of every 40
vertical blanks, and lets the test player see a fight without the GPU renderer. For running several copies of the game
at once on a machine without a graphics card (four copies: about 45 vsyncs a second each instead of 9).

Fixed 2026-12-03, the sound thread returning to pc=0 in fights (`dispatchreentry_patch.py`). The sound thread
(entry 0x1d6c20) runs per-tick callbacks; one, 0x1ceaf8, calls 0x1ceb18, which walks animation/sequence nodes
whose handler 0x1cfdd8 calls 0x1ce110, which calls 0x1ceb18 again (the same chain appears with 0x1cebf0). When
the EE yielded at that inner call, `dispatchGuestBranch` had already set `ctx->pc` to the inner target; every C++
frame unwound, and the outer dispatch of the same function saw `ctx->pc == entryPc`, took it for a stub that had
returned without setting pc, and continued the caller at its fall-through with the inner frame's $sp. The caller
then loaded its return address from the wrong slot (0) and the thread exited ("reached pc=0 from branch_pc=0x1ceb0c
ra=0x0"); the game froze without it. The stub guess now also requires $sp to be unchanged; otherwise the yield
is left to the scheduler. On The Warehouse it fires several times a minute (logged as "[dispatch] nested yield
... kept"): 19 caught in two 10-minute runs of fights there on 2026-12-03, at 60 fps with no audio underruns and no
thread exit. The thread-exit report goes to run.log ("[crash] thread 3 ..."), not crash.log.

Fixed 2026-12-03, over-lit fighter close-ups on The Warehouse (`fpucompare_patch.py`). The intro camera's light
colour is animated by 0x19ed00, which looks up the two keyframes around the current time and interpolates:
t = (time - k0) / (k1 - k0), then f = 1 - t clamped to 0..1 with c.lt.s, and colour = base * f. Two keyframes
share a time, so the division is by zero and gives -0x7fffffff, as on the PS2, and f = 0x7fffffff. The PS2 FPU
has no NaN or infinity, so that is just the largest number and the clamp sets f to 1.0. The runtime compared
with host IEEE rules, where 0x7fffffff is NaN and every compare is false; the clamp never fired, the light
colour stayed at 0x7fffffff, and VU1's FTOI saturated the vertex colours (GS RGBA 0xff, so modulated textures
came out about twice as bright, pale and flat). All C.cond.S compares now map each operand to a sign-magnitude
key (zero and denormals to 0, exponent 255 an ordinary value) and compare the keys; the unordered conditions
never hold. Checked against footage of the PS2 version: the intro and victory close-ups are now tan and shaded, and fights
there still run at 60 fps. Found with three
dev aids that are not in the patch: `vu1satlog_patch.py` (PS2X_VU1_SATLOG=1 with PS2X_VU1_NO_AOT=1: VU1 FTOI
results that saturate, with the instructions before them and every register), `fpuzero_patch.py`
(PS2X_FPU_ZEROLOG=1: EE FPU divisions by zero, by host calling site) and `maxwrite_patch.py`
(PS2X_MAXWRITE_LOG=1: guest stores of 0x7fffffff, by guest pc). `gscaptrigger_patch.py` makes the F2 GS
capture also fire when the number in `claude_ctl/gscap.txt` changes.

### GPU renderer (`PS2X_RENDERER=gpu`)
OpenGL 4.5 GS renderer (`tools/gpu/`, wired in by `gpu_patch.py`). Surfaces hold raw GS pixel words
(r32ui, scaled by `PS2X_GPU_SCALE=1..8`); every fragment runs the GS pixel pipeline (alpha test, DATE,
depth test, blending, FBMSK, formats) inside a fragment-shader interlock, so results are exact and in
primitive order (needs `GL_ARB/NV_fragment_shader_interlock`, e.g. NVIDIA). The GPU draws alone; the CPU
backend still handles transfers, CLUT loads and readbacks, and GPU-drawn pages are written back to local
memory only when something reads them (same-layout aliases are copied GPU-to-GPU). `PS2X_GPU_SHADOW=1`
runs the CPU rasterizer too (F3 switches the shown picture); `PS2X_GPU_TRACE=1` logs surfaces, displays
and write-back reasons. Fights: ~30% of the GS thread at 4x.

AMD on Linux (`ps2xGpuPickDriver`, `amdzink_patch.py`): Mesa's radeonsi has no fragment shader interlock (checked in
26.3.3), but its Vulkan driver has it on GFX9 (Vega) and newer, and zink passes it on. With an AMD card in
`/sys/class/drm`, the game starts itself as `--gpu-probe look` to ask the normal driver, and only if that has no
interlock as `--gpu-probe draw` with `MESA_LOADER_DRIVER_OVERRIDE=zink`. That one builds the renderer's draw program and
checks that 64 overlapping layers reach every pixel in order. If it passes, zink is used for this run; a crash, a wrong
result or 15 seconds without an answer leave the normal driver, and `run.log` says why. `PS2X_ZINK=0` turns it off,
`PS2X_ZINK=1` tries it on any card, also on Mesa's software Vulkan driver, which is how it was tested (with
`LIBGL_ALWAYS_SOFTWARE=1`). Not run on a real AMD card yet.

### Performance work
VU1 interpreter fast paths and ahead-of-time translation of the game's VU1 microcode (`tools/vu1aot`,
verified against the interpreter), sampling profiler (`PS2X_PROFILE=1`), perf log (`PS2X_PERF_LOG=1`).

Key fixes (scripts in `tools/scripts/`, applied by `apply_runtime_patches.sh`):
- Boot/IO: callback stack floor (`patches/0001`), `PS2X_CD_IMAGE` (`0002`), `sceCdCallback` + delayed CD
  completions (`cdcb`, `cddefer*`), memory card new-card result (`mcnewcard`).
- Sound: EE<->IOP SIF command delivery for the EA SND driver (`iopcmd`, `sendcmd*`, `iopimport`).
- Movies: `sceMpegCbNodata` callback run inline on the caller's thread (`mpeginline`; EA's player takes a
  recursive mutex), `sceMpegGetPicture` mbcount clamp (`mpegclamp`), sequence_end feed ends the movie and
  raises sceMpegIsEnd (`mpegend`); `sceMpegCreate` clears that end flag (`mpegcreate`) — every movie after
  the EA logo (intro, credits, story cinematics) used to quit on its first frame.
- Timing: COP0 Count ticks at the EE clock (`cop0count`; MFC0 Count read a frozen value before).
- Graphics: GIF IMAGE transfers continue across PATH3 DMA packets (`path3carry`, striped movie) and across
  VIF1 DIRECT commands (`vifdirect`, garbled small font); field-display auto mode (`fielddisplay*`);
  4:3 presentation with 480-line NTSC crop (`aspect`, `PS2X_ASPECT=4:3|16:9|native`).
- Input: player 1 on port 0, players 2 to 4 on slots 0 to 2 of a multitap on port 1 (`twopads`, `multitap`, 2026-12-22;
  before them port 1 was always empty). The game numbers its pads port * 4 + slot and only reads pad 0 while port 0 has
  no multitap (`sub_001AFF70`). `tools/input/ps2x_players.h` decides whose controller is whose and says why; its checks
  are `tools/test/test_players.cpp`. Players 2 to 4 are connected only while they have a controller (`PS2X_PAD_PORTS=1`
  never, `=2` to `=4` that many always). The press that joins a player is given to the game again once it has set the
  controller up. `PS2X_KEYBOARD_PLAYER=2` gives the keys to player 2 (`keyboardplayer`). `claude_ctl/pad2.txt` to
  `pad4.txt` are `pad.txt` for the other players. 0x79 ID in pressure mode,
  gamepads read via GLFW from any slot with XInput-layout auto-mapping (`glfwpad`, `PS2X_GAMEPAD_DB`).
- UI: the Runtime Debugger is only there with `PS2X_DEBUGGER=1` (then F1 toggles it too; `debugpanel`, `debugkey`).

Debug aids: `PS2X_MPEG_TRACE`, `PS2X_PAD_TRACE`, `PS2X_CD_TRACE`, `PS2X_PERF_LOG`, `PS2X_SEMA_TRACE`,
`PS2X_DUMP_RAM=path`, **F2** = GS capture (`gs_capture.txt` + `gs_vram.bin`), `PS2X_CALL_TRACE=1` (guest
calls after a disc sector is read), `PS2X_AUDIO_DUMP=1` (SPU2 output and host output as WAV),
`PS2X_SPU2_STATS=1` (mix clipping, voices, volumes), `PS2X_TIMER_TRACE=1` (EE timer setup), interrupt
rates on the perf line, `PS2X_MOVIE_RATE_TEST=1` (diagnostic only).

Known issues: two to four players were checked with scripted presses and simulated controllers (2026-12-22), not yet
with real ones. Saving checked 2026-12-02 in Battle mode: a new user is
written to `disc/mc0/BASLUS-20639GAMEDATA/user0N` after its first finished match (not on creation) and loads on
the next start. Fixed earlier: the crowd / DJ speed and the music and
fight audio crackle (2026-11-30 timing and audio fixes; fight audio confirmed by ear 2026-12-02), and the fight HUD
(`zte_patch.py`, TEST.ZTE=0 = no depth test).

## Slowdown notes (slowdowns.log)

`tools/perf/ps2x_slowdown.cpp` (copied into the runtime as `src/lib/ps2_slowdown.cpp`) looks at every second of a fight,
from the first hit until somebody has won, and not while paused. A second with 54 or fewer new pictures, a picture that
stays 100 ms, or the same for the window's own frames is written down with the stage (guest 0x2361D4), the match type
and the settings. The cause is a comparison with that fight's good seconds: time the GS thread waited for the graphics
card, time the EE waited for the GS thread, VU1 work, hi-res pictures read from the disk, vsyncs reached, window frames.
A second is written two seconds later, and not at all if the fight ended by then: the game also stops while it leaves
one. The file is written on its own thread; that thread also asks the driver how busy the card is (`libnvidia-ml.so.1` /
`nvml.dll` loaded at run time, or `gpu_busy_percent` for AMD on Linux), only at a slow second and once per fight for
comparison. At most 40 slow seconds per fight; the file is halved at the start when it is over 200 KB.
`PS2X_SLOWDOWN_LOG=0` switches it off; `PS2X_SLOWDOWN_BELOW=<pictures>` changes the 54, for tests on slow computers. The
software renderer has no notes.

## Windows build (experimental)

Built on Linux with MinGW-w64 (GCC for Windows) in a Fedora distrobox (`djv-win`), work files in
`~/.cache/djv-win`:

- `bash tools/windows/build_windows.sh` compiles the game (`ps2EntryRunner.exe`) and the launcher
  (`DefJamLauncher.exe`) into `release/windows/`, then runs them under Proton as a check (`DJV_WIN_NOTEST=1`
  skips that; `DJV_WIN_CONFIGS` runs several settings in turn; `DJV_WIN_TOOLCHAIN=clang` builds with llvm-mingw).
- `bash tools/windows/package_windows.sh [test]` writes `release/defjam-vendetta-windows-x86_64.zip` with the
  DLLs the programs import (read from their import tables: 14 FFmpeg-related DLLs, no Visual C++ runtime), and
  with `test` unpacks it into a fresh folder, runs the disc setup and starts the game under Proton.

Source changes (`win_patch.py`, nothing changes on Linux): `setenv` / `unsetenv` / `mkdir` mapped to the Windows
CRT; `timeBeginPeriod(1)` (`PS2X_WIN_TIMER=0` skips it); the per-dispatch history is a plain global instead of
`thread_local`, which MinGW emulates; without a console the game writes `run.log` itself. The GPU renderer takes
raylib's window from `glfwGetCurrentContext()` on Windows, since `GetWindowHandle()` is the HWND there. raylib's
`CloseWindow` / `ShowCursor` clash with user32 at link time; the build links raylib's archive first with those
names marked undefined. The settings panel restarts through `_execv`; the launcher does the disc setup itself
(`.iso` only: size check, hard link or copy into `iso/`, ISO9660 extraction into `disc/`), with the Windows file
box in `launcher_win.cpp` (kept apart because `windows.h` clashes with raylib).

Checked 2026-12-02 under Proton Experimental on Bazzite (RTX 4090): disc setup, the GPU renderer, hi-res
images and re-made movies, the launcher and the package all work. Fights run at 50 to 54 vsyncs per second with
audio underruns, against 60 on Linux. Not the cause: timer resolution (54.5 with `timeBeginPeriod(1)`, 53.9
without), the dispatch-history `thread_local` (already a plain global in both of those runs), the GCC runtime's
locks (a Clang / libc++ build was slower, 50.6). The EE waits on
the GS thread about twice as long as on Linux (10 to 14% against 5.5%). Not yet run on real Windows.

## Portable build (the release program)

`bash tools/portable/build_portable.sh`, run on the host, makes the programs that go into the release file. The
normal build links against the build system's glibc, C++ library and FFmpeg (on the current build box: glibc 2.43, FFmpeg 8),
so it runs only on systems that new. The portable build compiles the same source tree in an Ubuntu 22.04
distrobox (`djv-portable`) with GCC 13 from the toolchain PPA, links libstdc++ and libgcc statically, and links a
static FFmpeg 7.1.1 configured with only the MPEG-1/2 and H.264 decoders (hevc is switched on only because 7.1's
H.264 SEI code does not link without it). Result, checked 2026-12-02: both programs need only `libc.so.6` and
`libm.so.6`, newest symbol `GLIBC_2.35`; the game ran 150 s on Bazzite and played the re-made H.264 movies.
The graphics and X11 libraries are opened at run time by GLFW. Work files are in `~/.cache/djv-portable`
(FFmpeg cannot be built in a path with spaces); output is `release/portable/`. Not yet run on any other system.

`bash tools/portable/package_linux.sh` then writes `release/defjam-vendetta-linux-x86_64.tar.gz`: the committed
files plus those two programs at their paths, in a `DefJamVendetta` folder. It stops if the working tree has
uncommitted changes or if the launcher was built with another version number than the source has.

## Iterating
- `project/config.toml` — working config: analyzer output + 1,633 pointer-reached entry points
  (`tools/scripts/find_pointer_entries.py`) + manual stubs (e.g. `sceCdDiskReady@0x001FD8A8`).
- `./rebuild_game.sh` (inside the distrobox) — recompile, sync generated code into the runtime, build.
- `./run_game.sh` — launch on the host (needs the GPU driver); writes `run.log`.
- `./test_gpu.sh [scale]` — rebuild in the distrobox, then run with the GPU renderer and perf log.
- `./claude_runner.sh` — optional helper (run on the host): performs only `build` / `run <s>` /
  `build_run <s>` requests written to `claude_ctl/request.txt`, with `PS2X_*` settings only.

## License
Everything in this repository is licensed under the GNU GPL, version 3 ([LICENSE](../LICENSE)), the license of
PS2Recomp, which `patches/ps2recomp-djv.patch` modifies. No game code, art, sound or video is included.

Def Jam Vendetta is © Electronic Arts / AKI Corporation. This project is not affiliated with or endorsed by them.
You need your own copy of the game disc (SLUS-20639).
