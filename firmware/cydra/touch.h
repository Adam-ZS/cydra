#pragma once

#include <Arduino.h>

constexpr uint16_t CAL_MAGIC = 0xC1D8;   // calibration record magic
#include <Preferences.h>
#include "config.h"

// Calibration data derived from four corner taps. Stored in NVS so the board
// remembers it across reboots and reflashes of the application.
struct TouchCal {
  bool valid = false;
  bool xFromY = false;   // screen X axis is fed by the raw Y channel
  bool xInv = false;     // raw value decreases as screen X increases
  bool yFromX = false;   // screen Y axis is fed by the raw X channel
  bool yInv = false;
  int16_t xMin = TOUCH_FALLBACK_MIN;
  int16_t xMax = TOUCH_FALLBACK_MAX;
  int16_t yMin = TOUCH_FALLBACK_MIN;
  int16_t yMax = TOUCH_FALLBACK_MAX;
};

// Minimal bit-banged XPT2046 driver. The touch controller on the CYD lives on
// its own SPI pins, so bit-banging avoids fighting TFT_eSPI over the bus.
class TouchXPT {
public:
  bool begin(int screenW, int screenH);
  bool readRaw(int &rx, int &ry);   // true only while the panel is pressed
  bool read(int &sx, int &sy);      // mapped screen coordinates
  bool readSmooth(int &sx, int &sy); // EMA-filtered, for drags and paddles
  bool pressed();

  // Latched-tap API: a valid down edge is remembered until consumed, so a
  // slow loop still sees the tap even after the finger has lifted. Drag reads
  // (read/readSmooth/pressed) are unaffected.
  bool takeTap(int &x, int &y);       // true once per tap; consumes the latch
  bool peekLatch(int &x, int &y) const;
  bool hasLatch() const;
  void clearLatch();

  int rawX() const { return _rawX; }
  int rawY() const { return _rawY; }

  TouchCal cal;

  void saveCalibration();
  void loadCalibration();

private:
  uint16_t xptRead(uint8_t cmd);
  uint16_t median5(uint8_t cmd);

  int _w = 320;
  int _h = 240;
  int _rawX = 0;
  int _rawY = 0;
  int _lastX = 0;
  int _lastY = 0;
  uint32_t _lastSeen = 0;
  float _emaX = -1, _emaY = -1;
  bool _hasLatch = false;
  bool _wasDown = false;
  int _latchX = 0, _latchY = 0;
  uint32_t _latchReleasedAt = 0;
};
