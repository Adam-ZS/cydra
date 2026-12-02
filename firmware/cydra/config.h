#pragma once

// ---------------------------------------------------------------------------
// Cydra - shared configuration
// ---------------------------------------------------------------------------
// The TFT_eSPI driver/pin setup is injected as compiler flags in
// platformio.ini. For Arduino IDE builds, copy the matching User_Setup file
// from firmware/smiley/ into the TFT_eSPI library folder as User_Setup.h.
// ---------------------------------------------------------------------------

#define CYDRA_VERSION "0.2.1"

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

// --- UI palette (field terminal) ------------------------------------------
#define C_BG       0x0000
#define C_PANEL    0x0841
#define C_PANEL2   0x10A2
#define C_GREEN    0x07E0
#define C_GREEN_DIM 0x03E0
#define C_AMBER    0xFD20
#define C_CYAN     0x07FF
#define C_TEXT     0xEF7D
#define C_MUTED    0x6B4D
#define C_GOOD     0x07E0
#define C_BAD      0xF800

// Backwards-compatible names used across modules.
#define C_ACCENT   C_GREEN
#define C_ACCENT2  C_AMBER

// --- UI geometry -----------------------------------------------------------
#define HEADER_H 32
#define FOOTER_H 18
#define MENU_ROW_H 46
#define MENU_TOP 36
