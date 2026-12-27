"""pixeler - downscale images and prune color bands for retro styling."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from PIL import Image, ImageOps


def _load(path: str | Path) -> Image.Image:
    img = Image.open(path)
    img.load()
    return img


def _save(img: Image.Image, output: str | Path, fmt: str | None, quality: int) -> None:
    out = Path(output)
    out.parent.mkdir(parents=True, exist_ok=True)
    save_kwargs: dict = {}
    if fmt:
        save_kwargs["format"] = fmt
    if quality is not None and fmt in ("JPEG", "WEBP", None):
        save_kwargs["quality"] = quality
    img.save(out, **save_kwargs)


def cmd_downscale(args: argparse.Namespace) -> int:
    img = _load(args.input)

    if args.width and args.height:
        size = (args.width, args.height)
    elif args.scale:
        size = (max(1, int(img.width * args.scale)), max(1, int(img.height * args.scale)))
    elif args.width:
        size = (args.width, int(img.height * args.width / img.width))
    elif args.height:
        size = (int(img.width * args.height / img.height), args.height)
    else:
        print("error: provide --scale or --width/--height", file=sys.stderr)
        return 1

    resample = Image.Resampling.NEAREST if args.nearest else Image.Resampling.LANCZOS
    img = img.resize(size, resample)

    _save(img, args.output, args.format, args.quality)
    print(f"saved {args.output} ({size[0]}x{size[1]})")
    return 0


def cmd_colors(args: argparse.Namespace) -> int:
    img = _load(args.input)

    mode = img.mode
    if mode not in ("RGB", "RGBA", "L", "P"):
        img = img.convert("RGB")
        mode = "RGB"

    if args.grayscale:
        img = ImageOps.grayscale(img)
        mode = "L"

    colors = max(1, args.colors)
    if args.dither:
        img = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    else:
        img = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)

    if mode == "RGBA" and img.mode == "P":
        img = img.convert("RGBA")
    elif mode == "RGB" and img.mode == "P":
        img = img.convert("RGB")

    _save(img, args.output, args.format, args.quality)
    print(f"saved {args.output} ({colors} colors)")
    return 0


def cmd_retro(args: argparse.Namespace) -> int:
    img = _load(args.input)

    if args.scale:
        size = (max(1, int(img.width * args.scale)), max(1, int(img.height * args.scale)))
    elif args.width and args.height:
        size = (args.width, args.height)
    elif args.width:
        size = (args.width, int(img.height * args.width / img.width))
    elif args.height:
        size = (int(img.width * args.height / img.height), args.height)
    else:
        size = (max(1, img.width // 2), max(1, img.height // 2))

    resample = Image.Resampling.NEAREST
    img = img.resize(size, resample)

    colors = max(1, args.colors)
    if args.grayscale:
        img = ImageOps.grayscale(img)

    if args.dither:
        img = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    else:
        img = img.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)

    if img.mode == "P":
        img = img.convert("RGBA" if "A" in _load(args.input).mode else "RGB")

    _save(img, args.output, args.format, args.quality)
    print(f"saved {args.output} ({size[0]}x{size[1]}, {colors} colors)")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="pixeler", description="Downscale and prune color bands for retro styling.")
    sub = parser.add_subparsers(dest="command", required=True)

    def add_common(p: argparse.ArgumentParser) -> None:
        p.add_argument("input", help="input image path")
        p.add_argument("-o", "--output", default="out.png", help="output path (default: out.png)")
        p.add_argument("--format", choices=["PNG", "JPEG", "WEBP", "BMP", "GIF"], help="output format")
        p.add_argument("-q", "--quality", type=int, default=85, help="quality for lossy formats (default: 85)")

    p_down = sub.add_parser("downscale", help="downscale an image")
    add_common(p_down)
    p_down.add_argument("-s", "--scale", type=float, help="scale factor (e.g. 0.5)")
    p_down.add_argument("--width", type=int, help="target width")
    p_down.add_argument("--height", type=int, help="target height")
    p_down.add_argument("--nearest", action="store_true", help="use nearest-neighbor resampling (pixelated look)")
    p_down.set_defaults(func=cmd_downscale)

    p_col = sub.add_parser("colors", help="reduce the number of colors")
    add_common(p_col)
    p_col.add_argument("-c", "--colors", type=int, default=16, help="number of colors to keep (default: 16)")
    p_col.add_argument("--dither", action="store_true", help="apply Floyd-Steinberg dithering")
    p_col.add_argument("--no-dither", dest="dither", action="store_false", help="disable dithering")
    p_col.set_defaults(dither=True, func=cmd_colors)
    p_col.add_argument("--grayscale", action="store_true", help="convert to grayscale first")

    p_retro = sub.add_parser("retro", help="downscale + prune colors for a retro look")
    add_common(p_retro)
    p_retro.add_argument("-s", "--scale", type=float, default=0.5, help="scale factor (default: 0.5)")
    p_retro.add_argument("--width", type=int, help="target width")
    p_retro.add_argument("--height", type=int, help="target height")
    p_retro.add_argument("-c", "--colors", type=int, default=16, help="number of colors to keep (default: 16)")
    p_retro.add_argument("--dither", action="store_true", help="apply Floyd-Steinberg dithering")
    p_retro.add_argument("--no-dither", dest="dither", action="store_false", help="disable dithering")
    p_retro.set_defaults(dither=True, func=cmd_retro)
    p_retro.add_argument("--grayscale", action="store_true", help="convert to grayscale first")

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
