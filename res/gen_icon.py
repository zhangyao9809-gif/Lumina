#!/usr/bin/env python3
"""Build multi-size Windows app.ico and preview PNG from res/icon_master.png for Lumina."""
import io
import os
import struct
from PIL import Image, ImageFilter

SIZES = [16, 24, 32, 48, 64, 128, 256]


def write_ico(master: Image.Image, path: str) -> None:
    pngs = []
    for sz in SIZES:
        im = master.resize((sz, sz), Image.LANCZOS)
        # Gentle unsharp mask on small taskbar/tray sizes keeps the glass edges & spark razor-crisp
        if sz <= 32:
            r, g, b, a = im.split()
            rgb = Image.merge("RGB", (r, g, b)).filter(
                ImageFilter.UnsharpMask(radius=0.8, percent=95, threshold=2)
            )
            r2, g2, b2 = rgb.split()
            im = Image.merge("RGBA", (r2, g2, b2, a))
        buf = io.BytesIO()
        im.save(buf, format="PNG", optimize=True)
        pngs.append((sz, buf.getvalue()))

    count = len(pngs)
    header = struct.pack("<HHH", 0, 1, count)
    offset = 6 + 16 * count
    entries = bytearray()
    blobs = bytearray()
    for sz, data in pngs:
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

    master = Image.open(master_path).convert("RGBA")
    write_ico(master, ico_path)
    master.resize((256, 256), Image.LANCZOS).save(preview_path, format="PNG", optimize=True)
    print(f"Generated {ico_path} ({os.path.getsize(ico_path)} bytes)")


if __name__ == "__main__":
    main()
