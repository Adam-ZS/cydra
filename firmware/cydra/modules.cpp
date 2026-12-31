#include "modules.h"

#include <Arduino.h>
#include <WiFi.h>
#include <NimBLEHIDDevice.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <strings.h>
#include <esp_chip_info.h>
#include <esp_system.h>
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

void drawRow(TFT_eSPI &t, int x, int y, int w, int h, uint16_t bg) {
  t.fillRect(x, y, w, h, bg);
}

void infoLine(TFT_eSPI &t, int y, const char *label, const char *value) {
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString(label, 12, y, 1);
  t.setTextColor(C_TEXT, C_BG);
  t.drawString(value, 92, y, 1);
}

// BLE scan sink: NimBLE reports results on its host task, so the table is
// guarded and the UI thread only reads a snapshot.
struct BleRow {
  char name[28];
  char addr[20];
  int rssi;
  bool used;
};
BleRow gBleRows[32];
portMUX_TYPE gBleRowsMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t gBleRowsGen = 0;

class BleScanSink : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice *dev) override {
    if (!dev) return;
    bool named = dev->haveName();
    char name[28], addr[20];
    snprintf(name, sizeof(name), "%s", named ? dev->getName().c_str() : "(no name)");
    snprintf(addr, sizeof(addr), "%s", dev->getAddress().toString().c_str());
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
static const uint8_t kAdvFastPair[10] = {0x02, 0x01, 0x06, 0x06, 0x16,
                                         0x2C, 0xFE, 0x0A, 0x00, 0x00};
// Swift Pair: [len=6+n, FF, 06, 00, 03, 00, 80, name...].
static const char kSpamName[] = "CYDRA";

// After a header/BOOT exit, wait briefly for the finger and the BOOT pad to
// lift so the menu underneath does not read the same press as a second back.
void settleExit(UI &ui) {
  ui.waitRelease(400);
  uint32_t t0 = millis();
  while (digitalRead(0) == LOW && millis() - t0 < 400) delay(5);
}

}  // namespace

namespace modules {

void smiley(UI &ui) {
  ui.smiley(8000);
}

void wifiScan(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int GUT = UI_GUTTER;
  const int rx = 4, rw = W - rx - GUT;   // rows end where the rail begins

  while (true) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(120);

    ui.paintBackground();
    ui.header("WI-FI SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Scanning 2.4 GHz.", 12, 48, 2);

    // Async scan so header X / BOOT stay live while the radio sweeps.
    int found = WiFi.scanNetworks(true, true);   // async, include hidden
    uint32_t dotAt = millis();
    int dots = 1;
    while (found == WIFI_SCAN_RUNNING) {
      if (ui.exitRequested(false)) {
        WiFi.scanDelete();
        WiFi.mode(WIFI_OFF);
        settleExit(ui);
        return;
      }
      if (millis() - dotAt >= 300) {
        dotAt = millis();
        char s[32];
        int nd = 1 + (dots++ % 3);
        snprintf(s, sizeof(s), "Scanning 2.4 GHz%.*s", nd, "...");
        t.fillRect(10, 46, W - 20, 20, C_BG);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString(s, 12, 48, 2);
      }
      found = WiFi.scanComplete();
      delay(10);
    }

    ui.paintBackground();
    ui.header("WI-FI SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_ACCENT, C_BG);
    char line[48];
    snprintf(line, sizeof(line), "%d networks found", found < 0 ? 0 : found);
    t.drawString(line, 12, 42, 2);

    int order[64];
    int n = found > 64 ? 64 : found;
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

    const int top = 64;
    const int rowH = 22;
    const int rows = (H - top - FOOTER_H - 2) / rowH;
    int first = 0;

    auto drawPage = [&]() {
      t.fillRect(0, top - 4, W, rows * rowH + 6, C_BG);
      for (int i = first; i < n && i < first + rows; i++) {
        int idx = order[i];
        int y = top + (i - first) * rowH;
        uint16_t bg = (i & 1) ? C_PANEL : C_BG;
        t.fillRoundRect(rx, y, rw, rowH - 2, 3, bg);
        String ssid = WiFi.SSID(idx);
        if (ssid.length() == 0) ssid = "<hidden>";
        if (WiFi.encryptionType(idx) != WIFI_AUTH_OPEN) ssid += " *";
        char left[64];
        ui.textFit(ssid.c_str(), left, sizeof(left), rw - 124, 2);
        int rssi = WiFi.RSSI(idx);
        char right[20];
        snprintf(right, sizeof(right), "2.4G ch%u %d", WiFi.channel(idx), rssi);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, bg);
        t.drawString(left, rx + 8, y + 3, 2);
        uint16_t rc = rssi > -60 ? C_GOOD : (rssi > -75 ? C_ACCENT : C_BAD);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(rc, bg);
        t.drawString(right, rx + rw - 8, y + 3, 2);
      }
      t.setTextDatum(TL_DATUM);
      if (n > rows) {
        int cxg = W - GUT / 2;
        int trackY = top + 6, trackH = rows * rowH - 12;
        t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
        int knobH = trackH * rows / n;
        if (knobH < 10) knobH = 10;
        int span = n - rows;
        int knobY = trackY + (trackH - knobH) * (span > 0 ? first / span : 0);
        t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
        t.fillTriangle(cxg - 5, top + 9, cxg + 5, top + 9, cxg, top + 1, C_AMBER);
        t.fillTriangle(cxg - 5, top + rows * rowH - 5, cxg + 5, top + rows * rowH - 5,
                       cxg, top + rows * rowH + 3, C_AMBER);
      }
    };

    if (n <= 0) {
      t.setTextColor(C_MUTED, C_BG);
      t.drawString(n < 0 ? "Scan busy. Tap to retry." : "Nothing in range. Tap to rescan.",
                   12, 70, 2);
    } else {
      drawPage();
    }

    ui.footer("2.4G ONLY  TAP=RESCAN SIDE=PAGE BOOT=BACK");

    bool rescan = false;
    while (!rescan) {
      int x, y;
      bool got = ui.waitTap(x, y, true);
      if (!got || (x < 44 && y < HEADER_H)) {
        WiFi.scanDelete();
        WiFi.mode(WIFI_OFF);
        return;
      }
      if (n > rows && x >= W - GUT && y >= top - 4) {
        first = (first + rows >= n) ? 0 : first + rows;
        drawPage();
      } else {
        rescan = true;
      }
    }
    WiFi.scanDelete();
  }
}

void bleScan(UI &ui) {
  if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("cydra");

  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int GUT = UI_GUTTER;
  const int rx = 4, rw = W - rx - GUT;
  const int top = 62;
  const int rowH = 32;
  const int rowsVisible = (H - top - FOOTER_H - 2) / rowH;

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

  ui.paintBackground();
  ui.header("BLE SCAN");
  ui.footer(scanning ? "TAP SIDE = PAGE   X / BOOT = EXIT"
                     : "SCAN FAILED   X / BOOT = EXIT");

  auto drawStatus = [&]() {
    t.fillRect(0, 36, W - GUT, 24, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_ACCENT, C_BG);
    char head[40];
    snprintf(head, sizeof(head), "%d devices", m);
    t.drawString(head, 12, 40, 2);
  };

  auto drawPage = [&]() {
    t.fillRect(0, top - 4, W, rowsVisible * rowH + 6, C_BG);
    if (m == 0) {
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString(scanning ? "Listening..." : "Scan unavailable.", rx + 8, top + 8, 2);
      return;
    }
    for (int i = first; i < m && i < first + rowsVisible; i++) {
      int y = top + (i - first) * rowH;
      uint16_t bg = (i & 1) ? C_PANEL : C_BG;
      t.fillRoundRect(rx, y, rw, rowH - 2, 3, bg);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, bg);
      char nm[40];
      ui.textFit(rows[i].name, nm, sizeof(nm), rw - 84, 2);
      t.drawString(nm, rx + 8, y + 2, 2);
      t.setTextColor(C_MUTED, bg);
      t.drawString(rows[i].addr, rx + 8, y + 19, 1);

      t.setTextDatum(TR_DATUM);
      uint16_t rc = rows[i].rssi > -60 ? C_GOOD : (rows[i].rssi > -80 ? C_ACCENT : C_BAD);
      t.setTextColor(rc, bg);
      char rbuf[12];
      snprintf(rbuf, sizeof(rbuf), "%d", rows[i].rssi);
      t.drawString(rbuf, rx + rw - 8, y + 8, 2);
    }
    t.setTextDatum(TL_DATUM);
    if (m > rowsVisible) {
      int cxg = W - GUT / 2;
      int trackY = top + 6, trackH = rowsVisible * rowH - 12;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * rowsVisible / m;
      if (knobH < 10) knobH = 10;
      int span = m - rowsVisible;
      int knobY = trackY + (trackH - knobH) * (span > 0 ? first / span : 0);
      t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
      t.fillTriangle(cxg - 5, top + 9, cxg + 5, top + 9, cxg, top + 1, C_AMBER);
      t.fillTriangle(cxg - 5, top + rowsVisible * rowH - 5, cxg + 5,
                     top + rowsVisible * rowH - 5, cxg, top + rowsVisible * rowH + 3,
                     C_AMBER);
    }
  };

  snapshot();
  drawStatus();
  drawPage();
  uint32_t lastGen = gBleRowsGen;
  uint32_t lastPoll = 0;

  for (;;) {
    if (ui.exitRequested(false)) break;
    int x = 0, y = 0;
    if (ui.touch().takeTap(x, y)) {
      if (m > rowsVisible && x >= W - GUT && y >= top - 4 && y < H - FOOTER_H) {
        first = (first + rowsVisible >= m) ? 0 : first + rowsVisible;
        snapshot();
        drawStatus();
        drawPage();
      }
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
  settleExit(ui);
}

// BLE SPAM - non-connectable advertising flood with Apple proximity pairing,
// Google Fast Pair and Microsoft Swift Pair payloads.
void bleSpam(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();

  if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("cydra");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setAdvertisementType(BLE_GAP_CONN_MODE_NON);
  adv->setScanResponse(false);
  // ADV_NONCONN_IND requires >= 100 ms (0xA0 * 0.625 ms).
  adv->setMinInterval(0xA0);
  adv->setMaxInterval(0xA8);

  static const char *kModes[] = {"APPLE", "FASTPAIR", "SWIFTPAIR", "ALL"};
  static const char *kDesc[] = {"apple proximity pairing", "google fast pair",
                                "microsoft swift pair", "rotates every 100 ms"};
  uint8_t mode = 0;
  uint8_t step = 0;
  uint8_t appleIdx = 0;
  uint8_t prefixIdx = 0;
  bool advOn = false;
  uint32_t sent = 0, shownSent = 0xFFFFFFFFu;
  int shownSub = -1;

  auto drawStatic = [&]() {
    ui.paintBackground();
    ui.header("BLE SPAM", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("MODE", 12, 42, 1);
    t.drawString("PACKETS SENT", 12, 122, 1);
    ui.footer("TAP = NEXT MODE   X / BOOT = EXIT");
  };
  auto drawMode = [&]() {
    t.fillRect(10, 52, W - 20, 54, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(kModes[mode], 12, 56, 3);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString(kDesc[mode], 12, 88, 1);
  };
  auto drawCount = [&]() {
    if (sent == shownSent) return;
    shownSent = sent;
    t.fillRect(10, 134, W - 20, 36, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_AMBER, C_BG);
    char b[16];
    snprintf(b, sizeof(b), "%lu", (unsigned long)sent);
    t.drawString(b, 12, 136, 4);
  };
  auto drawSub = [&](int which) {
    if (which == shownSub) return;
    shownSub = which;
    t.fillRect(10, 180, W - 20, 14, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    char b[40];
    snprintf(b, sizeof(b), "now: %s", kModes[which]);
    t.drawString(b, 12, 182, 1);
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
      d.addData((char *)kAdvFastPair, sizeof(kAdvFastPair));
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
    // Start once, then swap payloads on the live advertiser; restart only if
    // the advertiser is not running.
    if (advOn && adv->isAdvertising()) {
      adv->setAdvertisementData(d);
      if (adv->isAdvertising()) return true;
    }
    adv->stop();
    adv->setAdvertisementData(d);
    advOn = adv->start();
    return advOn;
  };

  drawStatic();
  drawMode();
  drawCount();
  uint32_t lastTick = 0;

  for (;;) {
    if (ui.exitRequested(false)) break;
    int x = 0, y = 0;
    if (ui.touch().takeTap(x, y)) {
      mode = (mode + 1) & 3;
      drawMode();
    }
    uint32_t now = millis();
    if (now - lastTick >= 100) {
      lastTick = now;
      int which = (mode == 3) ? (int)(step % 3) : (int)mode;
      step++;
      if (pushAdv(which)) sent++;
      drawSub(which);
    }
    drawCount();
    delay(8);
  }

  adv->stop();
  NimBLEDevice::deinit(true);
  settleExit(ui);
}

void systemInfo(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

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

  ui.paintBackground();
  ui.header("SYSTEM INFO");

  int y = 38;
  const int step = 16;
  infoLine(t, y, "Chip", chip); y += step;
  infoLine(t, y, "CPU", cores); y += step;
  infoLine(t, y, "Flash", flash); y += step;
  infoLine(t, y, "Sketch", sketch); y += step;
  infoLine(t, y, "Free heap", heap); y += step;
  infoLine(t, y, "Low water", minheap); y += step;
  infoLine(t, y, "Uptime", up); y += step;
  infoLine(t, y, "Die temp", temp); y += step;
  infoLine(t, y, "Reset", rs); y += step;
  infoLine(t, y, "SDK", ESP.getSdkVersion()); y += step;

  String mac = WiFi.macAddress();
  infoLine(t, y, "MAC", mac.c_str());

  ui.footer("X / BOOT = BACK");

  int x, y2;
  ui.waitTap(x, y2, true);
}

void touchTest(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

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

  const int top = 132;
  const int gridBottom = H - FOOTER_H - 2;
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

  int lastX = -100, lastY = -100;
  while (digitalRead(0) == HIGH) {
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
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  const uint16_t colors[6] = { TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE, TFT_BLACK, TFT_YELLOW };
  const char *names[6] = { "RED", "GREEN", "BLUE", "WHITE", "BLACK", "YELLOW" };

  int i = 0;
  while (i < 6) {
    t.fillScreen(colors[i]);
    uint16_t fg = (i == 3 || i == 5) ? TFT_BLACK : TFT_WHITE;
    if (i == 4) fg = C_MUTED;
    t.setTextDatum(TC_DATUM);
    t.setTextColor(fg, colors[i]);
    char buf[40];
    snprintf(buf, sizeof(buf), "%s - tap to continue", names[i]);
    t.drawString(buf, W / 2, H / 2, 2);
    t.drawString("BOOT = back", W / 2, H / 2 + 24, 1);

    int x, y;
    bool got = ui.waitTap(x, y, true);
    if (!got) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }
    if (x < 48 && y < HEADER_H) return;   // header X backs out, not advance
    i++;
  }
}

void about(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  ui.paintBackground();
  ui.header("ABOUT");

  ui.drawBrand(12, 42, false);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("v" CYDRA_VERSION "  //  field build", 12, 80, 1);

  t.setTextColor(C_TEXT, C_BG);
  t.drawString("14 Wi-Fi tools: deauth, portal, recon", 12, 94, 1);
  t.drawString("WPS scan + pixie TLV capture", 12, 106, 1);
  t.drawString("BLE scan + HID keyboard out", 12, 118, 1);
  t.drawString("20 themes, 6 games, SD browser", 12, 130, 1);
  t.drawString("Phone dashboard on :8080", 12, 142, 1);

  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Touch smoothing, scroll bars, best scores.", 12, 160, 1);

  t.setTextColor(C_ACCENT2, C_BG);
  t.drawString("built for field work", 12, 188, 1);

  ui.drawAperture(W - 78, 140, 1);

  ui.footer("BOOT = BACK");
  int x, y;
  ui.waitTap(x, y, true);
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
      upSeen = false;
      synth = false;
      if (!down) {
        down = true;
        fresh = true;
      }
      ui.touch().clearLatch();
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
      int oy = y0 + rows * cell / 2 - 34;
      t.fillRoundRect(W / 2 - 120, oy, 240, 96, 10, C_PANEL);
      t.drawRoundRect(W / 2 - 120, oy, 240, 96, 10, C_BAD);
      ui.termText("GAME OVER", W / 2, oy + 10, 3, C_BAD, C_PANEL, TC_DATUM);
      char b[40];
      snprintf(b, sizeof(b), "score %d  best %u", score, (unsigned)best);
      ui.termText(b, W / 2, oy + 44, 2, C_AMBER, C_PANEL, TC_DATUM);
      ui.termText("tap = retry   X = menu", W / 2, oy + 72, 1, C_MUTED, C_PANEL,
                  TC_DATUM);
      ui.waitRelease(600);
      for (;;) {
        if (ui.exitRequested(false)) {
          settleExit(ui);
          gpref.end();
          return;
        }
        int x = 0, y = 0;
        if (ui.touch().takeTap(x, y)) {
          ui.waitRelease(1200);
          break;
        }
        delay(10);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// ORBIT - tap to reverse your satellite, grab green nodes, dodge red mines.
// ---------------------------------------------------------------------------
void orbit(UI &ui) {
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
    t.fillRoundRect(ox, oy, pw, ph, 10, C_PANEL);
    t.drawRoundRect(ox, oy, pw, ph, 10, C_BAD);
    ui.termText("GAME OVER", cx, oy + 10, 3, C_BAD, C_PANEL, TC_DATUM);
    char b[40];
    snprintf(b, sizeof(b), "score %d   best %u", score, (unsigned)best);
    ui.termText(b, cx, oy + 42, 2, C_AMBER, C_PANEL, TC_DATUM);
    ui.termText("tap = retry   X = menu", cx, oy + 70, 1, C_MUTED, C_PANEL,
                TC_DATUM);
    ui.waitRelease(600);
    for (;;) {
      if (ui.exitRequested(false)) {
        settleExit(ui);
        gpref.end();
        return;
      }
      int x = 0, y = 0;
      if (ui.touch().takeTap(x, y)) {
        ui.waitRelease(1200);
        break;
      }
      delay(10);
    }
  }
}

// ---------------------------------------------------------------------------
// MATRIX - falling glyph wall; tap a column to drop a bright surge on it.
// ---------------------------------------------------------------------------
void matrix(UI &ui) {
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
}  // namespace

void sdFiles(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int saveY = H - FOOTER_H - 28;
  const int listY = 66;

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
    int bw = (W - 60) / 2, bh = 40, by = H - FOOTER_H - 76;
    ui.paintBackground();
    ui.header("SD CARD", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString(title, 12, 52, 3);
    char fit[72];
    t.setTextColor(C_TEXT, C_BG);
    ui.textFit(l1, fit, sizeof(fit), W - 24, 1);
    t.drawString(fit, 12, 96, 1);
    t.setTextColor(C_MUTED, C_BG);
    ui.textFit(l2, fit, sizeof(fit), W - 24, 1);
    t.drawString(fit, 12, 112, 1);
    ui.button(20, by, bw, bh, "RETRY", 0, 2);
    ui.button(W - 20 - bw, by, bw, bh, "EXIT", 0, 2);
    ui.footer(autoRetry ? "AUTO-RETRY  TAP RETRY  X/BOOT = BACK"
                        : "TAP RETRY / EXIT   X / BOOT = BACK");
    uint32_t deadline = millis() + 1200;
    for (;;) {
      if (ui.exitRequested(false)) {
        settleExit(ui);
        return 0;
      }
      if (autoRetry && (int32_t)(millis() - deadline) >= 0) return 1;
      int x = 0, y = 0;
      if (ui.touch().takeTap(x, y) && y >= by && y <= by + bh) {
        if (x >= 20 && x <= 20 + bw) return 1;
        if (x >= W - 20 - bw && x <= W - 20) {
          settleExit(ui);
          return 0;
        }
      }
      delay(8);
    }
  };

  auto drawMounting = [&]() {
    ui.paintBackground();
    ui.header("SD CARD", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("MOUNTING SD...", 12, 52, 2);
    t.setTextColor(C_PANEL2, C_BG);
    t.drawString("CS 5   CLK 18   MOSI 23   MISO 19", 12, 96, 1);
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
  int perPage = (saveY - listY) / 18;
  if (perPage < 1) perPage = 1;
  int page = 0;
  int pageStack[12];
  int depth = 0;
  strcpy(path, "/");
  char notice[40];
  notice[0] = 0;
  uint32_t noticeUntil = 0;
  uint32_t toastUntil = 0;
  bool toastOk = false;

  auto entName = [&](const Entry &e) -> const char * { return namePool + e.off; };
  auto isUp = [&](const Entry &e) -> bool { return (e.flags & 2) != 0; };
  auto isDir = [&](const Entry &e) -> bool { return (e.flags & 1) != 0; };
  auto setNotice = [&](const char *msg) {
    sdCopyUtf8(notice, sizeof(notice), msg);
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
    snprintf(path, sizeof(path), "%s", target);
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
    t.setTextColor(notice[0] ? C_BAD : C_MUTED, C_BG);
    t.drawString(fitR, W - 12, 50, 1);
    t.setTextDatum(TL_DATUM);

    int rowsDrawn = 0;
    for (int i = 0; i < perPage; i++) {
      int n = page * perPage + i;
      if (n >= count) break;
      int ry = listY + i * 18;
      t.fillRoundRect(4, ry, W - 4 - UI_GUTTER, 18, 3, C_PANEL);
      const Entry &e = ents[n];
      const char *nm = entName(e);
      bool up = isUp(e);
      bool dir = isDir(e);
      t.setTextColor((dir || up) ? C_AMBER : C_TEXT, C_PANEL);
      char line[272], fitLine[80];
      if (dir && !up) snprintf(line, sizeof(line), "%s/", nm);
      else snprintf(line, sizeof(line), "%s", nm);
      ui.textFit(line, fitLine, sizeof(fitLine), W - UI_GUTTER - 66, 1);
      t.drawString(fitLine, 10, ry + 2, 1);
      if (!dir && !up) {
        char szb[16];
        sdFmtBytes(e.size, szb, sizeof(szb));
        t.setTextColor(C_MUTED, C_PANEL);
        t.setTextDatum(TR_DATUM);
        t.drawString(szb, W - UI_GUTTER - 6, ry + 2, 1);
        t.setTextDatum(TL_DATUM);
      }
      rowsDrawn++;
    }
    if (rowsDrawn == 0) {
      t.setTextDatum(MC_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("(empty)", W / 2, listY + 24, 1);
      t.setTextDatum(TL_DATUM);
    }
    if (count > perPage) {
      // Rail lives inside [W - UI_GUTTER, W), same band as the tap test.
      int cxg = W - UI_GUTTER / 2;
      int top = listY, bot = listY + perPage * 18;
      t.fillTriangle(cxg - 5, top + 9, cxg + 5, top + 9, cxg, top + 1,
                     page > 0 ? C_AMBER : C_GREEN_DIM);
      t.fillTriangle(cxg - 5, bot - 9, cxg + 5, bot - 9, cxg, bot - 1,
                     page + 1 < pages ? C_AMBER : C_GREEN_DIM);
      int trackY = top + 16, trackH = perPage * 18 - 32;
      if (trackH < 4) trackH = 4;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * perPage / count;
      if (knobH < 10) knobH = 10;
      if (knobH > trackH) knobH = trackH;
      int knobY = trackY + (trackH - knobH) * (pages > 1 ? page / (pages - 1) : 0);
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
    ui.footer("TAP=OPEN  RAIL=PAGE  X/BOOT=BACK");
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
        for (;;) {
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
          if (ui.touch().takeTap(x, y)) {
            if (y >= saveY && y <= saveY + 24 && x >= 6 && x <= W - 6) {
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
        if (ui.exitRequested(true)) {
          settleExit(ui);
          return 1;
        }
        delay(8);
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
      ui.paintBackground();
      ui.header("VIEW", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GREEN, C_BG);
      t.drawString(fitPath, 12, 36, 1);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("(empty)", 12, 64, 2);
      ui.footer("TAP / X / BOOT = BACK");
      for (;;) {
        if (ui.exitRequested(true)) {
          settleExit(ui);
          return 1;
        }
        delay(8);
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
      for (;;) {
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
        if (ui.touch().takeTap(px, py)) {
          int nvp = vp;
          if (py >= saveY && py <= saveY + 24) {
            for (int i = 0; i < 4; i++) {
              if (px < bx[i] || px > bx[i] + bw4[i]) continue;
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
  for (;;) {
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
    int x = 0, y = 0;
    if (!ui.touch().takeTap(x, y)) {
      delay(6);
      continue;
    }
    int ax[3], aw[3];
    sdBarRects(W, 3, ax, aw);
    if (y >= saveY && y <= saveY + 24) {
      if (x >= ax[0] && x <= ax[0] + aw[0]) {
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
      if (x >= ax[1] && x <= ax[1] + aw[1]) {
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
      if (x >= ax[2] && x <= ax[2] + aw[2]) {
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
    if (count > perPage && x >= W - UI_GUTTER && y >= listY && y < listY + perPage * 18) {
      int np = page;
      if (y < listY + 28) np = page > 0 ? page - 1 : 0;
      else if (y >= listY + perPage * 18 - 28) np = page + 1 < pages ? page + 1 : pages - 1;
      if (np != page) {
        page = np;
        draw();
      }
      continue;
    }
    if (x >= 4 && x < W - UI_GUTTER && y >= listY && y < listY + perPage * 18) {
      int row = (y - listY) / 18;
      int n = page * perPage + row;
      if (row < perPage && n < count) {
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
          int savedPage = page;
          int r = loadDir(next, 0);
          if (r == 1) {
            if (depth < 12) pageStack[depth++] = savedPage;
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
    NimBLEDevice::startAdvertising();
  }
};

uint8_t keyFor(char c) {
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
  }
  return 0;
}

NimBLECharacteristic *gBootIn = nullptr;
uint32_t gBleSent = 0;

void sendKey(NimBLECharacteristic *out, uint8_t key) {
  if (!gBleLinked) return;
  // The report map declares Report ID 1, so report-protocol hosts expect the
  // ID as the first byte. Boot-protocol hosts (Windows setup, BIOS, some
  // Android stacks) read the 0x2A22 characteristic instead and expect eight
  // bytes with no report ID, so every keystroke goes out on both pipes.
  // HID over GATT: the Report ID lives in the 0x2908 descriptor, never in the
  // payload. A 9-byte report with a leading 0x01 is rejected as malformed.
  uint8_t r[8] = {0, 0, key, 0, 0, 0, 0, 0};
  out->setValue(r, sizeof(r));
  out->notify();
  if (gBootIn) {
    uint8_t b[8] = {0, 0, key, 0, 0, 0, 0, 0};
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
  const int m = 6, gap = 2, cols = 10, kw = (W - m * 2 - gap * 9) / cols;
  const int kh = 28, ky = 66;

  ui.paintBackground();
  ui.header("BLE KEYS", true);

  auto testBtn = [&]() {
    t.drawRect(W - 66, 38, 56, 22, C_AMBER);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(C_AMBER, C_BG);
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
    t.fillRect(0, ky - 4, W, 5 * (kh + 4) + 6, C_BG);
    for (int r = 0; r < 4; r++) {
      for (int c = 0; c < cols; c++) {
        char ch = rowTxt[r][c];
        if (!ch) continue;
        int x = m + c * (kw + gap);
        int y = ky + r * (kh + 4);
        t.drawRect(x, y, kw, kh, C_GREEN_DIM);
        t.setTextColor(C_GREEN, C_BG);
        t.setTextDatum(MC_DATUM);
        t.drawString(String(ch), x + kw / 2, y + kh / 2, 2);
      }
    }
    int y = ky + 4 * (kh + 4);
    int sw = kw * 4 + gap * 3;
    t.drawRect(m, y, sw, kh, C_GREEN_DIM);
    t.setTextDatum(MC_DATUM);
    t.drawString("SPACE", m + sw / 2, y + kh / 2, 2);
    t.drawRect(m + sw + gap, y, kw * 3 + gap * 2, kh, C_AMBER);
    t.drawString("DEL", m + sw + gap + (kw * 3 + gap * 2) / 2, y + kh / 2, 2);
    int ex = m + sw + gap + kw * 3 + gap * 2 + gap;
    t.drawRect(ex, y, W - m - ex, kh, C_GREEN_DIM);
    t.drawString("ENTER", ex + (W - m - ex) / 2, y + kh / 2, 2);
    t.setTextDatum(TL_DATUM);
  };

  status();
  keys();
  // One-tap sanity check: types "test" so a host can be verified without
  // hunting for letters.
  ui.footer("TAP = TYPE    BOOT = EXIT");

  int lastX = -1, lastY = -1;
  bool wasDown = false;
  for (;;) {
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
      lastX = x;
      lastY = y;
    } else if (wasDown) {
      if (lastY < HEADER_H) break;
      if (lastX >= W - 66 && lastX < W - 10 && lastY >= 38 && lastY < 60) {
        static const char *probe = "test";
        for (int i = 0; probe[i]; i++) {
          uint8_t k = keyFor(probe[i]);
          if (k) sendKey(out, k);
        }
        status();
        wasDown = down;
        continue;
      }
      int cch = -1;
      for (int r = 0; r < 4 && cch < 0; r++)
        for (int c = 0; c < cols; c++) {
          char ch = rowTxt[r][c];
          if (!ch) continue;
          int kx = m + c * (kw + gap);
          int kyy = ky + r * (kh + 4);
          if (lastX >= kx && lastX < kx + kw && lastY >= kyy && lastY < kyy + kh) {
            uint8_t k = keyFor(ch);
            if (k) sendKey(out, k);
            cch = 0;
            break;
          }
        }
      int by = ky + 4 * (kh + 4);
      int sw = kw * 4 + gap * 3;
      if (lastY >= by && lastY < by + kh) {
        if (lastX < m + sw) sendKey(out, 0x2C);
        else if (lastX < m + sw + gap + kw * 3 + gap * 2) sendKey(out, 0x2A);
        else sendKey(out, 0x28);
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

// Palette picker. Bruce's UI colour set, one line per look. Choosing a name
// applies it and paints a preview built from the same components the rest of
// the firmware uses, so the buttons, rows and status colours are all visible
// before you commit to it.
void themePick(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();
  const uint8_t n = themeCount();
  const uint8_t orig = themeCurrent();
  const int GUT = UI_GUTTER;
  const int rx = 4, rw = W - rx - GUT;   // rows end where the rail begins
  const int TOP = 40, ROW = 28, VIS = (H - TOP - 42) / ROW;
  int first = 0;

  for (;;) {
    ui.paintBackground();
    ui.header("THEMES", true);
    t.setTextDatum(TL_DATUM);
    for (int i = 0; i < VIS && first + i < n; i++) {
      int idx = first + i;
      int y = TOP + i * ROW;
      int bh = ROW - 4;
      uint16_t p[11];
      themePreviewColors((uint8_t)idx, p);
      bool cur = idx == (int)orig;
      t.fillRoundRect(rx, y, rw, bh, 6, p[1]);
      t.drawRoundRect(rx, y, rw, bh, 6, cur ? C_AMBER : ui.shade(C_PANEL, 24));
      // bg / raised panel / primary accent / secondary accent swatches
      static const uint8_t chipSlot[4] = {0, 2, 3, 5};
      for (int k = 0; k < 4; k++) {
        int cx = rx + 6 + k * 19;
        t.fillRoundRect(cx, y + 4, 16, bh - 8, 3, p[chipSlot[k]]);
        t.drawRoundRect(cx, y + 4, 16, bh - 8, 3, p[8]);
      }
      char nm[40], fit[40];
      snprintf(nm, sizeof(nm), "%s", themeName((uint8_t)idx));
      ui.textFit(nm, fit, sizeof(fit), rw - 88 - (cur ? 44 : 8), 2);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(p[7], p[1]);
      t.drawString(fit, rx + 88, y + 6, 2);
      if (cur) {
        t.fillRoundRect(rx + rw - 40, y + 6, 34, 14, 4, p[3]);
        ui.termText("NOW", rx + rw - 23, y + 10, 1, p[0], p[3], TC_DATUM);
      }
    }
    // Gutter rail: drawn and hit-tested only in [W - GUT, W).
    if (n > VIS) {
      int cxg = W - GUT / 2;
      int trackY = TOP + 14, trackH = VIS * ROW - 26;
      t.fillRoundRect(cxg - 2, trackY, 4, trackH, 2, C_PANEL2);
      int knobH = trackH * VIS / n;
      if (knobH < 12) knobH = 12;
      int pages = (n + VIS - 1) / VIS;
      int lastPage = pages > 1 ? pages - 1 : 1;
      int knobY = trackY + (trackH - knobH) * (first / VIS) / lastPage;
      t.fillRoundRect(cxg - 2, knobY, 4, knobH, 2, C_AMBER);
      t.fillTriangle(cxg - 5, TOP + 11, cxg + 5, TOP + 11, cxg, TOP + 3,
                     first > 0 ? C_AMBER : C_GREEN_DIM);
      t.fillTriangle(cxg - 5, TOP + VIS * ROW - 8, cxg + 5, TOP + VIS * ROW - 8,
                     cxg, TOP + VIS * ROW + 2,
                     (first + VIS < n) ? C_AMBER : C_GREEN_DIM);
    }
    char foot[56];
    int last = first + VIS;
    if (last > n) last = n;
    snprintf(foot, sizeof(foot), "%d-%d/%d  SIDE = PAGE  X = EXIT", first + 1,
             last, (int)n);
    ui.footer(foot);

    int x = 0, y = 0;
    if (!ui.waitTap(x, y, true)) return;  // header X or BOOT
    if (x >= W - GUT) {                   // gutter: page the list
      if (n > VIS) {
        // Whole pages only, so the tail page (e.g. 4 rows of 20 at VIS=8)
        // never overlaps the previous one.
        if (y < H / 2) {
          if (first >= VIS) first -= VIS;
        } else if (first + VIS < n) {
          first += VIS;
        }
      }
      continue;
    }
    if (x < rx || x >= rx + rw) continue;
    if (y < TOP || y >= TOP + VIS * ROW) continue;
    int rel = y - TOP;
    if (rel % ROW >= ROW - 4) continue;
    int idx = first + rel / ROW;
    if (idx < 0 || idx >= (int)n) continue;

    // Live preview: the tapped palette takes over the whole UI at once.
    themeApply((uint8_t)idx, false);
    uiPolishPalette();
    ui.paintBackground();
    ui.header("PREVIEW", true);
    t.setTextDatum(TL_DATUM);
    char b[48];
    snprintf(b, sizeof(b), "%u/%u  %s", (unsigned)(idx + 1), (unsigned)n,
             themeName((uint8_t)idx));
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(b, 12, 38, 2);

    uint16_t c[11];
    themePreviewColors((uint8_t)idx, c);
    const bool tall = H >= 280;
    const int cardX = 12, cardY = 58, cardW = W - 24;
    const int cardH = tall ? 112 : 74;
    ui.glassPanel(cardX, cardY, cardW, cardH, 8, C_PANEL);
    t.fillRoundRect(cardX + 10, cardY + 8, 34, 16, 4, C_PANEL2);
    ui.termText("01", cardX + 27, cardY + 12, 1, C_AMBER, C_PANEL2, TC_DATUM);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_TEXT, C_PANEL);
    t.drawString("SAMPLE CARD", cardX + 52, cardY + 10, 2);
    t.setTextColor(C_MUTED, C_PANEL);
    t.drawString("muted hint text", cardX + 52, cardY + 28, 1);
    if (tall) t.drawString("panels + accent + status", cardX + 52, cardY + 42, 1);
    // Mini skin preview: mascot sprite + tag of the inspected theme.
    const int mx = cardX + cardW - 44, my = cardY + (tall ? 26 : 20);
    uint8_t ms = themeMascot((int)idx);
    if (ms == THEME_MASCOT_PENGUIN) ui.drawPenguin(mx + 6, my, 1);
    else if (ms == THEME_MASCOT_DOLPHIN) ui.drawDolphin(mx, my, 1, 0);
    else if (ms == THEME_MASCOT_SHARK) ui.drawShark(mx, my, 1, 0);
    if (ms == THEME_MASCOT_PENGUIN || ms == THEME_MASCOT_DOLPHIN ||
        ms == THEME_MASCOT_SHARK) {
      ui.termText(themeTag((int)idx), cardX + cardW - 8, cardY + 8, 1,
                  C_AMBER, C_PANEL, TR_DATUM);
    }
    int sbY = cardY + cardH - (tall ? 40 : 28);
    int sbH = tall ? 26 : 22;
    ui.button(cardX + 10, sbY, 112, sbH, "ACTION", 1, 1);
    ui.button(cardX + 128, sbY, 76, sbH, "OK", 0, 1);
    t.fillRoundRect(cardX + cardW - 66, sbY, 54, sbH, 6, C_BAD);
    ui.termText("DEL", cardX + cardW - 39, sbY + (tall ? 7 : 5), 1, C_BG, C_BAD,
                TC_DATUM);

    static const char *lab[6] = {"BG", "PANEL", "TEXT", "ACCENT", "AMBER", "BAD"};
    static const uint8_t slot[6] = {0, 1, 7, 3, 5, 10};
    const int cols = 3, gap = 4, ch = 22;
    const int cw = (W - 24 - (cols - 1) * gap) / cols;
    const int sy0 = cardY + cardH + 8;
    for (int i = 0; i < 6; i++) {
      int cx = 12 + (i % cols) * (cw + gap);
      int cy = sy0 + (i / cols) * (ch + 4);
      t.fillRoundRect(cx, cy, cw, ch, 5, C_PANEL);
      t.drawRoundRect(cx, cy, cw, ch, 5, C_GREEN_DIM);
      t.fillRoundRect(cx + 3, cy + 3, 22, ch - 6, 3, c[slot[i]]);
      t.drawRoundRect(cx + 3, cy + 3, 22, ch - 6, 3, C_MUTED);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, C_PANEL);
      t.drawString(lab[i], cx + 29, cy + 3, 1);
      t.setTextColor(C_MUTED, C_PANEL);
      snprintf(b, sizeof(b), "#%04X", c[slot[i]]);
      t.drawString(b, cx + 29, cy + 12, 1);
    }

    const int bw = 118, bh = 26, by = H - 50;
    const int lx = 16, rxBtn = W - 16 - bw;
    auto drawBtn = [&](int bx, const char *label, bool hot) {
      ui.button(bx, by, bw, bh, label, hot ? 1 : 0, 2);
    };
    drawBtn(lx, "KEEP", false);
    drawBtn(rxBtn, "CANCEL", false);
    ui.footer("TAP A BUTTON   X = BACK");

    bool backToList = false;
    while (!backToList) {
      int cx = 0, cy = 0;
      if (!ui.waitTap(cx, cy, true)) {  // header X or BOOT = cancel
        themeApply(orig, false);
        uiPolishPalette();
        backToList = true;
        break;
      }
      if (cy < by || cy >= by + bh) continue;
      if (cx >= lx && cx < lx + bw) {  // KEEP: flash the button, persist
        drawBtn(lx, "KEEP", true);
        delay(160);
        themeApply((uint8_t)idx, true);
        uiPolishPalette();
        return;
      }
      if (cx >= rxBtn && cx < rxBtn + bw) {  // CANCEL: flash, restore original
        drawBtn(rxBtn, "CANCEL", true);
        delay(160);
        themeApply(orig, false);
        uiPolishPalette();
        backToList = true;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// PONG  - drag anywhere to slide the bottom paddle 1:1, auto-serve, footer
// pause button, first to 7. Ball spins off the paddle based on where it lands.
// ---------------------------------------------------------------------------
void pong(UI &ui) {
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

  ui.paintBackground();
  ui.header("REACTION", true);
  ui.footer("TAP = START   BOOT = BACK");
  stage(C_PANEL, C_AMBER, "READY?", C_AMBER);
  stats("tap when the stage turns green", C_MUTED);
  int x = 0, y = 0;
  if (!ui.waitTap(x, y, true)) return;
  if (ui.isBack(x, y)) return;

  for (;;) {
    ui.paintBackground();
    ui.header("REACTION", true);
    ui.footer("WAIT FOR GREEN   BOOT = BACK");
    stage(C_PANEL, C_BAD, "WAIT...", C_BAD);
    stats("early taps do not count", C_MUTED);
    uint32_t wait = 900 + (esp_random() % 2200);
    uint32_t w0 = millis();
    bool early = false;
    while (millis() - w0 < wait) {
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

    uint32_t ms = 0;
    bool slow = false;
    if (early) {
      ui.waitRelease(400);
    } else {
      stage(C_GOOD, C_GOOD, "TAP!", C_BG);
      stats("go go go", C_MUTED);
      uint32_t g0 = millis();
      for (;;) {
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
      if (!slow) ui.waitRelease(400);
    }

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
      bool fresh = false, allFresh = false;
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
    if (!ui.waitTap(x, y, true)) return;
    if (ui.isBack(x, y)) return;
  }
}

// ---------------------------------------------------------------------------
// MEMORY - 4x4 tile match: tap to flip, clear matched / mismatched states.
// ---------------------------------------------------------------------------
void memory(UI &ui) {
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
    newGame();
    drawBoard();
    tr = TouchTracker();
    for (;;) {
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
    t.fillRoundRect(ox, oy, ow, oh, 10, C_PANEL);
    t.drawRoundRect(ox, oy, ow, oh, 10, C_GOOD);
    ui.termText("YOU WIN!", W / 2, oy + 12, 3, C_GOOD, C_PANEL, TC_DATUM);
    char b[40];
    snprintf(b, sizeof(b), "moves: %d", moves);
    ui.termText(b, W / 2, oy + 44, 2, C_AMBER, C_PANEL, TC_DATUM);
    snprintf(b, sizeof(b), "best %u   tap = again", (unsigned)best);
    ui.termText(b, W / 2, oy + 76, 1, C_MUTED, C_PANEL, TC_DATUM);
    ui.waitRelease(400);
    tr = TouchTracker();
    for (;;) {
      if (ui.exitRequested(false)) {
        settleExit(ui);
        return;
      }
      if (tr.poll(ui) && tr.fresh) break;
      delay(8);
    }
    ui.waitRelease(400);  // let the retry tap lift before the next board
  }
}

}  // namespace modules
