#pragma once

#include <stdint.h>

class UI;

namespace modules {
void smiley(UI &ui);
void wifiScan(UI &ui);
void bleScan(UI &ui);
void systemInfo(UI &ui);
void touchTest(UI &ui);
void colorTest(UI &ui);
void about(UI &ui);
void themePick(UI &ui);
void snake(UI &ui);
void orbit(UI &ui);
void matrix(UI &ui);
void sdFiles(UI &ui);
void bleKeyboard(UI &ui);
int homeArt(UI &ui, uint8_t pack);
uint8_t homeArtPack();
void artPick(UI &ui);
void pong(UI &ui);
void reaction(UI &ui);
void memory(UI &ui);
}
