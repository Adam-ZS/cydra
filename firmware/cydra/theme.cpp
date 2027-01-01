#include "theme.h"
#include "config.h"
#include <Preferences.h>
#include <TFT_eSPI.h>

// Palette globals declared in config.h plus the extras declared in theme.h.
// Every draw call keeps using C_* and follows the active theme.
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
// Palettes are explicit so no auto-lifting can wash out a skin; NVS indices
// 0-17 are unchanged and the two flagships stay appended at 18/19.
// Text/accent roles are contrast-checked >= 4.68:1 on card and panel (text
// >= 5:1 on panel2/bg), so the extra surface layers are safe for labels.
struct ThemeDef {
  const char *name;
  uint16_t pri, sec, bg;
  uint8_t layout;  // 0 = classic cards, 1 = flat list
  uint8_t deco;    // 0 none, 1 penguin, 2 dolphin, 3 shark
  // Appended palette (12 explicit slots; 15 with pri/sec/bg):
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
  // Appended layered surfaces (0 = fall back to the base palette slot):
  uint16_t card;     // inner card face (layer between bg and panel)
  uint16_t frame;    // soft panel frame / edge tint
  uint16_t glow;     // highlight / halo tint
  uint16_t accent2;  // secondary accent / gradient end
  // Appended soft-edge / padding metadata:
  uint8_t padX, padY;  // outer content margin / inner card padding px
  uint8_t gap;         // gap between cards/rows px
  uint8_t radius;      // base soft corner radius px (0 = 6)
  uint8_t edge;        // 0 crisp, 1 soft, 2 glow
  uint8_t frameW;      // preferred panel border width px
  uint8_t density;     // backdrop density 0 none, 1 sparse, 2 normal, 3 dense
  uint8_t ink;         // backdrop ink strength (mix565 t; 0 = 26)
};

static const ThemeDef THEMES[] = {
    {"Field Lens", 0x3EF0, 0xF587, 0x0081, 0, 0,
     0x08E2, 0x1143, 0x2247, 0x5EDA, 0xEFBD,
     0x9DD4, 0xBF6B, 0xFE09, 0xFACB,
     0x1A66, 0x1183, 0x1A06,
     0, 0, 0, 3, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0162, 0x2BEA, 0x8735, 0xAE0F,
     10, 8, 8, 8, 1, 1,
     0, 0},
    {"Flipper", 0xFB42, 0xFEE9, 0x0841, 1, 0,
     0x10A3, 0x2105, 0x39E9, 0x4E1E, 0xF79D,
     0xAD33, 0x7ECA, 0xFF51, 0xF96F,
     0x4162, 0x20C2, 0x2923,
     10, 3, 0, 0, 1,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0105, 0x7A46, 0xF50D, 0xAE72,
     12, 6, 6, 3, 0, 1,
     1, 22},
    {"Penguin", 0xAF3F, 0x6DBD, 0x0042, 0, 1,
     0x08C4, 0x1147, 0x224C, 0x5F3A, 0xF7DF,
     0x9578, 0x7F15, 0xFE4A, 0xFB4F,
     0x19EB, 0x1168, 0x1988,
     9, 0, 1, 1, 3,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0149, 0x5412, 0xC77F, 0x665B,
     10, 8, 8, 8, 1, 1,
     2, 22},
    {"Default", 0xE299, 0xFCF8, 0x0822, 0, 0,
     0x1884, 0x20C6, 0x418B, 0x6E9E, 0xF77F,
     0xACF7, 0x7F14, 0xFE2B, 0xFA0A,
     0x3909, 0x28A6, 0x2908,
     8, 0, 0, 0, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x10E7, 0x79D0, 0xE49B, 0xBD9A,
     10, 8, 8, 8, 1, 1,
     1, 22},
    {"White", 0x10C3, 0x5B2E, 0xF7BD, 0, 0,
     0xFFFF, 0xEF5C, 0xCE37, 0x2B71, 0x10A3,
     0x52CC, 0x1BC9, 0xA2E0, 0xC147,
     0xCEDD, 0xB65B, 0xDEB9,
     11, 0, 0, 0, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0xEFFC, 0x842F, 0x10A3, 0x432F,
     12, 10, 9, 10, 1, 1,
     1, 14},
    {"Dark Gray", 0xD6FC, 0x8D15, 0x0882, 0, 0,
     0x18E4, 0x2145, 0x3A29, 0x663A, 0xF7BE,
     0x9D35, 0x6EB3, 0xEDAB, 0xF32D,
     0x3A29, 0x2987, 0x2986,
     3, 0, 0, 0, 1,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0965, 0x6BCF, 0xDF3C, 0x7577,
     10, 8, 8, 6, 1, 1,
     2, 26},
    {"Red", 0xFAE9, 0xFD0F, 0x0820, 0, 0,
     0x2062, 0x28A2, 0x5925, 0x6E3C, 0xFF9D,
     0xC513, 0x6EB3, 0xFF0F, 0xF973,
     0x48C3, 0x3082, 0x3103,
     6, 3, 0, 2, 1,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x18E2, 0x91C6, 0xFCD1, 0xBD74,
     12, 8, 8, 6, 2, 2,
     3, 30},
    {"Orange", 0xFBC2, 0xFE0F, 0x1040, 0, 0,
     0x18A1, 0x28E1, 0x59E3, 0x665D, 0xFFBD,
     0xBD51, 0x86CD, 0xFF2B, 0xF96D,
     0x4962, 0x30E1, 0x3123,
     12, 0, 0, 1, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x08E1, 0x9282, 0xFD6D, 0xB615,
     12, 8, 8, 6, 1, 1,
     2, 26},
    {"Yellow", 0xFF09, 0x85B9, 0x0860, 0, 0,
     0x18C1, 0x2921, 0x5243, 0x5E5B, 0xFFDC,
     0xBDB1, 0x8ECD, 0xFB43, 0xFA6D,
     0x39A2, 0x2921, 0x39A3,
     5, 0, 0, 3, 3,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x1942, 0x8BE5, 0xFF51, 0x6DF9,
     12, 10, 10, 12, 2, 1,
     2, 26},
    {"Lime", 0xB787, 0xF74D, 0x0060, 0, 0,
     0x10C1, 0x1922, 0x3284, 0x5EDA, 0xF7DD,
     0xADF2, 0x5F11, 0xFCE5, 0xFACD,
     0x2A43, 0x1941, 0x21A3,
     7, 2, 0, 0, 1,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0142, 0x5C45, 0xCF90, 0xAF12,
     12, 8, 8, 8, 1, 1,
     2, 24},
    {"Green", 0x2F0F, 0x7F5A, 0x0061, 0, 0,
     0x08E2, 0x1143, 0x2287, 0x5EBD, 0xEFDE,
     0x9DD4, 0xB76B, 0xFE09, 0xFAEC,
     0x1A46, 0x1183, 0x19E5,
     3, 0, 0, 1, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0162, 0x2409, 0x7F55, 0x6EFB,
     10, 8, 8, 8, 1, 1,
     1, 24},
    {"Dark Green", 0x2DAF, 0x7DD3, 0x0081, 0, 0,
     0x08E2, 0x0963, 0x1A46, 0x4DF9, 0xE7BD,
     0x8DB4, 0xA70D, 0xEDAB, 0xEB0D,
     0x1246, 0x0984, 0x11C5,
     4, 0, 0, 0, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x2144, 0x1B69, 0x7675, 0x65D5,
     10, 8, 8, 8, 1, 1,
     1, 24},
    {"Lt Blue", 0x6E9F, 0xA4DE, 0x0042, 0, 0,
     0x08A4, 0x1127, 0x222D, 0x5F5C, 0xEFBF,
     0x9578, 0x66F4, 0xFE4A, 0xFB0E,
     0x1A0C, 0x1169, 0x1189,
     4, 1, 0, 0, 3,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x0129, 0x3BB3, 0x9EFF, 0x85DD,
     12, 10, 10, 12, 2, 1,
     2, 28},
    {"Blue", 0x3BDF, 0xB63F, 0x0042, 0, 0,
     0x08A5, 0x10E7, 0x21EF, 0x56DD, 0xEF9F,
     0x9519, 0x5EB4, 0xFE4A, 0xFAEF,
     0x19AE, 0x1109, 0x114A,
     6, 0, 0, 3, 0,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x1067, 0x2A94, 0x855F, 0x867E,
     10, 8, 8, 6, 1, 1,
     2, 30},
    {"Midnight", 0x7C7F, 0xD4DF, 0x0022, 0, 0,
     0x1085, 0x10C7, 0x31AC, 0x66DD, 0xF79F,
     0x9CF8, 0x66D5, 0xFE8C, 0xFAEF,
     0x214B, 0x18E8, 0x1909,
     9, 0, 0, 1, 3,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x00C9, 0x4A92, 0xADBF, 0x9D9E,
     10, 8, 8, 6, 1, 1,
     3, 30},
    {"Purple", 0x9B5F, 0xCD9F, 0x0822, 0, 0,
     0x1886, 0x20A7, 0x414D, 0x66DD, 0xF77F,
     0xA4D8, 0x6EF3, 0xFE4A, 0xFAEF,
     0x310B, 0x20A8, 0x28E9,
     7, 2, 0, 2, 1,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x10C8, 0x59F3, 0xBD1F, 0x9E1E,
     12, 8, 8, 8, 1, 2,
     1, 26},
    {"Magenta", 0xFA7B, 0xD4DF, 0x0822, 0, 0,
     0x2064, 0x2886, 0x590B, 0x5EDD, 0xFF9F,
     0xBCD8, 0x66F4, 0xFE4A, 0xF96A,
     0x48CA, 0x3088, 0x30A7,
     13, 1, 0, 3, 2,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x18C6, 0x9170, 0xFC9C, 0x9D9E,
     12, 10, 10, 12, 2, 1,
     2, 30},
    {"Pink", 0xFBF7, 0xDD1E, 0x1042, 0, 0,
     0x2883, 0x30C5, 0x6969, 0x6E9D, 0xFF9E,
     0xC516, 0x6EF3, 0xFE4A, 0xF96A,
     0x5929, 0x40C6, 0x4107,
     5, 1, 0, 1, 2,
     "FIELD LENS", 0, 0, 0, 110, 0,
     0x0000, 0x0000, 0x0000,
     0x10C5, 0x9A4E, 0xFD7A, 0xA5BD,
     12, 10, 10, 12, 2, 1,
     3, 28},
    {"Dolphin", 0x46DF, 0x5F18, 0x0083, 0, 2,
     0x0906, 0x1168, 0x1AAE, 0x7F1F, 0xEFDF,
     0x8D98, 0x6F54, 0xFE4A, 0xFAED,
     0x122B, 0x0988, 0x11C9,
     1, 1, 3, 0, 3,
     "DOLPHIN", 2, 1, 1, 140, 1,
     0x1C77, 0xE7DF, 0xFAED,
     0x016A, 0x2414, 0x8F3F, 0x671B,
     14, 10, 10, 14, 2, 1,
     2, 34},
    {"Shark", 0xEF9E, 0x7E5D, 0x0062, 0, 3,
     0x08C4, 0x1126, 0x222B, 0x9F3E, 0xF7DF,
     0x8D57, 0x5694, 0xFD87, 0xF9C9,
     0x220A, 0x1987, 0x19A8,
     2, 2, 4, 1, 1,
     "SHARK", 3, 2, 2, 130, 0,
     0x2B71, 0xEFBF, 0xF9C9,
     0x00E6, 0x6C11, 0xEF9E, 0x86BD,
     14, 10, 8, 6, 1, 2,
     3, 36},
};

static const uint8_t kThemeCount = sizeof(THEMES) / sizeof(THEMES[0]);
static uint8_t gCurrent = 0;
static uint8_t gLayout = 0;
static uint8_t gDeco = 0;

static const char *kNvsNs = "cydlook";
static const char *kNvsKey = "theme";

// Mix two RGB565 colours without unpacking to floats.
uint16_t themeMix(uint16_t a, uint16_t b, uint8_t t) {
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

// Layered surface / soft-edge metadata. 0 in the table falls back safely.
uint16_t themeCard(int i) {
  const ThemeDef &t = themeAt(i);
  return t.card ? t.card : t.panel2;
}
uint16_t themeFrame(int i) {
  const ThemeDef &t = themeAt(i);
  return t.frame ? t.frame : t.border;
}
uint16_t themeGlow(int i) {
  const ThemeDef &t = themeAt(i);
  return t.glow ? t.glow : t.pri;
}
uint16_t themeAccent2(int i) {
  const ThemeDef &t = themeAt(i);
  return t.accent2 ? t.accent2 : t.sec;
}
uint8_t themePadX(int i) {
  uint8_t v = themeAt(i).padX;
  return v ? v : 10;
}
uint8_t themePadY(int i) {
  uint8_t v = themeAt(i).padY;
  return v ? v : 8;
}
uint8_t themeGap(int i) {
  uint8_t v = themeAt(i).gap;
  return v ? v : 8;
}
uint8_t themeRadius(int i) {
  uint8_t v = themeAt(i).radius;
  return v ? v : 6;
}
uint8_t themeEdge(int i) { return themeAt(i).edge; }
uint8_t themeFrameW(int i) {
  uint8_t v = themeAt(i).frameW;
  return v ? v : 1;
}
uint8_t themeDensity(int i) { return themeAt(i).density; }
uint8_t themeInk(int i) {
  uint8_t v = themeAt(i).ink;
  return v ? v : 26;
}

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

// ---------------------------------------------------------------------------
// Backdrop painter. Integer-only, deterministic, content-band clipped, one
// SPI transaction per screen; ink stays a low mix of bg -> pri/sec so text
// contrast is never touched (panels are opaque and sit on top anyway).
// ---------------------------------------------------------------------------
namespace {

int clampI(int v, int lo, int hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// Triangle wave: cheap integer stand-in for sin, range [-amp, amp].
int waveAmp(int px, int period, int amp) {
  int p = px % period;
  if (p < 0) p += period;
  int half = period / 2;
  if (half < 1) half = 1;
  int v = (p < half) ? p : (period - p);
  return (v * (2 * amp)) / half - amp;
}

void paintMotif(TFT_eSPI &t, uint8_t pat, uint8_t dens, uint8_t inkRaw,
                int L, int T, int R, int B, uint16_t bg, uint16_t pri,
                uint16_t sec) {
  const uint8_t ink = inkRaw ? inkRaw : 26;
  const int W = R - L, H = B - T, d = dens;
  if (pat == THEME_PATTERN_NONE || d == 0 || W < 48 || H < 36) return;
  const uint16_t cLine = themeMix(bg, pri, ink);
  const uint16_t cSoft = themeMix(bg, pri, (uint8_t)(ink * 2 / 3));
  const uint16_t cScan = themeMix(bg, pri, (uint8_t)(ink / 3));
  const uint16_t cAcc = themeMix(bg, sec, (uint8_t)(ink * 3 / 4));

  if (pat == THEME_PATTERN_WAVES_BUBBLES) {
    const int rows = d >= 3 ? 5 : 4;
    const int period = W > 400 ? 96 : 64;
    for (int r = 0; r < rows; r++) {
      int baseY = T + 10 + (r + 1) * (H - 20) / (rows + 1);
      for (int xx = L; xx < R; xx += 8) {
        int yy = baseY + waveAmp(xx + r * 19, period, 3);
        int len = R - xx < 8 ? R - xx : 8;
        t.drawFastHLine(xx, yy, len, (r & 1) ? cSoft : cLine);
      }
    }
    int nb = d >= 3 ? 12 : (d == 2 ? 8 : 5);
    for (int i = 0; i < nb; i++) {
      int bx = L + 8 + ((i * 73 + 29) % (W - 16));
      int by = T + 8 + ((i * 57 + 13) % (H - 24));
      t.drawCircle(bx, by, 1 + (i % 3), cSoft);
      if (i & 1) t.drawPixel(bx - 1, by - 1, cAcc);
    }
    return;
  }

  if (pat == THEME_PATTERN_SONAR) {
    for (int yy = T + 2; yy < B; yy += (d >= 3 ? 4 : 5))
      t.drawFastHLine(L, yy, W, cScan);
    int rad = H / 2 - 8;
    if (rad > W / 4) rad = W / 4;
    if (rad > 64) rad = 64;
    if (rad < 10) return;
    int cx = R - rad - 10;
    if (cx - rad < L) cx = L + rad + 4;
    int cy = T + H / 2;
    int stepR = rad / 3 > 4 ? rad / 3 : 5;
    for (int r = stepR, k = 0; r <= rad; r += stepR, k++)
      t.drawCircle(cx, cy, r, (k & 1) ? cAcc : cLine);
    t.drawFastHLine(cx - 5, cy, 11, cAcc);
    t.drawFastVLine(cx, cy - 5, 11, cAcc);
    int zy = B - 10;
    for (int xx = L + 4; xx + 12 <= R - 4; xx += 14) {
      t.drawLine(xx, zy, xx + 6, zy + 6, cSoft);
      t.drawLine(xx + 6, zy + 6, xx + 12, zy, cSoft);
    }
    for (int i = 0; i < 3; i++) {
      int bx = L + 14 + ((i * 67 + 23) % (W / 2));
      int by = T + 12 + ((i * 41 + 9) % (H / 2));
      t.drawCircle(bx, by, 2 + i, cSoft);
    }
    return;
  }

  if (pat == THEME_PATTERN_SCANLINES) {
    int step = d >= 3 ? 3 : (d == 2 ? 4 : 6);
    int n = 0;
    for (int yy = T + 1; yy < B; yy += step, n++)
      t.drawFastHLine(L, yy, W, (n % 4 == 0) ? cLine : cSoft);
    return;
  }

  if (pat == THEME_PATTERN_WAVES) {
    int rows = d >= 3 ? 5 : (d == 2 ? 4 : 3);
    int period = W > 400 ? 88 : 56;
    for (int r = 0; r < rows; r++) {
      int baseY = T + 12 + (r + 1) * (H - 24) / (rows + 1);
      for (int xx = L; xx < R; xx += 8) {
        int yy = baseY + waveAmp(xx + r * 23, period, 4);
        int len = R - xx < 8 ? R - xx : 8;
        t.drawFastHLine(xx, yy, len, (r & 1) ? cLine : cSoft);
      }
    }
    for (int i = 0; i < 3; i++) {
      int bx = L + 20 + ((i * 89 + 37) % (W - 40));
      int by = T + 14 + ((i * 53 + 11) % (H - 28));
      t.drawCircle(bx, by, 2 + (i & 1), cAcc);
    }
    return;
  }

  if (pat == THEME_PATTERN_BUBBLES) {
    int count = d >= 3 ? 26 : (d == 2 ? 16 : 9);
    int cap = (W * H) / 220;
    if (count > cap) count = cap;
    for (int i = 0; i < count; i++) {
      int bx = L + 8 + ((i * 73 + 29) % (W - 16));
      int by = T + 8 + ((i * 57 + 13) % (H - 16));
      int br = 1 + ((i * 7 + 3) % (d >= 3 ? 4 : 3));
      t.drawCircle(bx, by, br, (i & 1) ? cLine : cSoft);
      if ((i % 3) == 0) t.drawPixel(bx - 1, by - 1, cAcc);
    }
    return;
  }

  if (pat == THEME_PATTERN_RADAR) {
    int cy = T + H / 2;
    int maxR = H / 2 - 8;
    if (maxR > W / 2 - 12) maxR = W / 2 - 12;
    if (maxR > 78) maxR = 78;
    if (maxR < 12) return;
    int cx = L + W / 2;
    int stepR = d >= 3 ? 13 : (d == 2 ? 18 : 26);
    for (int r = stepR; r <= maxR; r += stepR)
      t.drawCircle(cx, cy, r, (r + stepR > maxR) ? cAcc : cLine);
    t.drawFastHLine(cx - maxR, cy, maxR * 2 + 1, cSoft);
    t.drawFastVLine(cx, cy - maxR, maxR * 2 + 1, cSoft);
    for (int s = 6; s < maxR; s += 4) {
      int xx = cx + (s * 59) / 73;
      int yy = cy - (s * 41) / 73;
      t.drawPixel(xx, yy, cAcc);
    }
    t.drawCircle(cx, cy, 3, cAcc);
    return;
  }

  if (pat == THEME_PATTERN_HEX) {
    int Rr = d >= 3 ? 9 : (d == 2 ? 10 : 12);
    int A = Rr * 4 / 5;
    int dx = A * 2 + 2;
    int dy = Rr * 3 / 2 + 1;
    int row = 0;
    const bool wide = W > 400;
    for (int cy = T + Rr + 1; cy <= B - Rr - 1; cy += dy, row++) {
      int off = (row & 1) ? A + 1 : 0;
      int col = 0;
      for (int cx = L + A + 2 + off; cx <= R - A - 2; cx += dx, col++) {
        if (d <= 1 && (((row + 2 * col) % 3 != 0) || (wide && ((row + col) & 1))))
          continue;
        if (d == 2 && (((row + col) % 3 == 0) || ((row + col) & 1))) continue;
        uint16_t c = ((row + col) & 1) ? cLine : cSoft;
        t.drawLine(cx, cy - Rr, cx + A, cy - Rr / 2, c);
        t.drawLine(cx + A, cy - Rr / 2, cx + A, cy + Rr / 2, c);
        t.drawLine(cx + A, cy + Rr / 2, cx, cy + Rr, c);
        t.drawLine(cx, cy + Rr, cx - A, cy + Rr / 2, c);
        t.drawLine(cx - A, cy + Rr / 2, cx - A, cy - Rr / 2, c);
        t.drawLine(cx - A, cy - Rr / 2, cx, cy - Rr, c);
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_GRID) {
    int step = d >= 3 ? 24 : (d == 2 ? 32 : 44);
    int col = 0;
    for (int xx = L + step / 2; xx < R; xx += step, col++)
      t.drawFastVLine(xx, T, H, (col & 1) ? cSoft : cLine);
    int row = 0;
    for (int yy = T + step / 2; yy < B; yy += step, row++) {
      t.drawFastHLine(L, yy, W, (row & 1) ? cSoft : cLine);
      if (d >= 2 && yy - 2 >= T && yy + 2 < B) {
        for (int xx = L + step / 2; xx < R; xx += step) {
          if (xx - 2 < L || xx + 2 >= R) continue;
          t.drawFastHLine(xx - 2, yy, 5, cAcc);
          t.drawFastVLine(xx, yy - 2, 5, cAcc);
        }
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_STARS) {
    int count = d >= 3 ? 70 : (d == 2 ? 44 : 24);
    int cap = (W * H) / 220;
    if (cap < 8) cap = 8;
    if (count > cap) count = cap;
    uint32_t seed = 0x1F123BB5u;
    for (int i = 0; i < count; i++) {
      seed = seed * 1664525u + 1013904223u;
      int px = L + (int)((seed >> 16) % (uint32_t)W);
      seed = seed * 1664525u + 1013904223u;
      int py = T + (int)((seed >> 16) % (uint32_t)H);
      if (px < L + 3 || px > R - 4 || py < T + 3 || py > B - 4) continue;
      if (i % 9 == 0) {
        t.drawFastHLine(px - 2, py, 5, cAcc);
        t.drawFastVLine(px, py - 2, 5, cAcc);
      } else {
        t.drawPixel(px, py, (i % 7 == 0) ? cAcc : ((i & 1) ? cLine : cSoft));
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_FINS) {
    int sy = d >= 3 ? 24 : (d == 2 ? 30 : 38);
    int period = W > 400 ? 60 : 46;
    int row = 0;
    for (int by = T + 14; by + 2 < B; by += sy, row++) {
      int off = (row & 1) ? period / 2 : 0;
      for (int xx = L + 6 - off; xx + 26 <= R - 4; xx += period) {
        if (xx < L + 2) continue;
        t.drawLine(xx, by, xx + 8, by - 9, cLine);
        t.drawLine(xx + 8, by - 9, xx + 17, by, cSoft);
        t.drawFastHLine(xx + 17, by, 9, cSoft);
        t.drawPixel(xx + 8, by - 9, cAcc);
      }
    }
    return;
  }

  if (pat == THEME_PATTERN_RINGS) {
    int cx = L + W / 2, cy = T + H / 2;
    int maxR = H / 2 - 6;
    if (maxR > W / 2 - 6) maxR = W / 2 - 6;
    if (maxR > 78) maxR = 78;
    if (maxR < 10) return;
    int stepR = d >= 3 ? 12 : (d == 2 ? 18 : 26);
    for (int r = stepR, k = 0; r <= maxR; r += stepR, k++)
      t.drawCircle(cx, cy, r, (k & 1) ? cSoft : cLine);
    t.drawCircle(cx, cy, 3, cAcc);
    int q = maxR - 4;
    if (q > 8) {
      t.drawLine(cx - 4, cy - 4, cx - 12, cy - 12, cAcc);
      t.drawLine(cx + 4, cy - 4, cx + 12, cy - 12, cAcc);
      t.drawLine(cx - 4, cy + 4, cx - 12, cy + 12, cAcc);
      t.drawLine(cx + 4, cy + 4, cx + 12, cy + 12, cAcc);
    }
    return;
  }

  if (pat == THEME_PATTERN_CIRCUITS) {
    int n = d >= 3 ? 14 : (d == 2 ? 9 : 5);
    int cap = (W * H) / 2600;
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) {
      int px = L + 10 + ((i * 97 + 17) % (W - 40));
      int py = T + 10 + ((i * 53 + 7) % (H - 20));
      int run = 10 + ((i * 13) % 14) + (d >= 3 ? 6 : 0);
      int sy = py + ((i & 1) ? 5 : -5);
      int endX = px + run * 2 + 8;
      if (endX > R - 6) endX = R - 6;
      if (px + run > endX - 6) run = (endX - 6 - px) > 4 ? (endX - 6 - px) : 4;
      t.drawFastHLine(px, py, run, cLine);
      t.drawLine(px + run - 1, py, px + run + 4, sy, cSoft);
      t.drawFastHLine(px + run + 4, sy, endX - (px + run + 4), cSoft);
      t.drawPixel(endX, sy, cAcc);
      t.drawPixel(endX - 1, sy, cAcc);
      t.drawPixel(endX, sy - 1, cAcc);
      t.drawPixel(endX - 1, sy - 1, cAcc);
      if (d >= 2 && run > 8) t.drawFastVLine(px + run / 2, py - 3, 4, cAcc);
    }
    return;
  }

  if (pat == THEME_PATTERN_CHEVRON) {
    int rowH = d >= 3 ? 20 : (d == 2 ? 26 : 34);
    int period = W > 400 ? 36 : 26;
    int half = period / 2;
    int row = 0;
    for (int by = T + 8; by + 7 < B; by += rowH, row++) {
      int off = (row & 1) ? half : 0;
      for (int xx = L + 2 - off; xx + period <= R - 2; xx += period) {
        if (xx < L + 2) continue;
        t.drawLine(xx, by, xx + half, by + 6, cLine);
        t.drawLine(xx + half, by + 6, xx + period, by, cSoft);
      }
    }
    return;
  }
}

void paintBackdropRect(TFT_eSPI &t, int x, int y, int w, int h, int idx,
                       bool contentBand) {
  const ThemeDef &th = themeAt(idx);
  if (th.pattern == THEME_PATTERN_NONE || th.density == 0 || w < 16 || h < 16)
    return;
  int top = y, bot = y + h;
  if (contentBand) {
    int cTop = y + HEADER_H + 28;
    int cBot = y + h - FOOTER_H;
    if (cBot - cTop >= 24) {
      top = cTop;
      bot = cBot;
    }
  }
  int L = clampI(x, 0, t.width());
  int R = clampI(x + w, 0, t.width());
  if (top < 0) top = 0;
  if (bot > t.height()) bot = t.height();
  if (L >= R || top >= bot) return;

  const uint8_t datum = t.textdatum;
  const uint8_t font = t.textfont;
  const uint8_t size = t.textsize;
  const uint16_t fg = (uint16_t)t.textcolor;
  const uint16_t bgc = (uint16_t)t.textbgcolor;
  t.startWrite();
  paintMotif(t, th.pattern, th.density, th.ink, L, top, R, bot, th.bg,
             th.pri, th.sec);
  t.endWrite();
  t.setTextDatum(datum);
  t.setTextFont(font);
  t.setTextSize(size);
  t.setTextColor(fg, bgc);
}

}  // namespace

void themePaintBackdrop(TFT_eSPI &t, int x, int y, int w, int h, int idx) {
  paintBackdropRect(t, x, y, w, h, idx, true);
}

void themePaintSample(TFT_eSPI &t, int x, int y, int w, int h, int idx) {
  paintBackdropRect(t, x, y, w, h, idx, false);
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
  C_SEA = t.sea ? t.sea : themeMix(t.sec, t.panel, 96);
  C_FOAM = t.foam ? t.foam : t.text;
  C_MARK = t.mark ? t.mark : t.bad;
  gCurrent = i;
  gLayout = t.layout;
  gDeco = t.deco;
  Serial.printf("[THEME] %u %s bg=%04X pri=%04X sec=%04X txt=%04X muted=%04X accent=%04X mascot=%u pat=%u shape=%u\n",
                (unsigned)i, t.name, C_BG, C_GREEN, C_AMBER, C_TEXT, C_MUTED,
                C_ACCENT, (unsigned)t.mascot, (unsigned)t.pattern,
                (unsigned)t.shape);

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
