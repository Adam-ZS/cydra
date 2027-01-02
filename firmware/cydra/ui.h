#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include "config.h"
#include "touch.h"

// Right-hand rail: every list/menu draws its pager inside this band and only
// taps that land inside it page, so row hitboxes never collide with the rail.
#define UI_GUTTER 24

class UI {
public:
  bool begin();
  TFT_eSPI &tft() { return _tft; }
  TouchXPT &touch() { return _touch; }

  void splash();
  // Fills the screen with C_BG and paints the active theme's background
  // pattern. Screens that used fillScreen(C_BG) can call this instead.
  void paintBackground();
  void header(const char *title, bool back = true);
  void footer(const char *hint);
  void termText(const char *s, int x, int y, uint8_t size, uint16_t fg,
                uint16_t bg = C_BG, uint8_t datum = TL_DATUM);

  // Pixel-accurate truncation. GLCD font 1 advances 6*size px per byte, so
  // this never needs the font to be selected first. Long UTF-8 input is cut
  // on a codepoint boundary and gets `suffix` (".." by default).
  void textFit(const char *in, char *out, size_t outSize, int maxPx,
               uint8_t size, const char *suffix = "..");

  // 2x2 grid of large category tiles. Returns 0..count-1.
  int home(const char *title, const char *const *labels,
           const char *const *subs, int count);

  // List menu with finger-sized rows. Returns index, or -1 on back.
  int menu(const char *title, const char *const *items, int count,
           bool back = false);

  // Shared rounded button: state 0 = normal, 1 = hot/pressed, 2 = disabled.
  // Drawn bounds are exactly (x, y, w, h).
  void button(int x, int y, int w, int h, const char *label,
              uint8_t state = 0, uint8_t textSize = 2);
  // Small rounded status pill (headers, badges).
  void pill(int x, int y, int w, int h, const char *text, uint16_t fg,
            uint16_t bg);

  bool waitTap(int &x, int &y, bool allowBoot = true);
  bool backTapped();
  // Non-blocking exit poll for long-running loops: debounced BOOT hold OR a
  // latched tap on the drawn back/X button (only while header(back=true) is
  // active). With anyTap=true any latched tap counts. Consumes the latch only
  // when it returns true; draws nothing.
  bool exitRequested(bool anyTap = false);
  // True when (x,y) lands on the drawn back/X button (with finger slop) and
  // the current header shows one. Use after takeTap() for custom header X
  // handling (Evil Portal etc.).
  bool isBack(int x, int y) const;
  // Full screen explainer. Returns false when BOOT asks to go back.
  bool intro(const char *title, const char *body);

  // Small on-screen keyboard for SSIDs and names. Returns true on OK.
  bool textInput(const char *title, char *out, size_t maxLen);

  bool touchCalibrated() { return _touch.cal.valid; }
  void calibrateTouch();

  void setBrightness(uint8_t level);
  uint8_t brightness() const { return _brightness; }
  void backlightOff();

  // Called at the top of screensaverTick(), i.e. always on the loop task.
  void setTickHook(void (*hook)()) { _tickHook = hook; }

  // Idle screensaver: after the configured timeout (0 disables, default 10 s)
  // without touch, enter dimmed animated ASCII art on black, rotating to a new
  // random scene every 15 s (ocean, parrot, matrix, stars, donut, turtle).
  // Returns true while active; any touch or BOOT wakes it, restores the exact
  // saved brightness, consumes the wake press and sets justWoke once.
  void screensaverSetTimeout(uint32_t ms) { _ssTimeoutMs = ms; }
  bool screensaverTick();
  bool screensaverJustWoke();
  bool screensaverActive() const { return _ssActive; }
  void screensaverReset();

  void drawPenguin(int x, int y, int scale = 1);
  void drawDolphin(int x, int y, int scale = 1, int phase = 0);
  void drawShark(int x, int y, int scale = 1, int phase = 0);
  void drawBrand(int x, int y, bool big);
  void drawAperture(int x, int y, int scale = 1);
  void glassPanel(int x, int y, int w, int h, int r, uint16_t base);
  void waitRelease(uint32_t maxMs = 400);
  // Drain a held touch and (bounded) a held BOOT before an exiting screen
  // hands control back, so the same press cannot land on the next screen.
  void settleExit(uint32_t ms = 400);
  uint16_t shade(uint16_t c, int d);
  // Wireframe sphere. ang rotates the meridians; cheap enough to animate.
  void globe(int cx, int cy, int r, float ang, uint16_t col = C_GREEN);

  void smiley(int holdMs = 6000);

private:
  bool waitRawPress(int &rx, int &ry);
  void drawCalTarget(int x, int y);
  void drawTile(int x, int y, int w, int h, int index,
                const char *label, const char *sub);
  void drawIcon(int kind, int cx, int cy, uint16_t color, uint16_t bg);
  void drawChevron(int x, int y, uint16_t color);

  TFT_eSPI _tft;
  TouchXPT _touch;
  bool _backShown = false;
  int _backX0 = 0, _backX1 = -1, _backY0 = 0, _backY1 = -1;
  uint32_t _bootLowAt = 0;
  bool _bootLowValid = false;
  bool _bootFired = false;
  uint8_t _brightness = 255;
  void (*_tickHook)() = nullptr;
  bool _ssActive = false;
  bool _ssJustWoke = false;
  bool _ssWakeHeld = false;
  uint32_t _ssLastActivity = 0;
  uint32_t _ssSceneStart = 0;
  uint32_t _ssLastDraw = 0;
  uint32_t _ssRng = 1;
  uint8_t _ssSavedBright = 255;
  uint32_t _ssTimeoutMs = 10000;
  uint8_t _ssScene = 0;
};

// Palette hook kept for API compatibility. Themes now carry explicit,
// contrast-checked colours, so polish is a no-op (it must never overwrite a
// skin's explicit surfaces/accents).
void uiPolishPalette(uint16_t p[11]);
void uiPolishPalette();
// Picker swatches: exact colours that themeApply() will install.
void themePreviewColors(uint8_t i, uint16_t out[11]);
