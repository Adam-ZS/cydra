// Onboard extras for the confirmed 2.8" CYD (ESP32-2432S028R):
// RGB LED GPIO 4/16/17 (active low), LDR GPIO 34 (raw high in the dark).
#include <TFT_eSPI.h>
#include "config.h"
#include "board_io.h"
#include <Preferences.h>

namespace {
bool _inited = false;
bool _ledOn = true;
bool _autoBright = false;
uint8_t _mode = BOARD_LED_IDLE;
uint8_t _ledScale = 255;
uint16_t _raw = 0;
uint8_t _ldrLevel = 128;

#if CYD_HAS_RGB_LED
const uint8_t kChR = 4, kChG = 5, kChB = 6;
const uint16_t kBootMs = 1400;
const uint16_t kFadeMs = 220;

uint8_t _lastR = 255, _lastG = 255, _lastB = 255;
uint8_t _curR = 0, _curG = 0, _curB = 0;
uint8_t _fadeFromR = 0, _fadeFromG = 0, _fadeFromB = 0;
uint32_t _fadeStart = 0;
uint32_t _modeStart = 0;
uint32_t _bootStart = 0;
uint32_t _errorStart = 0;
uint16_t _errorDur = 0;
bool _fadeActive = false;
bool _bootPending = false;
bool _bootActive = false;
bool _errorActive = false;

void pwmWrite(uint8_t ch, uint8_t value) {
  ledcWrite(ch, CYD_RGB_ACTIVE_LOW ? (uint8_t)(255 - value) : value);
}

void writeRgb(uint8_t r, uint8_t g, uint8_t b) {
  uint8_t sr = (uint8_t)(((uint16_t)r * _ledScale + 127) / 255);
  uint8_t sg = (uint8_t)(((uint16_t)g * _ledScale + 127) / 255);
  uint8_t sb = (uint8_t)(((uint16_t)b * _ledScale + 127) / 255);
  if (sr == _lastR && sg == _lastG && sb == _lastB) return;
  _lastR = sr;
  _lastG = sg;
  _lastB = sb;
  pwmWrite(kChR, sr);
  pwmWrite(kChG, sg);
  pwmWrite(kChB, sb);
}

void beginFade(uint32_t now) {
  _fadeFromR = _curR;
  _fadeFromG = _curG;
  _fadeFromB = _curB;
  _fadeStart = now;
  _fadeActive = true;
}

// Smooth 0..255 wave with eased ends over period ms.
uint8_t wave8(uint32_t elapsed, uint32_t period) {
  if (period < 2) return 0;
  uint32_t half = period >> 1;
  uint32_t p = elapsed % period;
  if (p >= half) p = period - p;
  uint32_t u = (p * 1024UL) / half;
  uint32_t s = (u * u * (3072UL - 2UL * u)) >> 22;
  return (uint8_t)(s > 255 ? 255 : s);
}

void hsvToRgb(uint8_t h, uint8_t s, uint8_t v, uint8_t &r, uint8_t &g,
              uint8_t &b) {
  if (s == 0) {
    r = g = b = v;
    return;
  }
  uint16_t h6 = (uint16_t)h * 6U;
  uint8_t seg = (uint8_t)(h6 >> 8);
  uint8_t frac = (uint8_t)(h6 & 0xFF);
  uint8_t p = (uint8_t)(((uint16_t)v * (255 - s)) / 255);
  uint8_t q = (uint8_t)(((uint16_t)v * (255 - ((uint16_t)s * frac) / 255)) / 255);
  uint8_t t = (uint8_t)(((uint16_t)v *
                         (255 - ((uint16_t)s * (255 - frac)) / 255)) /
                        255);
  switch (seg) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
}

void renderPattern(uint8_t mode, uint32_t elapsed, uint8_t &r, uint8_t &g,
                   uint8_t &b) {
  r = g = b = 0;
  switch (mode) {
    case BOARD_LED_BOOT: {
      if (elapsed >= kBootMs) break;
      uint32_t env;
      if (elapsed < 250)
        env = (elapsed * 255UL) / 250UL;
      else if (elapsed > kBootMs - 300)
        env = ((kBootMs - elapsed) * 255UL) / 300UL;
      else
        env = 255;
      uint8_t v = (uint8_t)((env * 190UL) / 255UL);
      uint8_t hue = (uint8_t)((elapsed * 256UL) / 420UL);
      hsvToRgb(hue, 255, v, r, g, b);
      break;
    }
    case BOARD_LED_IDLE: {
      uint8_t breath = wave8(elapsed, 3600);
      g = (uint8_t)(12 + ((uint16_t)breath * 74) / 255);
      b = (uint8_t)(8 + ((uint16_t)breath * 32) / 255);
      break;
    }
    case BOARD_LED_SCAN: {
      uint32_t pos = elapsed % 420UL;
      uint8_t level;
      if (pos < 70)
        level = (uint8_t)(45 + (pos * 190UL) / 70UL);
      else if (pos < 320)
        level = (uint8_t)(235 - ((pos - 70) * 235UL) / 250UL);
      else
        level = 0;
      uint8_t hue = (uint8_t)(96 + (pos * 84UL) / 420UL);
      hsvToRgb(hue, 255, level, r, g, b);
      break;
    }
    case BOARD_LED_PORTAL: {
      uint8_t mix = wave8(elapsed, 2600);
      uint8_t pulse = wave8(elapsed + 600, 1400);
      uint8_t v = (uint8_t)(36 + ((uint16_t)pulse * 196) / 255);
      uint8_t cr = (uint8_t)((250UL * mix) / 255);
      uint8_t cg = (uint8_t)((235UL * (255 - mix)) / 255);
      r = (uint8_t)(((uint16_t)cr * v) / 255);
      g = (uint8_t)(((uint16_t)cg * v) / 255);
      b = (uint8_t)(((uint16_t)245 * v) / 255);
      break;
    }
    case BOARD_LED_ERROR: {
      // SOS: 3 short, 3 long, 3 short; one full cycle lasts 1530 ms.
      static const uint8_t kSos[] = {1, 1, 1, 1, 1, 3, 3, 1, 3,
                                     1, 3, 3, 1, 1, 1, 1, 1, 7};
      const uint32_t unitMs = 45;
      uint32_t t = (elapsed % (34UL * unitMs)) / unitMs;
      uint16_t acc = 0;
      bool on = false;
      for (uint8_t i = 0; i < sizeof(kSos); ++i) {
        if (t < acc + kSos[i]) {
          on = ((i & 1) == 0);
          break;
        }
        acc += kSos[i];
      }
      if (on) r = 235;
      break;
    }
    default:
      break;
  }
}
#endif

#if CYD_HAS_LDR
uint32_t _lastLdr = 0;
float _ema = -1.0f;
bool _ldrHaveLevel = false;

void updateLdr() {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 4; ++i) sum += analogRead(CYD_LDR_PIN);
  uint16_t raw = (uint16_t)(sum / 4);
  _raw = raw;

  if (_ema < 0.0f) {
    _ema = (float)raw;
  } else {
    float d = (float)raw - _ema;
    float ad = d < 0 ? -d : d;
    float alpha = ad > 160.0f ? 0.35f : (ad > 45.0f ? 0.16f : 0.07f);
    _ema += d * alpha;
  }

  int v = (int)(_ema + 0.5f);
  const int kMin = CYD_AUTOBRIGHT_MIN;
  int target;
  if (v <= CYD_LDR_BRIGHT_RAW) {
    target = 255;
  } else if (v >= CYD_LDR_DARK_RAW) {
    target = kMin;
  } else {
    uint32_t num = (uint32_t)(CYD_LDR_DARK_RAW - v);
    uint32_t den = (uint32_t)(CYD_LDR_DARK_RAW - CYD_LDR_BRIGHT_RAW);
    uint32_t x = (num * 1024UL) / den;
    uint32_t s = (x * x * (3072UL - 2UL * x)) >> 20;
    int span = 255 - kMin;
    target = kMin + (int)((s * (uint32_t)span + 512UL) / 1024UL);
  }
  if (target > 255) target = 255;
  if (target < kMin) target = kMin;

  if (!_ldrHaveLevel) {
    _ldrLevel = (uint8_t)target;
    _ldrHaveLevel = true;
  } else {
    int diff = target - (int)_ldrLevel;
    if (diff >= 2 || diff <= -2) _ldrLevel = (uint8_t)target;
  }
}
#endif
}  // namespace

namespace board_io {

void init() {
  if (_inited) return;
  Preferences p;
  if (p.begin("cydset", true)) {
    _ledOn = p.getBool("led", true);
    _autoBright = CYD_HAS_LDR && p.getBool("autob", false);
    _ledScale = p.getUChar("ledbri", 255);
    p.end();
  }

#if CYD_HAS_RGB_LED
  ledcSetup(kChR, 1000, 8);
  ledcAttachPin(CYD_RGB_R_PIN, kChR);
  ledcSetup(kChG, 1000, 8);
  ledcAttachPin(CYD_RGB_G_PIN, kChG);
  ledcSetup(kChB, 1000, 8);
  ledcAttachPin(CYD_RGB_B_PIN, kChB);
  uint32_t now = millis();
  _modeStart = now;
  _curR = _curG = _curB = 0;
  _fadeActive = false;
  _bootActive = false;
  _bootPending = _ledOn;
  _errorActive = false;
  writeRgb(0, 0, 0);
#endif

#if CYD_HAS_LDR
  _lastLdr = millis();
  _ema = -1.0f;
  _ldrHaveLevel = false;
  updateLdr();
#endif

  _inited = true;
}

void tick() {
  if (!_inited) return;
#if CYD_HAS_RGB_LED || CYD_HAS_LDR
  uint32_t now = millis();
#endif

#if CYD_HAS_RGB_LED
  if (_bootPending) {
    _bootPending = false;
    if (_ledOn && _mode != BOARD_LED_ERROR) {
      _bootActive = true;
      _bootStart = now;
      _fadeFromR = _curR;
      _fadeFromG = _curG;
      _fadeFromB = _curB;
      _fadeStart = now;
      _fadeActive = true;
    }
  }
  if (_bootActive && (uint32_t)(now - _bootStart) >= kBootMs) {
    _bootActive = false;
    beginFade(now);
  }
  if (_errorActive && _mode == BOARD_LED_ERROR &&
      (uint32_t)(now - _errorStart) >= _errorDur) {
    _errorActive = false;
    _mode = BOARD_LED_IDLE;
    _modeStart = now;
    beginFade(now);
  }
  if (_mode == BOARD_LED_BOOT && !_bootActive &&
      (uint32_t)(now - _modeStart) >= kBootMs) {
    _mode = BOARD_LED_IDLE;
    _modeStart = now;
    beginFade(now);
  }

  uint8_t r = 0, g = 0, b = 0;
  uint8_t eff = _bootActive ? BOARD_LED_BOOT : _mode;
  if (_ledOn) {
    uint32_t elapsed = _bootActive ? (now - _bootStart) : (now - _modeStart);
    renderPattern(eff, elapsed, r, g, b);
  }

  if (!_ledOn) {
    r = g = b = 0;
    _fadeActive = false;
  } else if (_fadeActive) {
    uint32_t el = now - _fadeStart;
    if (el >= kFadeMs) {
      _fadeActive = false;
    } else {
      uint32_t p = (el * 1024UL) / kFadeMs;
      uint32_t s = (p * p * (3072UL - 2UL * p)) >> 20;
      int rr = _fadeFromR + ((int)r - (int)_fadeFromR) * (int)s / 1024;
      int gg = _fadeFromG + ((int)g - (int)_fadeFromG) * (int)s / 1024;
      int bb = _fadeFromB + ((int)b - (int)_fadeFromB) * (int)s / 1024;
      r = (uint8_t)(rr < 0 ? 0 : (rr > 255 ? 255 : rr));
      g = (uint8_t)(gg < 0 ? 0 : (gg > 255 ? 255 : gg));
      b = (uint8_t)(bb < 0 ? 0 : (bb > 255 ? 255 : bb));
    }
  }
  _curR = r;
  _curG = g;
  _curB = b;
  writeRgb(r, g, b);
#endif

#if CYD_HAS_LDR
  if ((uint32_t)(now - _lastLdr) >= 100) {
    _lastLdr = now;
    updateLdr();
  }
#endif
}

bool hasLed() { return CYD_HAS_RGB_LED != 0; }
bool hasLdr() { return CYD_HAS_LDR != 0; }

void setLedEnabled(bool on) {
#if CYD_HAS_RGB_LED
  bool wasOn = _ledOn;
#endif
  _ledOn = on;
  Preferences p;
  if (p.begin("cydset", false)) {
    p.putBool("led", on);
    p.end();
  }
#if CYD_HAS_RGB_LED
  if (!on) {
    _bootPending = false;
    _bootActive = false;
    _fadeActive = false;
    _curR = _curG = _curB = 0;
    if (_inited) writeRgb(0, 0, 0);
  } else if (!wasOn && _inited) {
    beginFade(millis());
  }
#endif
}

bool ledEnabled() { return _ledOn; }

void setLedMode(uint8_t mode) {
  _mode = mode;
#if CYD_HAS_RGB_LED
  uint32_t now = millis();
  _modeStart = now;
  _errorActive = false;
  if (mode == BOARD_LED_BOOT) {
    _bootPending = false;
    _bootActive = false;
  } else if (_bootActive) {
    _bootActive = false;
  }
  beginFade(now);
#endif
}

uint8_t ledMode() { return _mode; }

void flashError(uint16_t ms) {
#if CYD_HAS_RGB_LED
  _mode = BOARD_LED_ERROR;
  uint32_t now = millis();
  _bootPending = false;
  _bootActive = false;
  _errorActive = true;
  _errorStart = now;
  _errorDur = ms ? ms : 1;
  _modeStart = now;
  beginFade(now);
#else
  (void)ms;
  _mode = BOARD_LED_IDLE;
#endif
}

void setLedBrightness(uint8_t brightness) {
  _ledScale = brightness;
  Preferences p;
  if (p.begin("cydset", false)) {
    p.putUChar("ledbri", brightness);
    p.end();
  }
#if CYD_HAS_RGB_LED
  if (_inited) writeRgb(_curR, _curG, _curB);
#endif
}

uint8_t ledBrightness() { return _ledScale; }

void setAutoBright(bool on) {
  if (!CYD_HAS_LDR) on = false;
  _autoBright = on;
  Preferences p;
  if (p.begin("cydset", false)) {
    p.putBool("autob", on);
    p.end();
  }
}

bool autoBright() { return _autoBright; }

uint8_t ldrBrightness() { return _ldrLevel; }
uint16_t ldrRaw() { return _raw; }

}  // namespace board_io
