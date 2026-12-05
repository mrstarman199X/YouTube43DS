#!/usr/bin/env python3
"""Prepare the supplied YouTube WebP artwork for AuroraOS.

The modern square image becomes both the 32x32 monochrome fallback and the
AIC1 RGB565 colour Home Menu icon. The older artwork is kept as a PNG app
header banner in the app's data folder.
"""
from pathlib import Path
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "app"
MODERN = ROOT / "YouTube.webp"
OLDER = ROOT / "original youtube.webp"
RESAMPLE = getattr(Image, "Resampling", Image).LANCZOS

def fit_square(image, size):
    return ImageOps.fit(image.convert("RGBA"), (size, size), method=RESAMPLE,
                        centering=(0.5, 0.5))

def main():
    if not MODERN.exists() or not OLDER.exists():
        raise SystemExit("Both supplied WebP files must be present at the repository root.")

    square = fit_square(Image.open(MODERN), 32)
    rows = []
    rgb565 = bytearray()
    for y in range(32):
        row = []
        for x in range(32):
            r, g, b, a = square.getpixel((x, y))
            lum = (r * 299 + g * 587 + b * 114) // 1000
            row.append("#" if a >= 128 and lum >= 128 else ".")
            value = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            rgb565 += bytes((value & 0xFF, value >> 8))
        rows.append("".join(row))
    (APP / "YouTube.icon").write_text("\n".join(rows) + "\n", encoding="ascii")
    (ROOT / "YouTube.aic").write_bytes(b"AIC1" + bytes((0, 0, 0, 0)) + bytes(rgb565))

    old = Image.open(OLDER).convert("RGBA")
    # Preserve the original artwork's aspect ratio and transparency.
    old.thumbnail((480, 180), RESAMPLE)
    canvas = Image.new("RGBA", old.size, (255, 255, 255, 255))
    canvas.alpha_composite(old)
    out = ROOT / "YouTube-data"
    out.mkdir(exist_ok=True)
    canvas.save(out / "banner.png", optimize=True)
    print(f"Prepared AIC1 icon ({len(rgb565)} RGB565 bytes) and {out / 'banner.png'}")

if __name__ == "__main__":
    main()
