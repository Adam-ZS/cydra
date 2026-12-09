#pragma once
#include <stdint.h>

// Runtime look-and-feel. themeApply() rewrites the palette globals declared in
// config.h, so every screen that already draws with C_* picks the change up on
// its next redraw. Nothing here touches behaviour.
void themeInit();                  // load the saved look from NVS
uint8_t themeCount();
const char *themeName(uint8_t i);
uint8_t themeCurrent();
// 0 = classic card rows, 1 = flipper flat list. Set by the active theme.
uint8_t themeLayout();
bool themePenguin();
void themeApply(uint8_t i, bool persist);
// Fills out[0..10]: bg, panel, panel2, green, greenDim, amber, cyan, text,
// muted, good, bad. Lets a preview draw another theme without switching to it.
void themeColors(uint8_t i, uint16_t out[11]);
