#!/usr/bin/env python3
"""Render the README art: banner, device trio and GitHub social preview.

Pure PIL, no assets. Screens are drawn at 320x240 then scaled, so the mockups
match the geometry of the firmware (header 32 px, footer 18 px, 46 px rows).
"""

from PIL import Image, ImageDraw, ImageFont, ImageFilter

BG = (5, 9, 10)
PANEL = (14, 22, 24)
PANEL2 = (22, 33, 36)
GREEN = (72, 255, 158)
GREEN_DIM = (38, 132, 88)
AMBER = (255, 176, 32)
TEXT = (224, 250, 236)
MUTED = (108, 140, 124)

FONT_DIR = "/usr/share/fonts/truetype/dejavu"
def F(name, size):
    return ImageFont.truetype(f"{FONT_DIR}/{name}", size)

MONO = "DejaVuSansMono.ttf"
MONO_B = "DejaVuSansMono-Bold.ttf"


def rounded(d, box, r, fill, outline=None, width=1):
    d.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def glass(d, box, r, base, top_light=42, bottom_dark=26):
    """Fake glass: body, lit top edge, shaded bottom edge, 1 px rim."""
    x0, y0, x1, y1 = box
    rounded(d, box, r, base)
    for i in range(3):  # top sheen, fading down
        a = top_light - i * 12
        d.line([(x0 + r // 2, y0 + 1 + i), (x1 - r // 2, y0 + 1 + i)],
               fill=tuple(min(255, c + a) for c in base))
    d.line([(x0 + r // 2, y1 - 2), (x1 - r // 2, y1 - 2)],
           fill=tuple(max(0, c - bottom_dark) for c in base))
    d.rounded_rectangle(box, radius=r, outline=tuple(min(255, c + 55) for c in base))


def grid(size, step=32, alpha=14):
    w, h = size
    layer = Image.new("RGB", size, (0, 0, 0))
    d = ImageDraw.Draw(layer)
    for x in range(0, w, step):
        d.line([(x, 0), (x, h)], fill=alpha and (0, alpha, 0) or (0, 0, 0))
    for y in range(0, h, step):
        d.line([(0, y), (w, y)], fill=(0, alpha, 0))
    return layer


def screen_home():
    W, H = 320, 240
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)

    # header
    d.rectangle([0, 0, W, 32], fill=BG)
    d.line([(0, 31), (W, 31)], fill=GREEN)
    d.text((8, 6), "CYDRA", font=F(MONO_B, 17), fill=GREEN)
    d.text((73, 10), "/", font=F(MONO, 10), fill=AMBER)
    d.text((83, 10), "LENS", font=F(MONO, 10), fill=MUTED)

    labels = [("01", "WI-FI", "16 tools: recon+test"),
              ("02", "BLE", "advert scan"),
              ("03", "TOOLS", "games + SD + test"),
              ("04", "SYSTEM", "themes + web + info")]
    for i, (num, name, sub) in enumerate(labels):
        x = 8 + (i % 2) * 152
        y = 40 + (i // 2) * 96
        glass(d, (x, y, x + 144, y + 88), 8, PANEL2)
        glass(d, (x + 6, y + 6, x + 40, y + 26), 5, PANEL)
        d.text((x + 12, y + 8), num, font=F(MONO_B, 12), fill=AMBER)
        d.text((x + 8, y + 34), name, font=F(MONO_B, 15), fill=TEXT)
        d.text((x + 8, y + 56), sub, font=F(MONO, 8), fill=MUTED)
        d.line([(x + 8, y + 74), (x + 60, y + 74)], fill=GREEN_DIM)

    d.line([(0, 222), (W, 222)], fill=PANEL2)
    d.text((8, 226), "TAP A PANEL  //  FIELD LENS", font=F(MONO, 8), fill=MUTED)
    return im


def screen_scan():
    W, H = 320, 240
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, W, 32], fill=BG)
    d.line([(0, 31), (W, 31)], fill=GREEN)
    d.line([(0, 32), (W, 32)], fill=GREEN)
    d.text((8, 6), "WI-FI SCAN", font=F(MONO_B, 17), fill=GREEN)
    d.text((12, 40), "2.4 GHZ / RECEIVE ONLY", font=F(MONO, 8), fill=AMBER)

    rows = [("HomeNet-5G", "ch6", "-41", True), ("Cafe_Guest", "ch1", "-58", False),
            ("edurom", "ch11", "-67", False), ("IoT-2.4", "ch3", "-72", False)]
    y = 52
    for name, ch, rssi, sel in rows:
        if sel:
            d.rounded_rectangle([6, y, 268, y + 34], radius=5, fill=PANEL,
                                outline=GREEN)
        else:
            d.rounded_rectangle([6, y, 268, y + 34], radius=5, fill=PANEL)
        d.text((16, y + 9), name, font=F(MONO_B, 12),
               fill=TEXT if not sel else GREEN)
        d.text((208, y + 11), ch, font=F(MONO, 9), fill=MUTED)
        d.text((246, y + 11), rssi, font=F(MONO, 9), fill=GREEN_DIM)
        y += 36

    d.line([(0, 222), (W, 222)], fill=PANEL2)
    d.text((8, 226), "TAP = DETAILS   X = BACK", font=F(MONO, 8), fill=MUTED)
    return im


def screen_theme():
    W, H = 320, 240
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    d.text((8, 6), "PREVIEW", font=F(MONO_B, 17), fill=GREEN)
    d.line([(0, 31), (W, 31)], fill=GREEN)
    d.text((12, 40), "1/20  Field Lens", font=F(MONO_B, 13), fill=GREEN)

    swatches = [("BG", BG), ("PANEL", PANEL), ("TEXT", TEXT),
                ("ACCENT", GREEN), ("AMBER", AMBER), ("BAD", (255, 92, 92))]
    for i, (lab, col) in enumerate(swatches):
        y = 66 + i * 24
        glass(d, (12, y, 54, y + 18), 4, col)
        d.text((64, y + 4), lab, font=F(MONO, 9), fill=TEXT)
        d.text((232, y + 4), "#%02X%02X%02X" % col, font=F(MONO, 8), fill=MUTED)

    d.line([(0, 222), (W, 222)], fill=PANEL2)
    d.text((8, 226), "TAP A BUTTON   X = BACK", font=F(MONO, 8), fill=MUTED)
    return im


def bezel(screen, scale=2, pad=12):
    im = screen.resize((int(screen.width * scale), int(screen.height * scale)),
                       Image.NEAREST)
    w, h = im.size
    dev = Image.new("RGB", (w + pad * 2, h + pad * 2), (8, 12, 13))
    d = ImageDraw.Draw(dev)
    d.rounded_rectangle([0, 0, dev.width - 1, dev.height - 1], radius=10,
                        fill=(16, 21, 23), outline=(34, 44, 46))
    dev.paste(im, (pad, pad))
    return dev


def drop_shadow(canvas, device, pos, blur=28, alpha=170):
    sh = Image.new("L", canvas.size, 0)
    sd = ImageDraw.Draw(sh)
    sd.rounded_rectangle([pos[0], pos[1], pos[0] + device.width,
                          pos[1] + device.height], radius=14, fill=alpha)
    sh = sh.filter(ImageFilter.GaussianBlur(blur))
    canvas.paste((0, 0, 0), (0, 0), sh)


def glow(canvas, center, radius, colour, strength=40):
    layer = Image.new("RGB", canvas.size, (0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse([center[0] - radius, center[1] - radius,
               center[0] + radius, center[1] + radius], fill=colour)
    layer = layer.filter(ImageFilter.GaussianBlur(radius // 2))
    from PIL import ImageChops
    canvas.paste(ImageChops.add(canvas, layer), (0, 0))


def banner():
    W, H = 1600, 500
    im = Image.new("RGB", (W, H), BG)
    im.paste(grid((W, H)), (0, 0), Image.new("L", (W, H), 30))
    glow(im, (1180, 250), 320, (0, 60, 34))

    d = ImageDraw.Draw(im)
    d.text((64, 108), "CYDRA", font=F(MONO_B, 130), fill=GREEN)
    d.line([(66, 250), (66 + 420, 250)], fill=GREEN_DIM, width=2)
    d.text((68, 268), "FIELD LENS", font=F(MONO_B, 30), fill=AMBER)
    d.text((68, 316), "Pocket wireless assessment console",
           font=F(MONO, 22), fill=TEXT)

    chips = ["16 TOOLS: 14 RADIO + 2 TOUCH", "20 THEMES", "PHONE DASHBOARD", "ESP32 CYD"]
    x = 68
    for c in chips:
        w = d.textlength(c, font=F(MONO_B, 13)) + 22
        glass(d, (x, 366, x + w, 396), 14, PANEL2)
        d.text((x + 11, 377), c, font=F(MONO_B, 13), fill=GREEN)
        x += w + 10

    d.text((68, 456), "ESP32 CHEAP YELLOW DISPLAY  /  OPEN SOURCE  /  AUTHORIZED TESTING ONLY",
           font=F(MONO, 12), fill=MUTED)

    dev = bezel(screen_home(), scale=2)
    roomW = W - 940
    roomH = H - 90
    k = min(roomW / dev.width, roomH / dev.height, 1.0)
    if k < 1.0:
        dev = dev.resize((int(dev.width * k), int(dev.height * k)))
    bx = W - dev.width - 24
    drop_shadow(im, dev, (bx, 46))
    im.paste(dev, (bx, 46))
    im.save("docs/banner.png")
    return im


def trio():
    W, H = 2000, 620
    im = Image.new("RGB", (W, H), BG)
    im.paste(grid((W, H)), (0, 0), Image.new("L", (W, H), 26))
    glow(im, (1000, 350), 460, (0, 44, 26), 30)

    shots = [screen_home(), screen_scan(), screen_theme()]
    xs = [70, 700, 1330]
    for i, (shot, x) in enumerate(zip(shots, xs)):
        dev = bezel(shot, scale=1.8)
        y = 48 if i % 2 == 0 else 86
        drop_shadow(im, dev, (x, y))
        im.paste(dev, (x, y))
    im.save("docs/device-trio.png")


def social():
    W, H = 1280, 640
    im = Image.new("RGB", (W, H), BG)
    im.paste(grid((W, H)), (0, 0), Image.new("L", (W, H), 26))
    glow(im, (980, 320), 300, (0, 54, 30))
    d = ImageDraw.Draw(im)
    d.text((60, 150), "CYDRA", font=F(MONO_B, 96), fill=GREEN)
    d.text((62, 260), "FIELD LENS", font=F(MONO_B, 26), fill=AMBER)
    d.text((62, 300), "16 tools. 20 themes. One yellow brick.",
           font=F(MONO, 20), fill=TEXT)
    d.text((62, 330), "14 radio tools + 2 touch diagnostics, Evil Portal, BLE and six games.",
           font=F(MONO, 13), fill=MUTED)
    dev = bezel(screen_home(), scale=1.5 if False else 2)
    dev = dev.resize((int(dev.width * 0.82), int(dev.height * 0.82)))
    drop_shadow(im, dev, (800, 90))
    im.paste(dev, (800, 90))
    im.save("docs/social-preview.png")


if __name__ == "__main__":
    banner()
    trio()
    social()
    print("rendered banner.png device-trio.png social-preview.png")
