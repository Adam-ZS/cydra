#include "touch.h"

namespace {
}

bool TouchXPT::begin(int screenW, int screenH) {
  _w = screenW;
  _h = screenH;

  pinMode(TOUCH_CS, OUTPUT);
  digitalWrite(TOUCH_CS, HIGH);
  pinMode(TOUCH_CLK, OUTPUT);
  digitalWrite(TOUCH_CLK, LOW);
  pinMode(TOUCH_MOSI, OUTPUT);
  digitalWrite(TOUCH_MOSI, LOW);
  pinMode(TOUCH_MISO, INPUT);
  pinMode(TOUCH_IRQ, INPUT);

  loadCalibration();
  // Sync with the panel: drop any stale latch/bridge state and sample a few
  // times so a floating TOUCH_IRQ (GPIO36 has no pull-up) cannot seed a ghost
  // press through the 80 ms bridge.
  _hasLatch = false;
  _wasDown = false;
  _latchReleasedAt = 0;
  _lastSeen = 0;
  _lastX = _lastY = 0;
  int rx, ry;
  for (int i = 0; i < 3; i++) {
    readRaw(rx, ry);
    delay(2);
  }
  _lastSeen = 0;
  return true;
}

// Clock one command byte out, then shift in the 12-bit conversion result.
uint16_t TouchXPT::xptRead(uint8_t cmd) {
  digitalWrite(TOUCH_CS, LOW);
  delayMicroseconds(2);

  for (int8_t i = 7; i >= 0; i--) {
    digitalWrite(TOUCH_CLK, LOW);
    digitalWrite(TOUCH_MOSI, (cmd >> i) & 0x01);
    delayMicroseconds(2);
    digitalWrite(TOUCH_CLK, HIGH);
    delayMicroseconds(2);
  }

  uint16_t value = 0;
  for (uint8_t i = 0; i < 12; i++) {
    digitalWrite(TOUCH_CLK, LOW);
    delayMicroseconds(2);
    digitalWrite(TOUCH_CLK, HIGH);
    value = (value << 1) | (digitalRead(TOUCH_MISO) ? 1 : 0);
    delayMicroseconds(2);
  }

  digitalWrite(TOUCH_CLK, LOW);
  digitalWrite(TOUCH_CS, HIGH);
  return value;
}

uint16_t TouchXPT::median5(uint8_t cmd) {
  uint16_t s[5];
  for (int i = 0; i < 5; i++) s[i] = xptRead(cmd);
  // Tiny insertion sort, five elements.
  for (int i = 1; i < 5; i++) {
    uint16_t v = s[i];
    int j = i - 1;
    while (j >= 0 && s[j] > v) {
      s[j + 1] = s[j];
      j--;
    }
    s[j + 1] = v;
  }
  return s[2];
}

bool TouchXPT::readRaw(int &rx, int &ry) {
  int x = median5(0x90);   // X channel
  int y = median5(0xD0);   // Y channel
  _rawX = x;
  _rawY = y;

  // An untouched panel floats to the rails (near 0 or 4095); a real press
  // lands comfortably inside this window. Keep the window wide so corner
  // presses near the bezel still register.
  if (x < 80 || x > 4015 || y < 80 || y > 4015) {
    // Bit-banged reads occasionally drop a sample mid-drag: the panel still
    // asserts IRQ, the conversion comes back garbage. Bridge those gaps with
    // the last good point for 80 ms instead of reporting a release.
    bool irqLow = digitalRead(TOUCH_IRQ) == LOW;
    if (irqLow && _lastSeen && millis() - _lastSeen < 80) {
      rx = _lastX;
      ry = _lastY;
      return true;
    }
    return false;
  }
  _lastX = x;
  _lastY = y;
  _lastSeen = millis();
  rx = x;
  ry = y;
  return true;
}

bool TouchXPT::read(int &sx, int &sy) {
  int rx, ry;
  if (!readRaw(rx, ry)) {
    if (_wasDown) {
      _wasDown = false;
      if (_hasLatch && !_latchReleasedAt) _latchReleasedAt = millis();
    }
    return false;
  }

  if (!cal.valid) {
    int x = rx, y = ry;
#if TOUCH_FALLBACK_SWAP_XY
    int t = x; x = y; y = t;
#endif
#if TOUCH_FALLBACK_INVERT_X
    x = 4095 - x;
#endif
#if TOUCH_FALLBACK_INVERT_Y
    y = 4095 - y;
#endif
    sx = map(x, TOUCH_FALLBACK_MIN, TOUCH_FALLBACK_MAX, 0, _w - 1);
    sy = map(y, TOUCH_FALLBACK_MIN, TOUCH_FALLBACK_MAX, 0, _h - 1);
  } else {
    int rawX = cal.xFromY ? ry : rx;
    int rawY = cal.yFromX ? rx : ry;

    // Map the calibrated corner raw values back to the actual corner target
    // positions, not to 0..width. Mapping to the full width stretched touch
    // by ~20% and made menu tiles only respond near one corner.
    const int xLo = TOUCH_CAL_INSET;
    const int xHi = _w - 1 - TOUCH_CAL_INSET;
    const int yLo = TOUCH_CAL_INSET;
    const int yHi = _h - 1 - TOUCH_CAL_INSET;

    sx = cal.xInv ? map(rawX, cal.xMax, cal.xMin, xLo, xHi)
                  : map(rawX, cal.xMin, cal.xMax, xLo, xHi);
    sy = cal.yInv ? map(rawY, cal.yMax, cal.yMin, yLo, yHi)
                  : map(rawY, cal.yMin, cal.yMax, yLo, yHi);
  }

  if (sx < 0) sx = 0;
  if (sx >= _w) sx = _w - 1;
  if (sy < 0) sy = 0;
  if (sy >= _h) sy = _h - 1;

  if (!_wasDown) {
    _wasDown = true;
    if (!_hasLatch || _latchReleasedAt) {
      _latchX = sx;
      _latchY = sy;
      _hasLatch = true;
      _latchReleasedAt = 0;
    }
  }
  return true;
}

bool TouchXPT::hasLatch() const {
  constexpr uint32_t kLatchMs = 50;
  if (!_hasLatch) return false;
  return !(_latchReleasedAt && millis() - _latchReleasedAt > kLatchMs);
}

bool TouchXPT::peekLatch(int &x, int &y) const {
  if (!hasLatch()) return false;
  x = _latchX;
  y = _latchY;
  return true;
}

bool TouchXPT::takeTap(int &x, int &y) {
  int rx, ry;
  read(rx, ry);  // sample, so taps are caught even if the caller never reads
  if (!peekLatch(x, y)) {
    if (_hasLatch) clearLatch();
    return false;
  }
  clearLatch();
  return true;
}

void TouchXPT::clearLatch() {
  _hasLatch = false;
  _latchReleasedAt = 0;
}

bool TouchXPT::readSmooth(int &sx, int &sy) {
  int x, y;
  if (!read(x, y)) {
    _emaX = _emaY = -1;
    return false;
  }
  if (_emaX < 0) {
    _emaX = x;
    _emaY = y;
  } else {
    // 0.45 on the new sample: enough to kill the 2-3 px jitter of the XPT
    // without the paddle lagging a finger.
    _emaX += (x - _emaX) * 0.45f;
    _emaY += (y - _emaY) * 0.45f;
  }
  sx = (int)(_emaX + 0.5f);
  sy = (int)(_emaY + 0.5f);
  return true;
}

bool TouchXPT::pressed() {
  int x, y;
  return read(x, y);
}

void TouchXPT::loadCalibration() {
  Preferences prefs;
  prefs.begin("cydcal", true);
  uint16_t magic = prefs.getUShort("magic", 0);
  if (magic == CAL_MAGIC) {
    int xmn = prefs.getShort("xMin", TOUCH_FALLBACK_MIN);
    int xmx = prefs.getShort("xMax", TOUCH_FALLBACK_MAX);
    int ymn = prefs.getShort("yMin", TOUCH_FALLBACK_MIN);
    int ymx = prefs.getShort("yMax", TOUCH_FALLBACK_MAX);
    bool sane = (xmx - xmn > 300) && (ymx - ymn > 300) &&
                (xmn >= -2048) && (xmx <= 4096) &&
                (ymn >= -2048) && (ymx <= 4096);
    if (!sane) { prefs.end(); return; }
    cal.valid   = true;
    cal.xFromY  = prefs.getBool("xFromY", false);
    cal.xInv    = prefs.getBool("xInv", false);
    cal.yFromX  = prefs.getBool("yFromX", false);
    cal.yInv    = prefs.getBool("yInv", false);
    cal.xMin    = prefs.getShort("xMin", TOUCH_FALLBACK_MIN);
    cal.xMax    = prefs.getShort("xMax", TOUCH_FALLBACK_MAX);
    cal.yMin    = prefs.getShort("yMin", TOUCH_FALLBACK_MIN);
    cal.yMax    = prefs.getShort("yMax", TOUCH_FALLBACK_MAX);
  }
  prefs.end();
}

void TouchXPT::saveCalibration() {
  Preferences prefs;
  if (!prefs.begin("cydcal", false)) return;
  // Write the fields first and the magic marker LAST, so an interrupted write
  // cannot leave a half-record that loads as valid.
  prefs.remove("magic");
  prefs.putBool("xFromY", cal.xFromY);
  prefs.putBool("xInv", cal.xInv);
  prefs.putBool("yFromX", cal.yFromX);
  prefs.putBool("yInv", cal.yInv);
  prefs.putShort("xMin", cal.xMin);
  prefs.putShort("xMax", cal.xMax);
  prefs.putShort("yMin", cal.yMin);
  prefs.putShort("yMax", cal.yMax);
  prefs.putUShort("magic", CAL_MAGIC);
  prefs.end();
}
