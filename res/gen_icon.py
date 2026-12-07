#!/usr/bin/env python3
"""Generate a high-end studio-grade multi-size app.ico for Lumina."""
import io
import math
import os
import struct
from PIL import Image, ImageDraw, ImageFilter

SIZES = [16, 24, 32, 48, 64, 128, 256]

def superellipse_mask(size: int, margin: float, power: float = 4.6) -> Image.Image:
    """Create a smooth Apple-style continuous squircle mask."""
    mask = Image.new("L", (size, size), 0)
    px = mask.load()
    cx = (size - 1) / 2.0
    cy = (size - 1) / 2.0
    rx = size / 2.0 - margin
    ry = size / 2.0 - margin
    for y in range(size):
        dy = abs((y - cy) / ry)
        if dy > 1.03:
            continue
        dy_p = dy ** power
        for x in range(size):
            dx = abs((x - cx) / rx)
            if dx > 1.03:
                continue
            val = dx ** power + dy_p
            if val <= 0.96:
                px[x, y] = 255
            elif val < 1.04:
                # smooth analytical AA edge
                d = (val ** (1.0 / power) - 1.0) * rx
                a = max(0.0, min(1.0, 0.5 - d))
                px[x, y] = int(round(a * 255))
    return mask

def render_master(s: int = 1024) -> Image.Image:
    cx = cy = s / 2.0
    margin = s * 0.055

    # 1. Deep obsidian-indigo studio backdrop with soft sapphire/aurora bloom
    bg = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    bpx = bg.load()
    for y in range(s):
        ny = y / float(s - 1)
        for x in range(s):
            nx = x / float(s - 1)
            # Base vertical obsidian-indigo gradient
            r = 18 * (1 - ny) + 9 * ny
            g = 23 * (1 - ny) + 12 * ny
            b = 38 * (1 - ny) + 22 * ny

            # Upper-left cool sapphire ambient glow
            d1 = math.hypot(nx - 0.30, ny - 0.24)
            g1 = math.exp(-(d1 * d1) / 0.14)
            r += 26 * g1
            g += 108 * g1
            b += 225 * g1

            # Lower-right subtle indigo-violet reflection
            d2 = math.hypot(nx - 0.76, ny - 0.78)
            g2 = math.exp(-(d2 * d2) / 0.16)
            r += 86 * g2
            g += 58 * g2
            b += 195 * g2

            # Center cyan-blue luminous core glow
            dc = math.hypot(nx - 0.50, ny - 0.50)
            gc = math.exp(-(dc * dc) / 0.055)
            r += 18 * gc
            g += 135 * gc
            b += 245 * gc

            bpx[x, y] = (
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                255,
            )

    # Clip to smooth squircle
    sq_mask = superellipse_mask(s, margin, 4.6)
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    img.paste(bg, (0, 0), sq_mask)

    # 2. Subtle top specular glass sheen + crisp inner rim border
    rim_outer = superellipse_mask(s, margin, 4.6)
    rim_inner = superellipse_mask(s, margin + s * 0.008, 4.6)
    rim_layer = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    rl_px = rim_layer.load()
    ro_px = rim_outer.load()
    ri_px = rim_inner.load()
    for y in range(s):
        ny = y / float(s - 1)
        alpha_scale = max(0.18, 1.0 - ny * 0.78)
        for x in range(s):
            diff = max(0, ro_px[x, y] - ri_px[x, y])
            if diff > 0:
                a = int(diff * 0.34 * alpha_scale)
                rl_px[x, y] = (230, 242, 255, a)
    img = Image.alpha_composite(img, rim_layer)

    # Soft top crescent glass highlight
    sheen = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sheen)
    sd.ellipse([s * 0.06, -s * 0.28, s * 0.94, s * 0.42], fill=(255, 255, 255, 22))
    sheen = sheen.filter(ImageFilter.GaussianBlur(radius=s * 0.035))
    sheen_clipped = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    sheen_clipped.paste(sheen, (0, 0), sq_mask)
    img = Image.alpha_composite(img, sheen_clipped)

    # 3. Refined minimalist viewfinder corner marks (translucent titanium-white, well clear of tally jewel)
    vf = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    vd = ImageDraw.Draw(vf)
    pad = s * 0.178
    arm = s * 0.092
    sw = max(4, int(round(s * 0.020)))
    l, t, r_x, b_y = pad, pad, s - pad, s - pad
    vf_col = (232, 243, 255, 175)

    def draw_corner(pts):
        vd.line(pts, fill=vf_col, width=sw, joint="curve")
        for px, py in pts:
            rr = sw / 2.0
            vd.ellipse([px - rr, py - rr, px + rr, py + rr], fill=vf_col)

    draw_corner([(l, t + arm), (l, t), (l + arm, t)])
    draw_corner([(r_x - arm, t), (r_x, t), (r_x, t + arm)])
    draw_corner([(l, b_y - arm), (l, b_y), (l + arm, b_y)])
    draw_corner([(r_x - arm, b_y), (r_x, b_y), (r_x, b_y - arm)])
    img = Image.alpha_composite(img, vf)

    # 4. Precision optical aperture ring (sleek brushed silver-titanium bezel + soft shadow)
    shadow = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    shd = ImageDraw.Draw(shadow)
    r_outer = s * 0.256
    shd.ellipse([cx - r_outer, cy - r_outer + s * 0.026, cx + r_outer, cy + r_outer + s * 0.026],
                fill=(0, 4, 18, 140))
    shadow = shadow.filter(ImageFilter.GaussianBlur(radius=s * 0.032))
    img = Image.alpha_composite(img, shadow)

    # Metallic outer ring
    ring = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    rpx = ring.load()
    r_ring_in = s * 0.212
    for y in range(int(cy - r_outer - 4), int(cy + r_outer + 4)):
        for x in range(int(cx - r_outer - 4), int(cx + r_outer + 4)):
            d = math.hypot(x - cx, y - cy)
            if r_ring_in - 2 <= d <= r_outer + 2:
                a_out = max(0.0, min(1.0, r_outer - d + 0.8))
                a_in = max(0.0, min(1.0, d - r_ring_in + 0.8))
                a = a_out * a_in
                if a > 0:
                    ang = math.atan2(y - cy, x - cx)
                    lit = 0.5 + 0.5 * math.cos(ang + 2.35)
                    cr = int(170 + 85 * lit)
                    cg = int(192 + 63 * lit)
                    cb = int(224 + 31 * lit)
                    rpx[x, y] = (cr, cg, cb, int(round(a * 248)))
    img = Image.alpha_composite(img, ring)

    # 5. Deep optical sapphire-glass lens interior with cyan-violet light refraction
    lens = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    lpx = lens.load()
    r_lens = s * 0.205
    for y in range(int(cy - r_lens - 3), int(cy + r_lens + 3)):
        for x in range(int(cx - r_lens - 3), int(cx + r_lens + 3)):
            dx = (x - cx) / r_lens
            dy = (y - cy) / r_lens
            d = math.hypot(dx, dy)
            if d <= 1.02:
                aa = max(0.0, min(1.0, (1.0 - d) * r_lens + 0.8))
                base_r = 9 + 16 * (1 - d)
                base_g = 26 + 64 * (1 - d)
                base_b = 68 + 125 * (1 - d)

                d_arc1 = math.hypot(dx - 0.36, dy - 0.38)
                g_arc1 = math.exp(-(d_arc1 * d_arc1) / 0.24)
                base_r += 42 * g_arc1
                base_g += 192 * g_arc1
                base_b += 255 * g_arc1

                d_arc2 = math.hypot(dx + 0.34, dy + 0.34)
                g_arc2 = math.exp(-(d_arc2 * d_arc2) / 0.28)
                base_r += 108 * g_arc2
                base_g += 130 * g_arc2
                base_b += 255 * g_arc2

                pupil = math.exp(-(d * d) / 0.12)
                base_r = base_r * (1 - 0.68 * pupil) + 6 * pupil
                base_g = base_g * (1 - 0.56 * pupil) + 15 * pupil
                base_b = base_b * (1 - 0.42 * pupil) + 42 * pupil

                iris = math.exp(-((d - 0.56) ** 2) / 0.007)
                base_r += 85 * iris
                base_g += 195 * iris
                base_b += 255 * iris

                lpx[x, y] = (
                    max(0, min(255, int(base_r))),
                    max(0, min(255, int(base_g))),
                    max(0, min(255, int(base_b))),
                    int(round(aa * 255)),
                )
    img = Image.alpha_composite(img, lens)

    # 6. Delicate optical glass specular catchlights
    glint = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glint)
    gx1, gy1, gr1 = cx - s * 0.072, cy - s * 0.072, s * 0.029
    gd.ellipse([gx1 - gr1, gy1 - gr1, gx1 + gr1, gy1 + gr1], fill=(255, 255, 255, 225))
    gx2, gy2, gr2 = cx + s * 0.070, cy + s * 0.068, s * 0.014
    gd.ellipse([gx2 - gr2, gy2 - gr2, gx2 + gr2, gy2 + gr2], fill=(175, 238, 255, 195))
    glint_soft = glint.filter(ImageFilter.GaussianBlur(radius=s * 0.009))
    img = Image.alpha_composite(img, glint_soft)
    img = Image.alpha_composite(img, glint)

    # 7. Crisp ruby studio tally jewel tucked cleanly inside upper-right corner (no overlap with bracket)
    jewel = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    jd = ImageDraw.Draw(jewel)
    jx, jy = s * 0.725, s * 0.275
    jr_glow = s * 0.048
    jd.ellipse([jx - jr_glow, jy - jr_glow, jx + jr_glow, jy + jr_glow], fill=(255, 59, 48, 125))
    jewel = jewel.filter(ImageFilter.GaussianBlur(radius=s * 0.020))
    img = Image.alpha_composite(img, jewel)

    jcore = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    jcd = ImageDraw.Draw(jcore)
    jr = s * 0.030
    jcd.ellipse([jx - jr, jy - jr, jx + jr, jy + jr], fill=(255, 69, 58, 255))
    jcd.ellipse([jx - jr * 0.45, jy - jr * 0.55, jx + jr * 0.12, jy + jr * 0.02], fill=(255, 220, 215, 215))
    img = Image.alpha_composite(img, jcore)

    return img

def build_ico(out_path: str):
    master = render_master(1024)
    preview_path = os.path.join(os.path.dirname(out_path), "icon_preview.png")
    master.resize((256, 256), Image.Resampling.LANCZOS).save(preview_path, format="PNG")

    pngs = []
    for sz in SIZES:
        im = master.resize((sz, sz), Image.Resampling.LANCZOS)
        buf = io.BytesIO()
        im.save(buf, format="PNG")
        pngs.append((sz, buf.getvalue()))

    header = struct.pack("<HHH", 0, 1, len(pngs))
    offset = 6 + 16 * len(pngs)
    entries = bytearray()
    payload = bytearray()
    for sz, data in pngs:
        w = 0 if sz >= 256 else sz
        h = 0 if sz >= 256 else sz
        entries += struct.pack("<BBBBHHII", w, h, 0, 0, 1, 32, len(data), offset)
        payload += data
        offset += len(data)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header + entries + payload)

if __name__ == "__main__":
    out = os.path.join(os.path.dirname(__file__), "app.ico")
    build_ico(out)
    print(f"Generated {out} ({os.path.getsize(out)} bytes)")
