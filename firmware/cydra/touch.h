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

// Swipe directions in screen space (after rotation and calibration mapping).
enum class TouchSwipe : uint8_t { None, Left, Right, Up, Down };

// Lightweight touch diagnostics for system-info screens.
struct TouchStats {
  uint32_t samples = 0;    // fresh panel sample sets (X/Y, plus Z on a hit)
  uint32_t rejected = 0;   // samples outside the press window or Z-rejected
  uint32_t jitter = 0;     // mapped micro-moves swallowed by hysteresis
  int16_t lastRawX = 0, lastRawY = 0;
  int16_t lastX = 0, lastY = 0;   // last mapped screen point
  uint16_t lastZ1 = 0, lastZ2 = 0;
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
  // Screensaver wake: true once for any live latch (regardless of coords),
  // returns its coordinates and consumes it so it cannot replay as a tap.
  bool consumeAnyLatch(int &x, int &y);
  // Non-consuming: samples once and reports whether any latch is live.
  bool hasTouch();

  // Optional gestures. The default read/takeTap/pressed path is unchanged.
  // longPress fires once per press after holdMs with <= tolPx movement.
  bool longPress(uint32_t holdMs = 650, int tolPx = 14);
  // swipe fires once on release when the mapped travel exceeds minDistPx.
  TouchSwipe swipe(int minDistPx = 36);
  bool dragging() const { return _dragging; }
  // Hold length of the current press, or the last completed press when up.
  uint32_t pressDuration() const;
  // Milliseconds since the last panel activity; 0 while a press is down.
  uint32_t idleMs() const;

  int rawX() const { return _rawX; }
  int rawY() const { return _rawY; }
  const TouchStats &stats() const { return _stats; }

  TouchCal cal;

  static bool calibrationSane(const TouchCal &c);
  void saveCalibration();
  void loadCalibration();

private:
  uint16_t xptRead(uint8_t cmd);
  uint16_t readAxis(uint8_t cmd);

  int _w = 320;
  int _h = 240;
  int _rawX = 0;
  int _rawY = 0;
  int _lastX = 0;            // last good raw point, used to bridge dropouts
  int _lastY = 0;
  int _mapX = 0;             // last mapped/stabilised screen point
  int _mapY = 0;
  int _stableX = 0;
  int _stableY = 0;
  int _downX = 0;
  int _downY = 0;
  int _maxMove = 0;
  int _swipeDx = 0;
  int _swipeDy = 0;
  uint32_t _lastSeen = 0;
  uint32_t _lastPollAt = 0;
  uint32_t _jitterSample = 0;
  uint32_t _releaseSince = 0;
  uint32_t _downAt = 0;
  uint32_t _lastPressMs = 0;
  uint32_t _lastActivityAt = 0;
  float _emaX = -1, _emaY = -1;
  bool _pollValid = false;
  bool _rawDown = false;
  bool _hasLatch = false;
  bool _wasDown = false;
  bool _dragging = false;
  bool _longFired = false;
  bool _swipeValid = false;
  int _latchX = 0, _latchY = 0;
  uint32_t _latchReleasedAt = 0;
  TouchStats _stats;
};
