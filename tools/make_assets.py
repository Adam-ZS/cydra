#!/usr/bin/env python3
"""Generate Cydra's README and release artwork with Pillow.

Everything is drawn from primitives so the assets stay reproducible and
license-clean. Run from the repo root:

    python3 tools/make_assets.py
"""

from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
DOCS.mkdir(exist_ok=True)

BG = "#060A07"
PANEL = "#0C130D"
PANEL2 = "#101A12"
GRID = "#122016"
GREEN = "#35E07A"
GREEN_DIM = "#1E7A45"
AMBER = "#F5A623"
TEXT = "#D7E4DA"
MUTED = "#7C8F82"

MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
MONO_B = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
SANS = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
SANS_B = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"


def font(path, size):
    return ImageFont.truetype(path, size)


def grid(draw, w, h, step=40, color=GRID):
    for x in range(0, w, step):
        draw.line([(x, 0), (x, h)], fill=color, width=1)
    for y in range(0, h, step):
        draw.line([(0, y), (w, y)], fill=color, width=1)


def lens(draw, cx, cy, r, color=GREEN, dim=GREEN_DIM):
    draw.ellipse([cx - r, cy - r, cx + r, cy + r], outline=color, width=max(2, r // 10))
    draw.ellipse(
        [cx - r // 2, cy - r // 2, cx + r // 2, cy + r // 2],
        outline=dim,
        width=max(1, r // 14),
    )
    draw.line([cx - r - r // 4, cy, cx + r + r // 4, cy], fill=dim, width=max(1, r // 14))
    draw.line([cx, cy - r - r // 4, cx, cy + r + r // 4], fill=dim, width=max(1, r // 14))
    draw.ellipse([cx - r // 10, cy - r // 10, cx + r // 10, cy + r // 10], fill=AMBER)


def banner(path, w, h, title_size, tag_size):
    img = Image.new("RGB", (w, h), BG)
    d = ImageDraw.Draw(img)
    grid(d, w, h)

    # soft green glow behind the wordmark
    glow = Image.new("RGB", (w, h), BG)
    gd = ImageDraw.Draw(glow)
    gd.ellipse([-w // 6, h // 2 - h // 2, w // 2, h // 2 + h // 2], fill="#0B2416")
    img = Image.blend(img, glow, 0.55)
    d = ImageDraw.Draw(img)
    grid(d, w, h)

    margin = int(w * 0.075)
    d.text((margin, int(h * 0.2)), "CYDRA", font=font(MONO_B, title_size), fill=GREEN)
    d.line(
        [(margin, int(h * 0.2) + title_size + 12), (margin + title_size * 3, int(h * 0.2) + title_size + 12)],
        fill=GREEN_DIM,
        width=3,
    )
    d.text(
        (margin, int(h * 0.2) + title_size + 28),
        "FIELD LENS",
        font=font(MONO_B, tag_size),
        fill=AMBER,
    )
    d.text(
        (margin, int(h * 0.2) + title_size + 28 + tag_size + 16),
        "Wireless assessment console  ·  touch diagnostics  ·  tiny games",
        font=font(SANS, int(tag_size * 0.62)),
        fill=TEXT,
    )
    d.text(
        (margin, h - int(h * 0.13)),
        "ESP32 CHEAP YELLOW DISPLAY  /  OPEN SOURCE  /  EDUCATIONAL USE",
        font=font(MONO, int(tag_size * 0.38)),
        fill=MUTED,
    )
    lens(d, int(w * 0.82), int(h * 0.46), int(h * 0.23))
    img.save(path, optimize=True)


def screen_base(w=240, h=320, scale=2):
    return Image.new("RGB", (w * scale, h * scale), BG)


def header(d, w, title, scale=2):
    d.rectangle([0, 0, w * scale, 32 * scale], fill=PANEL)
    d.text((12 * scale, 8 * scale), title, font=font(MONO_B, 12 * scale), fill=GREEN)
    d.line([(0, 31 * scale), (w * scale, 31 * scale)], fill=GREEN_DIM, width=scale)


def footer(d, w, h, hint, scale=2):
    d.rectangle([0, (h - 18) * scale, w * scale, h * scale], fill=PANEL)
    d.text((10 * scale, (h - 14) * scale), hint, font=font(MONO, 7 * scale), fill=MUTED)


def tile(d, x, y, tw, th, idx, label, sub, scale=2):
    d.rounded_rectangle(
        [x * scale, y * scale, (x + tw) * scale, (y + th) * scale],
        radius=6 * scale,
        fill=PANEL2,
        outline=GRID,
        width=scale,
    )
    d.rounded_rectangle(
        [(x + 8) * scale, (y + 8) * scale, (x + 34) * scale, (y + 22) * scale],
        radius=3 * scale,
        fill=AMBER,
    )
    d.text(((x + 12) * scale, (y + 10) * scale), idx, font=font(MONO_B, 8 * scale), fill=BG)
    d.text(((x + 10) * scale, (y + 30) * scale), label, font=font(MONO_B, 10 * scale), fill=TEXT)
    d.text(((x + 10) * scale, (y + 46) * scale), sub, font=font(MONO, 6 * scale), fill=MUTED)
    glyph(d, int(idx), (x + tw - 22) * scale, (y + th - 22) * scale, 2 * scale)


def glyph(d, kind, cx, cy, s):
    """Tiny line glyphs for the four home tiles."""
    if kind == 1:  # wifi arcs
        for r in (6, 12, 18):
            d.arc([cx - r * s, cy - r * s, cx + r * s, cy + r * s], 225, 315, fill=GREEN_DIM, width=s)
        d.ellipse([cx - s, cy - s, cx + s, cy + s], fill=GREEN_DIM)
    elif kind == 2:  # bluetooth rune
        d.line([(cx, cy - 10 * s), (cx, cy + 10 * s)], fill=GREEN_DIM, width=s)
        d.line([(cx, cy - 10 * s), (cx + 7 * s, cy - 5 * s)], fill=GREEN_DIM, width=s)
        d.line([(cx + 7 * s, cy - 5 * s), (cx - 7 * s, cy + 5 * s)], fill=GREEN_DIM, width=s)
        d.line([(cx - 7 * s, cy - 5 * s), (cx + 7 * s, cy + 5 * s)], fill=GREEN_DIM, width=s)
        d.line([(cx + 7 * s, cy + 5 * s), (cx, cy + 10 * s)], fill=GREEN_DIM, width=s)
    elif kind == 3:  # sliders
        for i, yy in enumerate((-7, 0, 7)):
            d.line([(cx - 10 * s, cy + yy * s), (cx + 10 * s, cy + yy * s)], fill=GREEN_DIM, width=s)
            d.ellipse([(cx + (-4 + i * 3) * s - s, cy + yy * s - s),
                       (cx + (-4 + i * 3) * s + s, cy + yy * s + s)], fill=AMBER)
    else:  # gear-ish ring
        d.ellipse([cx - 10 * s, cy - 10 * s, cx + 10 * s, cy + 10 * s], outline=GREEN_DIM, width=s)
        d.ellipse([cx - 3 * s, cy - 3 * s, cx + 3 * s, cy + 3 * s], fill=GREEN_DIM)
        for a in range(0, 360, 45):
            import math
            x1 = cx + int(math.cos(math.radians(a)) * 11 * s)
            y1 = cy + int(math.sin(math.radians(a)) * 11 * s)
            x2 = cx + int(math.cos(math.radians(a)) * 14 * s)
            y2 = cy + int(math.sin(math.radians(a)) * 14 * s)
            d.line([(x1, y1), (x2, y2)], fill=GREEN_DIM, width=s)


def screen_home():
    s = 2
    w, h = 240, 320
    img = screen_base(w, h, s)
    d = ImageDraw.Draw(img)
    header(d, w, "CYDRA / LENS")
    lens(d, (w - 22) * s, 15 * s, 9 * s)
    d.line([(0, 30 * s), (w * s, 30 * s)], fill=GREEN, width=s)

    m, gap, top = 8, 8, 40
    tw = (w - m * 2 - gap) // 2
    th = (h - top - 18 - m - gap) // 2
    items = [
        ("01", "WI-FI", "16 tools: recon+test"),
        ("02", "BLE", "advert scan"),
        ("03", "TOOLS", "games + SD + test"),
        ("04", "SYSTEM", "themes + web + info"),
    ]
    for i, (idx, label, sub) in enumerate(items):
        x = m + (i % 2) * (tw + gap)
        y = top + (i // 2) * (th + gap)
        tile(d, x, y, tw, th, idx, label, sub, s)
    footer(d, w, h, "TAP A PANEL", s)
    return img


def row(d, y, left, right, scale=2, hi=False):
    if hi:
        d.rounded_rectangle(
            [6 * scale, (y - 3) * scale, 234 * scale, (y + 21) * scale],
            radius=4 * scale,
            fill=PANEL2,
            outline=GREEN_DIM,
            width=scale,
        )
    d.text((12 * scale, y * scale), left, font=font(MONO_B, 9 * scale), fill=TEXT)
    d.text((150 * scale, y * scale), right, font=font(MONO, 8 * scale), fill=MUTED)


def screen_wifi():
    s = 2
    w, h = 240, 320
    img = screen_base(w, h, s)
    d = ImageDraw.Draw(img)
    header(d, w, "WI-FI / TOUCH")
    d.text((12 * s, 38 * s), "SELECT A TOOL", font=font(MONO, 7 * s), fill=MUTED)
    row(d, 54, "CALIBRATE", "touch", s)
    row(d, 86, "TOUCH READ", "raw/map", s)
    row(d, 118, "OPEN WIFI", "open only", s)
    row(d, 150, "WI-FI SCAN", "passive", s)
    row(d, 182, "DEAUTH FLOOD", "802.11w", s, hi=True)
    row(d, 214, "BEACON SPAM", "load", s)
    footer(d, w, h, "BOOT = BACK", s)
    return img


def screen_scan():
    s = 2
    w, h = 240, 320
    img = screen_base(w, h, s)
    d = ImageDraw.Draw(img)
    header(d, w, "WI-FI SCAN")
    d.text((12 * s, 38 * s), "2.4 GHz  /  RECEIVE ONLY", font=font(MONO, 7 * s), fill=AMBER)
    rows = [
        ("HomeNet-5G", "ch6  -41"),
        ("Cafe_Guest", "ch1  -58"),
        ("eduroam", "ch11 -67"),
        ("IoT-2.4", "ch3  -72"),
        ("<hidden>", "ch9  -78"),
        ("Neighbour", "ch6  -84"),
        ("Printer_AP", "ch1  -89"),
        ("OldRouter", "ch13 -94"),
    ]
    for i, (name, meta) in enumerate(rows):
        row(d, 56 + i * 26, name, meta, s, hi=(i == 0))
    footer(d, w, h, "TAP = DETAILS   BOOT = BACK", s)
    return img


def screen_about():
    s = 2
    w, h = 240, 320
    img = screen_base(w, h, s)
    d = ImageDraw.Draw(img)
    header(d, w, "ABOUT")
    d.text((12 * s, 42 * s), "CYDRA", font=font(MONO_B, 14 * s), fill=GREEN)
    d.text((12 * s, 64 * s), "FIELD LENS", font=font(MONO_B, 8 * s), fill=AMBER)
    d.text((12 * s, 82 * s), "v0.4.0  //  field build", font=font(MONO, 7 * s), fill=MUTED)
    lines = [
        "Deauth + beacon tests",
        "Portal + credential tests",
        "WPS survey + capture",
        "Auth/probe load tests",
        "Channel map + deauth IDS",
        "Phone panel + SD logs",
    ]
    for i, line in enumerate(lines):
        d.text((12 * s, (104 + i * 16) * s), line, font=font(MONO, 7 * s), fill=TEXT)
    d.text((12 * s, 208 * s), "Authorized testing only.", font=font(MONO, 7 * s), fill=MUTED)
    d.text((12 * s, 222 * s), "Use on networks you own.", font=font(MONO, 7 * s), fill=MUTED)
    lens(d, 200 * s, 56 * s, 22 * s)
    footer(d, w, h, "BOOT = BACK", s)
    return img


def bezel(screen, pad=18, radius=26, bg="#111713"):
    w, h = screen.size
    out = Image.new("RGB", (w + pad * 2, h + pad * 2), bg)
    d = ImageDraw.Draw(out)
    d.rounded_rectangle([0, 0, out.width - 1, out.height - 1], radius=radius, fill=bg)
    d.rounded_rectangle(
        [pad - 6, pad - 6, pad + w + 6, pad + h + 6],
        radius=12,
        outline="#25352A",
        width=3,
    )
    out.paste(screen, (pad, pad))
    return out


def device_trio():
    screens = [screen_home(), screen_wifi(), screen_scan(), screen_about()]
    framed = [bezel(s) for s in screens]
    gap = 34
    w = sum(f.width for f in framed) + gap * (len(framed) - 1)
    h = max(f.height for f in framed)
    out = Image.new("RGB", (w + 80, h + 100), BG)
    d = ImageDraw.Draw(out)
    grid(d, out.width, out.height, 40)
    x = 40
    for f in framed:
        out.paste(f, (x, 50))
        x += f.width + gap
    out.save(DOCS / "device-trio.png", optimize=True)


if __name__ == "__main__":
    banner(DOCS / "banner.png", 1600, 500, 132, 30)
    banner(DOCS / "social-preview.png", 1280, 640, 104, 24)
    device_trio()
    print("assets written to", DOCS)
