#!/usr/bin/env python3
"""Turns the ui snapshots (PBM) into PNGs that look like the OLED: lit pixels
as slightly separated dots on black, scaled up, in a thin bezel.

    oled_png.py [--scale 6] [--color white|blue|yellow] in.pbm... out_dir
"""
import argparse
import os

from PIL import Image, ImageDraw

COLORS = {"white": (235, 240, 255), "blue": (90, 190, 255), "yellow": (255, 220, 60)}


def read_pbm(path):
    with open(path) as f:
        tokens = f.read().split()
    assert tokens[0] == "P1"
    width, height = int(tokens[1]), int(tokens[2])
    bits = "".join(tokens[3:])
    return width, height, [[bits[y * width + x] == "1" for x in range(width)] for y in range(height)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scale", type=int, default=6)
    ap.add_argument("--color", choices=COLORS, default="white")
    ap.add_argument("inputs", nargs="+")
    args = ap.parse_args()
    *inputs, out_dir = args.inputs
    on = COLORS[args.color]
    s = args.scale
    border = 4 * s
    for path in inputs:
        width, height, pixels = read_pbm(path)
        img = Image.new("RGB", (width * s + 2 * border, height * s + 2 * border), (18, 18, 20))
        d = ImageDraw.Draw(img)
        d.rectangle([border - 2, border - 2, border + width * s + 1, border + height * s + 1], fill=(0, 0, 0))
        for y in range(height):
            for x in range(width):
                if pixels[y][x]:
                    x0, y0 = border + x * s, border + y * s
                    d.rectangle([x0, y0, x0 + s - 1, y0 + s - 1], fill=on)
        # A faint grid between pixels, as on the panel itself.
        grid = tuple(int(c * 0.72) for c in on)
        for y in range(height):
            for x in range(width):
                if pixels[y][x]:
                    x0, y0 = border + x * s, border + y * s
                    d.line([x0 + s - 1, y0, x0 + s - 1, y0 + s - 1], fill=grid)
                    d.line([x0, y0 + s - 1, x0 + s - 1, y0 + s - 1], fill=grid)
        out = os.path.join(out_dir, os.path.splitext(os.path.basename(path))[0] + ".png")
        img.save(out)
        print(out)


if __name__ == "__main__":
    main()
