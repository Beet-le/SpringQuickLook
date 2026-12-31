#!/usr/bin/env python3
"""Generate the SpringQuickLook application and tray icons.

Design (minimal iOS style, black & white):
  * App icon : dark squircle tile + white magnifier glyph (circle lens with a
    geometric "S", a handle at the lower right and a small "quick" sparkle at
    the upper right).  Matches the hand-drawn sketch and reads as quick look.
  * Tray icon: the same glyph as a transparent monochrome line icon so the
    panel can show the black or white variant depending on the theme.

Outputs:
  Qt  (resources/)         : app.ico, app.png, app_black.ico, app_white.ico,
                             app_black_16.ico, app_white_16.ico
  C#  (SpringQuickLook/Resources/): same files plus app_16.ico,
                             app_black.png, app_white.png, app_dark.ico,
                             app_light.ico, app.svg, app.svgz,
                             app_dark.svg, app_light.svg
  repo root                : QLPlugin.ico
  NuGet (SpringQuickLook.Common/): app.png (512px package icon)

Requires Pillow.  Run:  python scripts/gen-icons.py
"""
import gzip
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
RES = os.path.normpath(os.path.join(HERE, "..", "resources"))
NET_RES = os.path.join(ROOT, "SpringQuickLook", "Resources")
COMMON_RES = os.path.join(ROOT, "SpringQuickLook.Common")

ICO_SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def squircle_points(cx, cy, half, n=5.0, steps=1440):
    pts = []
    for i in range(steps):
        t = 2 * math.pi * i / steps
        c, s = math.cos(t), math.sin(t)
        x = math.copysign(abs(c) ** (2.0 / n), c)
        y = math.copysign(abs(s) ** (2.0 / n), s)
        pts.append((cx + x * half, cy + y * half))
    return pts


def s_curve_points(cx, cy, w, h, sample=260):
    """Geometric S built from two elliptical bowls (same visual weight)."""
    rx = 0.40 * w
    ry = 0.25 * h
    pts = []
    top_cy = cy - 0.25 * h
    bot_cy = cy + 0.25 * h
    a0, a1 = math.radians(-20), math.radians(-270)
    for i in range(sample):
        a = a0 + (a1 - a0) * i / (sample - 1)
        pts.append((cx + rx * math.cos(a), top_cy + ry * math.sin(a)))
    b0, b1 = math.radians(-90), math.radians(160)
    for i in range(sample):
        a = b0 + (b1 - b0) * i / (sample - 1)
        pts.append((cx + rx * math.cos(a), bot_cy + ry * math.sin(a)))
    return pts


def draw_round_line(d, p1, p2, width, fill=255):
    w = max(1, int(round(width)))
    d.line([p1, p2], fill=fill, width=w)
    r = w / 2.0
    for px, py in (p1, p2):
        d.ellipse([px - r, py - r, px + r, py + r], fill=fill)


def draw_round_path(d, pts, width, fill=255):
    w = max(1, int(round(width)))
    d.line(pts, fill=fill, width=w, joint="curve")
    r = w / 2.0
    # Stamp a disc at every sample so the thick stroke keeps a perfectly
    # smooth outline (PIL's line joints otherwise scallop on dense curves).
    for px, py in pts:
        d.ellipse([px - r, py - r, px + r, py + r], fill=fill)


# Glyph geometry on a 1024x1024 design grid.
GLYPH = dict(
    cx=492, cy=500,          # lens center (shifted up-left to balance handle)
    r=292, circle_w=54,      # lens radius and stroke
    s_w=326, s_h=302, s_w_stroke=54,
    handle_angle=47,         # degrees, lower right
    handle_in=26, handle_out=140, handle_w=60,
    sparkle_x=738, sparkle_y=276, sparkle_r=60,
)


def scale_glyph(opt, scale, center=(512, 512), dx=0, dy=0):
    def tx(v, c):
        return (v - c) * scale + c
    out = dict(opt)
    out["cx"] = tx(opt["cx"], center[0]) + dx
    out["cy"] = tx(opt["cy"], center[1]) + dy
    for k in ("r", "circle_w", "s_w", "s_h", "s_w_stroke",
              "handle_in", "handle_out", "handle_w",
              "sparkle_r"):
        out[k] = opt[k] * scale
    out["sparkle_x"] = tx(opt["sparkle_x"], center[0]) + dx
    out["sparkle_y"] = tx(opt["sparkle_y"], center[1]) + dy
    return out


def glyph_mask(size, opt, ss=1, bold=1.0, sparkle=True):
    """Monochrome glyph stroke mask (L, 255 = ink)."""
    S = int(round(size * ss))
    k = S / 1024.0
    cx, cy = opt["cx"] * k, opt["cy"] * k
    r = opt["r"] * k
    mask = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(mask)

    # lens ring
    ow = opt["circle_w"] * k * bold
    outer = Image.new("L", (S, S), 0)
    inner = Image.new("L", (S, S), 0)
    ImageDraw.Draw(outer).ellipse(
        [cx - r - ow / 2, cy - r - ow / 2, cx + r + ow / 2, cy + r + ow / 2], fill=255)
    ImageDraw.Draw(inner).ellipse(
        [cx - r + ow / 2, cy - r + ow / 2, cx + r - ow / 2, cy + r - ow / 2], fill=255)
    ring = ImageChops.subtract(outer, inner)
    mask = ImageChops.lighter(mask, ring)
    d = ImageDraw.Draw(mask)

    # S
    pts = s_curve_points(cx, cy, opt["s_w"] * k, opt["s_h"] * k)
    draw_round_path(d, pts, opt["s_w_stroke"] * k * bold)

    # magnifier handle (radial, lower right)
    ang = math.radians(opt["handle_angle"])
    ux, uy = math.cos(ang), math.sin(ang)
    p1 = (cx + (r - opt["handle_in"] * k) * ux, cy + (r - opt["handle_in"] * k) * uy)
    p2 = (cx + (r + opt["handle_out"] * k) * ux, cy + (r + opt["handle_out"] * k) * uy)
    draw_round_line(d, p1, p2, opt["handle_w"] * k * bold)

    # 4-point sparkle (concave star), upper right
    if sparkle:
        sx = opt["sparkle_x"] * k
        sy = opt["sparkle_y"] * k
        sr = opt["sparkle_r"] * k * bold
        star = []
        for i in range(721):
            a = 2 * math.pi * i / 720
            c, s = math.cos(a), math.sin(a)
            x = math.copysign(abs(c) ** 4, c)
            y = math.copysign(abs(s) ** 4, s)
            star.append((sx + x * sr, sy + y * sr))
        d.polygon(star, fill=255)

    return mask


def render_tile(opt, size=1024, ss=3, bold=1.0):
    """Dark squircle tile with white glyph."""
    S = size * ss
    k = S / 1024.0
    sq = Image.new("L", (S, S), 0)
    ImageDraw.Draw(sq).polygon(squircle_points(S / 2, S / 2, S / 2 * 0.995), fill=255)

    grad = Image.linear_gradient("L").resize((S, S), Image.Resampling.BICUBIC)
    base = ImageOps.colorize(grad, (34, 36, 42), (7, 8, 10)).convert("RGBA")

    # soft sheen from the top-left for a subtle iOS glass feel
    light = Image.new("L", (S, S), 0)
    ImageDraw.Draw(light).ellipse([-S * 0.35, -S * 0.5, S * 0.8, S * 0.5], fill=110)
    light = light.filter(ImageFilter.GaussianBlur(S * 0.16))
    white = Image.new("RGBA", (S, S), (255, 255, 255, 255))
    base = Image.composite(white, base, light.point(lambda v: int(v * 0.10)))
    base.putalpha(sq)

    # faint inner rim highlight
    inset = 10 * k
    outer = Image.new("L", (S, S), 0)
    inner = Image.new("L", (S, S), 0)
    ImageDraw.Draw(outer).polygon(
        squircle_points(S / 2, S / 2, S / 2 * 0.995 - inset), fill=255)
    ImageDraw.Draw(inner).polygon(
        squircle_points(S / 2, S / 2, S / 2 * 0.995 - inset - 8 * k), fill=255)
    rim = ImageChops.subtract(outer, inner).point(lambda v: int(v * 46 / 255))
    rim_layer = Image.new("RGBA", (S, S), (255, 255, 255, 0))
    rim_layer.putalpha(rim)
    base = Image.alpha_composite(base, rim_layer)

    gm = glyph_mask(size, opt, ss, bold=bold)
    glyph_layer = Image.new("RGBA", (S, S), (255, 255, 255, 0))
    glyph_layer.putalpha(gm)
    out = Image.alpha_composite(base, glyph_layer)
    return out.resize((size, size), Image.Resampling.LANCZOS)


def render_mono(opt, color, size=1024, ss=3, bold=1.0, sparkle=True):
    """Transparent line-icon variant for trays / small monochrome uses."""
    S = size * ss
    gm = glyph_mask(size, opt, ss, bold=bold, sparkle=sparkle)
    layer = Image.new("RGBA", (S, S), color + (0,))
    layer.putalpha(gm)
    return layer.resize((size, size), Image.Resampling.LANCZOS)


def save_ico(path, master, extra_frames=None):
    extra = extra_frames or {}
    sizes = [(s, s) for s in ICO_SIZES]
    frames = [master.resize((256, 256), Image.Resampling.LANCZOS)]
    for s in ICO_SIZES:
        if s == 256:
            continue
        if s in extra:
            frames.append(extra[s])
        else:
            frames.append(master.resize((s, s), Image.Resampling.LANCZOS))
    frames[0].save(path, format="ICO", sizes=sizes, append_images=frames[1:])


def make_preview(tile, black, white, path):
    W, H = 1120, 760
    sheet = Image.new("RGB", (W, H), (245, 246, 249))
    d = ImageDraw.Draw(sheet)
    # left: large app icon on light and dark strips
    for i, bg in enumerate(((244, 245, 248), (22, 24, 29))):
        d.rectangle([24, 24 + i * 356, 384, 356 + i * 356], fill=bg)
        big = tile.resize((288, 288), Image.Resampling.LANCZOS)
        sheet.paste(big, (60, 46 + i * 356), big)
    # sizes row
    x = 420
    for s in (128, 96, 64, 48, 32, 24, 16):
        ic = tile.resize((s, s), Image.Resampling.LANCZOS)
        sheet.paste(ic, (x, 36), ic)
        x += s + 18
    # tray black on light
    d.rectangle([400, 200, W - 24, 390], fill=(246, 247, 250))
    x = 420
    for s in (64, 48, 32, 24, 16):
        ic = black.resize((s, s), Image.Resampling.LANCZOS)
        sheet.paste(ic, (x, 240 + (64 - s) // 2), ic)
        x += s + 26
    d.text((420, 360), "tray black (light panel)", fill=(110, 110, 115))
    # tray white on dark
    d.rectangle([400, 400, W - 24, 590], fill=(26, 28, 33))
    x = 420
    for s in (64, 48, 32, 24, 16):
        ic = white.resize((s, s), Image.Resampling.LANCZOS)
        sheet.paste(ic, (x, 440 + (64 - s) // 2), ic)
        x += s + 26
    d.text((420, 560), "tray white (dark panel)", fill=(160, 160, 168))
    # magnified 16/24 small icons
    d.rectangle([400, 610, W - 24, 736], fill=(244, 245, 248))
    x = 420
    for s in (16, 24):
        up = tile.resize((s, s), Image.Resampling.LANCZOS).resize(
            (s * 5, s * 5), Image.Resampling.NEAREST)
        sheet.paste(up, (x, 616), up)
        x += s * 5 + 24
    for s in (16, 24):
        up = black.resize((s, s), Image.Resampling.LANCZOS).resize(
            (s * 5, s * 5), Image.Resampling.NEAREST)
        sheet.paste(up, (x, 616), up)
        x += s * 5 + 24
    sheet.save(path)


def _num(v):
    return f"{v:.2f}".rstrip("0").rstrip(".")


def _points_attr(pts):
    return " ".join(f"{_num(x)},{_num(y)}" for x, y in pts)


def _squircle_path_d(cx, cy, half, n=5.0, steps=360):
    pts = squircle_points(cx, cy, half, n, steps)
    return "M" + "L".join(f"{_num(x)} {_num(y)}" for x, y in pts) + "Z"


def svg_glyph_elements(opt, color, sparkle=True):
    """Same glyph as glyph_mask(), expressed as SVG elements."""
    cx, cy = opt["cx"], opt["cy"]
    r = opt["r"]
    parts = [
        f'<circle cx="{_num(cx)}" cy="{_num(cy)}" r="{_num(r)}" fill="none" '
        f'stroke="{color}" stroke-width="{_num(opt["circle_w"])}"/>',
    ]
    pts = s_curve_points(cx, cy, opt["s_w"], opt["s_h"], sample=120)
    d = "M" + "L".join(f"{_num(x)} {_num(y)}" for x, y in pts)
    parts.append(
        f'<path d="{d}" fill="none" stroke="{color}" '
        f'stroke-width="{_num(opt["s_w_stroke"])}" '
        f'stroke-linecap="round" stroke-linejoin="round"/>')
    ang = math.radians(opt["handle_angle"])
    ux, uy = math.cos(ang), math.sin(ang)
    p1 = (cx + (r - opt["handle_in"]) * ux, cy + (r - opt["handle_in"]) * uy)
    p2 = (cx + (r + opt["handle_out"]) * ux, cy + (r + opt["handle_out"]) * uy)
    parts.append(
        f'<line x1="{_num(p1[0])}" y1="{_num(p1[1])}" '
        f'x2="{_num(p2[0])}" y2="{_num(p2[1])}" stroke="{color}" '
        f'stroke-width="{_num(opt["handle_w"])}" stroke-linecap="round"/>')
    if sparkle:
        sx, sy, sr = opt["sparkle_x"], opt["sparkle_y"], opt["sparkle_r"]
        star = []
        for i in range(96):
            a = 2 * math.pi * i / 96
            c, s = math.cos(a), math.sin(a)
            x = math.copysign(abs(c) ** 4, c)
            y = math.copysign(abs(s) ** 4, s)
            star.append((sx + x * sr, sy + y * sr))
        parts.append(
            f'<polygon points="{_points_attr(star)}" fill="{color}"/>')
    return parts


def svg_tile(opt):
    """Vector version of render_tile(): dark squircle tile with white glyph."""
    S = 1024
    sq = _squircle_path_d(S / 2, S / 2, S / 2 * 0.995)
    inset = 10
    rim = _squircle_path_d(S / 2, S / 2, S / 2 * 0.995 - inset)
    glyph = "\n    ".join(svg_glyph_elements(opt, "#ffffff"))
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {S} {S}">
  <defs>
    <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#22242a"/>
      <stop offset="1" stop-color="#07080a"/>
    </linearGradient>
    <radialGradient id="sheen" cx="0.3" cy="0.1" r="0.85">
      <stop offset="0" stop-color="#ffffff" stop-opacity="0.10"/>
      <stop offset="1" stop-color="#ffffff" stop-opacity="0"/>
    </radialGradient>
  </defs>
  <path d="{sq}" fill="url(#bg)"/>
  <path d="{sq}" fill="url(#sheen)"/>
  <path d="{rim}" fill="none" stroke="#ffffff" stroke-opacity="0.18" stroke-width="8"/>
  <g>
    {glyph}
  </g>
</svg>
'''


def svg_mono(opt, color):
    """Vector version of render_mono(): transparent monochrome line icon."""
    glyph = "\n    ".join(svg_glyph_elements(opt, color))
    return f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024">
  <g>
    {glyph}
  </g>
</svg>
'''


def main():
    os.makedirs(RES, exist_ok=True)
    os.makedirs(NET_RES, exist_ok=True)
    # Tile glyph scaled up (fills the tile) so it stays bold in the taskbar.
    tile_opt = scale_glyph(GLYPH, 1.16, dx=14)
    tile = render_tile(tile_opt, size=1024, ss=3)
    tile16 = render_tile(tile_opt, size=16, ss=8, bold=1.25)
    tile20 = render_tile(tile_opt, size=20, ss=8, bold=1.15)

    # Tray line glyph fills nearly the whole canvas (no tiny icon in panels).
    tray_base = dict(GLYPH, handle_out=118)
    tray_opt = scale_glyph(tray_base, 1.38)
    black = render_mono(tray_opt, (0, 0, 0), size=1024, ss=3)
    white = render_mono(tray_opt, (255, 255, 255), size=1024, ss=3)
    black16 = render_mono(tray_opt, (0, 0, 0), size=16, ss=8, bold=1.4, sparkle=False)
    white16 = render_mono(tray_opt, (255, 255, 255), size=16, ss=8, bold=1.4, sparkle=False)
    black20 = render_mono(tray_opt, (0, 0, 0), size=20, ss=8, bold=1.25, sparkle=False)
    white20 = render_mono(tray_opt, (255, 255, 255), size=20, ss=8, bold=1.25, sparkle=False)

    # main app icon (+ QLPlugin.ico for the .qlplugin file association and the
    # legacy app_dark/app_light aliases that used to hold the same artwork)
    tile_frames = {16: tile16, 20: tile20}
    for out_dir in (RES, NET_RES):
        save_ico(os.path.join(out_dir, "app.ico"), tile, tile_frames)
        tile.resize((256, 256), Image.Resampling.LANCZOS).save(
            os.path.join(out_dir, "app.png"))
        # tray icons
        save_ico(os.path.join(out_dir, "app_black.ico"), black, {16: black16, 20: black20})
        save_ico(os.path.join(out_dir, "app_white.ico"), white, {16: white16, 20: white20})
        black16.save(os.path.join(out_dir, "app_black_16.ico"), format="ICO",
                     sizes=[(16, 16)])
        white16.save(os.path.join(out_dir, "app_white_16.ico"), format="ICO",
                     sizes=[(16, 16)])

    save_ico(os.path.join(ROOT, "QLPlugin.ico"), tile, tile_frames)
    save_ico(os.path.join(NET_RES, "app_dark.ico"), tile, tile_frames)
    save_ico(os.path.join(NET_RES, "app_light.ico"), tile, tile_frames)
    tile16.save(os.path.join(NET_RES, "app_16.ico"), format="ICO",
                sizes=[(16, 16)])
    black.resize((256, 256), Image.Resampling.LANCZOS).save(
        os.path.join(NET_RES, "app_black.png"))
    white.resize((256, 256), Image.Resampling.LANCZOS).save(
        os.path.join(NET_RES, "app_white.png"))
    tile.resize((512, 512), Image.Resampling.LANCZOS).save(
        os.path.join(COMMON_RES, "app.png"))

    # vector sources (app.svgz is the gzipped app.svg)
    app_svg = svg_tile(tile_opt)
    with open(os.path.join(NET_RES, "app.svg"), "w", encoding="utf-8", newline="\n") as f:
        f.write(app_svg)
    with open(os.path.join(NET_RES, "app.svgz"), "wb") as f:
        f.write(gzip.compress(app_svg.encode("utf-8"), compresslevel=9, mtime=0))
    with open(os.path.join(NET_RES, "app_dark.svg"), "w", encoding="utf-8", newline="\n") as f:
        f.write(svg_mono(tray_opt, "#ffffff"))
    with open(os.path.join(NET_RES, "app_light.svg"), "w", encoding="utf-8", newline="\n") as f:
        f.write(svg_mono(tray_opt, "#000000"))

    if "--preview" in sys.argv:
        idx = sys.argv.index("--preview")
        out = sys.argv[idx + 1] if len(sys.argv) > idx + 1 else os.path.join(HERE, "icon-preview.png")
        make_preview(tile, black, white, out)
        print("preview:", out)
    print("icons written to", RES, "and", NET_RES)


if __name__ == "__main__":
    main()
