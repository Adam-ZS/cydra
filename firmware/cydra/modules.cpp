#include "modules.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <NimBLEHIDDevice.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <strings.h>
#include <string>
#include <esp_chip_info.h>
#include <esp_system.h>
#include <esp_mac.h>
#include <esp_partition.h>
#include <nvs.h>
#include "config.h"
#include "theme.h"
#include "ui.h"
#include "webui.h"

#if defined(ST7796_DRIVER)
#define PANEL_NAME "3.5in ST7796 480x320"
#else
#define PANEL_NAME "2.8in ILI9341 320x240"
#endif

namespace {

void clipText(char *s, size_t maxChars) {
  size_t len = strlen(s);
  if (len <= maxChars) return;
  if (maxChars < 4) {
    s[0] = 0;
    return;
  }
  s[maxChars - 3] = '.';
  s[maxChars - 2] = '.';
  s[maxChars - 1] = 0;
}

// Truncate for proportional FONT2 (TFT_eSPI font 2), appending "..".
void fitFont2(TFT_eSPI &t, const char *in, char *out, size_t outSize,
              int maxPx) {
  if (outSize == 0) return;
  snprintf(out, outSize, "%s", in ? in : "");
  if (t.textWidth(out, 2) <= maxPx) return;
  char cand[128];
  size_t len = strlen(out);
  for (size_t keep = len; keep > 0;) {
    keep--;
    while (keep > 0 && ((uint8_t)out[keep] & 0xC0) == 0x80) keep--;
    if (keep + 3 > sizeof(cand)) continue;
    memcpy(cand, out, keep);
    cand[keep] = '.';
    cand[keep + 1] = '.';
    cand[keep + 2] = 0;
    if (t.textWidth(cand, 2) <= maxPx) {
      snprintf(out, outSize, "%s", cand);
      return;
    }
  }
  snprintf(out, outSize, "..");
}

void drawRow(TFT_eSPI &t, int x, int y, int w, int h, uint16_t bg) {
  t.fillRect(x, y, w, h, bg);
}

// Soft card: 1px drop lip, rounded face, thin border. Shared by list rows,
// result panels and picker cards so padding and soft edges stay consistent.
void softCard(TFT_eSPI &t, int x, int y, int w, int h, int r, uint16_t face,
              uint16_t edge, uint16_t lip) {
  t.fillRoundRect(x + 1, y + 2, w, h, r, lip);
  t.fillRoundRect(x, y, w, h, r, face);
  t.drawRoundRect(x, y, w, h, r, edge);
}

// Character wrap for detail overlays (GLCD font 1: 6 px per byte). Slices on
// byte boundaries, which is fine for UUID/hex/ASCII; the last allowed line
// ends in ".." when the source was cut short.
void drawWrapped(TFT_eSPI &t, const char *s, int x, int y, int maxChars,
                 int lines, int lineH, uint16_t fg, uint16_t bg) {
  if (!s || maxChars < 1 || lines < 1) return;
  if (maxChars > 70) maxChars = 70;
  int len = (int)strlen(s);
  int pos = 0;
  t.setTextColor(fg, bg);
  for (int l = 0; l < lines && pos < len; l++) {
    int n = len - pos;
    if (n > maxChars) n = maxChars;
    char tmp[80];
    memcpy(tmp, s + pos, n);
    tmp[n] = 0;
    if (l == lines - 1 && pos + n < len && n >= 2) {
      tmp[n - 2] = '.';
      tmp[n - 1] = '.';
    }
    t.drawString(tmp, x, y + l * lineH, 1);
    pos += n;
  }
}

const char *bleAddrTypeName(uint8_t t) {
  switch (t) {
    case 0: return "PUBLIC";
    case 1: return "RANDOM";
    case 2: return "PUBLIC_ID";
    case 3: return "RANDOM_ID";
    default: return "OTHER";
  }
}

// Bounded UUID list ("u1, u2..") for the detail overlay.
void bleFormatUUIDs(NimBLEAdvertisedDevice *dev, char *out, size_t cap) {
  if (cap == 0) return;
  out[0] = 0;
  uint8_t cnt = dev->getServiceUUIDCount();
  if (cnt == 0) {
    snprintf(out, cap, "none");
    return;
  }
  size_t pos = 0;
  bool cut = cnt > 4;
  for (uint8_t i = 0; i < cnt && i < 4; i++) {
    std::string u = dev->getServiceUUID(i).toString();
    size_t need = u.size() + (pos ? 2 : 0);
    if (pos + need + 3 > cap) {
      cut = true;
      break;
    }
    if (pos) {
      out[pos++] = ',';
      out[pos++] = ' ';
    }
    memcpy(out + pos, u.c_str(), u.size());
    pos += u.size();
    out[pos] = 0;
  }
  if (pos == 0) {
    snprintf(out, cap, "..");
  } else if (cut && pos + 3 <= cap) {
    out[pos++] = '.';
    out[pos++] = '.';
    out[pos] = 0;
  }
}

// Bounded manufacturer-data hex (first set, up to 10 bytes incl. company ID).
void bleFormatMfr(NimBLEAdvertisedDevice *dev, char *out, size_t cap) {
  if (cap == 0) return;
  out[0] = 0;
  if (dev->getManufacturerDataCount() == 0) return;
  std::string md = dev->getManufacturerData(0);
  if (md.empty()) return;
  size_t n = md.size() > 10 ? 10 : md.size();
  int pos = 0;
  for (size_t i = 0; i < n; i++)
    pos += snprintf(out + pos, cap - pos, "%02X", (uint8_t)md[i]);
  if (md.size() > n && pos + 3 <= (int)cap) {
    out[pos++] = '.';
    out[pos++] = '.';
    out[pos] = 0;
  }
}

// BLE scan sink: NimBLE reports results on its host task, so the table is
// guarded and the UI thread only reads a snapshot.
struct BleRow {
  char name[28];
  char addr[20];
  char uuids[48];   // bounded service UUID list, "none" when empty
  char mfr[24];     // bounded manufacturer data hex, empty when absent
  int rssi;
  uint8_t addrType;
  bool used;
};
BleRow gBleRows[32];
portMUX_TYPE gBleRowsMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t gBleRowsGen = 0;

class BleScanSink : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice *dev) override {
    if (!dev) return;
    bool named = dev->haveName();
    char name[28], addr[20], uuids[48], mfr[24];
    snprintf(name, sizeof(name), "%s", named ? dev->getName().c_str() : "(no name)");
    snprintf(addr, sizeof(addr), "%s", dev->getAddress().toString().c_str());
    bleFormatUUIDs(dev, uuids, sizeof(uuids));
    bleFormatMfr(dev, mfr, sizeof(mfr));
    uint8_t atype = dev->getAddressType();
    int rssi = dev->getRSSI();
    if (rssi > 127) rssi = 127;
    if (rssi < -128) rssi = -128;
    portENTER_CRITICAL(&gBleRowsMux);
    int slot = -1;
    for (int i = 0; i < 32; i++) {
      if (gBleRows[i].used) {
        if (strcmp(gBleRows[i].addr, addr) == 0) { slot = i; break; }
      } else if (slot < 0) {
        slot = i;
      }
    }
    if (slot >= 0) {
      if (!gBleRows[slot].used) {
        gBleRows[slot].used = true;
        snprintf(gBleRows[slot].name, sizeof(gBleRows[slot].name), "%s", name);
        snprintf(gBleRows[slot].addr, sizeof(gBleRows[slot].addr), "%s", addr);
      } else if (named && strcmp(gBleRows[slot].name, "(no name)") == 0) {
        snprintf(gBleRows[slot].name, sizeof(gBleRows[slot].name), "%s", name);
      }
      memcpy(gBleRows[slot].uuids, uuids, sizeof(uuids));
      memcpy(gBleRows[slot].mfr, mfr, sizeof(mfr));
      gBleRows[slot].addrType = atype;
      gBleRows[slot].rssi = rssi;
      gBleRowsGen++;
    }
    portEXIT_CRITICAL(&gBleRowsMux);
  }
};

// BLE spam payloads: raw AD structures (len, type, data...).
// Apple proximity pairing: 1E FF 4C 00 07 19 + prefix + model BE + 55 +
// batt + charge + lid + colour + 00 + 16 varying bytes.
static const uint8_t kAdvAppleHead[6] = {0x1E, 0xFF, 0x4C, 0x00, 0x07, 0x19};
static const uint8_t kAppleModels[][2] = {{0x0A, 0x20},   // AirPods Max
                                          {0x0F, 0x20},   // AirPods 2
                                          {0x02, 0x20},   // AirPods
                                          {0x0E, 0x20}};  // AirPods Pro
static const uint8_t kApplePrefixes[] = {0x07, 0x01, 0x05};  // new/paired/AirTag
// Fast Pair model IDs (3 bytes, MSB first) advertised in service data 0xFE2C.
static const uint8_t kFastPairModels[][3] = {
    {0xCD, 0x82, 0x56},  // Bose NC 700
    {0xF5, 0x24, 0x94},  // JBL Buds Pro
    {0x92, 0xBB, 0xBD},  // Pixel Buds
    {0x71, 0x8F, 0xA4}}; // JBL Live 300TWS
// Samsung Easy Setup (mfr 0x0075): Buds body (31 B) and Watch body (15 B).
static const uint8_t kSamsungBuds[31] = {
    0x1B, 0xFF, 0x75, 0x00, 0x42, 0x09, 0x81, 0x02, 0x14, 0x15, 0x03,
    0x21, 0x01, 0x09, 0x00, 0x00, 0x01, 0x00, 0x06, 0x3C, 0x94, 0x8E,
    0x00, 0x00, 0x00, 0x00, 0xC7, 0x00, 0x10, 0xFF, 0x75};
static const uint32_t kSamsungBudsModels[] = {0xEE7A0C, 0x39EA48, 0xA7C62C,
                                              0xEAAA17, 0xD30704, 0x859608};
static const uint8_t kSamsungWatch[15] = {
    0x0E, 0xFF, 0x75, 0x00, 0x01, 0x00, 0x02, 0x00,
    0x01, 0x01, 0xFF, 0x00, 0x00, 0x43, 0x1A};
static const uint8_t kSamsungWatchModels[] = {0x1A, 0x04, 0x07, 0x11, 0x1B};
// Swift Pair: [len=6+n, FF, 06, 00, 03, 00, 80, name...].
static const char kSpamName[] = "CYDRA";

// After a header/BOOT exit, wait briefly for the finger and the BOOT pad to
// lift so the menu underneath does not read the same press as a second back.
void settleExit(UI &ui) {
  ui.waitRelease(400);
  uint32_t t0 = millis();
  while (digitalRead(0) == LOW && millis() - t0 < 400) delay(5);
}

// Module-owned loops must poll the screensaver every pass. When it owns the
// panel, skip drawing and input (callers keep their background work alive).
bool ssActive(UI &ui, uint32_t ms = 8) {
  if (!ui.screensaverTick()) return false;
  delay(ms);
  return true;
}

// One-shot wake signal plus a bounded drain of the finger that woke the
// saver, so raw read() loops cannot replay the wake tap as a game/key press.
bool ssJustWoke(UI &ui) {
  if (!ui.screensaverJustWoke()) return false;
  ui.waitRelease(500);
  ui.touch().clearLatch();
  return true;
}

// Blocking tap wrapper on the shared UI::waitTap path. Returns BACK for
// header X/BOOT, TAP for a real tap; a screensaver wake repaints and re-arms.
enum { SS_WAIT_BACK = 0, SS_WAIT_TAP = 1 };

template <typename F>
int ssWaitTapDraw(UI &ui, int &x, int &y, bool allowBoot, F redraw) {
  for (;;) {
    int tx = 0, ty = 0;
    if (ui.waitTap(tx, ty, allowBoot)) {
      x = tx;
      y = ty;
      return ui.isBack(tx, ty) ? SS_WAIT_BACK : SS_WAIT_TAP;
    }
    if (ui.screensaverJustWoke()) {
      ui.touch().clearLatch();
      redraw();
      continue;
    }
    return SS_WAIT_BACK;
  }
}

const char *wifiAuthName(wifi_auth_mode_t a) {
  switch (a) {
    case WIFI_AUTH_OPEN: return "OPEN (no encryption)";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA-PSK";
    case WIFI_AUTH_WPA2_PSK: return "WPA2-PSK";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2-PSK";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-Enterprise";
    case WIFI_AUTH_WPA3_PSK: return "WPA3-PSK";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3-PSK";
    case WIFI_AUTH_WAPI_PSK: return "WAPI-PSK";
    default: return "UNKNOWN";
  }
}

}  // namespace

namespace modules {

void smiley(UI &ui) {
  ui.smiley(8000);
}

void wifiScan(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int GUT = UI_GUTTER;
  const bool bigW = W >= 400;
  const int padW = bigW ? 14 : 10;
  const int rx = bigW ? 8 : 6, rw = W - GUT - 2 * rx;

  auto radioOff = [&]() {
    WiFi.setAutoReconnect(true);
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
  };

  auto drawScanning = [&]() {
    ui.paintBackground();
    ui.header("WI-FI SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Scanning 2.4 GHz...", 12, 48, 2);
  };

  while (true) {
    while (ssActive(ui)) {}
    (void)ssJustWoke(ui);
    drawScanning();

    // Clean STA start: clear stale scan state, never erase saved config.
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.mode(WIFI_STA);
    delay(150);
    WiFi.disconnect(false, false);   // no radio-off, keep saved credentials
    delay(80);
    WiFi.scanDelete();

    // Full radio reset between attempts: scanDelete alone does not stop an
    // in-flight scan or clear the WIFI_SCANNING_BIT.
    auto radioReset = [&]() {
      esp_wifi_scan_stop();
      WiFi.scanDelete();
      WiFi.mode(WIFI_OFF);
      delay(150);
      WiFi.mode(WIFI_STA);
      delay(150);
    };

    int found = WIFI_SCAN_FAILED;
    // Blocking scan is the primary path: the async scan fails reliably on this
    // radio (scanComplete=-2). The UI text stays static while the sweep runs.
    for (int attempt = 1; attempt <= 2; attempt++) {
      while (ssActive(ui)) {}
      if (ssJustWoke(ui)) drawScanning();
      if (ui.exitRequested(false)) {
        radioOff();
        settleExit(ui);
        return;
      }
      if (attempt > 1) {
        Serial.printf("[SCAN] retry %d/2 (wifi status=%d)\n", attempt,
                      (int)WiFi.status());
        radioReset();
      }
      WiFi.scanDelete();
      Serial.printf("[SCAN] blocking attempt %d (wifi status=%d)\n", attempt,
                    (int)WiFi.status());
      found = WiFi.scanNetworks(false, true);
      if (found >= 0) break;
      Serial.printf("[SCAN] blocking attempt %d failed (%d) status=%d\n",
                    attempt, found, (int)WiFi.status());
      found = WIFI_SCAN_FAILED;
      WiFi.scanDelete();
      if (attempt < 2) delay(200);
    }
    if (found < 0) WiFi.scanDelete();

    while (ssActive(ui)) {}
    if (ssJustWoke(ui)) drawScanning();
    if (ui.exitRequested(false)) {
      radioOff();
      settleExit(ui);
      return;
    }

    int order[64];
    int n = found > 64 ? 64 : (found < 0 ? 0 : found);
    for (int i = 0; i < n; i++) order[i] = i;
    for (int i = 0; i < n; i++) {
      for (int j = i + 1; j < n; j++) {
        if (WiFi.RSSI(order[j]) > WiFi.RSSI(order[i])) {
          int tmp = order[i];
          order[i] = order[j];
          order[j] = tmp;
        }
      }
    }

    const int top = 56;
    const int rowH = bigW ? 32 : 26;
    const int rgap = bigW ? 6 : 5;
    const int bottomLim = H - FOOTER_H - 4;
    int rows = (bottomLim - top + rgap) / (rowH + rgap);
    if (rows < 1) rows = 1;
    const int gridH = rows * rowH + (rows - 1) * rgap;
    const int y0 = top + (bottomLim - top - gridH) / 2;
    const uint16_t lipW = ui.shade(C_BG, -26);
    int first = 0;

    auto drawPage = [&]() {
      t.fillRect(0, top - 2, W, bottomLim - top + 4, C_BG);
      t.setTextSize(1);
      for (int i = first; i < n && i < first + rows; i++) {
        int idx = order[i];
        int y = y0 + (i - first) * (rowH + rgap);
        String ssid = WiFi.SSID(idx);
        if (ssid.length() == 0) ssid = "<hidden>";
        if (WiFi.encryptionType(idx) != WIFI_AUTH_OPEN) ssid += " *";
        int rssi = WiFi.RSSI(idx);
        char right[20];
        snprintf(right, sizeof(right), "ch%d %d", (int)WiFi.channel(idx), rssi);
        // Measure the right label in the font actually drawn (FONT2) and give
        // the SSID every remaining pixel minus inner padding and a gap.
        int rightW = t.textWidth(right, 2);
        int leftMax = rw - padW * 2 - rightW - 8;
        if (leftMax < 24) leftMax = 24;
        char left[64];
        fitFont2(t, ssid.c_str(), left, sizeof(left), leftMax);
        softCard(t, rx, y, rw, rowH, 6, C_PANEL, C_GREEN_DIM, lipW);
        int ty = y + (rowH - 16) / 2;
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, C_PANEL);
        t.drawString(left, rx + padW, ty, 2);
        uint16_t rc = rssi > -60 ? C_GOOD : (rssi > -75 ? C_ACCENT : C_BAD);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(rc, C_PANEL);
        t.drawString(right, rx + rw - padW, ty, 2);
      }
      t.setTextDatum(TL_DATUM);
      if (n > rows) {
        int cxg = W - GUT / 2;
        int gBot = y0 + gridH;
        int trackY = y0 + 10, trackH = gridH - 20;
        t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
        int knobH = trackH * rows / n;
        if (knobH < 10) knobH = 10;
        int span = n - rows;
        int knobY = trackY + (span > 0 ? (trackH - knobH) * first / span : 0);
        t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
        t.fillTriangle(cxg - 5, y0 + 9, cxg + 5, y0 + 9, cxg, y0 + 1, C_AMBER);
        t.fillTriangle(cxg - 5, gBot - 9, cxg + 5, gBot - 9, cxg, gBot - 1,
                       C_AMBER);
      }
    };

    auto drawList = [&]() {
      ui.paintBackground();
      ui.header("WI-FI SCAN");
      t.setTextDatum(TL_DATUM);
      t.fillRoundRect(rx, 39, 4, 15, 2, found < 0 ? C_BAD : C_AMBER);
      t.setTextColor(found < 0 ? C_BAD : C_ACCENT, C_BG);
      char line[48];
      if (found < 0) {
        Serial.printf("[SCAN] failed after retries (%d) status=%d\n", found,
                      (int)WiFi.status());
        snprintf(line, sizeof(line), "Scan failed");
      } else if (found > 64) {
        snprintf(line, sizeof(line), "64+ networks found");
      } else {
        snprintf(line, sizeof(line), "%d networks found", found);
      }
      t.drawString(line, rx + 12, 38, 2);
      if (found < 0 || n <= 0) {
        const bool bad = found < 0;
        int cy = y0, chh = 84;
        softCard(t, rx, cy, rw, chh, 8, C_PANEL, bad ? C_BAD : C_GREEN_DIM, lipW);
        t.fillRoundRect(rx + padW, cy + 14, 4, 22, 2, bad ? C_BAD : C_AMBER);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(bad ? C_BAD : C_TEXT, C_PANEL);
        t.drawString(bad ? "Scan failed" : "Nothing in range", rx + padW + 12,
                     cy + 14, 2);
        char fitH[72];
        ui.textFit(bad ? "Radio did not answer. Tap to retry."
                       : "No 2.4 GHz networks heard. Tap to rescan.",
                   fitH, sizeof(fitH), rw - padW * 2 - 12, 1);
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString(fitH, rx + padW + 12, cy + 38, 1);
        ui.pill(rx + padW + 12, cy + 54, 108, 18,
                bad ? "TAP = RETRY" : "TAP = RESCAN", C_BG,
                bad ? C_BAD : C_AMBER);
      } else {
        drawPage();
      }
      ui.footer("HOLD ROW=INFO  TAP=RESCAN  SIDE=PAGE  X=BACK");
    };

    // Row detail overlay: full SSID, BSSID, channel, auth, RSSI, band. Any
    // tap (or X / BOOT) closes it and hands back to the list.
    auto showDetail = [&](int idx) {
      String ssid = WiFi.SSID(idx);
      if (ssid.length() == 0) ssid = "(hidden)";
      char bssid[24];
      snprintf(bssid, sizeof(bssid), "%s", WiFi.BSSIDstr(idx).c_str());
      int ch = WiFi.channel(idx);
      wifi_auth_mode_t auth = WiFi.encryptionType(idx);
      const char *aname = wifiAuthName(auth);
      int rssi = WiFi.RSSI(idx);
      char chbuf[32];
      if (ch >= 1 && ch <= 13)
        snprintf(chbuf, sizeof(chbuf), "ch %d  (%d MHz)", ch, 2407 + ch * 5);
      else if (ch == 14)
        snprintf(chbuf, sizeof(chbuf), "ch 14  (2484 MHz)");
      else
        snprintf(chbuf, sizeof(chbuf), "ch %d", ch);
      char rbuf[32];
      const char *q = rssi > -60 ? "good" : (rssi > -75 ? "fair" : "weak");
      snprintf(rbuf, sizeof(rbuf), "%d dBm  (%s)", rssi, q);
      uint16_t rc = rssi > -60 ? C_GOOD : (rssi > -75 ? C_ACCENT : C_BAD);

      auto drawDetail = [&]() {
        ui.paintBackground();
        ui.header("NETWORK", true);
        const int dTop = 38, dBot = H - FOOTER_H - 4;
        const int innerW = rw - padW * 2;
        softCard(t, rx, dTop, rw, 42, 8, C_PANEL, C_GREEN_DIM, lipW);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString("SSID", rx + padW, dTop + 5, 1);
        if (t.textWidth(ssid.c_str(), 2) <= innerW) {
          t.setTextColor(C_TEXT, C_PANEL);
          t.drawString(ssid, rx + padW, dTop + 17, 2);
        } else {
          char sf[80];
          ui.textFit(ssid.c_str(), sf, sizeof(sf), innerW, 1);
          t.setTextColor(C_TEXT, C_PANEL);
          t.drawString(sf, rx + padW, dTop + 20, 1);
        }
        const int rowsTop = dTop + 46;
        const int rpitch = (dBot - rowsTop) / 5;
        const int rh = rpitch - 4;
        const int lw = 60;
        const int vx = rx + padW + lw;
        const int vw = rw - padW * 2 - lw;
        const char *labels[5] = {"BSSID", "CHANNEL", "AUTH", "RSSI", "BAND"};
        const char *vals[5] = {bssid, chbuf, aname, rbuf,
                               "2.4 GHz (20 MHz), ch 1-13"};
        const uint16_t vcols[5] = {C_TEXT, C_TEXT,
                                   auth == WIFI_AUTH_OPEN ? C_AMBER : C_TEXT, rc,
                                   C_TEXT};
        for (int i = 0; i < 5; i++) {
          int y = rowsTop + i * rpitch;
          softCard(t, rx, y, rw, rh, 6, C_PANEL, C_GREEN_DIM, lipW);
          uint8_t vsz = 1;
          if (rh >= 26 && t.textWidth(vals[i], 2) <= vw) vsz = 2;
          char fitv[48];
          if (vsz == 2) snprintf(fitv, sizeof(fitv), "%s", vals[i]);
          else ui.textFit(vals[i], fitv, sizeof(fitv), vw, 1);
          t.setTextDatum(TL_DATUM);
          t.setTextColor(C_MUTED, C_PANEL);
          t.drawString(labels[i], rx + padW, y + (rh - 8) / 2, 1);
          t.setTextColor(vcols[i], C_PANEL);
          t.drawString(fitv, vx, y + (rh - 8 * vsz) / 2, vsz);
        }
        ui.footer("TAP / X = CLOSE");
      };
      drawDetail();
      int tx = 0, ty = 0;
      ssWaitTapDraw(ui, tx, ty, true, drawDetail);
    };

    drawList();

    bool rescan = false;
    bool wasDown = false, lpDone = false;
    int lastX = -1, lastY = -1;
    while (!rescan) {
      if (ssActive(ui)) continue;
      if (ssJustWoke(ui)) {
        drawList();
        wasDown = false;
        lpDone = false;
        lastX = -1;
        lastY = -1;
        ui.touch().clearLatch();
        continue;
      }
      if (ui.exitRequested(false)) {
        radioOff();
        settleExit(ui);
        return;
      }
      if (ui.touch().longPress(650, 14)) {
        const TouchStats &st = ui.touch().stats();
        int px = st.lastX, py = st.lastY;
        int hit = -1;
        if (px >= rx && px < rx + rw && py >= y0 && py < y0 + gridH) {
          int rel = py - y0;
          int row = rel / (rowH + rgap);
          int inRow = rel - row * (rowH + rgap);
          if (row >= 0 && row < rows && inRow < rowH && first + row < n)
            hit = order[first + row];
        }
        lpDone = true;
        lastX = -1;
        lastY = -1;
        ui.touch().clearLatch();
        ui.waitRelease(600);
        if (hit >= 0) {
          showDetail(hit);
          drawList();
        }
        wasDown = false;
        continue;
      }
      int x = 0, y = 0;
      bool down = ui.touch().read(x, y);
      if (down) {
        if (!wasDown) lpDone = false;
        lastX = x;
        lastY = y;
        wasDown = true;
      } else if (wasDown) {
        wasDown = false;
        if (!lpDone) {
          if (n > rows && lastX >= W - GUT && lastY >= top - 4 &&
              lastY < H - FOOTER_H) {
            first = (first + rows >= n) ? 0 : first + rows;
            drawPage();
          } else if (lastY >= HEADER_H + 8) {
            rescan = true;
          }
        }
        lastX = -1;
        lastY = -1;
      }
      delay(8);
    }
    if (rescan) ui.waitRelease(1200);
    radioOff();
  }
}

void bleScan(UI &ui) {
  ui.screensaverReset();
  if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("cydra");

  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int GUT = UI_GUTTER;
  const bool big = W >= 400;
  const int pad = big ? 14 : 10;
  const int rx = big ? 8 : 6, rw = W - GUT - 2 * rx;
  const int top = 56;
  const int rowH = 32, rgap = big ? 6 : 5;
  const int bottomLim = H - FOOTER_H - 4;
  int rowsVisible = (bottomLim - top + rgap) / (rowH + rgap);
  if (rowsVisible < 1) rowsVisible = 1;
  const int gridH = rowsVisible * rowH + (rowsVisible - 1) * rgap;
  const int y0 = top + (bottomLim - top - gridH) / 2;
  const uint16_t lipB = ui.shade(C_BG, -26);

  NimBLEScan *scan = NimBLEDevice::getScan();
  static BleScanSink sink;
  portENTER_CRITICAL(&gBleRowsMux);
  for (int i = 0; i < 32; i++) gBleRows[i].used = false;
  gBleRowsGen = 0;
  portEXIT_CRITICAL(&gBleRowsMux);
  scan->setAdvertisedDeviceCallbacks(&sink, true);
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(99);
  scan->setMaxResults(0);
  scan->clearResults();
  // Continuous non-blocking scan: results stream in via the sink, so header
  // X / BOOT and side-rail paging stay live the whole time.
  bool scanning = scan->start(0, nullptr, false);

  struct Row {
    char name[28];
    char addr[20];
    int rssi;
    uint8_t slot;   // index into gBleRows, for the detail overlay
  };
  Row rows[32];
  int m = 0;
  int first = 0;

  auto snapshot = [&]() {
    portENTER_CRITICAL(&gBleRowsMux);
    m = 0;
    for (int i = 0; i < 32; i++) {
      if (!gBleRows[i].used) continue;
      snprintf(rows[m].name, sizeof(rows[m].name), "%s", gBleRows[i].name);
      snprintf(rows[m].addr, sizeof(rows[m].addr), "%s", gBleRows[i].addr);
      rows[m].rssi = gBleRows[i].rssi;
      rows[m].slot = (uint8_t)i;
      m++;
    }
    portEXIT_CRITICAL(&gBleRowsMux);
    for (int i = 0; i < m; i++) {
      for (int j = i + 1; j < m; j++) {
        if (rows[j].rssi > rows[i].rssi) {
          Row tmp = rows[i];
          rows[i] = rows[j];
          rows[j] = tmp;
        }
      }
    }
    if (first > 0 && first >= m) first = 0;
  };

  auto drawStatus = [&]() {
    t.fillRect(0, 34, W, 22, C_BG);
    t.fillRoundRect(rx, 39, 4, 15, 2, C_AMBER);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_ACCENT, C_BG);
    char head[40];
    snprintf(head, sizeof(head), "%d devices", m);
    t.drawString(head, rx + 12, 38, 2);
  };

  auto drawPage = [&]() {
    t.fillRect(0, top - 2, W, bottomLim - top + 4, C_BG);
    if (m == 0) {
      int cy = y0, chh = 76;
      softCard(t, rx, cy, rw, chh, 8, C_PANEL, C_GREEN_DIM, lipB);
      t.fillRoundRect(rx + pad, cy + 14, 4, 22, 2, C_AMBER);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString(scanning ? "Listening..." : "Scan unavailable.",
                   rx + pad + 12, cy + 14, 2);
      char fitH[64];
      ui.textFit(scanning ? "BLE advertisements stream in live."
                          : "Radio did not start. Exit and retry.",
                 fitH, sizeof(fitH), rw - pad * 2 - 12, 1);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString(fitH, rx + pad + 12, cy + 40, 1);
      t.setTextDatum(TL_DATUM);
      return;
    }
    for (int i = first; i < m && i < first + rowsVisible; i++) {
      int y = y0 + (i - first) * (rowH + rgap);
      softCard(t, rx, y, rw, rowH, 6, C_PANEL, C_GREEN_DIM, lipB);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, C_PANEL);
      char nm[40];
      ui.textFit(rows[i].name, nm, sizeof(nm), rw - pad * 2 - 48, 2);
      t.drawString(nm, rx + pad, y + 3, 2);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString(rows[i].addr, rx + pad, y + 20, 1);

      t.setTextDatum(TR_DATUM);
      uint16_t rc = rows[i].rssi > -60 ? C_GOOD : (rows[i].rssi > -80 ? C_ACCENT : C_BAD);
      t.setTextColor(rc, C_PANEL);
      char rbuf[12];
      snprintf(rbuf, sizeof(rbuf), "%d", rows[i].rssi);
      t.drawString(rbuf, rx + rw - pad, y + 3, 2);
    }
    t.setTextDatum(TL_DATUM);
    if (m > rowsVisible) {
      int cxg = W - GUT / 2;
      int gBot = y0 + gridH;
      int trackY = y0 + 10, trackH = gridH - 20;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * rowsVisible / m;
      if (knobH < 10) knobH = 10;
      int span = m - rowsVisible;
      int knobY = trackY + (span > 0 ? (trackH - knobH) * first / span : 0);
      t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
      t.fillTriangle(cxg - 5, y0 + 9, cxg + 5, y0 + 9, cxg, y0 + 1, C_AMBER);
      t.fillTriangle(cxg - 5, gBot - 9, cxg + 5, gBot - 9, cxg, gBot - 1,
                     C_AMBER);
    }
  };

  auto drawScreen = [&]() {
    ui.paintBackground();
    ui.header("BLE SCAN");
    ui.footer(scanning ? "TAP ROW=INFO  SIDE=PAGE  X/BOOT=EXIT"
                       : "SCAN FAILED   X / BOOT = EXIT");
    drawStatus();
    drawPage();
  };

  // Device detail overlay: name, address + type, RSSI, service UUIDs and
  // manufacturer data hex. Snapshot the BleRow under the lock, then any tap
  // (or X / BOOT) closes it and the live scan picks back up.
  auto showDetail = [&](int slot) {
    BleRow d;
    bool ok = false;
    portENTER_CRITICAL(&gBleRowsMux);
    if (slot >= 0 && slot < 32 && gBleRows[slot].used) {
      d = gBleRows[slot];
      ok = true;
    }
    portEXIT_CRITICAL(&gBleRowsMux);
    if (!ok) return;
    auto drawDetail = [&]() {
      ui.paintBackground();
      ui.header("BLE DEVICE", true);
      const int dTop = 38;
      const int innerW = rw - pad * 2;
      const int nameH = 40;
      softCard(t, rx, dTop, rw, nameH, 8, C_PANEL, C_GREEN_DIM, lipB);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString("NAME", rx + pad, dTop + 5, 1);
      if (t.textWidth(d.name, 2) <= innerW) {
        t.setTextColor(C_TEXT, C_PANEL);
        t.drawString(d.name, rx + pad, dTop + 16, 2);
      } else {
        char sf[40];
        ui.textFit(d.name, sf, sizeof(sf), innerW, 1);
        t.setTextColor(C_TEXT, C_PANEL);
        t.drawString(sf, rx + pad, dTop + 20, 1);
      }
      const int lw = 64;
      const int vx = rx + pad + lw;
      const int vw = rw - pad * 2 - lw;
      char addrLine[48];
      snprintf(addrLine, sizeof(addrLine), "%s  %s", d.addr,
               bleAddrTypeName(d.addrType));
      char rssiLine[32];
      const char *q = d.rssi > -60 ? "good" : (d.rssi > -80 ? "fair" : "weak");
      snprintf(rssiLine, sizeof(rssiLine), "%d dBm  (%s)", d.rssi, q);
      uint16_t rc = d.rssi > -60 ? C_GOOD : (d.rssi > -80 ? C_ACCENT : C_BAD);
      auto drow = [&](int ry, int rrh, const char *label, const char *val,
                      uint16_t vc) {
        softCard(t, rx, ry, rw, rrh, 5, C_PANEL, C_GREEN_DIM, lipB);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString(label, rx + pad, ry + (rrh - 8) / 2, 1);
        char fitv[52];
        ui.textFit(val, fitv, sizeof(fitv), vw, 1);
        t.setTextColor(vc, C_PANEL);
        t.drawString(fitv, vx, ry + (rrh - 8) / 2, 1);
      };
      int y = dTop + nameH + 4;
      drow(y, 20, "ADDRESS", addrLine, C_TEXT);
      y += 22;
      drow(y, 20, "RSSI", rssiLine, rc);
      y += 24;
      const int cardH = 40;
      softCard(t, rx, y, rw, cardH, 6, C_PANEL, C_GREEN_DIM, lipB);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString("SERVICE UUIDs", rx + pad, y + 4, 1);
      drawWrapped(t, d.uuids[0] ? d.uuids : "none", rx + pad, y + 15,
                  innerW / 6, 2, 11, C_TEXT, C_PANEL);
      y += cardH + 4;
      softCard(t, rx, y, rw, cardH, 6, C_PANEL, C_GREEN_DIM, lipB);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString("MANUFACTURER DATA (hex)", rx + pad, y + 4, 1);
      drawWrapped(t, d.mfr[0] ? d.mfr : "none", rx + pad, y + 15, innerW / 6, 2,
                  11, C_AMBER, C_PANEL);
      ui.footer("TAP / X = CLOSE");
    };
    drawDetail();
    int tx = 0, ty = 0;
    ssWaitTapDraw(ui, tx, ty, true, drawDetail);
  };

  snapshot();
  drawScreen();
  uint32_t lastGen = gBleRowsGen;
  uint32_t lastPoll = 0;
  int lastX = -1, lastY = -1;
  bool wasDown = false;

  for (;;) {
    if (ssActive(ui)) continue;   // scan callbacks keep filling gBleRows
    if (ssJustWoke(ui)) {
      snapshot();
      drawScreen();
      lastGen = gBleRowsGen;
      lastPoll = millis();
      ui.touch().clearLatch();
      wasDown = false;
      lastX = -1;
      lastY = -1;
      continue;
    }
    if (ui.exitRequested(false)) break;
    int x = 0, y = 0;
    bool down = ui.touch().read(x, y);
    if (down) {
      lastX = x;
      lastY = y;
      wasDown = true;
    } else if (wasDown) {
      wasDown = false;
      if (m > rowsVisible && lastX >= W - GUT && lastY >= top - 4 &&
          lastY < H - FOOTER_H) {
        first = (first + rowsVisible >= m) ? 0 : first + rowsVisible;
        snapshot();
        drawStatus();
        drawPage();
      } else if (lastX >= rx && lastX < rx + rw && lastY >= y0 &&
                 lastY < y0 + gridH) {
        int rel = lastY - y0;
        int row = rel / (rowH + rgap);
        int inRow = rel - row * (rowH + rgap);
        if (row >= 0 && row < rowsVisible && inRow < rowH && first + row < m) {
          int slot = rows[first + row].slot;
          showDetail(slot);
          snapshot();
          lastGen = gBleRowsGen;
          lastPoll = millis();
          drawScreen();
        }
      }
      lastX = -1;
      lastY = -1;
    }
    uint32_t now = millis();
    if (now - lastPoll >= 250) {
      lastPoll = now;
      uint32_t gen = gBleRowsGen;
      if (gen != lastGen) {
        lastGen = gen;
        snapshot();
        drawStatus();
        drawPage();
      }
    }
    delay(8);
  }

  // Drop the BLE stack when leaving the screen. Idle NimBLE still keeps the
  // radio warm, and this build is supposed to sip battery.
  scan->stop();
  scan->clearResults();
  scan->setAdvertisedDeviceCallbacks(nullptr, false);
  NimBLEDevice::deinit(true);
  // Clean radio handoff before the menu returns: drop any active station or
  // softAP and park the radio off. wifiScan re-arms STA on its own entry.
  if (WiFi.getMode() != WIFI_OFF) {
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }
  settleExit(ui);
}

// BLE SPAM - non-connectable advertising flood with Apple proximity pairing,
// Google Fast Pair, Microsoft Swift Pair and Samsung Easy Setup payloads.
void bleSpam(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();

  static const char *kModes[] = {"IPHONE", "ANDROID", "SAMSUNG", "SWIFTPAIR",
                                 "EVERYTHING"};
  static const char *kDesc[] = {"apple proximity pairing",
                                "google fast pair",
                                "samsung easy setup",
                                "microsoft swift pair",
                                "all families, mostly iphone + android"};
  const uint8_t kModeCount = sizeof(kModes) / sizeof(kModes[0]);
  // ALL rotation: 80% iPhone + Android, plus Samsung and Swift Pair.
  static const uint8_t kAllSeq[] = {0, 1, 0, 1, 0, 1, 0, 2, 1, 3};
  const uint8_t kAllLen = sizeof(kAllSeq) / sizeof(kAllSeq[0]);
  static uint8_t lastMode = 0;

  // Mode picker: full-width rows, each tap cell includes the gap below the
  // card. Rows start below the header back band so near-top taps never exit.
  const bool spacP = H >= 280;
  const int pmx = spacP ? 8 : 6;
  const int ptop = HEADER_H + 10;
  const int pbot = H - FOOTER_H - 4;
  const int ppitch = (pbot - ptop) / (int)kModeCount;
  const int praw = ppitch - (spacP ? 5 : 3);
  const int ppad = spacP ? 12 : 8;
  const int pw = W - 2 * pmx;
  const uint16_t lipP = ui.shade(C_BG, -26);
  auto drawPicker = [&](int sel) {
    ui.paintBackground();
    ui.header("BLE SPAM", true);
    for (int i = 0; i < (int)kModeCount; i++) {
      int y = ptop + i * ppitch;
      bool on = (i == sel);
      uint16_t face = on ? C_SEL : C_PANEL;
      uint16_t edge = on ? C_AMBER : C_GREEN_DIM;
      softCard(t, pmx, y, pw, praw, 8, face, edge, lipP);
      if (on) t.fillRect(pmx + 4, y + (praw - 18) / 2, 3, 18, C_AMBER);
      int tx = pmx + ppad + (on ? 3 : 0);
      int ly = y + (praw - 26) / 2;
      t.setTextDatum(TL_DATUM);
      t.setTextColor(on ? C_AMBER : C_TEXT, face);
      t.drawString(kModes[i], tx, ly, 2);
      t.setTextColor(on ? C_TEXT : C_MUTED, face);
      t.drawString(kDesc[i], tx, ly + 18, 1);
    }
    ui.footer("TAP = START   X / BOOT = BACK");
  };

  drawPicker(lastMode);
  uint8_t mode = lastMode;
  for (;;) {
    int tx = 0, ty = 0;
    int r = ssWaitTapDraw(ui, tx, ty, true, [&]() { drawPicker(lastMode); });
    if (r != SS_WAIT_TAP) return;
    if (ty < ptop || ty >= ptop + ppitch * (int)kModeCount) continue;
    int i = (ty - ptop) / ppitch;
    if (i < 0 || i >= (int)kModeCount) continue;
    mode = (uint8_t)i;
    lastMode = mode;
    drawPicker(mode);  // highlight the chosen row before entering
    delay(90);
    break;
  }

  if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("cydra");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  if (!adv) {
    NimBLEDevice::deinit(true);
    settleExit(ui);
    return;
  }
  adv->setAdvertisementType(BLE_GAP_CONN_MODE_NON);
  adv->setScanResponse(false);
  // ADV_NONCONN_IND requires >= 100 ms (0xA0 * 0.625 ms).
  adv->setMinInterval(0xA0);
  adv->setMaxInterval(0xA8);

  uint8_t allIdx = 0;
  uint8_t appleIdx = 0;
  uint8_t prefixIdx = 0;
  uint8_t fpIdx = 0;
  uint8_t ssIdx = 0;
  uint32_t sent = 0, shownSent = 0xFFFFFFFFu;
  int shownSub = -1, lastWhich = 0;

  const bool spac = H >= 280;
  const int mxS = spac ? 8 : 6, padS = spac ? 14 : 10;
  const int cwS = W - 2 * mxS;
  const int ch1 = spac ? 108 : 82, ch2 = spac ? 72 : 54, ch3 = spac ? 24 : 20;
  const int cg = 8;
  const int totH = ch1 + cg + ch2 + cg + ch3;
  const int sy0 = 38 + ((H - FOOTER_H - 6 - 38) - totH) / 2;
  const int sy1 = sy0, sy2 = sy1 + ch1 + cg, sy3 = sy2 + ch2 + cg;
  const uint16_t lipSp = ui.shade(C_BG, -26);
  auto drawStatic = [&]() {
    ui.paintBackground();
    ui.header("BLE SPAM", true);
    softCard(t, mxS, sy1, cwS, ch1, 8, C_PANEL, C_GREEN_DIM, lipSp);
    softCard(t, mxS, sy2, cwS, ch2, 8, C_PANEL, C_GREEN_DIM, lipSp);
    t.fillRoundRect(mxS, sy3, cwS, ch3, 6, C_PANEL2);
    t.drawRoundRect(mxS, sy3, cwS, ch3, 6, C_GREEN_DIM);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_PANEL);
    t.drawString("MODE", mxS + padS, sy1 + 8, 1);
    t.drawString("PACKETS SENT", mxS + padS, sy2 + 7, 1);
    ui.footer("TAP = NEXT MODE   X / BOOT = EXIT");
  };
  auto drawMode = [&]() {
    t.fillRect(mxS + 2, sy1 + 24, cwS - 4, ch1 - 26, C_PANEL);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_GREEN, C_PANEL);
    t.drawString(kModes[mode], mxS + padS, sy1 + (spac ? 38 : 28), 4);
    t.setTextColor(C_MUTED, C_PANEL);
    t.drawString(kDesc[mode], mxS + padS, sy1 + (spac ? 80 : 64), 1);
  };
  auto drawCount = [&]() {
    if (sent == shownSent) return;
    shownSent = sent;
    t.fillRect(mxS + 2, sy2 + 18, cwS - 4, ch2 - 20, C_PANEL);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_AMBER, C_PANEL);
    char b[16];
    snprintf(b, sizeof(b), "%lu", (unsigned long)sent);
    t.drawString(b, mxS + padS, sy2 + (spac ? 28 : 18), 4);
  };
  auto drawSub = [&](int which) {
    if (which == shownSub) return;
    shownSub = which;
    t.fillRect(mxS + 2, sy3 + 1, cwS - 4, ch3 - 2, C_PANEL2);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_PANEL2);
    char b[40];
    snprintf(b, sizeof(b), "now: %s", kModes[which]);
    t.drawString(b, mxS + padS, sy3 + (ch3 - 8) / 2, 1);
  };

  auto pushAdv = [&](int which) -> bool {
    NimBLEAdvertisementData d;
    if (which == 0) {
      uint8_t ab[31];
      memset(ab, 0, sizeof(ab));
      memcpy(ab, kAdvAppleHead, sizeof(kAdvAppleHead));
      ab[6] = kApplePrefixes[prefixIdx];
      ab[7] = kAppleModels[appleIdx][0];
      ab[8] = kAppleModels[appleIdx][1];
      ab[9] = 0x55;
      ab[10] = 0x64;   // battery
      ab[11] = 0x01;   // charging
      ab[12] = 0x01;   // lid
      ab[13] = 0x01;   // colour
      ab[14] = 0x00;
      for (int i = 15; i < 31; i++) ab[i] = (uint8_t)esp_random();
      prefixIdx = (prefixIdx + 1) % sizeof(kApplePrefixes);
      appleIdx = (appleIdx + 1) % (sizeof(kAppleModels) / sizeof(kAppleModels[0]));
      d.addData((char *)ab, sizeof(ab));
    } else if (which == 1) {
      // Fast Pair: flags, FE2C UUID list, FE2C service data with 3-byte model
      // ID, then Tx Power Level.
      uint8_t fp[17] = {0x02, 0x01, 0x06, 0x03, 0x03, 0x2C, 0xFE, 0x06, 0x16,
                        0x2C, 0xFE, 0x00, 0x00, 0x00, 0x02, 0x0A, 0x00};
      memcpy(fp + 11, kFastPairModels[fpIdx], 3);
      fp[16] = (uint8_t)((int)(esp_random() % 80) - 60);
      fpIdx = (fpIdx + 1) %
              (sizeof(kFastPairModels) / sizeof(kFastPairModels[0]));
      d.addData((char *)fp, sizeof(fp));
    } else if (which == 2) {
      // Samsung Easy Setup alternates Buds and Watch advertisements.
      if (ssIdx & 1) {
        uint8_t sw[15];
        memcpy(sw, kSamsungWatch, sizeof(sw));
        sw[14] = kSamsungWatchModels[(ssIdx >> 1) %
                                     (sizeof(kSamsungWatchModels) /
                                      sizeof(kSamsungWatchModels[0]))];
        ssIdx++;
        d.addData((char *)sw, sizeof(sw));
      } else {
        uint8_t sb[31];
        memcpy(sb, kSamsungBuds, sizeof(sb));
        uint32_t model = kSamsungBudsModels[(ssIdx >> 1) %
                                            (sizeof(kSamsungBudsModels) /
                                             sizeof(kSamsungBudsModels[0]))];
        sb[14] = (uint8_t)((model >> 16) & 0xFF);
        sb[15] = (uint8_t)((model >> 8) & 0xFF);
        sb[17] = (uint8_t)(model & 0xFF);
        ssIdx++;
        d.addData((char *)sb, sizeof(sb));
      }
    } else {
      char sp[32];
      size_t n = strlen(kSpamName);
      if (n > 24) n = 24;
      sp[0] = (char)(6 + n);
      sp[1] = (char)0xFF;
      sp[2] = 0x06;
      sp[3] = 0x00;
      sp[4] = 0x03;
      sp[5] = 0x00;
      sp[6] = (char)0x80;
      memcpy(sp + 7, kSpamName, n);
      d.addData(sp, 7 + n);
    }
    // Swap payloads on the live advertiser; start only when it is not running.
    adv->setAdvertisementData(d);
    if (adv->isAdvertising()) return true;
    return adv->start();
  };

  auto tickAdv = [&]() {
    int which = (mode == 4) ? (int)kAllSeq[allIdx] : (int)mode;
    allIdx = (uint8_t)((allIdx + 1) % kAllLen);
    if (pushAdv(which)) sent++;
    lastWhich = which;
  };
  auto redraw = [&]() {
    drawStatic();
    drawMode();
    shownSent = 0xFFFFFFFFu;
    shownSub = -1;
    drawCount();
    drawSub(lastWhich);
  };

  ui.screensaverReset();
  drawStatic();
  drawMode();
  drawCount();
  drawSub(lastWhich);
  uint32_t lastTick = 0;
  bool wasDown = false;

  for (;;) {
    bool ss = ssActive(ui);
    if (!ss) {
      if (ui.screensaverJustWoke()) {
        ui.touch().clearLatch();
        redraw();
        lastTick = millis();
        wasDown = false;
        continue;
      }
      if (ui.exitRequested(false)) break;
      int x = 0, y = 0;
      bool down = ui.touch().read(x, y);
      if (down && !wasDown) {
        wasDown = true;
        mode = (uint8_t)((mode + 1) % kModeCount);
        allIdx = 0;
        drawMode();
        tickAdv();
        drawSub(lastWhich);
        drawCount();
        lastTick = millis();
      } else if (!down) {
        wasDown = false;
      }
    }
    uint32_t now = millis();
    if (now - lastTick >= 100) {
      lastTick = now;
      tickAdv();
      if (!ss) drawSub(lastWhich);
    }
    if (!ss) drawCount();
    delay(8);
  }

  if (adv->isAdvertising()) adv->stop();
  NimBLEDevice::deinit(true);
  settleExit(ui);
}

void systemInfo(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  esp_chip_info_t ci;
  esp_chip_info(&ci);

  char chip[40];
  snprintf(chip, sizeof(chip), "ESP32 rev %d", ci.revision);

  char cores[32];
  snprintf(cores, sizeof(cores), "%d @ %u MHz", ci.cores, getCpuFrequencyMhz());

  char flash[24];
  snprintf(flash, sizeof(flash), "%u MB", (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)));

  char heap[24];
  snprintf(heap, sizeof(heap), "%u KB", (unsigned)(ESP.getFreeHeap() / 1024));

  char up[24];
  uint32_t s = millis() / 1000;
  snprintf(up, sizeof(up), "%uh %um %us", s / 3600, (s / 60) % 60, s % 60);

  char temp[24];
  snprintf(temp, sizeof(temp), "%.1f C", temperatureRead());

  const char *rs = "unknown";
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: rs = "power on"; break;
    case ESP_RST_SW: rs = "software"; break;
    case ESP_RST_PANIC: rs = "crash"; break;
    case ESP_RST_INT_WDT: rs = "int watchdog"; break;
    case ESP_RST_TASK_WDT: rs = "task watchdog"; break;
    case ESP_RST_BROWNOUT: rs = "brownout"; break;
    case ESP_RST_DEEPSLEEP: rs = "deep sleep"; break;
    default: break;
  }
  char minheap[24];
  snprintf(minheap, sizeof(minheap), "%u KB",
           (unsigned)(ESP.getMinFreeHeap() / 1024));
  char sketch[24];
  snprintf(sketch, sizeof(sketch), "%u KB",
           (unsigned)(ESP.getSketchSize() / 1024));

  // Page 2: PSRAM, flash/partition sizes, STA/AP MAC, die temp, NVS entries
  // and SD mount status (probed once and released if it was not mounted).
  char psram[40];
  uint32_t psTot = ESP.getPsramSize();
  if (psTot == 0) {
    snprintf(psram, sizeof(psram), "not present");
  } else {
    snprintf(psram, sizeof(psram), "%u KB (free %u KB)",
             (unsigned)(psTot / 1024), (unsigned)(ESP.getFreePsram() / 1024));
  }
  char flashSz[32];
  snprintf(flashSz, sizeof(flashSz), "%u MB (%u KB)",
           (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
           (unsigned)(ESP.getFlashChipSize() / 1024));
  char appPart[56];
  const esp_partition_t *ap = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, NULL);
  uint32_t freeSk = ESP.getFreeSketchSpace();
  if (ap) {
    snprintf(appPart, sizeof(appPart), "%u KB (free %u KB)",
             (unsigned)(ap->size / 1024), (unsigned)(freeSk / 1024));
  } else {
    snprintf(appPart, sizeof(appPart), "free %u KB", (unsigned)(freeSk / 1024));
  }
  char nvsInfo[48];
  nvs_stats_t ns;
  if (nvs_get_stats(NULL, &ns) == ESP_OK) {
    snprintf(nvsInfo, sizeof(nvsInfo), "%u free / %u (%u used)",
             (unsigned)ns.free_entries, (unsigned)ns.total_entries,
             (unsigned)ns.used_entries);
  } else {
    snprintf(nvsInfo, sizeof(nvsInfo), "unavailable");
  }
  char staMac[24], apMac[24];
  uint8_t mb[6];
  if (esp_read_mac(mb, ESP_MAC_WIFI_STA) == ESP_OK)
    snprintf(staMac, sizeof(staMac), "%02X:%02X:%02X:%02X:%02X:%02X",
             mb[0], mb[1], mb[2], mb[3], mb[4], mb[5]);
  else
    snprintf(staMac, sizeof(staMac), "unavailable");
  if (esp_read_mac(mb, ESP_MAC_WIFI_SOFTAP) == ESP_OK)
    snprintf(apMac, sizeof(apMac), "%02X:%02X:%02X:%02X:%02X:%02X",
             mb[0], mb[1], mb[2], mb[3], mb[4], mb[5]);
  else
    snprintf(apMac, sizeof(apMac), "unavailable");
  char temp2[24];
  snprintf(temp2, sizeof(temp2), "%.1f C", temperatureRead());
  char sdInfo[48];
  {
    static SPIClass probeSpi(VSPI);
    uint8_t ct = SD.cardType();
    bool probed = false;
    uint64_t tot = 0;
    if (ct != CARD_NONE) {
      tot = SD.totalBytes();
    } else {
      probeSpi.begin(18, 19, 23, 5);
      probed = true;
      if (SD.begin(5, probeSpi, 4000000)) {
        ct = SD.cardType();
        tot = SD.totalBytes();
      } else {
        ct = CARD_NONE;
      }
    }
    const char *tn = ct == CARD_MMC ? "MMC" : (ct == CARD_SD ? "SD" :
                     (ct == CARD_SDHC ? "SDHC" : "card"));
    if (ct == CARD_NONE) {
      snprintf(sdInfo, sizeof(sdInfo), "no card / mount failed");
    } else if (tot >= 1073741824ULL) {
      snprintf(sdInfo, sizeof(sdInfo), "mounted OK: %s %.1f GB", tn,
               tot / 1073741824.0);
    } else if (tot >= 1048576ULL) {
      snprintf(sdInfo, sizeof(sdInfo), "mounted OK: %s %lu MB", tn,
               (unsigned long)(tot / 1048576ULL));
    } else {
      snprintf(sdInfo, sizeof(sdInfo), "mounted OK: %s", tn);
    }
    if (probed) {
      SD.end();
      webui::sdReleased();
      probeSpi.end();
      pinMode(5, OUTPUT);
      digitalWrite(5, HIGH);
    }
  }

  String mac = WiFi.macAddress();
  char macbuf[24];
  snprintf(macbuf, sizeof(macbuf), "%s", mac.c_str());
  const char *const labels1[11] = {"Chip", "CPU", "Flash", "Sketch",
                                   "Free heap", "Low water", "Uptime",
                                   "Die temp", "Reset", "SDK", "MAC"};
  const char *const vals1[11] = {chip, cores, flash, sketch, heap, minheap,
                                 up, temp, rs, ESP.getSdkVersion(), macbuf};
  const char *const labels2[8] = {"PSRAM", "Flash", "App part", "NVS free",
                                  "STA MAC", "AP MAC", "Die temp", "SD card"};
  const char *const vals2[8] = {psram, flashSz, appPart, nvsInfo, staMac,
                                apMac, temp2, sdInfo};

  const bool bigI = W >= 400;
  const int mxI = bigI ? 8 : 6, padI = bigI ? 14 : 10;
  const int GUT = UI_GUTTER;
  const int rwI = W - GUT - 2 * mxI;
  const int topI = 38;
  const int vcol = mxI + padI + 68;
  const uint16_t lipI = ui.shade(C_BG, -26);
  int page = 0;

  auto drawPage = [&](int p) {
    const char *const *labels = p == 0 ? labels1 : labels2;
    const char *const *vals = p == 0 ? vals1 : vals2;
    const int nrows = p == 0 ? 11 : 8;
    ui.paintBackground();
    ui.header("SYSTEM INFO");
    const int pitchI = (H - FOOTER_H - 6 - topI) / nrows;
    const int gapI = pitchI >= 20 ? 4 : 2;
    const int chI = pitchI - gapI;
    const int valW = rwI - (vcol - mxI) - padI;
    char fitv[48];
    for (int i = 0; i < nrows; i++) {
      int y = topI + i * pitchI;
      softCard(t, mxI, y, rwI, chI, 4, C_PANEL, C_GREEN_DIM, lipI);
      int ty = y + (chI - 8) / 2;
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString(labels[i], mxI + padI, ty, 1);
      ui.textFit(vals[i], fitv, sizeof(fitv), valW, 1);
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString(fitv, vcol, ty, 1);
    }
    // Right-rail pager + page dots: content tap or vertical swipe flips.
    int cxg = W - GUT / 2;
    int gy0 = topI, gy1 = topI + (nrows - 1) * pitchI + chI;
    t.fillTriangle(cxg - 5, gy0 + 9, cxg + 5, gy0 + 9, cxg, gy0 + 1,
                   p > 0 ? C_AMBER : C_GREEN_DIM);
    t.fillTriangle(cxg - 5, gy1 - 9, cxg + 5, gy1 - 9, cxg, gy1 - 1,
                   p == 0 ? C_AMBER : C_GREEN_DIM);
    int trackY = gy0 + 14, trackH = gy1 - gy0 - 28;
    if (trackH < 6) trackH = 6;
    t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
    int knobH = trackH / 2;
    if (knobH < 10) knobH = 10;
    if (knobH > trackH) knobH = trackH;
    int knobY = p == 0 ? trackY : trackY + trackH - knobH;
    t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
    for (int d = 0; d < 2; d++) {
      int dx = W / 2 - 6 + d * 12;
      t.fillCircle(dx, H - FOOTER_H - 1, 2, d == p ? C_AMBER : C_PANEL2);
    }
    char foot[64];
    snprintf(foot, sizeof(foot), "SWIPE/TAP = PAGE %d/2   X / BOOT = BACK",
             p + 1);
    ui.footer(foot);
  };

  drawPage(0);
  bool wasDown = false, dragged = false;
  int lastY = 0, startY = 0;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      drawPage(page);
      wasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) break;
    int x = 0, y = 0;
    bool down = ui.touch().read(x, y);
    if (down) {
      if (!wasDown) {
        startY = y;
        dragged = false;
      }
      lastY = y;
      if (abs(y - startY) >= 36) dragged = true;
      wasDown = true;
    } else if (wasDown) {
      wasDown = false;
      if (lastY < topI) continue;
      if (dragged || abs(lastY - startY) >= 36) {
        int np = lastY < startY ? 1 : 0;
        if (np != page) {
          page = np;
          drawPage(page);
        }
      } else {
        page ^= 1;
        drawPage(page);
      }
    }
    delay(8);
  }
}

void touchTest(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int top = 132;
  const int gridBottom = H - FOOTER_H - 2;

  auto drawScreen = [&]() {
    ui.paintBackground();
    ui.header("TOUCH READ");

    // If there's no stored calibration the fallback mapping can feel wrong -
    // warn plainly so the user runs CALIBRATE instead of thinking the panel
    // is broken or that calibration "disappeared" in here. touchTest never
    // touches the stored calibration.
    if (!ui.touchCalibrated()) {
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString("uncalibrated - run CALIBRATE first", 10, 38, 1);
    }

    // Big, easy-to-hit escape hatches so this screen can never trap you.
    t.fillRoundRect(12, 60, 104, 52, 8, C_PANEL);
    t.drawRoundRect(12, 60, 104, 52, 8, C_GREEN_DIM);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(C_GREEN, C_PANEL);
    t.drawString("BACK", 64, 78, 2);

    t.fillRoundRect(W - 124, 60, 112, 52, 8, C_PANEL);
    t.drawRoundRect(W - 124, 60, 112, 52, 8, C_BAD);
    t.setTextColor(C_BAD, C_PANEL);
    t.drawString("QUIT", W - 68, 78, 2);

    for (int gx = 0; gx < W; gx += 40) t.drawFastVLine(gx, top, gridBottom - top, C_PANEL);
    for (int gy = top; gy < gridBottom; gy += 40) t.drawFastHLine(0, gy, W, C_PANEL);

    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("raw", 10, top + 2, 1);
    t.drawString("screen", 170, top + 2, 1);

    t.setTextColor(C_AMBER, C_BG);
    t.drawString("----,----", 10, top + 14, 2);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString("----,----", 170, top + 14, 2);

    ui.footer("BOOT / BACK / QUIT");
  };

  drawScreen();
  int lastX = -100, lastY = -100;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      drawScreen();
      lastX = -100;
      lastY = -100;
      ui.touch().clearLatch();
      continue;
    }
    if (digitalRead(0) == LOW) break;
    if (ui.backTapped()) {
      ui.waitRelease(400);
      break;
    }
    int x, y;
    if (ui.touch().read(x, y)) {
      // BACK button (top-left)
      if (x >= 12 && x < 116 && y >= 60 && y < 112) {
        ui.waitRelease(400);
        break;
      }
      // QUIT button (top-right)
      if (x >= W - 124 && x < W - 12 && y >= 60 && y < 112) {
        ui.waitRelease(400);
        break;
      }
      if (abs(x - lastX) > 3 || abs(y - lastY) > 3) {
        t.drawCircle(x, y, 7, C_GREEN);
        t.fillCircle(x, y, 2, C_GREEN);
        t.drawFastHLine(x - 12, y, 8, C_GREEN);
        t.drawFastHLine(x + 5, y, 8, C_GREEN);
        t.drawFastVLine(x, y - 12, 8, C_GREEN);
        t.drawFastVLine(x, y + 5, 8, C_GREEN);
        lastX = x;
        lastY = y;

        char raw[24];
        snprintf(raw, sizeof(raw), "%d,%d", ui.touch().rawX(), ui.touch().rawY());
        t.fillRect(10, top + 14, 154, 20, C_BG);
        t.setTextColor(C_AMBER, C_BG);
        t.drawString(raw, 10, top + 14, 2);

        char scr[24];
        snprintf(scr, sizeof(scr), "%d,%d", x, y);
        t.fillRect(168, top + 14, 148, 20, C_BG);
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(scr, 170, top + 14, 2);
      }
    }
    delay(20);
  }
  settleExit(ui);
}

void colorTest(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  const uint16_t colors[6] = { TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE, TFT_BLACK, TFT_YELLOW };
  const char *names[6] = { "RED", "GREEN", "BLUE", "WHITE", "BLACK", "YELLOW" };

  int i = 0;
  while (i < 6) {
    if (ssActive(ui)) continue;
    (void)ssJustWoke(ui);
    t.fillScreen(colors[i]);
    uint16_t fg = (i == 3 || i == 5) ? TFT_BLACK : TFT_WHITE;
    if (i == 4) fg = C_MUTED;
    t.setTextDatum(TC_DATUM);
    t.setTextColor(fg, colors[i]);
    char buf[40];
    snprintf(buf, sizeof(buf), "%s - tap to continue", names[i]);
    t.drawString(buf, W / 2, H / 2, 2);
    t.drawString("BOOT = back", W / 2, H / 2 + 24, 1);

    int x = 0, y = 0;
    if (!ui.waitTap(x, y, true)) {
      if (ui.screensaverJustWoke()) continue;   // repaint this colour
      return;
    }
    if (x < 48 && y < HEADER_H) return;   // header X backs out, not advance
    i++;
  }
}

void about(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  auto paint = [&]() {
    ui.paintBackground();
    ui.header("ABOUT");

    ui.drawBrand(12, 42, false);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("v" CYDRA_VERSION "  //  field build", 12, 80, 1);

    const int mxA = W >= 400 ? 8 : 6, padA = W >= 400 ? 14 : 10;
    softCard(t, mxA, 84, W - 2 * mxA, 72, 8, C_PANEL, C_GREEN_DIM,
             ui.shade(C_BG, -24));
    t.fillRoundRect(mxA + padA - 4, 94, 3, 54, 1, C_AMBER);
    t.setTextColor(C_TEXT, C_PANEL);
    t.drawString("14 Wi-Fi tools: deauth, portal, recon", mxA + padA + 2, 94, 1);
    t.drawString("WPS scan + pixie TLV capture", mxA + padA + 2, 106, 1);
    t.drawString("BLE scan + HID keyboard out", mxA + padA + 2, 118, 1);
    t.drawString("20 themes, 6 games, SD browser", mxA + padA + 2, 130, 1);
    t.drawString("Phone dashboard on :8080", mxA + padA + 2, 142, 1);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Touch smoothing, scroll bars, best scores.", 12, 160, 1);

    t.setTextColor(C_ACCENT2, C_BG);
    t.drawString("built for field work", 12, 188, 1);

    ui.drawAperture(W - 78, 140, 1);

    ui.footer("BOOT = BACK");
  };
  paint();
  int x = 0, y = 0;
  ssWaitTapDraw(ui, x, y, true, paint);
}

// ---------------------------------------------------------------------------
// SNAKE - swipe to steer (2-turn buffer), double-tap pauses, X leaves.
// ---------------------------------------------------------------------------
namespace {
// Debounced touch poll shared by the arcade games: bridges dropped samples
// (45 ms) so a noisy panel never fakes a release mid-drag, clears the tap
// latch after use so it cannot replay, and turns a latch-only tap into a
// one-frame press so quick jabs are never lost.
struct TouchTracker {
  bool down = false, fresh = false, synth = false, upSeen = false;
  int x = 0, y = 0;
  uint32_t upAt = 0, lastSeen = 0;

  bool poll(UI &ui) {
    fresh = false;
    int sx, sy;
    if (ui.touch().read(sx, sy)) {
      x = sx;
      y = sy;
      lastSeen = millis();
      synth = false;
      // A press during the post-release grace window is a new tap, not a hold.
      if (!down || upSeen) {
        down = true;
        fresh = true;
      }
      upSeen = false;
      return true;
    }
    if (down) {
      if (synth) {
        down = false;
        synth = false;
        return false;
      }
      if (!upSeen) {
        upSeen = true;
        upAt = millis();
        // Leave a back-button latch for exitRequested/isBack; drop any other
        // latch so the release cannot replay as a synthesized tap.
        int lx, ly;
        if (ui.touch().peekLatch(lx, ly) && !ui.isBack(lx, ly))
          ui.touch().clearLatch();
      }
      if (millis() - upAt >= 45) {
        down = false;
        upSeen = false;
        return false;
      }
      return true;
    }
    int lx, ly;
    if (ui.touch().peekLatch(lx, ly)) {
      ui.touch().clearLatch();
      x = lx;
      y = ly;
      lastSeen = millis();
      down = true;
      fresh = true;
      synth = true;
      upSeen = false;
      return true;
    }
    return false;
  }
};
}  // namespace

void snake(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int cell = 10;
  const int cols = W / cell;
  const int rows = (H - HEADER_H - FOOTER_H) / cell;
  const int y0 = HEADER_H;

  int sx[96], sy[96];
  int len = 4, dx = 1, dy = 0, fx = 0, fy = 0, score = 0;
  int qdx[2] = {0, 0}, qdy[2] = {0, 0}, qn = 0;
  Preferences gpref;
  gpref.begin("cydgame", false);
  uint16_t best = gpref.getUShort("snake", 0);
  uint32_t speed = 140;
  bool paused = false;

  auto gridDot = [&](int cx, int cy) { return !(cx % 4) && !(cy % 4); };
  auto put = [&](int cx, int cy, uint16_t col) {
    t.fillRect(cx * cell, y0 + cy * cell, cell, cell, col);
  };
  auto eraseCell = [&](int cx, int cy) {
    int x = cx * cell, y = y0 + cy * cell;
    t.fillRect(x, y, cell, cell, C_BG);
    if (gridDot(cx, cy)) t.drawPixel(x, y, C_PANEL2);
  };
  auto drawFood = [&](bool hot) {
    int x = fx * cell, y = y0 + fy * cell;
    t.fillRect(x, y, cell, cell, C_BG);
    t.fillRoundRect(x + 1, y + 1, cell - 2, cell - 2, 2, hot ? C_TEXT : C_AMBER);
    t.fillRect(x + 3, y + 3, cell - 6, cell - 6, hot ? C_AMBER : C_BAD);
  };
  auto drawSnake = [&]() {
    for (int i = len - 1; i >= 1; i--)
      put(sx[i], sy[i], i == len - 1 ? C_GREEN_DIM : C_GREEN);
    put(sx[0], sy[0], C_TEXT);
    int hx = sx[0] * cell, hy = y0 + sy[0] * cell;
    int ex = hx + cell / 2 + dx * 2 - 1, ey = hy + cell / 2 + dy * 2 - 1;
    if (ex < hx) ex = hx;
    if (ex > hx + cell - 2) ex = hx + cell - 2;
    if (ey < hy) ey = hy;
    if (ey > hy + cell - 2) ey = hy + cell - 2;
    t.fillRect(ex, ey, 2, 2, C_GREEN);
  };
  auto scoreDraw = [&]() {
    char b[16];
    snprintf(b, sizeof(b), "%d", score);
    t.fillRect(W - 90, 5, 78, 22, C_BG);
    ui.termText(b, W - 12, 6, 2, C_AMBER, C_BG, TR_DATUM);
  };
  auto placeFood = [&]() {
    bool hit;
    do {
      fx = random(0, cols);
      fy = random(0, rows);
      hit = false;
      for (int i = 0; i < len; i++)
        if (sx[i] == fx && sy[i] == fy) hit = true;
    } while (hit);
  };
  auto reset = [&]() {
    len = 4;
    dx = 1;
    dy = 0;
    qn = 0;
    score = 0;
    speed = 140;
    paused = false;
    for (int i = 0; i < len; i++) {
      sx[i] = 4 - i;
      sy[i] = rows / 2;
    }
    placeFood();
  };
  auto drawFrame = [&]() {
    t.fillScreen(C_BG);
    ui.header("SNAKE", true);
    ui.footer("SWIPE=TURN  DOUBLE-TAP=PAUSE  X=QUIT");
    for (int x = 0; x <= cols; x++)
      for (int y = 0; y <= rows; y++)
        if (gridDot(x, y)) t.drawPixel(x * cell, y0 + y * cell, C_PANEL2);
    drawSnake();
    drawFood((millis() / 140) & 1);
    scoreDraw();
  };
  auto drawPaused = [&]() {
    int oy = y0 + rows * cell / 2 - 26;
    t.fillRoundRect(W / 2 - 84, oy, 168, 52, 8, C_PANEL);
    t.drawRoundRect(W / 2 - 84, oy, 168, 52, 8, C_AMBER);
    ui.termText("PAUSED", W / 2, oy + 10, 2, C_AMBER, C_PANEL, TC_DATUM);
    ui.termText("double-tap to resume", W / 2, oy + 34, 1, C_MUTED, C_PANEL,
                TC_DATUM);
  };

  ui.waitRelease(600);

  for (;;) {
    while (ssActive(ui)) {}
    (void)ssJustWoke(ui);
    reset();
    drawFrame();
    uint32_t last = millis();
    int lastPulse = (millis() / 140) & 1;
    bool over = false;
    TouchTracker tr;
    bool wasDown = false, moved = false;
    int pressX = 0, pressY = 0, anchorX = 0, anchorY = 0;
    uint32_t pressT = 0, lastTurn = 0, lastTapUp = 0;

    for (;;) {
      if (ssActive(ui)) continue;
      if (ssJustWoke(ui)) {
        drawFrame();
        if (paused) drawPaused();
        tr = TouchTracker();
        wasDown = false;
        moved = false;
        lastTapUp = 0;
        uint32_t wakeNow = millis();
        last = wakeNow;
        lastTurn = wakeNow;
        lastPulse = (wakeNow / 140) & 1;
        ui.touch().clearLatch();
        continue;
      }
      if (ui.exitRequested(false)) {
        settleExit(ui);
        gpref.end();
        return;
      }

      bool down = tr.poll(ui);
      if (down && tr.fresh) {
        if (ui.isBack(tr.x, tr.y)) {
          settleExit(ui);
          gpref.end();
          return;
        }
        wasDown = true;
        moved = false;
        pressX = anchorX = tr.x;
        pressY = anchorY = tr.y;
        pressT = millis();
      }
      if (down) {
        if (abs(tr.x - pressX) > 8 || abs(tr.y - pressY) > 8) moved = true;
        // Steering: 14 px raw travel from the anchor, dominant axis wins.
        // Anchor always resets on trigger so a blocked swipe never goes stale.
        uint32_t nowMs = millis();
        if (!paused && nowMs - lastTurn >= 90) {
          int ddx = tr.x - anchorX, ddy = tr.y - anchorY;
          int ax = abs(ddx), ay = abs(ddy);
          if (ax >= 14 || ay >= 14) {
            int ex = qn ? qdx[qn - 1] : dx;
            int ey = qn ? qdy[qn - 1] : dy;
            if (ax >= ay) {
              if (ey != 0 && qn < 2) {
                qdx[qn] = ddx > 0 ? 1 : -1;
                qdy[qn] = 0;
                qn++;
              }
            } else {
              if (ex != 0 && qn < 2) {
                qdx[qn] = 0;
                qdy[qn] = ddy > 0 ? 1 : -1;
                qn++;
              }
            }
            anchorX = tr.x;
            anchorY = tr.y;
            lastTurn = nowMs;
          }
        }
      } else if (wasDown) {
        wasDown = false;
        uint32_t dur = tr.lastSeen >= pressT ? tr.lastSeen - pressT : 0;
        if (!moved && dur <= 400) {
          if (lastTapUp && pressT >= lastTapUp && pressT - lastTapUp <= 350) {
            lastTapUp = 0;
            paused = !paused;
            if (paused) {
              qn = 0;  // drop queued turns while paused
              drawPaused();
            } else {
              last = millis();
              lastTurn = millis();
              drawFrame();
              lastPulse = (millis() / 140) & 1;
            }
          } else {
            lastTapUp = tr.lastSeen;
          }
        } else {
          lastTapUp = 0;
        }
      }

      uint32_t now = millis();
      if (paused) {
        delay(8);
        continue;
      }
      if (now - last < speed) {
        int hot = (now / 140) & 1;
        if (hot != lastPulse) {
          lastPulse = hot;
          drawFood(hot);
        }
        delay(5);
        continue;
      }
      last = now;

      if (qn > 0) {
        dx = qdx[0];
        dy = qdy[0];
        qdx[0] = qdx[1];
        qdy[0] = qdy[1];
        qn--;
      }

      int nx = sx[0] + dx, ny = sy[0] + dy;
      bool ate = (nx == fx && ny == fy);
      bool grow = ate && len < 95;
      bool hit = nx < 0 || ny < 0 || nx >= cols || ny >= rows;
      // The tail cell vacates this tick unless we are growing, so it is safe.
      int bodyEnd = grow ? len : len - 1;
      for (int i = 1; i < bodyEnd && !hit; i++)
        if (sx[i] == nx && sy[i] == ny) hit = true;
      if (hit) {
        over = true;
        break;
      }

      if (!grow) eraseCell(sx[len - 1], sy[len - 1]);
      uint8_t tailX = sx[len - 1], tailY = sy[len - 1];
      for (int i = len - 1; i > 0; i--) {
        sx[i] = sx[i - 1];
        sy[i] = sy[i - 1];
      }
      sx[0] = nx;
      sy[0] = ny;
      if (grow) {
        sx[len] = tailX;
        sy[len] = tailY;
        len++;
      }
      put(sx[0], sy[0], C_TEXT);
      if (len > 1) put(sx[1], sy[1], C_GREEN);
      if (len > 2) put(sx[len - 1], sy[len - 1], C_GREEN_DIM);
      {
        int hx = sx[0] * cell, hy = y0 + sy[0] * cell;
        int ex = hx + cell / 2 + dx * 2 - 1, ey = hy + cell / 2 + dy * 2 - 1;
        if (ex < hx) ex = hx;
        if (ex > hx + cell - 2) ex = hx + cell - 2;
        if (ey < hy) ey = hy;
        if (ey > hy + cell - 2) ey = hy + cell - 2;
        t.fillRect(ex, ey, 2, 2, C_GREEN);
      }

      if (ate) {
        score += 10;
        if (speed > 68) speed -= 5;
        placeFood();
        lastPulse = (millis() / 140) & 1;
        drawFood(lastPulse);
        scoreDraw();
      }
    }

    if (over) {
      if (score > best) {
        best = score;
        gpref.putUShort("snake", best);
      }
      bool firstOver = true;
      for (;;) {
        drawFrame();   // restore the board under the overlay after a wake
        int oy = y0 + rows * cell / 2 - 34;
        t.fillRoundRect(W / 2 - 120, oy, 240, 96, 10, C_PANEL);
        t.drawRoundRect(W / 2 - 120, oy, 240, 96, 10, C_BAD);
        ui.termText("GAME OVER", W / 2, oy + 10, 3, C_BAD, C_PANEL, TC_DATUM);
        char b[40];
        snprintf(b, sizeof(b), "score %d  best %u", score, (unsigned)best);
        ui.termText(b, W / 2, oy + 44, 2, C_AMBER, C_PANEL, TC_DATUM);
        ui.termText("tap = retry   X = menu", W / 2, oy + 72, 1, C_MUTED, C_PANEL,
                    TC_DATUM);
        if (firstOver) {
          ui.waitRelease(600);
          firstOver = false;
        }
        wasDown = false;
        bool retry = false;
        for (;;) {
          if (ssActive(ui)) continue;
          if (ssJustWoke(ui)) break;   // repaint overlay
          if (ui.exitRequested(false)) {
            settleExit(ui);
            gpref.end();
            return;
          }
          int x = 0, y = 0;
          bool down = ui.touch().read(x, y);
          if (down) {
            wasDown = true;
          } else if (wasDown) {
            wasDown = false;
            retry = true;
            break;
          }
          delay(10);
        }
        if (retry) {
          ui.waitRelease(1200);
          break;
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// ORBIT - tap to reverse your satellite, grab green nodes, dodge red mines.
// ---------------------------------------------------------------------------
void orbit(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int areaTop = HEADER_H + 2, areaBot = H - FOOTER_H - 2;
  const int areaH = areaBot - areaTop;
  int R = (W / 2 < areaH / 2 ? W / 2 : areaH / 2) - 10;
  if (R < 24) R = 24;
  int cx = W / 2, cy = areaTop + areaH / 2;
  int pr = R * 2 / 5;
  if (pr < 10) pr = 10;

  Preferences gpref;
  gpref.begin("cydgame", false);
  uint16_t stored = gpref.getUShort("orbit", 0);
  uint16_t best = stored;

  ui.paintBackground();
  ui.header("ORBIT", true);
  ui.footer("TAP = REVERSE   X = BACK");

  auto drawHud = [&](int score) {
    char b[32];
    t.fillRect(4, areaTop + 2, 92, 12, C_BG);
    t.fillRect(W - 96, areaTop + 2, 92, 12, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_AMBER, C_BG);
    snprintf(b, sizeof(b), "score %d", score);
    t.drawString(b, 8, areaTop + 4, 1);
    t.setTextDatum(TR_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    snprintf(b, sizeof(b), "best %u", (unsigned)best);
    t.drawString(b, W - 8, areaTop + 4, 1);
    t.setTextDatum(TL_DATUM);
  };

  for (;;) {
    float ang = 0.0f, dir = 1.0f, speed = 1.9f;
    int score = 0;
    const int NO = 4;
    float oa[NO];
    uint8_t ot[NO];   // 0 = node, 1 = mine
    uint32_t oexp[NO];
    float trail[8];
    for (int i = 0; i < NO; i++) {
      oa[i] = ang + PI / NO + i * (2.0f * PI / NO);
      ot[i] = (i & 1) ? 1 : 0;
      oexp[i] = millis() + 5000 + esp_random() % 3500;
    }
    for (int i = 0; i < 8; i++) trail[i] = ang;

    auto angDiff = [](float a, float b) {
      float d = a - b;
      while (d > PI) d -= 2.0f * PI;
      while (d < -PI) d += 2.0f * PI;
      return fabsf(d);
    };
    auto respawn = [&](int i) {
      for (int tries = 0; tries < 12; tries++) {
        float na = (float)(esp_random() % 628) / 100.0f;
        if (angDiff(na, ang) < 0.75f) continue;
        bool clash = false;
        for (int j = 0; j < NO; j++)
          if (j != i && angDiff(na, oa[j]) < 0.45f) clash = true;
        if (clash && tries < 11) continue;
        oa[i] = na;
        return;
      }
    };
    auto drawScene = [&]() {
      t.fillRect(0, areaTop, W, areaBot - areaTop + 1, C_BG);
      int span = areaH - 24 > 0 ? areaH - 24 : 1;
      for (int i = 0; i < 28; i++) {
        int sx = 4 + (int)((i * 73u + 19u) % (uint32_t)(W - 8));
        int sy = areaTop + 18 + (int)((i * 47u + 5u) % (uint32_t)span);
        if (sy < areaBot - 1) t.drawPixel(sx, sy, t.color565(0, 46, 0));
      }
      t.drawCircle(cx, cy, R, C_GREEN_DIM);
      ui.globe(cx, cy, pr, ang * 0.6f, C_GREEN);
      uint32_t now = millis();
      for (int i = 0; i < NO; i++) {
        int ox = cx + (int)(cosf(oa[i]) * R);
        int oy = cy + (int)(sinf(oa[i]) * R);
        if (ot[i] == 0) {
          int pulse = (int)((now / 140 + i * 2) & 1);
          t.drawCircle(ox, oy, 7 + pulse, C_GREEN_DIM);
          t.fillCircle(ox, oy, 4, C_GREEN);
          t.fillCircle(ox, oy, 2, C_TEXT);
        } else {
          t.fillCircle(ox, oy, 5, C_BAD);
          t.drawLine(ox - 8, oy, ox + 8, oy, C_BAD);
          t.drawLine(ox, oy - 8, ox, oy + 8, C_BAD);
          t.fillCircle(ox, oy, ((now / 220 + i) & 1) ? 2 : 3, C_BG);
        }
      }
      for (int i = 0; i < 8; i++) {
        int tx = cx + (int)(cosf(trail[i]) * R);
        int ty = cy + (int)(sinf(trail[i]) * R);
        t.fillCircle(tx, ty, (i + 1) / 3 + 1, i < 3 ? C_GREEN_DIM : C_PANEL2);
      }
      int sx = cx + (int)(cosf(ang) * R);
      int sy = cy + (int)(sinf(ang) * R);
      t.fillCircle(sx, sy, 4, C_TEXT);
      t.fillCircle(sx, sy, 2, C_AMBER);
      float nose = ang + dir * 1.57f;
      t.fillCircle(sx + (int)(cosf(nose) * 5.0f), sy + (int)(sinf(nose) * 5.0f),
                   1, C_AMBER);
      drawHud(score);
    };

    drawScene();
    uint32_t last = millis();
    bool wasDown = false, dead = false;
    for (;;) {
      if (ssActive(ui)) continue;
      if (ssJustWoke(ui)) {
        ui.paintBackground();
        ui.header("ORBIT", true);
        ui.footer("TAP = REVERSE   X = BACK");
        drawScene();
        wasDown = false;
        last = millis();
        ui.touch().clearLatch();
        continue;
      }
      if (ui.exitRequested(false)) {
        settleExit(ui);
        gpref.end();
        return;
      }
      int tx = 0, ty = 0;
      if (ui.touch().read(tx, ty)) {
        if (ui.isBack(tx, ty)) {
          settleExit(ui);
          gpref.end();
          return;
        }
        if (!wasDown) {
          wasDown = true;
          dir = -dir;
          for (int i = 0; i < 8; i++) trail[i] = ang;
        }
      } else {
        wasDown = false;
      }
      uint32_t now = millis();
      if (now - last < 30) {
        delay(3);
        continue;
      }
      float dt = (now - last) / 1000.0f;
      if (dt > 0.08f) dt = 0.08f;
      last = now;

      for (int i = 7; i > 0; i--) trail[i] = trail[i - 1];
      trail[0] = ang;
      ang += dir * speed * dt;
      while (ang > 2.0f * PI) ang -= 2.0f * PI;
      while (ang < 0) ang += 2.0f * PI;

      for (int i = 0; i < NO; i++) {
        if (ot[i] == 1) {
          oa[i] += 0.25f * dt;
          while (oa[i] > 2.0f * PI) oa[i] -= 2.0f * PI;
        }
        float d = angDiff(ang, oa[i]);
        if (ot[i] == 0 && d < 0.16f) {
          score += 10;
          if (score > best) best = score;
          speed += 0.12f;
          if (speed > 5.2f) speed = 5.2f;
          respawn(i);
          oexp[i] = now + 5500 + esp_random() % 3500;
        } else if (ot[i] == 1 && d < 0.13f) {
          dead = true;
          break;
        }
        if (now > oexp[i]) {
          respawn(i);
          oexp[i] = now + 5500 + esp_random() % 3500;
        }
      }
      if (dead) break;
      drawScene();
    }

    if (score > stored) {
      stored = score;
      gpref.putUShort("orbit", stored);
    }
    int pw = 226, ph = 96;
    int ox = cx - pw / 2, oy = cy - ph / 2;
    bool firstOver = true;
    for (;;) {
      ui.paintBackground();
      ui.header("ORBIT", true);
      ui.footer("TAP = REVERSE   X = BACK");
      drawScene();
      t.fillRoundRect(ox, oy, pw, ph, 10, C_PANEL);
      t.drawRoundRect(ox, oy, pw, ph, 10, C_BAD);
      ui.termText("GAME OVER", cx, oy + 10, 3, C_BAD, C_PANEL, TC_DATUM);
      char b[40];
      snprintf(b, sizeof(b), "score %d   best %u", score, (unsigned)best);
      ui.termText(b, cx, oy + 42, 2, C_AMBER, C_PANEL, TC_DATUM);
      ui.termText("tap = retry   X = menu", cx, oy + 70, 1, C_MUTED, C_PANEL,
                  TC_DATUM);
      if (firstOver) {
        ui.waitRelease(600);
        firstOver = false;
      }
      wasDown = false;
      bool retry = false;
      for (;;) {
        if (ssActive(ui)) continue;
        if (ssJustWoke(ui)) break;   // repaint overlay
        if (ui.exitRequested(false)) {
          settleExit(ui);
          gpref.end();
          return;
        }
        int x = 0, y = 0;
        bool down = ui.touch().read(x, y);
        if (down) {
          wasDown = true;
        } else if (wasDown) {
          wasDown = false;
          retry = true;
          break;
        }
        delay(10);
      }
      if (retry) {
        ui.waitRelease(1200);
        break;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// MATRIX - falling glyph wall; tap a column to drop a bright surge on it.
// ---------------------------------------------------------------------------
void matrix(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int cw = 12;
  const int step = 16;
  const int cols = W / cw;
  const int top = HEADER_H, bot = H - FOOTER_H - 16;
  static const char *glyph = "01<>[]{}()/\\|=+*#$%&@";
  const int glen = strlen(glyph);

  int y[64], sp[64], surge[64];
  for (int i = 0; i < cols && i < 64; i++) {
    y[i] = random(top, bot);
    sp[i] = 4 + random(0, 9);
    surge[i] = 0;
  }

  ui.paintBackground();
  ui.header("MATRIX", true);
  ui.footer("TAP = SURGE   X = BACK");

  auto cell = [&](int x, int yy, uint16_t col) {
    if (yy >= top + 12 && yy + 16 <= bot + 12) {
      t.setTextColor(col, C_BG);
      t.drawChar(glyph[random(0, glen)], x, yy, 2);
    }
  };

  uint32_t frame = 0;
  bool wasDown = false;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      ui.paintBackground();
      ui.header("MATRIX", true);
      ui.footer("TAP = SURGE   X = BACK");
      wasDown = false;
      ui.touch().clearLatch();
      continue;
    }
    if (ui.exitRequested(false)) {
      settleExit(ui);
      return;
    }
    int tx = 0, ty = 0;
    if (ui.touch().read(tx, ty)) {
      if (ui.isBack(tx, ty)) {
        settleExit(ui);
        return;
      }
      if (!wasDown) {
        wasDown = true;
        int c = tx / cw;
        if (c >= 0 && c < cols && c < 64) {
          y[c] = top + 12;
          sp[c] = 1;
          surge[c] = 14;
        }
      }
    } else {
      wasDown = false;
    }

    frame++;
    for (int i = 0; i < cols && i < 64; i++) {
      bool s = surge[i] > 0;
      if (s) {
        surge[i]--;
        if (surge[i] == 0) sp[i] = 4 + random(0, 9);
      }
      if (!s && (frame % (uint32_t)sp[i]) != 0) continue;
      int x = i * cw;
      // Only paint/erase glyph cells inside the play field; anything clipping
      // the header or the footer key line is skipped instead of overprinted.
      if (y[i] - step >= top + 12 && y[i] - step + 16 <= bot + 12) {
        t.fillRect(x, y[i] - step, cw, 16, C_BG);
      }
      cell(x, y[i] - step / 2, t.color565(0, 80, 0));
      cell(x, y[i], s ? C_TEXT : C_GREEN);
      y[i] += step;
      if (y[i] > bot + random(0, 80)) {
        y[i] = top;
        sp[i] = 4 + random(0, 9);
        surge[i] = 0;
      }
    }
    delay(26);
  }
}

// ---------------------------------------------------------------------------
// SD CARD - mount the slot on VSPI and browse it. Tap the bottom left button
// to append a session snapshot (firmware, heap, uptime and a credential
// marker) to /cyd-log.txt; credential values are never written to SD.
// ---------------------------------------------------------------------------
namespace {
const int kSdMaxEntries = 200;   // real entries per folder; ".." is extra
const int kSdMaxWalk = 1200;     // bounded scan even when dotfiles fill it
const int kSdMaxPath = 256;      // absolute path cap, checked before open
const int kSdNamePool = 16384;   // fixed name arena, no heap per entry

void sdCopyUtf8(char *dst, size_t cap, const char *src) {
  if (cap == 0) return;
  dst[0] = 0;
  if (!src) return;
  size_t len = strlen(src);
  if (len >= cap) {
    len = cap - 1;
    while (len > 0 && ((uint8_t)src[len] & 0xC0) == 0x80) len--;
  }
  memcpy(dst, src, len);
  dst[len] = 0;
}

// Middle truncation for one-line labels, UTF-8 boundary safe.
void sdFitMiddle(const char *src, char *dst, size_t cap, int maxChars) {
  if (cap == 0) return;
  dst[0] = 0;
  if (!src) return;
  int len = (int)strlen(src);
  if (len <= maxChars && (size_t)len < cap) {
    snprintf(dst, cap, "%s", src);
    return;
  }
  if (maxChars < 8 || cap < 12) {
    sdCopyUtf8(dst, cap, src);
    return;
  }
  int head = (maxChars - 2) / 2;
  int tail = maxChars - 2 - head;
  while (head > 0 && ((uint8_t)src[head] & 0xC0) == 0x80) head--;
  int s = len - tail;
  if (s < head) s = head;
  while (s < len && ((uint8_t)src[s] & 0xC0) == 0x80) s++;
  while (s < len && (size_t)(head + 2 + (len - s)) >= cap) {
    s++;
    while (s < len && ((uint8_t)src[s] & 0xC0) == 0x80) s++;
  }
  int tlen = len - s;
  memcpy(dst, src, head);
  dst[head] = '.';
  dst[head + 1] = '.';
  memcpy(dst + head + 2, src + s, tlen);
  dst[head + 2 + tlen] = 0;
}

// Tail-aware path fit: keep the deepest components, prefixing ".." when cut.
void sdFitPathTail(const char *src, char *dst, size_t cap, int maxChars) {
  if (cap == 0) return;
  dst[0] = 0;
  if (!src) return;
  int len = (int)strlen(src);
  if (len <= maxChars && (size_t)len < cap) {
    snprintf(dst, cap, "%s", src);
    return;
  }
  if (maxChars < 8 || cap < 12) {
    sdCopyUtf8(dst, cap, src);
    return;
  }
  int leaf = len;
  while (leaf > 0 && src[leaf - 1] != '/') leaf--;
  int leafLen = len - leaf;
  if (leafLen + 3 > maxChars) {
    sdFitMiddle(src, dst, cap, maxChars);
    return;
  }
  int best = leaf;
  int comp = leaf;
  while (comp > 1) {
    int sl = comp - 2;
    while (sl >= 0 && src[sl] != '/') sl--;
    if (sl < 0) break;
    if (2 + (len - sl) > maxChars) break;
    best = sl + 1;
    comp = best;
  }
  if (best <= 0) {
    sdCopyUtf8(dst, cap, src);
    return;
  }
  snprintf(dst, cap, "..%s", src + best - 1);
}

void sdFmtBytes(uint64_t b, char *out, size_t n) {
  if (b >= 1073741824ULL) snprintf(out, n, "%.1fG", b / 1073741824.0);
  else if (b >= 1048576ULL) snprintf(out, n, "%luM", (unsigned long)(b / 1048576ULL));
  else if (b >= 1024ULL) snprintf(out, n, "%luK", (unsigned long)(b / 1024ULL));
  else snprintf(out, n, "%luB", (unsigned long)b);
}

// Action bar geometry: 3 browser buttons (SAVE/REFRESH/ROOT) or 4 viewer
// buttons (FIRST/PREV/NEXT/LAST). Drawn bounds are the hitboxes.
void sdBarRects(int W, int n, int *xs, int *ws) {
  if (n == 3) {
    if (W < 400) {
      xs[0] = 6;   ws[0] = 112;
      xs[1] = 122; ws[1] = 100;
      xs[2] = 226; ws[2] = W - 6 - 226;
    } else {
      int w3 = (W - 12 - 8) / 3;
      xs[0] = 6;            ws[0] = w3;
      xs[1] = 6 + w3 + 4;   ws[1] = w3;
      xs[2] = 6 + 2 * (w3 + 4); ws[2] = W - 6 - xs[2];
    }
  } else {
    int w4 = (W - 12 - 12) / 4;
    for (int i = 0; i < 4; i++) {
      xs[i] = 6 + i * (w4 + 4);
      ws[i] = (i == 3) ? (W - 6 - xs[i]) : w4;
    }
  }
}

bool sdJoin(char *out, size_t cap, const char *dir, const char *name) {
  int need = (int)strlen(dir) + (strcmp(dir, "/") == 0 ? 0 : 1) + (int)strlen(name);
  if (need + 1 > (int)cap) {
    if (cap) out[0] = 0;
    return false;
  }
  if (strcmp(dir, "/") == 0) snprintf(out, cap, "/%s", name);
  else snprintf(out, cap, "%s/%s", dir, name);
  return true;
}

bool sdNameOk(const char *s) {
  if (!s || !s[0]) return false;
  size_t n = strlen(s);
  if (n > 255) return false;
  if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return false;
  if (s[n - 1] == ' ' || s[n - 1] == '.') return false;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
        c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
      return false;
  }
  return true;
}
}  // namespace

void sdFiles(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int saveY = H - FOOTER_H - 28;
  const int listY = 66;
  const bool bigS = W >= 400;
  const int mxSd = bigS ? 8 : 6, padSd = bigS ? 14 : 10;
  const int rxSd = mxSd, rwSd = W - UI_GUTTER - 2 * mxSd;
  const int rowHsd = bigS ? 32 : 26, gapSd = bigS ? 6 : 5;

  static SPIClass sdSPI(VSPI);
  const uint32_t kSpeeds[] = {10000000, 4000000, 1000000};

  auto releaseSD = [&]() {
    SD.end();
    webui::sdReleased();
    sdSPI.end();
    pinMode(5, OUTPUT);
    digitalWrite(5, HIGH);
  };

  auto mountSD = [&]() -> bool {
    sdSPI.begin(18, 19, 23, 5);
    for (uint8_t i = 0; i < sizeof(kSpeeds) / sizeof(kSpeeds[0]); i++) {
      if (SD.begin(5, sdSPI, kSpeeds[i])) return true;
      SD.end();   // clear a failed init before the next speed
      webui::sdReleased();
    }
    return false;
  };

  // Error panel. Returns 1 for RETRY (tap, or 1200 ms auto-retry when on),
  // 0 for EXIT/X/BOOT (already settled). Caller owns releaseSD().
  auto showError = [&](const char *title, const char *l1, const char *l2,
                       bool autoRetry) -> int {
    const int bw = (W - 60) / 2, bh = 40, by = H - FOOTER_H - 76;
    for (;;) {
      ui.paintBackground();
      ui.header("SD CARD", true);
      int cy = 46, chh = by - 10 - cy;
      softCard(t, rxSd, cy, rwSd, chh, 8, C_PANEL, C_BAD, ui.shade(C_BG, -26));
      int ty = cy + (chh - 52) / 2;
      t.fillRoundRect(rxSd + padSd - 4, ty, 4, 24, 2, C_BAD);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_BAD, C_PANEL);
      char fitT[32], fit[72];
      ui.textFit(title, fitT, sizeof(fitT), rwSd - padSd * 2 - 8, 3);
      t.drawString(fitT, rxSd + padSd + 4, ty, 3);
      t.setTextColor(C_TEXT, C_PANEL);
      ui.textFit(l1, fit, sizeof(fit), rwSd - padSd * 2, 1);
      t.drawString(fit, rxSd + padSd, ty + 30, 1);
      t.setTextColor(C_MUTED, C_PANEL);
      ui.textFit(l2, fit, sizeof(fit), rwSd - padSd * 2, 1);
      t.drawString(fit, rxSd + padSd, ty + 44, 1);
      ui.button(20, by, bw, bh, "RETRY", 0, 2);
      ui.button(W - 20 - bw, by, bw, bh, "EXIT", 0, 2);
      ui.footer(autoRetry ? "AUTO-RETRY  TAP RETRY  X/BOOT = BACK"
                          : "TAP RETRY / EXIT   X / BOOT = BACK");
      uint32_t deadline = millis() + 1200;
      bool wasDown = false;
      int tapX = 0, tapY = 0;
      for (;;) {
        if (ssActive(ui)) continue;
        if (ssJustWoke(ui)) break;   // repaint the error panel
        if (ui.exitRequested(false)) {
          settleExit(ui);
          return 0;
        }
        if (autoRetry && (int32_t)(millis() - deadline) >= 0) return 1;
        int x = 0, y = 0;
        bool down = ui.touch().read(x, y);
        if (down) {
          if (!wasDown) {
            tapX = x;
            tapY = y;
          }
          wasDown = true;
        } else if (wasDown) {
          wasDown = false;
          if (tapY >= by && tapY < by + bh) {
            if (tapX >= 20 && tapX < 20 + bw) return 1;
            if (tapX >= W - 20 - bw && tapX < W - 20) {
              settleExit(ui);
              return 0;
            }
          }
        }
        delay(8);
      }
    }
  };

  auto drawMounting = [&]() {
    ui.paintBackground();
    ui.header("SD CARD", true);
    int cy = 46, chh = 92;
    softCard(t, rxSd, cy, rwSd, chh, 8, C_PANEL, C_GREEN_DIM,
             ui.shade(C_BG, -26));
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_AMBER, C_PANEL);
    t.drawString("MOUNTING SD...", rxSd + padSd, cy + 12, 2);
    t.setTextColor(C_MUTED, C_PANEL);
    char fit[64];
    ui.textFit("CS 5   CLK 18   MOSI 23   MISO 19", fit, sizeof(fit),
               rwSd - padSd * 2, 1);
    t.drawString(fit, rxSd + padSd, cy + 36, 1);
    t.fillRoundRect(rxSd + padSd, cy + 54, rwSd - padSd * 2, 6, 3, C_TRACK);
    t.fillRoundRect(rxSd + padSd, cy + 54, (rwSd - padSd * 2) / 3, 6, 3,
                    C_AMBER);
  };

  for (;;) {
    drawMounting();
    if (mountSD()) break;
    releaseSD();
    if (showError("MOUNT FAILED", "no card or FAT32 mount failed",
                  "insert FAT32 card, 32 GB or less", true) == 0) {
      releaseSD();
      return;
    }
  }

  // Raw sector probe: SD.cardType() is cached at mount, so a pulled card only
  // shows up when a transfer fails.
  alignas(4) static uint8_t probeBuf[512];
  auto cardAlive = [&]() -> bool {
    if (SD.cardType() == CARD_NONE) return false;
    return SD.readRAW(probeBuf, 0);
  };

  char cardInfo[64];
  auto refreshCardInfo = [&]() {
    uint8_t ct = SD.cardType();
    const char *tn = ct == CARD_MMC ? "MMC" : (ct == CARD_SD ? "SD" :
                     (ct == CARD_SDHC ? "SDHC" : (ct == CARD_NONE ? "NO CARD" : "UNKNOWN")));
    uint64_t tot = SD.totalBytes();
    if (tot == 0) tot = SD.cardSize();
    uint64_t used = SD.usedBytes();
    uint64_t fr = tot > used ? tot - used : 0;
    char tbuf[16], fbuf[16];
    sdFmtBytes(tot, tbuf, sizeof(tbuf));
    sdFmtBytes(fr, fbuf, sizeof(fbuf));
    snprintf(cardInfo, sizeof(cardInfo), "%s %s free %s", tn, tbuf, fbuf);
  };
  refreshCardInfo();

  struct Entry {
    uint32_t size;
    uint16_t off;
    uint8_t flags;   // bit0 dir, bit1 ".."
  };
  static Entry ents[kSdMaxEntries + 1];
  static char namePool[kSdNamePool];
  static char path[kSdMaxPath];
  int count = 0, poolUsed = 0;
  bool more = false;
  const int listTop = listY, listBottom = saveY - 6;
  const int listAvail = listBottom - listTop;
  int perPage = (listAvail + gapSd) / (rowHsd + gapSd);
  if (perPage < 1) perPage = 1;
  const int gridHeight = perPage * rowHsd + (perPage - 1) * gapSd;
  const int listStart = listTop + (listAvail - gridHeight) / 2;
  int page = 0;
  int pageStack[12];
  int depth = 0;
  strcpy(path, "/");
  char notice[40];
  bool noticeOk = false;
  notice[0] = 0;
  uint32_t noticeUntil = 0;
  uint32_t toastUntil = 0;
  bool toastOk = false;

  auto entName = [&](const Entry &e) -> const char * { return namePool + e.off; };
  auto isUp = [&](const Entry &e) -> bool { return (e.flags & 2) != 0; };
  auto isDir = [&](const Entry &e) -> bool { return (e.flags & 1) != 0; };
  auto setNotice = [&](const char *msg, bool ok = false) {
    sdCopyUtf8(notice, sizeof(notice), msg);
    noticeOk = ok;
    noticeUntil = millis() + 1500;
    toastUntil = 0;
  };

  auto savedCredCount = [&]() -> int {
    Preferences p;
    String log;
    if (p.begin("cydsavedLogins", true)) {
      log = p.getString("log", "");
      p.end();
    } else if (p.begin("cydcreds", true)) {
      log = p.getString("log", "");
      p.end();
    }
    int c = 0;
    for (int i = 0; i < (int)log.length(); i++) if (log[i] == '\n') c++;
    return c;
  };

  // Returns 1 loaded, 0 open failure (state untouched), -1 exit requested.
  auto loadDir = [&](const char *target, int restorePage) -> int {
    File dir = SD.open(target);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return 0;
    }
    count = 0;
    poolUsed = 0;
    more = false;
    notice[0] = 0;
    noticeUntil = 0;
    bool hasUp = strcmp(target, "/") != 0;
    if (hasUp) {
      memcpy(namePool, "..", 3);
      poolUsed = 3;
      ents[0].size = 0;
      ents[0].off = 0;
      ents[0].flags = 3;   // dir + ".."
      count = 1;
    }
    int walked = 0;
    for (;;) {
      if ((walked & 15) == 0 && ui.exitRequested(false)) {
        dir.close();
        return -1;
      }
      File f = dir.openNextFile();
      if (!f) break;
      walked++;
      if (walked > kSdMaxWalk) {
        more = true;
        f.close();
        break;
      }
      if ((walked & 15) == 0) yield();
      const char *nm = f.name();
      bool skip = (!nm || !nm[0] || nm[0] == '.');
      if (!skip) {
        int real = count - (hasUp ? 1 : 0);
        if (real >= kSdMaxEntries) {
          more = true;
          f.close();
          break;
        }
        int nl = (int)strlen(nm);
        if (nl > 255) {
          nl = 255;
          while (nl > 0 && ((uint8_t)nm[nl] & 0xC0) == 0x80) nl--;
        }
        if (poolUsed + nl + 1 > kSdNamePool) {
          more = true;
          f.close();
          break;
        }
        Entry &e = ents[count];
        e.off = (uint16_t)poolUsed;
        memcpy(namePool + poolUsed, nm, nl);
        namePool[poolUsed + nl] = 0;
        poolUsed += nl + 1;
        e.size = f.size();
        e.flags = f.isDirectory() ? 1 : 0;
        count++;
      }
      f.close();
    }
    if (!cardAlive()) {
      dir.close();
      return 0;
    }
    dir.close();
    // ".." first, dirs before files, case-insensitive, strcmp tiebreak.
    auto before = [&](const Entry &a, const Entry &b) {
      bool au = isUp(a), bu = isUp(b);
      if (au != bu) return au;
      bool ad = isDir(a), bd = isDir(b);
      if (ad != bd) return ad;
      int c = strcasecmp(entName(a), entName(b));
      if (c != 0) return c < 0;
      return strcmp(entName(a), entName(b)) < 0;
    };
    for (int i = 1; i < count; i++) {
      Entry key = ents[i];
      int j = i - 1;
      while (j >= 0 && before(key, ents[j])) {
        ents[j + 1] = ents[j];
        j--;
      }
      ents[j + 1] = key;
      if ((i & 15) == 0) yield();
    }
    int pages = (count + perPage - 1) / perPage;
    if (pages < 1) pages = 1;
    page = restorePage;
    if (page < 0) page = 0;
    if (page >= pages) page = pages - 1;
    if (target != path) snprintf(path, sizeof(path), "%s", target);
    return 1;
  };

  // Card-lost recovery: auto-retries mount every 1200 ms, reloads the old
  // folder (or root). True = browser state ready, false = leave the module.
  auto handleCardLost = [&]() -> bool {
    releaseSD();
    for (;;) {
      if (showError("CARD LOST", "card removed or unreadable",
                    "reinsert card - auto-retry", true) == 0) {
        releaseSD();
        return false;
      }
      for (;;) {
        drawMounting();
        if (!mountSD()) {
          releaseSD();
          break;   // back to the CARD LOST screen
        }
        refreshCardInfo();
        int r = loadDir(path, page);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return false;
        }
        if (r == 0) {
          depth = 0;
          r = loadDir("/", 0);
        }
        if (r == 1) return true;
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return false;
        }
        releaseSD();
        if (showError("READ FAILED", "card mounted, folders unreadable",
                      "reinsert it, then tap RETRY", false) == 0) {
          releaseSD();
          return false;
        }
      }
    }
  };

  // Non-card read failure: explicit RETRY reloads this folder (or root).
  auto handleReadFailed = [&](const char *detail) -> bool {
    for (;;) {
      if (showError("READ FAILED", detail, "tap RETRY to reload folder", false) == 0) {
        releaseSD();
        return false;
      }
      int r = loadDir(path, page);
      if (r == -1) {
        settleExit(ui);
        releaseSD();
        return false;
      }
      if (r == 0) {
        depth = 0;
        r = loadDir("/", 0);
      }
      if (r == 1) return true;
      if (r == -1) {
        settleExit(ui);
        releaseSD();
        return false;
      }
    }
  };

  auto failOpen = [&](const char *detail) -> bool {
    if (!cardAlive()) return handleCardLost();
    return handleReadFailed(detail);
  };

  auto draw = [&]() {
    ui.paintBackground();
    ui.header("SD CARD", true);
    t.setTextDatum(TL_DATUM);
    char fitPath[128];
    sdFitPathTail(path, fitPath, sizeof(fitPath), (W - 24) / 6);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(fitPath, 12, 36, 1);

    int pages = (count + perPage - 1) / perPage;
    if (pages < 1) pages = 1;
    int shown = count - ((count > 0 && isUp(ents[0])) ? 1 : 0);
    char right[48];
    if (notice[0]) {
      snprintf(right, sizeof(right), "%s", notice);
    } else if (more) {
      if (pages > 1) snprintf(right, sizeof(right), "first %d  %d/%d", shown, page + 1, pages);
      else snprintf(right, sizeof(right), "first %d", shown);
    } else {
      if (pages > 1) snprintf(right, sizeof(right), "%d items  %d/%d", shown, page + 1, pages);
      else snprintf(right, sizeof(right), "%d items", shown);
    }
    char fitR[48];
    ui.textFit(right, fitR, sizeof(fitR), 132, 1);
    int rpx = (int)strlen(fitR) * 6;
    char fitInfo[64];
    ui.textFit(cardInfo, fitInfo, sizeof(fitInfo), W - 24 - rpx - 8, 1);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString(fitInfo, 12, 50, 1);
    t.setTextDatum(TR_DATUM);
    t.setTextColor(notice[0] ? (noticeOk ? C_GOOD : C_BAD) : C_MUTED, C_BG);
    t.drawString(fitR, W - 12, 50, 1);
    t.setTextDatum(TL_DATUM);

    int rowsDrawn = 0;
    const uint16_t lipS = ui.shade(C_BG, -26);
    for (int i = 0; i < perPage; i++) {
      int n = page * perPage + i;
      if (n >= count) break;
      int ry = listStart + i * (rowHsd + gapSd);
      softCard(t, rxSd, ry, rwSd, rowHsd, 6, C_PANEL, C_GREEN_DIM, lipS);
      const Entry &e = ents[n];
      const char *nm = entName(e);
      bool up = isUp(e);
      bool dir = isDir(e);
      t.setTextDatum(TL_DATUM);
      t.setTextColor((dir || up) ? C_AMBER : C_TEXT, C_PANEL);
      char line[272], fitLine[80];
      if (dir && !up) snprintf(line, sizeof(line), "%s/", nm);
      else snprintf(line, sizeof(line), "%s", nm);
      int nameMax = rwSd - padSd * 2 - ((dir || up) ? 0 : 46);
      ui.textFit(line, fitLine, sizeof(fitLine), nameMax, 1);
      int ty = ry + (rowHsd - 8) / 2;
      t.drawString(fitLine, rxSd + padSd, ty, 1);
      if (!dir && !up) {
        char szb[16];
        sdFmtBytes(e.size, szb, sizeof(szb));
        t.setTextColor(C_MUTED, C_PANEL);
        t.setTextDatum(TR_DATUM);
        t.drawString(szb, rxSd + rwSd - padSd, ty, 1);
        t.setTextDatum(TL_DATUM);
      }
      rowsDrawn++;
    }
    if (rowsDrawn == 0) {
      int cy = listStart, chh = 64;
      softCard(t, rxSd, cy, rwSd, chh, 8, C_PANEL, C_GREEN_DIM, lipS);
      t.setTextDatum(TC_DATUM);
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString("(empty)", rxSd + rwSd / 2, cy + 14, 2);
      char ehf[48];
      ui.textFit("no readable files in this folder", ehf, sizeof(ehf),
                 rwSd - padSd * 2, 1);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString(ehf, rxSd + rwSd / 2, cy + 38, 1);
      t.setTextDatum(TL_DATUM);
    }
    if (count > perPage) {
      // Rail lives inside [W - UI_GUTTER, W), same band as the tap test.
      int cxg = W - UI_GUTTER / 2;
      int top = listStart, bot = listStart + gridHeight;
      t.fillTriangle(cxg - 5, top + 9, cxg + 5, top + 9, cxg, top + 1,
                     page > 0 ? C_AMBER : C_GREEN_DIM);
      t.fillTriangle(cxg - 5, bot - 9, cxg + 5, bot - 9, cxg, bot - 1,
                     page + 1 < pages ? C_AMBER : C_GREEN_DIM);
      int trackY = top + 16, trackH = gridHeight - 32;
      if (trackH < 4) trackH = 4;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * perPage / count;
      if (knobH < 10) knobH = 10;
      if (knobH > trackH) knobH = trackH;
      int knobY = trackY + (pages > 1 ? (trackH - knobH) * page / (pages - 1) : 0);
      t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
    }

    int ax[3], aw[3];
    sdBarRects(W, 3, ax, aw);
    if (toastUntil && (int32_t)(millis() - toastUntil) < 0) {
      uint16_t f = toastOk ? C_GOOD : C_BAD;
      t.fillRoundRect(ax[0], saveY, aw[0], 24, 5, f);
      ui.termText(toastOk ? "SAVED" : "FAILED", ax[0] + aw[0] / 2, saveY + 4, 2,
                  C_BG, f, TC_DATUM);
    } else {
      t.fillRoundRect(ax[0], saveY, aw[0], 24, 5, C_AMBER);
      ui.termText("SAVE LOG", ax[0] + aw[0] / 2, saveY + 4, 2, C_BG, C_AMBER, TC_DATUM);
    }
    ui.button(ax[1], saveY, aw[1], 24, "REFRESH", 0, 2);
    ui.button(ax[2], saveY, aw[2], 24, "ROOT", 0, 2);
    ui.footer("TAP=OPEN HOLD=MENU RAIL=PAGE X=BACK");
  };

  // Long-press action sheet: INFO / RENAME / DELETE / NEW FOLDER + CANCEL.
  // name == nullptr means only NEW FOLDER (empty space or ".." row). Returns
  // 0 INFO, 1 RENAME, 2 DELETE, 3 NEW FOLDER, -1 cancel.
  const uint16_t lipSd = ui.shade(C_BG, -26);
  auto actionMenu = [&](const char *name, bool entryDir) -> int {
    const bool has = name != nullptr;
    const int gapB = 6;
    const int btnH = bigS ? 38 : 30;
    const int bx = rxSd + padSd, bw = rwSd - 2 * padSd;
    const int colW = (bw - gapB) / 2;
    const int cy = 38;
    const int chh = bigS ? 42 : 34;
    const int by = cy + chh + gapB;
    const int y2 = by + btnH + gapB, y3 = y2 + btnH + gapB;
    auto drawSheet = [&]() {
      ui.paintBackground();
      ui.header("ACTIONS", true);
      softCard(t, rxSd, cy, rwSd, chh, 8, C_PANEL, C_GREEN_DIM, lipSd);
      char fitNm[48];
      fitFont2(t, has ? name : "New folder", fitNm, sizeof(fitNm),
               rwSd - padSd * 2);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(has && entryDir ? C_AMBER : C_TEXT, C_PANEL);
      t.drawString(fitNm, rxSd + padSd, cy + (bigS ? 6 : 4), 2);
      t.setTextColor(C_MUTED, C_PANEL);
      if (has) {
        t.drawString(entryDir ? "folder" : "file", rxSd + padSd,
                     cy + (bigS ? 26 : 21), 1);
      } else {
        char pf[80];
        sdFitPathTail(path, pf, sizeof(pf), (rwSd - padSd * 2) / 6);
        t.drawString(pf, rxSd + padSd, cy + (bigS ? 26 : 21), 1);
      }
      if (has) {
        ui.button(bx, by, colW, btnH, "INFO", 0, 2);
        ui.button(bx + colW + gapB, by, colW, btnH, "RENAME", 0, 2);
        ui.button(bx, y2, colW, btnH, "DELETE", 0, 2);
        ui.button(bx + colW + gapB, y2, colW, btnH, "NEW FOLDER", 0, 2);
        ui.button(bx, y3, bw, btnH, "CANCEL", 0, 2);
      } else {
        ui.button(bx, by, bw, btnH, "NEW FOLDER", 0, 2);
        ui.button(bx, by + btnH + gapB, bw, btnH, "CANCEL", 0, 2);
      }
      ui.footer("TAP = CHOOSE   X / BOOT = CANCEL");
    };
    drawSheet();
    for (;;) {
      int tx = 0, ty = 0;
      int r = ssWaitTapDraw(ui, tx, ty, true, drawSheet);
      if (r != SS_WAIT_TAP) return -1;
      if (has) {
        if (ty >= by && ty < by + btnH) {
          if (tx >= bx && tx < bx + colW) return 0;
          if (tx >= bx + colW + gapB && tx < bx + 2 * colW + gapB) return 1;
        } else if (ty >= y2 && ty < y2 + btnH) {
          if (tx >= bx && tx < bx + colW) return 2;
          if (tx >= bx + colW + gapB && tx < bx + 2 * colW + gapB) return 3;
        } else if (ty >= y3 && ty < y3 + btnH) {
          if (tx >= bx && tx < bx + bw) return -1;
        }
      } else {
        if (ty >= by && ty < by + btnH && tx >= bx && tx < bx + bw) return 3;
        int cy2 = by + btnH + gapB;
        if (ty >= cy2 && ty < cy2 + btnH && tx >= bx && tx < bx + bw) return -1;
      }
    }
  };

  // Delete confirmation: CANCEL is the left/default button, DELETE right.
  auto confirmDelete = [&](const char *name, bool dir) -> bool {
    const int cy = 44;
    const int chh = bigS ? 96 : 76;
    const int bh = bigS ? 40 : 34;
    const int gapB = 6;
    const int bw2 = (rwSd - 2 * padSd - gapB) / 2;
    const int by = cy + chh + 8;
    const int bx0 = rxSd + padSd, bx1 = bx0 + bw2 + gapB;
    const int bx1w = rxSd + rwSd - padSd - bx1;
    auto drawConfirm = [&]() {
      ui.paintBackground();
      ui.header("DELETE", true);
      softCard(t, rxSd, cy, rwSd, chh, 8, C_PANEL, C_BAD, lipSd);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_BAD, C_PANEL);
      char fitNm[48];
      fitFont2(t, name, fitNm, sizeof(fitNm), rwSd - padSd * 2);
      t.drawString(fitNm, rxSd + padSd, cy + 8, 2);
      t.setTextColor(C_TEXT, C_PANEL);
      char msg[72], fitMsg[72];
      snprintf(msg, sizeof(msg), "%s",
               dir ? "Remove this empty folder?" : "Delete this file permanently?");
      ui.textFit(msg, fitMsg, sizeof(fitMsg), rwSd - padSd * 2, 1);
      t.drawString(fitMsg, rxSd + padSd, cy + (bigS ? 38 : 32), 1);
      ui.button(bx0, by, bw2, bh, "CANCEL", 0, 2);
      ui.button(bx1, by, bx1w, bh, "DELETE", 0, 2);
      ui.footer("TAP TO CHOOSE   X / BOOT = CANCEL");
    };
    drawConfirm();
    for (;;) {
      int tx = 0, ty = 0;
      int r = ssWaitTapDraw(ui, tx, ty, true, drawConfirm);
      if (r != SS_WAIT_TAP) return false;
      if (ty >= by && ty < by + bh) {
        if (tx >= bx0 && tx < bx0 + bw2) return false;
        if (tx >= bx1 && tx < bx1 + bx1w) return true;
      }
    }
  };

  // INFO overlay: full name (wrapped), type, size and path (wrapped).
  auto showInfo = [&](const char *name, bool entryDir, uint32_t size,
                      const char *full) -> void {
    auto drawInfo = [&]() {
      ui.paintBackground();
      ui.header("INFO", true);
      const int topI = 38;
      const int bottomLim = H - FOOTER_H - 4;
      const int innerW = rwSd - padSd * 2;
      const int maxC = innerW / 6;
      t.setTextDatum(TL_DATUM);
      // Name card.
      int y = topI;
      softCard(t, rxSd, y, rwSd, 40, 8, C_PANEL, C_GREEN_DIM, lipSd);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString("NAME", rxSd + padSd, y + 5, 1);
      t.setTextColor(entryDir ? C_AMBER : C_TEXT, C_PANEL);
      if (t.textWidth(name, 2) <= innerW) {
        t.drawString(name, rxSd + padSd, y + 16, 2);
      } else if ((int)strlen(name) <= maxC) {
        t.drawString(name, rxSd + padSd, y + 20, 1);
      } else {
        drawWrapped(t, name, rxSd + padSd, y + 16, maxC, 2, 10,
                    entryDir ? C_AMBER : C_TEXT, C_PANEL);
      }
      // Type and size cards sit side by side.
      y += 44;
      const int gapC = 6;
      const int halfW = (rwSd - gapC) / 2;
      softCard(t, rxSd, y, halfW, 30, 6, C_PANEL, C_GREEN_DIM, lipSd);
      softCard(t, rxSd + halfW + gapC, y, rwSd - halfW - gapC, 30, 6, C_PANEL,
               C_GREEN_DIM, lipSd);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString("TYPE", rxSd + padSd, y + 4, 1);
      t.drawString("SIZE", rxSd + halfW + gapC + padSd, y + 4, 1);
      char szb[16];
      if (entryDir) snprintf(szb, sizeof(szb), "-");
      else sdFmtBytes(size, szb, sizeof(szb));
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString(entryDir ? "folder" : "file", rxSd + padSd, y + 16, 1);
      t.drawString(szb, rxSd + halfW + gapC + padSd, y + 16, 1);
      // Path card: wrapped across the remaining space.
      y += 34;
      int pathH = bottomLim - y;
      if (pathH > 24) {
        softCard(t, rxSd, y, rwSd, pathH, 8, C_PANEL, C_GREEN_DIM, lipSd);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString("PATH", rxSd + padSd, y + 5, 1);
        int lines = (pathH - 20) / 10;
        if (lines < 1) lines = 1;
        if (lines > 8) lines = 8;
        drawWrapped(t, full, rxSd + padSd, y + 17, maxC, lines, 10, C_TEXT,
                    C_PANEL);
      }
      ui.footer("TAP / X = CLOSE");
    };
    drawInfo();
    int tx = 0, ty = 0;
    ssWaitTapDraw(ui, tx, ty, true, drawInfo);
  };

  // Returns 1 to redraw the browser, 0 to leave the module.
  auto view = [&](const char *full) -> int {
    static char buf[6145];
    static uint16_t lineOff[260];
    static uint16_t rowOff[600];
    static uint8_t rowLen[600];
    static char hexRows[8][44];
    File f = SD.open(full);
    if (!f) {
      if (!cardAlive()) {
        if (handleCardLost()) return 1;
        return 0;
      }
      if (showError("READ FAILED", "file could not be opened",
                    "it may have been removed", false) == 0) return 0;
      return 1;
    }
    size_t sz = f.size();
    // Sniff the first 512 bytes: any NUL or >12.5% C0 controls = binary.
    size_t sampleLen = sz < 512 ? sz : 512;
    size_t got = 0;
    if (sampleLen > 0) got = f.read((uint8_t *)buf, sampleLen);
    if (sampleLen > 0 && got == 0) {
      f.close();
      if (!cardAlive()) {
        if (handleCardLost()) return 1;
        return 0;
      }
      if (showError("READ FAILED", "file could not be read",
                    "it may have been removed", false) == 0) return 0;
      return 1;
    }
    int nul = 0, susp = 0;
    for (size_t i = 0; i < got; i++) {
      uint8_t c = (uint8_t)buf[i];
      if (c == 0) nul++;
      else if (c < 0x20 && c != '\t' && c != '\r' && c != '\n') susp++;
      if ((i & 255) == 255) yield();
    }
    bool binary = nul > 0 || (susp * 8 > (int)got);
    if (sz == 0) binary = false;

    char fitPath[128];
    sdFitPathTail(full, fitPath, sizeof(fitPath), (W - 24) / 6);

    if (binary) {
      size_t pn = sz < 64 ? sz : 64;
      if (pn > got) pn = got;
      int hexN = (int)((pn + 7) / 8);
      for (int r = 0; r < hexN; r++) {
        int base = r * 8;
        char *p = hexRows[r];
        int pos = snprintf(p, 44, "%04X  ", base);
        for (int i = 0; i < 8; i++) {
          if (base + i < (int)pn)
            pos += snprintf(p + pos, 44 - pos, "%02X ", (uint8_t)buf[base + i]);
          else
            pos += snprintf(p + pos, 44 - pos, "   ");
        }
        for (int i = 0; i < 8 && base + i < (int)pn; i++) {
          uint8_t c = (uint8_t)buf[base + i];
          p[pos++] = (c >= 32 && c < 127) ? (char)c : '.';
        }
        p[pos] = 0;
        if ((r & 3) == 3) yield();
      }
      f.close();
      char szb[16];
      sdFmtBytes(sz, szb, sizeof(szb));
      uint32_t lastProbe = millis();
      for (;;) {
        ui.paintBackground();
        ui.header("VIEW", true);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(fitPath, 12, 36, 1);
        char lmeta[48], rmeta[24];
        snprintf(lmeta, sizeof(lmeta), "BINARY %s", szb);
        snprintf(rmeta, sizeof(rmeta), "%uB hex", (unsigned)pn);
        int rpx = (int)strlen(rmeta) * 6;
        char fitL[48];
        ui.textFit(lmeta, fitL, sizeof(fitL), W - 24 - rpx - 8, 1);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString(fitL, 12, 50, 1);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(C_AMBER, C_BG);
        t.drawString(rmeta, W - 12, 50, 1);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_AMBER, C_BG);
        t.drawString("BINARY FILE", 12, 60, 2);
        char line[80];
        t.setTextColor(C_TEXT, C_BG);
        snprintf(line, sizeof(line), "size %lu bytes - not text", (unsigned long)sz);
        t.drawString(line, 12, 80, 1);
        t.setTextColor(C_MUTED, C_BG);
        snprintf(line, sizeof(line), "hex preview: first %u bytes", (unsigned)pn);
        t.drawString(line, 12, 92, 1);
        t.setTextColor(C_TEXT, C_BG);
        for (int r = 0; r < hexN && r < 8; r++) t.drawString(hexRows[r], 10, 104 + r * 11, 1);
        ui.button(6, saveY, W - 12, 24, "BACK", 0, 2);
        ui.footer("TAP BACK OR X / BOOT = BROWSER");
        bool wasDown = false;
        int tapX = 0, tapY = 0;
        for (;;) {
          if (ssActive(ui)) continue;
          if (ssJustWoke(ui)) break;
          if (ui.exitRequested(false)) {
            settleExit(ui);
            return 1;
          }
          if (millis() - lastProbe > 700) {
            lastProbe = millis();
            if (!cardAlive()) {
              if (handleCardLost()) return 1;
              return 0;
            }
          }
          int x = 0, y = 0;
          bool down = ui.touch().read(x, y);
          if (down) {
            if (!wasDown) {
              tapX = x;
              tapY = y;
            }
            wasDown = true;
          } else if (wasDown) {
            wasDown = false;
            if (tapY >= saveY && tapY < saveY + 24 && tapX >= 6 &&
                tapX < W - 6) {
              settleExit(ui);
              return 1;
            }
          }
          delay(8);
        }
      }
    }

    if (sz == 0) {
      f.close();
      for (;;) {
        (void)ssJustWoke(ui);
        ui.paintBackground();
        ui.header("VIEW", true);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(fitPath, 12, 36, 1);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString("TEXT 0B", 12, 50, 1);
        t.drawString("(empty)", 12, 64, 2);
        ui.footer("TAP / X / BOOT = BACK");
        for (;;) {
          if (ssActive(ui)) continue;
          if (ssJustWoke(ui)) break;
          if (ui.exitRequested(true)) {
            settleExit(ui);
            return 1;
          }
          delay(8);
        }
      }
    }

    // Text: whole file when it fits, else the newest 6144 bytes (tail).
    const size_t kTailCap = sizeof(buf) - 1;
    bool truncated = sz > kTailCap;
    size_t n = 0;
    if (!truncated) {
      if (f.seek(0)) n = f.read((uint8_t *)buf, kTailCap);
    } else {
      f.seek(sz - kTailCap);
      char c0 = 0;
      size_t skipped = 0;
      while (f.available() && skipped < 1024) {
        c0 = (char)f.read();
        skipped++;
        if (c0 == '\n') break;
        if ((skipped & 127) == 0) yield();
      }
      if (c0 != '\n') f.seek(sz - kTailCap);
      n = f.read((uint8_t *)buf, kTailCap);
    }
    f.close();
    if (n == 0) {
      if (!cardAlive()) {
        if (handleCardLost()) return 1;
        return 0;
      }
      if (showError("READ FAILED", "file could not be read",
                    "it may have been removed", false) == 0) return 0;
      return 1;
    }
    for (size_t i = 0; i < n; i++) {
      if (buf[i] == '\t') buf[i] = ' ';
      if ((i & 1023) == 1023) yield();
    }
    // Keep the newest 260 physical lines.
    size_t start = 0;
    int seen = 0;
    for (size_t i = n; i > 0;) {
      size_t s = i - 1;
      while (s > 0 && buf[s - 1] != '\n') s--;
      if (++seen == 260) {
        start = s;
        break;
      }
      if (s == 0) break;
      i = s;
    }
    int lines = 0;
    for (size_t i = start; i < n; i++) {
      if (i == start || buf[i - 1] == '\n') lineOff[lines++] = (uint16_t)i;
      if ((i & 1023) == 1023) yield();
    }
    bool tailCut = truncated || start > 0;
    if (start > 0) {
      n -= start;
      memmove(buf, buf + start, n);
      for (int i = 0; i < lines; i++) lineOff[i] -= (uint16_t)start;
    }
    buf[n] = 0;
    // Wrap from the newest end backwards so the 600-row budget drops the
    // oldest wrapped rows, never the tail; then reverse into reading order.
    int cols = (W - 20) / 6;
    if (cols < 16) cols = 16;
    if (cols > 104) cols = 104;
    int nrows = 0;
    for (int li = lines - 1; li >= 0 && nrows < 600; li--) {
      int s = lineOff[li];
      int e = (li + 1 < lines) ? lineOff[li + 1] : (int)n;
      while (e > s && (buf[e - 1] == '\n' || buf[e - 1] == '\r')) e--;
      if (e <= s) {
        rowOff[nrows] = (uint16_t)s;
        rowLen[nrows] = 0;
        nrows++;
        continue;
      }
      int end = e;
      while (end > s && nrows < 600) {
        int st = end - cols;
        if (st < s) st = s;
        while (st < end && ((uint8_t)buf[st] & 0xC0) == 0x80) st++;
        if (st >= end) {
          st = end - 1;
          while (st > s && ((uint8_t)buf[st] & 0xC0) == 0x80) st--;
        }
        rowOff[nrows] = (uint16_t)st;
        rowLen[nrows] = (uint8_t)(end - st);
        nrows++;
        end = st;
      }
      if ((li & 31) == 0) yield();
    }
    for (int a = 0, b = nrows - 1; a < b; a++, b--) {
      uint16_t to = rowOff[a]; rowOff[a] = rowOff[b]; rowOff[b] = to;
      uint8_t tl = rowLen[a]; rowLen[a] = rowLen[b]; rowLen[b] = tl;
    }
    if (nrows == 0) {   // only blank content still yields rows; guard anyway
      for (;;) {
        (void)ssJustWoke(ui);
        ui.paintBackground();
        ui.header("VIEW", true);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(fitPath, 12, 36, 1);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString("(empty)", 12, 64, 2);
        ui.footer("TAP / X / BOOT = BACK");
        for (;;) {
          if (ssActive(ui)) continue;
          if (ssJustWoke(ui)) break;
          if (ui.exitRequested(true)) {
            settleExit(ui);
            return 1;
          }
          delay(8);
        }
      }
    }

    char szb[16];
    sdFmtBytes(sz, szb, sizeof(szb));
    char lmeta[48];
    snprintf(lmeta, sizeof(lmeta), "TEXT %s%s", szb, tailCut ? " TAIL 260L" : "");
    const int topY = 58, lineH = 14;
    int bodyBottom = saveY - 2;
    int vpH = (bodyBottom - topY) / lineH;
    if (vpH < 1) vpH = 1;
    int vpages = (nrows + vpH - 1) / vpH;
    if (vpages < 1) vpages = 1;
    int splitY = (topY + bodyBottom) / 2;
    int vp = tailCut ? vpages - 1 : 0;
    if (vp < 0) vp = 0;
    if (vp >= vpages) vp = vpages - 1;
    int bx[4], bw4[4];
    sdBarRects(W, 4, bx, bw4);
    uint32_t lastProbe = millis();
    for (;;) {
      ui.paintBackground();
      ui.header("VIEW", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GREEN, C_BG);
      t.drawString(fitPath, 12, 36, 1);
      int first = vp * vpH + 1;
      int last = vp * vpH + vpH;
      if (last > nrows) last = nrows;
      char rmeta[40];
      snprintf(rmeta, sizeof(rmeta), "p%d/%d L%d-%d/%d", vp + 1, vpages, first, last, nrows);
      int rpx = (int)strlen(rmeta) * 6;
      char fitL[48];
      ui.textFit(lmeta, fitL, sizeof(fitL), W - 24 - rpx - 8, 1);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString(fitL, 12, 50, 1);
      t.setTextDatum(TR_DATUM);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(rmeta, W - 12, 50, 1);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, C_BG);
      for (int i = 0; i < vpH; i++) {
        int ri = vp * vpH + i;
        if (ri >= nrows) break;
        char line[112];
        int len = rowLen[ri];
        if (len > 104) len = 104;
        memcpy(line, buf + rowOff[ri], len);
        line[len] = 0;
        t.drawString(line, 10, topY + i * lineH, 1);
      }
      bool canPrev = vp > 0;
      bool canNext = vp + 1 < vpages;
      ui.button(bx[0], saveY, bw4[0], 24, "FIRST", canPrev ? 0 : 2, 2);
      ui.button(bx[1], saveY, bw4[1], 24, "PREV", canPrev ? 0 : 2, 2);
      ui.button(bx[2], saveY, bw4[2], 24, "NEXT", canNext ? 0 : 2, 2);
      ui.button(bx[3], saveY, bw4[3], 24, "LAST", canNext ? 0 : 2, 2);
      ui.footer("TAP TOP=PREV BOTTOM=NEXT  X/BOOT=BACK");
      bool wasDown = false;
      int tapX = 0, tapY = 0;
      for (;;) {
        if (ssActive(ui)) continue;
        if (ssJustWoke(ui)) break;
        if (ui.exitRequested(false)) {
          settleExit(ui);
          return 1;
        }
        if (millis() - lastProbe > 700) {
          lastProbe = millis();
          if (!cardAlive()) {
            if (handleCardLost()) return 1;
            return 0;
          }
        }
        int px = 0, py = 0;
        bool down = ui.touch().read(px, py);
        if (down) {
          if (!wasDown) {
            tapX = px;
            tapY = py;
          }
          wasDown = true;
        } else if (wasDown) {
          wasDown = false;
          px = tapX;
          py = tapY;
          int nvp = vp;
          if (py >= saveY && py < saveY + 24) {
            for (int i = 0; i < 4; i++) {
              if (px < bx[i] || px >= bx[i] + bw4[i]) continue;
              if (i == 0 && canPrev) nvp = 0;
              else if (i == 1 && canPrev) nvp = vp - 1;
              else if (i == 2 && canNext) nvp = vp + 1;
              else if (i == 3 && canNext) nvp = vpages - 1;
              break;
            }
          } else if (py >= topY && py <= bodyBottom) {
            if (py < splitY) {
              if (canPrev) nvp = vp - 1;
            } else {
              if (canNext) nvp = vp + 1;
            }
          }
          if (nvp != vp) {
            vp = nvp;
            break;   // redraw page
          }
        }
        delay(8);
      }
    }
  };

  int lr = loadDir("/", 0);
  if (lr == -1) {
    settleExit(ui);
    releaseSD();
    return;
  }
  if (lr == 0) {
    if (!failOpen("root folder could not be opened")) {
      releaseSD();
      return;
    }
  }
  draw();

  uint32_t lastProbe = millis();
  bool listWasDown = false;
  int listTapX = 0, listTapY = 0;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      draw();
      lastProbe = millis();
      ui.touch().clearLatch();
      listWasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) {
      settleExit(ui);
      releaseSD();
      return;
    }
    uint32_t now = millis();
    if ((toastUntil && (int32_t)(now - toastUntil) >= 0) ||
        (notice[0] && (int32_t)(now - noticeUntil) >= 0)) {
      toastUntil = 0;
      notice[0] = 0;
      draw();
    }
    if (now - lastProbe > 700) {
      lastProbe = now;
      if (!cardAlive()) {
        if (handleCardLost()) {
          draw();
          continue;
        }
        releaseSD();
        return;
      }
    }
    // Long-press on a row (or empty list space) opens the action sheet.
    if (ui.touch().longPress(650, 14)) {
      const TouchStats &st = ui.touch().stats();
      int px = st.lastX, py = st.lastY;
      int gridBotLp = listStart + gridHeight;
      bool inList = px >= rxSd && px < rxSd + rwSd && py >= listStart &&
                    py < gridBotLp;
      int hitN = -1;
      if (inList) {
        int relY = py - listStart;
        int row = relY / (rowHsd + gapSd);
        int inRow = relY - row * (rowHsd + gapSd);
        int n = page * perPage + row;
        if (row < perPage && inRow < rowHsd && n < count) hitN = n;
      }
      ui.touch().clearLatch();
      ui.waitRelease(700);
      listWasDown = false;
      if (!inList) continue;
      char selName[kSdMaxPath];
      selName[0] = 0;
      bool selDir = false, selUp = false;
      uint32_t selSize = 0;
      if (hitN >= 0) {
        sdCopyUtf8(selName, sizeof(selName), entName(ents[hitN]));
        selDir = isDir(ents[hitN]);
        selUp = isUp(ents[hitN]);
        selSize = ents[hitN].size;
      }
      bool hasEntry = selName[0] && !selUp;
      int act = actionMenu(hasEntry ? selName : nullptr, selDir);
      if (act == 0) {
        // INFO
        char full[kSdMaxPath];
        if (!sdJoin(full, sizeof(full), path, selName)) {
          setNotice("PATH TOO LONG");
          draw();
          continue;
        }
        showInfo(selName, selDir, selSize, full);
        draw();
        continue;
      }
      if (act == 1) {
        // RENAME: typed name must be one safe component; join onto path.
        char newName[36];
        if (!ui.textInput("RENAME", newName, sizeof(newName))) {
          draw();
          continue;
        }
        newName[sizeof(newName) - 1] = 0;
        if (!sdNameOk(newName)) {
          setNotice("BAD NAME");
          draw();
          continue;
        }
        char oldFull[kSdMaxPath], newFull[kSdMaxPath];
        if (!sdJoin(oldFull, sizeof(oldFull), path, selName) ||
            !sdJoin(newFull, sizeof(newFull), path, newName)) {
          setNotice("PATH TOO LONG");
          draw();
          continue;
        }
        if (strcmp(oldFull, newFull) == 0) {
          draw();
          continue;
        }
        if (SD.exists(newFull)) {
          setNotice("NAME EXISTS");
          draw();
          continue;
        }
        bool ok = SD.rename(oldFull, newFull);
        if (!ok && !cardAlive()) {
          if (handleCardLost()) {
            draw();
            continue;
          }
          releaseSD();
          return;
        }
        refreshCardInfo();
        int r = loadDir(path, page);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return;
        }
        if (r == 0 && !failOpen("folder could not be reopened")) {
          releaseSD();
          return;
        }
        setNotice(ok ? "RENAMED" : "RENAME FAILED", ok);
        draw();
        continue;
      }
      if (act == 2) {
        // DELETE: files go straight to confirm; folders must be empty.
        char full[kSdMaxPath];
        if (!sdJoin(full, sizeof(full), path, selName)) {
          setNotice("PATH TOO LONG");
          draw();
          continue;
        }
        if (selDir) {
          bool opened = false, empty = true;
          File d = SD.open(full);
          if (d && d.isDirectory()) {
            opened = true;
            File c = d.openNextFile();
            if (c) {
              empty = false;
              c.close();
            }
            d.close();
          } else if (d) {
            d.close();
          }
          if (!opened) {
            if (!cardAlive()) {
              if (handleCardLost()) {
                draw();
                continue;
              }
              releaseSD();
              return;
            }
            setNotice("CANNOT OPEN");
            draw();
            continue;
          }
          if (!empty) {
            setNotice("FOLDER NOT EMPTY");
            draw();
            continue;
          }
        }
        if (!confirmDelete(selName, selDir)) {
          draw();
          continue;
        }
        bool ok = selDir ? SD.rmdir(full) : SD.remove(full);
        if (!ok && !cardAlive()) {
          if (handleCardLost()) {
            draw();
            continue;
          }
          releaseSD();
          return;
        }
        refreshCardInfo();
        int r = loadDir(path, page);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return;
        }
        if (r == 0 && !failOpen("folder could not be reopened")) {
          releaseSD();
          return;
        }
        setNotice(ok ? "DELETED" : "DELETE FAILED", ok);
        draw();
        continue;
      }
      if (act == 3) {
        // NEW FOLDER in the canonical current directory.
        char newName[36];
        if (!ui.textInput("NEW FOLDER", newName, sizeof(newName))) {
          draw();
          continue;
        }
        newName[sizeof(newName) - 1] = 0;
        if (!sdNameOk(newName)) {
          setNotice("BAD NAME");
          draw();
          continue;
        }
        char full[kSdMaxPath];
        if (!sdJoin(full, sizeof(full), path, newName)) {
          setNotice("PATH TOO LONG");
          draw();
          continue;
        }
        if (SD.exists(full)) {
          setNotice("ALREADY EXISTS");
          draw();
          continue;
        }
        bool ok = SD.mkdir(full);
        if (!ok && !cardAlive()) {
          if (handleCardLost()) {
            draw();
            continue;
          }
          releaseSD();
          return;
        }
        refreshCardInfo();
        int r = loadDir(path, page);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return;
        }
        if (r == 0 && !failOpen("folder could not be reopened")) {
          releaseSD();
          return;
        }
        setNotice(ok ? "CREATED" : "CREATE FAILED", ok);
        draw();
        continue;
      }
      draw();
      continue;
    }
    int rawX = 0, rawY = 0;
    bool down = ui.touch().read(rawX, rawY);
    if (down) {
      if (!listWasDown) {
        listTapX = rawX;
        listTapY = rawY;
      }
      listWasDown = true;
      delay(6);
      continue;
    }
    if (!listWasDown) {
      delay(6);
      continue;
    }
    listWasDown = false;
    int x = listTapX, y = listTapY;
    int ax[3], aw[3];
    sdBarRects(W, 3, ax, aw);
    if (y >= saveY && y < saveY + 24) {
      if (x >= ax[0] && x < ax[0] + aw[0]) {
        if (!cardAlive()) {
          if (handleCardLost()) {
            draw();
            continue;
          }
          releaseSD();
          return;
        }
        File f = SD.open("/cyd-log.txt", FILE_APPEND);
        bool wok = false;
        if (f) {
          f.printf("\n=== session %lu s ===\n", (unsigned long)(millis() / 1000));
          f.printf("firmware %s\n", CYDRA_VERSION);
          f.printf("heap %u KB\n", (unsigned)(ESP.getFreeHeap() / 1024));
          f.printf("credentials on file: %s\n",
                   savedCredCount() ? "present (not written to SD)" : "none");
          wok = (f.getWriteError() == 0);
          f.close();
        }
        if (!wok && !cardAlive()) {
          if (handleCardLost()) {
            draw();
            continue;
          }
          releaseSD();
          return;
        }
        if (wok) refreshCardInfo();
        toastOk = wok;
        toastUntil = millis() + 800;
        notice[0] = 0;
        draw();
        continue;
      }
      if (x >= ax[1] && x < ax[1] + aw[1]) {
        int r = loadDir(path, page);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return;
        }
        if (r == 0 && !failOpen("folder could not be reopened")) {
          releaseSD();
          return;
        }
        draw();
        continue;
      }
      if (x >= ax[2] && x < ax[2] + aw[2]) {
        depth = 0;
        int r = loadDir("/", 0);
        if (r == -1) {
          settleExit(ui);
          releaseSD();
          return;
        }
        if (r == 0 && !failOpen("root folder could not be opened")) {
          releaseSD();
          return;
        }
        draw();
        continue;
      }
      continue;
    }
    int pages = (count + perPage - 1) / perPage;
    if (pages < 1) pages = 1;
    int gridBot = listStart + gridHeight;
    if (count > perPage && x >= W - UI_GUTTER && y >= listStart && y < gridBot) {
      int np = page;
      if (y < listStart + 28) np = page > 0 ? page - 1 : 0;
      else if (y >= gridBot - 28) np = page + 1 < pages ? page + 1 : pages - 1;
      if (np != page) {
        page = np;
        draw();
      }
      continue;
    }
    if (x >= rxSd && x < rxSd + rwSd && y >= listStart && y < gridBot) {
      int relY = y - listStart;
      int row = relY / (rowHsd + gapSd);
      int inRow = relY - row * (rowHsd + gapSd);
      int n = page * perPage + row;
      if (row < perPage && inRow < rowHsd && n < count) {
        const Entry &e = ents[n];
        const char *nm = entName(e);
        if (isUp(e)) {
          char parent[kSdMaxPath];
          snprintf(parent, sizeof(parent), "%s", path);
          char *sl = strrchr(parent, '/');
          if (!sl || sl == parent) strcpy(parent, "/");
          else *sl = 0;
          int restore = depth > 0 ? pageStack[depth - 1] : 0;
          int r = loadDir(parent, restore);
          if (r == -1) {
            settleExit(ui);
            releaseSD();
            return;
          }
          if (r == 1) {
            if (depth > 0) depth--;
          } else if (!failOpen("parent folder could not be opened")) {
            releaseSD();
            return;
          }
          draw();
        } else if (isDir(e)) {
          char next[kSdMaxPath];
          if (!sdJoin(next, sizeof(next), path, nm)) {
            setNotice("PATH TOO LONG");
            draw();
            continue;
          }
          if (depth >= 12) {
            setNotice("TOO DEEP");
            draw();
            continue;
          }
          int savedPage = page;
          int r = loadDir(next, 0);
          if (r == 1) {
            pageStack[depth++] = savedPage;
          } else if (r == -1) {
            settleExit(ui);
            releaseSD();
            return;
          } else if (!failOpen("folder could not be opened")) {
            releaseSD();
            return;
          }
          draw();
        } else {
          char full[kSdMaxPath];
          if (!sdJoin(full, sizeof(full), path, nm)) {
            setNotice("PATH TOO LONG");
            draw();
            continue;
          }
          if (view(full) == 0) {
            releaseSD();
            return;
          }
          draw();
        }
      }
    }
  }
}

// --------------------------------------------------------------- BLE keys
namespace {
const uint8_t kKeyMap[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19,
    0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
    0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75,
    0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01,
    0x75, 0x03, 0x91, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25,
    0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0};

volatile bool gBleLinked = false;   // encrypted + subscribed, safe to type
volatile bool gBleConn = false;     // link up, pairing may still be pending
char gBleHost[20] = "waiting";

class KeyServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *, ble_gap_conn_desc *d) override {
    gBleConn = true;
    gBleLinked = false;
    // iOS does not start pairing by itself for every HID peripheral: it
    // connects, reads the report map, and then waits for the device to ask for
    // security. Without this the iPhone sits on an unencrypted link and every
    // keystroke is dropped by the READ_ENC report characteristic.
    if (d) NimBLEDevice::startSecurity(d->conn_handle);
    if (d) {
      const uint8_t *a = d->peer_ota_addr.val;
      snprintf(gBleHost, sizeof(gBleHost), "%02X:%02X:%02X:%02X:%02X:%02X",
               a[5], a[4], a[3], a[2], a[1], a[0]);
    }
  }
  // The HID report characteristics are READ_ENC, so a host that connects
  // without bonding can read nothing and types nothing. Only arm the keys
  // once the link is actually encrypted.
  void onAuthenticationComplete(ble_gap_conn_desc *d) override {
    gBleLinked = d && d->sec_state.encrypted;
  }
  void onDisconnect(NimBLEServer *) override {
    gBleLinked = false;
    gBleConn = false;
    // advertiseOnDisconnect(true) restarts advertising; do not start it twice.
  }
};

// Shift layer for the on-screen keys: letters become uppercase and the
// punctuation keys show their shifted symbol.
char shiftChar(char c) {
  if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
  switch (c) {
    case '1': return '!';
    case '2': return '@';
    case '3': return '#';
    case '4': return '$';
    case '5': return '%';
    case '6': return '^';
    case '7': return '&';
    case '8': return '*';
    case '9': return '(';
    case '0': return ')';
    case ';': return ':';
    case '\'': return '"';
    case ',': return '<';
    case '.': return '>';
    case '/': return '?';
    case '-': return '_';
    case '=': return '+';
  }
  return c;
}

bool keyShifted(char c) {
  if (c >= 'A' && c <= 'Z') return true;
  switch (c) {
    case '!': case '@': case '#': case '$': case '%':
    case '^': case '&': case '*': case '(': case ')':
    case '_': case '+': case '{': case '}': case '|':
    case ':': case '"': case '<': case '>': case '?':
    case '~':
      return true;
  }
  return false;
}

// HID usage code, case/shift insensitive: uppercase letters and shifted
// symbols resolve to the base key; keyMod() supplies the shift modifier.
uint8_t keyFor(char c) {
  if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  switch (c) {
    case '!': c = '1'; break;
    case '@': c = '2'; break;
    case '#': c = '3'; break;
    case '$': c = '4'; break;
    case '%': c = '5'; break;
    case '^': c = '6'; break;
    case '&': c = '7'; break;
    case '*': c = '8'; break;
    case '(': c = '9'; break;
    case ')': c = '0'; break;
    case '_': c = '-'; break;
    case '+': c = '='; break;
    case '{': c = '['; break;
    case '}': c = ']'; break;
    case '|': c = '\\'; break;
    case ':': c = ';'; break;
    case '"': c = '\''; break;
    case '<': c = ','; break;
    case '>': c = '.'; break;
    case '?': c = '/'; break;
    case '~': c = '`'; break;
  }
  if (c >= 'a' && c <= 'z') return 0x04 + (c - 'a');
  if (c >= '1' && c <= '9') return 0x1E + (c - '1');
  switch (c) {
    case '0': return 0x27;
    case ' ': return 0x2C;
    case '.': return 0x37;
    case ',': return 0x36;
    case '/': return 0x38;
    case ';': return 0x33;
    case '\'': return 0x34;
    case '-': return 0x2D;
    case '=': return 0x2E;
    case '[': return 0x2F;
    case ']': return 0x30;
    case '\\': return 0x31;
    case '`': return 0x35;
  }
  return 0;
}

uint8_t keyMod(char c) { return keyShifted(c) ? 0x02 : 0; }

NimBLECharacteristic *gBootIn = nullptr;
uint32_t gBleSent = 0;

void sendKey(NimBLECharacteristic *out, uint8_t key, uint8_t mod = 0) {
  if (!gBleLinked || !key) return;
  // The report map declares Report ID 1, so report-protocol hosts expect the
  // ID as the first byte. Boot-protocol hosts (Windows setup, BIOS, some
  // Android stacks) read the 0x2A22 characteristic instead and expect eight
  // bytes with no report ID, so every keystroke goes out on both pipes.
  // HID over GATT: the Report ID lives in the 0x2908 descriptor, never in the
  // payload. A 9-byte report with a leading 0x01 is rejected as malformed.
  uint8_t r[8] = {mod, 0, key, 0, 0, 0, 0, 0};
  out->setValue(r, sizeof(r));
  out->notify();
  if (gBootIn) {
    uint8_t b[8] = {mod, 0, key, 0, 0, 0, 0, 0};
    gBootIn->setValue(b, sizeof(b));
    gBootIn->notify();
  }
  gBleSent++;
  delay(16);
  uint8_t z[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  out->setValue(z, sizeof(z));
  out->notify();
  if (gBootIn) {
    uint8_t zb[8] = {0};
    gBootIn->setValue(zb, sizeof(zb));
    gBootIn->notify();
  }
}
}  // namespace

void bleKeyboard(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width();

  if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("CYDRA KEYS");
  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEServer *srv = NimBLEDevice::createServer();
  static KeyServerCb *keyCb = nullptr;
  if (!keyCb) keyCb = new KeyServerCb();
  srv->setCallbacks(keyCb, false);
  static NimBLEHIDDevice *hid = nullptr;
  delete hid;
  hid = new NimBLEHIDDevice(srv);
  hid->manufacturer("CYDRA");
  hid->pnp(0x02, 0xE502, 0xA111, 0x0210);
  hid->hidInfo(0x00, 0x02);
  hid->reportMap((uint8_t *)kKeyMap, sizeof(kKeyMap));

  // All report characteristics must exist before the service starts, and the
  // boot protocol pair keeps Windows from sitting on "driver not ready".
  NimBLECharacteristic *out = hid->inputReport(1);
  hid->outputReport(1);
  gBootIn = hid->bootInput();
  hid->bootOutput();
  hid->startServices();
  hid->setBatteryLevel(100);

  NimBLEAdvertising *adv = srv->getAdvertising();
  srv->advertiseOnDisconnect(true);
  adv->setAppearance(HID_KEYBOARD);
  adv->addServiceUUID(hid->hidService()->getUUID());
  adv->setName("CYDRA KEYS");
  NimBLEDevice::startAdvertising();
  gBleSent = 0;
  Serial.println("[BLE] advertising as CYDRA KEYS");

  const char *rowTxt[4] = {"1234567890", "qwertyuiop", "asdfghjkl;'",
                           "zxcvbnm,./"};
  const int m = 6, gap = 2;
  const int kh = 28, ky = 66;
  const int usable = W - m * 2 - gap * 3;
  const int shiftW = usable * 2 / 10;
  const int spaceW = usable * 3 / 10;
  const int delW = usable * 2 / 10;
  const int enterW = usable - shiftW - spaceW - delW;
  const int shiftX = m;
  const int spaceX = shiftX + shiftW + gap;
  const int delX = spaceX + spaceW + gap;
  const int enterX = delX + delW + gap;
  bool caps = false;

  // Row 3 ("asdfghjkl;'") has 11 keys; every row sizes its own keys to span
  // the inner width so the apostrophe draws and hit-tests like the rest.
  auto keyBox = [&](int r, int c, int &kx, int &kw) {
    int len = (int)strlen(rowTxt[r]);
    kw = (W - m * 2 - gap * (len - 1)) / len;
    int total = kw * len + gap * (len - 1);
    kx = m + (W - m * 2 - total) / 2 + c * (kw + gap);
  };

  auto testBtn = [&]() {
    t.fillRoundRect(W - 66, 38, 56, 22, 6, C_PANEL2);
    t.drawRoundRect(W - 66, 38, 56, 22, 6, C_AMBER);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(C_AMBER, C_PANEL2);
    t.drawString("TEST", W - 38, 49, 1);
    t.setTextDatum(TL_DATUM);
  };
  auto status = [&]() {
    t.fillRect(0, 36, W, 26, C_BG);
    t.setTextDatum(TL_DATUM);
    if (gBleLinked) {
      t.setTextColor(C_GREEN, C_BG);
      t.drawString("LINKED", 10, 40, 2);
      t.setTextColor(C_MUTED, C_BG);
      char raw[40], line[40];
      snprintf(raw, sizeof(raw), "%s  %lu", gBleHost,
               (unsigned long)gBleSent);
      ui.textFit(raw, line, sizeof(line), W - 20, 1);
      t.drawString(line, 10, 58, 1);
    } else if (gBleConn) {
      t.setTextColor(C_AMBER, C_BG);
      t.drawString("PAIRING", 10, 40, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("accept the prompt on the host", 10, 58, 1);
    } else {
      t.setTextColor(C_AMBER, C_BG);
      t.drawString("PAIR", 10, 40, 2);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString("CYDRA KEYS", 70, 40, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("add it in phone bluetooth", 10, 58, 1);
    }
    testBtn();
  };

  auto keys = [&]() {
    // Redraw only the key pad; stops just above the footer band.
    t.fillRect(0, ky - 1, W, 4 * (kh + 4) + kh + 1, C_BG);
    t.setTextDatum(MC_DATUM);
    for (int r = 0; r < 4; r++) {
      int len = (int)strlen(rowTxt[r]);
      for (int c = 0; c < len; c++) {
        int kx, kw;
        keyBox(r, c, kx, kw);
        int y = ky + r * (kh + 4);
        char ch = rowTxt[r][c];
        char show = caps ? shiftChar(ch) : ch;
        t.fillRoundRect(kx, y, kw, kh, 5, C_PANEL);
        t.drawRoundRect(kx, y, kw, kh, 5, C_GREEN_DIM);
        t.setTextColor(C_GREEN, C_PANEL);
        t.drawString(String(show), kx + kw / 2, y + kh / 2, 2);
      }
    }
    int y = ky + 4 * (kh + 4);
    uint16_t sf = caps ? C_GREEN : C_PANEL;
    t.fillRoundRect(shiftX, y, shiftW, kh, 5, sf);
    t.drawRoundRect(shiftX, y, shiftW, kh, 5, caps ? C_GREEN : C_GREEN_DIM);
    t.setTextColor(caps ? C_BG : C_GREEN, sf);
    t.drawString("SHIFT", shiftX + shiftW / 2, y + kh / 2,
                 shiftW >= 76 ? 2 : 1);
    t.fillRoundRect(spaceX, y, spaceW, kh, 5, C_PANEL);
    t.drawRoundRect(spaceX, y, spaceW, kh, 5, C_GREEN_DIM);
    t.setTextColor(C_GREEN, C_PANEL);
    t.drawString("SPACE", spaceX + spaceW / 2, y + kh / 2, 2);
    t.fillRoundRect(delX, y, delW, kh, 5, C_PANEL);
    t.drawRoundRect(delX, y, delW, kh, 5, C_AMBER);
    t.setTextColor(C_AMBER, C_PANEL);
    t.drawString("DEL", delX + delW / 2, y + kh / 2, 2);
    t.fillRoundRect(enterX, y, enterW, kh, 5, C_PANEL);
    t.drawRoundRect(enterX, y, enterW, kh, 5, C_GREEN_DIM);
    t.setTextColor(C_GREEN, C_PANEL);
    t.drawString("ENTER", enterX + enterW / 2, y + kh / 2, 2);
    t.setTextDatum(TL_DATUM);
  };

  auto redraw = [&]() {
    ui.paintBackground();
    ui.header("BLE KEYS", true);
    status();
    keys();
    ui.footer("TAP=TYPE  SHIFT/HOLD=CAPS  BOOT=EXIT");
  };
  redraw();

  int lastX = -1, lastY = -1;
  bool wasDown = false, lpHandled = false;
  for (;;) {
    if (ssActive(ui)) continue;   // BLE link/advertising stays up
    if (ssJustWoke(ui)) {
      redraw();
      lastX = -1;
      lastY = -1;
      wasDown = false;
      lpHandled = false;
      ui.touch().clearLatch();
      continue;
    }
    if (ui.exitRequested(false)) break;
    {
      static bool ls = false, lc = false;
      if (ls != gBleLinked || lc != gBleConn) {
        ls = gBleLinked; lc = gBleConn;
        status();
      }
    }
    int x = 0, y = 0;
    bool down = ui.touch().read(x, y);
    if (down) {
      if (!wasDown) lpHandled = false;
      lastX = x;
      lastY = y;
      // Long-press on a letter row toggles the caps/shift layer.
      if (!lpHandled && ui.touch().longPress(650, 14)) {
        lpHandled = true;
        if (lastY >= ky + (kh + 4) && lastY < ky + 4 * (kh + 4)) {
          caps = !caps;
          keys();
        }
      }
    } else if (wasDown) {
      if (ui.isBack(lastX, lastY)) break;
      if (lpHandled) {
        status();
        wasDown = down;
        continue;
      }
      if (lastX >= W - 66 && lastX < W - 10 && lastY >= 38 && lastY < 60) {
        static const char *probe = "test";
        for (int i = 0; probe[i]; i++) {
          uint8_t k = keyFor(probe[i]);
          if (k) sendKey(out, k, keyMod(probe[i]));
        }
        status();
        wasDown = down;
        continue;
      }
      bool hitKey = false;
      for (int r = 0; r < 4 && !hitKey; r++) {
        int len = (int)strlen(rowTxt[r]);
        for (int c = 0; c < len; c++) {
          int kx, kw;
          keyBox(r, c, kx, kw);
          int kyy = ky + r * (kh + 4);
          if (lastX >= kx && lastX < kx + kw && lastY >= kyy &&
              lastY < kyy + kh) {
            char ch = rowTxt[r][c];
            char outCh = caps ? shiftChar(ch) : ch;
            uint8_t k = keyFor(outCh);
            if (k) sendKey(out, k, keyMod(outCh));
            hitKey = true;
            break;
          }
        }
      }
      int by = ky + 4 * (kh + 4);
      if (!hitKey && lastY >= by && lastY < by + kh) {
        if (lastX >= shiftX && lastX < shiftX + shiftW) {
          caps = !caps;
          keys();
        } else if (lastX >= spaceX && lastX < spaceX + spaceW) {
          sendKey(out, 0x2C);
        } else if (lastX >= delX && lastX < delX + delW) {
          sendKey(out, 0x2A);
        } else if (lastX >= enterX && lastX < enterX + enterW) {
          sendKey(out, 0x28);
        }
      }
      status();
    }
    wasDown = down;
    delay(8);
  }

  gBootIn = nullptr;
  gBleLinked = false;
  gBleConn = false;
  delete hid;
  hid = nullptr;
  NimBLEDevice::deinit(true);
  settleExit(ui);
}

// Theme picker: preview cards with a mini-skin sample. Dolphin and Shark are
// pitched first; the rest follow table order so stored theme ids never move.
// Tapping a card live-previews the whole UI before KEEP / CANCEL.
void themePick(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();
  const uint8_t n = themeCount();
  const uint8_t orig = themeCurrent();
  const int GUT = UI_GUTTER;

  uint8_t order[40];
  int total = 0;
  for (int want = THEME_MASCOT_DOLPHIN; want <= THEME_MASCOT_SHARK; want++)
    for (uint8_t i = 0; i < n && total < (int)sizeof(order); i++)
      if (themeMascot(i) == want) order[total++] = i;
  for (uint8_t i = 0; i < n && total < (int)sizeof(order); i++) {
    uint8_t ms = themeMascot(i);
    if (ms != THEME_MASCOT_DOLPHIN && ms != THEME_MASCOT_SHARK)
      order[total++] = i;
  }
  if (total == 0) return;

  // 320x240: one column of 292x56 cards (x=4, gap 6). 480x320: two columns
  // of 222x80 cards (x=4, gap 8). Right rail gutter and 4px footer keep clear.
  const bool big = W >= 400;
  const int cols = big ? 2 : 1;
  const int rows = 3;
  const int cw = (W - GUT - 4 - (big ? 8 : 0)) / cols;
  const int ch = big ? 80 : 56;
  const int gapX = big ? 8 : 0;
  const int gapY = big ? 8 : 6;
  const int x0 = 4, top = 38;
  const int sw = big ? 64 : 68, sh = big ? 68 : 44;
  const int txOff = big ? 78 : 80;
  const int perPage = cols * rows;
  const int pages = (total + perPage - 1) / perPage;
  const uint16_t lip = ui.shade(C_BG, -28);
  int page = 0;

  // Tiny mascot glyph drawn in the inspected palette (never switches skins).
  auto mascotHint = [&](uint8_t idx, int x, int y, int s,
                        const uint16_t p[11]) {
    uint8_t ms = themeMascot(idx);
    int cx = x + s / 2, cy = y + s / 2;
    if (ms == THEME_MASCOT_DOLPHIN) {
      t.fillTriangle(cx - s / 2 + 1, cy, cx - s / 2 - 3, cy - s / 4,
                     cx - s / 2 - 3, cy + s / 4, p[6]);
      t.fillTriangle(cx - 2, cy - s / 4, cx - 3, cy - s / 2, cx - s / 4,
                     cy - s / 4, p[6]);
      t.fillEllipse(cx, cy, s / 2, s / 4 > 2 ? s / 4 : 2, p[5]);
      t.fillEllipse(cx + 1, cy + 1, s / 3, s / 8 > 1 ? s / 8 : 1, p[7]);
      t.fillTriangle(cx + s / 2 - 1, cy - 1, cx + s / 2 + 4, cy + 1,
                     cx + s / 2 - 1, cy + 2, p[5]);
      t.fillCircle(cx + s / 6, cy - s / 8, 1, p[0]);
      t.drawPixel(cx + s / 2 + 4, cy - 3, p[6]);
    } else if (ms == THEME_MASCOT_SHARK) {
      t.fillTriangle(cx - s / 2 + 1, cy, cx - s / 2 - 3, cy - s / 3,
                     cx - s / 2 - 3, cy + s / 3, p[5]);
      t.fillTriangle(cx - s / 6, cy - s / 4, cx - 1, cy - s / 2,
                     cx - s / 3, cy - s / 4, p[5]);
      t.fillEllipse(cx, cy, s / 2, s / 4 > 2 ? s / 4 : 2, p[5]);
      t.fillEllipse(cx + 1, cy + 1, s / 3, s / 8 > 1 ? s / 8 : 1, p[7]);
      t.fillCircle(cx + s / 5, cy - s / 8, 1, p[10]);
      t.drawFastHLine(cx + s / 6, cy + 2, s / 4, p[0]);
    } else if (ms == THEME_MASCOT_PENGUIN) {
      int br = s / 2 - 1;
      int er = br > 2 ? br : 2;
      t.fillEllipse(cx, cy + 1, s / 3, er, p[1]);
      t.drawEllipse(cx, cy + 1, s / 3, er, p[4]);
      t.fillEllipse(cx, cy + 2, s / 5 > 1 ? s / 5 : 1,
                    er - 2 > 1 ? er - 2 : 1, p[7]);
      int hr = s / 4 > 2 ? s / 4 : 2;
      t.fillCircle(cx, cy - s / 3, hr, p[1]);
      t.drawCircle(cx, cy - s / 3, hr, p[4]);
      t.fillTriangle(cx - 2, cy - s / 3, cx + 2, cy - s / 3, cx, cy - s / 3 + 2,
                     p[5]);
      t.drawPixel(cx - 2, cy - s / 3 - 1, p[7]);
      t.drawPixel(cx + 2, cy - s / 3 - 1, p[7]);
    } else if (ms == THEME_MASCOT_GLOBE) {
      t.drawCircle(cx, cy, s / 2 - 1, p[3]);
      t.drawEllipse(cx, cy, s / 4, s / 2 - 1, p[4]);
      t.drawFastHLine(cx - s / 2 + 1, cy, s - 2, p[4]);
    } else if (ms == THEME_MASCOT_APERTURE) {
      t.drawCircle(cx, cy, s / 2 - 1, p[5]);
      t.drawLine(cx - s / 4, cy - s / 4, cx + s / 4, cy + s / 4, p[3]);
      t.drawLine(cx + s / 4, cy - s / 4, cx - s / 4, cy + s / 4, p[3]);
    } else {
      t.drawCircle(cx, cy, s / 3, p[4]);
      t.fillCircle(cx, cy, 1, p[5]);
    }
  };

  for (;;) {
    ui.paintBackground();
    ui.header("THEMES", true);
    int first = page * perPage;
    int last = first + perPage;
    if (last > total) last = total;

    for (int slot = first; slot < last; slot++) {
      uint8_t idx = order[slot];
      int col = (slot - first) % cols, row = (slot - first) / cols;
      int cx = x0 + col * (cw + gapX);
      int cy = top + row * (ch + gapY);
      uint16_t p[11];
      themeColors(idx, p);
      bool cur = (int)idx == (int)orig;

      int rad = themeRadius(idx);
      if (rad < 4) rad = 4;
      if (rad > 10) rad = 10;
      uint16_t face = themeCard(idx);
      softCard(t, cx, cy, cw, ch, rad, face, cur ? C_AMBER : themeFrame(idx),
               lip);
      t.drawFastHLine(cx + rad, cy + 1, cw - 2 * rad, themeGlow(idx));
      if (cur) t.drawRoundRect(cx + 1, cy + 1, cw - 2, ch - 2, rad - 1, C_AMBER);

      // Mini-skin sample: theme motif, soft tiles, mascot hint, accent pill.
      int sx = cx + 6, sy = cy + 6;
      t.fillRoundRect(sx, sy, sw, sh, 4, p[0]);
      themePaintSample(t, sx, sy, sw, sh, (int)idx);
      int nTiles = big ? 2 : 1;
      for (int k = 0; k < nTiles; k++) {
        int th = big ? (k ? 14 : 16) : 15;
        int ty2 = sy + 6 + k * 18;
        t.fillRoundRect(sx + 5, ty2, 22, th, 3, p[1]);
        t.drawRoundRect(sx + 5, ty2, 22, th, 3, p[4]);
        t.fillRoundRect(sx + 8, ty2 + 3, 12, 3, 1, k ? p[5] : p[3]);
      }
      int ms = big ? 22 : 16;
      mascotHint(idx, sx + sw - ms - 9,
                 big ? sy + sh - ms - 8 : sy + (sh - ms) / 2 - 1, ms, p);
      t.fillRoundRect(sx + 5, sy + sh - 10, big ? 16 : 24, 4, 2, p[5]);
      t.drawRoundRect(sx, sy, sw, sh, 4, p[4]);

      // Text column: name + index, tag + shape, palette dots, NOW badge.
      int tx = cx + txOff;
      char nm[32], fit[32], ib[8];
      snprintf(nm, sizeof(nm), "%s", themeName(idx));
      fitFont2(t, nm, fit, sizeof(fit), cw - txOff - 8 - 22);
      snprintf(ib, sizeof(ib), "%02d", slot + 1);
      int ny = cy + (big ? 10 : 8);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(p[7], face);
      t.drawString(fit, tx, ny, 2);
      t.setTextDatum(TR_DATUM);
      t.setTextColor(p[8], face);
      t.drawString(ib, cx + cw - 8, ny + 4, 1);
      t.setTextDatum(TL_DATUM);

      int ty3 = cy + (big ? 35 : 29);
      char tg[24];
      ui.textFit(themeTag(idx), tg, sizeof(tg), cw - txOff - 8 - 42, 1);
      t.setTextColor(p[8], face);
      t.drawString(tg, tx, ty3, 1);
      const char *shp = "ROUND";
      uint8_t ss = themeShape(idx);
      if (ss == THEME_SHAPE_PILL) shp = "PILL";
      else if (ss == THEME_SHAPE_CHAMFER) shp = "CUT";
      else if (ss == THEME_SHAPE_SHARP) shp = "SHARP";
      t.setTextDatum(TR_DATUM);
      t.setTextColor(p[4], face);
      t.drawString(shp, cx + cw - 8, ty3, 1);
      t.setTextDatum(TL_DATUM);

      static const uint8_t dslot[6] = {0, 1, 3, 5, 7, 10};
      const int ds = big ? 10 : 8;
      int dy = cy + ch - 6 - ds;
      for (int k = 0; k < 6; k++) {
        t.fillRoundRect(tx + k * (ds + 4), dy, ds, ds, 3, p[dslot[k]]);
        t.drawRoundRect(tx + k * (ds + 4), dy, ds, ds, 3, p[4]);
      }
      if (cur) {
        int bx = cx + cw - 6 - 30, by = cy + ch - 6 - 12;
        t.fillRoundRect(bx, by, 30, 12, 4, C_AMBER);
        ui.termText("NOW", bx + 15, by + 2, 1, C_BG, C_AMBER, TC_DATUM);
      }
    }

    if (pages > 1) {
      int cxg = W - GUT / 2;
      int gridBot = top + rows * ch + (rows - 1) * gapY;
      int trackY = top + 10, trackH = gridBot - top - 20;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH / pages;
      if (knobH < 12) knobH = 12;
      int knobY = trackY + (trackH - knobH) * page / (pages - 1);
      t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
      t.fillTriangle(cxg - 5, top + 9, cxg + 5, top + 9, cxg, top + 1,
                     page > 0 ? C_AMBER : C_GREEN_DIM);
      t.fillTriangle(cxg - 5, gridBot - 9, cxg + 5, gridBot - 9, cxg,
                     gridBot - 1, page + 1 < pages ? C_AMBER : C_GREEN_DIM);
    }
    char foot[80];
    snprintf(foot, sizeof(foot), "%s  %d-%d/%d  P%d/%d  SIDE=PAGE",
             themeName(orig), first + 1, last, total, page + 1, pages);
    ui.footer(foot);

    int x = 0, y = 0;
    if (!ui.waitTap(x, y, true)) {
      if (ui.screensaverJustWoke()) continue;   // repaint the theme grid
      return;                                   // header X or BOOT
    }
    if (x >= W - GUT) {                   // gutter: page the grid
      if (y < H / 2) {
        if (page > 0) page--;
      } else if (page + 1 < pages) {
        page++;
      }
      continue;
    }
    if (x < x0 || y < top) continue;
    int col = (x - x0) / (cw + gapX);
    int row = (y - top) / (ch + gapY);
    if (col >= cols || row >= rows) continue;
    int cx = x0 + col * (cw + gapX), cy = top + row * (ch + gapY);
    if (x >= cx + cw || y >= cy + ch) continue;  // dead gap between cards
    int slot = page * perPage + row * cols + col;
    if (slot >= total) continue;
    uint8_t idx = order[slot];

    // Live preview: the tapped skin takes over the whole UI at once.
    themeApply(idx, false);
    uiPolishPalette();
    bool backToList = false;
    for (;;) {
      ui.paintBackground();
      ui.header("PREVIEW", true);
      t.setTextDatum(TL_DATUM);
      char b[64];
      snprintf(b, sizeof(b), "%s", themeName(idx));
      t.setTextColor(C_GREEN, C_BG);
      t.drawString(b, 12, 38, 2);
      snprintf(b, sizeof(b), "%d/%d", slot + 1, total);
      t.setTextDatum(TR_DATUM);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(b, W - 12, 38, 2);
      t.setTextDatum(TL_DATUM);

      uint16_t c[11];
      themeColors(idx, c);
      const bool pT = H >= 280;
      const int cardX = big ? 8 : 6, cardW = W - 2 * cardX;
      const int padP = big ? 14 : 10;
      const int cardY = 58, cardH = pT ? 108 : 68;
      ui.glassPanel(cardX, cardY, cardW, cardH, 8, C_PANEL);
      t.fillRoundRect(cardX + padP, cardY + 10, 34, 16, 4, C_PANEL2);
      snprintf(b, sizeof(b), "%02d", slot + 1);
      ui.termText(b, cardX + padP + 17, cardY + 15, 1, C_AMBER, C_PANEL2,
                  TC_DATUM);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString("SAMPLE CARD", cardX + padP + 42, cardY + 11, 2);
      if (pT) {
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString("muted hint text", cardX + padP + 42, cardY + 32, 1);
        t.drawString("panels + accent + status", cardX + padP + 42, cardY + 46,
                     1);
        char tg[24];
        ui.textFit(themeTag(idx), tg, sizeof(tg), 120, 1);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(C_AMBER, C_PANEL);
        t.drawString(tg, cardX + cardW - padP, cardY + 10, 1);
        t.setTextDatum(TL_DATUM);
      }
      // Mascot sprite anchored by its real extents: Shark is widest
      // (x -2s..+29s), Dolphin x -1s..+31s, so the right edge lands padP px
      // inside the card and vertical extents clear the buttons.
      uint8_t ms = themeMascot(idx);
      const int mscale = pT ? 2 : 1;
      const int mRight = cardX + cardW - padP;
      const int mTop = cardY + (pT ? 22 : 10);
      if (ms == THEME_MASCOT_PENGUIN) {
        ui.drawPenguin(mRight - 16 * mscale, cardY + (pT ? 24 : 8), mscale);
      } else if (ms == THEME_MASCOT_DOLPHIN) {
        ui.drawDolphin(mRight - 31 * mscale, mTop - mscale, mscale, 0);
      } else if (ms == THEME_MASCOT_SHARK) {
        ui.drawShark(mRight - 29 * mscale, mTop + mscale, mscale, 0);
      } else {
        int ccx = mRight - (pT ? 12 : 8);
        int ccy = cardY + (pT ? 44 : 21);
        t.drawCircle(ccx, ccy, pT ? 12 : 8, C_AMBER);
        t.drawLine(ccx - 5, ccy - 5, ccx + 5, ccy + 5, C_GREEN);
        t.drawLine(ccx + 5, ccy - 5, ccx - 5, ccy + 5, C_GREEN);
      }
      const int sbY = cardY + cardH - 34, sbH = 24;
      ui.button(cardX + padP, sbY, 112, sbH, "ACTION", 1, 2);
      ui.button(cardX + padP + 118, sbY, 76, sbH, "OK", 0, 2);
      t.fillRoundRect(cardX + cardW - padP - 54, sbY, 54, sbH, 6, C_BAD);
      t.setTextDatum(MC_DATUM);
      t.setTextColor(C_BG, C_BAD);
      t.drawString("DEL", cardX + cardW - padP - 27, sbY + sbH / 2, 2);
      t.setTextDatum(TL_DATUM);

      static const char *lab[6] = {"BG", "PANEL", "TEXT", "ACCENT", "AMBER",
                                   "BAD"};
      static const uint8_t slotc[6] = {0, 1, 7, 3, 5, 10};
      const int colsS = 3, gapS = big ? 8 : 6, chS = big ? 28 : 24;
      const int mxS = big ? 8 : 6;
      const int cwS = (W - 2 * mxS - (colsS - 1) * gapS) / colsS;
      const int sy0 = cardY + cardH + (big ? 10 : 8);
      for (int i = 0; i < 6; i++) {
        int sx = mxS + (i % colsS) * (cwS + gapS);
        int sy = sy0 + (i / colsS) * (chS + 4);
        t.fillRoundRect(sx, sy, cwS, chS, 6, C_PANEL);
        t.drawRoundRect(sx, sy, cwS, chS, 6, C_GREEN_DIM);
        t.fillRoundRect(sx + 4, sy + 4, 22, chS - 8, 4, c[slotc[i]]);
        t.drawRoundRect(sx + 4, sy + 4, 22, chS - 8, 4, C_MUTED);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, C_PANEL);
        t.drawString(lab[i], sx + 31, sy + (big ? 5 : 3), 1);
        t.setTextColor(C_MUTED, C_PANEL);
        snprintf(b, sizeof(b), "#%04X", c[slotc[i]]);
        t.drawString(b, sx + 31, sy + (big ? 16 : 13), 1);
      }

      const int bw2 = (W - 2 * mxS - 8) / 2, bh2 = 26, by2 = H - 50;
      const int lx2 = mxS, rxB = W - mxS - bw2;
      auto drawBtn = [&](int bx, const char *label, bool hot) {
        ui.button(bx, by2, bw2, bh2, label, hot ? 1 : 0, 2);
      };
      drawBtn(lx2, "KEEP", false);
      drawBtn(rxB, "CANCEL", false);
      ui.footer("KEEP = APPLY + SAVE   X = LIST");

      for (;;) {
        int qx = 0, qy = 0;
        if (!ui.waitTap(qx, qy, true)) {
          if (ui.screensaverJustWoke()) break;   // outer loop repaints preview
          // header X or BOOT = cancel
          themeApply(orig, false);
          uiPolishPalette();
          backToList = true;
          break;
        }
        if (qy < by2 || qy >= by2 + bh2) continue;
        if (qx >= lx2 && qx < lx2 + bw2) {  // KEEP: flash the button, persist
          drawBtn(lx2, "KEEP", true);
          delay(160);
          themeApply(idx, true);
          uiPolishPalette();
          return;
        }
        if (qx >= rxB && qx < rxB + bw2) {  // CANCEL: flash, restore original
          drawBtn(rxB, "CANCEL", true);
          delay(160);
          themeApply(orig, false);
          uiPolishPalette();
          backToList = true;
          break;
        }
      }
      if (backToList) break;
    }
  }
}

// ---------------------------------------------------------------------------
// PONG  - drag anywhere to slide the bottom paddle 1:1, auto-serve, footer
// pause button, first to 7. Ball spins off the paddle based on where it lands.
// ---------------------------------------------------------------------------
void pong(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int top = 58, bot = H - FOOTER_H - 8;
  const int ymid = (top + bot) / 2;
  const int pH = 6, r = 3;
  const int pW = W >= 480 ? 72 : 54;
  const int aiW = pW - 12;
  const int pTop = bot - pH, aiBot = top + pH;
  const int pMin = 4 + pW / 2, pMax = W - 4 - pW / 2;
  const int aiMin = 4 + aiW / 2, aiMax = W - 4 - aiW / 2;
  const int pbW = 64, pbH = FOOTER_H - 4;
  const int pbX = W - pbW - 3, pbY = H - FOOTER_H + 2;

  int me = 0, ai = 0, pX = W / 2, aiX = W / 2;
  int state = 0;   // 0 ready, 1 playing, 2 paused, 3 over
  int pausedFrom = 0;
  bool win = false, serveAlt = false;
  uint32_t serveAt = 0;
  float bx = W / 2.0f, by = (float)ymid, vx = 0, vy = 0;
  int prevBxi = 0, prevByi = 0, prevPXi = 0, prevAIXi = 0;

  auto drawField = [&]() {
    t.drawFastHLine(0, top - 2, W, C_GREEN_DIM);
    t.drawFastHLine(0, bot + 2, W, C_GREEN_DIM);
    for (int x = 0; x < W; x += 10) t.drawFastHLine(x, ymid, 5, C_PANEL2);
  };
  auto drawHud = [&]() {
    t.fillRect(W / 2 - 64, HEADER_H + 2, 128, 20, C_BG);
    char b[24];
    snprintf(b, sizeof(b), "%d  -  %d", me, ai);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(b, W / 2, HEADER_H + 4, 2);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("YOU", 8, HEADER_H + 8, 1);
    t.setTextDatum(TR_DATUM);
    t.drawString("CPU", W - 8, HEADER_H + 8, 1);
    t.setTextDatum(TL_DATUM);
  };
  auto drawMsg = [&](const char *s, uint16_t col, int dy, uint8_t sz) {
    t.setTextDatum(TC_DATUM);
    t.setTextColor(col, C_BG);
    t.drawString(s, W / 2, ymid + dy, sz);
    t.setTextDatum(TL_DATUM);
  };
  auto drawPauseBtn = [&](bool isPaused) {
    uint16_t bg = isPaused ? C_AMBER : C_PANEL2;
    uint16_t fg = isPaused ? C_BG : C_GREEN;
    t.fillRoundRect(pbX, pbY, pbW, pbH, 4, bg);
    t.drawRoundRect(pbX, pbY, pbW, pbH, 4, isPaused ? C_TEXT : C_GREEN_DIM);
    ui.termText(isPaused ? "> RESUME" : "II PAUSE", pbX + pbW / 2,
                pbY + pbH / 2, 1, fg, bg, MC_DATUM);
  };
  auto inPauseBtn = [&](int x, int y) {
    return x >= pbX - 4 && x < pbX + pbW + 2 && y >= H - FOOTER_H - 3 && y < H;
  };
  auto msgState = [&]() {
    if (state == 0) {
      drawMsg("GET READY", C_MUTED, -30, 2);
    } else if (state == 2) {
      drawMsg("PAUSED", C_AMBER, -34, 2);
      drawMsg("II = resume", C_MUTED, 14, 1);
    } else if (state == 3) {
      drawMsg(win ? "YOU WIN" : "CPU WINS", win ? C_GOOD : C_BAD, -34, 2);
      drawMsg("tap = new match", C_MUTED, 14, 1);
    }
  };
  auto drawObjs = [&]() {
    t.fillRoundRect(pX - pW / 2, pTop, pW, pH, 3, C_GREEN);
    t.fillRoundRect(aiX - aiW / 2, top, aiW, pH, 3, C_AMBER);
    prevPXi = pX;
    prevAIXi = aiX;
    prevBxi = (int)(bx + 0.5f);
    prevByi = (int)(by + 0.5f);
    t.fillCircle(prevBxi, prevByi, r, C_TEXT);
  };
  auto eraseRect = [&](int x0, int y0, int w0, int h0) {
    if (x0 < 0) { w0 += x0; x0 = 0; }
    if (y0 < top) { h0 -= top - y0; y0 = top; }
    if (x0 + w0 > W) w0 = W - x0;
    if (y0 + h0 > bot + 1) h0 = bot + 1 - y0;
    if (w0 <= 0 || h0 <= 0) return;
    t.fillRect(x0, y0, w0, h0, C_BG);
    if (ymid >= y0 && ymid < y0 + h0) {
      for (int xx = (x0 / 10) * 10; xx < x0 + w0; xx += 10) {
        int a = xx < x0 ? x0 : xx;
        int b = xx + 5 > x0 + w0 ? x0 + w0 : xx + 5;
        if (b > a) t.drawFastHLine(a, ymid, b - a, C_PANEL2);
      }
    }
  };
  auto clearField = [&]() {
    t.fillRect(0, top, W, bot - top + 1, C_BG);
    drawField();
  };
  auto resetBall = [&]() {
    bx = W / 2.0f;
    by = (float)ymid;
    vx = 0;
    vy = 0;
  };
  auto redrawAll = [&]() {
    clearField();
    drawObjs();
    msgState();
  };
  auto startServe = [&]() {
    state = 1;
    resetBall();
    serveAlt = !serveAlt;
    float sp = 2.5f + 0.15f * (float)(me + ai);
    if (sp > 3.4f) sp = 3.4f;
    vx = (serveAlt ? 1.0f : -1.0f) * 1.7f;
    vy = serveAlt ? sp : -sp;
    clearField();
    drawObjs();
  };
  auto scorePoint = [&](bool playerScored) {
    if (playerScored) me++; else ai++;
    drawHud();
    resetBall();
    if (me >= 7 || ai >= 7) {
      win = (me >= 7);
      state = 3;
    } else {
      state = 0;
      serveAt = millis() + 900;
    }
    clearField();
    drawObjs();
    msgState();
    drawPauseBtn(false);
  };
  auto togglePause = [&]() {
    if (state == 1 || state == 0) {
      pausedFrom = state;
      state = 2;
      clearField();
      drawObjs();
      msgState();
      drawPauseBtn(true);
    } else if (state == 2) {
      state = pausedFrom;
      if (state == 0) serveAt = millis() + 700;
      clearField();
      drawObjs();
      msgState();
      drawPauseBtn(false);
    }
  };

  ui.paintBackground();
  ui.header("PONG", true);
  ui.footer("DRAG=MOVE  II=PAUSE  X=BACK");
  drawField();
  drawHud();
  redrawAll();
  drawPauseBtn(false);
  serveAt = millis() + 900;

  uint32_t last = millis();
  TouchTracker tr;
  ui.waitRelease(600);  // swallow the menu tap that opened this screen
  bool wasDown = false, moved = false, holdUi = false;
  int pressX = 0, pressY = 0;
  uint32_t pressT = 0;

  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      ui.paintBackground();
      ui.header("PONG", true);
      ui.footer("DRAG=MOVE  II=PAUSE  X=BACK");
      drawField();
      drawHud();
      redrawAll();
      drawPauseBtn(state == 2);
      tr = TouchTracker();
      wasDown = false;
      moved = false;
      holdUi = false;
      last = millis();
      if (state == 0) serveAt = last + 900;
      ui.touch().clearLatch();
      continue;
    }
    if (ui.exitRequested(false)) {
      settleExit(ui);
      return;
    }
    bool down = tr.poll(ui);
    if (down) {
      if (tr.fresh) {
        wasDown = true;
        moved = false;
        holdUi = false;
        pressX = tr.x;
        pressY = tr.y;
        pressT = millis();
        if (ui.isBack(tr.x, tr.y)) {
          settleExit(ui);
          return;
        }
        if (inPauseBtn(tr.x, tr.y)) {
          holdUi = true;
          togglePause();
        }
      }
      if (!holdUi) {
        if (abs(tr.x - pressX) > 8 || abs(tr.y - pressY) > 8) moved = true;
        // Paddle tracks raw horizontal finger position every frame, 1:1.
        if (state == 0 || state == 1 || state == 2) {
          int nx = tr.x;
          if (nx < pMin) nx = pMin;
          if (nx > pMax) nx = pMax;
          pX = nx;
        }
      }
    } else if (wasDown) {
      wasDown = false;
      uint32_t dur = tr.lastSeen >= pressT ? tr.lastSeen - pressT : 0;
      if (!holdUi && state == 3 && !moved && dur <= 400) {
        me = 0;
        ai = 0;
        drawHud();
        state = 0;
        resetBall();
        serveAt = millis() + 900;
        clearField();
        drawObjs();
        msgState();
        drawPauseBtn(false);
      }
    }

    uint32_t now = millis();
    if (now - last < 16) {
      delay(2);
      continue;
    }
    last = now;
    if (state == 0 && (int32_t)(now - serveAt) >= 0) startServe();

    if (state == 1) {
      bx += vx;
      by += vy;
      if (bx < 4 + r) { bx = 4 + r; vx = fabsf(vx); }
      if (bx > W - 4 - r) { bx = W - 4 - r; vx = -fabsf(vx); }

      float asp = 2.0f + 0.16f * (float)(me + ai);
      if (asp > 4.0f) asp = 4.0f;
      float target = (vy < 0) ? bx : (W / 2.0f);
      if (aiX < target - 2) aiX += (int)asp;
      else if (aiX > target + 2) aiX -= (int)asp;
      if (aiX < aiMin) aiX = aiMin;
      if (aiX > aiMax) aiX = aiMax;

      bool scored = false;
      if (vy > 0) {
        if (by - r > bot) {
          scorePoint(false);
          scored = true;
        } else if (by + r >= pTop) {
          if (bx >= pX - pW / 2 - r && bx <= pX + pW / 2 + r) {
            float off = (bx - (float)pX) / (pW / 2.0f);
            by = (float)pTop - r - 0.5f;
            vy = -(fabsf(vy) * 1.05f + 0.2f);
            if (vy < -6.4f) vy = -6.4f;
            vx += off * 2.6f;
            if (vx > 4.4f) vx = 4.4f;
            if (vx < -4.4f) vx = -4.4f;
          }
        }
      } else {
        if (by + r < top) {
          scorePoint(true);
          scored = true;
        } else if (by - r <= aiBot) {
          if (bx >= aiX - aiW / 2 - r && bx <= aiX + aiW / 2 + r) {
            float off = (bx - (float)aiX) / (aiW / 2.0f);
            by = (float)aiBot + r + 0.5f;
            vy = fabsf(vy) * 1.05f + 0.2f;
            if (vy > 6.4f) vy = 6.4f;
            vx += off * 2.0f;
            if (vx > 4.4f) vx = 4.4f;
            if (vx < -4.4f) vx = -4.4f;
          }
        }
      }

      if (!scored) {
        int nbxi = (int)(bx + 0.5f), nbyi = (int)(by + 0.5f);
        if (nbxi != prevBxi || nbyi != prevByi || pX != prevPXi ||
            aiX != prevAIXi) {
          eraseRect(prevBxi - 4, prevByi - 4, 9, 9);
          eraseRect(prevPXi - pW / 2 - 1, pTop - 1, pW + 2, pH + 2);
          eraseRect(prevAIXi - aiW / 2 - 1, top - 1, aiW + 2, pH + 2);
          drawObjs();
        }
      }
    } else if (state != 3 && pX != prevPXi) {
      eraseRect(prevPXi - pW / 2 - 1, pTop - 1, pW + 2, pH + 2);
      eraseRect(prevBxi - 4, prevByi - 4, 9, 9);
      drawObjs();
    }
  }
}

// ---------------------------------------------------------------------------
// REACTION - tap the instant the stage turns green; session + all-time best.
// ---------------------------------------------------------------------------
void reaction(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  uint16_t bestAll = 0;
  Preferences p;
  if (p.begin("cydgame", true)) {
    bestAll = p.getUShort("react", 0);
    p.end();
  }
  uint16_t bestSes = 0;

  const int sx = 16, sy = 46, sw = W - 32;
  int sh = H - sy - FOOTER_H - 46;
  if (sh < 80) sh = 80;
  const int cx = W / 2, cy = sy + sh / 2;

  auto stage = [&](uint16_t fill, uint16_t ring, const char *big,
                   uint16_t bigCol) {
    t.fillRoundRect(sx, sy, sw, sh, 12, fill);
    t.drawRoundRect(sx, sy, sw, sh, 12, ring);
    t.drawRoundRect(sx + 2, sy + 2, sw - 4, sh - 4, 10, ui.shade(ring, -30));
    uint8_t sz = 4;
    if ((int)strlen(big) * 6 * sz > sw - 24) sz = 3;
    ui.termText(big, cx, cy, sz, bigCol, fill, MC_DATUM);
  };
  auto stats = [&](const char *line2, uint16_t col2) {
    t.fillRect(0, sy + sh + 4, W, 32, C_BG);
    char b[48];
    if (bestSes || bestAll) {
      snprintf(b, sizeof(b), "session %u ms   best %u ms", (unsigned)bestSes,
               (unsigned)bestAll);
      ui.termText(b, cx, sy + sh + 4, 1, C_MUTED, C_BG, TC_DATUM);
    }
    if (line2) ui.termText(line2, cx, sy + sh + 16, 1, col2, C_BG, TC_DATUM);
  };

  auto drawReady = [&]() {
    ui.paintBackground();
    ui.header("REACTION", true);
    ui.footer("TAP = START   BOOT = BACK");
    stage(C_PANEL, C_AMBER, "READY?", C_AMBER);
    stats("tap when the stage turns green", C_MUTED);
  };
  int x = 0, y = 0;
  drawReady();
  if (ssWaitTapDraw(ui, x, y, true, drawReady) != SS_WAIT_TAP) return;

  for (;;) {
    if (ssActive(ui)) continue;
    (void)ssJustWoke(ui);
    ui.paintBackground();
    ui.header("REACTION", true);
    ui.footer("WAIT FOR GREEN   BOOT = BACK");
    stage(C_PANEL, C_BAD, "WAIT...", C_BAD);
    stats("early taps do not count", C_MUTED);
    uint32_t wait = 900 + (esp_random() % 2200);
    uint32_t w0 = millis();
    bool early = false, roundWoke = false;
    while (millis() - w0 < wait) {
      if (ssActive(ui)) {
        w0 = millis();   // pause the countdown while the saver owns the panel
        continue;
      }
      if (ssJustWoke(ui)) {
        roundWoke = true;
        break;
      }
      if (ui.exitRequested(false)) {
        settleExit(ui);
        return;
      }
      int rx = 0, ry = 0;
      if (ui.touch().read(rx, ry)) {
        if (ui.isBack(rx, ry)) {
          settleExit(ui);
          return;
        }
        early = true;
        break;
      }
      delay(2);
    }
    if (roundWoke) continue;   // repaint WAIT with a fresh delay

    uint32_t ms = 0;
    bool slow = false;
    if (early) {
      ui.waitRelease(400);
    } else {
      stage(C_GOOD, C_GOOD, "TAP!", C_BG);
      stats("go go go", C_MUTED);
      uint32_t g0 = millis();
      for (;;) {
        if (ssActive(ui)) continue;
        if (ssJustWoke(ui)) {
          roundWoke = true;
          break;
        }
        // exitRequested consumes header-band taps first, so tapping X never
        // scores as a reaction time.
        if (ui.exitRequested(false)) {
          settleExit(ui);
          return;
        }
        int rx = 0, ry = 0;
        if (ui.touch().read(rx, ry)) {
          if (ui.isBack(rx, ry)) {
            settleExit(ui);
            return;
          }
          ms = millis() - g0;
          break;
        }
        if (millis() - g0 > 5000) {
          slow = true;
          break;
        }
        delay(1);
      }
      if (roundWoke) continue;   // GREEN was hidden: retry this round
      if (!slow) ui.waitRelease(400);
    }

    bool fresh = false, allFresh = false;
    if (!early && !slow) {
      if (!bestSes || ms < bestSes) {
        bestSes = (uint16_t)(ms > 65000 ? 65000 : ms);
        fresh = true;
      }
      if (!bestAll || ms < bestAll) {
        bestAll = (uint16_t)(ms > 65000 ? 65000 : ms);
        Preferences q;
        if (q.begin("cydgame", false)) {
          q.putUShort("react", bestAll);
          q.end();
        }
        allFresh = true;
      }
    }

    auto drawResult = [&]() {
      ui.paintBackground();
      ui.header("REACTION", true);
      ui.footer("TAP = AGAIN   BOOT = BACK");
      if (early) {
        stage(C_PANEL, C_BAD, "TOO EARLY", C_BAD);
        stats("wait for green, then tap", C_MUTED);
      } else if (slow) {
        stage(C_PANEL, C_BAD, "TOO SLOW", C_BAD);
        stats("over 5 seconds", C_MUTED);
      } else {
        char b[24];
        snprintf(b, sizeof(b), "%lu ms", (unsigned long)ms);
        uint16_t col = ms < 220 ? C_GOOD : (ms < 380 ? C_AMBER : C_BAD);
        t.fillRoundRect(sx, sy, sw, sh, 12, C_PANEL);
        t.drawRoundRect(sx, sy, sw, sh, 12, col);
        t.setTextDatum(MC_DATUM);
        t.setTextColor(col, C_PANEL);
        t.drawString(b, cx, cy - 12, 4);
        t.setTextColor(C_TEXT, C_PANEL);
        t.drawString(fresh ? "NEW SESSION BEST"
                           : (allFresh ? "NEW RECORD"
                                       : (ms < 220 ? "LIGHTNING"
                                                   : (ms < 380 ? "SOLID"
                                                               : "KEEP PRACTICING"))),
                     cx, cy + 22, 1);
        t.setTextDatum(TL_DATUM);
        char s2[48];
        snprintf(s2, sizeof(s2), "session %u ms   best %u ms",
                 (unsigned)bestSes, (unsigned)bestAll);
        ui.termText(s2, cx, sy + sh + 8, 1, C_MUTED, C_BG, TC_DATUM);
      }
    };

    drawResult();
    if (ssWaitTapDraw(ui, x, y, true, drawResult) != SS_WAIT_TAP) return;
  }
}

// ---------------------------------------------------------------------------
// MEMORY - 4x4 tile match: tap to flip, clear matched / mismatched states.
// ---------------------------------------------------------------------------
void memory(UI &ui) {
  ui.screensaverReset();
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int gap = 5;
  const int gy = 48;
  int gh = H - FOOTER_H - 4 - gy;
  int cw = (W - 16 - 3 * gap) / 4;
  int ch = (gh - 3 * gap) / 4;
  int cell = cw < ch ? cw : ch;
  if (cell > 72) cell = 72;
  if (cell < 16) cell = 16;
  const int gw = 4 * cell + 3 * gap;
  const int gx = (W - gw) / 2;
  const uint16_t pairCol[8] = {0x07E0, 0xFD20, 0xF800, 0x4D5F,
                               0xFFE0, 0xF81F, 0x07FF, 0xFF9F};
  static const char *pairSym = "ABCDEFGH";

  uint8_t val[16], st[16];   // st: 0 down, 1 up, 2 matched
  Preferences p;
  uint16_t best = 0;
  if (p.begin("cydgame", true)) {
    best = p.getUChar("mem2", 0);
    p.end();
  }

  int moves = 0, matched = 0, sel1 = -1, sel2 = -1;
  uint32_t flipAt = 0;
  bool won = false;

  auto cellRect = [&](int idx, int &x, int &y) {
    x = gx + (idx & 3) * (cell + gap);
    y = gy + (idx >> 2) * (cell + gap);
  };
  auto drawTile = [&](int idx) {
    int x, y;
    cellRect(idx, x, y);
    uint16_t pc = pairCol[val[idx] & 7];
    char s[2] = {pairSym[val[idx] & 7], 0};
    if (st[idx] == 0) {
      t.fillRoundRect(x, y, cell, cell, 6, C_PANEL);
      t.drawRoundRect(x, y, cell, cell, 6, C_GREEN_DIM);
      t.fillRoundRect(x + 3, y + 3, cell - 6, cell - 6, 4, C_PANEL2);
      ui.termText("?", x + cell / 2, y + cell / 2, cell >= 30 ? 2 : 1, C_GREEN,
                  C_PANEL2, MC_DATUM);
    } else if (st[idx] == 1) {
      t.fillRoundRect(x, y, cell, cell, 6, pc);
      t.drawRoundRect(x, y, cell, cell, 6,
                      idx == sel1 ? C_TEXT : ui.shade(pc, 60));
      if (idx == sel2)
        t.drawRoundRect(x + 1, y + 1, cell - 2, cell - 2, 5, C_BAD);
      ui.termText(s, x + cell / 2, y + cell / 2, cell >= 46 ? 3 : 2, C_BG, pc,
                  MC_DATUM);
    } else {
      uint16_t dim = ui.shade(pc, -90);
      t.fillRoundRect(x, y, cell, cell, 6, dim);
      t.drawRoundRect(x, y, cell, cell, 6, C_GOOD);
      ui.termText(s, x + cell / 2, y + cell / 2, cell >= 46 ? 3 : 2, pc, dim,
                  MC_DATUM);
    }
  };
  auto drawLabel = [&]() {
    char b[48];
    t.fillRect(0, 34, W, 12, C_BG);
    snprintf(b, sizeof(b), "moves %d   pairs %d/8   best %u", moves, matched,
             (unsigned)best);
    ui.termText(b, 10, 34, 1, C_AMBER, C_BG, TL_DATUM);
  };
  auto newGame = [&]() {
    for (int i = 0; i < 16; i++) val[i] = (uint8_t)(i >> 1);
    for (int i = 15; i > 0; i--) {
      int j = (int)(esp_random() % (uint32_t)(i + 1));
      uint8_t tmp = val[i];
      val[i] = val[j];
      val[j] = tmp;
    }
    for (int i = 0; i < 16; i++) st[i] = 0;
    moves = 0;
    matched = 0;
    sel1 = -1;
    sel2 = -1;
    flipAt = 0;
    won = false;
  };
  auto drawBoard = [&]() {
    t.fillRect(0, gy, W, H - FOOTER_H - gy, C_BG);
    for (int i = 0; i < 16; i++) drawTile(i);
    drawLabel();
  };
  auto clearMismatch = [&]() {
    if (sel2 < 0) return;
    int a = sel1, b = sel2;
    sel1 = -1;
    sel2 = -1;
    flipAt = 0;
    st[a] = 0;
    st[b] = 0;
    drawTile(a);
    drawTile(b);
  };
  auto tapTile = [&](int tx, int ty) {
    int idx = -1;
    const int slop = gap / 2 + 2;  // cover inter-tile gaps and edge jitter
    for (int i = 0; i < 16; i++) {
      int x, y;
      cellRect(i, x, y);
      if (tx >= x - slop && tx < x + cell + slop && ty >= y - slop &&
          ty < y + cell + slop) {
        idx = i;
        break;
      }
    }
    if (idx < 0) return;
    // A new tap during the mismatch preview clears it immediately instead of
    // being swallowed; the timer below still clears it when left alone.
    if (sel2 >= 0) clearMismatch();
    if (st[idx] != 0) return;
    st[idx] = 1;
    if (sel1 < 0) {
      sel1 = idx;
      drawTile(idx);
      return;
    }
    sel2 = idx;
    moves++;
    if (val[sel1] == val[sel2]) {
      int a = sel1, b = sel2;
      st[a] = 2;
      st[b] = 2;
      sel1 = -1;
      sel2 = -1;
      matched++;
      drawTile(a);
      drawTile(b);
      if (matched == 8) {
        won = true;
        if (best == 0 || moves < (int)best) {
          best = (uint16_t)moves;
          Preferences q;
          if (q.begin("cydgame", false)) {
            q.putUChar("mem2", (uint8_t)(best > 255 ? 255 : best));
            q.end();
          }
        }
      }
    } else {
      drawTile(sel1);
      drawTile(sel2);
      flipAt = millis() + 650;
    }
    drawLabel();
  };

  ui.paintBackground();
  ui.header("MEMORY", true);
  ui.footer("TAP = FLIP   X = BACK");
  ui.waitRelease(600);  // swallow the menu tap that opened this screen

  TouchTracker tr;
  for (;;) {
    while (ssActive(ui)) {}
    (void)ssJustWoke(ui);
    newGame();
    drawBoard();
    tr = TouchTracker();
    for (;;) {
      if (ssActive(ui)) continue;
      if (ssJustWoke(ui)) {
        ui.paintBackground();
        ui.header("MEMORY", true);
        ui.footer("TAP = FLIP   X = BACK");
        drawBoard();
        tr = TouchTracker();
        ui.touch().clearLatch();
        continue;
      }
      if (ui.exitRequested(false)) {
        settleExit(ui);
        return;
      }
      if (sel2 >= 0 && (int32_t)(millis() - flipAt) >= 0) clearMismatch();
      if (tr.poll(ui) && tr.fresh) {
        if (ui.isBack(tr.x, tr.y)) {
          settleExit(ui);
          return;
        }
        tapTile(tr.x, tr.y);
      }
      if (won) break;
      delay(4);
    }

    int ow = 220, oh = 104;
    int ox = (W - ow) / 2;
    int oy = gy + (4 * cell + 3 * gap) / 2 - oh / 2;
    if (oy < gy) oy = gy;
    bool firstWin = true;
    for (;;) {
      ui.paintBackground();
      ui.header("MEMORY", true);
      ui.footer("TAP = FLIP   X = BACK");
      drawBoard();
      t.fillRoundRect(ox, oy, ow, oh, 10, C_PANEL);
      t.drawRoundRect(ox, oy, ow, oh, 10, C_GOOD);
      ui.termText("YOU WIN!", W / 2, oy + 12, 3, C_GOOD, C_PANEL, TC_DATUM);
      char b[40];
      snprintf(b, sizeof(b), "moves: %d", moves);
      ui.termText(b, W / 2, oy + 44, 2, C_AMBER, C_PANEL, TC_DATUM);
      snprintf(b, sizeof(b), "best %u   tap = again", (unsigned)best);
      ui.termText(b, W / 2, oy + 76, 1, C_MUTED, C_PANEL, TC_DATUM);
      if (firstWin) {
        ui.waitRelease(400);
        firstWin = false;
      }
      tr = TouchTracker();
      bool retry = false;
      for (;;) {
        if (ssActive(ui)) continue;
        if (ssJustWoke(ui)) break;   // repaint overlay
        if (ui.exitRequested(false)) {
          settleExit(ui);
          return;
        }
        if (tr.poll(ui) && tr.fresh) {
          retry = true;
          break;
        }
        delay(8);
      }
      if (retry) break;
    }
    ui.waitRelease(400);  // let the retry tap lift before the next board
  }
}

}  // namespace modules
