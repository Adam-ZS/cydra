#include "homart.h"

#include <SD.h>
#include <SPI.h>
#include <TFT_eSPI.h>

namespace homart {
namespace {

constexpr uint16_t ART_W = 320;
constexpr uint16_t ART_H = 216;
constexpr uint32_t PAL_BYTES = 512;
constexpr uint32_t PIX_BYTES = (uint32_t)ART_W * ART_H;
constexpr uint32_t FRAME_BYTES = PAL_BYTES + PIX_BYTES;

const char *const NAMES[] = {"MATRIX GHOST", "ABYSS", "BLACKOUT",
                             "DEAD DROP", "SIGNAL ZERO"};

File gFile;
bool gMounted = false;
bool gTried = false;   // one mount attempt per boot keeps a dead card from
                       // stalling every trip back to HOME
bool gOpen = false;
uint16_t gFrames = 0;
uint8_t gIndex = 0;

uint8_t gMap[5];
uint8_t gMapCount = 0;
uint16_t gPal[256];
uint16_t gLine[ART_W * 8];

}  // namespace

bool mount() {
  if (gMounted) return true;
  if (gTried) return false;
  gTried = true;
#if defined(USE_HSPI_PORT)
  static SPIClass sdSPI(VSPI);      // display owns HSPI on the 2.8" board
#else
  static SPIClass sdSPI(HSPI);      // display owns VSPI on the 3.5" board
#endif
  sdSPI.begin(18, 19, 23, 5);
  gMounted = SD.begin(5, sdSPI, 10000000);
  return gMounted;
}

void retry() { gTried = false; gMapCount = 0; }

void unmount() {
  if (gOpen) close();
  gTried = true;
  if (!gMounted) return;
  SD.end();
  gMounted = false;
}

uint8_t count() {
  if (!mount()) return 0;
  if (gMapCount) return gMapCount;
  for (uint8_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
    char path[26];
    snprintf(path, sizeof(path), "/ui/theme%u.hui", i);
    if (SD.exists(path)) gMap[gMapCount++] = i;
  }
  return gMapCount;
}

const char *name(uint8_t i) {
  return i < count() ? NAMES[gMap[i]] : "ART";
}

bool open(uint8_t i) {
  close();
  if (!gMounted && !mount()) return false;
  if (i >= count()) return false;
  i = gMap[i];
  char path[26];
  snprintf(path, sizeof(path), "/ui/theme%u.hui", i);
  gFile = SD.open(path, FILE_READ);
  if (!gFile) return false;
  uint8_t hdr[6] = {0};
  if (gFile.read(hdr, 6) != 6 || memcmp(hdr, "HUI1", 4) != 0) {
    gFile.close();
    return false;
  }
  uint16_t n = (uint16_t)(hdr[4] | (hdr[5] << 8));
  if (n == 0 || n > 120 || gFile.size() != 6UL + (uint64_t)FRAME_BYTES * n) {
    gFile.close();
    return false;
  }
  gFrames = n;
  gIndex = i;
  gOpen = true;
  return true;
}

void close() {
  if (gFile) gFile.close();
  gOpen = false;
  gFrames = 0;
}

bool active() { return gOpen; }

uint16_t frames() { return gFrames; }

bool draw(uint16_t f, TFT_eSPI &t, int x, int y) {
  if (!gOpen || f >= gFrames) return false;
  uint64_t base = 6ULL + (uint64_t)FRAME_BYTES * f;
  if (!gFile.seek(base)) return false;
  if (gFile.read((uint8_t *)gPal, PAL_BYTES) != (int)PAL_BYTES) return false;

  static uint8_t idx[ART_W * 8];
  t.setSwapBytes(true);
  t.startWrite();
  for (uint16_t row = 0; row < ART_H; row += 8) {
    if (gFile.read(idx, sizeof(idx)) != (int)sizeof(idx)) {
      t.endWrite();
      t.setSwapBytes(false);
      return false;
    }
    for (uint16_t i = 0; i < ART_W * 8; i++) gLine[i] = gPal[idx[i]];
    t.pushImage(x, y + row, ART_W, 8, gLine);
    yield();
  }
  t.endWrite();
  t.setSwapBytes(false);
  return true;
}

}  // namespace homart
