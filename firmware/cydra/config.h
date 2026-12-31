#pragma once

// ---------------------------------------------------------------------------
// Cydra - shared configuration
// ---------------------------------------------------------------------------
// The TFT_eSPI driver/pin setup is injected as compiler flags in
// platformio.ini, so PlatformIO builds need no User_Setup.h edit. For
// Arduino IDE builds, install TFT_eSPI and mirror the -D flags from
// platformio.ini (driver, resolution, pins) in the library's User_Setup.h.
// ---------------------------------------------------------------------------

#define CYDRA_VERSION "0.5.0"

// --- Onboard extras, confirmed 2.8" CYD (ESP32-2432S028R) -----------------
// Only the 2.8" build (TFT backlight GPIO 21) shares this pinout. The 3.5"
// CYD has different wiring, so extras stay off there instead of guessing.
#if defined(TFT_BL) && (TFT_BL == 21)
#define CYD_HAS_RGB_LED 1
#define CYD_RGB_R_PIN 4
#define CYD_RGB_G_PIN 16
#define CYD_RGB_B_PIN 17
#define CYD_RGB_ACTIVE_LOW 1   // common anode: LOW = on
#define CYD_HAS_LDR 1
#define CYD_LDR_PIN 34
#else
#define CYD_HAS_RGB_LED 0
#define CYD_HAS_LDR 0
#endif

// Auto-brightness LDR endpoints (GPIO 34 is high in the dark on the CYD).
#define CYD_LDR_BRIGHT_RAW 200
#define CYD_LDR_DARK_RAW 3600
#define CYD_AUTOBRIGHT_MIN 40

// Idle screensaver: low backlight level and timeout choices (NVS index).
#define IDLE_DIM_LEVEL 24
#define IDLE_TIMEOUT_30S 30000UL
#define IDLE_TIMEOUT_1M 60000UL
#define IDLE_TIMEOUT_3M 180000UL

// --- Touch controller (XPT2046) - bit-banged on its own pins ---------------
#define TOUCH_CLK  25
#define TOUCH_MOSI 32
#define TOUCH_MISO 39
#define TOUCH_CS   33
#define TOUCH_IRQ  36
#define TOUCH_CAL_INSET 36   // corner targets sit this far inside the panel

// Fallback mapping used only when no calibration is stored in NVS.
// The on-device calibration wizard overrides this.
// The CYD's XPT2046 is mounted 90 degrees off from the LCD, so the raw Y
// channel drives screen X and raw X drives screen Y. With the old 0 here,
// every fallback touch was rotated and only the top-left tile hit.
#define TOUCH_FALLBACK_SWAP_XY  1
#define TOUCH_FALLBACK_INVERT_X 0
#define TOUCH_FALLBACK_INVERT_Y 0
#define TOUCH_FALLBACK_MIN 200
#define TOUCH_FALLBACK_MAX 3900

// --- UI palette ------------------------------------------------------------
// Runtime variables, not defines: theme.cpp swaps the whole set when the user
// picks a look on the SYSTEM > THEME screen. Every draw call keeps using these
// names, so nothing else in the firmware has to know a theme exists.
extern uint16_t C_BG;
extern uint16_t C_PANEL;
extern uint16_t C_PANEL2;
extern uint16_t C_GREEN;
extern uint16_t C_GREEN_DIM;
extern uint16_t C_AMBER;
extern uint16_t C_CYAN;
extern uint16_t C_TEXT;
extern uint16_t C_MUTED;
extern uint16_t C_GOOD;
extern uint16_t C_BAD;
extern uint16_t C_ACCENT;
extern uint16_t C_ACCENT2;

// --- UI geometry -----------------------------------------------------------
#define HEADER_H 32
#define FOOTER_H 18
#define MENU_ROW_H 46
#define MENU_TOP 36
