#pragma once
#include <stdint.h>

class TFT_eSPI;

// Extra explicit palette colours. Declared here (instead of config.h) so the
// theme engine owns them; config.h keeps the original 11 C_* globals.
extern uint16_t C_WARN;     // warnings / caution highlights
extern uint16_t C_SEL;      // selected row fill
extern uint16_t C_PRESSED;  // pressed button fill
extern uint16_t C_TRACK;    // progress / slider track
extern uint16_t C_SEA;      // mascot body / back-panel colour
extern uint16_t C_FOAM;     // belly, teeth, bubbles, splash
extern uint16_t C_MARK;     // skin danger accent (bite/hazard/notch)

// Mascot / skin ids returned by themeMascot().
enum {
  THEME_MASCOT_NONE = 0,
  THEME_MASCOT_PENGUIN = 1,
  THEME_MASCOT_GLOBE = 2,
  THEME_MASCOT_DOLPHIN = 3,
  THEME_MASCOT_SHARK = 4,
  THEME_MASCOT_APERTURE = 5
};

// Background pattern ids returned by themePattern().
enum {
  THEME_PATTERN_NONE = 0,
  THEME_PATTERN_WAVES_BUBBLES = 1,  // Dolphin
  THEME_PATTERN_SONAR = 2,          // sonar + teeth + scanlines (Shark)
  THEME_PATTERN_SCANLINES = 3,
  THEME_PATTERN_WAVES = 4,
  THEME_PATTERN_BUBBLES = 5,
  THEME_PATTERN_RADAR = 6,
  THEME_PATTERN_HEX = 7,
  THEME_PATTERN_GRID = 8,
  THEME_PATTERN_STARS = 9,
  THEME_PATTERN_FINS = 10,      // Flipper: fin strokes + wake ticks
  THEME_PATTERN_RINGS = 11,     // White: soft concentric echo rings
  THEME_PATTERN_CIRCUITS = 12,  // Orange: orthogonal traces + pads
  THEME_PATTERN_CHEVRON = 13    // Magenta: neon chevron rows
};

// Panel / button shapes returned by themeShape().
enum {
  THEME_SHAPE_ROUNDED = 0,
  THEME_SHAPE_PILL = 1,
  THEME_SHAPE_CHAMFER = 2,
  THEME_SHAPE_SHARP = 3
};

// Border / accent ornaments returned by themeBorder().
enum {
  THEME_BORDER_PLAIN = 0,
  THEME_BORDER_DOUBLE = 1,
  THEME_BORDER_BRACKET = 2,
  THEME_BORDER_GLOW = 3
};

// Icon glyph styles returned by themeIcon().
enum {
  THEME_ICON_CLASSIC = 0,
  THEME_ICON_ANGULAR = 1,
  THEME_ICON_DOT = 2,
  THEME_ICON_RING = 3
};

// Runtime look-and-feel. themeApply() rewrites the palette globals declared in
// config.h (plus the extras declared above), so every screen that already draws
// with C_* picks the change up on its next redraw.
void themeInit();                  // load the saved look from NVS
uint8_t themeCount();
const char *themeName(uint8_t i);
uint8_t themeCurrent();
// 0 = classic card rows, 1 = flipper flat list. Set by the active theme.
uint8_t themeLayout();
bool themePenguin();
// Legacy decoration id: 0 none, 1 penguin, 2 dolphin, 3 shark.
uint8_t themeDeco();
// Skin descriptors. Pass -1 (default) for the active theme, or an index to
// inspect another theme (picker/preview) without switching.
uint8_t themeMascot(int i = -1);
uint8_t themePattern(int i = -1);
uint8_t themeShape(int i = -1);
uint8_t themeBorder(int i = -1);
uint8_t themeIcon(int i = -1);
const char *themeTag(int i = -1);
uint8_t themeHeader(int i = -1);  // 0 flat, 1 flip, 2 wave, 3 fin
uint8_t themeFooter(int i = -1);  // 0 flat, 1 wave, 2 hazard
uint8_t themeTile(int i = -1);    // 0 glass, 1 wave, 2 fin, 3 flat
uint8_t themeSpeed(int i = -1);   // mascot tick ms
uint8_t themeFlags(int i = -1);   // skin feature bits
void themeApply(uint8_t i, bool persist);
// Fills out[0..10]: bg, panel, panel2, green, greenDim, amber, cyan, text,
// muted, good, bad. Lets a preview draw another theme without switching to it.
// Values are explicit per-theme palette entries, already contrast-checked.
void themeColors(uint8_t i, uint16_t out[11]);
// Fills out[0..14]: bg, panel, panel2, border, pri, sec, cyan, text, muted,
// good, warn, bad, sel, pressed, track.
void themeFull(uint8_t i, uint16_t out[15]);

// Layered surfaces / soft-edge metadata. Pass -1 for the active theme.
// Values in the table are explicit and contrast-checked (text/accent roles
// >= 4.68:1 on card and panel; text >= 5:1 on panel2 and bg); 0 in the table
// falls back to the nearest base palette slot so partial rows stay safe.
uint16_t themeCard(int i = -1);     // inner card face (deeper layer)
uint16_t themeFrame(int i = -1);    // soft panel frame / edge tint
uint16_t themeGlow(int i = -1);     // highlight / halo tint
uint16_t themeAccent2(int i = -1);  // secondary accent / gradient end
uint16_t themeMix(uint16_t a, uint16_t b, uint8_t t);  // blend two RGB565 colours
uint8_t themePadX(int i = -1);      // outer content margin px (add ~4 on 480)
uint8_t themePadY(int i = -1);      // inner panel/card padding px
uint8_t themeGap(int i = -1);       // gap between cards/rows px
uint8_t themeRadius(int i = -1);    // base soft corner radius px
uint8_t themeEdge(int i = -1);      // 0 crisp, 1 soft, 2 glow
uint8_t themeFrameW(int i = -1);    // preferred panel border width px
uint8_t themeDensity(int i = -1);   // pattern density: 0 none, 1 sparse, 2 normal, 3 dense
uint8_t themeInk(int i = -1);       // pattern ink strength (mix565 t, low by design)

// Paints the theme's backdrop motif in the content band only (between header
// and footer), saving/restoring TFT text state in one startWrite/endWrite.
// Deterministic, integer-only; no full-screen per-pixel loops.
void themePaintBackdrop(TFT_eSPI &t, int x, int y, int w, int h, int idx = -1);
// Same motif scaled into an arbitrary rect (picker/preview mini skins).
void themePaintSample(TFT_eSPI &t, int x, int y, int w, int h, int idx = -1);
