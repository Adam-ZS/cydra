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

int skinRadius(uint8_t shape, int base, int w, int h) {
  if (shape == THEME_SHAPE_SHARP) return 0;
  if (shape == THEME_SHAPE_PILL) {
    int r = h / 2;
    if (h > 48) r = 18;  // keep content inside the arcs on tall panels
    if (r * 2 > w) r = w / 2;
    return r;
  }
  if (shape == THEME_SHAPE_CHAMFER) return 2;
  // Rounded skins spend extra radius so corners read as soft at 320 px too;
  // themeRadius() shifts the whole set softer (10+) or crisper (6-).
  int r = base + 2 + (((int)themeRadius() - 8) >> 1);
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  if (r < 2) r = 2;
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
                 themeMix(frame, accent, 90));
    return;
  }
  skinStroke(t, x, y, w, h, base,
             st == THEME_BORDER_BRACKET ? themeMix(frame, accent, 70) : frame);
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
    if (h > 13 && w > 2 * inset + 10)
      t.drawFastHLine(x + inset + 3, y + 3, w - 2 * inset - 6,
                      themeMix(frame, accent, 140));
  }
}

// Brightness shift in 8-bit channel space, packed back to RGB565. Same maths
// as UI::shade(), free-standing so the skin helpers above can use it.
uint16_t skinShade(uint16_t c, int d) {
  int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  int rr = r * 255 / 31 + d, gg = g * 255 / 63 + d, bb = b * 255 / 31 + d;
  if (rr < 0) rr = 0;
  if (rr > 255) rr = 255;
  if (gg < 0) gg = 0;
  if (gg > 255) gg = 255;
  if (bb < 0) bb = 0;
  if (bb > 255) bb = 255;
  return (uint16_t)(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
}

// Layout rhythm: outer margin, inner padding and compact row height. 320x240
// uses 6 / 10 / 26 px, 480x320 uses 8 / 14 / 32 px.
int uiMargin(int W) { return W >= 400 ? 8 : 6; }
int uiPad(int W) {
  int v = (int)themePadY() - 8;
  if (v < -2) v = -2;
  if (v > 2) v = 2;
  return (W >= 400 ? 14 : 10) + v;
}
int uiGap(int W) {
  int v = (int)themeGap() - 8;
  if (v < -2) v = -2;
  if (v > 2) v = 2;
  return (W >= 400 ? 12 : 8) + v;
}
int uiRow(int W) { return W >= 400 ? 32 : 26; }

// Readable ink on an arbitrary themed fill: picks whichever of the skin's
// dark ink (C_BG) or light ink (C_TEXT) contrasts more with the fill.
uint16_t skinOn(uint16_t bg) {
  int lum = ((bg >> 11) & 0x1F) * 2 + ((bg >> 5) & 0x3F) + (bg & 0x1F) * 2;
  int lbg = ((C_BG >> 11) & 0x1F) * 2 + ((C_BG >> 5) & 0x3F) + (C_BG & 0x1F) * 2;
  int ltx = ((C_TEXT >> 11) & 0x1F) * 2 + ((C_TEXT >> 5) & 0x3F) + (C_TEXT & 0x1F) * 2;
  return abs(lum - lbg) >= abs(lum - ltx) ? C_BG : C_TEXT;
}

// Soft surface: 1 px drop shadow (2 px below/right of the bounds), skin-shaped
// fill, top gloss + bottom lip and the active border ornament. The visual box
// stays exactly (x, y, w, h); accent tints bracket/glow ornaments.
void skinCard(TFT_eSPI &t, int x, int y, int w, int h, int r, uint16_t fill,
              uint16_t edge, bool shadow = true, uint16_t accent = 0) {
  if (w <= 0 || h <= 0) return;
  if (shadow) skinFill(t, x + 1, y + 2, w, h, r, skinShade(fill, -40));
  skinFill(t, x, y, w, h, r, fill);
  uint8_t sh = themeShape();
  int cut = skinCut(sh, r, w, h);
  int rr = skinRadius(sh, r, w, h);
  int in = sh == THEME_SHAPE_CHAMFER ? cut + 1 : (rr > 0 ? rr : 1);
  uint8_t ed = themeEdge();  // 0 crisp, 1 soft, 2 glow
  if (w > 2 * in + 2 && h > 6) {
    uint16_t hi = themeMix(skinShade(fill, 18 + ed * 10), themeGlow(), 56);
    t.drawFastHLine(x + in, y + 1, w - 2 * in, hi);
    if (h > 10 && ed > 0)
      t.drawFastHLine(x + in, y + h - 2, w - 2 * in,
                      skinShade(fill, -20 - ed * 8));
  }
  skinBorder(t, x, y, w, h, r, edge, accent ? accent : C_GREEN);
  if (themeFrameW() >= 2 && themeBorder() != THEME_BORDER_DOUBLE &&
      w > 60 && h >= 34)
    skinStroke(t, x + 2, y + 2, w - 4, h - 4, r > 2 ? r - 2 : 0,
               themeMix(fill, themeFrame(), 110));
}

// Inset field (text readout, input): shaded top lip, lit bottom lip and a
// 1 px frame; everything stays inside (x, y, w, h).
void skinField(TFT_eSPI &t, int x, int y, int w, int h, int r, uint16_t fill,
               uint16_t edge) {
  if (w <= 0 || h <= 0) return;
  skinFill(t, x, y, w, h, r, fill);
  uint8_t sh = themeShape();
  int cut = skinCut(sh, r, w, h);
  int rr = skinRadius(sh, r, w, h);
  int in = sh == THEME_SHAPE_CHAMFER ? cut + 1 : (rr > 0 ? rr : 2);
  if (w > 2 * in + 2 && h > 6) {
    t.drawFastHLine(x + in, y + 1, w - 2 * in, skinShade(fill, -38));
    if (h > 10)
      t.drawFastHLine(x + in, y + h - 2, w - 2 * in, skinShade(fill, 22));
  }
  skinStroke(t, x, y, w, h, r, edge);
}

// Bounded wait for BOOT release so a stuck or long-held pin cannot hang a screen.
void waitBootRelease(uint32_t maxMs) {
  uint32_t t0 = millis();
  while (digitalRead(0) == LOW && millis() - t0 < maxMs) delay(10);
}

}  // namespace

void UI::paintBackground() {
  _tft.fillScreen(C_BG);
  // Backdrop motif comes from the theme engine: content band only, every
  // pattern id 0-13, TFT text state saved/restored in one SPI transaction.
  themePaintBackdrop(_tft, 0, 0, _tft.width(), _tft.height());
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
  _ssActive = false;
  _ssJustWoke = false;
  _ssSwallow = false;
  _ssLastActivity = millis();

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
  if (!in) {
    out[0] = 0;
    return;
  }
  // Copy before touching out: callers may pass the same buffer as in and out
  // (textFit(buf, buf, ...)), so clearing out first would blank the input.
  char src[128];
  size_t sn = 0;
  while (sn < sizeof(src) - 1 && in[sn]) sn++;
  memcpy(src, in, sn);
  src[sn] = 0;
  out[0] = 0;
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
  const int m = uiMargin(W);
  const int backW = 38, backH = 24;
  // Shared header band: panel fill, soft top lip, shape-aware back button and
  // accent rules tuned by the border style. The right reserve adapts to the
  // active skin's mascot/mark so long titles truncate instead of colliding.
  _tft.fillRect(0, 0, W, HEADER_H, C_PANEL);
  _tft.drawFastHLine(0, 0, W, C_PANEL2);
  _tft.drawFastHLine(0, 1, W, shade(C_PANEL, 20 + themeEdge() * 8));
  uint8_t hstyle = themeHeader();
  if (hstyle == 2) {  // wave hem: scalloped aqua crest, kept in the band
    for (int xx = 0; xx < W; xx++) {
      int hgt = 2 + (int)(sinf(xx * 0.0982f + 0.9f) + 0.5f);
      if (hgt < 1) hgt = 1;
      if (hgt > 3) hgt = 3;
      _tft.drawFastVLine(xx, HEADER_H - hgt, hgt, C_SEA);
      _tft.drawPixel(xx, HEADER_H - hgt, C_GREEN);
    }
  } else if (hstyle == 3) {  // fin hem: bite line + fangs inside the band
    _tft.drawFastHLine(0, HEADER_H - 4, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_MARK);
    for (int tx = 2; tx + 12 < W; tx += 16)
      _tft.fillTriangle(tx, HEADER_H - 4, tx + 10, HEADER_H - 4, tx + 5,
                        HEADER_H, C_FOAM);
  }
  uint8_t bst = themeBorder();
  if (bst == THEME_BORDER_DOUBLE) {
    _tft.drawFastHLine(0, 2, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN_DIM);
  } else if (bst == THEME_BORDER_BRACKET) {
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_PANEL2);
    _tft.drawFastHLine(m, HEADER_H - 1, 26, C_GREEN);
    _tft.drawFastHLine(W - m - 26, HEADER_H - 1, 26, C_AMBER);
  } else if (bst == THEME_BORDER_GLOW) {
    _tft.drawFastHLine(0, HEADER_H - 3, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN_DIM);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN);
  } else if (hstyle == 0) {
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_PANEL2);
    _tft.drawFastHLine(0, HEADER_H - 1, W, C_GREEN);
  }

  _tft.setTextDatum(TL_DATUM);
  int x = m;
  if (back) {
    // Button occupies (m, 4, 38, 24); isBack() accepts the whole header band
    // so the hitbox always covers what is drawn.
    const int bcx = m + backW / 2;
    if (hstyle == 2) {  // porthole ring with sonar dots + soft under-shadow
      _tft.fillCircle(bcx, 17, 12, shade(C_PANEL, -40));
      _tft.fillCircle(bcx, 16, 12, C_PANEL2);
      _tft.drawCircle(bcx, 16, 12, C_GREEN_DIM);
      _tft.drawCircle(bcx, 16, 11, shade(C_PANEL2, 26));
      for (int k = 0; k < 5; k++) {
        float a = (205 + k * 32) * PI / 180.0f;
        _tft.fillCircle(bcx + (int)(cosf(a) * 9), 16 + (int)(sinf(a) * 9), 1,
                        C_GREEN);
      }
    } else {
      skinCard(_tft, m, 4, backW, backH, 6, C_PANEL2, C_GREEN_DIM);
      if (hstyle == 3) _tft.drawFastHLine(m + 7, 25, 20, C_MARK);
    }
    for (int d = 0; d < 2; d++) {
      _tft.drawLine(bcx - 5 + d, 11, bcx + 5 + d, 21, C_AMBER);
      _tft.drawLine(bcx - 5 + d, 21, bcx + 5 + d, 11, C_AMBER);
    }
    x = m + backW + 6;
  }

  // Mascot boxes: dolphin 44x28, shark 52x28, penguin 16x22, all at s=1 with
  // their ink inside rows 2..27, so 4 px of header clearance stays free.
  uint8_t ms = themeMascot();
  int rightReserve;
  if (ms == THEME_MASCOT_DOLPHIN)
    rightReserve = m + 48;
  else if (ms == THEME_MASCOT_SHARK)
    rightReserve = m + 56;
  else if (ms == THEME_MASCOT_PENGUIN)
    rightReserve = m + 26;
  else if (ms == THEME_MASCOT_GLOBE)
    rightReserve = m + 28;
  else
    rightReserve = m + 18;  // aperture mark (12 px + air)
  int maxW = W - x - rightReserve;
  uint8_t sz = 3;
  if ((int)strlen(title) * 18 > maxW) sz = 2;
  if ((int)strlen(title) * 12 > maxW) sz = 1;
  char fit[96];
  textFit(title, fit, sizeof(fit), maxW, sz);
  termText(fit, x, sz == 3 ? 4 : (sz == 2 ? 8 : 12), sz, C_GREEN, C_PANEL,
           TL_DATUM);
  if (ms == THEME_MASCOT_PENGUIN) {
    drawPenguin(W - m - 18, 6, 1);
  } else if (ms == THEME_MASCOT_DOLPHIN) {
    drawDolphin(W - m - 44, 1, 1, 0);
  } else if (ms == THEME_MASCOT_SHARK) {
    drawShark(W - m - 52, 1, 1, 0);
  } else if (ms == THEME_MASCOT_GLOBE) {
    globe(W - m - 11, 16, 10, 0.6f, C_GREEN);
  } else {
    drawAperture(W - m - 12, 10, 1);
  }
}

void UI::footer(const char *hint) {
  int W = _tft.width();
  int H = _tft.height();
  const int m = uiMargin(W);
  int y = H - FOOTER_H;
  _tft.fillRect(0, y, W, FOOTER_H, C_PANEL);
  _tft.drawFastHLine(0, y + FOOTER_H - 1, W, shade(C_PANEL, -30));
  uint8_t fstyle = themeFooter();
  if (fstyle == 1) {  // wave hem + bubble triad on the margin rail
    for (int xx = 0; xx < W; xx++) {
      int hgt = 1 + (int)(sinf(xx * 0.1208f + 2.2f) + 0.5f);
      if (hgt < 1) hgt = 1;
      if (hgt > 3) hgt = 3;
      _tft.drawFastVLine(xx, y, hgt, C_SEA);
      _tft.drawPixel(xx, y, C_GREEN);
    }
    _tft.fillCircle(m + 1, y + 13, 2, C_SEA);
    _tft.fillCircle(m + 3, y + 8, 1, C_GREEN);
    _tft.fillCircle(m + 5, y + 5, 1, C_AMBER);
  } else if (fstyle == 2) {  // hazard strip replaces tick
    for (int xx = 0; xx < W; xx += 8) {
      _tft.fillRect(xx, y, 4, 2, C_MARK);
      _tft.fillRect(xx + 4, y + 2, 4, 2, C_MARK);
    }
    _tft.drawFastHLine(0, y + 4, W, C_GREEN_DIM);
  } else {
    _tft.drawFastHLine(0, y, W, C_PANEL2);
    if (themeBorder() == THEME_BORDER_DOUBLE)
      _tft.drawFastHLine(0, y + 2, W, themeMix(C_PANEL, C_GREEN, 40));
    // Accent tick follows the active shape language, aligned to the margin.
    uint8_t sh = themeShape();
    if (sh == THEME_SHAPE_PILL) {
      _tft.fillCircle(m + 4, y + 9, 4, C_AMBER);
    } else if (sh == THEME_SHAPE_CHAMFER) {
      _tft.fillTriangle(m, y + 5, m + 7, y + 5, m, y + 12, C_AMBER);
      _tft.fillTriangle(m, y + 13, m + 7, y + 13, m + 7, y + 6, C_GREEN);
    } else if (sh == THEME_SHAPE_SHARP) {
      _tft.fillRect(m, y + 5, 4, 8, C_AMBER);
      _tft.drawFastHLine(m + 5, y + 5, 5, C_GREEN_DIM);
    } else {
      _tft.fillRect(m, y + 5, 3, 8, C_AMBER);
    }
  }
  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_PANEL);
  char fit[72];
  textFit(hint, fit, sizeof(fit), W - 2 * (m + 11), 1);
  _tft.drawString(fit, m + 11, y + 5, 1);
}

void UI::button(int x, int y, int w, int h, const char *label, uint8_t state,
                uint8_t textSize) {
  uint16_t fill = state == 1 ? C_PRESSED : (state == 2 ? C_PANEL : C_PANEL2);
  uint16_t edge = state == 2 ? C_GREEN_DIM : (state == 1 ? C_GREEN : C_GREEN_DIM);
  uint16_t fg = state == 1 ? C_TEXT : (state == 2 ? C_MUTED : C_TEXT);
  int base = min(8, h / 2);
  // Soft card with shadow, gloss and border; the shadow drops away while
  // pressed so the cap visibly sinks into the panel.
  skinCard(_tft, x, y, w, h, base, fill, edge, state != 1);
  if (state == 1)
    skinStroke(_tft, x + 1, y + 1, w - 2, h - 2, max(0, base - 1), C_GREEN);
  uint8_t sz = textSize ? textSize : 2;
  while (sz > 1 && (int)strlen(label) * 6 * sz > w - 10) sz--;
  char fit[96];
  textFit(label, fit, sizeof(fit), w - 10, sz);
  _tft.setTextDatum(MC_DATUM);
  _tft.setTextColor(fg, fill);
  _tft.drawString(fit, x + w / 2, y + h / 2, sz);
}

void UI::pill(int x, int y, int w, int h, const char *text, uint16_t fg,
              uint16_t bg) {
  skinCard(_tft, x, y, w, h, h / 2, bg, shade(bg, 44), false);
  char fit[24];
  textFit(text, fit, sizeof(fit), w - 8, 1);
  _tft.setTextDatum(MC_DATUM);
  _tft.setTextColor(fg, bg);
  _tft.drawString(fit, x + w / 2, y + h / 2, 1);
}

bool UI::intro(const char *title, const char *body) {
  int W = _tft.width();
  int H = _tft.height();
  const int m = uiMargin(W);
  for (;;) {
    while (screensaverTick()) delay(8);
    (void)screensaverJustWoke();
    paintBackground();
    header(title, true);

    // Explainer modal: soft themed card over the painted backdrop with an 8 px
    // inner gutter so copy never touches the rounded border.
    const int cx = m, cw = W - 2 * m;
    const int cy = HEADER_H + 8;
    const int ch = H - FOOTER_H - 8 - cy;
    glassPanel(cx, cy, cw, ch, 10, C_PANEL);
    const int pad = uiPad(W);
    const int tx = cx + pad;
    const int innerW = cw - 2 * pad;
    const int y0 = cy + pad;
    const int bottom = cy + ch - pad - 1;
    uint8_t size = 2;
    int maxc = innerW / 12;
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
      maxc = innerW / 6;
      step = 12;
    }

    _tft.setTextDatum(TL_DATUM);
    _tft.setTextColor(C_TEXT, C_PANEL);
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
      _tft.drawString(line, tx, y, size);
      y += step;
    }

    footer("TAP = START    BOOT = BACK");
    int x, ty;
    if (waitTap(x, ty, true)) return true;
    if (!screensaverJustWoke()) return false;
  }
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
  // Streamlined dolphin on a 44x28 unit box (s=2 -> 88x56): swept tail
  // flukes, tall dorsal fin, pearl belly, amber smile and sonar chevrons.
  // Ink stays inside u 1..42, v 1..26. phase bit0 = tail beat + body arch,
  // bit1 = chirp + blowhole splash (blinks at the same time). Four frames:
  // 0 glide, 1 beat, 2 chirp, 3 beat + chirp.
  const uint16_t back = C_SEA, fin = C_GREEN, belly = C_FOAM;
  const int lift = (phase & 1) ? 1 : 0;  // units the body arches up
  const int beat = (phase & 1) ? 2 : 0;  // fluke spread on the beat
  const bool chirp = (phase & 2) != 0;
  // tail flukes + stock
  _tft.fillTriangle(x + 10 * s, y + (15 - lift) * s, x + 1 * s,
                    y + (7 - beat) * s, x + 6 * s, y + (13 - lift) * s, fin);
  _tft.fillTriangle(x + 9 * s, y + (16 - lift) * s, x + 2 * s,
                    y + (23 + beat) * s, x + 6 * s, y + (16 - lift) * s, fin);
  _tft.fillTriangle(x + 6 * s, y + (13 - lift) * s, x + 13 * s,
                    y + (13 - lift) * s, x + 8 * s, y + (18 - lift) * s, back);
  // swept dorsal fin
  _tft.fillTriangle(x + 21 * s, y + (9 - lift) * s, x + 17 * s,
                    y + (2 - lift) * s, x + 12 * s, y + (10 - lift) * s, fin);
  // arched body, melon head, pearl belly
  _tft.fillEllipse(x + 21 * s, y + (15 - lift) * s, 12 * s, 6 * s, back);
  _tft.fillCircle(x + 30 * s, y + (14 - lift) * s, 5 * s, back);
  _tft.fillEllipse(x + 22 * s, y + (17 - lift) * s, 9 * s, 3 * s, belly);
  // rostrum beak + amber smile line
  _tft.fillTriangle(x + 31 * s, y + (12 - lift) * s, x + 42 * s,
                    y + (16 - lift) * s, x + 31 * s, y + (18 - lift) * s, back);
  _tft.drawLine(x + 32 * s, y + (18 - lift) * s, x + 41 * s,
                y + (17 - lift) * s, C_AMBER);
  // pectoral fin with amber ray
  _tft.fillTriangle(x + 20 * s, y + (18 - lift) * s, x + 12 * s,
                    y + 26 * s, x + 23 * s, y + (20 - lift) * s, fin);
  _tft.drawLine(x + 19 * s, y + (19 - lift) * s, x + 14 * s, y + 24 * s,
                C_AMBER);
  // eye: pearl ring, dark pupil, glint; closed line while chirping
  const int ex = x + 32 * s, ey = y + (11 - lift) * s;
  if (chirp) {
    _tft.drawFastHLine(ex - (s + 1), ey, 2 * s + 2, C_BG);
  } else {
    _tft.fillCircle(ex, ey, s + 1, belly);
    _tft.fillCircle(ex, ey, s, C_BG);
    _tft.drawPixel(ex - s, ey - s, C_TEXT);
  }
  // sonar chirp chevrons off the melon
  for (int k = 0; k < 2; k++) {
    int u0 = 35 + k * 3, v0 = 5 + k - lift;
    uint16_t cc = k ? C_AMBER : C_CYAN;
    _tft.drawLine(x + u0 * s, y + v0 * s, x + (u0 + 3) * s, y + (v0 + 3) * s,
                  cc);
    _tft.drawLine(x + (u0 + 3) * s, y + (v0 + 3) * s, x + u0 * s,
                  y + (v0 + 6) * s, cc);
  }
  // blowhole splash droplets while chirping
  if (chirp) {
    _tft.fillCircle(x + 26 * s, y + (5 - lift) * s, s, belly);
    _tft.fillCircle(x + 31 * s, y + (4 - lift) * s, s, C_CYAN);
    _tft.drawPixel(x + 23 * s, y + (6 - lift) * s, C_CYAN);
    _tft.drawPixel(x + 34 * s, y + (6 - lift) * s, belly);
  }
  // wake dash kicked up on the beat
  if (phase & 1)
    _tft.drawFastHLine(x + 4 * s, y + 25 * s, 5 * s, C_CYAN);
}

void UI::drawShark(int x, int y, int s, int phase) {
  // Apex shark on a 52x28 unit box (s=2 -> 104x56): crescent tail, second
  // dorsal + tall main fin, steel body, foam belly, gill slits, red eye and
  // fanged jaws. Ink stays inside u 1..50, v 1..26. phase bit0 = tail-beat +
  // bubble rise, bit1 = jaws open on a red throat. Ripple dashes under the
  // belly sell the swim. Four frames: 0 cruise, 1 beat, 2 chomp, 3 beat+chomp.
  const uint16_t body = C_SEA, belly = C_FOAM, ink = C_BG;
  const bool open = (phase & 2) != 0;
  const int tb = (phase & 1) ? 1 : -2;     // tail tip offset, units
  const int bob = (phase & 1) ? 0 : 1;     // bubble rise, units
  // tail crescent
  _tft.fillTriangle(x + 11 * s, y + 15 * s, x + 1 * s, y + (4 + tb) * s,
                    x + 6 * s, y + 12 * s, body);
  _tft.fillTriangle(x + 11 * s, y + 16 * s, x + 2 * s, y + (23 + tb) * s,
                    x + 7 * s, y + 16 * s, body);
  // second dorsal + tall main dorsal fin
  _tft.fillTriangle(x + 16 * s, y + 12 * s, x + 12 * s, y + 7 * s,
                    x + 11 * s, y + 12 * s, body);
  _tft.fillTriangle(x + 26 * s, y + 11 * s, x + 19 * s, y + 1 * s,
                    x + 14 * s, y + 11 * s, body);
  // body, head, foam belly
  _tft.fillEllipse(x + 25 * s, y + 15 * s, 16 * s, 6 * s, body);
  _tft.fillCircle(x + 34 * s, y + 15 * s, 5 * s, body);
  _tft.fillEllipse(x + 26 * s, y + 18 * s, 13 * s, 3 * s, belly);
  // gill slits
  for (int g = 0; g < 3; g++)
    _tft.drawFastVLine(x + (25 + g * 2) * s, y + 11 * s, 5 * s,
                       themeMix(body, ink, 150));
  if (open) {
    // throat cavity, raised snout, dropped jaw, red gullet, foam fangs
    _tft.fillTriangle(x + 34 * s, y + 15 * s, x + 49 * s, y + 17 * s,
                      x + 34 * s, y + 22 * s, ink);
    _tft.fillTriangle(x + 34 * s, y + 8 * s, x + 49 * s, y + 15 * s,
                      x + 34 * s, y + 16 * s, body);
    _tft.fillTriangle(x + 34 * s, y + 19 * s, x + 45 * s, y + 23 * s,
                      x + 34 * s, y + 23 * s, belly);
    _tft.fillTriangle(x + 35 * s, y + 17 * s, x + 39 * s, y + 17 * s,
                      x + 35 * s, y + 20 * s, C_MARK);
    for (int t = 0; t < 3; t++) {
      int tx = 36 + t * 4, ty = 16 - (t == 1 ? 1 : 0);
      _tft.fillTriangle(x + tx * s, y + ty * s, x + (tx + 2) * s,
                        y + ty * s, x + (tx + 1) * s, y + (ty + 2) * s, belly);
    }
    _tft.fillTriangle(x + 37 * s, y + 22 * s, x + 39 * s, y + 22 * s,
                      x + 38 * s, y + 19 * s, belly);
    _tft.fillTriangle(x + 41 * s, y + 23 * s, x + 43 * s, y + 23 * s,
                      x + 42 * s, y + 20 * s, belly);
  } else {
    // closed snout, foam chin and dark jaw crease
    _tft.fillTriangle(x + 34 * s, y + 9 * s, x + 49 * s, y + 17 * s,
                      x + 34 * s, y + 20 * s, body);
    _tft.fillTriangle(x + 34 * s, y + 17 * s, x + 44 * s, y + 19 * s,
                      x + 34 * s, y + 21 * s, belly);
    _tft.drawLine(x + 36 * s, y + 19 * s, x + 44 * s, y + 19 * s, ink);
  }
  // pectoral fin
  _tft.fillTriangle(x + 26 * s, y + 19 * s, x + 19 * s, y + 26 * s,
                    x + 32 * s, y + 21 * s, body);
  // red eye with foam glint
  _tft.fillCircle(x + 38 * s, y + 13 * s, s, C_MARK);
  _tft.drawPixel(x + 38 * s, y + 13 * s, belly);
  // bubbles trailing behind the gills
  _tft.drawCircle(x + 6 * s, y + (5 - bob) * s, s, C_CYAN);
  _tft.drawCircle(x + 2 * s, y + (11 - bob) * s, s, C_FOAM);
  _tft.fillCircle(x + 10 * s, y + (3 + bob) * s, s, C_CYAN);
  // water ripples under the belly, alternating with the tail beat
  int rp = (phase & 1) ? 0 : 3;
  _tft.drawFastHLine(x + (8 + rp) * s, y + 26 * s, 6 * s, C_CYAN);
  _tft.drawFastHLine(x + (34 - rp) * s, y + 26 * s, 5 * s, C_CYAN);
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
    // Service the idle screensaver while this wait blocks. A wake tap is
    // swallowed there; return false with screensaverJustWoke() left for the
    // caller to repaint (the wake tap never becomes a button press).
    bool ss = screensaverActive();
    if (screensaverTick()) {
      delay(8);
      continue;
    }
    if (ss) {
      waitRelease(1500);
      _touch.clearLatch();
      return false;
    }

    if (allowBoot && digitalRead(0) == LOW) {
      delay(25);
      if (digitalRead(0) == LOW) {
        waitBootRelease(1500);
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
  if (_ssActive) return false;
  // Non-blocking BOOT check: require 25 ms of continuous low so a floating
  // pin or a bounce cannot fire; fires once per press, no while(LOW) stall.
  if (digitalRead(0) == LOW) {
    uint32_t now = millis();
    if (!_bootLowValid) {
      _bootLowAt = now;
      _bootLowValid = true;
    }
    if (!_bootFired && (uint32_t)(now - _bootLowAt) >= 25UL) {
      _bootFired = true;
      return true;
    }
  } else {
    _bootLowValid = false;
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
  if (!_backShown || _ssActive) return false;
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
  if (maxLen > 64) maxLen = 64;

  char buf[64] = "";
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

  // Rhythm: outer margin 6/8, inner padding 10/14, action row 26/32. The key
  // grid stretches vertically so 480x320 has no dead band above the footer.
  const bool tall = H >= 300;
  const int m = uiMargin(W);
  const int pad = uiPad(W);
  const int gap = tall ? 4 : 2;
  const int fieldY = HEADER_H + 6;
  const int fieldH = tall ? 32 : 28;
  const int y0 = fieldY + fieldH + 6;
  const int btnH = uiRow(W);
  const int btnY = H - FOOTER_H - m - btnH;
  const int keyH = (btnY - 6 - y0 - 3 * gap) / 4;
  const int keyW = (W - 2 * m - 9 * gap) / 10;
  const int x0 = (W - (10 * keyW + 9 * gap)) / 2;
  const int bgap = tall ? 6 : 4;
  const int lw = tall ? 84 : 58, dw = tall ? 64 : 42, ow = tall ? 72 : 48;
  const int layX = m;
  const int okX = W - m - ow;
  const int delX = okX - bgap - dw;
  const int spX = layX + lw + bgap;
  const int spW = delX - bgap - spX;

  auto capText = [&](int x, int y, int w, int h, const char *s, uint16_t fg,
                     uint16_t bg, uint8_t want) {
    uint8_t sz = want;
    while (sz > 1 && (int)strlen(s) * 6 * sz > w - 6) sz--;
    _tft.setTextDatum(MC_DATUM);
    _tft.setTextColor(fg, bg);
    _tft.drawString(s, x + w / 2, y + h / 2, sz);
  };

  auto draw = [&]() {
    paintBackground();
    header(title, true);

    // Readout: soft inset field, padded text, tail-scrolling buffer, counter.
    const uint16_t ffill = C_PANEL;
    skinField(_tft, m, fieldY, W - 2 * m, fieldH, 7, ffill, C_GREEN);
    _tft.setTextDatum(TL_DATUM);
    _tft.setTextColor(C_TEXT, ffill);
    const int tx = m + pad;
    const int maxTextW = W - 2 * m - 2 * pad - 46;
    size_t blen = strlen(buf);
    size_t start = 0;
    while (start < blen && (int)((blen - start) * 12) > maxTextW) {
      start++;
      while (start < blen && ((uint8_t)buf[start] & 0xC0) == 0x80) start++;
    }
    _tft.drawString(buf + start, tx, fieldY + (fieldH - 16) / 2, 2);
    int cx = tx + (int)((blen - start) * 12);
    int cxMax = W - m - pad - 40;
    if (cx > cxMax) cx = cxMax;
    if (cx < W - m - pad - 34)
      _tft.drawFastHLine(cx, fieldY + fieldH - 7, 8, C_AMBER);
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%u/%u", (unsigned)strlen(buf),
             (unsigned)(maxLen - 1));
    _tft.setTextDatum(TR_DATUM);
    _tft.setTextColor(C_MUTED, ffill);
    _tft.drawString(cnt, W - m - pad, fieldY + (fieldH - 7) / 2, 1);

    // Keys: each key is a soft themed card; gaps show the painted backdrop
    // so every skin pattern stays visible behind the keyboard.
    const uint8_t ksz = (keyW >= 24) ? 2 : 1;
    for (int r = 0; r < 4; r++) {
      for (int c = 0; c < 10; c++) {
        int x = x0 + c * (keyW + gap);
        int y = y0 + r * (keyH + gap);
        skinCard(_tft, x, y, keyW, keyH, 5, C_PANEL, C_GREEN_DIM);
        char label[2] = {layer == 2 ? symRows[r][c] : rows[r][c], 0};
        if (layer == 1) label[0] = (char)toupper((unsigned char)label[0]);
        if (label[0] != ' ')
          capText(x, y, keyW, keyH, label, C_TEXT, C_PANEL, ksz);
      }
    }

    // Action row: layer toggle, space bar, delete, OK.
    const uint16_t layFill = layer ? C_GREEN : C_PANEL2;
    skinCard(_tft, layX, btnY, lw, btnH, 8, layFill,
             layer ? C_GREEN : C_GREEN_DIM);
    capText(layX, btnY, lw, btnH,
            layer == 0 ? "abc" : (layer == 1 ? "ABC" : "#+="),
            layer ? skinOn(C_GREEN) : C_TEXT, layFill, 2);
    skinCard(_tft, spX, btnY, spW, btnH, 8, C_PANEL, C_GREEN_DIM);
    capText(spX, btnY, spW, btnH, "SPACE", C_TEXT, C_PANEL, 2);
    skinCard(_tft, delX, btnY, dw, btnH, 8, C_PANEL, C_AMBER);
    capText(delX, btnY, dw, btnH, "DEL", C_TEXT, C_PANEL, 2);
    skinCard(_tft, okX, btnY, ow, btnH, 8, C_GREEN, C_GREEN);
    capText(okX, btnY, ow, btnH, "OK", skinOn(C_GREEN), C_GREEN, 2);
  };

  for (;;) {
    // Let an active screensaver wake first; this loop repaints the keyboard.
    while (screensaverTick()) delay(8);
    (void)screensaverJustWoke();
    draw();
    int x, y;
    if (!waitTap(x, y, true)) {
      if (screensaverJustWoke()) continue;  // woke: repaint, keep buffer
      return false;
    }

    if (y >= btnY && y < btnY + btnH) {
      if (x >= layX && x < layX + lw) {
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
      if (x >= delX && x < delX + dw) {
        size_t n = strlen(buf);
        if (n > 0) buf[n - 1] = 0;
        continue;
      }
      if (x >= okX && x < okX + ow) {
        strncpy(out, buf, maxLen - 1);
        out[maxLen - 1] = 0;
        return true;
      }
      continue;
    }

    if (y >= y0 && y < y0 + 4 * keyH + 3 * gap) {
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

uint16_t UI::shade(uint16_t c, int d) { return skinShade(c, d); }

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
  skinBorder(_tft, x, y, w, h, r, themeMix(base, themeFrame(), 160),
             themeAccent2());
  _tft.fillRect(x + (sh == THEME_SHAPE_CHAMFER ? cut + 2 : 3), y + 2, 2, 2,
                themeMix(shade(base, 90), themeGlow(), 70));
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
    skinStroke(_tft, x + 2, y + 2, w - 4, h - 4, 6, themeMix(C_PANEL, C_GREEN_DIM, 110));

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
  int ly = y + 30 + (h - 53 - 8 * (int)lsz) / 2;
  if (ly < y + 30) ly = y + 30;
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
  // in the gap, mode pill + version right. Margins, padding and gaps follow
  // the layout rhythm and the active skin's spacing metadata.
  const bool flip = themeLayout() == 1;
  const bool big = H >= 300;
  const int msc = big ? 2 : 1;  // mascots double to 88x56 / 104x56 on 480x320
  const int m = uiMargin(W);
  const int pad = uiPad(W);
  const int gap = uiGap(W);
  const int heroH = big ? 66 : 52;
  const int heroX = m, heroY = 4;
  const int heroW = W - 2 * m, heroBH = heroH - 8;
  const int panelCY = heroY + heroBH / 2;
  const int top = heroH + 6;
  int tileW = (W - 2 * m - gap) / 2;
  int tileH = (H - top - FOOTER_H - m - gap) / 2;
  const int lTop = heroH + 6;
  const int lGap = gap;
  int lH = (H - lTop - FOOTER_H - m - (count - 1) * lGap) / count;

  auto rectOf = [&](int i, int &x, int &y, int &w, int &h) {
    if (flip) {
      x = m; y = lTop + i * (lH + lGap); w = W - 2 * m; h = lH;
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
  const int rightEdge = heroX + heroW - pad;
  const int pillW = 54, pillH = 16;
  const int pillX = rightEdge - pillW;
  const int blockTop = heroY + (heroBH - 28) / 2;
  const int pillY = blockTop;
  const int verY = blockTop + 20;
  const int midL = brandEnd + 6;
  const int midR = pillX - 8;
  const int globeR = big ? 13 : 11;
  const int globeX = (midL + midR) / 2;
  const int globeY = panelCY;
  const int walkMin = midL + 2;
  int walkMax = midR - 16 * msc - 4;
  if (walkMax - walkMin < 20) walkMax = walkMin + 20;
  const int pengY = panelCY - 11 * msc;
  const int ruleY = heroH - 2;
  const int pulseW = big ? 26 : 18;
  const int pulseMax = W - m - pulseW;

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
      skinCard(_tft, x, y, w, h, 10, C_PANEL, C_GREEN_DIM, true, C_AMBER);
      _tft.fillRect(x + 2, y + 6, 4, h - 12, C_GREEN);
      char num[4];
      snprintf(num, sizeof(num), "%02d", i + 1);
      int ty = y + (h - 26) / 2;
      if (ty < y + 2) ty = y + 2;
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
  // specular glint. Also used as the live hero spinner on aperture skins.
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

  // Hero painter: lens mark beside the wordmark and
  // tagline. Pill and version share the right inset. Painted once per home
  // repaint; the animation loop only touches the globe/mascot and pulse.
  auto drawHero = [&]() {
    skinCard(_tft, heroX, heroY, heroW, heroBH, 10, C_PANEL, themeFrame(),
             true, C_AMBER);
    uint8_t hdr = themeHeader();
    if (hdr == 2) {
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
    } else if (hdr == 3) {
      _tft.drawFastHLine(heroX + 3, heroY + 3, 10, C_GREEN_DIM);
      _tft.drawFastVLine(heroX + 3, heroY + 3, 8, C_GREEN_DIM);
      _tft.drawFastHLine(heroX + heroW - 13, heroY + heroBH - 4, 10, C_GREEN_DIM);
      _tft.drawFastVLine(heroX + heroW - 4, heroY + heroBH - 11, 8, C_GREEN_DIM);
      _tft.drawFastHLine(heroX + heroW - 13, heroY + 3, 10, C_MARK);
      _tft.drawFastHLine(heroX + 3, heroY + heroBH - 4, 10, C_MARK);
    }

    if (hdr != 2 && hdr != 3) {  // viewfinder corner ticks on the open edge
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

    // Mode pill + firmware version, right-aligned inside the hero padding.
    bool apOn = (WiFi.getMode() & WIFI_AP) != 0;
    bool staOn = WiFi.status() == WL_CONNECTED;
    const char *mode = apOn ? "AP ON" : (staOn ? "STA" : "LOCAL");
    uint16_t pbg = apOn ? C_AMBER : (staOn ? C_GREEN : C_PANEL2);
    uint16_t pfg = (apOn || staOn) ? skinOn(pbg) : C_MUTED;
    pill(pillX, pillY, pillW, pillH, mode, pfg, pbg);
    _tft.setTextDatum(TR_DATUM);
    _tft.setTextColor(C_MUTED, C_PANEL);
    _tft.drawString("v" CYDRA_VERSION, rightEdge, verY, 1);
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
    _tft.drawFastHLine(m, ruleY, pulseW, C_AMBER);
  };

  for (;;) {
    while (screensaverTick()) delay(8);  // let screensaver wake before repaint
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
    int pulseX = m;
    int tick = 0;
    uint8_t ms = themeMascot();
    bool swimmer = ms == THEME_MASCOT_DOLPHIN || ms == THEME_MASCOT_SHARK;
    bool penguin = ms == THEME_MASCOT_PENGUIN;
    bool apertureAnim = ms == THEME_MASCOT_APERTURE;
    const int boxW = (ms == THEME_MASCOT_SHARK) ? 52 : 44;
    const int swimY = panelCY - 14 * msc;
    int swimMax = midR - boxW * msc - 2;
    if (swimMax < walkMin) swimMax = walkMin;
    static int pengX = 0;
    static int swimX = 0;
    if (pengX < walkMin || pengX > walkMax) pengX = walkMin;
    if (swimX < walkMin || swimX > swimMax) swimX = walkMin;
    bool got = false;
    bool woke = false;
    for (;;) {
      bool ss = screensaverActive();
      if (screensaverTick()) {
        delay(8);
        continue;
      }
      if (ss) {
        woke = true;
        (void)screensaverJustWoke();
        waitRelease(1500);
        _touch.clearLatch();
        break;
      }
      if (digitalRead(0) == LOW) {
        delay(25);
        if (digitalRead(0) == LOW) {
          waitBootRelease(1500);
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
        if (pulseX > pulseMax) pulseX = m;
        _tft.drawFastHLine(pulseX, ruleY, pulseW, C_AMBER);
        tick++;
      }
      uint32_t step = themeSpeed();
      if (step < 90) step = 90;
      if (millis() - mascTick > step) {
        mascTick = millis();
        if (penguin) {
          _tft.fillRect(pengX - 3, pengY - 3, 16 * msc + 8, 22 * msc + 7,
                        C_PANEL);
          drawPenguin(pengX, pengY - (tick & 1) * msc, msc);
          pengX += 4;
          if (pengX > walkMax) pengX = walkMin;
        } else if (swimmer) {
          // Erase only the sprite box interior so the hero gloss and lip
          // lines stay untouched; four phase frames, none wasted.
          _tft.fillRect(swimX, swimY + 1, boxW * msc, 28 * msc - 2, C_PANEL);
          if (ms == THEME_MASCOT_DOLPHIN)
            drawDolphin(swimX, swimY, msc, tick & 3);
          else
            drawShark(swimX, swimY, msc, tick & 3);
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
    if (woke) continue;  // screensaver woke: repaint the home screen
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
        skinStroke(_tft, tx, ty, tw, th, 10, C_AMBER);
        skinStroke(_tft, tx + 1, ty + 1, tw - 2, th - 2, 9, C_AMBER);
        _tft.fillRect(tx + 2, ty + 6, 4, th - 12, C_AMBER);
      } else {
        skinStroke(_tft, tx, ty, tw, th, 10, C_AMBER);
        skinStroke(_tft, tx + 2, ty + 2, tw - 4, th - 4, 8, C_AMBER);
        skinFill(_tft, tx + 12, ty + 6, 26, 13, 5, C_AMBER);
        char idx[4];
        snprintf(idx, sizeof(idx), "%02d", hit + 1);
        termText(idx, tx + 25, ty + 9, 1, skinOn(C_AMBER), C_AMBER, TC_DATUM);
        skinFill(_tft, tx + 6, ty + 9, 4, 18, 3, C_AMBER);
        _tft.drawCircle(tx + tw - 22, ty + 17, 14, C_AMBER);
      }
    }
    if (hit >= 0) delay(90);
    waitRelease(1200);
    if (hit >= 0) return hit;
  }
}

int UI::menu(const char *title, const char *const *items, int count, bool back) {
  int W = _tft.width();
  int H = _tft.height();
  const bool flip = themeLayout() == 1;
  const int m = uiMargin(W);
  const int pad = uiPad(W);
  const int rowMin = uiRow(W);
  // Rows keep finger height; pitch stretches on the taller 480x320 panel and
  // leaves margin + footer clearance at the bottom on both sizes.
  const int pitch = (H >= 300) ? 51 : 44;
  int visible = (H - MENU_TOP - FOOTER_H - m) / pitch;
  if (visible < 1) visible = 1;
  int first = 0;
  const int GUT = UI_GUTTER;
  const int rx = m;
  const int rw = W - rx - GUT;   // rows end where the gutter band begins
  int bh = pitch - 5;
  if (bh < rowMin) bh = rowMin;

  auto drawRow = [&](int i, bool hot) {
    int y = MENU_TOP + i * pitch + 2;
    int idx = first + i + 1;
    char num[4];
    snprintf(num, sizeof(num), "%02d", idx);
    const uint16_t rfill = hot ? C_SEL : C_PANEL;
    if (flip) {
      skinCard(_tft, rx, y, rw, bh, 10, rfill, hot ? C_AMBER : C_GREEN_DIM,
               true, C_AMBER);
      _tft.fillRect(rx + 2, y + 6, 4, bh - 12, hot ? C_AMBER : C_GREEN);
      int iw = rw - 92;
      uint8_t isz = 3;
      if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
      char fitItem[64];
      textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
      termText(fitItem, rx + 16, y + (bh - 7 * (int)isz) / 2, isz,
               hot ? C_AMBER : C_TEXT, rfill, TL_DATUM);
      termText(num, rx + rw - 46, y + (bh - 14) / 2, 2,
               hot ? C_AMBER : C_GREEN_DIM, rfill, TR_DATUM);
      drawChevron(rx + rw - 24, y + bh / 2 - 6, hot ? C_AMBER : C_GREEN);
    } else {
      glassPanel(rx, y, rw, bh, 10, rfill);
      skinStroke(_tft, rx, y, rw, bh, 10, hot ? C_AMBER : C_GREEN_DIM);
      if (hot) _tft.fillRect(rx + 4, y + 8, 3, bh - 16, C_AMBER);
      int cx0 = rx + pad, cy0 = y + (bh - 26) / 2;
      const uint16_t chipFill = hot ? C_AMBER : C_PANEL2;
      if (themeShape() == THEME_SHAPE_PILL ||
          (themeShape() == THEME_SHAPE_ROUNDED && themeHeader() == 2)) {
        _tft.fillCircle(cx0 + 15, cy0 + 13, 13, chipFill);
        if (!hot) _tft.drawCircle(cx0 + 15, cy0 + 13, 13, C_GREEN_DIM);
      } else {
        skinFill(_tft, cx0, cy0, 30, 26, 6, chipFill);
        if (!hot) skinStroke(_tft, cx0, cy0, 30, 26, 6, C_GREEN_DIM);
      }
      termText(num, cx0 + 15, cy0 + 6, 2,
               hot ? skinOn(C_AMBER) : C_GREEN, chipFill, TC_DATUM);
      int lx = cx0 + 38;
      int iw = rx + rw - 28 - lx;
      uint8_t isz = 3;
      if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
      char fitItem[64];
      textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
      termText(fitItem, lx, y + (bh - 7 * (int)isz) / 2, isz,
               hot ? C_AMBER : C_TEXT, rfill, TL_DATUM);
      drawChevron(rx + rw - 22, y + bh / 2 - 6, hot ? C_AMBER : C_GREEN);
    }
  };

  for (;;) {
    while (screensaverTick()) delay(8);  // let screensaver wake before repaint
    paintBackground();
    header(title, back);

    for (int i = 0; i < visible && first + i < count; i++) drawRow(i, false);

    // Right-hand rail: the pager is drawn and hit-tested only inside
    // [W - GUT, W), so row taps near the edge never trigger paging.
    int cxg = W - GUT / 2;
    if (count > visible) {
      int upTip = MENU_TOP + 1, upBase = upTip + 9;
      int botLim = H - FOOTER_H - m;
      int dnTip = botLim - 4, dnBase = dnTip - 9;
      int trackX = cxg - 2;
      int trackY = upBase + 6;
      int trackH = (dnBase - 6) - trackY;
      if (trackH < 20) trackH = 20;
      skinFill(_tft, trackX, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * visible / count;
      if (knobH < 14) knobH = 14;
      if (knobH > trackH) knobH = trackH;
      int span = count - visible;
      int knobY = span > 0 ? trackY + (trackH - knobH) * first / span : trackY;
      skinFill(_tft, trackX, knobY, 4, knobH, 2, C_AMBER);
      uint16_t upC = first > 0 ? C_AMBER : C_GREEN_DIM;
      _tft.fillTriangle(cxg - 5, upBase, cxg + 5, upBase, cxg, upTip, upC);
      uint16_t dnC = (first + visible < count) ? C_AMBER : C_GREEN_DIM;
      _tft.fillTriangle(cxg - 5, dnBase, cxg + 5, dnBase, cxg, dnTip, dnC);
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
    bool woke = false;
    uint32_t anim = millis();
    int phase = 0;
    for (;;) {
      bool ss = screensaverActive();
      if (screensaverTick()) {
        delay(8);
        continue;
      }
      if (ss) {
        woke = true;
        (void)screensaverJustWoke();
        waitRelease(1500);
        _touch.clearLatch();
        break;
      }
      if (digitalRead(0) == LOW) {
        delay(25);
        if (digitalRead(0) == LOW) {
          waitBootRelease(1500);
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
        if (mms == THEME_MASCOT_PENGUIN) {
          _tft.fillRect(W - m - 20, 3, 20, 26, C_PANEL);
          drawPenguin(W - m - 18, phase ? 4 : 5, 1);
        } else {
          int mw = (mms == THEME_MASCOT_SHARK) ? 52 : 44;
          int mx = W - m - mw;
          // Sprite ink sits in cols mx+1..mx+mw-2, rows 2..27; erasing only
          // that box keeps the header gloss and 4 px bottom clearance.
          _tft.fillRect(mx, 2, mw, 26, C_PANEL);
          if (mms == THEME_MASCOT_DOLPHIN)
            drawDolphin(mx, 1, 1, phase ? 1 : 0);
          else
            drawShark(mx, 1, 1, phase ? 1 : 0);
        }
      }
      delay(6);
    }
    if (woke) continue;  // screensaver woke: repaint the menu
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
      int row = (py - (MENU_TOP + 2)) / pitch;
      if (row < 0 || row >= visible || first + row >= count) return -1;
      int ry = MENU_TOP + row * pitch + 2;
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
      if (abs(cy - startY) > pitch / 2 || abs(cx - startX) > 24) moved = true;
      int dy = cy - dragY;
      if (dy >= pitch) {
        if (first > 0) { first--; dragged = true; }
        dragY = cy;
      } else if (dy <= -pitch) {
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
      uint32_t rel = millis();
      while (_touch.readRaw(a, b) && millis() - rel < 1500) delay(10);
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
  const int m = uiMargin(W);
  paintBackground();

  // Header strip: wave / hazard / plain rule tuned to the active skin.
  uint8_t hdr = themeHeader();
  if (hdr == 2) {
    for (int xx = 0; xx < W; xx++) {
      int hgt = 2 + (int)(sinf(xx * 0.0873f + 0.5f) + 0.5f);
      if (hgt < 1) hgt = 2;
      if (hgt > 4) hgt = 4;
      _tft.drawFastVLine(xx, 0, hgt, C_SEA);
      _tft.drawPixel(xx, 0, C_GREEN);
    }
  } else if (hdr == 3) {
    for (int xx = 0; xx < W; xx += 8) {
      _tft.fillRect(xx, 0, 4, 3, C_MARK);
      _tft.fillRect(xx + 4, 2, 4, 2, C_MARK);
    }
    _tft.drawFastHLine(0, 5, W, C_GREEN_DIM);
  } else {
    _tft.fillRect(0, 0, W, 3, C_GREEN);
    _tft.drawFastHLine(0, 3, W, C_PANEL2);
  }
  _tft.setTextDatum(TL_DATUM);
  drawBrand(m + 2, 10, true);

  // Flagship mascot stage: the active skin's mascot at 2x (dolphin 88x56,
  // shark 104x56, penguin 32x44) on a soft stage card. One cheap new frame
  // per boot line; the stage interior is refilled so frames never smear.
  const uint8_t ms = themeMascot();
  int stageW, stageH;
  if (ms == THEME_MASCOT_DOLPHIN || ms == THEME_MASCOT_SHARK) {
    stageW = (ms == THEME_MASCOT_SHARK ? 52 : 44) * 2 + 8;
    stageH = 28 * 2 + 8;
  } else if (ms == THEME_MASCOT_PENGUIN) {
    stageW = 16 * 2 + 8;
    stageH = 22 * 2 + 8;
  } else if (ms == THEME_MASCOT_GLOBE) {
    stageW = 64;
    stageH = 64;
  } else {
    stageW = 48;
    stageH = 48;
  }
  const int cardX = m, cardW = W - 2 * m, cardH = 124;
  const int cardY = H - 16 - cardH;
  const int stageX = W - m - stageW;
  int stageY = 8;
  if (stageY + stageH > cardY - 6) stageY = cardY - 6 - stageH;
  if (stageY < 8) stageY = 8;
  skinCard(_tft, stageX, stageY, stageW, stageH, 10, C_PANEL, themeFrame(),
           true, C_AMBER);
  int frame = 0;
  auto paintMascot = [&]() {
    skinFill(_tft, stageX + 2, stageY + 2, stageW - 4, stageH - 4, 8, C_PANEL);
    if (ms == THEME_MASCOT_DOLPHIN) {
      drawDolphin(stageX + 4, stageY + 4, 2, frame & 3);
    } else if (ms == THEME_MASCOT_SHARK) {
      drawShark(stageX + 4, stageY + 4, 2, frame & 3);
    } else if (ms == THEME_MASCOT_PENGUIN) {
      drawPenguin(stageX + 4, stageY + 4 + (frame & 1) * 3, 2);
    } else if (ms == THEME_MASCOT_GLOBE) {
      globe(stageX + stageW / 2, stageY + stageH / 2, 24,
            0.4f + frame * 0.5f, C_GREEN);
    } else {
      drawAperture(stageX + 6, stageY + 6, 3);
    }
  };

  // Boot log card: soft panel over the painted backdrop, READY chip, log
  // lines and progress bar all inside the border with 8 px padding.
  skinCard(_tft, cardX, cardY, cardW, cardH, 10, C_PANEL, themeFrame(),
           true, C_AMBER);
  const int lx = cardX + 8;
  const int barX = cardX + 10, barW = cardW - 20;
  const int barY = cardY + cardH - 15;
  skinCard(_tft, barX, cardY + 88, 72, 16, 5, C_PANEL2, C_GREEN, false);
  termText("READY", barX + 36, cardY + 96, 2, C_GREEN, C_PANEL2, MC_DATUM);
  _tft.setTextDatum(TR_DATUM);
  _tft.setTextColor(C_MUTED, C_PANEL);
  _tft.drawString("100%", cardX + cardW - 10, cardY + 92, 1);
  _tft.setTextDatum(TL_DATUM);

  int filled = 0;
  int lineY = cardY + 6;
  auto line = [&](const char *s, uint16_t col) {
    frame++;
    paintMascot();
    termText(s, lx, lineY, 2, col, C_PANEL, TL_DATUM);
    lineY += 16;
    filled += barW / 5;
    if (filled > barW) filled = barW;
    skinFill(_tft, barX, barY, barW, 8, 4, C_TRACK);
    skinStroke(_tft, barX, barY, barW, 8, 4, C_PANEL2);
    if (filled > 4)
      skinFill(_tft, barX + 2, barY + 2, filled - 4, 4, 2, C_GREEN);
    delay(110);
  };

  paintMascot();
  line("> boot / self test .. OK", C_TEXT);
  char pb[44];
  snprintf(pb, sizeof(pb), "> panel %dx%d ... OK", W, H);
  line(pb, C_TEXT);
  snprintf(pb, sizeof(pb), "> touch cal .. %s",
           _touch.cal.valid ? "stored" : "fallback");
  line(pb, C_TEXT);
  line("> storage ... unchecked", C_MUTED);
  line("> radios ... unchecked", C_MUTED);

  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_BG);
  _tft.drawString("hold BOOT: touch cal", m, H - 11, 1);
  _tft.setTextColor(C_GREEN_DIM, C_BG);
  _tft.drawRightString("v" CYDRA_VERSION, W - m, H - 11, 1);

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
    bool ss = screensaverActive();
    if (screensaverTick()) {
      delay(15);
      continue;
    }
    if (ss) {
      // Screensaver woke: swallow the wake tap, repaint and restart hold.
      (void)screensaverJustWoke();
      waitRelease(1500);
      _touch.clearLatch();
      drawFace(false);
      start = millis();
      lastBlink = millis();
      blink = false;
      continue;
    }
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

namespace {

struct SsTextState {
  uint8_t datum, font, size;
  uint16_t fg, bg, pad;
};

void ssSaveText(TFT_eSPI &t, SsTextState &s) {
  s.datum = t.getTextDatum();
  s.font = t.textfont;
  s.size = t.textsize;
  s.fg = (uint16_t)t.textcolor;
  s.bg = (uint16_t)t.textbgcolor;
  s.pad = t.getTextPadding();
}

void ssRestoreText(TFT_eSPI &t, const SsTextState &s) {
  t.setTextColor(s.fg, s.bg);
  t.setTextSize(s.size);
  t.setTextFont(s.font);
  t.setTextDatum(s.datum);
  t.setTextPadding(s.pad);
}

struct SsBox {
  int x, y, w, h;
};

// ASCII ocean scene: all art lives in flash, no frame buffer or heap.
const uint8_t kSsDimLevel = 36;
const uint32_t kSsFrameMs = 110UL;
const uint32_t kSsDolphinCycle = 9000UL;
const uint32_t kSsPopupPeriod = 6500UL;
const uint32_t kSsPopupHold = 2600UL;
const int kSsDolphinCols = 14;
const int kSsDolphinRows = 4;
const int kSsBubbles = 4;

const char *const kSsDolphinArt[kSsDolphinRows] = {
    "      __",
    R"(   __/  \__)",
    R"(<_/ o     \__>)",
    R"(  \__   __/)",
};

const char *const kSsPopups[] = {
    R"(    .-.
  <o)))><
    ~ ~)",
    R"(     .-----.
    / o     \
  <(  .___.  )~
    \_______/)",
    R"(    ) )
  .------.
  |      |]
  '------')",
    R"(   *   .   *
 .   *   .   *
   *  .   *)",
    R"(  o   .   o
     bloop
  .   o   .)",
    "just keep swimming",
    "all quiet below",
    "deep blue idle",
};

void ssClearBox(TFT_eSPI &t, const SsBox &b, int W, int H) {
  int x0 = b.x < 0 ? 0 : b.x;
  int y0 = b.y < 0 ? 0 : b.y;
  int x1 = b.x + b.w;
  int y1 = b.y + b.h;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x1 > x0 && y1 > y0)
    t.fillRect(x0, y0, x1 - x0, y1 - y0, TFT_BLACK);
}

void ssClearCell(TFT_eSPI &t, int x, int y, int W, int H) {
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + 6;
  int y1 = y + 8;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x1 > x0 && y1 > y0)
    t.fillRect(x0, y0, x1 - x0, y1 - y0, TFT_BLACK);
}

void ssDrawWaves(TFT_eSPI &t, int W, int waveY, uint32_t now) {
  static const char kPatA[] = "~  ~   ^ ~~  ~    ~ ~   ^~~ ~  ";
  static const char kPatB[] = "  ~ ~~   ~  ^ ~    ~  ~~ ^ ~   ";
  int cols = W / 12 + 2;
  if (cols > 46) cols = 46;
  char row[48];
  t.setTextFont(1);
  t.setTextSize(2);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);

  int lenA = (int)strlen(kPatA);
  int shiftA = (int)((now / 36UL) % (uint32_t)(lenA * 12));
  int baseA = shiftA / 12;
  for (int i = 0; i < cols; i++) row[i] = kPatA[(baseA + i) % lenA];
  row[cols] = 0;
  t.setTextColor(TFT_DARKCYAN, TFT_BLACK);
  t.drawString(row, -(shiftA % 12), waveY);

  int lenB = (int)strlen(kPatB);
  int shiftB = (int)((now / 27UL) % (uint32_t)(lenB * 12));
  int baseB = shiftB / 12;
  for (int i = 0; i < cols; i++) row[i] = kPatB[(baseB + i) % lenB];
  row[cols] = 0;
  t.setTextColor(TFT_CYAN, TFT_BLACK);
  t.drawString(row, -(shiftB % 12), waveY + 16);
}

void ssDolphinPos(uint32_t now, int W, int waveY, int zoneTop, int scale,
                  int &x, int &y) {
  int sw = kSsDolphinCols * 6 * scale;
  int sh = kSsDolphinRows * 8 * scale;
  uint32_t cyc = now % kSsDolphinCycle;
  float p = (float)cyc / (float)kSsDolphinCycle;
  x = -sw + (int)(p * (float)(W + sw));
  int baseTop = waveY - sh + 12;
  int topLimit = zoneTop + 2;
  if (baseTop < topLimit + 8) baseTop = topLimit + 8;
  int peak = baseTop - topLimit;
  if (peak < 0) peak = 0;
  float q = (p - 0.2f) / 0.6f;
  int lift = 0;
  if (q > 0.0f && q < 1.0f) lift = (int)((float)peak * sinf(q * PI));
  y = baseTop - lift;
}

SsBox ssDolphinBox(uint32_t now, int W, int waveY, int zoneTop, int scale) {
  int x, y;
  ssDolphinPos(now, W, waveY, zoneTop, scale, x, y);
  int sh = kSsDolphinRows * 8 * scale;
  SsBox b;
  b.x = x - 15 * scale - 8;
  b.y = y - 4;
  b.w = kSsDolphinCols * 6 * scale + 15 * scale + 14;
  b.h = sh + 4 * scale + 16;
  return b;
}

void ssDrawDolphin(TFT_eSPI &t, uint32_t now, int W, int waveY,
                   int zoneTop, int scale) {
  int x, y;
  ssDolphinPos(now, W, waveY, zoneTop, scale, x, y);
  int sh = kSsDolphinRows * 8 * scale;
  t.setTextFont(1);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  t.setTextSize(1);
  t.setTextColor(TFT_CYAN, TFT_BLACK);
  char bub[2] = {'o', 0};
  int bobA = (int)(3.0f * sinf((float)(now % 1257UL) * 0.005f));
  int bobB = (int)(3.0f * sinf((float)((now + 400UL) % 1257UL) * 0.005f));
  int bobC = (int)(3.0f * sinf((float)((now + 800UL) % 1257UL) * 0.005f));
  t.drawString(bub, x - 8 * scale, y + sh - 8 * scale + bobA);
  bub[0] = '.';
  t.drawString(bub, x - 15 * scale, y + sh + 2 * scale + bobB);
  bub[0] = 'o';
  t.drawString(bub, x - 4 * scale, y + sh + 4 * scale + bobC);

  t.setTextSize(scale);
  t.setTextColor(TFT_WHITE, TFT_BLACK);
  int ch = 8 * scale;
  for (int i = 0; i < kSsDolphinRows; i++)
    t.drawString(kSsDolphinArt[i], x, y + i * ch);
}

void ssBubblePos(uint32_t now, int i, int W, int waveY, int &x, int &y) {
  uint32_t period = 5200UL + (uint32_t)i * 900UL;
  uint32_t cyc = (now + (uint32_t)i * 1700UL) % period;
  float p = (float)cyc / (float)period;
  int rise = 58 + i * 6;
  float sway = sinf(p * 6.2831853f + (float)i * 1.7f);
  x = (W * (i + 1)) / (kSsBubbles + 1) + (int)(6.0f * sway);
  y = waveY - 2 - (int)(p * (float)rise);
}

void ssDrawBubbles(TFT_eSPI &t, uint32_t now, int W, int waveY) {
  t.setTextFont(1);
  t.setTextSize(1);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  t.setTextColor(TFT_CYAN, TFT_BLACK);
  for (int i = 0; i < kSsBubbles; i++) {
    int x, y;
    ssBubblePos(now, i, W, waveY, x, y);
    uint32_t period = 5200UL + (uint32_t)i * 900UL;
    uint32_t cyc = (now + (uint32_t)i * 1700UL) % period;
    char buf[2];
    buf[0] = (cyc * 10UL < period * 5UL) ? '.' : 'o';
    buf[1] = 0;
    t.drawString(buf, x, y);
  }
}

void ssPopupSize(const char *s, int &lines, int &cols) {
  lines = 1;
  cols = 0;
  int cur = 0;
  for (const char *p = s;; ++p) {
    if (*p == '\n' || *p == 0) {
      if (cur > cols) cols = cur;
      if (*p == 0) break;
      lines++;
      cur = 0;
    } else {
      cur++;
    }
  }
}

SsBox ssPopupBox(int id, int W, int H) {
  int lines = 1, cols = 0;
  ssPopupSize(kSsPopups[id], lines, cols);
  int px = (W - cols * 12) / 2;
  int py = (H >= 300) ? 16 : 8;
  SsBox b;
  b.x = px - 4;
  b.y = py - 4;
  b.w = cols * 12 + 8;
  b.h = lines * 16 + 8;
  return b;
}

int ssPopupAt(uint32_t now) {
  uint32_t phase = now % kSsPopupPeriod;
  if (phase >= kSsPopupHold) return -1;
  uint32_t slot = now / kSsPopupPeriod;
  uint32_t h = slot * 2654435761u + 0x9E3779B9u;
  h ^= h >> 16;
  return (int)(h % (uint32_t)(sizeof(kSsPopups) / sizeof(kSsPopups[0])));
}

void ssDrawPopup(TFT_eSPI &t, int id, int W, int H) {
  t.setTextFont(1);
  t.setTextSize(2);
  t.setTextColor(TFT_WHITE, TFT_BLACK);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  int py = (H >= 300) ? 16 : 8;
  const char *s = kSsPopups[id];
  int len = (int)strlen(s);
  char line[32];
  int row = 0;
  int i = 0;
  while (i <= len) {
    int n = 0;
    while (i < len && s[i] != '\n') {
      if (n < (int)sizeof(line) - 1) line[n++] = s[i];
      i++;
    }
    line[n] = 0;
    int lw = n * 12;
    t.drawString(line, (W - lw) / 2, py + row * 16);
    row++;
    if (i >= len) break;
    i++;
  }
}

void ssDrawFrame(TFT_eSPI &t, uint32_t prevT, uint32_t now, bool first) {
  int W = t.width();
  int H = t.height();
  int waveY = H - 36;
  int zoneTop = H / 3;
  int scale = (W >= 420) ? 3 : 2;

  int prevPop = ssPopupAt(prevT);
  int curPop = ssPopupAt(now);
  if (!first && prevPop >= 0 && prevPop != curPop)
    ssClearBox(t, ssPopupBox(prevPop, W, H), W, H);

  ssClearBox(t, ssDolphinBox(prevT, W, waveY, zoneTop, scale), W, H);
  ssClearBox(t, ssDolphinBox(now, W, waveY, zoneTop, scale), W, H);

  for (int i = 0; i < kSsBubbles; i++) {
    int x, y;
    ssBubblePos(prevT, i, W, waveY, x, y);
    ssClearCell(t, x, y, W, H);
    ssBubblePos(now, i, W, waveY, x, y);
    ssClearCell(t, x, y, W, H);
  }

  int bandTop = waveY - 2;
  t.fillRect(0, bandTop, W, H - bandTop, TFT_BLACK);
  ssDrawWaves(t, W, waveY, now);
  ssDrawDolphin(t, now, W, waveY, zoneTop, scale);
  ssDrawBubbles(t, now, W, waveY);
  if (curPop >= 0 && (first || curPop != prevPop))
    ssDrawPopup(t, curPop, W, H);
}

}  // namespace

bool UI::screensaverTick() {
  uint32_t now = millis();
  int tx, ty;
  bool down = _touch.read(tx, ty);  // refreshes latch without consuming it

  // Swallow the rest of the press that woke the screensaver.
  if (_ssSwallow) {
    _touch.clearLatch();
    if (down) {
      _ssLastActivity = now;
    } else {
      _ssSwallow = false;
    }
    return false;
  }

  if (_ssActive) {
    uint32_t held = (uint32_t)(now - _ssLastActivity);
    bool boot = false;
    if (digitalRead(0) == LOW) {
      delay(25);
      boot = digitalRead(0) == LOW;
    }
    if (down || _touch.hasLatch() || _touch.idleMs() < held || boot) {
      _touch.clearLatch();
      _ssSwallow = down;
      _ssActive = false;
      _ssJustWoke = true;
      // Exact pre-screensaver level: backlightOff leaves 0, setBrightness
      // would clamp it up to 24.
      _brightness = _ssSavedBright;
#ifdef TFT_BL
      ledcWrite(7, _ssSavedBright);
#endif
      if (boot) {
        // Swallow the BOOT press that woke the panel so holding it does not
        // immediately exit the screen underneath.
        waitBootRelease(1500);
      }
      _ssLastActivity = millis();
      return false;
    }
    if ((uint32_t)(now - _ssLastDraw) >= kSsFrameMs) {
      uint32_t prev = _ssLastDraw;
      _ssLastDraw = now;
      SsTextState save;
      ssSaveText(_tft, save);
      ssDrawFrame(_tft, prev, now, false);
      ssRestoreText(_tft, save);
    }
    return true;
  }

  // Track touch activity without eating latches meant for other screens.
  if (down || _touch.hasLatch()) _ssLastActivity = now;
  uint32_t act = now - _touch.idleMs();
  if ((int32_t)(act - _ssLastActivity) > 0) _ssLastActivity = act;

  if ((uint32_t)(now - _ssLastActivity) < 10000UL) return false;

  _ssActive = true;
  _ssJustWoke = false;
  _ssSavedBright = _brightness;
  _ssLastDraw = now;
  _touch.clearLatch();
#ifdef TFT_BL
  // Dim the panel while the screensaver runs; wake restores the exact level.
  uint8_t dim = _ssSavedBright < kSsDimLevel ? _ssSavedBright : kSsDimLevel;
  ledcWrite(7, dim);
#endif
  SsTextState save;
  ssSaveText(_tft, save);
  _tft.fillScreen(TFT_BLACK);
  ssDrawFrame(_tft, now, now, true);
  ssRestoreText(_tft, save);
  return true;
}

bool UI::screensaverJustWoke() {
  if (!_ssJustWoke) return false;
  _ssJustWoke = false;
  return true;
}

void UI::screensaverReset() { _ssLastActivity = millis(); }

void uiPolishPalette(uint16_t p[11]) { (void)p; }
void uiPolishPalette() {}
void themePreviewColors(uint8_t i, uint16_t out[11]) { themeColors(i, out); }
