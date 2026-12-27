<p align="center">
  <img src="assets/pixeler_logo.png" width="110" alt="pixeler logo" />
</p>

<h1 align="center">pixeler</h1>

<p align="center">
  C99 retro image, GIF, and video processor with CLI, TUI, and GUI.<br/>
  Builds with GCC or MSVC using two vendored single-file <code>stb</code> headers.
</p>

## GUI preview

`pixeler_gui.exe` opens a rounded, frameless Win32 window with a draggable top bar, animated pixel aquarium (click to feed), custom cursors, and the same processing options as the CLI.

<p align="center">
  <img src="examples/gui_preview.png" width="900" alt="pixeler tablet GUI preview" />
</p>

## Before and after

Sample inputs are in `examples/inputs/` and generated outputs are in `examples/outputs/`.

### Stone head (`stone_head_sea.jpg`)

| Original | Acid Lime · Bayer 4×4 Duotone | Vaporwave · Bayer 4×4 + CRT |
| :---: | :---: | :---: |
| <img src="examples/inputs/stone_head_sea.jpg" width="280" alt="Original stone head" /> | <img src="examples/outputs/stone_head_acid_bayer4.png" width="280" alt="Acid Lime Bayer 4x4" /> | <img src="examples/outputs/stone_head_vaporwave_crt.png" width="280" alt="Vaporwave CRT" /> |

```bash
pixeler.exe retro examples/inputs/stone_head_sea.jpg --width 368 --height 252 --preset acid --dither-mode bayer4 --duotone --contrast 25 -o examples/outputs/stone_head_acid_bayer4.png
pixeler.exe retro examples/inputs/stone_head_sea.jpg --width 368 --height 252 --preset vaporwave --dither-mode bayer4 --scanlines 65 --vignette 45 --contrast 15 -o examples/outputs/stone_head_vaporwave_crt.png
```

### Character (`dancing_sponge.jpg`)

| Original | Game Boy · Bayer 4×4 | Cyberpunk · VHS Glitch + RGB Shift |
| :---: | :---: | :---: |
| <img src="examples/inputs/dancing_sponge.jpg" width="250" alt="Original dancing sponge" /> | <img src="examples/outputs/dancing_sponge_gameboy.png" width="250" alt="Game Boy Bayer 4x4" /> | <img src="examples/outputs/dancing_sponge_vhs_glitch.png" width="250" alt="Cyberpunk VHS glitch" /> |

```bash
pixeler.exe retro examples/inputs/dancing_sponge.jpg --width 260 --height 270 --preset gameboy --dither-mode bayer4 --duotone --contrast 20 -o examples/outputs/dancing_sponge_gameboy.png
pixeler.exe retro examples/inputs/dancing_sponge.jpg --width 309 --height 320 --preset cyberpunk --dither-mode bayer4 --glitch 55 --rgb-shift 3 --scanlines 55 -o examples/outputs/dancing_sponge_vhs_glitch.png
```

### Animated GIF (`orb_hands_loop.gif`, 45 frames)

| Original | Vaporwave + CRT Scanlines | Acid Lime · Bayer 4×4 Duotone |
| :---: | :---: | :---: |
| <img src="examples/inputs/orb_hands_loop.gif" width="280" alt="Original orb loop GIF" /> | <img src="examples/outputs/orb_hands_vaporwave.gif" width="280" alt="Vaporwave orb loop GIF" /> | <img src="examples/outputs/orb_hands_acid_bayer4.gif" width="280" alt="Acid Lime orb loop GIF" /> |

```bash
pixeler.exe retro examples/inputs/orb_hands_loop.gif --width 320 --height 240 --preset vaporwave --dither-mode bayer4 --scanlines 50 -o examples/outputs/orb_hands_vaporwave.gif
pixeler.exe retro examples/inputs/orb_hands_loop.gif --width 320 --height 240 --preset acid --dither-mode bayer4 --duotone --contrast 20 -o examples/outputs/orb_hands_acid_bayer4.gif
```

## Features

- Static images (PNG, JPG, BMP, TGA), animated GIF input and output preserving frame delays, loop count, disposal, and transparency, and video input (MP4, MOV, WEBM) through `ffmpeg`.
- Uniform RGB quantization, custom `#HEX` palettes using redmean nearest-color matching with a 16K lookup cache, an eyedropper in the GUI, and 17 built-in presets (`acid`, `acid4`, `amber`, `phosphor`, `8bit`, `16bit`, `gba`, `snes`, `gameboy`, `pico8`, `c64`, `cga`, `bw`, `gray4`, `sepia`, `vaporwave`, `cyberpunk`).
- Dithering modes (`floyd`, `bayer2`, `bayer4`, `bayer8`, `atkinson`), `--duotone` luminance mapping, and post-processing flags for pixel size, contrast, scanlines, vignette, horizontal RGB shift, and glitch tear bars.
- Terminal playback (`play`) with six render styles (`blocks`, `braille`, `ascii`, `shades`, `matrix`, `edge`), monochrome tint, speed control, and GIF recording (`r`).
- Split-pane terminal editor (`tui`) with brush, eraser, eyedropper, undo/redo, live FX sliders, palette swatches, file save, and HTML export.
- Self-contained offline HTML5 CRT player export (`html`).
- Click-through Windows fullscreen filter (`overlay`) with capture exclusion and global hotkeys (`Ctrl+Alt+P/D/S/G/Up/Down/Q`).
- 1-to-1 UDP video calls (`call`, `PXC1` protocol) that work over LAN or Tailscale. Outgoing frames are always pixelated and quantized before leaving the sender.
- Win32 desktop GUI (`pixeler_gui.exe`) with drag and drop, animated GIF playback, and the same options as the CLI.

## Project structure

```text
pixeler/
├── src/         # C99 core, CLI, TUI, GUI, mascot bitmap & stb headers
├── assets/      # logo, Windows icon & resource script
├── examples/    # GUI preview + sample inputs & outputs
├── legacy/      # original Python prototype
└── build.bat    # builds pixeler.exe and pixeler_gui.exe
```

## Build

Run `build.bat` (uses MinGW `gcc` if found, otherwise MSVC), or build manually. `stb_image.h` and `stb_image_write.h` are already included in `src/`.

GCC / MinGW:
```bash
windres assets/pixeler.rc -O coff -o pixeler_res.o
gcc -O2 -Wall -Wextra -std=c99 -Isrc src/pixeler.c src/pixeler_core.c -o pixeler.exe -lm -lgdi32 -luser32 -lws2_32
gcc -O2 -Wall -Wextra -std=c99 -Isrc src/pixeler_gui.c src/pixeler_core.c pixeler_res.o -o pixeler_gui.exe -lm -mwindows -lgdi32 -lcomdlg32 -lcomctl32 -lshell32 -lmsimg32
```

MSVC:
```cmd
rc /nologo /fo pixeler.res assets\pixeler.rc
cl /O2 /Isrc src\pixeler.c src\pixeler_core.c /Fe:pixeler.exe user32.lib gdi32.lib ws2_32.lib
cl /O2 /Isrc src\pixeler_gui.c src\pixeler_core.c pixeler.res /Fe:pixeler_gui.exe user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib msimg32.lib
```

`ffmpeg` on `PATH` is required only for `video`, `webcam`, and MP4 playback.

## CLI usage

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

## Outputs

Generated files are written to `output/` by default (created automatically and gitignored). The original Python prototype is kept in `legacy/`.

## License

MIT. See [LICENSE](LICENSE). The vendored `stb_image.h` and `stb_image_write.h` headers in `src/` remain under their original public domain / MIT terms.
