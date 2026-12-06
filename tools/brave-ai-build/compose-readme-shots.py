#!/usr/bin/env python3
"""Composes the README screenshots from capture-ui-shots.sh output.

Input:  /tmp/ui-shots-light/*.png and /tmp/ui-shots-dark/*.png (RGBA captures).
Output: docs/images/agent-spaces/<name>-<light|dark>.webp: the real capture,
rounded, with a soft shadow on a gradient backdrop. Nothing in the capture is
redrawn; the only edit is cutting rows out of window shots (the "default
browser" infobar, and for in-space shots the toolbar, whose address bar shows
the local fixture path) so the README shows the feature, not the test setup.
"""
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "docs", "images", "agent-spaces")

# name -> (capture, rows (in capture pixels) to cut, output width)
SHOTS = {
    "overview": ("overview-no-sidepanel", (229, 345), 1800),
    # The toolbar row (file URL of the fixture page) and the infobar are cut.
    "agent-in-control": ("space-agent-control", (78, 274), 1500),
    "needs-you": ("space-needs-you", (78, 274), 1500),
    "spaces-menu": ("spaces-menu", None, 560),
}
BACKDROP = {
    "light": ((255, 233, 241), (255, 214, 184)),
    "dark": ((26, 16, 36), (66, 26, 72)),
}


def cut_rows(im, rows):
    if not rows:
        return im
    a, b = rows
    w, h = im.size
    out = Image.new("RGBA", (w, h - (b - a)), (0, 0, 0, 0))
    out.paste(im.crop((0, 0, w, a)), (0, 0))
    out.paste(im.crop((0, b, w, h)), (0, a))
    return out


def trim_alpha(im):
    bbox = im.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox()
    return im.crop(bbox) if bbox else im


def gradient(size, c0, c1):
    w, h = size
    base = Image.new("RGB", size, c0)
    top = Image.new("RGB", size, c1)
    mask = Image.linear_gradient("L").resize(size).rotate(0)
    diag = ImageChops.add(
        mask.resize(size), Image.linear_gradient("L").rotate(90).resize(size), scale=2
    )
    return Image.composite(top, base, diag)


def beautify(im, mode, width):
    im = trim_alpha(im)
    ratio = width / im.width
    im = im.resize((width, round(im.height * ratio)), Image.LANCZOS)
    radius = max(14, width // 70)
    mask = Image.new("L", im.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0) + im.size, radius, fill=255)
    mask = ImageChops.multiply(mask, im.getchannel("A"))
    pad = max(40, width // 18)
    canvas_size = (im.width + 2 * pad, im.height + 2 * pad)
    canvas = gradient(canvas_size, *BACKDROP[mode]).convert("RGBA")
    shadow = Image.new("RGBA", canvas_size, (0, 0, 0, 0))
    shadow.paste((0, 0, 0, 120 if mode == "light" else 190), (pad, pad + pad // 4), mask)
    shadow = shadow.filter(ImageFilter.GaussianBlur(pad // 2.2))
    canvas.alpha_composite(shadow)
    canvas.paste(im.convert("RGB"), (pad, pad), mask)
    return canvas.convert("RGB")


def main():
    os.makedirs(OUT, exist_ok=True)
    for mode in ("light", "dark"):
        for name, (capture, rows, width) in SHOTS.items():
            path = f"/tmp/ui-shots-{mode}/{capture}.png"
            if not os.path.exists(path):
                sys.exit(f"missing {path}; run capture-ui-shots.sh first")
            im = cut_rows(Image.open(path).convert("RGBA"), rows)
            beautify(im, mode, width).save(
                os.path.join(OUT, f"{name}-{mode}.webp"), quality=90, method=6
            )
            print("wrote", f"{name}-{mode}.webp")


if __name__ == "__main__":
    main()
