# pixeler (C)

Downscale images and prune color bandwidth for a retro style. No Python, no dependencies — just a C compiler.

* Animated GIF input and output (all frames, delays, loop, transparency, disposal)
* Static PNG, JPG, BMP, TGA support
* Shared C core (`pixeler_core.c`) used by both CLI and GUI
* Live Win32 GUI (`pixeler_gui.exe`) with buttons, sliders, animation playback and drag & drop
* Smooth box-filter downscale by default, nearest-neighbor with `--nearest`

## Get stb headers (single-file, no install)

Download these two files into this folder:

* https://raw.githubusercontent.com/nothings/stb/master/stb_image.h
* https://raw.githubusercontent.com/nothings/stb/master/stb_image_write.h

## Build

Run `build.bat` (uses gcc/MinGW if available, otherwise MSVC). Or manually:

**gcc / mingw:**
```bash
gcc -O2 -Wall -Wextra -std=c99 pixeler.c pixeler_core.c -o pixeler.exe -lm
gcc -O2 -Wall -Wextra -std=c99 pixeler_gui.c pixeler_core.c -o pixeler_gui.exe -lm -mwindows -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -lmsimg32
```

**MSVC:**
```cmd
cl /O2 pixeler.c pixeler_core.c /Fe:pixeler.exe
cl /O2 pixeler_gui.c pixeler_core.c /Fe:pixeler_gui.exe user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib msimg32.lib
```

## Usage

```bash
# downscale only (smooth box filter)
pixeler.exe downscale photo.png --scale 0.5 -o output/small.png

# pixelated nearest-neighbor downscale
pixeler.exe downscale photo.png --scale 0.5 --nearest -o output/small.png

# downscale to exact size
pixeler.exe downscale photo.png --width 320 --height 240 -o output/small.png

# prune color bandwidth (levels per channel; 2 => 8 colors, 3 => 27, 4 => 64)
pixeler.exe colors photo.png -c 2 -o output/retro.png

# retro: downscale + prune colors (pixelated nearest-neighbor)
pixeler.exe retro photo.png --scale 0.3 -c 3 -o output/retro.png

# animated GIF -> animated GIF (keeps every frame, delay and loop)
pixeler.exe retro animation.gif --scale 0.5 -c 4 -o output/animation_retro.gif

# animated GIF -> single PNG frame
pixeler.exe retro animation.gif --scale 0.5 -c 4 --frame 10 -o output/frame10.png

# custom palette (any number of hex colors; perceptual nearest-color match)
pixeler.exe colors photo.png --palette "#0f380f,#306230,#8bac0f,#9bbc0f" -o output/gb.png

# preset palette (8bit, 16bit, gba, snes, gameboy, pico8, c64, cga, bw, gray4, sepia, vaporwave, cyberpunk)
pixeler.exe --list-presets
pixeler.exe retro photo.png --scale 0.5 --preset gba --dither -o output/gba.png
pixeler.exe retro animation.gif --scale 0.5 --preset snes -o output/snes.gif

# play an animated GIF right in your true-color terminal (default 30% scale)
# styles: blocks (default), braille (2x4 dots/cell!), ascii, shades, matrix, edge
pixeler.exe play animation.gif --scale 0.3
pixeler.exe play animation.gif --scale 0.4 --style braille
pixeler.exe play animation.gif --scale 0.3 --style matrix --preset cyberpunk
pixeler.exe play animation.gif --scale 0.3 --style edge --mono
pixeler.exe play animation.gif --scale 0.3 --preset acid --dither-mode bayer4 --scanlines
# live keys while playing: 1-6/m style, p preset, d dither, s CRT, n mono, r record GIF, i HUD, Space pause, +/- speed, q quit

# ordered cross-hatch dithering (Bayer 2x2 / 4x4 / 8x8) & Atkinson + retro FX
pixeler.exe retro photo.png --scale 0.4 --preset acid --dither-mode bayer4 --contrast 25 -o output/acid.png
pixeler.exe retro photo.png --scale 0.4 --preset snes --dither-mode atkinson --scanlines --rgb-shift 2 --glitch 50 --vignette -o output/vhs.png

# standalone offline HTML5 CRT player export (zero external deps)
pixeler.exe html animation.gif --scale 0.5 --preset acid --dither-mode bayer4 --scanlines -o output/player.html

# video (MP4/MOV/WEBM) via ffmpeg -> GIF / HTML / live terminal
pixeler.exe video clip.mp4 --fps 12 --width 240 --preset gba --dither-mode bayer4 -o output/clip.gif
pixeler.exe play clip.mp4 --style matrix --preset cyberpunk

# live webcam mirror in terminal (auto-detects Windows DirectShow camera via ffmpeg)
pixeler.exe webcam --style edge --mono
pixeler.exe webcam --style blocks --preset acid --dither-mode bayer4

# live click-through Windows display filter overlay (excluded from capture to avoid feedback)
pixeler.exe overlay --preset acid --dither-mode bayer4 --pixel-size 3 --scanlines
# global hotkeys: Ctrl+Alt+P palette | Ctrl+Alt+D dither | Ctrl+Alt+S CRT | Ctrl+Alt+G glitch | Ctrl+Alt+Up/Down size | Ctrl+Alt+Q quit

# peer-to-peer retro terminal video call (UDP; works over Tailscale encrypted!)
# raw webcam video is NEVER sent — only pixelated/quantized frames leave your PC
# friend A (listener, auto-replies to first caller):
pixeler.exe call --port 5555 --preset gba --dither-mode bayer4
# friend B (caller — accepts Tailscale 100.x.y.z IP or MagicDNS hostname):
pixeler.exe call --peer friend-pc:5555 --port 5555 --preset acid --dither-mode bayer4 --style blocks
# solo loopback test (no webcam or 2nd PC needed):
pixeler.exe call --peer 127.0.0.1:5556 --port 5555 --source clip.gif --preset acid --dither-mode bayer4
# live call keys: 1-6/m mode | p palette | d dither | s CRT | n mono | v toggle PiP | q quit
```

Output directories are created automatically. GIF output caps at 6 levels per channel
(216 colors + 1 transparent index) in uniform mode, or up to 255/256 colors in custom
palette mode. Animated input keeps all frames; a `.gif` output path writes an animated
GIF, any other output format writes the selected frame.

## GUI

Run `pixeler_gui.exe` (optionally pass an image path, or drag & drop a file onto it):

* **Open Image... / Save Output...** dialogs (GIF, PNG, BMP, JPG)
* **Mode**: Retro (resize + colors), Downscale only, Colors only
* **Scale** and **Colors** sliders with debounced live preview
* **Custom palette**: add any number of colors via **+ Add Color**, **#HEX** entry, or **Pick Pixel** (eyedropper sampling the original image); load presets (**8-bit / NES**, **16-bit**, **GBA**, **SNES**, **Game Boy**, **Pico-8**, **C64**, etc.); click a swatch to edit or right-click to remove; optional **Floyd-Steinberg dithering**
* Animated GIF playback in the preview (pause with the checkbox)
* Default output path is `output\<name>_retro.<gif|png>` next to the exe
* **Show Output in Folder** reveals the last saved file

## Options

Common: `-o/--output`, `--scale`, `--width`, `--height`, `--frame`, `-c/--colors`, `--palette`, `--preset`, `--dither`

* `downscale` — resize by scale/width/height; `--nearest` forces a pixelated look
* `colors` — quantize RGB channels to N levels (no resize)
* `retro` — nearest downscale + quantize in one step

## Commands

* `downscale` — resize by scale/width/height
* `colors` — quantize RGB channels to N levels
* `retro` — downscale + quantize in one step

## Outputs

Generated files are written to `output/` (created automatically and gitignored by default).

The original Python CLI (`pixeler.py`) is still included for compatibility.
