<p align="center">
  <img src="assets/pixeler_logo.png" width="110" alt="pixeler logo" />
</p>

<h1 align="center">pixeler</h1>

<p align="center">
  A tiny C99 tool for retro pixel art, dithering, glitch effects, and live terminal rendering.<br/>
  No Python, no heavy runtimes — just a C compiler and two single-file <code>stb</code> headers.
</p>

---

## GUI Preview (`pixeler_gui.exe`)

Custom-shaped transparent pixel-art tablet window with a draggable Logo #5 handlebar, a live interactive fish aquarium (click to feed), custom pixel cursors, segmented sliders, and full feature parity with the CLI:

<p align="center">
  <img src="examples/gui_preview.png" width="900" alt="pixeler tablet GUI preview" />
</p>

---

## Before & After

All sample inputs live in `examples/inputs/` and outputs in `examples/outputs/`.

### 1. Surreal Sea Statue (`stone_head_sea.jpg`)

| Original | Acid Lime · Bayer 4×4 Duotone | Vaporwave · Bayer 4×4 + CRT |
| :---: | :---: | :---: |
| <img src="examples/inputs/stone_head_sea.jpg" width="280" alt="Original stone head" /> | <img src="examples/outputs/stone_head_acid_bayer4.png" width="280" alt="Acid Lime Bayer 4x4" /> | <img src="examples/outputs/stone_head_vaporwave_crt.png" width="280" alt="Vaporwave CRT" /> |

```bash
pixeler.exe retro examples/inputs/stone_head_sea.jpg --width 368 --height 252 --preset acid --dither-mode bayer4 --duotone --contrast 25 -o examples/outputs/stone_head_acid_bayer4.png
pixeler.exe retro examples/inputs/stone_head_sea.jpg --width 368 --height 252 --preset vaporwave --dither-mode bayer4 --scanlines 65 --vignette 45 --contrast 15 -o examples/outputs/stone_head_vaporwave_crt.png
```

### 2. Retro 3D Character (`dancing_sponge.jpg`)

| Original | Game Boy · Bayer 4×4 | Cyberpunk · VHS Glitch + RGB Shift |
| :---: | :---: | :---: |
| <img src="examples/inputs/dancing_sponge.jpg" width="250" alt="Original dancing sponge" /> | <img src="examples/outputs/dancing_sponge_gameboy.png" width="250" alt="Game Boy Bayer 4x4" /> | <img src="examples/outputs/dancing_sponge_vhs_glitch.png" width="250" alt="Cyberpunk VHS glitch" /> |

```bash
pixeler.exe retro examples/inputs/dancing_sponge.jpg --width 260 --height 270 --preset gameboy --dither-mode bayer4 --duotone --contrast 20 -o examples/outputs/dancing_sponge_gameboy.png
pixeler.exe retro examples/inputs/dancing_sponge.jpg --width 309 --height 320 --preset cyberpunk --dither-mode bayer4 --glitch 55 --rgb-shift 3 --scanlines 55 -o examples/outputs/dancing_sponge_vhs_glitch.png
```

### 3. Animated GIF (`orb_hands_loop.gif` · 45 frames)

| Original | Vaporwave + CRT Scanlines | Acid Lime · Bayer 4×4 Duotone |
| :---: | :---: | :---: |
| <img src="examples/inputs/orb_hands_loop.gif" width="280" alt="Original orb loop GIF" /> | <img src="examples/outputs/orb_hands_vaporwave.gif" width="280" alt="Vaporwave orb loop GIF" /> | <img src="examples/outputs/orb_hands_acid_bayer4.gif" width="280" alt="Acid Lime orb loop GIF" /> |

```bash
pixeler.exe retro examples/inputs/orb_hands_loop.gif --width 320 --height 240 --preset vaporwave --dither-mode bayer4 --scanlines 50 -o examples/outputs/orb_hands_vaporwave.gif
pixeler.exe retro examples/inputs/orb_hands_loop.gif --width 320 --height 240 --preset acid --dither-mode bayer4 --duotone --contrast 20 -o examples/outputs/orb_hands_acid_bayer4.gif
```

---

## Features

- **Image, GIF & Video Engine (`pixeler_core.c`)**: Static PNG/JPG/BMP/TGA, animated GIF input & output (all frames, delays, loop, disposal, transparency), and MP4/MOV/WEBM via `ffmpeg`
- **Custom Palettes & 17 Presets**: Any number of `#HEX` colors with perceptual (redmean) nearest-color matching, eyedropper, and presets (`acid`, `acid4`, `amber`, `phosphor`, `8bit`, `16bit`, `gba`, `snes`, `gameboy`, `pico8`, `c64`, `cga`, `bw`, `gray4`, `sepia`, `vaporwave`, `cyberpunk`)
- **Dithering & Retro FX**: `floyd`, `bayer2`, `bayer4`, `bayer8`, `atkinson`, `--duotone` luminance mapping, chunky `--pixel-size`, `--contrast`, `--scanlines`, `--vignette`, `--rgb-shift`, and `--glitch` VHS tear bars
- **True-Color Terminal Playback (`play`)**: 6 live styles (`blocks`, `braille`, `ascii`, `shades`, `matrix`, `edge`), monochrome tint, speed control, and live GIF recording (`r`)
- **Interactive Terminal Image Editor (`tui`)**: Split-pane pixel canvas with brush, eraser, eyedropper, undo/redo, live FX bars, swatches, save, and HTML5 export
- **Offline HTML5 CRT Player (`html`)**: Single self-contained player file with zero external dependencies
- **Live Display Filter (`overlay`)**: Click-through Windows fullscreen overlay with global hotkeys (`Ctrl+Alt+P/D/S/G/Up/Down/Q`) and capture exclusion
- **Privacy-First P2P Terminal Video Call (`call`)**: 1-to-1 UDP (`PXC1`) calls over Tailscale/LAN — raw webcam video is never sent; only pixelated/quantized frames leave your PC
- **Custom Pixel-Art Tablet GUI (`pixeler_gui.exe`)**: Drag & drop, live GIF playback, full CLI parity, custom pixel cursors, and a living pixel fish aquarium

---

## Project Structure

```text
pixeler/
├── src/         # C99 core, CLI, TUI, GUI, mascot bitmap & stb headers
├── assets/      # logo, Windows icon & resource script
├── examples/    # GUI preview + sample inputs & outputs
├── legacy/      # original Python prototype
└── build.bat    # builds pixeler.exe and pixeler_gui.exe
```

---

## Build

Run `build.bat` (auto-detects MinGW `gcc` or MSVC). Or manually:

**gcc / MinGW:**
```bash
windres assets/pixeler.rc -O coff -o pixeler_res.o
gcc -O2 -Wall -Wextra -std=c99 -Isrc src/pixeler.c src/pixeler_core.c -o pixeler.exe -lm -lgdi32 -luser32 -lws2_32
gcc -O2 -Wall -Wextra -std=c99 -Isrc src/pixeler_gui.c src/pixeler_core.c pixeler_res.o -o pixeler_gui.exe -lm -mwindows -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -lmsimg32
```

**MSVC:**
```cmd
rc /nologo /fo pixeler.res assets\pixeler.rc
cl /O2 /Isrc src\pixeler.c src\pixeler_core.c /Fe:pixeler.exe user32.lib gdi32.lib ws2_32.lib
cl /O2 /Isrc src\pixeler_gui.c src\pixeler_core.c pixeler.res /Fe:pixeler_gui.exe user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib msimg32.lib
```

Both `stb_image.h` and `stb_image_write.h` are already included in `src/`.

---

## CLI Usage

```bash
# downscale only (smooth box filter; add --nearest for crisp pixels)
pixeler.exe downscale examples/inputs/stone_head_sea.jpg --scale 0.5 -o output/small.png

# uniform color quantization (levels per channel: 2 => 8 colors, 4 => 64)
pixeler.exe colors examples/inputs/stone_head_sea.jpg -c 3 -o output/colors.png

# retro preset + ordered cross-hatch dithering + FX
pixeler.exe retro examples/inputs/stone_head_sea.jpg --scale 0.5 --preset acid --dither-mode bayer4 --duotone --contrast 25 -o output/acid.png
pixeler.exe retro examples/inputs/dancing_sponge.jpg --scale 0.5 --preset cyberpunk --glitch 55 --rgb-shift 3 --scanlines 55 -o output/vhs.png

# custom hex palette & preset list
pixeler.exe --list-presets
pixeler.exe colors examples/inputs/stone_head_sea.jpg --palette "#0f380f,#306230,#8bac0f,#9bbc0f" -o output/gb.png

# play GIF / image / MP4 in true-color terminal
pixeler.exe play examples/inputs/orb_hands_loop.gif --scale 0.3 --style blocks
pixeler.exe play examples/inputs/orb_hands_loop.gif --scale 0.4 --style braille --preset acid --dither-mode bayer4
# live keys: 1-6/m style | p preset | d dither | s CRT | n mono | r record GIF | i HUD | Space pause | +/- speed | q quit

# interactive terminal image editor
pixeler.exe tui examples/inputs/stone_head_sea.jpg --preset acid --dither-mode bayer4

# standalone offline HTML5 CRT player
pixeler.exe html examples/inputs/orb_hands_loop.gif --scale 0.5 --preset vaporwave --dither-mode bayer4 --scanlines -o output/player.html

# video (MP4/MOV/WEBM) via ffmpeg -> GIF / HTML / live terminal
pixeler.exe video clip.mp4 --fps 12 --width 240 --preset gba --dither-mode bayer4 -o output/clip.gif

# live webcam mirror in terminal (Windows DirectShow via ffmpeg)
pixeler.exe webcam --style edge --mono

# live click-through Windows display filter overlay
pixeler.exe overlay --preset acid --dither-mode bayer4 --pixel-size 3 --scanlines
# global hotkeys: Ctrl+Alt+P palette | D dither | S CRT | G glitch | Up/Down size | Q quit

# P2P pixelated-only terminal video call (UDP; works over Tailscale)
pixeler.exe call --port 5555 --preset gba --dither-mode bayer4
pixeler.exe call --peer friend-pc:5555 --port 5555 --preset acid --dither-mode bayer4 --style blocks
# solo loopback test (no webcam or 2nd PC needed):
pixeler.exe call --peer 127.0.0.1:5556 --port 5555 --source examples/inputs/orb_hands_loop.gif --preset acid --dither-mode bayer4
# live keys: 1-6/m style | p palette | d dither | s CRT | n mono | v PiP | q quit
```

---

## Outputs

Generated files are written to `output/` by default (auto-created and gitignored).

The original Python prototype is kept in `legacy/` for compatibility.
