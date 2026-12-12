#pragma once

#include <Arduino.h>
#include "config.h"

class TFT_eSPI;

// Home-screen art packs from the AdamCYD theme set. Each .hui file is
//   "HUI1" + uint16 frames
//   per frame: 256 x RGB565 palette, then 320*216 8-bit palette indices.
// The art is drawn as a 320x216 backdrop; the firmware keeps its own header
// strip and its own four buttons on top, so every Wi-Fi function survives.
namespace homart {

bool mount();                       // bring up the SD card on VSPI
void retry();                       // allow one new mount after a card swap
void unmount();
uint8_t count();                    // packs found on the card
const char *name(uint8_t i);
bool open(uint8_t i);               // validate header, keep the file open
void close();
bool active();
uint16_t frames();
bool draw(uint16_t f, TFT_eSPI &t, int x, int y);

}  // namespace homart
