# Pixeler TODO

## Call (`pixeler call`)
- [ ] Add live microphone/speaker audio streaming (via `ffmpeg` or native WinMM/WASAPI)
- [ ] Add lightweight frame compression (e.g. palette-index + RLE / 2-bit packed) to reduce UDP bandwidth
- [ ] Optional room-code relay / signaling server (for zero-install calls without Tailscale)
- [ ] Multi-peer grid layout (more than 2 participants)

## Nice-to-Have Extras
- [x] Update `pixeler_gui.exe` with full feature parity (all dither modes, CRT/VHS/FX sliders, HTML export, terminal style previews, video input, one-click launchers for Terminal Play / Webcam / Live Display Filter / Retro Call)
- [ ] Install & test Tailscale on both PCs (`winget install Tailscale.Tailscale`) for encrypted internet calls
- [ ] Auto-extract N dominant colors from an image into the custom palette
- [ ] Before/after split comparison slider in the Win32 GUI
- [ ] Sprite sheet PNG export from animated GIFs
- [ ] Save/load custom palettes (`.hex` / `.pal`)

## TUI Image Editor (`pixeler tui`)
- [x] Full-screen interactive terminal editor built on the existing ANSI true-color renderer (`blocks`, `braille`, `ascii`, `shades`, `matrix`, `edge`)
- [x] Split-pane layout: sidebar with tool, mode, palette swatches, dither, FX bars, brush color & undo/redo + live canvas
- [x] Keyboard editing (`Tab` tool, Arrows/`HJKL` move, `Space` paint/erase/eyedropper, `p`/`d`/`s`/`g`/`r`/`v`/`c`/`o`/`z`/`y`/`w`/`e`/`q`)
- [ ] Optional terminal mouse support (`ENABLE_MOUSE_INPUT` / SGR `\x1b[<...M`) + interactive `#HEX` input modal
