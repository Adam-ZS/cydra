#include "touch.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

namespace {
constexpr uint8_t kCmdX = 0x90;
constexpr uint8_t kCmdY = 0xD0;
constexpr uint8_t kCmdZ1 = 0xB1;
constexpr uint8_t kCmdZ2 = 0xC1;

constexpr uint32_t kPollMs = 12;       // ~83 Hz sample ceiling, less SPI traffic
constexpr uint32_t kReleaseMs = 24;    // release debounce (two samples)
constexpr uint32_t kBridgeMs = 80;     // dropout bridge window while IRQ is low
constexpr uint16_t kRawMin = 80;       // untouched panel rails near 0 or 4095
constexpr uint16_t kRawMax = 4015;
constexpr uint16_t kMaxSpread = 500;   // retry an axis once when this noisy
constexpr int kJitterPx = 3;           // mapped micro-move hysteresis
constexpr int kDragPx = 18;            // movement that counts as a drag
constexpr uint32_t kLatchMs = 400;     // tap latch window after release
// Serializes the bit-banged clock edges against WiFi/BT IRQ preemption.
portMUX_TYPE kXptMux = portMUX_INITIALIZER_UNLOCKED;

inline int iabs(int v) { return v < 0 ? -v : v; }
inline int iMax(int a, int b) { return a > b ? a : b; }

// Direct GPIO writes keep the bit-bang transaction short and IRAM-safe inside
// the critical section (Arduino digitalWrite may live in flash).
static inline void IRAM_ATTR xptSetPin(uint8_t pin, bool high) {
  if (pin < 32) {
    uint32_t bit = (uint32_t)1 << pin;
    REG_WRITE(high ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, bit);
  } else {
    uint32_t bit = (uint32_t)1 << (pin - 32);
    REG_WRITE(high ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG, bit);
  }
}

static inline bool IRAM_ATTR xptReadPin(uint8_t pin) {
  if (pin < 32)
    return (REG_READ(GPIO_IN_REG) & ((uint32_t)1 << pin)) != 0;
  return (REG_READ(GPIO_IN1_REG) & ((uint32_t)1 << (pin - 32))) != 0;
}
}

bool TouchXPT::calibrationSane(const TouchCal &c) {
  if (c.xMin < 0 || c.xMax > 4095 || c.yMin < 0 || c.yMax > 4095) return false;
  if (c.xMax - c.xMin <= 300 || c.yMax - c.yMin <= 300) return false;
  if (c.xFromY != c.yFromX) return false;
  return true;
}

bool TouchXPT::begin(int screenW, int screenH) {
  _w = screenW > 1 ? screenW : 320;
  _h = screenH > 1 ? screenH : 240;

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
  // press through the bridge/debounce path.
  _hasLatch = false;
  _wasDown = false;
  _rawDown = false;
  _pollValid = false;
  _latchReleasedAt = 0;
  _lastSeen = 0;
  _releaseSince = 0;
  _lastActivityAt = 0;
  _lastPressMs = 0;
  _downAt = 0;
  _maxMove = 0;
  _dragging = false;
  _longFired = false;
  _swipeValid = false;
  _swipeDx = _swipeDy = 0;
  _lastX = _lastY = 0;
  _mapX = _mapY = 0;
  _stableX = _stableY = 0;
  _downX = _downY = 0;
  _emaX = _emaY = -1;
  _rawX = _rawY = 0;
  _jitterSample = 0;
  int rx, ry;
  for (int i = 0; i < 3; i++) {
    readRaw(rx, ry);
    delay(13);
  }
  // Discard whatever the sync loop saw; the next real sample starts clean.
  _hasLatch = false;
  _wasDown = false;
  _rawDown = false;
  _pollValid = false;
  _latchReleasedAt = 0;
  _lastSeen = 0;
  _releaseSince = 0;
  _lastActivityAt = 0;
  _rawX = _rawY = 0;
  _stats = TouchStats{};
  return true;
}

// Clock one command byte out, then shift in the 12-bit conversion result.
// The whole CS-low..CS-high transaction is one critical section so another
// task cannot split the edge sequence mid-conversion. Half-period is 1 us
// (500 kHz), comfortably inside the XPT2046 2 MHz limit, so the lock stays
// under ~50 us per conversion while the edge sequence remains atomic.
uint16_t IRAM_ATTR TouchXPT::xptRead(uint8_t cmd) {
  uint16_t value = 0;
  portENTER_CRITICAL(&kXptMux);
  xptSetPin(TOUCH_CS, false);
  delayMicroseconds(1);

  for (int8_t i = 7; i >= 0; i--) {
    xptSetPin(TOUCH_CLK, false);
    xptSetPin(TOUCH_MOSI, ((cmd >> i) & 0x01) != 0);
    delayMicroseconds(1);
    xptSetPin(TOUCH_CLK, true);
    delayMicroseconds(1);
  }

  for (uint8_t i = 0; i < 12; i++) {
    xptSetPin(TOUCH_CLK, false);
    delayMicroseconds(1);
    xptSetPin(TOUCH_CLK, true);
    value = (value << 1) | (xptReadPin(TOUCH_MISO) ? 1 : 0);
    delayMicroseconds(1);
  }

  xptSetPin(TOUCH_CLK, false);
  xptSetPin(TOUCH_CS, true);
  portEXIT_CRITICAL(&kXptMux);
  return value;
}

// Median of three conversions; retry once (bounded) when the spread says the
// contact is noisy. Cheap: three reads normally, six worst case per axis.
uint16_t TouchXPT::readAxis(uint8_t cmd) {
  uint16_t v[3];
  for (int attempt = 0; attempt < 2; attempt++) {
    for (int i = 0; i < 3; i++) v[i] = xptRead(cmd);
    if (v[0] > v[1]) { uint16_t t = v[0]; v[0] = v[1]; v[1] = t; }
    if (v[1] > v[2]) { uint16_t t = v[1]; v[1] = v[2]; v[2] = t; }
    if (v[0] > v[1]) { uint16_t t = v[0]; v[0] = v[1]; v[1] = t; }
    if ((uint16_t)(v[2] - v[0]) <= kMaxSpread) break;
  }
  return v[1];
}

bool TouchXPT::readRaw(int &rx, int &ry) {
  uint32_t now = millis();
  if (_pollValid && (uint32_t)(now - _lastPollAt) < kPollMs) {
    if (_rawDown) {
      rx = _lastX;
      ry = _lastY;
      return true;
    }
    return false;
  }
  _pollValid = true;
  _lastPollAt = now;
  _stats.samples++;

  int x = readAxis(kCmdX);
  int y = readAxis(kCmdY);
  _rawX = x;
  _rawY = y;
  _stats.lastRawX = (int16_t)x;
  _stats.lastRawY = (int16_t)y;

  // An untouched panel floats to the rails (near 0 or 4095); a real press
  // lands comfortably inside this window. Keep the window wide so corner
  // presses near the bezel still register.
  bool inWindow = (x >= kRawMin && x <= kRawMax && y >= kRawMin && y <= kRawMax);
  bool zBad = false;
  if (inWindow) {
    // XPT2046 Z1/Z2 pressure channels. Only reject the blatantly released
    // rails so a light but real press is never discarded.
    uint16_t z1 = xptRead(kCmdZ1);
    uint16_t z2 = xptRead(kCmdZ2);
    _stats.lastZ1 = z1;
    _stats.lastZ2 = z2;
    zBad = (z1 >= 4080 && z2 >= 4080) || (z1 <= 15 && z2 <= 15);
  }

  if (inWindow && !zBad) {
    _rawDown = true;
    _releaseSince = 0;
    _lastX = x;
    _lastY = y;
    _lastSeen = now;
    _lastActivityAt = now;
    rx = x;
    ry = y;
    return true;
  }

  _stats.rejected++;
  if (_rawDown) {
    if (_releaseSince == 0) _releaseSince = now ? now : 1;
    // While IRQ still reads low, bridge brief dropouts for up to 80 ms like
    // before. Otherwise hold the press for the short release debounce.
    bool irqLow = digitalRead(TOUCH_IRQ) == LOW;
    if ((irqLow && now - _lastSeen < kBridgeMs) ||
        (uint32_t)(now - _releaseSince) < kReleaseMs) {
      rx = _lastX;
      ry = _lastY;
      return true;
    }
    _rawDown = false;
    _releaseSince = 0;
  }
  return false;
}

bool TouchXPT::read(int &sx, int &sy) {
  int rx, ry;
  uint32_t now = millis();
  if (!readRaw(rx, ry)) {
    if (_wasDown) {
      _wasDown = false;
      _dragging = false;
      _lastPressMs = (uint32_t)(now - _downAt);
      _swipeDx = _mapX - _downX;
      _swipeDy = _mapY - _downY;
      _swipeValid = true;
      _lastActivityAt = now;
      if (_hasLatch && !_latchReleasedAt) _latchReleasedAt = now;
    }
    return false;
  }

  int mx, my;
  if (!cal.valid || !calibrationSane(cal)) {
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
    mx = map(x, TOUCH_FALLBACK_MIN, TOUCH_FALLBACK_MAX, 0, _w - 1);
    my = map(y, TOUCH_FALLBACK_MIN, TOUCH_FALLBACK_MAX, 0, _h - 1);
  } else {
    int rawX = cal.xFromY ? ry : rx;
    int rawY = cal.yFromX ? rx : ry;

    // Map the calibrated corner raw values back to the actual corner target
    // positions, not to 0..width. Mapping to the full width stretched touch
    // by ~20% and made menu tiles only respond near one corner.
    int xLo = TOUCH_CAL_INSET;
    int xHi = _w - 1 - TOUCH_CAL_INSET;
    int yLo = TOUCH_CAL_INSET;
    int yHi = _h - 1 - TOUCH_CAL_INSET;
    if (xHi <= xLo) { xLo = 0; xHi = _w - 1; }
    if (yHi <= yLo) { yLo = 0; yHi = _h - 1; }

    mx = cal.xInv ? map(rawX, cal.xMax, cal.xMin, xLo, xHi)
                  : map(rawX, cal.xMin, cal.xMax, xLo, xHi);
    my = cal.yInv ? map(rawY, cal.yMax, cal.yMin, yLo, yHi)
                  : map(rawY, cal.yMin, cal.yMax, yLo, yHi);
  }

  if (mx < 0) mx = 0;
  if (mx >= _w) mx = _w - 1;
  if (my < 0) my = 0;
  if (my >= _h) my = _h - 1;

  if (!_wasDown) {
    _wasDown = true;
    _downAt = now;
    _downX = mx;
    _downY = my;
    _stableX = mx;
    _stableY = my;
    _mapX = mx;
    _mapY = my;
    _maxMove = 0;
    _dragging = false;
    _longFired = false;
    _swipeValid = false;
    _swipeDx = _swipeDy = 0;
    _lastActivityAt = now;
    if (!_hasLatch || _latchReleasedAt) {
      _latchX = mx;
      _latchY = my;
      _hasLatch = true;
      _latchReleasedAt = 0;
    }
  } else {
    // Tiny finger wobble on a panel: keep the anchored point until the move
    // clears the hysteresis, then follow the finger again.
    int jx = iabs(mx - _stableX);
    int jy = iabs(my - _stableY);
    if (jx <= kJitterPx && jy <= kJitterPx) {
      if ((jx || jy) && _jitterSample != _lastPollAt) {
        _stats.jitter++;
        _jitterSample = _lastPollAt;
      }
      mx = _stableX;
      my = _stableY;
    } else {
      _stableX = mx;
      _stableY = my;
    }
    _mapX = mx;
    _mapY = my;
    int move = iMax(iabs(mx - _downX), iabs(my - _downY));
    if (move > _maxMove) _maxMove = move;
    _dragging = _maxMove > kDragPx;
  }
  _stats.lastX = (int16_t)mx;
  _stats.lastY = (int16_t)my;
  sx = mx;
  sy = my;
  return true;
}

bool TouchXPT::hasLatch() const {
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

bool TouchXPT::consumeAnyLatch(int &x, int &y) {
  // Any valid latch is a wake tap; takeTap already samples and clears it.
  return takeTap(x, y);
}

bool TouchXPT::hasTouch() {
  int x, y;
  read(x, y);
  return hasLatch();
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

bool TouchXPT::longPress(uint32_t holdMs, int tolPx) {
  int x, y;
  read(x, y);  // refresh (cheap inside the sample cadence)
  if (!_wasDown || _longFired) return false;
  if ((uint32_t)(millis() - _downAt) < holdMs) return false;
  if (_maxMove > tolPx || iabs(_mapX - _downX) > tolPx ||
      iabs(_mapY - _downY) > tolPx) {
    return false;
  }
  _longFired = true;
  return true;
}

TouchSwipe TouchXPT::swipe(int minDistPx) {
  int x, y;
  read(x, y);
  if (!_swipeValid) return TouchSwipe::None;
  _swipeValid = false;
  int dx = _swipeDx;
  int dy = _swipeDy;
  if (minDistPx < 1) minDistPx = 1;
  if (iMax(iabs(dx), iabs(dy)) < minDistPx) return TouchSwipe::None;
  if (iabs(dx) >= iabs(dy)) {
    return dx > 0 ? TouchSwipe::Right : TouchSwipe::Left;
  }
  return dy > 0 ? TouchSwipe::Down : TouchSwipe::Up;
}

uint32_t TouchXPT::pressDuration() const {
  if (_wasDown) return (uint32_t)(millis() - _downAt);
  return _lastPressMs;
}

uint32_t TouchXPT::idleMs() const {
  if (_wasDown) return 0;
  return (uint32_t)(millis() - _lastActivityAt);
}

void TouchXPT::loadCalibration() {
  // Always start from sensible defaults so a missing, unreadable or corrupt
  // NVS record can never leave a half-old calibration active.
  cal = TouchCal{};
  Preferences prefs;
  if (!prefs.begin("cydcal", true)) return;
  uint16_t magic = prefs.getUShort("magic", 0);
  if (magic != CAL_MAGIC) {
    prefs.end();
    return;
  }
  TouchCal c;
  c.xFromY = prefs.getBool("xFromY", false);
  c.xInv = prefs.getBool("xInv", false);
  c.yFromX = prefs.getBool("yFromX", false);
  c.yInv = prefs.getBool("yInv", false);
  c.xMin = prefs.getShort("xMin", TOUCH_FALLBACK_MIN);
  c.xMax = prefs.getShort("xMax", TOUCH_FALLBACK_MAX);
  c.yMin = prefs.getShort("yMin", TOUCH_FALLBACK_MIN);
  c.yMax = prefs.getShort("yMax", TOUCH_FALLBACK_MAX);
  c.valid = true;
  if (calibrationSane(c)) cal = c;
  prefs.end();
}

void TouchXPT::saveCalibration() {
  if (!cal.valid || !calibrationSane(cal)) return;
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
