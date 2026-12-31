#pragma once

#include <Arduino.h>

// Status colours for the confirmed 2.8" CYD RGB LED (active low, GPIO 4/16/17).
enum BoardLedMode : uint8_t {
  BOARD_LED_OFF = 0,
  BOARD_LED_IDLE,
  BOARD_LED_SCAN,
  BOARD_LED_PORTAL,
  BOARD_LED_ERROR,
  BOARD_LED_BOOT,  // transient rainbow fade
};

namespace board_io {
void init();  // loads NVS prefs, claims PWM/ADC
void tick();  // non-blocking LED animation + LDR sample; call often

bool hasLed();
bool hasLdr();

void setLedEnabled(bool on);
bool ledEnabled();
void setLedMode(uint8_t mode);
uint8_t ledMode();
void flashError(uint16_t ms = 1500);

void setLedBrightness(uint8_t brightness);  // global RGB scale, 0..255
uint8_t ledBrightness();

void setAutoBright(bool on);
bool autoBright();
uint8_t ldrBrightness();  // smoothed, mapped to display PWM range
uint16_t ldrRaw();
}
