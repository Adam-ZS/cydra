#include "ui.h"
#include "theme.h"
#include <ctype.h>
#include <Preferences.h>
#include <WiFi.h>

// ---------------------------------------------------------------------------
// Theme skin helpers. Shapes, borders and background patterns read the active
// theme descriptors so every component changes with the skin, not just colour.
// ---------------------------------------------------------------------------
namespace {

uint16_t skinMix(uint16_t a, uint16_t b, uint8_t t) {
  int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  int rr = ar + (br - ar) * t / 255;
  int rg = ag + (bg - ag) * t / 255;
  int rb = ab + (bb - ab) * t / 255;
  return (uint16_t)((rr << 11) | (rg << 5) | rb);
}

int skinRadius(uint8_t shape, int base, int w, int h) {
  if (shape == THEME_SHAPE_SHARP) return 0;
  if (shape == THEME_SHAPE_PILL) {
    int r = h / 2;
    if (h > 48) r = 18;  // keep content inside the arcs on tall panels
    if (r * 2 > w) r = w / 2;
    return r;
  }
  if (shape == THEME_SHAPE_CHAMFER) return 2;
  int r = base;
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  if (r < 0) r = 0;
  return r;
}

int skinCut(uint8_t shape, int base, int w, int h) {
  if (shape != THEME_SHAPE_CHAMFER) return 0;
  int c = base + 2;
  if (c > w / 4) c = w / 4;
  if (c > h / 4) c = h / 4;
  if (c < 2) c = 2;
  return c;
}

// Filled panel/button in the active theme's corner style.
void skinFill(TFT_eSPI &t, int x, int y, int w, int h, int base, uint16_t col) {
  if (w <= 0 || h <= 0) return;
  uint8_t sh = themeShape();
  if (sh == THEME_SHAPE_CHAMFER) {
    int c = skinCut(sh, base, w, h);
    t.fillRect(x + c, y, w - 2 * c, h, col);
    t.fillRect(x, y + c, c, h - 2 * c, col);
    t.fillRect(x + w - c, y + c, c, h - 2 * c, col);
    t.fillTriangle(x + c, y, x, y + c, x + c, y + c, col);
    t.fillTriangle(x + w - c, y, x + w, y + c, x + w - c, y + c, col);
    t.fillTriangle(x, y + h - c, x + c, y + h - c, x + c, y + h - 1, col);
    t.fillTriangle(x + w - c, y + h - c, x + w, y + h - c,
                   x + w - c, y + h - 1, col);
    return;
  }
  int r = skinRadius(sh, base, w, h);
  if (r <= 0) t.fillRect(x, y, w, h, col);
  else t.fillRoundRect(x, y, w, h, r, col);
}

void skinStroke(TFT_eSPI &t, int x, int y, int w, int h, int base, uint16_t col) {
  if (w <= 0 || h <= 0) return;
  uint8_t sh = themeShape();
  if (sh == THEME_SHAPE_CHAMFER) {
    int c = skinCut(sh, base, w, h);
    int x2 = x + w - 1, y2 = y + h - 1;
    t.drawLine(x + c, y, x2 - c, y, col);
    t.drawLine(x2 - c, y, x2, y + c, col);
    if (h - 2 * c - 2 > 0) t.drawFastVLine(x2, y + c + 1, h - 2 * c - 2, col);
    t.drawLine(x2, y2 - c, x2 - c, y2, col);
    t.drawLine(x2 - c, y2, x + c, y2, col);
    t.drawLine(x + c, y2, x, y2 - c, col);
    if (h - 2 * c - 2 > 0) t.drawFastVLine(x, y + c + 1, h - 2 * c - 2, col);
    t.drawLine(x, y + c, x + c, y, col);
    return;
  }
  int r = skinRadius(sh, base, w, h);
  if (r <= 0) t.drawRect(x, y, w, h, col);
  else t.drawRoundRect(x, y, w, h, r, col);
}

// Frame ornament chosen by the theme's border style.
void skinBorder(TFT_eSPI &t, int x, int y, int w, int h, int base,
                uint16_t frame, uint16_t accent) {
  uint8_t st = themeBorder();
  if (st == THEME_BORDER_DOUBLE) {
    skinStroke(t, x, y, w, h, base, frame);
    if (w > 10 && h > 10)
      skinStroke(t, x + 3, y + 3, w - 6, h - 6, base > 2 ? base - 2 : 0,
                 skinMix(frame, accent, 90));
    return;
  }
  skinStroke(t, x, y, w, h, base,
             st == THEME_BORDER_BRACKET ? skinMix(frame, accent, 70) : frame);
  if (st == THEME_BORDER_BRACKET) {
    int b = 7;
    if (b > w / 3) b = w / 3;
    if (b > h / 3) b = h / 3;
    int lx = x + 2, ly = y + 2, rx = x + w - 3, ry = y + h - 3;
    t.drawFastHLine(lx, ly, b, accent);
    t.drawFastVLine(lx, ly, b, accent);
    t.drawFastHLine(rx - b + 1, ly, b, accent);
    t.drawFastVLine(rx, ly, b, accent);
    t.drawFastHLine(lx, ry, b, accent);
    t.drawFastVLine(lx, ry - b + 1, b, accent);
    t.drawFastHLine(rx - b + 1, ry, b, accent);
    t.drawFastVLine(rx, ry - b + 1, b, accent);
  } else if (st == THEME_BORDER_GLOW) {
    uint8_t sh = themeShape();
    int inset = (sh == THEME_SHAPE_CHAMFER) ? skinCut(sh, base, w, h)
                                            : skinRadius(sh, base, w, h);
    if (w > 2 * inset + 4 && h > 8)
      t.drawFastHLine(x + inset + 1, y + 2, w - 2 * inset - 2, accent);
  }
}

int skinWave(int x, int period, int amp) {
  int p = x % period;
  if (p < 0) p += period;
  int half = period / 2;
  int v = (p < half) ? p : (period - p);
  return (v * (2 * amp)) / half - amp;
}

// Procedural background patterns. Drawn once per screen repaint directly on
// the TFT (no framebuffer); panels/cards then cover the interior so text
// always sits on an opaque surface.
void skinPattern(TFT_eSPI &t, uint8_t pat, int x, int y, int w, int h,
                 uint16_t bg, uint16_t pri, uint16_t sec, uint16_t panel2) {
  if (pat == THEME_PATTERN_NONE || w <= 0 || h <= 0) return;
  const uint16_t cScan = skinMix(bg, pri, 14);
  const uint16_t cLine = skinMix(bg, pri, 34);
  const uint16_t cSoft = skinMix(bg, panel2, 140);
  const uint16_t cDot = skinMix(bg, sec, 70);

  if (pat == THEME_PATTERN_SCANLINES || pat == THEME_PATTERN_SONAR) {
    for (int yy = 0; yy < h; yy += 4) t.drawFastHLine(x, y + yy, w, cScan);
  }

  if (pat == THEME_PATTERN_SONAR) {
    int cx = x + w - 28, cy = y + 52;
    int maxR = min(w, h) / 3;
    for (int r = 8, k = 0; r < maxR; r += 11, k++)
      t.drawCircle(cx, cy, r,
                   (k & 1) ? skinMix(bg, sec, 40) : skinMix(bg, sec, 26));
    t.drawFastHLine(cx - 4, cy, 9, skinMix(bg, sec, 60));
    t.drawFastVLine(cx, cy - 4, 9, skinMix(bg, sec, 60));
    int zy = y + h - FOOTER_H - 12;
    for (int xx = x + 6; xx + 12 <= x + w - 6; xx += 12) {
      t.drawLine(xx, zy, xx + 6, zy + 6, cSoft);
      t.drawLine(xx + 6, zy + 6, xx + 12, zy, cSoft);
    }
    return;
  }

  if (pat == THEME_PATTERN_WAVES || pat == THEME_PATTERN_WAVES_BUBBLES) {
    int rows = (pat == THEME_PATTERN_WAVES_BUBBLES) ? 2 : 4;
    for (int r = 0; r < rows; r++) {
      int baseY = (pat == THEME_PATTERN_WAVES_BUBBLES)
                      ? (y + h - 44 + r * 9)
                      : (y + h / 2 - 45 + r * 26);
      if (baseY < y + 4 || baseY > y + h - FOOTER_H - 4) continue;
      for (int xx = x; xx < x + w; xx += 6)
        t.drawFastHLine(xx, baseY + skinWave(xx + r * 17, 56, 3), 6,
                        (r & 1) ? cDot : cLine);
    }
    if (pat == THEME_PATTERN_WAVES_BUBBLES) {
      const int bx[5] = {18, 74, 132, 236, 292};
      const int by[5] = {52, 118, 68, 142, 84};
      const int br[5] = {3, 2, 4, 2, 3};
      for (int i = 0; i < 5; i++) {
        int px = x + bx[i] + (w > 400 ? 60 : 0);
        int py = y + by[i];
        if (px > x + w - 8) px = x + w - 12;
        if (py > y + h - FOOTER_H - 10) py = y + h - FOOTER_H - 10;
        t.drawCircle(px, py, br[i], cSoft);
        t.drawPixel(px - 1, py - 1, cDot);
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_BUBBLES) {
    for (int r = 0; r < 6; r++) {
      for (int c = 0; c < 8; c++) {
        int px = x + 22 + c * (w - 44) / 7 + ((r * 37 + c * 13) % 15) - 7;
        int py = y + 48 + r * (h - 60) / 6 + ((r * 19 + c * 29) % 13) - 6;
        if (py > y + h - FOOTER_H - 8) continue;
        int rr = 2 + ((r * 7 + c * 3) % 4);
        t.drawCircle(px, py, rr, cLine);
        if ((r + c) & 1) t.drawPixel(px - rr / 2, py - rr / 2, cDot);
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_RADAR) {
    int cx = x + w / 2, cy = y + h / 2 + 8;
    int maxR = min(w, h) * 2 / 5;
    for (int r = 24; r <= maxR; r += 24) t.drawCircle(cx, cy, r, cLine);
    t.drawFastHLine(cx - maxR, cy, maxR * 2, cSoft);
    t.drawFastVLine(cx, cy - maxR / 2, maxR, cSoft);
    for (int s = 0; s < maxR; s += 4) {
      int xx = cx + (int)(cosf(0.62f) * s);
      int yy = cy + (int)(sinf(0.62f) * s);
      if (xx >= x && xx < x + w && yy >= y && yy < y + h - FOOTER_H)
        t.drawPixel(xx, yy, skinMix(bg, pri, 60));
    }
    t.drawCircle(cx, cy, 4, cDot);
    return;
  }

  if (pat == THEME_PATTERN_HEX) {
    const int R = 11, A = 9, dx = 18, dy = 16;
    int row = 0;
    for (int cy = y + 30; cy < y + h - FOOTER_H - 10; cy += dy, row++) {
      int off = (row & 1) ? A : 0;
      for (int cx = x + 12 + off; cx < x + w - 8; cx += dx) {
        if (((cx / dx) + row) & 1) continue;
        t.drawLine(cx, cy - R, cx + A, cy - R / 2, cLine);
        t.drawLine(cx + A, cy - R / 2, cx + A, cy + R / 2, cLine);
        t.drawLine(cx + A, cy + R / 2, cx, cy + R, cLine);
        t.drawLine(cx, cy + R, cx - A, cy + R / 2, cLine);
        t.drawLine(cx - A, cy + R / 2, cx - A, cy - R / 2, cLine);
        t.drawLine(cx - A, cy - R / 2, cx, cy - R, cLine);
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_GRID) {
    int gy0 = y + HEADER_H + 12;
    int gy1 = y + h - FOOTER_H;
    for (int xx = x + 16; xx < x + w; xx += 32)
      t.drawFastVLine(xx, gy0, gy1 - gy0, cLine);
    for (int yy = gy0; yy < gy1; yy += 32) t.drawFastHLine(x, yy, w, cLine);
    for (int yy = gy0; yy < gy1; yy += 32)
      for (int xx = x + 16; xx < x + w; xx += 32) {
        t.drawPixel(xx, yy, cDot);
        t.drawPixel(xx - 1, yy, cDot);
        t.drawPixel(xx + 1, yy, cDot);
        t.drawPixel(xx, yy - 1, cDot);
        t.drawPixel(xx, yy + 1, cDot);
      }
    return;
  }

  if (pat == THEME_PATTERN_STARS) {
    uint32_t seed = 0x1F123BB5u;
    int count = (w * h) / 1500;
    if (count > 140) count = 140;
    for (int i = 0; i < count; i++) {
      seed = seed * 1664525u + 1013904223u;
      int px = x + (int)((seed >> 16) % (uint32_t)w);
      seed = seed * 1664525u + 1013904223u;
      int py = y + (int)((seed >> 16) % (uint32_t)h);
      if (py >= y + HEADER_H && py < y + h - FOOTER_H)
        t.drawPixel(px, py,
                    (i % 5 == 0) ? cDot : ((i & 1) ? cLine : cSoft));
    }
    for (int k = 0; k < 4; k++) {
      int px = x + 40 + (k * 97) % (w - 80);
      int py = y + 52 + (k * 53) % (h - 110);
      t.drawFastHLine(px - 3, py, 7, cDot);
      t.drawFastVLine(px, py - 3, 7, cDot);
    }
    return;
  }
}

}  // namespace

void UI::paintBackground() {
  _tft.fillScreen(C_BG);
  skinPattern(_tft, themePattern(), 0, 0, _tft.width(), _tft.height(), C_BG,
              C_GREEN, C_AMBER, C_PANEL2);
}

bool UI::begin() {
  _tft.init();
  _tft.setRotation(1);           // landscape on both CYD sizes
  paintBackground();

#ifdef TFT_BL
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, TFT_BACKLIGHT_ON);
  // PWM on the backlight so the battery saver can dim it instead of just
  // switching it off. Channel 7 is unused by TFT_eSPI.
  Preferences prefs;
  prefs.begin("cydset", true);
  _brightness = prefs.getUChar("bright", _brightness);
  // A stored 0 or near-black level used to come back as a dead panel after a
  // reboot. Keep the floor visible; sleep still drives the pin to 0 at runtime.
  if (_brightness < 24) _brightness = 24;
  prefs.end();

  ledcSetup(7, 5000, 8);
  ledcAttachPin(TFT_BL, 7);
  ledcWrite(7, _brightness);
#endif

  _touch.begin(_tft.width(), _tft.height());

  Serial.printf("[UI] panel %dx%d, touch %s\n", _tft.width(), _tft.height(),
                _touch.cal.valid ? "calibrated" : "uncalibrated");
  Serial.printf("[CAL] xFromY=%d xInv=%d yFromX=%d yInv=%d x[%d..%d] y[%d..%d]\n",
                _touch.cal.xFromY, _touch.cal.xInv, _touch.cal.yFromX,
                _touch.cal.yInv, _touch.cal.xMin, _touch.cal.xMax,
                _touch.cal.yMin, _touch.cal.yMax);
  return true;
}

void UI::termText(const char *s, int x, int y, uint8_t size, uint16_t fg,
                  uint16_t bg, uint8_t datum) {
  // Font 1 is the 5x7 GLCD face. Scaling it gives a blocky terminal look
  // without dragging in a smooth font or a filesystem. Reset afterwards so
  // every existing font-1 label stays 1x.
  _tft.setTextDatum(datum);
  _tft.setTextColor(fg, bg);
  _tft.setTextSize(size);
  _tft.drawString(s, x, y, 1);
  _tft.setTextSize(1);
}

void UI::textFit(const char *in, char *out, size_t outSize, int maxPx,
                 uint8_t size, const char *suffix) {
  if (outSize == 0) return;
  out[0] = 0;
  if (!in) return;
  // Copy first: callers may pass the same buffer as in and out (e.g.
  // textFit(buf, buf, ...)), and clearing out must not blank the input.
  char src[128];
  size_t sn = 0;
  while (in[sn] && sn < sizeof(src) - 1) sn++;
  memcpy(src, in, sn);
  src[sn] = 0;
  in = src;
  if (size == 0) size = 1;
  const int px = 6 * (int)size;
  const size_t len = strlen(in);
  if ((int)len * px <= maxPx) {
    snprintf(out, outSize, "%s", in);
    return;
  }
  const size_t suf = strlen(suffix);
  if (outSize <= suf + 1) {
    snprintf(out, outSize, "%s", suffix);
    return;
  }
  size_t keep = outSize - suf - 1;
  if (keep > len) keep = len;
  while (keep > 0 && ((uint8_t)in[keep] & 0xC0) == 0x80) keep--;
  while (keep > 0) {
    memcpy(out, in, keep);
    memcpy(out + keep, suffix, suf + 1);
    if ((int)(keep + suf) * px <= maxPx) return;
    keep--;
    while (keep > 0 && ((uint8_t)in[keep] & 0xC0) == 0x80) keep--;
  }
  snprintf(out, outSize, "%s", suffix);
}

void UI::header(const char *title, bool back) {
  _backShown = back;
  int W = _tft.width();
  // Shared header band: panel fill, shape-aware back button and accent rules
  // tuned by the border style. The right reserve adapts to the active skin's
  // mascot/mark so long titles are truncated instead of colliding.
  _tft.fillRect(0, 0, W, HEADER_H, C_PANEL);
  _tft.drawFastHLine(0, 0, W, C_PANEL2);
  uint8_t hstyle = themeHeader();
  if (hstyle == 2) {  // wave hem: scalloped aqua crest
    for (int xx = 0; xx < W; xx++) {
      int hgt = 2 + (int)(sinf(xx * 0.0982f + 0.9f) + 0.5f);
      if (hgt < 1) hgt = 1;
      if (hgt > 3) hgt = 3;
      _tft.drawFastVLine(xx, HEADER_H - hgt, hgt, C_SEA);
      _tft.drawPixel(xx, HEADER_H - hgt, C_GREEN);
    }
  } else if (hstyle == 3) {  // fin hem: bite line + fangs above the menu rows
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_MARK);
    for (int tx = 2; tx + 10 < W; tx += 16)
      _tft.fillTriangle(tx, HEADER_H - 3, tx + 10, HEADER_H - 3, tx + 5,
                        HEADER_H + 4, C_FOAM);
  }
  uint8_t bst = themeBorder();
  if (bst == THEME_BORDER_DOUBLE) {
    _tft.drawFastHLine(0, 1, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN_DIM);
  } else if (bst == THEME_BORDER_BRACKET) {
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_PANEL2);
    _tft.drawFastHLine(4, HEADER_H - 1, 26, C_GREEN);
    _tft.drawFastHLine(W - 30, HEADER_H - 1, 26, C_AMBER);
  } else if (bst == THEME_BORDER_GLOW) {
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN);
  } else if (hstyle == 0) {
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN);
  }

  _tft.setTextDatum(TL_DATUM);
  int x = 8;
  if (back) {
    // Button occupies x 6..42, y 4..28; isBack() accepts the whole header band
    // so the hitbox always covers what is drawn.
    if (hstyle == 2) {  // porthole ring with sonar dots
      _tft.fillCircle(24, 16, 12, C_PANEL2);
      _tft.drawCircle(24, 16, 12, C_GREEN_DIM);
      for (int k = 0; k < 5; k++) {
        float a = (205 + k * 32) * PI / 180.0f;
        _tft.fillCircle(24 + (int)(cosf(a) * 9), 16 + (int)(sinf(a) * 9), 1,
                        C_GREEN);
      }
    } else {
      skinFill(_tft, 6, 4, 36, 24, 6, C_PANEL2);
      skinStroke(_tft, 6, 4, 36, 24, 6, C_GREEN_DIM);
      uint8_t sh = themeShape();
      if (sh == THEME_SHAPE_ROUNDED || sh == THEME_SHAPE_PILL) {
        _tft.drawFastHLine(11, 26, 26, shade(C_PANEL2, -34));
        _tft.drawFastHLine(11, 5, 26, shade(C_PANEL2, 34));
      } else {
        _tft.drawFastHLine(9, 26, 30, shade(C_PANEL2, -34));
      }
      if (hstyle == 3) _tft.drawFastHLine(13, 25, 19, C_MARK);
    }
    int cx = 24, cy = 16;
    for (int d = 0; d < 2; d++) {
      _tft.drawLine(cx - 5 + d, cy - 5, cx + 5 + d, cy + 5, C_AMBER);
      _tft.drawLine(cx - 5 + d, cy + 5, cx + 5 + d, cy - 5, C_AMBER);
    }
    x = 50;
  }

  uint8_t ms = themeMascot();
  int rightReserve = 24;
  if (ms == THEME_MASCOT_PENGUIN || ms == THEME_MASCOT_DOLPHIN ||
      ms == THEME_MASCOT_SHARK)
    rightReserve = 60;
  else if (ms == THEME_MASCOT_GLOBE)
    rightReserve = 34;
  else if (ms == THEME_MASCOT_APERTURE)
    rightReserve = 30;
  int maxW = W - x - rightReserve;
  uint8_t sz = 3;
  if ((int)strlen(title) * 18 > maxW) sz = 2;
  if ((int)strlen(title) * 12 > maxW) sz = 1;
  char fit[40];
  textFit(title, fit, sizeof(fit), maxW, sz);
  termText(fit, x, sz == 3 ? 4 : (sz == 2 ? 8 : 12), sz, C_GREEN, C_PANEL,
           TL_DATUM);
  if (ms == THEME_MASCOT_PENGUIN) {
    drawPenguin(W - 52, 6, 1);
  } else if (ms == THEME_MASCOT_DOLPHIN) {
    drawDolphin(W - 50, 8, 1, 0);
  } else if (ms == THEME_MASCOT_SHARK) {
    drawShark(W - 50, 12, 1, 0);
  } else if (ms == THEME_MASCOT_GLOBE) {
    globe(W - 22, 16, 10, 0.6f, C_GREEN);
  } else if (ms == THEME_MASCOT_APERTURE) {
    drawAperture(W - 26, 10, 1);
  } else {
    drawAperture(W - 24, 10, 1);
  }
}

void UI::footer(const char *hint) {
  int W = _tft.width();
  int H = _tft.height();
  int y = H - FOOTER_H;
  _tft.fillRect(0, y, W, FOOTER_H, C_PANEL);
  uint8_t fstyle = themeFooter();
  if (fstyle == 1) {  // wave hem + bubble triad
    for (int xx = 0; xx < W; xx++) {
      int hgt = 1 + (int)(sinf(xx * 0.1208f + 2.2f) + 0.5f);
      if (hgt < 1) hgt = 1;
      if (hgt > 3) hgt = 3;
      _tft.drawFastVLine(xx, y, hgt, C_SEA);
      _tft.drawPixel(xx, y, C_GREEN);
    }
    _tft.fillCircle(9, y + 13, 2, C_SEA);
    _tft.fillCircle(11, y + 8, 1, C_GREEN);
    _tft.fillCircle(13, y + 5, 1, C_AMBER);
  } else if (fstyle == 2) {  // hazard strip replaces tick
    for (int xx = 0; xx < W; xx += 8) {
      _tft.fillRect(xx, y, 4, 2, C_MARK);
      _tft.fillRect(xx + 4, y + 2, 4, 2, C_MARK);
    }
    _tft.drawFastHLine(0, y + 4, W, C_GREEN_DIM);
  } else {
    _tft.drawFastHLine(0, y, W, C_PANEL2);
    if (themeBorder() == THEME_BORDER_DOUBLE)
      _tft.drawFastHLine(0, y + 2, W, skinMix(C_PANEL, C_GREEN, 70));
    // Accent tick follows the active shape language.
    uint8_t sh = themeShape();
    if (sh == THEME_SHAPE_PILL) {
      _tft.fillCircle(9, y + 9, 4, C_AMBER);
    } else if (sh == THEME_SHAPE_CHAMFER) {
      _tft.fillTriangle(8, y + 5, 15, y + 5, 8, y + 12, C_AMBER);
      _tft.fillTriangle(8, y + 13, 15, y + 13, 15, y + 6, C_GREEN);
    } else if (sh == THEME_SHAPE_SHARP) {
      _tft.fillRect(8, y + 5, 4, 8, C_AMBER);
      _tft.drawFastHLine(13, y + 5, 5, C_GREEN_DIM);
    } else {
      _tft.fillRect(8, y + 5, 3, 8, C_AMBER);
    }
  }
  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_PANEL);
  char fit[72];
  textFit(hint, fit, sizeof(fit), W - 32, 1);
  _tft.drawString(fit, 16, y + 5, 1);
}

void UI::button(int x, int y, int w, int h, const char *label, uint8_t state,
                uint8_t textSize) {
  uint16_t fill = state == 1 ? C_PRESSED : (state == 2 ? C_PANEL : C_PANEL2);
  uint16_t edge = state == 2 ? C_GREEN_DIM : (state == 1 ? C_GREEN : C_GREEN_DIM);
  uint16_t fg = state == 1 ? C_TEXT : (state == 2 ? C_MUTED : C_TEXT);
  int base = min(8, h / 2);
  skinFill(_tft, x + 1, y + 2, w, h, base, shade(fill, -34));
  skinFill(_tft, x, y, w, h, base, fill);
  uint8_t sh = themeShape();
  if (sh == THEME_SHAPE_ROUNDED || sh == THEME_SHAPE_PILL) {
    int r = skinRadius(sh, base, w, h);
    _tft.drawFastHLine(x + r, y + 1, w - 2 * r, shade(fill, state == 1 ? 46 : 28));
  } else {
    _tft.drawFastHLine(x + 3, y + 1, w - 6, shade(fill, state == 1 ? 46 : 24));
  }
  skinBorder(_tft, x, y, w, h, base, edge, state == 1 ? C_GREEN : C_AMBER);
  if (state == 1)
    skinStroke(_tft, x + 1, y + 1, w - 2, h - 2, base > 1 ? base - 1 : 0, C_GREEN);
  uint8_t sz = textSize;
  if ((int)strlen(label) * 6 * sz > w - 10) sz = 1;
  _tft.setTextDatum(MC_DATUM);
  _tft.setTextColor(fg, fill);
  _tft.drawString(label, x + w / 2, y + h / 2, sz);
}

void UI::pill(int x, int y, int w, int h, const char *text, uint16_t fg,
              uint16_t bg) {
  int r = h / 2;
  skinFill(_tft, x, y, w, h, r, bg);
  skinStroke(_tft, x, y, w, h, r, shade(bg, 44));
  _tft.setTextDatum(MC_DATUM);
  _tft.setTextColor(fg, bg);
  _tft.drawString(text, x + w / 2, y + h / 2, 1);
}

bool UI::intro(const char *title, const char *body) {
  int W = _tft.width();
  int H = _tft.height();
  paintBackground();
  header(title, true);

  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_TEXT, C_BG);

  const int y0 = HEADER_H + 12;
  const int bottom = H - FOOTER_H - 6;
  uint8_t size = 2;
  int maxc = (W - 24) / 12;
  int step = 19;

  // Pick the largest text size whose wrapped body still fits the page. Long
  // intros drop to size 1 instead of silently losing their last lines.
  for (int pass = 0; pass < 2; pass++) {
    int lines = 1, col = 0;
    for (const char *q = body; *q; q++) {
      if (*q == '\n') { lines++; col = 0; continue; }
      if (col >= maxc) { lines++; col = 0; }
      col++;
    }
    if (lines <= (bottom - y0) / step + 1) break;
    size = 1;
    maxc = (W - 24) / 6;
    step = 12;
  }

  int y = y0;
  char line[96];
  const char *p = body;
  while (*p && y <= bottom) {
    int n = 0;
    while (*p && n < maxc) {
      if (*p == '\n') { p++; break; }
      line[n++] = *p++;
    }
    if (n == maxc && *p) {
      int brk = n;
      while (brk > 0 && line[brk - 1] != ' ') brk--;
      if (brk > 1) {
        p -= (n - brk);
        n = brk - 1;
      }
    }
    line[n] = 0;
    _tft.drawString(line, 12, y, size);
    y += step;
  }

  footer("TAP = START    BOOT = BACK");
  int x, ty;
  return waitTap(x, ty, true);
}

void UI::setBrightness(uint8_t level) {
  // A live write of 0 blanks the panel instantly and used to persist.
  if (level < 24) level = 24;
  _brightness = level;
#ifdef TFT_BL
  ledcWrite(7, level);
#endif
}

void UI::backlightOff() {
  _brightness = 0;
#ifdef TFT_BL
  ledcWrite(7, 0);
#endif
}

void UI::drawPenguin(int x, int y, int s) {
  int cx = x + 8 * s;
  int by = y + 13 * s;

  // feet
  _tft.fillTriangle(cx - 7 * s, y + 22 * s, cx - 3 * s, y + 18 * s,
                    cx - 1 * s, y + 22 * s, C_AMBER);
  _tft.fillTriangle(cx + 1 * s, y + 22 * s, cx + 3 * s, y + 18 * s,
                    cx + 7 * s, y + 22 * s, C_AMBER);

  // body: black fill with a green rim so it reads on the black theme
  _tft.fillEllipse(cx, by, 8 * s, 10 * s, C_BG);
  _tft.drawEllipse(cx, by, 8 * s, 10 * s, C_GREEN);
  _tft.fillEllipse(cx, by + 2 * s, 5 * s, 7 * s, C_TEXT);

  // wings
  _tft.drawLine(cx - 8 * s, y + 10 * s, cx - 6 * s, y + 18 * s, C_GREEN);
  _tft.drawLine(cx + 8 * s, y + 10 * s, cx + 6 * s, y + 18 * s, C_GREEN);

  // head
  _tft.fillCircle(cx, y + 6 * s, 6 * s, C_BG);
  _tft.drawCircle(cx, y + 6 * s, 6 * s, C_GREEN);

  // eyes
  _tft.fillCircle(cx - 2 * s, y + 5 * s, s, C_TEXT);
  _tft.fillCircle(cx + 2 * s, y + 5 * s, s, C_TEXT);
  _tft.drawPixel(cx - 2 * s, y + 5 * s, C_BG);
  _tft.drawPixel(cx + 2 * s, y + 5 * s, C_BG);

  // beak
  _tft.fillTriangle(cx, y + 6 * s, cx - 2 * s, y + 8 * s,
                    cx + 2 * s, y + 8 * s, C_AMBER);
}

void UI::drawDolphin(int x, int y, int s, int phase) {
  // Original cyber dolphin sprite (26x18 at s=1): slate-blue back, pearl
  // belly, aqua fins, sonar arcs off the nose. phase bit0 = tail beat,
  // bit1 = blink + splash. Procedural only, no bitmaps.
  int cx = x + 12 * s;
  int cy = y + 9 * s;
  uint16_t back = C_SEA;
  uint16_t fin = C_GREEN;
  uint16_t belly = C_FOAM;

  int td = (phase & 1) ? s : 0;
  // tail flukes
  _tft.fillTriangle(x + 4 * s, cy, x - 1 * s, cy - 4 * s - td, x + 1 * s,
                    cy + s, fin);
  _tft.fillTriangle(x + 4 * s, cy + s, x - 1 * s, cy + 4 * s + td, x + 1 * s,
                    cy, fin);
  // dorsal fin
  _tft.fillTriangle(cx - 1 * s, cy - 3 * s, cx - 4 * s, cy - 8 * s,
                    cx - 7 * s, cy - 2 * s, fin);
  // body + belly
  _tft.fillEllipse(cx, cy, 9 * s, 4 * s, back);
  _tft.fillEllipse(cx + s, cy + 2 * s, 6 * s, 2 * s, belly);
  // beak / rostrum
  _tft.fillTriangle(cx + 7 * s, cy - s, cx + 15 * s, cy + s, cx + 7 * s,
                    cy + 2 * s, back);
  _tft.drawLine(cx + 8 * s, cy + 2 * s, cx + 14 * s, cy + 2 * s, C_AMBER);
  // pectoral fin
  _tft.fillTriangle(cx - 1 * s, cy + 3 * s, cx - 5 * s, cy + 7 * s,
                    cx + 2 * s, cy + 4 * s, fin);
  // eye
  if (phase & 2) {
    _tft.drawFastHLine(cx + 4 * s, cy - 1 * s, 2 * s, C_BG);
    _tft.drawPixel(x + 3 * s, cy - 7 * s, C_CYAN);
    _tft.drawPixel(x + 6 * s, cy - 9 * s, C_CYAN);
  } else {
    _tft.fillCircle(cx + 4 * s, cy - 1 * s, max(1, s), C_TEXT);
    _tft.fillCircle(cx + 5 * s, cy - 1 * s, max(1, s - 1), C_BG);
  }
  // sonar arc + bubble
  int bx = cx + 17 * s, by = cy - s;
  _tft.drawCircle(bx, by, 2 * s, C_CYAN);
  _tft.drawPixel(bx + 3 * s, by - 2 * s, C_AMBER);
}

void UI::drawShark(int x, int y, int s, int phase) {
  // Original apex-shark sprite (30x20 at s=1): steel body, tooth-white belly,
  // amber/red eye, blood-red bite. phase bit0 = tail frame, bit1 = jaw chomp.
  int cx = x + 12 * s;
  int cy = y + 9 * s;
  uint16_t body = C_SEA;
  uint16_t belly = C_FOAM;
  uint16_t ink = C_BG;
  bool open = (phase & 2) != 0;
  int td = (phase & 1) ? s : -s;

  // tail crescent
  _tft.fillTriangle(x + 3 * s, cy, x - 2 * s, cy - 5 * s + td, x + 1 * s, cy,
                    body);
  _tft.fillTriangle(x + 3 * s, cy + s, x - 2 * s, cy + 5 * s + td, x + 1 * s,
                    cy + s, body);
  // dorsal fin
  _tft.fillTriangle(cx - 2 * s, cy - 4 * s, cx - 1 * s, cy - 10 * s,
                    cx - 7 * s, cy - 4 * s, body);
  // body + belly
  _tft.fillEllipse(cx, cy, 10 * s, 4 * s, body);
  _tft.fillEllipse(cx + s, cy + 2 * s, 7 * s, 2 * s, belly);
  // gill slits
  for (int g = 0; g < 3; g++)
    _tft.drawFastVLine(cx - 2 * s + g * 2 * s, cy - 2 * s, 4 * s,
                       skinMix(body, C_BG, 150));
  // snout + jaw
  if (open) {
    _tft.fillTriangle(cx + 7 * s, cy - 2 * s, cx + 16 * s, cy - 3 * s,
                      cx + 8 * s, cy + s, body);
    _tft.fillTriangle(cx + 7 * s, cy + 2 * s, cx + 15 * s, cy + 4 * s,
                      cx + 8 * s, cy + s, belly);
    _tft.fillTriangle(cx + 7 * s, cy - s, cx + 12 * s, cy, cx + 7 * s,
                      cy + 2 * s, C_BG);
    for (int t2 = 0; t2 < 4; t2++) {
      int tx = cx + (8 + t2 * 2) * s;
      _tft.drawPixel(tx, cy + 1, C_FOAM);
      _tft.drawPixel(tx, cy + 3 * s - 1, C_FOAM);
    }
    _tft.drawPixel(cx + 12 * s, cy - 2 * s, C_FOAM);
  } else {
    _tft.fillTriangle(cx + 7 * s, cy - s, cx + 17 * s, cy + s, cx + 7 * s,
                      cy + 3 * s, body);
    _tft.drawLine(cx + 8 * s, cy + 2 * s, cx + 15 * s, cy + 2 * s, ink);
  }
  // pectoral fin
  _tft.fillTriangle(cx - 1 * s, cy + 3 * s, cx - 4 * s, cy + 8 * s,
                    cx + 3 * s, cy + 4 * s, body);
  // eye
  _tft.fillCircle(cx + 5 * s, cy - 1 * s, max(1, s), C_MARK);
  _tft.drawPixel(cx + 5 * s, cy - 1 * s, C_FOAM);
}

void UI::drawBrand(int x, int y, bool big) {
  _tft.setTextDatum(TL_DATUM);
  const char *tag = themeTag();
  if (big) {
    _tft.setTextColor(C_GREEN, C_BG);
    _tft.drawString("CYDRA", x, y, 4);
    _tft.drawFastHLine(x, y + 25, 120, C_GREEN_DIM);
    _tft.setTextColor(C_AMBER, C_BG);
    _tft.drawString(tag, x + 2, y + 30, 2);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString("v" CYDRA_VERSION, x + 2, y + 48, 1);
  } else {
    _tft.setTextColor(C_GREEN, C_BG);
    _tft.drawString("CYDRA", x, y, 2);
    _tft.setTextColor(C_AMBER, C_BG);
    _tft.drawString("/", x + 62, y + 3, 1);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString(tag, x + 72, y + 3, 1);
  }
}

void UI::drawAperture(int x, int y, int s) {
  // Public build: a small aperture stand-in, no personal marks.
  _tft.drawCircle(x + 6 * s, y + 6 * s, 5 * s, C_AMBER);
  _tft.drawLine(x + 2 * s, y + 2 * s, x + 10 * s, y + 10 * s, C_AMBER);
  _tft.drawLine(x + 10 * s, y + 2 * s, x + 2 * s, y + 10 * s, C_AMBER);
}

void UI::globe(int cx, int cy, int r, float ang, uint16_t col) {
  const int rings = 5;
  const int seg = 26;
  const float pitch = 0.30f;
  float cp = cosf(pitch), sp = sinf(pitch);
  for (int i = 1; i <= rings; i++) {
    float lat = -PI / 2 + PI * i / (rings + 1);
    float y0 = sinf(lat) * r;
    float rr = cosf(lat) * r;
    int px = 0, py = 0;
    for (int s = 0; s <= seg; s++) {
      float lon = ang + 2.0f * PI * s / seg;
      float x = cosf(lon) * rr;
      float z = sinf(lon) * rr;
      int sx = cx + (int)x;
      int sy = cy + (int)(y0 * cp - z * sp * 0.6f);
      if (s) _tft.drawLine(px, py, sx, sy, z > 0 ? col : C_GREEN_DIM);
      px = sx;
      py = sy;
    }
  }
  for (int m = 0; m < 8; m++) {
    float lon = ang + 2.0f * PI * m / 8;
    int px = 0, py = 0;
    for (int s = 0; s <= seg; s++) {
      float lat = -PI / 2 + PI * s / seg;
      float x = cosf(lat) * cosf(lon) * r;
      float y = sinf(lat) * r;
      float z = cosf(lat) * sinf(lon) * r;
      int sx = cx + (int)x;
      int sy = cy + (int)(y * cp - z * sp * 0.6f);
      if (s) _tft.drawLine(px, py, sx, sy, z > 0 ? col : C_GREEN_DIM);
      px = sx;
      py = sy;
    }
  }
}

bool UI::waitTap(int &x, int &y, bool allowBoot) {
  // Let go of anything that was already held before arming the tap.
  uint32_t released = millis();
  while (_touch.pressed()) {
    delay(10);
    if (millis() - released > 500) break;
  }
  if (_touch.pressed()) {
    // Still held after the drain: wait for release (bounded) so a long press
    // does not fire a ghost tap when the finger finally lifts.
    uint32_t held = millis();
    while (_touch.pressed() && millis() - held < 3000) delay(10);
    if (_touch.pressed()) return false;
  }
  // Drop any latch left by the pre-arm finger so it cannot replay later.
  _touch.clearLatch();

  for (;;) {
    if (allowBoot && digitalRead(0) == LOW) {
      delay(25);
      if (digitalRead(0) == LOW) {
        while (digitalRead(0) == LOW) delay(10);
        return false;
      }
    }

    // Cheap panels drop samples while a finger lands. Collect for a short
    // window and accept the tap if at least two reads landed, instead of
    // requiring the finger to still be down at one exact instant.
    int hits = 0;
    long sumX = 0;
    long sumY = 0;
    uint32_t start = millis();
    while (millis() - start < 70) {
      int a, b;
      if (_touch.read(a, b)) {
        sumX += a;
        sumY += b;
        hits++;
      }
      delay(6);
    }

    // One clean sample is enough now that the driver bridges dropped reads;
    // demanding two was losing quick jabs on the edges of the panel.
    if (hits >= 1) {
      x = (int)(sumX / hits);
      y = (int)(sumY / hits);
      _touch.clearLatch();  // this tap is consumed here; do not replay it
      uint32_t rel = millis();
      while (_touch.pressed() && millis() - rel < 1500) delay(8);
      // The X in the header is a button on every screen that draws it.
      if (_backShown && y < HEADER_H + 8) return false;
      return true;
    }
    delay(5);
  }
}

bool UI::exitRequested(bool anyTap) {
  // Non-blocking BOOT check: require 25 ms of continuous low so a floating
  // pin or a bounce cannot fire; fires once per press, no while(LOW) stall.
  if (digitalRead(0) == LOW) {
    if (_bootLowAt < 0) _bootLowAt = (int32_t)millis();
    if (!_bootFired && (int32_t)millis() - _bootLowAt >= 25) {
      _bootFired = true;
      return true;
    }
  } else {
    _bootLowAt = -1;
    _bootFired = false;
  }

  int rx, ry;
  _touch.read(rx, ry);  // sample so a tap lands even in a slow loop
  int x, y;
  if (!_touch.peekLatch(x, y)) return false;
  if (!anyTap && (y < 0 || y >= HEADER_H + 8)) return false;
  _touch.clearLatch();
  return true;
}

bool UI::backTapped() {
  if (!_backShown) return false;
  // Latched, non-blocking: sample once, consume only header-band taps.
  int rx, ry;
  _touch.read(rx, ry);
  int x, y;
  if (!_touch.peekLatch(x, y)) return false;
  if (y < 0 || y >= HEADER_H + 8) return false;
  _touch.clearLatch();
  return true;
}

bool UI::textInput(const char *title, char *out, size_t maxLen) {
  int W = _tft.width();
  int H = _tft.height();
  if (maxLen < 2) return false;
  if (maxLen > 33) maxLen = 33;

  char buf[33] = "";
  // 0 = lowercase, 1 = uppercase, 2 = symbols. One grid, three layers, so
  // every printable ASCII password character is reachable on the device.
  uint8_t layer = 0;

  static const char *rows[4] = {
      "1234567890",
      "qwertyuiop",
      "asdfghjkl-",
      "zxcvbnm._/"
  };
  static const char *symRows[4] = {
      "!@#$%^&*()",
      "-_=+[]{};:",
      "'\"<>?,./\\|",
      "`~        "
  };

  const int keyH = 27;
  const int gap = 2;
  const int x0 = 6;
  const int keyW = (W - 2 * x0 - 9 * gap) / 10;
  const int y0 = 72;
  const int bottomY = 190;
  const int spX = 72;
  const int spW = W - spX - 94;
  const int delX = W - 94;
  const int okX = W - 46;

  auto draw = [&]() {
    paintBackground();
    header(title, true);

    _tft.fillRoundRect(8, 38, W - 16, 26, 6, C_PANEL);
    _tft.drawRoundRect(8, 38, W - 16, 26, 6, C_GREEN);
    _tft.drawFastHLine(14, 40, W - 28, shade(C_PANEL, 22));
    _tft.setTextDatum(TL_DATUM);
    _tft.setTextColor(C_TEXT, C_PANEL);
    // Keep the tail of the buffer visible: the field is 302 px wide and the
    // counter owns the right edge. Scroll one codepoint at a time so a long
    // SSID never paints over the counter or runs off the panel.
    const int maxTextW = W - 12 - 12 - 46;
    size_t blen = strlen(buf);
    size_t start = 0;
    while (start < blen && (int)((blen - start) * 12) > maxTextW) {
      start++;
      while (start < blen && ((uint8_t)buf[start] & 0xC0) == 0x80) start++;
    }
    _tft.drawString(buf + start, 12, 44, 2);

    int cx = 12 + (int)((blen - start) * 12);
    int cxMax = W - 56;
    if (cx > cxMax) cx = cxMax;
    if (cx < W - 30) _tft.drawFastHLine(cx, 58, 8, C_AMBER);

    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%u/%u", (unsigned)strlen(buf),
             (unsigned)(maxLen - 1));
    _tft.setTextDatum(TR_DATUM);
    _tft.setTextColor(C_MUTED, C_PANEL);
    _tft.drawString(cnt, W - 12, 54, 1);

    for (int r = 0; r < 4; r++) {
      for (int c = 0; c < 10; c++) {
        int x = x0 + c * (keyW + gap);
        int y = y0 + r * (keyH + gap);
        _tft.fillRoundRect(x + 1, y + 1, keyW, keyH - 1, 4, shade(C_PANEL, -30));
        _tft.fillRoundRect(x, y, keyW, keyH, 4, C_PANEL);
        _tft.drawRoundRect(x, y, keyW, keyH, 4, C_GREEN_DIM);
        _tft.drawFastHLine(x + 4, y + 2, keyW - 8, shade(C_PANEL, 28));
        char label[2] = {layer == 2 ? symRows[r][c] : rows[r][c], 0};
        if (layer == 1) label[0] = (char)toupper((unsigned char)label[0]);
        _tft.setTextDatum(MC_DATUM);
        _tft.setTextColor(C_TEXT, C_PANEL);
        if (label[0] != ' ') _tft.drawString(label, x + keyW / 2, y + keyH / 2, 2);
      }
    }

    _tft.fillRoundRect(6, bottomY, 62, 30, 6, layer ? C_GREEN : C_PANEL2);
    _tft.drawRoundRect(6, bottomY, 62, 30, 6, layer ? shade(C_GREEN, 46) : C_GREEN_DIM);
    _tft.setTextDatum(MC_DATUM);
    _tft.setTextColor(layer ? C_BG : C_TEXT, layer ? C_GREEN : C_PANEL2);
    _tft.drawString(layer == 0 ? "abc" : (layer == 1 ? "ABC" : "#+="), 37,
                    bottomY + 15, 1);

    _tft.fillRoundRect(spX, bottomY, spW, 30, 6, C_PANEL);
    _tft.drawRoundRect(spX, bottomY, spW, 30, 6, C_GREEN_DIM);
    _tft.setTextColor(C_TEXT, C_PANEL);
    _tft.drawString("SPACE", spX + spW / 2, bottomY + 15, 1);

    _tft.fillRoundRect(delX, bottomY, 42, 30, 6, C_PANEL);
    _tft.drawRoundRect(delX, bottomY, 42, 30, 6, C_AMBER);
    _tft.setTextColor(C_TEXT, C_PANEL);
    _tft.drawString("DEL", delX + 21, bottomY + 15, 1);

    _tft.fillRoundRect(okX, bottomY, 42, 30, 6, C_GREEN);
    _tft.drawRoundRect(okX, bottomY, 42, 30, 6, shade(C_GREEN, 50));
    _tft.drawFastHLine(okX + 6, bottomY + 2, 30, shade(C_GREEN, 46));
    _tft.setTextColor(C_BG, C_GREEN);
    _tft.drawString("OK", okX + 21, bottomY + 15, 2);
  };

  for (;;) {
    draw();
    int x, y;
    if (!waitTap(x, y, true)) return false;
    if (x < 48 && y < HEADER_H) return false;

    if (y >= bottomY && y < bottomY + 30) {
      if (x >= 6 && x < 68) {
        layer = (layer + 1) % 3;
        continue;
      }
      if (x >= spX && x < spX + spW) {
        size_t n = strlen(buf);
        if (n < maxLen - 1) {
          buf[n] = ' ';
          buf[n + 1] = 0;
        }
        continue;
      }
      if (x >= delX && x < delX + 42) {
        size_t n = strlen(buf);
        if (n > 0) buf[n - 1] = 0;
        continue;
      }
      if (x >= okX && x < okX + 42) {
        strncpy(out, buf, maxLen - 1);
        out[maxLen - 1] = 0;
        return true;
      }
      continue;
    }

    if (y >= y0 && y < y0 + 4 * (keyH + gap)) {
      int r = (y - y0) / (keyH + gap);
      int c = (x - x0) / (keyW + gap);
      if (r >= 0 && r < 4 && c >= 0 && c < 10) {
        int kx = x0 + c * (keyW + gap);
        int ky = y0 + r * (keyH + gap);
        if (x >= kx && x < kx + keyW && y >= ky && y < ky + keyH) {
          char ch = layer == 2 ? symRows[r][c] : rows[r][c];
          if (layer == 1) ch = (char)toupper((unsigned char)ch);
          size_t n = strlen(buf);
          if (ch != ' ' && n < maxLen - 1) {
            buf[n] = ch;
            buf[n + 1] = 0;
          }
        }
      }
    }
  }
}

void UI::drawIcon(int kind, int cx, int cy, uint16_t color, uint16_t bg) {
  uint8_t st = themeIcon();
  if (st == THEME_ICON_ANGULAR) {
    switch (kind) {
      case 0:  // signal bars
        _tft.fillRect(cx - 9, cy + 3, 4, 5, color);
        _tft.fillRect(cx - 3, cy, 4, 8, color);
        _tft.fillRect(cx + 3, cy - 3, 4, 11, color);
        break;
      case 1:  // angular rune
        _tft.drawLine(cx - 7, cy - 8, cx + 7, cy, color);
        _tft.drawLine(cx + 7, cy, cx - 7, cy + 8, color);
        _tft.drawLine(cx - 7, cy - 8, cx - 7, cy + 8, color);
        _tft.drawFastVLine(cx, cy - 8, 16, color);
        break;
      case 2:  // target square
        _tft.drawRect(cx - 9, cy - 9, 18, 18, color);
        _tft.drawRect(cx - 3, cy - 3, 6, 6, color);
        _tft.drawFastHLine(cx - 12, cy, 3, color);
        _tft.drawFastHLine(cx + 9, cy, 3, color);
        _tft.drawFastVLine(cx, cy - 12, 3, color);
        _tft.drawFastVLine(cx, cy + 9, 3, color);
        break;
      default:  // chip
        _tft.drawRect(cx - 8, cy - 7, 16, 14, color);
        _tft.drawRect(cx - 4, cy - 3, 8, 6, color);
        for (int i = -1; i <= 1; i++) {
          _tft.drawFastVLine(cx + i * 5, cy - 11, 4, color);
          _tft.drawFastVLine(cx + i * 5, cy + 7, 4, color);
        }
        _tft.drawFastHLine(cx - 12, cy - 3, 4, color);
        _tft.drawFastHLine(cx - 12, cy + 3, 4, color);
        _tft.drawFastHLine(cx + 8, cy - 3, 4, color);
        _tft.drawFastHLine(cx + 8, cy + 3, 4, color);
        break;
    }
    return;
  }
  if (st == THEME_ICON_DOT) {
    for (int i = -2; i <= 2; i++) {
      for (int j = -2; j <= 2; j++) {
        bool on = false;
        switch (kind) {
          case 0: on = (abs(i) + abs(j) <= 2); break;
          case 1: on = (abs(i) == abs(j)) || i == 0; break;
          case 2: on = (abs(i) == 2 || abs(j) == 2) || (i == 0 && j == 0); break;
          default: on = (abs(i) <= 1 && abs(j) <= 1) || abs(i) == 2 || abs(j) == 2; break;
        }
        if (on) _tft.fillRect(cx + i * 4 - 1, cy + j * 4 - 1, 3, 3, color);
      }
    }
    return;
  }
  if (st == THEME_ICON_RING) {
    switch (kind) {
      case 0:
        _tft.drawCircle(cx, cy + 2, 10, color);
        _tft.drawCircle(cx, cy + 2, 6, color);
        _tft.fillRect(cx - 11, cy + 3, 23, 10, bg);
        _tft.fillCircle(cx, cy + 3, 2, color);
        break;
      case 1:
        _tft.drawLine(cx, cy - 9, cx, cy + 9, color);
        _tft.drawLine(cx, cy - 9, cx + 8, cy - 4, color);
        _tft.drawLine(cx + 8, cy - 4, cx, cy + 2, color);
        _tft.drawLine(cx, cy - 2, cx + 8, cy + 4, color);
        _tft.drawLine(cx + 8, cy + 4, cx, cy + 9, color);
        _tft.drawCircle(cx, cy - 9, 2, color);
        _tft.drawCircle(cx, cy + 9, 2, color);
        break;
      case 2:
        _tft.drawCircle(cx, cy, 10, color);
        _tft.drawCircle(cx, cy, 5, color);
        _tft.drawFastHLine(cx - 13, cy, 5, color);
        _tft.drawFastHLine(cx + 8, cy, 5, color);
        _tft.drawFastVLine(cx, cy - 13, 5, color);
        _tft.drawFastVLine(cx, cy + 8, 5, color);
        break;
      default:
        _tft.drawCircle(cx, cy, 10, color);
        _tft.fillCircle(cx, cy, 4, color);
        _tft.fillCircle(cx - 12, cy, 1, color);
        _tft.fillCircle(cx + 12, cy, 1, color);
        _tft.fillCircle(cx, cy - 12, 1, color);
        _tft.fillCircle(cx, cy + 12, 1, color);
        break;
    }
    return;
  }
  switch (kind) {
    case 0:  // Wi-Fi: two arcs over a dot, erased out of solid circles
      _tft.drawCircle(cx, cy + 2, 9, color);
      _tft.drawCircle(cx, cy + 2, 5, color);
      _tft.fillRect(cx - 10, cy + 3, 21, 9, bg);
      _tft.fillCircle(cx, cy + 3, 2, color);
      break;
    case 1:  // Bluetooth rune
      _tft.drawLine(cx, cy - 9, cx, cy + 9, color);
      _tft.drawLine(cx, cy - 9, cx + 7, cy - 4, color);
      _tft.drawLine(cx + 7, cy - 4, cx, cy + 2, color);
      _tft.drawLine(cx, cy - 2, cx + 7, cy + 4, color);
      _tft.drawLine(cx + 7, cy + 4, cx, cy + 9, color);
      break;
    case 2:  // crosshair
      _tft.drawCircle(cx, cy, 8, color);
      _tft.drawFastHLine(cx - 11, cy, 5, color);
      _tft.drawFastHLine(cx + 7, cy, 5, color);
      _tft.drawFastVLine(cx, cy - 11, 5, color);
      _tft.drawFastVLine(cx, cy + 7, 5, color);
      _tft.fillCircle(cx, cy, 2, color);
      break;
    default:  // system chip
      _tft.drawRoundRect(cx - 8, cy - 7, 16, 14, 2, color);
      _tft.drawRect(cx - 4, cy - 3, 8, 6, color);
      for (int i = -1; i <= 1; i++) {
        _tft.drawFastVLine(cx + i * 5, cy - 11, 4, color);
        _tft.drawFastVLine(cx + i * 5, cy + 7, 4, color);
      }
      _tft.drawFastHLine(cx - 12, cy - 3, 4, color);
      _tft.drawFastHLine(cx - 12, cy + 3, 4, color);
      _tft.drawFastHLine(cx + 8, cy - 3, 4, color);
      _tft.drawFastHLine(cx + 8, cy + 3, 4, color);
      break;
  }
}

void UI::drawChevron(int x, int y, uint16_t color) {
  uint8_t st = themeIcon();
  if (st == THEME_ICON_ANGULAR) {
    _tft.drawLine(x, y, x + 6, y + 6, color);
    _tft.drawLine(x + 6, y + 6, x, y + 12, color);
    _tft.drawFastVLine(x + 1, y + 1, 10, color);
    return;
  }
  if (st == THEME_ICON_DOT) {
    _tft.fillRect(x + 1, y + 1, 3, 3, color);
    _tft.fillRect(x + 4, y + 4, 3, 3, color);
    _tft.fillRect(x + 7, y + 7, 3, 3, color);
    _tft.fillRect(x + 4, y + 10, 3, 3, color);
    _tft.fillRect(x + 1, y + 13, 3, 3, color);
    return;
  }
  for (int d = 0; d < 2; d++) {
    _tft.drawLine(x + d, y, x + 6 + d, y + 6, color);
    _tft.drawLine(x + 6 + d, y + 6, x + d, y + 12, color);
  }
}

uint16_t UI::shade(uint16_t c, int d) {
  int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  int rr = r * 255 / 31 + d, gg = g * 255 / 63 + d, bb = b * 255 / 31 + d;
  if (rr < 0) rr = 0; if (rr > 255) rr = 255;
  if (gg < 0) gg = 0; if (gg > 255) gg = 255;
  if (bb < 0) bb = 0; if (bb > 255) bb = 255;
  return _tft.color565(rr, gg, bb);
}

void UI::glassPanel(int x, int y, int w, int h, int r, uint16_t base) {
  uint8_t sh = themeShape();
  skinFill(_tft, x + 2, y + 3, w, h, r, shade(base, -34));
  skinFill(_tft, x, y, w, h, r, base);
  int cut = skinCut(sh, r, w, h);
  int rr = skinRadius(sh, r, w, h);
  int half = h / 2;
  if (sh == THEME_SHAPE_CHAMFER) {
    for (int i = cut + 1; i < half - 1 && i < cut + 9; i++) {
      int d = 24 - ((i - cut) * 32) / 8;
      _tft.drawFastHLine(x + cut + 1, y + i, w - 2 * cut - 2, shade(base, d));
    }
    _tft.drawFastHLine(x + cut + 1, y + h - 2, w - 2 * cut - 2, shade(base, -46));
  } else if (rr > 0) {
    for (int i = 2; i < half - 1; i++) {
      int d = 30 - (i * 60) / half;
      _tft.drawFastHLine(x + rr / 2, y + i, w - rr, shade(base, d));
    }
    _tft.drawFastHLine(x + rr, y + h - 2, w - 2 * rr, shade(base, -46));
  } else {
    _tft.drawFastHLine(x + 1, y + 1, w - 2, shade(base, 28));
    _tft.drawFastHLine(x + 1, y + 2, w - 2, shade(base, 12));
    _tft.drawFastHLine(x + 1, y + h - 2, w - 2, shade(base, -46));
  }
  skinBorder(_tft, x, y, w, h, r, skinMix(base, C_GREEN_DIM, 220), C_GREEN);
  _tft.fillRect(x + (sh == THEME_SHAPE_CHAMFER ? cut + 2 : 3), y + 2, 2, 2,
                shade(base, 90));
}

void UI::waitRelease(uint32_t maxMs) {
  uint32_t t0 = millis();
  while (millis() - t0 < maxMs) {
    int x, y;
    if (!_touch.read(x, y)) break;
    delay(5);
  }
  _touch.clearLatch();  // the handled press must not replay as a new tap
}

void UI::settleExit(uint32_t ms) {
  waitRelease(ms);
  uint32_t t0 = millis();
  while (digitalRead(0) == LOW && millis() - t0 < ms) delay(8);
}

void UI::drawTile(int x, int y, int w, int h, int index,
                  const char *label, const char *sub) {
  uint8_t tile = themeTile();
  glassPanel(x, y, w, h, 10, C_PANEL);
  if (tile != 2)
    skinStroke(_tft, x + 2, y + 2, w - 4, h - 4, 6, skinMix(C_PANEL, C_GREEN_DIM, 110));

  // left accent notch / fin wedge
  if (tile == 1) {
    _tft.fillTriangle(x + 6, y + 9, x + 6, y + 27, x + 12, y + 18, C_GREEN);
  } else if (tile == 2) {
    _tft.fillRect(x + 6, y + 9, 3, 18, C_MARK);
  } else {
    skinFill(_tft, x + 6, y + 9, 4, 18, 2, C_GREEN);
  }

  // index chip / tag
  uint16_t chipEdge = (tile == 1) ? C_SEA : C_GREEN_DIM;
  if (tile == 1) skinFill(_tft, x + 12, y + 6, 26, 13, 6, C_PANEL2);
  else if (tile == 2) {
    _tft.fillRect(x + 13, y + 6, 27, 13, C_PANEL2);
    skinStroke(_tft, x + 13, y + 6, 27, 13, 2, C_GREEN_DIM);
  } else skinFill(_tft, x + 12, y + 6, 26, 13, 3, C_PANEL2);
  if (tile != 2) skinStroke(_tft, x + 12, y + 6, 26, 13, 3, chipEdge);
  char idx[4];
  snprintf(idx, sizeof(idx), "%02d", index);
  termText(idx, x + 25, y + 9, 1, C_AMBER, C_PANEL2, TC_DATUM);

  // icon badge pinned top-right, clear of the label row below it
  int ix = x + w - 22, iy = y + 17;
  if (themeShape() == THEME_SHAPE_CHAMFER || tile == 2) {
    _tft.fillCircle(ix, iy, 13, C_PANEL2);
    _tft.drawCircle(ix, iy, 13, C_GREEN_DIM);
    if (tile == 2) {
      for (int g = 0; g < 3; g++)
        _tft.drawFastVLine(ix - 17 + g * 2, iy - 5, 10, C_SEA);
    }
  } else if (themeShape() == THEME_SHAPE_SHARP) {
    _tft.fillRect(ix - 12, iy - 12, 24, 24, C_PANEL2);
    _tft.drawRect(ix - 12, iy - 12, 24, 24, C_GREEN_DIM);
  } else {
    _tft.fillCircle(ix, iy, 13, C_PANEL2);
    _tft.drawCircle(ix, iy, 13, tile == 1 ? C_SEA : C_GREEN_DIM);
    if (tile == 1) _tft.drawCircle(ix, iy, 11, C_GREEN_DIM);
  }
  drawIcon(index - 1, ix, iy, C_GREEN, C_PANEL2);

  // label: largest face that fits, centred in the band between chip and hint
  char fitLabel[32];
  uint8_t lsz = (h >= 96) ? 4 : 3;  // 4x only on the taller 480x320 tiles
  int lw = w - 24;
  while (lsz > 1 && (int)strlen(label) * 6 * lsz > lw) lsz--;
  textFit(label, fitLabel, sizeof(fitLabel), lw, lsz);
  int ly = y + 32 + (h - 53 - 8 * (int)lsz) / 2;
  if (ly < y + 32) ly = y + 32;
  termText(fitLabel, x + 12, ly, lsz, C_TEXT, C_PANEL, TL_DATUM);

  // divider with accent ticks (wave / tooth variants per skin)
  int dy = y + h - 19;
  if (tile == 1) {
    for (int xx = 0; xx < w - 24; xx += 6) {
      int yy = dy + (int)(sinf((xx + 3) * 0.224f) + 0.5f);
      _tft.drawFastHLine(x + 12 + xx, yy, 6, shade(C_PANEL, 26));
    }
    _tft.drawFastHLine(x + 12, dy, 18, C_AMBER);
    _tft.drawFastHLine(x + 32, dy, 8, C_GREEN);
  } else if (tile == 2) {
    _tft.drawFastHLine(x + 12, dy, w - 24, shade(C_PANEL, 26));
    _tft.drawFastHLine(x + 12, dy, 28, C_MARK);
    for (int k = 0; k < 3; k++) {
      int fx = x + 14 + k * 10;
      _tft.fillTriangle(fx, dy - 3, fx + 8, dy - 3, fx + 4, dy + 3, C_FOAM);
    }
  } else {
    _tft.drawFastHLine(x + 12, dy, w - 24, shade(C_PANEL, 26));
    _tft.drawFastHLine(x + 12, dy, 18, C_AMBER);
    _tft.drawFastHLine(x + 32, dy, 8, C_GREEN);
  }

  // one-line hint: uppercase, clipped to the caption rail, tap chevron right
  char cap[32], fitCap[32];
  size_t n = strlen(sub);
  if (n > sizeof(cap) - 1) n = sizeof(cap) - 1;
  for (size_t i = 0; i < n; i++) cap[i] = (char)toupper((unsigned char)sub[i]);
  cap[n] = 0;
  textFit(cap, fitCap, sizeof(fitCap), w - 40, 1);
  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_PANEL);
  _tft.drawString(fitCap, x + 12, y + h - 13, 1);
  drawChevron(x + w - 22, y + h - 16, C_GREEN_DIM);
}

int UI::home(const char *title, const char *const *labels,
             const char *const *subs, int count) {
  int W = _tft.width();
  int H = _tft.height();
  if (count < 1) return -1;
  if (count > 4) count = 4;

  // Hero band: lens mark + wordmark/tagline left, animated globe or mascot
  // in the gap, mode pill + version right. Same layout on 320x240 and
  // 480x320; the band only grows a little on the taller panel.
  const bool flip = themeLayout() == 1;
  const bool peng = themePenguin();
  const bool big = H >= 300;
  const int heroH = big ? 66 : 52;
  const int heroX = 4, heroY = 3;
  const int heroW = W - 8, heroBH = heroH - 8;
  const int panelCY = heroY + heroBH / 2;
  const int m = 8;
  const int gap = 8;
  const int top = heroH + 6;
  int tileW = (W - m * 2 - gap) / 2;
  int tileH = (H - top - FOOTER_H - 6 - gap) / 2;
  const int lTop = heroH + 6;
  const int lGap = 6;
  int lH = (H - lTop - FOOTER_H - 6 - (count - 1) * lGap) / count;

  auto rectOf = [&](int i, int &x, int &y, int &w, int &h) {
    if (flip) {
      x = 8; y = lTop + i * (lH + lGap); w = W - 16; h = lH;
    } else {
      x = m + (i % 2) * (tileW + gap); y = top + (i / 2) * (tileH + gap);
      w = tileW; h = tileH;
    }
  };

  // Hero geometry shared by the painter and the animation loop.
  const int markR = big ? 15 : 12;
  const int markCX = heroX + 5 + markR;
  const int brandX = markCX + markR + (big ? 7 : 6);
  const uint8_t wordSz = big ? 4 : 3;
  const uint8_t tagSz = big ? 2 : 1;
  const char *word = "CYDRA";
  const char *tag = themeTag();
  const int brandEnd = brandX + (int)strlen(word) * 6 * wordSz;
  const int pillW = 54, pillH = 16;
  const int pillX = W - 8 - pillW;
  const int blockTop = heroY + (heroBH - 28) / 2;
  const int pillY = blockTop;
  const int verY = blockTop + 20;
  const int midL = brandEnd + 6;
  const int midR = pillX - 8;
  const int globeR = big ? 13 : 11;
  const int globeX = (midL + midR) / 2;
  const int globeY = panelCY;
  const int walkMin = midL + 2;
  const int walkMax = midR - 20;
  const int pengY = panelCY - 11;
  const int ruleY = heroH - 2;
  const int pulseW = big ? 26 : 18;
  const int pulseMax = W - 28 - pulseW;

  auto capSub = [&](char *cap, size_t capSize, const char *sub) {
    size_t n = strlen(sub);
    if (n > capSize - 1) n = capSize - 1;
    for (size_t i = 0; i < n; i++) cap[i] = (char)toupper((unsigned char)sub[i]);
    cap[n] = 0;
  };

  auto drawRow = [&](int i) {
    int x, y, w, h;
    rectOf(i, x, y, w, h);
    if (flip) {
      skinFill(_tft, x + 1, y + 2, w, h, 8, shade(C_PANEL, -34));
      skinFill(_tft, x, y, w, h, 8, C_PANEL);
      _tft.fillRect(x, y + 5, 4, h - 10, C_GREEN);
      skinBorder(_tft, x, y, w, h, 8, C_GREEN_DIM, C_AMBER);
      char num[4];
      snprintf(num, sizeof(num), "%02d", i + 1);
      int ty = y + (h - 27) / 2;
      termText(num, x + 14, ty + 1, 2, C_GREEN, C_PANEL, TL_DATUM);
      char fitL[32];
      textFit(labels[i], fitL, sizeof(fitL), w - 96, 2);
      termText(fitL, x + 46, ty, 2, C_TEXT, C_PANEL, TL_DATUM);
      char cap[36], fitC[36];
      capSub(cap, sizeof(cap), subs[i]);
      textFit(cap, fitC, sizeof(fitC), w - 96, 1);
      _tft.setTextDatum(TL_DATUM);
      _tft.setTextColor(C_MUTED, C_PANEL);
      _tft.drawString(fitC, x + 46, ty + 18, 1);
      drawChevron(x + w - 26, y + h / 2 - 6, C_GREEN);
    } else {
      drawTile(x, y, w, h, i + 1, labels[i], subs[i]);
    }
  };

  // CYDRA lens mark: concentric rings, an amber iris of six blades and a
  // specular glint. Painted once per home repaint, so the animation loop
  // never touches it.
  auto drawLens = [&](int cx, int cy, int r, float spin) {
    _tft.fillCircle(cx, cy, r, C_PANEL2);
    _tft.drawCircle(cx, cy, r, C_GREEN);
    _tft.drawCircle(cx, cy, r - 1, C_GREEN_DIM);
    _tft.drawCircle(cx, cy, r * 3 / 5, C_GREEN_DIM);
    for (int k = 0; k < 6; k++) {
      float a = k * (PI / 3.0f) + spin;
      int x1 = cx + (int)(cosf(a) * (r - 2));
      int y1 = cy + (int)(sinf(a) * (r - 2));
      int x2 = cx + (int)(cosf(a + 1.0f) * (r / 2));
      int y2 = cy + (int)(sinf(a + 1.0f) * (r / 2));
      _tft.drawLine(x1, y1, x2, y2, C_AMBER);
    }
    _tft.fillCircle(cx, cy, r / 4, C_AMBER);
    _tft.drawPixel(cx - r / 3, cy - r / 3, C_TEXT);
  };

  auto drawHero = [&]() {
    skinFill(_tft, heroX + 2, heroY + 3, heroW, heroBH, 8, shade(C_PANEL, -34));
    skinFill(_tft, heroX, heroY, heroW, heroBH, 8, C_PANEL);
    skinBorder(_tft, heroX, heroY, heroW, heroBH, 8, shade(C_PANEL, 55), C_AMBER);
    uint8_t hdr = themeHeader();
    if (hdr == 2) {  // sonar arcs on the left inner edge
      for (int k = 0; k < 2; k++) {
        int rr = 8 + k * 4;
        for (int a = -70; a <= 70; a += 14) {
          int x1 = heroX + 8 + (int)(cosf(a * PI / 180.0f) * rr);
          int y1 = panelCY + (int)(sinf(a * PI / 180.0f) * rr);
          int x2 = heroX + 8 + (int)(cosf((a + 14) * PI / 180.0f) * rr);
          int y2 = panelCY + (int)(sinf((a + 14) * PI / 180.0f) * rr);
          if (x1 < heroX + 6) x1 = heroX + 6;
          if (x2 < heroX + 6) x2 = heroX + 6;
          _tft.drawLine(x1, y1, x2, y2, k ? C_GREEN_DIM : C_SEA);
        }
      }
    } else if (hdr == 3) {  // fin brackets + red bite corner marks
      _tft.drawFastHLine(heroX + 3, heroY + 3, 10, C_GREEN_DIM);
      _tft.drawFastVLine(heroX + 3, heroY + 3, 8, C_GREEN_DIM);
      _tft.drawFastHLine(heroX + heroW - 13, heroY + heroBH - 4, 10, C_GREEN_DIM);
      _tft.drawFastVLine(heroX + heroW - 4, heroY + heroBH - 11, 8, C_GREEN_DIM);
      _tft.drawFastHLine(heroX + heroW - 13, heroY + 3, 10, C_MARK);
      _tft.drawFastHLine(heroX + 3, heroY + heroBH - 4, 10, C_MARK);
    } else {
      if (themeShape() == THEME_SHAPE_ROUNDED || themeShape() == THEME_SHAPE_PILL)
        _tft.drawFastHLine(heroX + 8, heroY + 1, heroW - 16, shade(C_PANEL, 28));
      // viewfinder corner ticks on the open left edge
      _tft.drawFastHLine(heroX + 4, heroY + 4, 8, C_AMBER);
      _tft.drawFastVLine(heroX + 4, heroY + 4, 8, C_AMBER);
      _tft.drawFastHLine(heroX + 4, heroY + heroBH - 5, 8, C_AMBER);
      _tft.drawFastVLine(heroX + 4, heroY + heroBH - 12, 8, C_AMBER);
    }

    drawLens(markCX, panelCY, markR, 0.35f);

    int wordH = 8 * (int)wordSz;
    int tagH = 8 * (int)tagSz;
    int gapY = big ? 3 : 2;
    int wy = panelCY - (wordH + gapY + tagH) / 2;
    termText(word, brandX, wy, wordSz, C_GREEN, C_PANEL, TL_DATUM);
    termText(tag, brandX + 1, wy + wordH + gapY, tagSz, C_AMBER, C_PANEL, TL_DATUM);

    // Mode pill + firmware version, right-aligned inside the hero panel.
    bool apOn = (WiFi.getMode() & WIFI_AP) != 0;
    bool staOn = WiFi.status() == WL_CONNECTED;
    const char *mode = apOn ? "AP ON" : (staOn ? "STA" : "LOCAL");
    uint16_t pbg = apOn ? C_AMBER : (staOn ? C_GREEN : C_PANEL2);
    uint16_t pfg = (apOn || staOn) ? C_BG : C_MUTED;
    pill(pillX, pillY, pillW, pillH, mode, pfg, pbg);
    _tft.setTextDatum(TR_DATUM);
    _tft.setTextColor(C_MUTED, C_PANEL);
    _tft.drawString("v" CYDRA_VERSION, W - 10, verY, 1);
    _tft.setTextDatum(TL_DATUM);

    // Accent rules under the panel; the pulse dash rides the green rule.
    if (hdr == 2) {
      for (int xx = 0; xx < W; xx += 6) {
        int yy = heroH - 3 + (int)(sinf(xx * 0.0785f) + 0.5f);
        _tft.drawFastHLine(xx, yy, 6, C_PANEL2);
      }
      _tft.drawFastHLine(0, heroH - 2, W, C_GREEN);
    } else if (hdr == 3) {
      _tft.fillRect(0, heroH - 5, W, 5, C_BG);
      _tft.drawFastHLine(0, heroH - 3, W, C_PANEL2);
      _tft.drawFastHLine(0, heroH - 2, W, C_GREEN);
    } else {
      _tft.drawFastHLine(0, heroH - 3, W, C_PANEL2);
      _tft.drawFastHLine(0, heroH - 2, W, C_GREEN);
    }
    _tft.drawFastHLine(8, ruleY, pulseW, C_AMBER);
  };

  for (;;) {
    paintBackground();
    _backShown = false;
    drawHero();
    for (int i = 0; i < count; i++) drawRow(i);
    char hint[48];
    snprintf(hint, sizeof(hint), "TAP A PANEL  //  %s", themeTag());
    footer(hint);
    (void)title;

    int x = 0, y = 0;
    float ang = 0.0f;
    uint32_t spin = 0;
    uint32_t mascTick = 0;
    int pulseX = 8;
    int tick = 0;
    uint8_t ms = themeMascot();
    bool swimmer = ms == THEME_MASCOT_DOLPHIN || ms == THEME_MASCOT_SHARK;
    bool peng = ms == THEME_MASCOT_PENGUIN;
    bool apertureAnim = ms == THEME_MASCOT_APERTURE;
    static int pengX = 0;
    static int swimX = 0;
    if (pengX < walkMin || pengX > walkMax) pengX = walkMin;
    int swimMax = walkMax - 14;
    if (swimMax < walkMin) swimMax = walkMin;
    if (swimX < walkMin || swimX > swimMax) swimX = walkMin;
    bool got = false;
    for (;;) {
      if (digitalRead(0) == LOW) {
        delay(25);
        if (digitalRead(0) == LOW) {
          while (digitalRead(0) == LOW) delay(10);
          return -1;
        }
      }
      if (_touch.read(x, y)) {
        got = true;
        break;
      }
      if (millis() - spin > 110) {
        spin = millis();
        _tft.drawFastHLine(pulseX, ruleY, pulseW, C_GREEN);
        pulseX += 6;
        if (pulseX > pulseMax) pulseX = 8;
        _tft.drawFastHLine(pulseX, ruleY, pulseW, C_AMBER);
        tick++;
      }
      uint32_t step = themeSpeed();
      if (step < 90) step = 90;
      if (millis() - mascTick > step) {
        mascTick = millis();
        if (peng) {
          _tft.fillRect(pengX - 4, pengY - 3, 24, 29, C_PANEL);
          drawPenguin(pengX, pengY, 1);
          pengX += 4;
          if (pengX > walkMax) pengX = walkMin;
        } else if (swimmer) {
          _tft.fillRect(swimX - 5, globeY - 14, 44, 28, C_PANEL);
          if (ms == THEME_MASCOT_DOLPHIN)
            drawDolphin(swimX, globeY - 10 + (tick & 1), 1, tick % 6);
          else
            drawShark(swimX, globeY - 8, 1, tick % 8);
          swimX += 3;
          if (swimX > swimMax) swimX = walkMin;
        } else if (apertureAnim) {
          int gr = globeR + 2;
          _tft.fillRect(globeX - gr, globeY - gr, gr * 2, gr * 2, C_PANEL);
          drawLens(globeX, globeY, globeR, tick * 0.24f);
        } else {
          int gr = globeR + 2;
          _tft.fillRect(globeX - gr, globeY - gr, gr * 2, gr * 2, C_PANEL);
          globe(globeX, globeY, globeR, ang, C_GREEN);
          ang += 0.36f;
          if (ang > 6.28318f) ang -= 6.28318f;
        }
      }
      delay(8);
    }
    if (!got) return -1;

    int hit = -1;
    for (int i = 0; i < count; i++) {
      int tx, ty, tw, th;
      rectOf(i, tx, ty, tw, th);
      if (x >= tx && x < tx + tw && y >= ty && y < ty + th) { hit = i; break; }
    }
    if (hit >= 0) {
      // Pressed state is painted while the finger is still down.
      int tx, ty, tw, th;
      rectOf(hit, tx, ty, tw, th);
      if (flip) {
        skinStroke(_tft, tx, ty, tw, th, 8, C_AMBER);
        skinStroke(_tft, tx + 1, ty + 1, tw - 2, th - 2, 7, C_AMBER);
        _tft.fillRect(tx, ty + 5, 4, th - 10, C_AMBER);
      } else {
        skinStroke(_tft, tx, ty, tw, th, 10, C_AMBER);
        skinStroke(_tft, tx + 2, ty + 2, tw - 4, th - 4, 8, C_AMBER);
        skinFill(_tft, tx + 12, ty + 6, 26, 13, 3, C_AMBER);
        char idx[4];
        snprintf(idx, sizeof(idx), "%02d", hit + 1);
        termText(idx, tx + 25, ty + 9, 1, C_BG, C_AMBER, TC_DATUM);
        skinFill(_tft, tx + 6, ty + 9, 4, 18, 2, C_AMBER);
        _tft.drawCircle(tx + tw - 22, ty + 17, 14, C_AMBER);
      }
    }
    for (int i = 0; i < 120 && _touch.read(x, y); i++) delay(6);
    if (hit >= 0) {
      delay(90);
      return hit;
    }
  }
}

int UI::menu(const char *title, const char *const *items, int count, bool back) {
  int W = _tft.width();
  int H = _tft.height();
  const bool flip = themeLayout() == 1;
  int visible = (H - MENU_TOP - FOOTER_H) / MENU_ROW_H;
  if (visible < 1) visible = 1;
  int first = 0;
  const int GUT = UI_GUTTER;
  const int rx = 4;
  const int rw = W - rx - GUT;   // rows end where the gutter band begins
  const int bh = MENU_ROW_H - 6;

  auto drawRow = [&](int i, bool hot) {
    int y = MENU_TOP + i * MENU_ROW_H + 2;
    int idx = first + i + 1;
    char num[4];
    snprintf(num, sizeof(num), "%02d", idx);
    if (flip) {
      skinFill(_tft, rx, y, rw, bh, 3, hot ? C_SEL : C_PANEL);
      skinStroke(_tft, rx, y, rw, bh, 3, hot ? C_AMBER : C_GREEN_DIM);
      _tft.fillRect(rx, y, 4, bh, hot ? C_AMBER : C_GREEN);
      int iw = rw - 92;
      uint8_t isz = 3;
      if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
      char fitItem[48];
      textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
      termText(fitItem, rx + 16,
               isz == 3 ? y + 6 : (isz == 2 ? y + 10 : y + 14), isz,
               hot ? C_AMBER : C_TEXT, C_PANEL, TL_DATUM);
      termText(num, rx + rw - 46, y + 11, 2, hot ? C_AMBER : C_GREEN_DIM,
               C_PANEL, TR_DATUM);
      drawChevron(rx + rw - 24, y + bh / 2 - 6, hot ? C_AMBER : C_GREEN);
    } else {
      glassPanel(rx, y, rw, bh, 8, hot ? C_SEL : C_PANEL);
      skinStroke(_tft, rx, y, rw, bh, 8, hot ? C_AMBER : C_GREEN_DIM);
      if (hot) _tft.fillRect(rx + 2, y + 8, 3, bh - 16, C_AMBER);
      int cx0 = rx + 8, cy0 = y + (bh - 26) / 2;
      if (themeShape() == THEME_SHAPE_PILL || (themeShape() == THEME_SHAPE_ROUNDED && themeHeader() == 2)) {
        _tft.fillCircle(cx0 + 15, cy0 + 13, 13, hot ? C_AMBER : C_PANEL2);
        if (!hot) _tft.drawCircle(cx0 + 15, cy0 + 13, 13, C_GREEN_DIM);
      } else {
        skinFill(_tft, cx0, cy0, 30, 26, 6, hot ? C_AMBER : C_PANEL2);
        if (!hot) skinStroke(_tft, cx0, cy0, 30, 26, 6, C_GREEN_DIM);
      }
      termText(num, cx0 + 15, cy0 + 6, 2, hot ? C_BG : C_GREEN,
               hot ? C_AMBER : C_PANEL2, TC_DATUM);
      int iw = rw - 48 - 34;
      uint8_t isz = 3;
      if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
      char fitItem[48];
      textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
      termText(fitItem, rx + 48, isz == 3 ? y + 8 : y + 12, isz,
               hot ? C_AMBER : C_TEXT, C_PANEL, TL_DATUM);
      drawChevron(rx + rw - 22, y + bh / 2 - 6, hot ? C_AMBER : C_GREEN);
    }
  };

  for (;;) {
    paintBackground();
    header(title, back);

    for (int i = 0; i < visible && first + i < count; i++) drawRow(i, false);

    // Right-hand rail: the pager is drawn and hit-tested only inside
    // [W - GUT, W), so row taps near the edge never trigger paging.
    int cxg = W - GUT / 2;
    if (count > visible) {
      int trackX = cxg - 2;
      int trackY = MENU_TOP + 14;
      int trackH = visible * MENU_ROW_H - 28;
      skinFill(_tft, trackX, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * visible / count;
      if (knobH < 14) knobH = 14;
      int span = count - visible;
      int knobY = trackY + (trackH - knobH) * (span > 0 ? first / span : 0);
      skinFill(_tft, trackX, knobY, 4, knobH, 2, C_AMBER);
      uint16_t upC = first > 0 ? C_AMBER : C_GREEN_DIM;
      _tft.fillTriangle(cxg - 5, MENU_TOP + 11, cxg + 5, MENU_TOP + 11, cxg,
                        MENU_TOP + 2, upC);
      uint16_t dnC = (first + visible < count) ? C_AMBER : C_GREEN_DIM;
      _tft.fillTriangle(cxg - 5, H - FOOTER_H - 12, cxg + 5, H - FOOTER_H - 12,
                        cxg, H - FOOTER_H - 3, dnC);
    }

    char foot[64];
    int lastRow = first + visible;
    if (lastRow > count) lastRow = count;
    if (count > visible) {
      snprintf(foot, sizeof(foot), "%d-%d/%d  %sSIDE=PAGE  TAP=OPEN",
               first + 1, lastRow, count, back ? "X=BACK  " : "");
    } else {
      snprintf(foot, sizeof(foot), "%d/%d  %sTAP=OPEN", count, count,
               back ? "X=BACK  " : "");
    }
    footer(foot);

    int x = 0, y = 0;
    bool got = false;
    uint32_t anim = millis();
    int phase = 0;
    for (;;) {
      if (digitalRead(0) == LOW) {
        delay(25);
        if (digitalRead(0) == LOW) {
          while (digitalRead(0) == LOW) delay(10);
          break;
        }
      }
      if (_touch.read(x, y)) {
        got = true;
        break;
      }
      uint8_t mms = themeMascot();
      bool headMove = mms == THEME_MASCOT_PENGUIN || mms == THEME_MASCOT_DOLPHIN ||
                      mms == THEME_MASCOT_SHARK;
      if (headMove && millis() - anim > 170) {
        anim = millis();
        phase ^= 1;
        _tft.fillRect(W - 58, 1, 54, 29, C_PANEL);
        if (mms == THEME_MASCOT_PENGUIN) drawPenguin(W - 52, phase ? 4 : 6, 1);
        else if (mms == THEME_MASCOT_DOLPHIN)
          drawDolphin(W - 52, phase ? 3 : 4, 1, phase ? 1 : 0);
        else drawShark(W - 54, phase ? 2 : 1, 1, phase ? 5 : 0);
      }
      delay(6);
    }
    if (!got) {
      if (back) return -1;
      continue;
    }
    if (back && y >= 0 && y < HEADER_H + 8) {
      settleExit(1000);
      return -1;
    }

    // Light the pressed row immediately.
    auto rowAt = [&](int px, int py) -> int {
      if (px < rx || px >= W - GUT || py < MENU_TOP + 2) return -1;
      int row = (py - (MENU_TOP + 2)) / MENU_ROW_H;
      if (row < 0 || row >= visible || first + row >= count) return -1;
      int ry = MENU_TOP + row * MENU_ROW_H + 2;
      if (py >= ry + bh) return -1;
      return row;
    };
    if (rowAt(x, y) >= 0) {
      drawRow(rowAt(x, y), true);
      delay(55);
    }

    // Hold and drag to scroll: every row of travel pages the list by one.
    int dragY = y;
    int startX = x, startY = y;
    bool dragged = false;
    bool moved = false;
    bool lifted = false;
    for (int i = 0; i < 200; i++) {
      int cx, cy;
      if (!_touch.read(cx, cy)) { lifted = true; break; }
      if (abs(cy - startY) > MENU_ROW_H / 2 || abs(cx - startX) > 24) moved = true;
      int dy = cy - dragY;
      if (dy >= MENU_ROW_H) {
        if (first > 0) { first--; dragged = true; }
        dragY = cy;
      } else if (dy <= -MENU_ROW_H) {
        if (first + visible < count) { first++; dragged = true; }
        dragY = cy;
      }
      delay(6);
    }
    if (!lifted) {
      // Still down after the whole drag window: long hold, not a tap. Cancel
      // and drain so a stuck finger never arms the next screen.
      waitRelease(1200);
      continue;
    }
    if (dragged || moved) continue;

    if (x >= W - GUT) {
      if (count > visible) {
        if (y < H / 2) {
          first -= visible;
          if (first < 0) first = 0;
        } else {
          first += visible;
          if (first > count - visible) first = count - visible;
          if (first < 0) first = 0;
        }
      }
      continue;
    }

    int row = rowAt(x, y);
    if (row >= 0) {
      drawRow(row, true);
      delay(90);
      waitRelease(800);  // drain any residual press before the next screen
      return first + row;
    }
  }
}

bool UI::waitRawPress(int &rx, int &ry) {
  uint32_t _t0 = millis();
  for (;;) {
    if (millis() - _t0 > 30000) return false;
    if (digitalRead(0) == LOW) {
      // Require a deliberate one-second hold. A floating/low BOOT pin at
      // power-on used to skip the wizard instantly and leave fallback mapping.
      uint32_t held = millis();
      while (digitalRead(0) == LOW && millis() - held < 1000) delay(10);
      if (digitalRead(0) == LOW) return false;
    }
    if (_touch.readRaw(rx, ry)) {
      // Accept the first solid sample; a second one just refines it. Requiring
      // two presses 30 ms apart made quick taps disappear on this panel.
      delay(15);
      int a, b;
      if (_touch.readRaw(a, b)) {
        rx = a;
        ry = b;
      }
      while (_touch.readRaw(a, b)) delay(10);
      return true;
    }
    delay(10);
  }
}

void UI::drawCalTarget(int x, int y) {
  _tft.fillCircle(x, y, 20, C_AMBER);
  _tft.drawCircle(x, y, 26, C_AMBER);
  _tft.drawCircle(x, y, 9, C_BG);
  _tft.drawFastHLine(x - 34, y, 12, C_AMBER);
  _tft.drawFastHLine(x + 23, y, 12, C_AMBER);
  _tft.drawFastVLine(x, y - 34, 12, C_AMBER);
  _tft.drawFastVLine(x, y + 23, 12, C_AMBER);
}

void UI::calibrateTouch() {
  int W = _tft.width();
  int H = _tft.height();
  TouchCal previous = _touch.cal;
  bool previousValid = previous.valid;

  // Don't let a finger that was already resting on the panel become the
  // first corner sample.
  uint32_t rel = millis();
  while (_touch.pressed() && millis() - rel < 2000) delay(10);

  for (int attempt = 0; attempt < 5; attempt++) {
    int pts[4][2];
    const char *labels[4] = {
      "TAP TOP-LEFT DOT",
      "TAP TOP-RIGHT DOT",
      "TAP BOTTOM-RIGHT DOT",
      "TAP BOTTOM-LEFT DOT"
    };
    int tx[4] = { TOUCH_CAL_INSET, W - 1 - TOUCH_CAL_INSET,
                  W - 1 - TOUCH_CAL_INSET, TOUCH_CAL_INSET };
    int ty[4] = { TOUCH_CAL_INSET, TOUCH_CAL_INSET,
                  H - 1 - TOUCH_CAL_INSET, H - 1 - TOUCH_CAL_INSET };

    bool ok = true;
    for (int i = 0; i < 4; i++) {
      paintBackground();
      header("CALIBRATION", false);
      _tft.setTextDatum(TC_DATUM);
      _tft.setTextColor(C_TEXT, C_BG);
      _tft.drawString(labels[i], W / 2, H / 2 - 10, 2);
      _tft.setTextColor(C_MUTED, C_BG);
      _tft.drawString("tap the orange dot, then lift", W / 2, H / 2 + 16, 1);
      _tft.setTextColor(C_MUTED, C_BG);
      _tft.drawString("hold BOOT 1s = skip", W / 2, H - 16, 1);
      drawCalTarget(tx[i], ty[i]);

      int rx, ry;
      if (!waitRawPress(rx, ry)) {
        ok = false;
        break;
      }
      pts[i][0] = rx;
      pts[i][1] = ry;
      Serial.printf("[CAL] corner %d raw %d,%d\n", i, rx, ry);
      _tft.fillCircle(tx[i], ty[i], 9, C_GOOD);
      delay(220);
    }

    if (!ok) {
      paintBackground();
      _tft.setTextDatum(TC_DATUM);
      _tft.setTextColor(C_MUTED, C_BG);
      _tft.drawString("Calibration skipped.", W / 2, H / 2 - 10, 2);
      _tft.drawString("Touch uses fallback mapping.", W / 2, H / 2 + 12, 1);
      delay(1200);
      return;
    }

    TouchCal c;

    // Decide axis assignment from both the top/bottom edges and the
    // left/right edges. A single sloppy corner can no longer flip the whole
    // map, which was the source of the "always stuck on the left" calibration.
    int xVarTop = abs(pts[1][0] - pts[0][0]) + abs(pts[2][0] - pts[3][0]);
    int yVarTop = abs(pts[1][1] - pts[0][1]) + abs(pts[2][1] - pts[3][1]);
    c.xFromY = yVarTop > xVarTop;

    int xVarLeft = abs(pts[3][0] - pts[0][0]) + abs(pts[2][0] - pts[1][0]);
    int yVarLeft = abs(pts[3][1] - pts[0][1]) + abs(pts[2][1] - pts[1][1]);
    c.yFromX = xVarLeft > yVarLeft;

    auto rawXA = [&](int i) { return c.xFromY ? pts[i][1] : pts[i][0]; };
    auto rawYA = [&](int i) { return c.yFromX ? pts[i][0] : pts[i][1]; };

    // Average the two left taps and the two right taps instead of taking a
    // raw min/max over all four. One bad corner used to stretch the map and
    // pin every touch to one edge.
    int xL = (rawXA(0) + rawXA(3)) / 2;
    int xR = (rawXA(1) + rawXA(2)) / 2;
    c.xInv = xR < xL;
    c.xMin = min(xL, xR);
    c.xMax = max(xL, xR);

    int yT = (rawYA(0) + rawYA(1)) / 2;
    int yB = (rawYA(3) + rawYA(2)) / 2;
    c.yInv = yB < yT;
    c.yMin = min(yT, yB);
    c.yMax = max(yT, yB);

    bool sane = (c.xMax - c.xMin > 300) && (c.yMax - c.yMin > 300);
    bool axisOk = (c.xFromY == c.yFromX) &&
                  max(xVarTop, yVarTop) > 250 &&
                  max(xVarLeft, yVarLeft) > 250;

    Serial.printf("[CAL] map xFromY=%d xInv=%d x[%d..%d] yFromX=%d yInv=%d y[%d..%d] xVar=%d,%d yVar=%d,%d\n",
                  c.xFromY, c.xInv, c.xMin, c.xMax,
                  c.yFromX, c.yInv, c.yMin, c.yMax,
                  xVarTop, yVarTop, xVarLeft, yVarLeft);

    if (!sane || !axisOk) {
      paintBackground();
      _tft.setTextDatum(TC_DATUM);
      _tft.setTextColor(C_BAD, C_BG);
      _tft.drawString("BAD AXIS MAPPING - RETRY", W / 2, H / 2, 2);
      delay(1200);
      continue;
    }

    c.valid = true;
    _touch.cal = c;

    // Verify with a center tap before committing.
    paintBackground();
    header("TOUCH CHECK", false);
    _tft.setTextDatum(TC_DATUM);
    _tft.setTextColor(C_TEXT, C_BG);
    _tft.drawString("TAP THE CENTER DOT", W / 2, H / 2 - 55, 2);
    drawCalTarget(W / 2, H / 2);

    int vx = W / 2, vy = H / 2;
    uint32_t tapStart = millis();
    while (!_touch.read(vx, vy)) {
      if (millis() - tapStart > 12000) break;   // dead panel: bail out
      delay(8);
    }
    if (millis() - tapStart > 12000) {
      _touch.cal = previous;
      continue;
    }
    for (int i = 0; i < 120 && _touch.read(vx, vy); i++) delay(6);
    int offX = abs(vx - W / 2);
    int offY = abs(vy - H / 2);
    Serial.printf("[CAL] center tap %d,%d off %d,%d raw %d,%d\n",
                  vx, vy, offX, offY, _touch.rawX(), _touch.rawY());

    _tft.drawCircle(vx, vy, 7, C_BAD);
    _tft.fillCircle(vx, vy, 2, C_BAD);

    if (offX > W / 8 || offY > H / 8) {
      char msg[48];
      snprintf(msg, sizeof(msg), "OFF BY %d,%d PX - RETRY", offX, offY);
      _tft.setTextColor(C_BAD, C_BG);
      _tft.drawString(msg, W / 2, H / 2 + 70, 1);
      delay(1100);
      _touch.cal = previous;   // never leave a failed map active
      continue;
    }

    _touch.saveCalibration();
    Preferences _pv;
    _pv.begin("cydcal", true);
    bool saved = _pv.getUShort("magic", 0) == CAL_MAGIC;
    _pv.end();

    paintBackground();
    _tft.setTextDatum(TC_DATUM);
    _tft.setTextColor(saved ? C_GOOD : C_BAD, C_BG);
    _tft.drawString(saved ? "TOUCH CALIBRATED" : "SAVE FAILED", W / 2,
                    H / 2 - 10, 2);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString(saved ? "stored in NVS" : "calibration not stored",
                    W / 2, H / 2 + 24, 1);
    delay(1100);
    if (!saved) continue;
    return;
  }

  // All five attempts failed. Keep the last good calibration instead of
  // overwriting it with a map that pins touches to one edge.
  _touch.cal = previous;
  paintBackground();
  _tft.setTextDatum(TC_DATUM);
  if (previousValid) {
    _tft.setTextColor(C_AMBER, C_BG);
    _tft.drawString("CAL FAILED", W / 2, H / 2 - 18, 4);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString("old calibration kept", W / 2, H / 2 + 18, 2);
  } else {
    _tft.setTextColor(C_BAD, C_BG);
    _tft.drawString("USING FALLBACK MAPPING", W / 2, H / 2, 2);
  }
  delay(1400);
}

void UI::splash() {
  
  int W = _tft.width();
  int H = _tft.height();
  const int barY = H - 24;
  int y = barY - 100;
  paintBackground();
  uint8_t hdr = themeHeader();
  if (hdr == 2) {  // wave strip
    for (int xx = 0; xx < W; xx++) {
      int hgt = 2 + (int)(sinf(xx * 0.0873f + 0.5f) + 0.5f);
      if (hgt < 1) hgt = 2;
      if (hgt > 4) hgt = 4;
      _tft.drawFastVLine(xx, 0, hgt, C_SEA);
      _tft.drawPixel(xx, 0, C_GREEN);
    }
  } else if (hdr == 3) {  // hazard strip
    for (int xx = 0; xx < W; xx += 8) {
      _tft.fillRect(xx, 0, 4, 3, C_MARK);
      _tft.fillRect(xx + 4, 2, 4, 2, C_MARK);
    }
    _tft.drawFastHLine(0, 4, W, C_GREEN_DIM);
  } else {
    _tft.fillRect(0, 0, W, 3, C_GREEN);
    _tft.drawFastHLine(0, 3, W, C_PANEL2);
  }
  _tft.setTextDatum(TL_DATUM);

  drawBrand(12, 10, true);
  uint8_t ms = themeMascot();
  if (ms == THEME_MASCOT_DOLPHIN) drawDolphin(W - 100, 10, 2, 0);
  else if (ms == THEME_MASCOT_SHARK) drawShark(W - 114, 10, 2, 1);
  else if (ms == THEME_MASCOT_PENGUIN) drawPenguin(W - 78, 28, 2);
  else if (ms == THEME_MASCOT_GLOBE) globe(W - 62, 52, 22, 0.8f, C_GREEN);
  else drawAperture(W - 84, 34, 3);

  const int barW = W - 24;
  skinFill(_tft, 12, barY, barW, 8, 4, C_PANEL);
  skinStroke(_tft, 12, barY, barW, 8, 4, C_PANEL2);
  int filled = 0;
  auto line = [&](const char *s, uint16_t col) {
    termText(s, 12, y, 2, col, C_BG, TL_DATUM);
    y += 16;
    filled += barW / 5;
    int fw = filled - 8;
    if (fw > 0) {
      if (fw > barW - 8) fw = barW - 8;
      skinFill(_tft, 14, barY + 2, fw, 4, 2, C_GREEN);
    }
    delay(110);
  };

  line("> boot / self test .. OK", C_TEXT);
  char pb[44];
  snprintf(pb, sizeof(pb), "> panel %dx%d ... OK", W, H);
  line(pb, C_TEXT);
  snprintf(pb, sizeof(pb), "> touch cal .. %s",
           _touch.cal.valid ? "stored" : "fallback");
  line(pb, C_TEXT);
  line("> storage ... unchecked", C_TEXT);
  line("> radios ... unchecked", C_TEXT);

  skinFill(_tft, 12, y + 1, 80, 16, 5, C_PANEL2);
  skinStroke(_tft, 12, y + 1, 80, 16, 5, C_GREEN);
  termText("READY", 52, y + 5, 2, C_GREEN, C_PANEL2, TC_DATUM);
  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_BG);
  _tft.drawRightString("100%", W - 12, y + 5, 1);

  _tft.setTextColor(C_MUTED, C_BG);
  _tft.drawString("hold BOOT: touch cal", 12, H - 11, 1);
  _tft.setTextColor(C_GREEN_DIM, C_BG);
  _tft.drawRightString("v" CYDRA_VERSION, W - 10, H - 11, 1);

  delay(450);
}

void UI::smiley(int holdMs) {
  int W = _tft.width();
  int H = _tft.height();
  int cx = W / 2;
  int cy = H / 2 - 6;
  int r = min(W, H) / 3;

  char buf[40];
  snprintf(buf, sizeof(buf), "%dx%d DISPLAY OK", W, H);

  auto drawFace = [&](bool blink) {
    paintBackground();
    _tft.fillCircle(cx, cy, r, C_AMBER);
    _tft.drawCircle(cx, cy, r + 6, C_GREEN_DIM);
    if (blink) {
      _tft.drawFastHLine(cx - r / 2, cy - r / 4, r / 5, C_BG);
      _tft.drawFastHLine(cx + r / 3, cy - r / 4, r / 5, C_BG);
    } else {
      _tft.fillCircle(cx - r / 3, cy - r / 4, max(5, r / 9), C_BG);
      _tft.fillCircle(cx + r / 3, cy - r / 4, max(5, r / 9), C_BG);
    }
    _tft.drawArc(cx, cy + r / 10, r * 3 / 5, r * 2 / 5, 30, 150, C_BG, C_AMBER);

    _tft.setTextDatum(TC_DATUM);
    _tft.setTextColor(C_GREEN, C_BG);
    _tft.drawString("SMILEY TEST", cx, 8, 2);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString(buf, cx, H - 26, 1);
    _tft.drawString("tap / BOOT to go back", cx, H - 14, 1);
  };

  drawFace(false);
  uint32_t start = millis();
  uint32_t lastBlink = millis();
  bool blink = false;

  while (millis() - start < (uint32_t)holdMs) {
    if (digitalRead(0) == LOW) {
      delay(25);
      if (digitalRead(0) == LOW) {
        settleExit(1000);
        return;
      }
    }
    int x, y;
    if (_touch.read(x, y)) {
      waitRelease(250);
      return;
    }
    if (!blink && millis() - lastBlink > 1900) {
      blink = true;
      drawFace(true);
    } else if (blink && millis() - lastBlink > 2050) {
      blink = false;
      lastBlink = millis();
      drawFace(false);
    }
    delay(15);
  }
}

void uiPolishPalette(uint16_t p[11]) { (void)p; }
void uiPolishPalette() {}
void themePreviewColors(uint8_t i, uint16_t out[11]) { themeColors(i, out); }
