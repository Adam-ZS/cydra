#include "theme.h"
#include "config.h"
#include <Preferences.h>

// Palette globals declared in config.h plus the four extras declared in
// theme.h. Every draw call keeps using C_* and follows the active theme.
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
uint16_t C_WARN;
uint16_t C_SEL;
uint16_t C_PRESSED;
uint16_t C_TRACK;
uint16_t C_SEA;
uint16_t C_FOAM;
uint16_t C_MARK;

// One row per look. The first six fields are the original header (pri, sec,
// bg, layout, deco) kept in the same order; everything after is appended.
// Palettes are explicit 15-colour sets so no auto-lifting can wash out a
// skin; NVS indices 0-17 are unchanged and new themes only append at the end.
struct ThemeDef {
  const char *name;
  uint16_t pri, sec, bg;
  uint8_t layout;  // 0 = classic cards, 1 = flat list
  uint8_t deco;    // 0 none, 1 penguin, 2 dolphin, 3 shark
  // Appended palette:
  uint16_t panel, panel2, border, cyan, text, muted, good, warn, bad;
  uint16_t sel, pressed, track;
  // Appended skin:
  uint8_t pattern;  // THEME_PATTERN_*
  uint8_t shape;    // THEME_SHAPE_*
  uint8_t mascot;   // THEME_MASCOT_*
  uint8_t borderStyle;  // THEME_BORDER_*
  uint8_t icon;     // THEME_ICON_*
  const char *tag;  // brand / home tagline
  uint8_t header, footer, tile;  // per-skin chrome variants
  uint8_t speed;    // mascot tick interval in ms
  uint8_t flags;    // skin feature bits
  uint16_t sea, foam, mark;      // mascot/danger extras (0 = derive)
};

static const ThemeDef THEMES[] = {
    {"Field Lens", 0x3EF0, 0xF587, 0x0081, 0, 0,
     0x08E2, 0x1143, 0x2247, 0x5EDA, 0xEFBD,
     0x9DD4, 0xBF6B, 0xFE09, 0xFACB,
     0x1A66, 0x1183, 0x1A06,
     0, 0, 0, 3, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Flipper", 0xFB42, 0xFEE9, 0x0841, 1, 0,
     0x10A3, 0x2105, 0x39E9, 0x4E1E, 0xF79D,
     0xAD33, 0x7ECA, 0xFF51, 0xF96F,
     0x4162, 0x20C2, 0x2923,
     3, 3, 0, 0, 1, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Penguin", 0xAF3F, 0x6DBD, 0x0042, 0, 1,
     0x08C4, 0x1147, 0x224C, 0x5F3A, 0xF7DF,
     0x9578, 0x7F15, 0xFE4A, 0xFB4F,
     0x19EB, 0x1168, 0x1988,
     9, 0, 1, 1, 3, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Default", 0xE299, 0xFCF8, 0x0822, 0, 0,
     0x1884, 0x20C6, 0x418B, 0x6E9E, 0xF77F,
     0xACF7, 0x7F14, 0xFE2B, 0xFA0A,
     0x3909, 0x28A6, 0x2908,
     8, 0, 0, 0, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"White", 0x10C3, 0x5B2E, 0xF7BD, 0, 0,
     0xFFFF, 0xEF5C, 0xCE37, 0x2B71, 0x10A3,
     0x52CC, 0x1BC9, 0xA2E0, 0xC147,
     0xCEDD, 0xB65B, 0xDEB9,
     8, 0, 0, 0, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Dark Gray", 0xD6FC, 0x8D15, 0x0882, 0, 0,
     0x18E4, 0x2145, 0x3A29, 0x663A, 0xF7BE,
     0x9D35, 0x6EB3, 0xEDAB, 0xF32D,
     0x3A29, 0x2987, 0x2986,
     3, 0, 0, 0, 1, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Red", 0xFAE9, 0xFD0F, 0x0820, 0, 0,
     0x2062, 0x28A2, 0x5925, 0x6E3C, 0xFF9D,
     0xC513, 0x6EB3, 0xFF0F, 0xF973,
     0x48C3, 0x3082, 0x3103,
     3, 3, 0, 2, 1, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Orange", 0xFBC2, 0xFE0F, 0x1040, 0, 0,
     0x18A1, 0x28E1, 0x59E3, 0x665D, 0xFFBD,
     0xBD51, 0x86CD, 0xFF2B, 0xF96D,
     0x4962, 0x30E1, 0x3123,
     4, 0, 0, 1, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Yellow", 0xFF09, 0x85B9, 0x0860, 0, 0,
     0x18C1, 0x2921, 0x5243, 0x5E5B, 0xFFDC,
     0xBDB1, 0x8ECD, 0xFB43, 0xFA6D,
     0x39A2, 0x2921, 0x39A3,
     6, 0, 0, 3, 3, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Lime", 0xB787, 0xF74D, 0x0060, 0, 0,
     0x10C1, 0x1922, 0x3284, 0x5EDA, 0xF7DD,
     0xADF2, 0x5F11, 0xFCE5, 0xFACD,
     0x2A43, 0x1941, 0x21A3,
     7, 2, 0, 0, 1, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Green", 0x2F0F, 0x7F5A, 0x0061, 0, 0,
     0x08E2, 0x1143, 0x2287, 0x5EBD, 0xEFDE,
     0x9DD4, 0xB76B, 0xFE09, 0xFAEC,
     0x1A46, 0x1183, 0x19E5,
     7, 0, 0, 1, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Dark Green", 0x2DAF, 0x7DD3, 0x0081, 0, 0,
     0x08E2, 0x0963, 0x1A46, 0x4DF9, 0xE7BD,
     0x8DB4, 0xA70D, 0xEDAB, 0xEB0D,
     0x1246, 0x0984, 0x11C5,
     4, 0, 0, 0, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Lt Blue", 0x6E9F, 0xA4DE, 0x0042, 0, 0,
     0x08A4, 0x1127, 0x222D, 0x5F5C, 0xEFBF,
     0x9578, 0x66F4, 0xFE4A, 0xFB0E,
     0x1A0C, 0x1169, 0x1189,
     5, 1, 0, 0, 3, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Blue", 0x3BDF, 0xB63F, 0x0042, 0, 0,
     0x08A5, 0x10E7, 0x21EF, 0x56DD, 0xEF9F,
     0x9519, 0x5EB4, 0xFE4A, 0xFAEF,
     0x19AE, 0x1109, 0x114A,
     4, 0, 0, 3, 0, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Midnight", 0x7C7F, 0xD4DF, 0x0022, 0, 0,
     0x1085, 0x10C7, 0x31AC, 0x66DD, 0xF79F,
     0x9CF8, 0x66D5, 0xFE8C, 0xFAEF,
     0x214B, 0x18E8, 0x1909,
     9, 0, 0, 1, 3, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Purple", 0x9B5F, 0xCD9F, 0x0822, 0, 0,
     0x1886, 0x20A7, 0x414D, 0x66DD, 0xF77F,
     0xA4D8, 0x6EF3, 0xFE4A, 0xFAEF,
     0x310B, 0x20A8, 0x28E9,
     7, 2, 0, 2, 1, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Magenta", 0xFA7B, 0xD4DF, 0x0822, 0, 0,
     0x2064, 0x2886, 0x590B, 0x5EDD, 0xFF9F,
     0xBCD8, 0x66F4, 0xFE4A, 0xF96A,
     0x48CA, 0x3088, 0x30A7,
     5, 1, 0, 3, 2, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Pink", 0xFBF7, 0xDD1E, 0x1042, 0, 0,
     0x2883, 0x30C5, 0x6969, 0x6E9D, 0xFF9E,
     0xC516, 0x6EF3, 0xFE4A, 0xF96A,
     0x5929, 0x40C6, 0x4107,
     5, 1, 0, 1, 2, "FIELD LENS",
     0, 0, 0, 110, 0, 0x0000, 0x0000, 0x0000},
    {"Dolphin", 0x46DF, 0x5F18, 0x0083, 0, 2,
     0x0906, 0x1168, 0x1AAE, 0x7F1F, 0xEFDF,
     0x8D98, 0x6F54, 0xFE4A, 0xFAED,
     0x122B, 0x0988, 0x11C9,
     1, 1, 3, 0, 3, "DOLPHIN",
     2, 1, 1, 140, 1, 0x1C77, 0xE7DF, 0xFAED},
    {"Shark", 0xEF9E, 0x7E5D, 0x0062, 0, 3,
     0x08C4, 0x1126, 0x222B, 0x9F3E, 0xF7DF,
     0x8D57, 0x5694, 0xFD87, 0xF9C9,
     0x220A, 0x1987, 0x19A8,
     2, 2, 4, 1, 1, "SHARK",
     3, 2, 2, 130, 0, 0x2B71, 0xEFBF, 0xF9C9},
};

static const uint8_t kThemeCount = sizeof(THEMES) / sizeof(THEMES[0]);
static uint8_t gCurrent = 0;
static uint8_t gLayout = 0;
static uint8_t gDeco = 0;

static const char *kNvsNs = "cydlook";
static const char *kNvsKey = "theme";

// Mix two RGB565 colours without unpacking to floats.
static uint16_t mix565(uint16_t a, uint16_t b, uint8_t t) {
  int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  int rr = ar + (br - ar) * t / 255;
  int rg = ag + (bg - ag) * t / 255;
  int rb = ab + (bb - ab) * t / 255;
  return (uint16_t)((rr << 11) | (rg << 5) | rb);
}

static const ThemeDef &themeAt(int i) {
  if (i < 0) return THEMES[gCurrent];
  if (i >= kThemeCount) i = 0;
  return THEMES[i];
}

uint8_t themeCount() { return kThemeCount; }
uint8_t themeLayout() { return gLayout; }
bool themePenguin() { return gDeco == 1; }
uint8_t themeDeco() { return gDeco; }
uint8_t themeCurrent() { return gCurrent; }
const char *themeName(uint8_t i) {
  return THEMES[i < kThemeCount ? i : 0].name;
}

uint8_t themeMascot(int i) { return themeAt(i).mascot; }
uint8_t themePattern(int i) { return themeAt(i).pattern; }
uint8_t themeShape(int i) { return themeAt(i).shape; }
uint8_t themeBorder(int i) { return themeAt(i).borderStyle; }
uint8_t themeIcon(int i) { return themeAt(i).icon; }
const char *themeTag(int i) { return themeAt(i).tag; }
uint8_t themeHeader(int i) { return themeAt(i).header; }
uint8_t themeFooter(int i) { return themeAt(i).footer; }
uint8_t themeTile(int i) { return themeAt(i).tile; }
uint8_t themeSpeed(int i) { return themeAt(i).speed; }
uint8_t themeFlags(int i) { return themeAt(i).flags; }

// 11-slot view used by the picker and existing callers: copy straight from
// the explicit table row.
void themeColors(uint8_t i, uint16_t out[11]) {
  if (i >= kThemeCount) i = 0;
  const ThemeDef &t = THEMES[i];
  out[0] = t.bg;
  out[1] = t.panel;
  out[2] = t.panel2;
  out[3] = t.pri;
  out[4] = t.border;
  out[5] = t.sec;
  out[6] = t.cyan;
  out[7] = t.text;
  out[8] = t.muted;
  out[9] = t.good;
  out[10] = t.bad;
}

// Full 15-slot view including the warn/sel/pressed/track surfaces.
void themeFull(uint8_t i, uint16_t out[15]) {
  if (i >= kThemeCount) i = 0;
  const ThemeDef &t = THEMES[i];
  out[0] = t.bg;
  out[1] = t.panel;
  out[2] = t.panel2;
  out[3] = t.border;
  out[4] = t.pri;
  out[5] = t.sec;
  out[6] = t.cyan;
  out[7] = t.text;
  out[8] = t.muted;
  out[9] = t.good;
  out[10] = t.warn;
  out[11] = t.bad;
  out[12] = t.sel;
  out[13] = t.pressed;
  out[14] = t.track;
}

void themeApply(uint8_t i, bool persist) {
  if (i >= kThemeCount) i = 0;
  uint16_t p[11];
  themeColors(i, p);
  const ThemeDef &t = THEMES[i];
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
  C_WARN = t.warn;
  C_SEL = t.sel;
  C_PRESSED = t.pressed;
  C_TRACK = t.track;
  // Mascot / skin extras: explicit when the theme supplies them, otherwise
  // derived so legacy themes keep the old palette roles.
  C_SEA = t.sea ? t.sea : mix565(t.sec, t.panel, 96);
  C_FOAM = t.foam ? t.foam : t.text;
  C_MARK = t.mark ? t.mark : t.bad;
  gCurrent = i;
  gLayout = t.layout;
  gDeco = t.deco;
  Serial.printf("[THEME] %u %s bg=%04X pri=%04X sec=%04X mascot=%u pat=%u shape=%u\n",
                (unsigned)i, t.name, C_BG, C_GREEN, C_AMBER,
                (unsigned)t.mascot, (unsigned)t.pattern, (unsigned)t.shape);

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
