#include "theme.h"
#include "config.h"
#include <Preferences.h>

// The palette itself. config.h declares these, so every draw call in the
// firmware keeps using the same names and gets whatever look is active.
uint16_t C_BG;
uint16_t C_PANEL;
uint16_t C_PANEL2;
uint16_t C_GREEN;
uint16_t C_GREEN_DIM;
uint16_t C_AMBER;
uint16_t C_CYAN;
uint16_t C_TEXT;
uint16_t C_MUTED;
uint16_t C_GOOD;
uint16_t C_BAD;
uint16_t C_ACCENT;
uint16_t C_ACCENT2;

#define RGB565(r, g, b)                                                        \
  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

// Three numbers per look: primary (text, buttons, live accents), secondary
// (dim labels, capture rail, secondary accents) and the background. Panels,
// borders and the dim outline are derived from those three so a new look only
// needs one line. The list follows Bruce's UI colour table, with Field Lens
// first because that is the one this board was tuned around.
struct ThemeDef {
  const char *name;
  uint16_t pri, sec, bg;
  uint8_t layout;  // 0 = classic cards, 1 = flipper flat list
  uint8_t deco;    // 0 = none, 1 = penguin that walks the header
};

static const ThemeDef THEMES[] = {
    {"Field Lens", RGB565(47, 204, 110), RGB565(224, 150, 31), RGB565(3, 5, 4), 0, 0},
    {"Flipper", 0xFC40, 0xFFE0, 0x0000, 1, 0},
    {"Penguin", RGB565(190, 235, 255), RGB565(120, 190, 230), RGB565(4, 8, 14), 0, 1},
    {"Default", 0xA80F, 0xCB76, 0x0000, 0, 0},
    {"White", 0xFFFF, 0xCE79, 0x0000, 0, 0},
    {"Dark Gray", 0x8430, 0x4228, 0x18A3, 0, 0},
    {"Red", 0xF800, 0xC8E4, 0x0000, 0, 0},
    {"Orange", 0xFC40, 0xFE30, 0x0000, 0, 0},
    {"Yellow", 0xFFE0, 0xCE6A, 0x0000, 0, 0},
    {"Lime", 0xBFE0, 0xF7F0, 0x0000, 0, 0},
    {"Green", 0x07E0, 0x75E4, 0x0000, 0, 0},
    {"Dark Green", 0x0620, 0x2524, 0x00E0, 0, 0},
    {"Lt Blue", 0x96FE, 0xD79F, 0x0000, 0, 0},
    {"Blue", 0x001F, 0x0019, 0x0000, 0, 0},
    {"Midnight", 0x1917, 0x52B4, 0x0007, 0, 0},
    {"Purple", 0x7819, 0x93B9, 0x0000, 0, 0},
    {"Magenta", 0xF81F, 0xE5FC, 0x0000, 0, 0},
    {"Pink", 0xEF7C, 0xFE39, 0xE015, 0, 0},
};

static const uint8_t kThemeCount = sizeof(THEMES) / sizeof(THEMES[0]);
static uint8_t gCurrent = 0;
static uint8_t gLayout = 0;
static uint8_t gDeco = 0;

static const char *kNvsNs = "cydlook";
static const char *kNvsKey = "theme";

// Mix two 565 colours without unpacking to floats: enough for panel fills.
static uint16_t mix565(uint16_t a, uint16_t b, uint8_t t) {
  int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  int rr = ar + (br - ar) * t / 255;
  int rg = ag + (bg - ag) * t / 255;
  int rb = ab + (bb - ab) * t / 255;
  return (uint16_t)((rr << 11) | (rg << 5) | rb);
}

uint8_t themeCount() { return kThemeCount; }
uint8_t themeLayout() { return gLayout; }
bool themePenguin() { return gDeco == 1; }
uint8_t themeCurrent() { return gCurrent; }
const char *themeName(uint8_t i) {
  return THEMES[i < kThemeCount ? i : 0].name;
}

static int lum565(uint16_t c) {
  int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  r = r * 255 / 31;
  g = g * 255 / 63;
  b = b * 255 / 31;
  return (r * 299 + g * 587 + b * 114) / 1000;
}

// A palette is only a theme if you can read it. Blend a colour toward white
// on a dark backdrop (or toward black on a light one) until it separates from
// the background by at least `need` luminance steps.
static uint16_t separate(uint16_t c, uint16_t bg, int need) {
  int lc = lum565(c), lb = lum565(bg);
  for (int i = 0; i < 8 && abs(lc - lb) < need; i++) {
    c = (lb > 127) ? mix565(c, 0x0000, 70) : mix565(c, 0xFFFF, 70);
    lc = lum565(c);
  }
  return c;
}

void themeColors(uint8_t i, uint16_t out[11]) {
  if (i >= kThemeCount) i = 0;
  const ThemeDef &t = THEMES[i];
  uint16_t white = 0xFFFF;
  out[0] = t.bg;                        // void
  uint16_t pri = separate(t.pri, t.bg, 110);
  uint16_t sec = separate(t.sec, t.bg, 90);
  out[1] = mix565(t.bg, pri, 26);       // panel
  out[2] = mix565(t.bg, pri, 52);       // panel2 / inner edge
  out[3] = pri;                         // text, buttons, live values
  out[4] = mix565(t.bg, pri, 128);      // dim outline
  out[5] = sec;                         // secondary accent
  out[6] = mix565(pri, white, 110);     // spare cyan slot
  out[7] = mix565(pri, white, 150);     // body text
  out[8] = sec;                         // muted
  out[9] = pri;                         // good
  out[10] = separate((pri == 0xF800) ? 0xFC40 : 0xF800, t.bg, 90);
}

void themeApply(uint8_t i, bool persist) {
  if (i >= kThemeCount) i = 0;
  uint16_t p[11];
  themeColors(i, p);
  C_BG = p[0];
  C_PANEL = p[1];
  C_PANEL2 = p[2];
  C_GREEN = p[3];
  C_GREEN_DIM = p[4];
  C_AMBER = p[5];
  C_CYAN = p[6];
  C_TEXT = p[7];
  C_MUTED = p[8];
  C_GOOD = p[9];
  C_BAD = p[10];
  C_ACCENT = p[3];
  C_ACCENT2 = p[5];
  gCurrent = i;
  gLayout = THEMES[i].layout;
  gDeco = THEMES[i].deco;
  Serial.printf("[THEME] %u %s bg=%04X pri=%04X sec=%04X\n", (unsigned)i,
                THEMES[i].name, C_BG, C_GREEN, C_AMBER);

  if (persist) {
    Preferences pref;
    if (pref.begin(kNvsNs, false)) {
      pref.putUChar(kNvsKey, i);
      pref.end();
    }
  }
}

void themeInit() {
  uint8_t saved = 0;
  Preferences pref;
  if (pref.begin(kNvsNs, true)) {
    saved = pref.getUChar(kNvsKey, 0);
    pref.end();
  }
  themeApply(saved, false);
}
