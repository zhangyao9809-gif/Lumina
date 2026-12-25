#!/usr/bin/env python3
"""Build Windows-native multi-size app.ico (32bpp DIB for <=48px, PNG above) from res/icon_master.png,
or from icon_small.png for 16 and 24 px. Both pictures are drawn by src/art.cpp; to refresh them after a change:
  release/LuminaTest.exe --render-ui <dir>  &&  python res/gen_icon.py <dir>"""
import io
import os
import struct
import sys
from PIL import Image, ImageFilter

SIZES = [16, 24, 32, 48, 64, 128, 256]


def encode_dib_ico_entry(im: Image.Image) -> bytes:
    """Encode a 32bpp RGBA image as a Windows ICO DIB (BITMAPINFOHEADER + bottom-up BGRA + AND mask)."""
    w, h = im.size
    rgba = im.convert("RGBA")
    px = rgba.load()

    # XOR bitmap: bottom-up 32bpp BGRA
    xor_rows = bytearray()
    # AND mask: bottom-up 1bpp padded to 32-bit (4-byte) stride per row
    and_stride = ((w + 31) // 32) * 4
    and_rows = bytearray()

    for y in range(h - 1, -1, -1):
        and_row = bytearray(and_stride)
        for x in range(w):
            r, g, b, a = px[x, y]
            # Unpremultiplied BGRA (Windows ICO standard); zero RGB where fully transparent
            if a == 0:
                xor_rows += b"\x00\x00\x00\x00"
                and_row[x // 8] |= 1 << (7 - (x % 8))
            else:
                xor_rows += bytes((b, g, r, a))
        and_rows += and_row

    bi_size = 40
    bi_width = w
    bi_height = h * 2  # XOR + AND
    bi_planes = 1
    bi_bitcount = 32
    bi_compression = 0  # BI_RGB
    bi_sizeimage = len(xor_rows) + len(and_rows)
    header = struct.pack(
        "<IIIHHIIIIII",
        bi_size, bi_width, bi_height, bi_planes, bi_bitcount,
        bi_compression, bi_sizeimage, 0, 0, 0, 0,
    )
    return header + xor_rows + and_rows


def write_ico(master: Image.Image, small: Image.Image, path: str) -> None:
    frames = []
    for sz in SIZES:
        im = (small if sz <= 24 else master).resize((sz, sz), Image.LANCZOS)
        # Gentle sharpening on small tray/taskbar sizes
        if sz <= 32:
            r, g, b, a = im.split()
            rgb = Image.merge("RGB", (r, g, b)).filter(
                ImageFilter.UnsharpMask(radius=0.8, percent=35, threshold=2)
            )
            r2, g2, b2 = rgb.split()
            im = Image.merge("RGBA", (r2, g2, b2, a))
        if sz >= 64:  # PNG entries are fine since Vista and far smaller
            buf = io.BytesIO()
            im.save(buf, format="PNG", optimize=True)
            frames.append((sz, buf.getvalue()))
        else:
            frames.append((sz, encode_dib_ico_entry(im)))

    count = len(frames)
    header = struct.pack("<HHH", 0, 1, count)
    offset = 6 + 16 * count
    entries = bytearray()
    blobs = bytearray()
    for sz, data in frames:
        wb = 0 if sz >= 256 else sz
        hb = 0 if sz >= 256 else sz
        entries += struct.pack("<BBBBHHII", wb, hb, 0, 0, 1, 32, len(data), offset)
        blobs += data
        offset += len(data)

    with open(path, "wb") as f:
        f.write(header)
        f.write(entries)
        f.write(blobs)


def main() -> None:
    res_dir = os.path.dirname(os.path.abspath(__file__))
    master_path = os.path.join(res_dir, "icon_master.png")
    ico_path = os.path.join(res_dir, "app.ico")
    preview_path = os.path.join(res_dir, "icon_preview.png")

    small_path = os.path.join(res_dir, "icon_small.png")
    if len(sys.argv) > 1:
        for name, png in (("icon_master", master_path), ("icon_small", small_path)):
            with open(os.path.join(sys.argv[1], name + ".bgra"), "rb") as f:
                Image.frombytes("RGBA", (512, 512), f.read(), "raw", "BGRA").save(png, optimize=True)

    master = Image.open(master_path).convert("RGBA")
    write_ico(master, Image.open(small_path).convert("RGBA"), ico_path)
    master.resize((256, 256), Image.LANCZOS).save(preview_path, format="PNG", optimize=True)
    print(f"Generated {ico_path} ({os.path.getsize(ico_path)} bytes)")


if __name__ == "__main__":
    main()
