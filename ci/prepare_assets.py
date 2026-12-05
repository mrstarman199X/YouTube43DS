#!/usr/bin/env python3
"""Prepare the supplied modern YouTube artwork for the AuroraOS Home Menu icon."""
from pathlib import Path
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "app"
MODERN = ROOT / "YouTube.webp"
RESAMPLE = getattr(Image, "Resampling", Image).LANCZOS


def fit_square(image, size):
    return ImageOps.fit(image.convert("RGBA"), (size, size), method=RESAMPLE,
                        centering=(0.5, 0.5))


def main():
    if not MODERN.exists():
        raise SystemExit("The supplied YouTube.webp artwork is missing.")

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
    (ROOT / "YouTube.aic").write_bytes(
        b"AIC1" + bytes((0, 0, 0, 0)) + bytes(rgb565)
    )
    print("Prepared YouTube Home Menu icon.")


if __name__ == "__main__":
    main()
