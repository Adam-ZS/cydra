#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include "config.h"
#include "touch.h"

class UI {
public:
  bool begin();
  TFT_eSPI &tft() { return _tft; }
  TouchXPT &touch() { return _touch; }

  void splash();
  void janeSplash();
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

  bool waitTap(int &x, int &y, bool allowBoot = true);
  bool backTapped();
  bool isBack(int x, int y) const {
    return _backShown && y < HEADER_H;  // any tap in the header band leaves
  }
  // Full screen explainer. Returns false when BOOT asks to go back.
  bool intro(const char *title, const char *body);

  // Small on-screen keyboard for SSIDs and names. Returns true on OK.
  bool textInput(const char *title, char *out, size_t maxLen);

  bool touchCalibrated() { return _touch.cal.valid; }
  void calibrateTouch();

  void setBrightness(uint8_t level);
  uint8_t brightness() const { return _brightness; }
  void backlightOff();

  void drawPenguin(int x, int y, int scale = 1);
  void drawBrand(int x, int y, bool big);
  void drawAfMark(int x, int y, int scale = 1);
  void glassPanel(int x, int y, int w, int h, int r, uint16_t base);
  void waitRelease(uint32_t maxMs = 400);
  uint16_t shade(uint16_t c, int d);
  // Wireframe sphere. ang rotates the meridians; cheap enough to animate.
  void globe(int cx, int cy, int r, float ang, uint16_t col = C_GREEN);

  void smiley(int holdMs = 6000);

private:
  bool waitRawPress(int &rx, int &ry);
  void drawCalTarget(int x, int y);
  void drawHeart(int x, int y, int scale, uint16_t color);
  void drawTile(int x, int y, int w, int h, int index,
                const char *label, const char *sub);
  void drawIcon(int kind, int cx, int cy, uint16_t color);
  void drawChevron(int x, int y, uint16_t color);

  TFT_eSPI _tft;
  TouchXPT _touch;
  bool _backShown = false;
  uint8_t _brightness = 255;
};
