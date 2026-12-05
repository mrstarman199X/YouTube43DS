#!/usr/bin/env python3
"""Prepare the supplied YouTube icon and Home Menu banner for AuroraOS."""
import binascii
import struct
from pathlib import Path
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "app"
MODERN = ROOT / "YouTube.webp"
OLDER = ROOT / "original youtube.webp"
CREDIT = b"Cracko298\x00\x02\x98"
RESAMPLE = getattr(Image, "Resampling", Image).LANCZOS


def fit_square(image, size):
    return ImageOps.fit(image.convert("RGBA"), (size, size), method=RESAMPLE,
                        centering=(0.5, 0.5))


def make_icon():
    square = fit_square(Image.open(MODERN), 32)
    rows = []
    rgb565 = bytearray()
    for y in range(32):
        row = []
        for x in range(32):
            red, green, blue, alpha = square.getpixel((x, y))
            lum = (red * 299 + green * 587 + blue * 114) // 1000
            row.append("#" if alpha >= 128 and lum >= 128 else ".")
            value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
            rgb565 += bytes((value & 0xFF, value >> 8))
        rows.append("".join(row))
    (APP / "YouTube.icon").write_text("\n".join(rows) + "\n", encoding="ascii")
    (ROOT / "YouTube.aic").write_bytes(
        b"AIC1" + bytes((0, 0, 0, 0)) + bytes(rgb565)
    )


def tag(name, payload):
    return name + struct.pack("<I", len(payload)) + payload


def make_banner():
    image = Image.open(OLDER).convert("RGBA")
    image.thumbnail((400, 240), RESAMPLE)
    canvas = Image.new("RGBA", image.size, (255, 255, 255, 255))
    canvas.alpha_composite(image)
    width, height = canvas.size
    x, y = (400 - width) // 2, (240 - height) // 2

    pixels = bytearray()
    for red, green, blue, alpha in canvas.getdata():
        value = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        pixels += struct.pack("<H", value)

    texture = struct.pack("<HHB", width, height, 0) + pixels
    imag = struct.pack("<BhhH", 0, x, y, 256) + texture
    view = struct.pack("<7eHHB", 0.0, 0.0, 5.0, 0.0, 0.0, 0.0, 45.0,
                       0x0000, 0x0000, 1)
    body = tag(b"VIEW", view) + tag(b"NODE", b"\x00") + tag(b"IMAG", imag)
    first = 32
    size = first + len(body)
    header = b"BNR" + bytes((3,)) + CREDIT + struct.pack("<IHHII", size, 3, 0, first, 0)
    checksum = binascii.crc32(b"Cracko298")
    checksum = binascii.crc32(header[:28], checksum)
    checksum = binascii.crc32(bytes(4), checksum)
    checksum = binascii.crc32(body, checksum) & 0xFFFFFFFF
    header = header[:28] + struct.pack("<I", checksum)
    (ROOT / "YouTube.bnr").write_bytes(header + body)


def main():
    if not MODERN.exists() or not OLDER.exists():
        raise SystemExit("The supplied YouTube artwork is missing.")
    make_icon()
    make_banner()
    print("Prepared YouTube Home Menu icon and banner.")


if __name__ == "__main__":
    main()
