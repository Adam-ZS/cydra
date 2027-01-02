#pragma once

// Six animated ASCII screensaver scenes. All art and buffers are static;
// no heap allocations. Scene 0 is the former ocean, 1 party parrot,
// 2 matrix rain, 3 starfield, 4 spinning donut, 5 walking turtle.
// The header is shared unchanged by cyd-lite and cydra.

#include <stdint.h>
#include <string.h>
#include <math.h>
#include <TFT_eSPI.h>

namespace ss_scenes {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((uint16_t)(r & 0xF8) << 8) |
                    ((uint16_t)(g & 0xFC) << 3) | (b >> 3));
}

constexpr uint16_t kBlack = 0x0000;
constexpr uint16_t kWhite = 0xFFFF;
constexpr uint16_t kRed = 0xF800;
constexpr uint16_t kOrange = 0xFD20;
constexpr uint16_t kYellow = 0xFFE0;
constexpr uint16_t kGreen = 0x07E0;
constexpr uint16_t kDarkGreen = 0x03E0;
constexpr uint16_t kCyan = 0x07FF;
constexpr uint16_t kSky = rgb565(120, 200, 255);
constexpr uint16_t kSlate = rgb565(120, 140, 160);
constexpr uint16_t kDimBlue = rgb565(40, 70, 150);
constexpr uint16_t kSand = rgb565(210, 180, 120);
constexpr uint16_t kCloud = rgb565(165, 195, 215);

constexpr float kPi = 3.14159265f;

static uint32_t gSeed = 1;

static uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x;
}

static void setTextSmall(TFT_eSPI &t) {
  t.setTextFont(1);
  t.setTextSize(1);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
}

// ---------------------------------------------------------------------------
// Scene 0: Ocean (waves, leaping ASCII dolphin, bubbles, popups)
// ---------------------------------------------------------------------------

const uint32_t kOceanDolphinCycle = 9000UL;
const uint32_t kOceanPopupPeriod = 6500UL;
const uint32_t kOceanPopupHold = 2600UL;
const int kOceanDolphinCols = 14;
const int kOceanDolphinRows = 4;
const int kOceanBubbles = 4;

const char *const kOceanDolphinArt[kOceanDolphinRows] = {
    "      __",
    R"(   __/  \__)",
    R"(<_/ o     \__>)",
    R"(  \__   __/)",
};

const char *const kOceanPopups[] = {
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

struct OceanBox {
  int x, y, w, h;
};

void oceanClearBox(TFT_eSPI &t, const OceanBox &b, int W, int H) {
  int x0 = b.x < 0 ? 0 : b.x;
  int y0 = b.y < 0 ? 0 : b.y;
  int x1 = b.x + b.w;
  int y1 = b.y + b.h;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x1 > x0 && y1 > y0)
    t.fillRect(x0, y0, x1 - x0, y1 - y0, kBlack);
}

void oceanClearCell(TFT_eSPI &t, int x, int y, int W, int H) {
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + 6;
  int y1 = y + 8;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x1 > x0 && y1 > y0)
    t.fillRect(x0, y0, x1 - x0, y1 - y0, kBlack);
}

void oceanDrawWaves(TFT_eSPI &t, int W, int waveY, uint32_t now) {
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
  t.setTextColor(TFT_DARKCYAN, kBlack);
  t.drawString(row, -(shiftA % 12), waveY);

  int lenB = (int)strlen(kPatB);
  int shiftB = (int)((now / 27UL) % (uint32_t)(lenB * 12));
  int baseB = shiftB / 12;
  for (int i = 0; i < cols; i++) row[i] = kPatB[(baseB + i) % lenB];
  row[cols] = 0;
  t.setTextColor(TFT_CYAN, kBlack);
  t.drawString(row, -(shiftB % 12), waveY + 16);
}

void oceanDolphinPos(uint32_t now, int W, int waveY, int zoneTop, int scale,
                     int &x, int &y) {
  int sw = kOceanDolphinCols * 6 * scale;
  int sh = kOceanDolphinRows * 8 * scale;
  uint32_t cyc = now % kOceanDolphinCycle;
  float p = (float)cyc / (float)kOceanDolphinCycle;
  x = -sw + (int)(p * (float)(W + sw));
  int baseTop = waveY - sh + 12;
  int topLimit = zoneTop + 2;
  if (baseTop < topLimit + 8) baseTop = topLimit + 8;
  int peak = baseTop - topLimit;
  if (peak < 0) peak = 0;
  float q = (p - 0.2f) / 0.6f;
  int lift = 0;
  if (q > 0.0f && q < 1.0f) lift = (int)((float)peak * sinf(q * kPi));
  y = baseTop - lift;
}

OceanBox oceanDolphinBox(uint32_t now, int W, int waveY, int zoneTop,
                         int scale) {
  int x, y;
  oceanDolphinPos(now, W, waveY, zoneTop, scale, x, y);
  int sh = kOceanDolphinRows * 8 * scale;
  OceanBox b;
  b.x = x - 15 * scale - 8;
  b.y = y - 4;
  b.w = kOceanDolphinCols * 6 * scale + 15 * scale + 14;
  b.h = sh + 4 * scale + 16;
  return b;
}

void oceanDrawDolphin(TFT_eSPI &t, uint32_t now, int W, int waveY,
                      int zoneTop, int scale) {
  int x, y;
  oceanDolphinPos(now, W, waveY, zoneTop, scale, x, y);
  int sh = kOceanDolphinRows * 8 * scale;
  t.setTextFont(1);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  t.setTextSize(1);
  t.setTextColor(kCyan, kBlack);
  char bub[2] = {'o', 0};
  int bobA = (int)(3.0f * sinf((float)(now % 1257UL) * 0.005f));
  int bobB = (int)(3.0f * sinf((float)((now + 400UL) % 1257UL) * 0.005f));
  int bobC = (int)(3.0f * sinf((float)((now + 800UL) % 1257UL) * 0.005f));
  t.drawString(bub, x - 8 * scale, y + sh - 8 * scale + bobA);
  bub[0] = '.';
  t.drawString(bub, x - 15 * scale, y + sh + 2 * scale + bobB);
  bub[0] = 'o';
  t.drawString(bub, x - 4 * scale, y + sh + 4 * scale + bobC);

  t.setTextSize((uint8_t)scale);
  t.setTextColor(kWhite, kBlack);
  int ch = 8 * scale;
  for (int i = 0; i < kOceanDolphinRows; i++)
    t.drawString(kOceanDolphinArt[i], x, y + i * ch);
}

void oceanBubblePos(uint32_t now, int i, int W, int waveY, int &x, int &y) {
  uint32_t period = 5200UL + (uint32_t)i * 900UL;
  uint32_t cyc = (now + (uint32_t)i * 1700UL) % period;
  float p = (float)cyc / (float)period;
  int rise = 58 + i * 6;
  float sway = sinf(p * 6.2831853f + (float)i * 1.7f);
  x = (W * (i + 1)) / (kOceanBubbles + 1) + (int)(6.0f * sway);
  y = waveY - 2 - (int)(p * (float)rise);
}

void oceanDrawBubbles(TFT_eSPI &t, uint32_t now, int W, int waveY) {
  t.setTextFont(1);
  t.setTextSize(1);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  t.setTextColor(kCyan, kBlack);
  for (int i = 0; i < kOceanBubbles; i++) {
    int x, y;
    oceanBubblePos(now, i, W, waveY, x, y);
    uint32_t period = 5200UL + (uint32_t)i * 900UL;
    uint32_t cyc = (now + (uint32_t)i * 1700UL) % period;
    char buf[2];
    buf[0] = (cyc * 10UL < period * 5UL) ? '.' : 'o';
    buf[1] = 0;
    t.drawString(buf, x, y);
  }
}

void oceanPopupSize(const char *s, int &lines, int &cols) {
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

OceanBox oceanPopupBox(int id, int W, int H) {
  int lines = 1, cols = 0;
  oceanPopupSize(kOceanPopups[id], lines, cols);
  int px = (W - cols * 12) / 2;
  int py = (H >= 300) ? 16 : 8;
  OceanBox b;
  b.x = px - 4;
  b.y = py - 4;
  b.w = cols * 12 + 8;
  b.h = lines * 16 + 8;
  return b;
}

int oceanPopupAt(uint32_t now) {
  uint32_t phase = now % kOceanPopupPeriod;
  if (phase >= kOceanPopupHold) return -1;
  uint32_t slot = now / kOceanPopupPeriod;
  uint32_t h = slot * 2654435761u + 0x9E3779B9u;
  h ^= h >> 16;
  return (int)(h % (uint32_t)(sizeof(kOceanPopups) / sizeof(kOceanPopups[0])));
}

void oceanDrawPopup(TFT_eSPI &t, int id, int W, int H) {
  t.setTextFont(1);
  t.setTextSize(2);
  t.setTextColor(kWhite, kBlack);
  t.setTextDatum(TL_DATUM);
  t.setTextPadding(0);
  int py = (H >= 300) ? 16 : 8;
  const char *s = kOceanPopups[id];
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

void oceanDrawFrame(TFT_eSPI &t, uint32_t prevT, uint32_t now, bool first,
                    int W, int H) {
  int waveY = H - 36;
  int zoneTop = H / 3;
  int scale = (W >= 420) ? 3 : 2;

  int prevPop = oceanPopupAt(prevT);
  int curPop = oceanPopupAt(now);
  if (!first) {
    if (prevPop >= 0 && prevPop != curPop)
      oceanClearBox(t, oceanPopupBox(prevPop, W, H), W, H);
    oceanClearBox(t, oceanDolphinBox(prevT, W, waveY, zoneTop, scale), W, H);
    for (int i = 0; i < kOceanBubbles; i++) {
      int x, y;
      oceanBubblePos(prevT, i, W, waveY, x, y);
      oceanClearCell(t, x, y, W, H);
    }
  }

  oceanDrawWaves(t, W, waveY, now);
  oceanDrawDolphin(t, now, W, waveY, zoneTop, scale);
  oceanDrawBubbles(t, now, W, waveY);
  if (curPop >= 0 && (first || curPop != prevPop))
    oceanDrawPopup(t, curPop, W, H);
}

// ---------------------------------------------------------------------------
// Scene 1: Party parrot (flapping wings, bob, floating notes)
// ---------------------------------------------------------------------------

const int kParrotW = 32;
const int kParrotH = 22;

const char *const kParrotUp[kParrotH] = {
    "..................RR............",
    ".................RRRRR..........",
    "....................RRR.........",
    "...................GGG..........",
    ".........GGGg....GGGGGGG........",
    "........GGGGGg...GGWKGGG........",
    "........GGGGGgGGGGGWGGGGGYY.....",
    "........GGGGGgGGGGGGGGGGYYYY....",
    "........gGGGgggGGGGGGGGGOYY.....",
    ".........gggggGGGGGGGGGG.OO.....",
    ".........gggggGGGGGGGGGG........",
    ".........gggggGGGGGGGG..........",
    "..........gggGGGYYYGG...........",
    "..........GGGGGYYYYYG...........",
    "..........GGGGYYYYYYY...........",
    "...........GGGYYYYYYY...........",
    "...........GGGYYYYYYY...........",
    ".........RRCGGGYYYYY............",
    ".......RRCCRR.OOOYY.............",
    ".....RRCCRR..OOOO...............",
    "....RCCRR....O.OO...............",
    "....CRR.........................",
};

const char *const kParrotMid[kParrotH] = {
    "..................RR............",
    ".................RRRRR..........",
    "....................RRR.........",
    "...................GGG..........",
    ".................GGGGGGG........",
    ".................GGWKGGG........",
    "..............GGGGGWGGGGGYY.....",
    "...........GggGGGGGGGGGGYYYY....",
    "..........GGGggGGGGGGGGGOYY.....",
    ".........GGGGGgGGGGGGGGG.OO.....",
    ".........GGGGGggGGGGGGGG........",
    ".........GGGGGggGGGGGG..........",
    ".........gGGGgggYYYGG...........",
    "..........gGgggYYYYYG...........",
    "..........gggggYYYYYY...........",
    "...........gggYYYYYYY...........",
    "...........GGGYYYYYYY...........",
    ".........RRCGGGYYYYY............",
    ".......RRCCRR.OOOYY.............",
    ".....RRCCRR..OOOO...............",
    "....RCCRR....O.OO...............",
    "....CRR.........................",
};

const char *const kParrotDown[kParrotH] = {
    "..................RR............",
    ".................RRRRR..........",
    "....................RRR.........",
    "...................GGG..........",
    ".................GGGGGGG........",
    ".................GGWKGGG........",
    "..............GGGGGWGGGGGYY.....",
    "............GGGGGGGGGGGGYYYY....",
    "...........GGGGGGGGGGGGGOYY.....",
    "...........GGGGGGGGGGGGG.OO.....",
    "..........GGGgGGGGGGGGGG........",
    "..........GgggggGGGGGG..........",
    "..........GgggggYYYGG...........",
    "..........gGGGgggYYYG...........",
    "..........GGGGGggYYYY...........",
    "..........GGGGGggYYYY...........",
    "..........GGGGGgYYYYY...........",
    ".........RRGGGggYYYY............",
    ".......RRCCRRgOOOYY.............",
    ".....RRCCRR..OOOO...............",
    "....RCCRR....O.OO...............",
    "....CRR.........................",
};

uint16_t spriteColor(char c) {
  switch (c) {
    case 'G': return kGreen;
    case 'g': return kDarkGreen;
    case 'Y': return kYellow;
    case 'O': return kOrange;
    case 'R': return kRed;
    case 'C': return kCyan;
    case 'W': return kWhite;
    default: return kBlack;
  }
}

bool spriteVisible(char c) {
  return c == 'G' || c == 'g' || c == 'Y' || c == 'O' || c == 'R' ||
         c == 'C' || c == 'W';
}

// Draws one ASCII sprite row by row; each same-colour run is one drawString.
// '.' and 'K' are left transparent so the eye pupil stays black.
void drawSprite(TFT_eSPI &t, const char *const *rows, int nrows, int x, int y) {
  setTextSmall(t);
  for (int r = 0; r < nrows; r++) {
    const char *row = rows[r];
    int len = (int)strlen(row);
    int c = 0;
    while (c < len) {
      char ch = row[c];
      if (!spriteVisible(ch)) {
        c++;
        continue;
      }
      int start = c;
      while (c < len && row[c] == ch) c++;
      int n = c - start;
      if (n > 39) n = 39;
      char buf[40];
      for (int k = 0; k < n; k++) buf[k] = ch;
      buf[n] = 0;
      t.setTextColor(spriteColor(ch), kBlack);
      t.drawString(buf, x + start * 6, y + r * 8);
    }
  }
}

void parrotPos(uint32_t ms, int W, int H, int &x, int &y) {
  x = (W - kParrotW * 6) / 2 + (int)(16.0f * sinf((float)ms * 0.0017f));
  y = (H - kParrotH * 8) / 2 + (int)(5.0f * sinf((float)ms * 0.0042f));
}

void parrotBox(uint32_t ms, int W, int H, int &bx, int &by, int &bw,
               int &bh) {
  int x, y;
  parrotPos(ms, W, H, x, y);
  bx = x - 12;
  by = y - 8;
  bw = kParrotW * 6 + 24;
  bh = kParrotH * 8 + 16;
}

void parrotDrawFrame(TFT_eSPI &t, uint32_t prevMs, uint32_t nowMs, bool first,
                     int W, int H) {
  if (!first) {
    int bx, by, bw, bh;
    parrotBox(prevMs, W, H, bx, by, bw, bh);
    t.fillRect(bx, by, bw, bh, kBlack);
  }
  int x, y;
  parrotPos(nowMs, W, H, x, y);
  setTextSmall(t);

  // Floating notes stay in the cleared margins around the sprite.
  const char noteCh[2] = {'*', 'o'};
  const uint16_t noteCol[2] = {kYellow, kCyan};
  for (int i = 0; i < 2; i++) {
    int nx = (i == 0) ? x - 10 : x + kParrotW * 6 + 4;
    int span = kParrotH * 8 + 8;
    int ny = y - 4 + (int)(((nowMs / 18UL) + (uint32_t)i * 60UL) %
                           (uint32_t)span);
    char s[2] = {noteCh[i], 0};
    t.setTextColor(noteCol[i], kBlack);
    t.drawString(s, nx, ny);
  }

  static const uint8_t kSeq[4] = {0, 1, 2, 1};
  int f = (int)((nowMs / 120UL) % 4UL);
  const char *const *rows =
      (kSeq[f] == 0) ? kParrotUp : (kSeq[f] == 1) ? kParrotMid : kParrotDown;
  drawSprite(t, rows, kParrotH, x, y);
}

// ---------------------------------------------------------------------------
// Scene 2: Matrix digital rain (incremental cell updates)
// ---------------------------------------------------------------------------

struct MatrixCol {
  int len;
  int total;
  uint32_t period;
  uint32_t offset;
};

struct MatrixRange {
  int top;
  int bot;
  uint32_t cycle;
};

MatrixCol matrixCol(int i, int rows) {
  uint32_t h = hash32(gSeed ^ ((uint32_t)i * 0x9E3779B1u) ^ 0x4D415452u);
  MatrixCol c;
  c.len = 6 + (int)(h % 10u);
  c.total = rows + 2 * c.len + 3 + (int)((h >> 24) % 4u);
  c.period = 2600u + ((h >> 8) % 3600u);
  c.offset = (h >> 16) % c.period;
  return c;
}

MatrixRange matrixRange(const MatrixCol &c, int rows, uint32_t ms) {
  uint32_t t = ms + c.offset;
  MatrixRange r;
  r.cycle = t / c.period;
  uint32_t pos = (uint32_t)(((uint64_t)(t % c.period) *
                             (uint64_t)(uint32_t)c.total) /
                            (uint64_t)c.period);
  int bot = (int)pos - c.len;
  int top = bot - c.len + 1;
  if (top < 0) top = 0;
  if (bot >= rows) bot = rows - 1;
  r.top = top;
  r.bot = bot;
  return r;
}

const char kMatrixGlyphs[] = "01<>[]{}|/\\=+*#%&$@";

void matrixDrawCell(TFT_eSPI &t, int col, int row, uint32_t cycle) {
  uint32_t h = hash32(((uint32_t)col * 0x9E3779B1u) ^
                      ((uint32_t)row * 0x85EBCA77u) ^
                      (cycle * 0xC2B2AE3Du) ^ gSeed);
  uint32_t shade = (h >> 8) & 255u;
  uint16_t fg;
  if (shade < 16)
    fg = kWhite;
  else if (shade < 88)
    fg = kGreen;
  else if (shade < 172)
    fg = rgb565(0, 180, 60);
  else
    fg = rgb565(0, 100, 35);
  char ch = kMatrixGlyphs[h % (sizeof(kMatrixGlyphs) - 1)];
  char s[2] = {ch, 0};
  t.setTextColor(fg, kBlack);
  t.drawString(s, col * 6, row * 8);
}

void matrixDrawFrame(TFT_eSPI &t, uint32_t prevMs, uint32_t nowMs, bool first,
                     int W, int H) {
  int cols = W / 6;
  int rows = H / 8;
  setTextSmall(t);
  for (int i = 0; i < cols; i++) {
    MatrixCol c = matrixCol(i, rows);
    MatrixRange pr = matrixRange(c, rows, prevMs);
    MatrixRange cr = matrixRange(c, rows, nowMs);
    bool wrap = (pr.cycle != cr.cycle);
    if (!first) {
      if (pr.top <= pr.bot) {
        for (int r = pr.top; r <= pr.bot; r++) {
          if (wrap || r < cr.top || r > cr.bot)
            t.fillRect(i * 6, r * 8, 6, 8, kBlack);
        }
      }
    }
    if (cr.top <= cr.bot) {
      for (int r = cr.top; r <= cr.bot; r++) {
        if (first || wrap || r < pr.top || r > pr.bot)
          matrixDrawCell(t, i, r, cr.cycle);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Scene 3: Warp starfield
// ---------------------------------------------------------------------------

const int kStars = 48;

struct StarPos {
  bool visible;
  int x, y;
  char ch;
  uint16_t color;
};

void starAt(int i, uint32_t ms, int W, int H, StarPos &p) {
  uint32_t h1 = hash32(gSeed + (uint32_t)i * 0x9E3779B1u + 1u);
  uint32_t h2 = hash32(h1 ^ 0x85EBCA77u);
  uint32_t h3 = hash32(h2 ^ 0xC2B2AE3Du);
  uint32_t h4 = hash32(h3 ^ 0x27D4EB2Fu);
  float sx = ((float)(h1 & 0xFFFFu) / 32767.5f) - 1.0f;
  float sy = ((float)(h2 & 0xFFFFu) / 32767.5f) - 1.0f;
  float speed = 0.07f + ((float)(h3 & 0xFFFFu) / 65535.0f) * 0.17f;
  float phase = (float)(h4 & 0xFFFFu) / 65535.0f;
  float t = phase + (float)ms * 0.001f * speed;
  float frac = t - floorf(t);
  float z = 1.0f - frac * 0.90f;
  int x = W / 2 + (int)((float)W * 0.45f * sx / z) - 3;
  int y = H / 2 + (int)((float)H * 0.45f * sy / z) - 4;
  p.visible = (x >= 0 && x <= W - 6 && y >= 0 && y <= H - 8);
  p.x = x;
  p.y = y;
  if (z < 0.25f) {
    p.ch = '@';
    p.color = kWhite;
  } else if (z < 0.4f) {
    p.ch = '*';
    p.color = kCyan;
  } else if (z < 0.6f) {
    p.ch = 'o';
    p.color = kSky;
  } else if (z < 0.8f) {
    p.ch = '+';
    p.color = kSlate;
  } else {
    p.ch = '.';
    p.color = kDimBlue;
  }
}

void starDrawFrame(TFT_eSPI &t, uint32_t prevMs, uint32_t nowMs, bool first,
                   int W, int H) {
  setTextSmall(t);
  StarPos p;
  if (!first) {
    for (int i = 0; i < kStars; i++) {
      starAt(i, prevMs, W, H, p);
      if (p.visible) t.fillRect(p.x, p.y, 6, 8, kBlack);
    }
  }
  for (int i = 0; i < kStars; i++) {
    starAt(i, nowMs, W, H, p);
    if (!p.visible) continue;
    char s[2] = {p.ch, 0};
    t.setTextColor(p.color, kBlack);
    t.drawString(s, p.x, p.y);
  }
}

// ---------------------------------------------------------------------------
// Scene 4: Spinning ASCII donut (z-buffered torus on a coarse 12x8 px grid)
// ---------------------------------------------------------------------------

const int kDonutNU = 24;
const int kDonutNV = 64;
const int kDonutMaxCols = 24;
const int kDonutMaxRows = 32;
const int kDonutMaxCells = kDonutMaxCols * kDonutMaxRows;

// Each cell is packed: 0 = empty, else (5-bit depth << 3) | 3-bit shade.
uint8_t gDonutCell[kDonutMaxCells];
uint8_t gDonutPrev[(kDonutMaxCells + 7) / 8];

const char kDonutChars[] = ".,-~=*#@";
const uint16_t kDonutPalette[8] = {
    rgb565(15, 25, 80),    rgb565(40, 55, 150),   rgb565(90, 55, 200),
    rgb565(160, 45, 210),  rgb565(225, 55, 150),  rgb565(255, 110, 60),
    rgb565(255, 200, 50),  rgb565(255, 255, 255),
};

void donutBegin() { memset(gDonutPrev, 0, sizeof(gDonutPrev)); }

void donutDrawFrame(TFT_eSPI &t, uint32_t nowMs, bool first, int W, int H) {
  int cols = W / 12;
  if (cols > kDonutMaxCols) cols = kDonutMaxCols;
  int rows = H / 8;
  if (rows > kDonutMaxRows) rows = kDonutMaxRows;
  int n = cols * rows;
  if (n <= 0) return;
  int x0 = (W - cols * 12) / 2;
  int y0 = (H - rows * 8) / 2;
  memset(gDonutCell, 0, (size_t)n);

  if (first) memset(gDonutPrev, 0, sizeof(gDonutPrev));

  float ax = (float)nowMs * 0.0011f;
  float bx = 0.35f + (float)nowMs * 0.00073f;
  float ca = cosf(ax), sa = sinf(ax);
  float cb = cosf(bx), sb = sinf(bx);
  float du = (2.0f * kPi) / (float)kDonutNU;
  float dv = (2.0f * kPi) / (float)kDonutNV;
  float cdu = cosf(du), sdu = sinf(du);
  float cdv = cosf(dv), sdv = sinf(dv);
  float minDim = (float)(W < H ? W : H);
  float rpx = minDim * 0.28f;
  const float R = 1.0f;
  const float r = 0.42f;

  float cu = 1.0f, su = 0.0f;
  for (int iu = 0; iu < kDonutNU; iu++) {
    float ring = R + r * cu;
    float zoff = r * su;
    float cv = 1.0f, sv = 0.0f;
    for (int iv = 0; iv < kDonutNV; iv++) {
      float x = ring * cv;
      float y = ring * sv;
      float z = zoff;
      float nx0 = cu * cv;
      float ny0 = cu * sv;
      float nz0 = su;

      float x1 = x * ca + z * sa;
      float z1 = -x * sa + z * ca;
      float y1 = y;
      float y2 = y1 * cb - z1 * sb;
      float z2 = y1 * sb + z1 * cb;

      float nnx1 = nx0 * ca + nz0 * sa;
      float nnz1 = -nx0 * sa + nz0 * ca;
      float nnx2 = nnx1;
      float nny2 = ny0 * cb - nnz1 * sb;
      float nnz2 = ny0 * sb + nnz1 * cb;

      int col = (int)((W * 0.5f + x1 * rpx - (float)x0) * (1.0f / 12.0f));
      int row = (int)((H * 0.5f - y2 * rpx - (float)y0) * (1.0f / 8.0f));
      if (col >= 0 && col < cols && row >= 0 && row < rows) {
        int idx = row * cols + col;
        uint8_t zcode = (uint8_t)((z2 + 1.5f) * (31.0f / 3.0f) + 0.5f);
        if (zcode < 1) zcode = 1;
        if (zcode > 31) zcode = 31;
        uint8_t old = gDonutCell[idx];
        if (old == 0 || zcode > (old >> 3)) {
          float d = nnx2 * 0.35f - nny2 * 0.45f + nnz2 * 0.82f;
          if (d < 0.0f) d = 0.0f;
          float lum = 0.10f + 0.90f * d;
          float sp = d * d;
          sp = sp * sp;
          sp = sp * sp;
          lum += 0.35f * sp;
          if (lum > 1.0f) lum = 1.0f;
          int li = (int)(lum * 7.99f);
          if (li < 0) li = 0;
          if (li > 7) li = 7;
          gDonutCell[idx] = (uint8_t)((zcode << 3) | (uint8_t)li);
        }
      }

      float ncv = cv * cdv - sv * sdv;
      sv = sv * cdv + cv * sdv;
      cv = ncv;
    }
    float ncu = cu * cdu - su * sdu;
    su = su * cdu + cu * sdu;
    cu = ncu;
  }

  uint8_t curOcc[(kDonutMaxCells + 7) / 8];
  memset(curOcc, 0, sizeof(curOcc));
  for (int i = 0; i < n; i++) {
    if (gDonutCell[i] != 0) curOcc[i >> 3] |= (uint8_t)(1u << (i & 7));
  }

  setTextSmall(t);
  for (int i = 0; i < n; i++) {
    bool cur = (curOcc[i >> 3] & (uint8_t)(1u << (i & 7))) != 0;
    bool prev = (gDonutPrev[i >> 3] & (uint8_t)(1u << (i & 7))) != 0;
    if (prev && !cur)
      t.fillRect(x0 + (i % cols) * 12, y0 + (i / cols) * 8, 6, 8, kBlack);
  }
  for (int i = 0; i < n; i++) {
    bool cur = (curOcc[i >> 3] & (uint8_t)(1u << (i & 7))) != 0;
    if (!cur) continue;
    int li = gDonutCell[i] & 7;
    char s[2] = {kDonutChars[li], 0};
    t.setTextColor(kDonutPalette[li], kBlack);
    t.drawString(s, x0 + (i % cols) * 12, y0 + (i / cols) * 8);
  }
  memcpy(gDonutPrev, curOcc, (size_t)((n + 7) / 8));
}

// ---------------------------------------------------------------------------
// Scene 5: Walking ASCII turtle
// ---------------------------------------------------------------------------

const int kTurtleCols = 32;
const int kTurtleRows = 16;

const char *const kTurtleF0[kTurtleRows] = {
    "................................",
    "................................",
    "................................",
    ".............ggggg..............",
    "..........ggggggggggg...........",
    ".........gggggGGGggggg..........",
    "........ggGGGGGGGGGGGgg.........",
    "........gGGGGGGGGGGGGGg.GGGGG...",
    ".......gggGGGgggggGGGgggGGWKG...",
    "....GG..ggggGGGggGGGgggGGGGGGG..",
    "....GGG.gggGGGGGGGGGGggGGGGGGY..",
    ".........gggGGGggGGGggGGGGGGG...",
    ".........GGGGgGGGGgGGGG.........",
    "........YY...ggggg....YY........",
    ".......OOYO..........OOYO.......",
    "................................",
};

const char *const kTurtleF1[kTurtleRows] = {
    "................................",
    "................................",
    "................................",
    ".............ggggg..............",
    "..........ggggggggggg...........",
    ".........gggggGGGggggg..........",
    "........ggGGGGGGGGGGGgg.........",
    "........gGGGGGGGGGGGGGg.GGGGG...",
    ".......gggGGGgggggGGGgggGGWKG...",
    "....GG..ggggGGGggGGGgggGGGGGGG..",
    "....GGG.gggGGGGGGGGGGggGGGGGGY..",
    ".........gggGGGggGGGggGGGGGGG...",
    ".........GGGGgGGGGgGGGG.........",
    "..........YY.ggggg...YY.........",
    ".........OOYO.......OOYO........",
    "................................",
};

const char *const kTurtleF2[kTurtleRows] = {
    "................................",
    "................................",
    "................................",
    ".............ggggg..............",
    "..........ggggggggggg...........",
    ".........gggggGGGggggg..........",
    "........ggGGGGGGGGGGGgg.........",
    "........gGGGGGGGGGGGGGg.GGGGG...",
    ".......gggGGGgggggGGGgggGGWKG...",
    "....GG..ggggGGGggGGGgggGGGGGGG..",
    "....GGG.gggGGGGGGGGGGggGGGGGGY..",
    ".........gggGGGggGGGggGGGGGGG...",
    ".........GGGGgGGGGgGGGG.........",
    "............Yggggg..YY..........",
    "...........OOYO....OOYO.........",
    "................................",
};

const char *const kCloudArt[] = {
    "    .--.       ",
    " .-(    ).     ",
    "(        )     ",
};

const char *const kSunArt[] = {
    "   \\ | /   ",
    " .-- * --. ",
    "   / | \\   ",
};

void turtlePos(uint32_t ms, int W, int H, int &x, int &y) {
  uint32_t travel = ms % 14000UL;
  int tw = kTurtleCols * 6;
  x = -tw + (int)(((uint64_t)travel * (uint64_t)(uint32_t)(W + tw)) / 14000ULL);
  int bob = (int)(2.0f * sinf((float)ms * 0.010f));
  y = H - kTurtleRows * 8 - 24 + bob;
}

void turtleBackdrop(TFT_eSPI &t, int W, int H) {
  setTextSmall(t);
  t.setTextColor(kCloud, kBlack);
  int cx = W / 10;
  int cy = H / 10;
  for (int i = 0; i < 3; i++)
    t.drawString(kCloudArt[i], cx, cy + i * 8);

  t.setTextColor(kYellow, kBlack);
  int sx = W - 11 * 6 - W / 16;
  int sy = H / 14;
  for (int i = 0; i < 3; i++)
    t.drawString(kSunArt[i], sx, sy + i * 8);

  char ground[81];
  int cols = W / 6;
  if (cols > 80) cols = 80;
  static const char kPat[] = "~._~.";
  int plen = (int)strlen(kPat);
  for (int i = 0; i < cols; i++) ground[i] = kPat[i % plen];
  ground[cols] = 0;
  t.setTextColor(kSand, kBlack);
  t.drawString(ground, 0, H - 10);
}

void turtleDrawFrame(TFT_eSPI &t, uint32_t prevMs, uint32_t nowMs, bool first,
                     int W, int H) {
  if (first) turtleBackdrop(t, W, H);
  int x, y;
  if (!first) {
    turtlePos(prevMs, W, H, x, y);
    t.fillRect(x - 4, y - 4, kTurtleCols * 6 + 8, kTurtleRows * 8 + 8,
               kBlack);
  }
  turtlePos(nowMs, W, H, x, y);
  int f = (int)((nowMs / 130UL) % 3UL);
  const char *const *rows =
      (f == 0) ? kTurtleF0 : (f == 1) ? kTurtleF1 : kTurtleF2;
  drawSprite(t, rows, kTurtleRows, x, y);
}

// ---------------------------------------------------------------------------
// Public scene API
// ---------------------------------------------------------------------------

void begin(uint8_t scene, TFT_eSPI &t, int W, int H, uint32_t seed) {
  (void)t;
  (void)W;
  (void)H;
  gSeed = seed ? seed : 1u;
  if (scene == 4) donutBegin();
}

void draw(TFT_eSPI &t, uint8_t scene, uint32_t prevMs, uint32_t nowMs,
          bool first, int W, int H) {
  switch (scene) {
    case 0:
      oceanDrawFrame(t, prevMs, nowMs, first, W, H);
      break;
    case 1:
      parrotDrawFrame(t, prevMs, nowMs, first, W, H);
      break;
    case 2:
      matrixDrawFrame(t, prevMs, nowMs, first, W, H);
      break;
    case 3:
      starDrawFrame(t, prevMs, nowMs, first, W, H);
      break;
    case 4:
      donutDrawFrame(t, nowMs, first, W, H);
      break;
    case 5:
      turtleDrawFrame(t, prevMs, nowMs, first, W, H);
      break;
    default:
      break;
  }
}

}  // namespace ss_scenes
