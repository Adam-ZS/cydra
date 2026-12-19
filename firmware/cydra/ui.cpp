#include "ui.h"
#include "theme.h"
#include <ctype.h>
#include <Preferences.h>

bool UI::begin() {
  _tft.init();
  _tft.setRotation(1);           // landscape on both CYD sizes
  _tft.fillScreen(C_BG);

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
  const bool flip = themeLayout() == 1;
  _tft.fillRect(0, 0, W, HEADER_H, flip ? C_PANEL : C_BG);
  _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN);

  _tft.setTextDatum(TL_DATUM);
  int x = 8;
  if (back) {
    if (flip) {
      _tft.fillRect(7, 4, 32, 24, C_PANEL2);
      _tft.drawRect(7, 4, 32, 24, C_GREEN);
    } else {
      _tft.fillRoundRect(7, 4, 32, 24, 5, C_PANEL);
      _tft.drawRoundRect(7, 4, 32, 24, 5, C_GREEN_DIM);
    }
    _tft.drawFastHLine(14, 27, 18, C_PANEL2);
    int cx = 23, cy = 16;
    for (int d = 0; d < 2; d++) {
      _tft.drawLine(cx - 7 + d, cy - 7, cx + 7 + d, cy + 7, C_AMBER);
      _tft.drawLine(cx - 7 + d, cy + 7, cx + 7 + d, cy - 7, C_AMBER);
    }
    x = 46;
  }
  // Titles are free text from the menu; shrink once before truncating so
  // "WI-FI / TOUCH" and friends keep every letter on a 320 px panel.
  // A walking penguin needs room on the right, so long titles shrink a
  // little sooner when that theme is active.
  int maxW = W - x - 8 - (themePenguin() ? 36 : 0);
  uint8_t sz = 3;
  if ((int)strlen(title) * 18 > maxW) sz = 2;
  if ((int)strlen(title) * 12 > maxW) sz = 1;
  char fit[40];
  textFit(title, fit, sizeof(fit), maxW, sz);
  termText(fit, x, sz == 3 ? 4 : (sz == 2 ? 8 : 12), sz, C_GREEN,
           flip ? C_PANEL : C_BG, TL_DATUM);
}

void UI::footer(const char *hint) {
  int W = _tft.width();
  int H = _tft.height();
  _tft.drawFastHLine(0, H - FOOTER_H, W, C_PANEL2);
  _tft.setTextDatum(TL_DATUM);
  _tft.setTextColor(C_MUTED, C_BG);
  char fit[72];
  textFit(hint, fit, sizeof(fit), W - 16, 1);
  _tft.drawString(fit, 8, H - FOOTER_H + 4, 1);
}

bool UI::intro(const char *title, const char *body) {
  int W = _tft.width();
  int H = _tft.height();
  _tft.fillScreen(C_BG);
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

void UI::drawHeart(int x, int y, int s, uint16_t color) {
  _tft.fillCircle(x + 3 * s, y + 3 * s, 3 * s, color);
  _tft.fillCircle(x + 8 * s, y + 3 * s, 3 * s, color);
  _tft.fillTriangle(x, y + 4 * s, x + 11 * s, y + 4 * s,
                    x + 5 * s, y + 11 * s, color);
  // tiny shine so it reads as a heart, not a red blob
  _tft.fillCircle(x + 3 * s, y + 2 * s, max(1, s), C_TEXT);
}

void UI::drawBrand(int x, int y, bool big) {
  _tft.setTextDatum(TL_DATUM);
  if (big) {
    _tft.setTextColor(C_GREEN, C_BG);
    _tft.drawString("CYDRA", x, y, 4);
    _tft.drawFastHLine(x, y + 25, 120, C_GREEN_DIM);
    _tft.setTextColor(C_AMBER, C_BG);
    _tft.drawString("FIELD LENS", x + 2, y + 30, 2);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString("v" CYDRA_VERSION, x + 2, y + 48, 1);
  } else {
    _tft.setTextColor(C_GREEN, C_BG);
    _tft.drawString("CYDRA", x, y, 2);
    _tft.setTextColor(C_AMBER, C_BG);
    _tft.drawString("/", x + 62, y + 3, 1);
    _tft.setTextColor(C_MUTED, C_BG);
    _tft.drawString("LENS", x + 72, y + 3, 1);
  }
}

void UI::drawAfMark(int x, int y, int s) {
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
      uint32_t rel = millis();
      while (_touch.pressed() && millis() - rel < 1500) delay(8);
      // The X in the header is a button on every screen that draws it.
      if (_backShown && y < HEADER_H) return false;
      return true;
    }
    delay(5);
  }
}

bool UI::backTapped() {
  if (!_backShown) return false;
  // Screens that own a long-running loop (sniffers, floods, portal) call this
  // every pass. Polling the I2C panel at full loop speed would fight the radio,
  // so a single check per 50 ms is plenty for a human finger.
  static uint32_t lastCheck = 0;
  uint32_t now = millis();
  if (now - lastCheck < 50) return false;
  lastCheck = now;

  int x, y;
  if (!_touch.read(x, y)) return false;
  if (y >= HEADER_H) return false;
  uint32_t rel = millis();
  while (_touch.pressed() && millis() - rel < 1000) delay(8);
  return true;
}

bool UI::textInput(const char *title, char *out, size_t maxLen) {
  int W = _tft.width();
  int H = _tft.height();
  if (maxLen < 2) return false;
  if (maxLen > 33) maxLen = 33;

  char buf[33] = "";
  bool caps = false;

  static const char *rows[4] = {
      "1234567890",
      "qwertyuiop",
      "asdfghjkl-",
      "zxcvbnm._/"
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
    _tft.fillScreen(C_BG);
    header(title, true);

    _tft.drawRoundRect(8, 38, W - 16, 26, 4, C_GREEN);
    _tft.fillRoundRect(9, 39, W - 18, 24, 3, C_PANEL);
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
        _tft.fillRoundRect(x, y, keyW, keyH, 3, C_PANEL);
        _tft.drawRoundRect(x, y, keyW, keyH, 3, C_GREEN_DIM);
        char label[2] = {rows[r][c], 0};
        if (caps) label[0] = (char)toupper((unsigned char)label[0]);
        _tft.setTextDatum(MC_DATUM);
        _tft.setTextColor(C_TEXT, C_PANEL);
        _tft.drawString(label, x + keyW / 2, y + keyH / 2, 2);
      }
    }

    _tft.fillRoundRect(6, bottomY, 62, 30, 4,
                       caps ? C_GREEN : C_PANEL2);
    _tft.drawRoundRect(6, bottomY, 62, 30, 4, C_GREEN);
    _tft.setTextDatum(MC_DATUM);
    _tft.setTextColor(caps ? C_BG : C_TEXT, caps ? C_GREEN : C_PANEL2);
    _tft.drawString("CAPS", 37, bottomY + 15, 1);

    _tft.fillRoundRect(spX, bottomY, spW, 30, 4, C_PANEL2);
    _tft.drawRoundRect(spX, bottomY, spW, 30, 4, C_GREEN);
    _tft.setTextColor(C_TEXT, C_PANEL2);
    _tft.drawString("SPACE", spX + spW / 2, bottomY + 15, 1);

    _tft.fillRoundRect(delX, bottomY, 42, 30, 4, C_PANEL2);
    _tft.drawRoundRect(delX, bottomY, 42, 30, 4, C_GREEN);
    _tft.setTextColor(C_TEXT, C_PANEL2);
    _tft.drawString("DEL", delX + 21, bottomY + 15, 1);

    _tft.fillRoundRect(okX, bottomY, 42, 30, 4, C_GREEN);
    _tft.drawRoundRect(okX, bottomY, 42, 30, 4, C_GREEN);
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
        caps = !caps;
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
          char ch = rows[r][c];
          if (caps) ch = (char)toupper((unsigned char)ch);
          size_t n = strlen(buf);
          if (n < maxLen - 1) {
            buf[n] = ch;
            buf[n + 1] = 0;
          }
        }
      }
    }
  }
}

void UI::drawIcon(int kind, int cx, int cy, uint16_t color) {
  switch (kind) {
    case 0:  // Wi-Fi: two arcs over a dot, erased out of solid circles
      _tft.drawCircle(cx, cy + 2, 9, color);
      _tft.drawCircle(cx, cy + 2, 5, color);
      _tft.fillRect(cx - 10, cy + 3, 21, 9, C_PANEL);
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
  _tft.drawLine(x, y, x + 6, y + 6, color);
  _tft.drawLine(x + 6, y + 6, x, y + 12, color);
  _tft.drawLine(x + 5, y, x + 11, y + 6, color);
  _tft.drawLine(x + 11, y + 6, x + 5, y + 12, color);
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
  if (r * 2 > h) r = h / 2;
  _tft.fillRoundRect(x + 2, y + 3, w, h, r, shade(base, -34));
  _tft.fillRoundRect(x, y, w, h, r, base);
  int half = h / 2;
  for (int i = 2; i < half - 1; i++) {
    int d = 30 - (i * 60) / half;
    _tft.drawFastHLine(x + r / 2, y + i, w - r, shade(base, d));
  }
  _tft.drawRoundRect(x, y, w, h, r, shade(base, 62));
  _tft.drawFastHLine(x + r, y + h - 2, w - 2 * r, shade(base, -46));
  _tft.fillRect(x + 3, y + 2, 2, 2, shade(base, 90));
}

void UI::waitRelease(uint32_t maxMs) {
  uint32_t t0 = millis();
  while (millis() - t0 < maxMs) {
    int x, y;
    if (!_touch.read(x, y)) return;
    delay(5);
  }
}

void UI::drawTile(int x, int y, int w, int h, int index,
                  const char *label, const char *sub) {
  glassPanel(x, y, w, h, 8, C_PANEL);
  _tft.drawRoundRect(x + 3, y + 3, w - 6, h - 6, 6, shade(C_PANEL, 22));

  // cut corner + diagonal accent: cheap, reads like a field terminal
  _tft.fillTriangle(x + w - 14, y + h, x + w, y + h - 14,
                    x + w - 1, y + h - 1, C_BG);
  _tft.drawLine(x + w - 14, y + h - 1, x + w - 1, y + h - 14, C_GREEN);

  _tft.fillRoundRect(x + 8, y + 8, 26, 14, 3, C_PANEL2);
  char idx[4];
  snprintf(idx, sizeof(idx), "%02d", index);
  termText(idx, x + 21, y + 9, 1, C_AMBER, C_PANEL2, TC_DATUM);

  drawIcon(index - 1, x + w - 18, y + 15, C_GREEN);

  char fitLabel[32];
  uint8_t lsz = 3;
  int lw = w - 18;
  if ((int)strlen(label) * 18 > lw) lsz = 2;
  textFit(label, fitLabel, sizeof(fitLabel), lw, lsz);
  termText(fitLabel, x + 9, y + (lsz == 3 ? 28 : 32), lsz, C_TEXT, C_PANEL,
           TL_DATUM);

  _tft.drawFastHLine(x + 10, y + h - 24, 20, C_AMBER);
  _tft.drawFastHLine(x + 32, y + h - 24, 8, C_GREEN_DIM);

  char cap[32];
  size_t n = strlen(sub);
  if (n > sizeof(cap) - 1) n = sizeof(cap) - 1;
  for (size_t i = 0; i < n; i++) cap[i] = (char)toupper((unsigned char)sub[i]);
  cap[n] = 0;
  _tft.setTextColor(C_MUTED, C_PANEL);
  _tft.drawString(cap, x + 9, y + h - 18, 1);
}

int UI::home(const char *title, const char *const *labels,
             const char *const *subs, int count) {
  int W = _tft.width();
  int H = _tft.height();
  if (count > 4) count = 4;

  const int m = 8;
  const int gap = 8;
  int top = HEADER_H + 8;
  int tileW = (W - m * 2 - gap) / 2;
  int tileH = (H - top - FOOTER_H - m - gap) / 2;
  const bool flip = themeLayout() == 1;
  const int lTop = HEADER_H + 10;
  const int lGap = 6;
  int lH = (H - lTop - FOOTER_H - 8 - (count - 1) * lGap) / count;


  for (;;) {
    _tft.fillScreen(C_BG);
    header("", false);
    drawBrand(8, 2, false);
    _tft.drawFastHLine(0, HEADER_H - 2, W, C_GREEN);
    drawAfMark(W - 68, 3, 1);
    (void)title;

    for (int i = 0; i < count; i++) {
      if (flip) {
        int x = 8;
        int y = lTop + i * (lH + lGap);
        int w = W - 16;
        _tft.fillRect(x, y, w, lH, C_PANEL);
        _tft.fillRect(x, y, 4, lH, C_GREEN);
        _tft.drawFastHLine(x, y + lH - 1, w, C_GREEN_DIM);
        char num[4];
        snprintf(num, sizeof(num), "%02d", i + 1);
        termText(num, x + 16, y + lH / 2 - 8, 2, C_GREEN, C_PANEL, TL_DATUM);
        int lw = w - 110;
        uint8_t lsz = 3;
        if ((int)strlen(labels[i]) * 18 > lw) lsz = 2;
        char fitL[32];
        textFit(labels[i], fitL, sizeof(fitL), lw, lsz);
        termText(fitL, x + 54, y + (lH - (lsz == 3 ? 24 : 16)) / 2, lsz,
                 C_TEXT, C_PANEL, TL_DATUM);
        drawChevron(x + w - 30, y + lH / 2, C_GREEN);
      } else {
        int x = m + (i % 2) * (tileW + gap);
        int y = top + (i / 2) * (tileH + gap);
        drawTile(x, y, tileW, tileH, i + 1, labels[i], subs[i]);
      }
    }

    footer("TAP A PANEL");

    int x = 0, y = 0;
    float ang = 0.0f;
    uint32_t spin = 0;
    static int pengX = 170;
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
        if (themePenguin()) {
          // Waddles the title bar, left to right, then loops. Costs one
          // 26x29 blit per frame and gives the theme its mascot.
          _tft.fillRect(pengX - 3, 1, 26, 29, C_BG);
          drawPenguin(pengX, 4, 1);
          pengX += 4;
          if (pengX > W - 92) pengX = 158;
        } else if (!flip) {
          // Small animated sphere between the wordmark and the AF badge. Two
          // lines of maths, and the home screen stops feeling like a static
          // poster while it waits for a finger.
          _tft.fillRect(W / 2 - 16, 2, 32, 27, C_BG);
          globe(W / 2, 15, 13, ang, C_GREEN);
          ang += 0.36f;
        }
      }
      delay(8);
    }
    if (!got) return -1;
    for (int i = 0; i < 120 && _touch.read(x, y); i++) delay(6);
    for (int i = 0; i < count; i++) {
      int tx, ty, tw, th;
      if (flip) {
        tx = 8;
        ty = lTop + i * (lH + lGap);
        tw = W - 16;
        th = lH;
      } else {
        tx = m + (i % 2) * (tileW + gap);
        ty = top + (i / 2) * (tileH + gap);
        tw = tileW;
        th = tileH;
      }
      if (x >= tx && x < tx + tw && y >= ty && y < ty + th) {
        if (flip) {
          _tft.drawRect(tx, ty, tw, th, C_AMBER);
          _tft.fillRect(tx, ty, 4, th, C_AMBER);
        } else {
          _tft.drawRoundRect(tx, ty, tileW, tileH, 6, C_AMBER);
          _tft.drawRoundRect(tx + 3, ty + 3, tileW - 6, tileH - 6, 4, C_AMBER);
          _tft.fillRoundRect(tx + 8, ty + 8, 26, 14, 3, C_AMBER);
          char idx[4];
          snprintf(idx, sizeof(idx), "%02d", i + 1);
          termText(idx, tx + 21, ty + 9, 1, C_BG, C_AMBER, TC_DATUM);
        }
        delay(90);
        return i;
      }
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

  for (;;) {
    _tft.fillScreen(C_BG);
    header(title, back);

    for (int i = 0; i < visible && first + i < count; i++) {
      int y = MENU_TOP + i * MENU_ROW_H;
      int bh = MENU_ROW_H - 4;
      char idx[4];
      snprintf(idx, sizeof(idx), "%02d", first + i + 1);

      if (flip) {
        // Flipper list: full-bleed rows, flat accent stripe, number pinned
        // right, no cards or chips. Reads as a different machine, not a
        // recolour of the same one.
        _tft.fillRect(0, y, W, bh, C_PANEL);
        _tft.drawFastHLine(0, y + bh - 1, W, C_GREEN_DIM);
        _tft.fillRect(0, y, 4, bh, C_GREEN);
        int iw = W - 112;
        uint8_t isz = 3;
        if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
        char fitItem[48];
        textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
        termText(fitItem, 16, isz == 3 ? y + 7 : (isz == 2 ? y + 12 : y + 15),
                 isz, C_TEXT, C_PANEL, TL_DATUM);
        termText(idx, W - 82, y + 12, 2, C_GREEN_DIM, C_PANEL, TR_DATUM);
        drawChevron(W - 60, y + 16, C_GREEN);
      } else {
        glassPanel(4, y, W - 44, bh, 6, C_PANEL);
        _tft.drawRoundRect(4, y, W - 44, bh, 6, C_GREEN_DIM);

        _tft.fillRoundRect(6, y + 2, 34, bh - 4, 4, C_PANEL2);
        _tft.fillRect(32, y + 2, 6, bh - 4, C_PANEL2);
        _tft.fillRect(7, y + bh - 5, 32, 2, C_GREEN_DIM);

        termText(idx, 23, y + 12, 2, C_GREEN, C_PANEL2, TC_DATUM);

        int iw = W - 64 - 50 - 6;
        uint8_t isz = 3;
        if ((int)strlen(items[first + i]) * 18 > iw) isz = 2;
        char fitItem[48];
        textFit(items[first + i], fitItem, sizeof(fitItem), iw, isz);
        termText(fitItem, 50, isz == 3 ? y + 8 : y + 13, isz, C_TEXT, C_PANEL,
                 TL_DATUM);

        drawChevron(W - 64, y + 16, C_GREEN);
        _tft.drawFastHLine(W - 76, y + 20, 5, C_AMBER);
      }
    }

    if (first > 0) {
      int y = MENU_TOP + 6;
      _tft.fillTriangle(W - 27, y + 10, W - 11, y + 10, W - 19, y, C_AMBER);
    }
    if (first + visible < count) {
      int y = MENU_TOP + visible * MENU_ROW_H - 16;
      _tft.fillTriangle(W - 27, y, W - 11, y, W - 19, y + 10, C_AMBER);
    }

    // Scroll position as a live bar in the right gutter plus a range in the
    // footer, so a long list never feels bottomless.
    if (count > visible) {
      int trackY = MENU_TOP, trackH = visible * MENU_ROW_H;
      _tft.fillRect(W - 3, trackY, 3, trackH, C_PANEL2);
      int knobH = trackH * visible / count;
      if (knobH < 12) knobH = 12;
      int knobY = trackY + (trackH - knobH) * first / (count - visible);
      _tft.fillRect(W - 3, knobY, 3, knobH, C_AMBER);
    }

    char foot[64];
    int lastRow = first + visible;
    if (lastRow > count) lastRow = count;
    snprintf(foot, sizeof(foot), "%d-%d/%d   X = BACK   TAP = OPEN",
             first + 1, lastRow, count);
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
      if (millis() - anim > 95) {
        anim = millis();
        phase = (phase + 1) % 3;
        if (themePenguin()) {
          // Bruce's shark swims behind the menus; this one just rides the
          // title bar, bobbing on the spot so it never eats a label.
          _tft.fillRect(W - 60, 1, 28, 29, flip ? C_PANEL : C_BG);
          drawPenguin(W - 56, phase == 1 ? 4 : 6, 1);
        } else if (!flip) {
          // Chevrons lean toward the list, three frames per cycle. Cheap, and
          // it keeps the eye moving down a screen that would otherwise sit dead.
          for (int i = 0; i < visible && first + i < count; i++) {
            int ry = MENU_TOP + i * MENU_ROW_H;
            _tft.fillRect(W - 66, ry + 6, 20, 28, C_PANEL);
            int off = phase == 0 ? 0 : (phase == 1 ? 3 : 5);
            drawChevron(W - 64 + off, ry + 16,
                        phase == 2 ? C_AMBER : C_GREEN);
          }
        }
      }
      delay(6);
    }
    if (!got) {
      if (back) return -1;
      continue;
    }
    if (back && y < HEADER_H) return -1;

    if (y >= MENU_TOP) {
      int row = (y - MENU_TOP) / MENU_ROW_H;
      int ry = MENU_TOP + row * MENU_ROW_H;
      if (row < visible && first + row < count) {
        if (flip) {
          _tft.drawRect(0, ry, W, MENU_ROW_H - 4, C_AMBER);
          _tft.fillRect(0, ry, 4, MENU_ROW_H - 4, C_AMBER);
        } else {
          _tft.drawRoundRect(4, ry, W - 44, MENU_ROW_H - 4, 6, C_AMBER);
          _tft.drawRoundRect(5, ry + 1, W - 46, MENU_ROW_H - 6, 5, C_GREEN_DIM);
        }
        delay(10);
      }
    }

    // Hold and drag to scroll: every row of travel pages the list by one, so
    // a swipe moves the menu instead of being swallowed as a dead press.
    int dragY = y;
    int startX = x, startY = y;
    bool dragged = false;
    bool moved = false;
    for (int i = 0; i < 200; i++) {
      int cx, cy;
      if (!_touch.read(cx, cy)) break;
      if (abs(cy - startY) > 14 || abs(cx - startX) > 14) moved = true;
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
    if (dragged || moved) continue;

    if (x > W - 44) {
      // A gutter tap pages through long menus. One row per tap made the
      // 16-entry Wi-Fi list a chore to reach the bottom of.
      if (y < H / 2) {
        first -= visible;
        if (first < 0) first = 0;
      } else {
        first += visible;
        if (first > count - visible) first = count - visible;
        if (first < 0) first = 0;
      }
      continue;
    }

    if (y >= MENU_TOP && y < MENU_TOP + visible * MENU_ROW_H) {
      int idx = first + (y - MENU_TOP) / MENU_ROW_H;
      if (idx < count) {
        int row = idx - first;
        int ry = MENU_TOP + row * MENU_ROW_H;
        int bh = MENU_ROW_H - 4;
        if (flip) {
          _tft.drawRect(0, ry, W, bh, C_AMBER);
          _tft.fillRect(0, ry, 4, bh, C_AMBER);
        } else {
          _tft.drawRoundRect(4, ry, W - 44, bh, 5, C_AMBER);
          _tft.fillRoundRect(6, ry + 2, 34, bh - 4, 4, C_AMBER);
          _tft.fillRect(32, ry + 2, 6, bh - 4, C_AMBER);
          char num[4];
          snprintf(num, sizeof(num), "%02d", idx + 1);
          termText(num, 23, ry + 12, 2, C_BG, C_AMBER, TC_DATUM);
        }
        delay(90);
        waitRelease(150);
        return idx;
      }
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
      _tft.fillScreen(C_BG);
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
      _tft.fillScreen(C_BG);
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
      _tft.fillScreen(C_BG);
      _tft.setTextDatum(TC_DATUM);
      _tft.setTextColor(C_BAD, C_BG);
      _tft.drawString("BAD AXIS MAPPING - RETRY", W / 2, H / 2, 2);
      delay(1200);
      continue;
    }

    c.valid = true;
    _touch.cal = c;

    // Verify with a center tap before committing.
    _tft.fillScreen(C_BG);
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

    _tft.fillScreen(C_BG);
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
  _tft.fillScreen(C_BG);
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

void UI::janeSplash() {
  // Public build has no boot reel.
}

void UI::splash() {

  int H = _tft.height();
  int y = H - 118;
  _tft.fillScreen(C_BG);
  _tft.setTextDatum(TL_DATUM);

  drawBrand(12, 8, true);
  drawAfMark(196, 64, 2);

  const int barY = H - 42;
  const int barW = 296;
  _tft.drawRect(12, barY, barW, 5, C_PANEL2);
  int filled = 0;
  auto line = [&](const char *s, uint16_t col) {
    termText(s, 12, y, 2, col, C_BG, TL_DATUM);
    y += 17;
    filled += barW / 5;
    _tft.fillRect(14, barY + 2, filled - 4, 1, C_GREEN);
    delay(110);
  };

  line("> boot / self test .. OK", C_TEXT);
  char pb[44];
  snprintf(pb, sizeof(pb), "> panel %dx%d ....... OK",
           _tft.width(), _tft.height());
  line(pb, C_TEXT);
  snprintf(pb, sizeof(pb), "> touch cal .... %s",
           _touch.cal.valid ? "stored" : "fallback");
  line(pb, C_TEXT);
  line("> storage .......... unchecked", C_TEXT);
  line("> radios ........... unchecked", C_TEXT);

  termText("> READY", 12, y + 2, 2, C_AMBER, C_BG, TL_DATUM);

  _tft.setTextColor(C_MUTED, C_BG);
  _tft.drawString("hold BOOT through splash: touch cal", 12, H - 11, 1);
  _tft.setTextColor(C_GREEN_DIM, C_BG);
  _tft.drawRightString("v" CYDRA_VERSION, _tft.width() - 10, H - 11, 1);

  delay(550);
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
    _tft.fillScreen(C_BG);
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
    _tft.drawString("tap to go back", cx, H - 14, 1);
  };

  drawFace(false);
  uint32_t start = millis();
  uint32_t lastBlink = millis();
  bool blink = false;

  while (millis() - start < (uint32_t)holdMs) {
    int x, y;
    if (_touch.read(x, y)) {
      waitRelease(200);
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
