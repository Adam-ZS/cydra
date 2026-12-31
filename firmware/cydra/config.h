#pragma once

// ---------------------------------------------------------------------------
// Cydra - shared configuration
// ---------------------------------------------------------------------------
// The TFT_eSPI driver/pin setup is injected as compiler flags in
// platformio.ini, so PlatformIO builds need no User_Setup.h edit. For
// Arduino IDE builds, install TFT_eSPI and mirror the -D flags from
// platformio.ini (driver, resolution, pins) in the library's User_Setup.h.
// ---------------------------------------------------------------------------

#define CYDRA_VERSION "0.4.0"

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
