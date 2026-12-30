#include "modules.h"

#include <Arduino.h>
#include <WiFi.h>
#include <NimBLEHIDDevice.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <esp_chip_info.h>
#include <esp_system.h>
#include "config.h"
#include "theme.h"
#include "ui.h"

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

}  // namespace

namespace modules {

void smiley(UI &ui) {
  ui.smiley(8000);
}

void wifiScan(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  while (true) {
    t.fillScreen(C_BG);
    ui.header("WI-FI SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Scanning 2.4 GHz...", 12, 48, 2);

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(120);
    int found = WiFi.scanNetworks(false, true);   // sync, include hidden

    t.fillScreen(C_BG);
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
        drawRow(t, 0, y, W, rowH - 1, (i & 1) ? C_PANEL : C_BG);
        String ssid = WiFi.SSID(idx);
        if (ssid.length() == 0) ssid = "<hidden>";
        if (WiFi.encryptionType(idx) != WIFI_AUTH_OPEN) ssid += " *";
        char left[64];
        ui.textFit(ssid.c_str(), left, sizeof(left), W - 124, 2);
        int rssi = WiFi.RSSI(idx);
        char right[20];
        snprintf(right, sizeof(right), "ch%u %d", WiFi.channel(idx), rssi);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, (i & 1) ? C_PANEL : C_BG);
        t.drawString(left, 10, y + 3, 2);
        uint16_t rc = rssi > -60 ? C_GOOD : (rssi > -75 ? C_ACCENT : C_BAD);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(rc, (i & 1) ? C_PANEL : C_BG);
        t.drawString(right, W - 10, y + 3, 2);
      }
      if (n > rows) {
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(">", W - 20, H - FOOTER_H - 26, 2);
      }
    };

    if (n <= 0) {
      t.setTextColor(C_MUTED, C_BG);
      t.drawString(n < 0 ? "Scan busy. Tap to retry." : "Nothing in range. Tap to rescan.",
                   12, 70, 2);
    } else {
      drawPage();
    }

    ui.footer("TAP = RESCAN    BOOT = BACK");

    bool rescan = false;
    while (!rescan) {
      int x, y;
      bool got = ui.waitTap(x, y, true);
      if (!got || (x < 44 && y < HEADER_H)) {
        WiFi.scanDelete();
        WiFi.mode(WIFI_OFF);
        return;
      }
      if (n > rows && x > W - 44) {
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
  static bool inited = false;
  if (!inited) {
    if (!NimBLEDevice::getInitialized()) NimBLEDevice::init("cydra");
    inited = true;
  }

  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  while (true) {
    t.fillScreen(C_BG);
    ui.header("BLE SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Scanning 5 seconds...", 12, 48, 2);

    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(99);
    scan->clearResults();
    NimBLEScanResults res = scan->start(5, false);

    struct Row {
      char name[28];
      char addr[20];
      int rssi;
    };
    Row rows[32];
    int m = 0;
    for (int i = 0; i < res.getCount() && m < 32; i++) {
      NimBLEAdvertisedDevice dev = res.getDevice(i);
      Row &r = rows[m];
      if (dev.haveName()) {
        snprintf(r.name, sizeof(r.name), "%s", dev.getName().c_str());
      } else {
        snprintf(r.name, sizeof(r.name), "(no name)");
      }
      snprintf(r.addr, sizeof(r.addr), "%s", dev.getAddress().toString().c_str());
      r.rssi = dev.getRSSI();
      m++;
    }
    for (int i = 0; i < m; i++) {
      for (int j = i + 1; j < m; j++) {
        if (rows[j].rssi > rows[i].rssi) {
          Row tmp = rows[i];
          rows[i] = rows[j];
          rows[j] = tmp;
        }
      }
    }

    t.fillScreen(C_BG);
    ui.header("BLE SCAN");
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_ACCENT, C_BG);
    char head[40];
    snprintf(head, sizeof(head), "%d devices", m);
    t.drawString(head, 12, 40, 2);

    if (m == 0) {
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("No BLE devices found.", 12, 70, 2);
    }

    const int top = 60;
    const int rowH = 32;
    const int rowsVisible = (t.height() - top - FOOTER_H - 2) / rowH;
    int first = 0;

    auto drawPage = [&]() {
      t.fillRect(0, top - 4, W, rowsVisible * rowH + 6, C_BG);
      for (int i = first; i < m && i < first + rowsVisible; i++) {
        int y = top + (i - first) * rowH;
        drawRow(t, 0, y, W, rowH - 1, (i & 1) ? C_PANEL : C_BG);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, (i & 1) ? C_PANEL : C_BG);
        char nm[40];
        ui.textFit(rows[i].name, nm, sizeof(nm), W - 92, 2);
        t.drawString(nm, 10, y + 2, 2);
        t.setTextColor(C_MUTED, (i & 1) ? C_PANEL : C_BG);
        t.drawString(rows[i].addr, 10, y + 19, 1);

        t.setTextDatum(TR_DATUM);
        uint16_t rc = rows[i].rssi > -60 ? C_GOOD : (rows[i].rssi > -80 ? C_ACCENT : C_BAD);
        t.setTextColor(rc, (i & 1) ? C_PANEL : C_BG);
        char rbuf[12];
        snprintf(rbuf, sizeof(rbuf), "%d", rows[i].rssi);
        t.drawString(rbuf, W - 10, y + 8, 2);
      }
      if (m > rowsVisible) {
        t.setTextColor(C_GREEN, C_BG);
        t.drawString(">", W - 20, H - FOOTER_H - 26, 2);
      }
    };
    drawPage();

    scan->clearResults();
    ui.footer("TAP = RESCAN    BOOT = BACK");

    int x, y;
    bool got = ui.waitTap(x, y, true);
    while (got && m > rowsVisible && x > W - 44 && !(x < 44 && y < HEADER_H)) {
      first = (first + rowsVisible >= m) ? 0 : first + rowsVisible;
      drawPage();
      got = ui.waitTap(x, y, true);
    }
    if (!got || (x < 44 && y < HEADER_H)) {
      // Drop the BLE stack when leaving the screen. Idle NimBLE still keeps
      // the radio warm, and this build is supposed to sip battery.
      scan->stop();
      scan->clearResults();
      NimBLEDevice::deinit(true);
      inited = false;
      return;
    }
  }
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

  t.fillScreen(C_BG);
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

  t.fillScreen(C_BG);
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
    if (ui.backTapped()) break;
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
  while (digitalRead(0) == LOW) delay(10);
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

  t.fillScreen(C_BG);
  ui.header("ABOUT");

  ui.drawBrand(12, 42, false);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("v" CYD_LITE_VERSION "  //  field build", 12, 80, 1);

  t.setTextColor(C_TEXT, C_BG);
  t.drawString("16 Wi-Fi tools: deauth, portal, recon", 12, 94, 1);
  t.drawString("WPS scan + pixie TLV capture", 12, 106, 1);
  t.drawString("BLE scan + HID keyboard out", 12, 118, 1);
  t.drawString("18 themes, 6 games, SD browser", 12, 130, 1);
  t.drawString("Phone dashboard on :8080", 12, 142, 1);

  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Touch smoothing, scroll bars, best scores.", 12, 160, 1);

  t.setTextColor(C_ACCENT2, C_BG);
  t.drawString("built for field work", 12, 188, 1);

  ui.drawAfMark(W - 78, 140, 1);

  ui.footer("BOOT = BACK");
  int x, y;
  ui.waitTap(x, y, true);
}

// ---------------------------------------------------------------------------
// SNAKE - swipe anywhere to steer, tap the header to leave.
// ---------------------------------------------------------------------------
void snake(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int cell = 10;
  const int cols = W / cell;
  const int rows = (H - HEADER_H - FOOTER_H) / cell;
  const int y0 = HEADER_H;

  int sx[96], sy[96];
  int len = 4, dx = 1, dy = 0, fx, fy, score = 0;
  int qdx = 1, qdy = 0;  // one queued turn per tick, never a reversal
  Preferences gpref;
  gpref.begin("cydgame", false);
  uint16_t best = gpref.getUShort("snake", 0);
  uint32_t speed = 150;

  auto put = [&](int cx, int cy, uint16_t col) {
    t.fillRect(cx * cell, y0 + cy * cell, cell, cell, col);
  };

  auto reset = [&]() {
    len = 4;
    dx = 1;
    dy = 0;
    qdx = 1;
    qdy = 0;
    score = 0;
    speed = 150;
    for (int i = 0; i < len; i++) {
      sx[i] = 4 - i;
      sy[i] = rows / 2;
    }
    fx = cols / 2;
    fy = rows / 2;
  };

  auto scoreDraw = [&]() {
    char b[16];
    snprintf(b, sizeof(b), "%d", score);
    t.fillRect(W - 90, 5, 78, 22, C_BG);
    ui.termText(b, W - 12, 6, 2, C_AMBER, C_BG, TR_DATUM);
  };

  auto frame = [&]() {
    t.fillScreen(C_BG);
    ui.header("SNAKE", true);
    ui.footer("SWIPE = TURN    TAP HEADER = QUIT");
    for (int x = 0; x <= cols; x++)
      for (int y = 0; y <= rows; y++)
        if (!(x % 4) && !(y % 4)) t.drawPixel(x * cell, y0 + y * cell, C_PANEL2);
    scoreDraw();
    put(fx, fy, C_AMBER);
    for (int i = len - 1; i >= 0; i--) put(sx[i], sy[i], i ? C_GREEN : C_TEXT);
  };

  reset();
  frame();

  uint32_t last = millis();
  uint32_t lastTurn = 0;
  int upFrames = 0;
  bool haveBase = false;
  int px = 0, py = 0;

  for (;;) {
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }

    int tx = 0, ty = 0;
    bool down = ui.touch().readSmooth(tx, ty);
    if (down) {
      upFrames = 0;
      if (ui.isBack(tx, ty)) return;
      if (!haveBase) {
        haveBase = true;
        px = tx;
        py = ty;
      }
      int ddx = tx - px, ddy = ty - py;
      int ax = abs(ddx), ay = abs(ddy);
      // Flick-friendly steering: 14 px travel with a 1.15x dominant axis
      // turns short swipes immediately, a 90 ms cooldown stops one long drag
      // turning twice, and the baseline only resets after 3 empty samples.
      if ((ax >= 14 || ay >= 14) && (uint32_t)(millis() - lastTurn) > 90) {
        if (ax >= ay && ax * 100 >= ay * 115) {
          int nd = ddx > 0 ? 1 : -1;
          if (nd != dx) { qdx = nd; qdy = 0; lastTurn = millis(); }
          px = tx; py = ty;
        } else if (ay > ax && ay * 100 >= ax * 115) {
          int nd = ddy > 0 ? 1 : -1;
          if (nd != dy) { qdx = 0; qdy = nd; lastTurn = millis(); }
          px = tx; py = ty;
        }
      }
    } else if (++upFrames > 3) {
      haveBase = false;
    }

    if (millis() - last < speed) {
      delay(6);
      continue;
    }
    last = millis();

    // Apply at most one queued turn, and refuse a reversal even if the finger
    // swiped twice between ticks.
    if ((qdx || qdy) && !(qdx == -dx && qdy == -dy)) { dx = qdx; dy = qdy; }
    qdx = 0; qdy = 0;

    int nx = sx[0] + dx, ny = sy[0] + dy;
    bool ate = (nx == fx && ny == fy);
    bool hit = nx < 0 || ny < 0 || nx >= cols || ny >= rows;
    // The tail cell vacates this tick unless we are growing, so it is safe.
    int bodyEnd = ate ? len : len - 1;
    for (int i = 1; i < bodyEnd && !hit; i++)
      if (sx[i] == nx && sy[i] == ny) hit = true;
    if (hit) break;
    if (!ate) put(sx[len - 1], sy[len - 1], C_BG);
    uint8_t tailX = sx[len - 1], tailY = sy[len - 1];
    for (int i = len - 1; i > 0; i--) {
      sx[i] = sx[i - 1];
      sy[i] = sy[i - 1];
    }
    sx[0] = nx;
    sy[0] = ny;

    put(sx[0], sy[0], C_TEXT);
    if (len > 1) put(sx[1], sy[1], C_GREEN);

    if (ate) {
      if (len < 95) {
        sx[len] = tailX;
        sy[len] = tailY;
        len++;
      }
      score += 10;
      if (speed > 70) speed -= 4;
      do {
        fx = random(0, cols);
        fy = random(0, rows);
        hit = false;
        for (int i = 0; i < len; i++)
          if (sx[i] == fx && sy[i] == fy) hit = true;
      } while (hit);
      put(fx, fy, C_AMBER);
      scoreDraw();
    }
  }

  t.fillRect(0, y0 + rows * cell / 2 - 28, W, 56, C_BG);
  t.drawRect(0, y0 + rows * cell / 2 - 28, W, 56, C_BAD);
  t.setTextDatum(TC_DATUM);
  t.setTextColor(C_BAD, C_BG);
  t.drawString("GAME OVER", W / 2, y0 + rows * cell / 2 - 20, 2);
  char b[32];
  snprintf(b, sizeof(b), "score %d", score);
  t.setTextColor(C_AMBER, C_BG);
  t.drawString(b, W / 2, y0 + rows * cell / 2 + 8, 2);
  if (score > best) {
    best = score;
    gpref.putUShort("snake", best);
  }
  snprintf(b, sizeof(b), "best %u", (unsigned)best);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString(b, W / 2, y0 + rows * cell / 2 + 30, 1);
  t.setTextDatum(TL_DATUM);
  delay(180);
  int x, y;
  ui.waitTap(x, y, true);
  gpref.end();
}

// ---------------------------------------------------------------------------
// ORBIT - a rotating wireframe globe. Pure maths, no assets.
// ---------------------------------------------------------------------------
void orbit(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int areaTop = HEADER_H + 2, areaBot = H - FOOTER_H - 2;
  const int areaH = areaBot - areaTop;
  int r = (W < H ? W : H) / 3;
  if (r + 26 > areaH / 2) r = areaH / 2 - 26;
  if (r < 12) r = 12;
  int cx = W / 2, cy = areaTop + areaH / 2;

  t.fillScreen(C_BG);
  ui.header("ORBIT", true);
  ui.footer("TAP = BACK");

  for (int i = 0; i < 110; i++)
    t.drawPixel(random(W), random(HEADER_H + 2, H - FOOTER_H),
                t.color565(0, random(25, 90), 0));

  float ang = 0.0f;
  for (;;) {
    int bx0 = cx - r - 26, by0 = cy - r - 26;
    int bx1 = bx0 + (r + 26) * 2, by1 = by0 + (r + 26) * 2;
    if (by0 < areaTop) by0 = areaTop;
    if (by1 > areaBot) by1 = areaBot;
    if (bx0 < 0) bx0 = 0;
    if (bx1 > W) bx1 = W;
    t.fillRect(bx0, by0, bx1 - bx0, by1 - by0, C_BG);
    for (int i = 0; i < 26; i++) {
      int x = cx - r - 24 + (int)((i * 37 + (int)(ang * 9)) % (r * 2 + 48));
      int y = cy - r - 24 + (int)((i * 53) % (r * 2 + 48));
      if (y >= areaTop && y < areaBot) t.drawPixel(x, y, t.color565(0, 40 + (i % 4) * 14, 0));
    }
    ui.globe(cx, cy, r, ang, C_GREEN);
    // orbit ring with a moon
    int rx = r + 17, ry = (r + 17) / 3;
    t.drawEllipse(cx, cy, rx, ry, C_GREEN_DIM);
    float m = ang * 1.7f;
    t.fillCircle(cx + (int)(cosf(m) * rx), cy + (int)(sinf(m) * ry), 3, C_AMBER);
    ang += 0.075f;

    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }
    if (ui.touch().pressed()) {
      delay(150);
      return;
    }
    delay(8);
  }
}

// ---------------------------------------------------------------------------
// MATRIX - the falling glyph wall.
// ---------------------------------------------------------------------------
void matrix(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  const int cw = 12;
  const int cols = W / cw;
  const int top = HEADER_H, bot = H - FOOTER_H - 16;
  static const char *glyph = "01<>[]{}()/\\|=+*#$%&@";

  int y[64], sp[64];
  for (int i = 0; i < cols && i < 64; i++) {
    y[i] = random(top, bot);
    sp[i] = 4 + random(0, 9);
  }

  t.fillScreen(C_BG);
  ui.header("MATRIX", true);
  ui.footer("TAP = BACK");

  uint32_t frame = 0;
  for (;;) {
    frame++;
    for (int i = 0; i < cols; i++) {
      if ((frame % (uint32_t)sp[i]) != 0) continue;
      int x = i * cw;
      // Only paint glyph cells inside the play field; anything clipping the
      // header or the footer key line is skipped instead of overprinted.
      auto cell = [&](int yy, uint16_t col) {
        if (yy >= top + 12 && yy + 14 <= bot + 12) {
          t.setTextColor(col, C_BG);
          t.drawChar(glyph[random(0, strlen(glyph))], x, yy, 2);
        }
      };
      if (y[i] - cw >= top + 12) {
        t.setTextColor(C_BG, C_BG);
        t.drawChar(' ', x, y[i] - cw, 2);
      }
      cell(y[i] - cw / 2, t.color565(0, 80, 0));
      cell(y[i], C_GREEN);
      y[i] += cw;
      if (y[i] > bot + random(0, 80)) {
        y[i] = top;
        sp[i] = 4 + random(0, 9);
      }
    }
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }
    if (ui.touch().pressed()) {
      delay(120);
      return;
    }
    delay(26);
  }
}

// ---------------------------------------------------------------------------
// SD CARD - mount the slot on VSPI and browse it. Tap the bottom left strip
// to dump the captured credentials and a system snapshot to /cyd-log.txt.
// ---------------------------------------------------------------------------
void sdFiles(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();

  static SPIClass sdSPI(VSPI);
  sdSPI.begin(18, 19, 23, 5);
  bool mounted = false;
  const uint32_t kSpeeds[] = {10000000, 4000000, 1000000};
  for (uint8_t i = 0; i < sizeof(kSpeeds) / sizeof(kSpeeds[0]); i++) {
    if (SD.begin(5, sdSPI, kSpeeds[i])) { mounted = true; break; }
    SD.end();   // clear a failed init before the next speed
  }
  if (!mounted) {
    t.fillScreen(C_BG);
    ui.header("SD CARD", true);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("NO CARD", 12, 52, 3);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("CS 5   CLK 18   MOSI 23   MISO 19", 12, 96, 1);
    t.drawString("FAT32, 32 GB or smaller", 12, 112, 1);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    SD.end();
    sdSPI.end();
    pinMode(5, OUTPUT);
    digitalWrite(5, HIGH);
    return;
  }

  uint64_t total = SD.totalBytes();
  uint64_t used = SD.usedBytes();
  char cap[64];
  snprintf(cap, sizeof(cap), "%.1f / %.1f MB used", used / 1048576.0,
           total / 1048576.0);

  static char names[100][48];
  static char paths[100][112];
  static uint32_t sizes[100];
  static bool dirs[100];
  int count = 0;
  const int perPage = 7;
  int page = 0;
  String path = "/";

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

  auto load = [&]() {
    count = 0;
    page = 0;
    File dir = SD.open(path);
    if (!dir) return;
    if (path != "/") {
      snprintf(names[count], sizeof(names[0]), "..");
      snprintf(paths[count], sizeof(paths[0]), "%s", path.c_str());
      dirs[count] = true;
      sizes[count] = 0;
      count++;
    }
    for (;;) {
      File f = dir.openNextFile();
      if (!f) break;
      if (count < 100) {
        snprintf(names[count], sizeof(names[0]), "%s", f.name());
        snprintf(paths[count], sizeof(paths[0]), "%s", f.path());
        sizes[count] = f.size();
        dirs[count] = f.isDirectory();
        count++;
      }
      f.close();
    }
    dir.close();
  };
  load();

  auto unmount = [&]() {
    SD.end();
    sdSPI.end();
    pinMode(5, OUTPUT);
    digitalWrite(5, HIGH);
  };

  auto draw = [&]() {
    t.fillScreen(C_BG);
    ui.header("SD CARD", true);
    t.setTextDatum(TL_DATUM);
    char b[64];
    const char *shown = path.c_str();
    char fitPath[44];
    ui.textFit(shown, fitPath, sizeof(fitPath), W - 24, 1);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(fitPath, 12, 38, 1);
    snprintf(b, sizeof(b), "%s  %d items", cap, count);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString(b, 12, 52, 1);

    int y = 68;
    for (int i = 0; i < perPage; i++) {
      int n = page * perPage + i;
      if (n >= count) break;
      t.fillRect(6, y - 2, W - 12, 18, C_PANEL);
      const char *nm = names[n];
      bool up = (strcmp(nm, "..") == 0);
      t.setTextColor(up ? C_AMBER : (dirs[n] ? C_AMBER : C_TEXT), C_PANEL);
      char line[48];
      if (dirs[n] && !up)
        snprintf(line, sizeof(line), "%s/", nm);
      else
        snprintf(line, sizeof(line), "%s", nm);
      char fit[48];
      ui.textFit(line, fit, sizeof(fit), W - 96, 1);
      t.drawString(fit, 10, y, 1);
      if (!dirs[n]) {
        snprintf(b, sizeof(b), "%luK", (unsigned long)(sizes[n] / 1024));
        t.setTextColor(C_MUTED, C_PANEL);
        t.drawString(b, W - 60, y, 1);
      }
      y += 18;
    }

    t.fillRoundRect(6, H - FOOTER_H - 28, 132, 24, 5, C_AMBER);
    ui.termText("SAVE LOG", 72, H - FOOTER_H - 24, 2, C_BG, C_AMBER, TC_DATUM);
    ui.footer("TAP = OPEN   BOTTOM LEFT = SAVE LOG   BOOT = BACK");
  };
  draw();

  auto view = [&](const String &file) {
    static char buf[6145];
    File f = SD.open(file);
    if (!f) return;
    // Show the tail of large logs (the newest lines), not the first block.
    size_t sz = f.size();
    if (sz > sizeof(buf) - 1) {
      f.seek(sz - (sizeof(buf) - 1));
      // drop a partial first line so the view does not start mid-word
      char c0 = 0;
      while (f.available() && (c0 = (char)f.read()) != '\n') {}
    }
    size_t n = f.read((uint8_t *)buf, sizeof(buf) - 1);
    f.close();
    buf[n] = 0;
    int bad = 0;
    for (size_t i = 0; i < n; i++) {
      uint8_t c = (uint8_t)buf[i];
      if (c < 9 || (c > 13 && c < 32) || c > 126) bad++;
    }
    bool binary = n && (bad * 8 > (int)n);
    static uint16_t offs[700];
    int lines = 0;
    if (!binary) {
      for (size_t i = 0; i < n && lines < 700; i++)
        if (i == 0 || buf[i - 1] == '\n') offs[lines++] = (uint16_t)i;
    }
    // keep the newest 260 lines
    int drop = lines > 260 ? lines - 260 : 0;
    if (drop > 0) {
      memmove(offs, offs + drop, 260 * sizeof(uint16_t));
      lines = 260;
      uint16_t base = offs[0];
      n -= base;
      memmove(buf, buf + base, n);
      for (int i = 0; i < lines; i++) offs[i] -= base;
      buf[n] = 0;
    }
    int vp = 0;
    for (;;) {
      t.fillScreen(C_BG);
      ui.header("VIEW", true);
      t.setTextDatum(TL_DATUM);
      char b[64];
      ui.textFit(file.c_str(), b, sizeof(b), W - 24, 1);
      t.setTextColor(C_GREEN, C_BG);
      t.drawString(b, 12, 38, 1);
      if (binary) {
        t.setTextColor(C_AMBER, C_BG);
        t.drawString("BINARY FILE", 12, 64, 2);
        snprintf(b, sizeof(b), "%u bytes - not shown", (unsigned)n);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString(b, 12, 92, 1);
        ui.footer("BOOT = BACK");
        int x, y;
        if (!ui.waitTap(x, y, true)) return;
        continue;
      }
      int y = 58;
      for (int i = 0; i < 9; i++) {
        int li = vp * 9 + i;
        if (li >= lines) break;
        int start = offs[li];
        int end = (li + 1 < lines) ? offs[li + 1] : (int)n;
        char line[42];
        int len = end - start;
        if (len > 41) len = 41;
        memcpy(line, buf + start, len);
        line[len] = 0;
        t.setTextColor(C_TEXT, C_BG);
        t.drawString(line, 10, y, 1);
        y += 17;
      }
      snprintf(b, sizeof(b), "%d/%d lines", lines ? vp * 9 + 1 : 0, lines);
      ui.footer("TAP = PAGE   BOOT = BACK");
      t.setTextColor(C_MUTED, C_BG);
      t.setTextDatum(TR_DATUM);
      t.drawString(b, W - 12, 40, 1);
      t.setTextDatum(TL_DATUM);
      int x, y2;
      if (!ui.waitTap(x, y2, true)) return;
      vp = (vp + 1) * 9 >= lines ? 0 : vp + 1;
    }
  };

  for (;;) {
    int x, y;
    if (!ui.waitTap(x, y, true)) {
      unmount();
      return;
    }
    if (y >= H - FOOTER_H - 28 && y <= H - FOOTER_H - 4 && x >= 6 && x <= 138) {
      File f = SD.open("/cyd-log.txt", FILE_APPEND);
      bool wok = false;
      if (f) {
        f.printf("\n=== session %lu s ===\n", (unsigned long)(millis() / 1000));
        f.printf("firmware %s\n", CYD_LITE_VERSION);
        f.printf("heap %u KB\n", (unsigned)(ESP.getFreeHeap() / 1024));
        f.printf("credentials on file: %s\n",
                 savedCredCount() ? "present (not written to SD)" : "none");
        wok = (f.getWriteError() == 0);
        f.close();
      }
      t.fillRoundRect(6, H - FOOTER_H - 28, 132, 24, 5, wok ? C_GOOD : C_BAD);
      ui.termText(wok ? "SAVED" : "WRITE FAIL", 72, H - FOOTER_H - 24, 2,
                  C_BG, wok ? C_GOOD : C_BAD, TC_DATUM);
      delay(700);
      draw();
      continue;
    }
    if (x > W - 44 && y >= 66) {
      page = (page + 1) * perPage >= count ? 0 : page + 1;
      draw();
      continue;
    }
    int row = (y - 68) / 18;
    if (y >= 68 && row >= 0 && row < perPage) {
      int n = page * perPage + row;
      if (n < count) {
        if (strcmp(names[n], "..") == 0) {
          String parent = path;
          if (parent.length() > 1) {
            int s = parent.lastIndexOf('/');
            parent = (s <= 0) ? "/" : parent.substring(0, s);
          }
          path = parent;
          load();
          draw();
        } else if (dirs[n]) {
          String next = paths[n];
          if (next.length() && next.length() < 96) {
            path = next;
            load();
            draw();
          }
        } else {
          view(String(paths[n]));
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
  srv->setCallbacks(keyCb);
  NimBLEHIDDevice *hid = new NimBLEHIDDevice(srv);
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

  t.fillScreen(C_BG);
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
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      break;
    }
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
  NimBLEDevice::deinit(true);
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
  const int TOP = 40, ROW = 28, VIS = (H - TOP - 40) / ROW;
  int first = 0;

  for (;;) {
    t.fillScreen(C_BG);
    ui.header("THEMES", true);
    t.setTextDatum(TL_DATUM);
    for (int i = 0; i < VIS && first + i < n; i++) {
      int idx = first + i;
      int y = TOP + i * ROW;
      int bh = ROW - 4;
      uint16_t p[11];
      themeColors((uint8_t)idx, p);
      t.fillRoundRect(4, y, W - 10, bh, 5, p[1]);
      t.drawRoundRect(4, y, W - 10, bh, 5, idx == orig ? p[3] : C_GREEN_DIM);
      t.fillRoundRect(9, y + 4, 18, bh - 8, 3, p[0]);       // bg chip
      t.drawRoundRect(9, y + 4, 18, bh - 8, 3, p[8]);
      t.fillRoundRect(30, y + 4, 18, bh - 8, 3, p[3]);      // accent chip
      t.fillRoundRect(51, y + 4, 18, bh - 8, 3, p[5]);      // secondary chip
      char nm[40], fit[40];
      snprintf(nm, sizeof(nm), "%s%s", idx == orig ? "* " : "  ",
               themeName((uint8_t)idx));
      ui.textFit(nm, fit, sizeof(fit), W - 126, 2);
      t.setTextColor(p[7], p[1]);
      t.drawString(fit, 78, y + 5, 2);
      if (idx == orig) {
        t.setTextColor(p[5], p[1]);
        t.drawString("NOW", W - 46, y + 9, 1);
      }
    }
    if (first > 0)
      t.fillTriangle(W - 12, TOP + 8, W - 2, TOP + 8, W - 7, TOP, C_AMBER);
    if (first + VIS < n)
      t.fillTriangle(W - 12, H - 40, W - 2, H - 40, W - 7, H - 30, C_AMBER);
    char foot[56];
    int last = first + VIS;
    if (last > n) last = n;
    snprintf(foot, sizeof(foot), "%d-%d/%d  EDGE = PAGE  X = EXIT", first + 1,
             last, (int)n);
    ui.footer(foot);

    int x = 0, y = 0;
    if (!ui.waitTap(x, y, true)) return;  // header X or BOOT
    if (x > W - 26) {                     // gutter: page the list
      if (y < H / 2) first -= VIS; else first += VIS;
      if (first > (int)n - VIS) first = (int)n - VIS;
      if (first < 0) first = 0;
      continue;
    }
    if (y < TOP || y >= TOP + VIS * ROW) continue;
    int idx = first + (y - TOP) / ROW;
    if (idx < 0 || idx >= (int)n) continue;

    // Live preview: the tapped palette takes over the whole UI at once.
    themeApply((uint8_t)idx, false);
    t.fillScreen(C_BG);
    ui.header("PREVIEW", true);
    t.setTextDatum(TL_DATUM);
    char b[48];
    snprintf(b, sizeof(b), "%u/%u  %s", (unsigned)(idx + 1), (unsigned)n,
             themeName((uint8_t)idx));
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(b, 12, 40, 2);
    uint16_t c[11];
    themeColors((uint8_t)idx, c);
    static const char *lab[6] = {"BG", "PANEL", "TEXT", "ACCENT", "AMBER", "BAD"};
    static const uint8_t slot[6] = {0, 1, 7, 3, 5, 10};
    const int sp = (H >= 280) ? 22 : 19;
    const int sh = (H >= 280) ? 16 : 13;
    for (int i = 0; i < 6; i++) {
      int yy = 62 + i * sp;
      t.fillRect(12, yy, 42, sh, c[slot[i]]);
      t.drawRect(12, yy, 42, sh, C_MUTED);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString(lab[i], 64, yy + 2, 1);
      t.setTextColor(C_MUTED, C_BG);
      snprintf(b, sizeof(b), "#%04X", c[slot[i]]);
      t.drawString(b, W - 60, yy + 2, 1);
    }
    const int bw = 118, bh = 26, by = H - 50;
    const int lx = 16, rx = W - 16 - bw;
    auto drawBtn = [&](int bx, const char *label, bool hot) {
      ui.glassPanel(bx, by, bw, bh, 7, hot ? C_GREEN : C_PANEL);
      ui.termText(label, bx + bw / 2, by + 5, 2, hot ? C_BG : C_TEXT,
                  hot ? C_GREEN : C_PANEL, TC_DATUM);
    };
    drawBtn(lx, "KEEP", false);
    drawBtn(rx, "CANCEL", false);
    ui.footer("TAP A BUTTON   X = BACK");

    bool backToList = false;
    while (!backToList) {
      int cx = 0, cy = 0;
      if (!ui.waitTap(cx, cy, true)) {  // header X or BOOT = cancel
        themeApply(orig, false);
        backToList = true;
        break;
      }
      if (cy < by || cy >= by + bh) continue;
      if (cx >= lx && cx < lx + bw) {  // KEEP: flash the button, persist
        drawBtn(lx, "KEEP", true);
        delay(160);
        themeApply((uint8_t)idx, true);
        return;
      }
      if (cx >= rx && cx < rx + bw) {  // CANCEL: flash, restore original
        drawBtn(rx, "CANCEL", true);
        delay(160);
        themeApply(orig, false);
        backToList = true;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// PONG  - drag the right paddle, first to five
// ---------------------------------------------------------------------------
void pong(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();
  const int top = 52, bot = H - 26;
  const int pw = 6, ph = 36;

  int myY = (top + bot) / 2, aiY = (top + bot) / 2;
  int bx = W / 2, by = (top + bot) / 2;
  int vx = 3, vy = 2;
  int me = 0, ai = 0;
  bool run = false;

  auto field = [&]() {
    t.fillScreen(C_BG);
    ui.header("PONG", true);
    t.drawFastHLine(0, top - 2, W, C_GREEN_DIM);
    t.drawFastHLine(0, bot, W, C_GREEN_DIM);
    for (int y = top; y < bot; y += 10) t.drawFastVLine(W / 2, y, 5, C_PANEL2);
  };

  auto hud = [&]() {
    t.fillRect(0, HEADER_H, W, 18, C_BG);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(C_GREEN, C_BG);
    char b[24];
    snprintf(b, sizeof(b), "%d  :  %d", me, ai);
    t.drawString(b, W / 2, HEADER_H, 2);
    t.setTextColor(C_MUTED, C_BG);
    t.setTextDatum(TL_DATUM);
    t.drawString("YOU", 8, HEADER_H, 1);
    t.setTextDatum(TR_DATUM);
    t.drawString("CPU", W - 8, HEADER_H, 1);
    t.setTextDatum(TL_DATUM);
  };

  field();
  hud();
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("TAP TO SERVE   BOOT = BACK", 12, bot + 6, 1);

  uint32_t last = millis();
  int prevAiY = aiY, prevMy = myY, prevBx = bx, prevBy = by;
  int prevMe = me, prevAiScore = ai;
  for (;;) {
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }
    int x = 0, y = 0;
    if (ui.touch().readSmooth(x, y)) {
      if (ui.isBack(x, y)) return;
      myY = y;
      if (myY < top + ph / 2) myY = top + ph / 2;
      if (myY > bot - ph / 2) myY = bot - ph / 2;
      if (!run) {
        run = true;
        bx = W / 2;
        by = (top + bot) / 2;
        vx = (me + ai) & 1 ? -3 : 3;
        vy = 2;
      }
    }
    if (millis() - last < 16) { delay(2); continue; }
    last = millis();
    if (!run) continue;
    prevAiScore = ai; prevMe = me; prevAiY = aiY; prevMy = myY; prevBx = bx; prevBy = by;

    bx += vx;
    by += vy;
    if (by < top + 4) { by = top + 4; vy = -vy; }
    if (by > bot - 4) { by = bot - 4; vy = -vy; }

    // AI tracks the ball with a lazy lerp so it misses at speed
    int want = by;
    if (aiY < want - 2) aiY += 2;
    else if (aiY > want + 2) aiY -= 2;
    if (aiY < top + ph / 2) aiY = top + ph / 2;
    if (aiY > bot - ph / 2) aiY = bot - ph / 2;

    if (bx < 6 + pw && bx > 4 && by > aiY - ph / 2 && by < aiY + ph / 2) {
      vx = 3;
      vy += (by - aiY) / 12;
      if (vy > 4) vy = 4;
      if (vy < -4) vy = -4;
    }
    if (bx > W - 6 - pw && by > myY - ph / 2 && by < myY + ph / 2) {
      vx = -3;
      vy += (by - myY) / 12;
      if (vy > 4) vy = 4;
      if (vy < -4) vy = -4;
    }

    // Player is the right paddle: ball off the left edge is a player point.
    if (bx < 0) { me++; run = false; }
    if (bx > W) { ai++; run = false; }

    // Erase only the old paddles and ball, then repaint them and the centre
    // dashes behind the ball: no full-screen flash per frame.
    auto eraseObj = [&](int x0, int y0, int w0, int h0) {
      t.fillRect(x0, y0, w0, h0, C_BG);
      int cy0 = (y0 / 10) * 10;
      for (int yy = cy0; yy <= y0 + h0; yy += 10) {
        if (yy >= top && yy + 5 <= bot) t.drawFastVLine(W / 2, yy, 5, C_PANEL2);
      }
    };
    eraseObj(4 - 1, prevAiY - ph / 2 - 1, pw + 2, ph + 2);
    eraseObj(W - 4 - pw - 1, prevMy - ph / 2 - 1, pw + 2, ph + 2);
    eraseObj(prevBx - 4, prevBy - 4, 8, 8);
    t.fillRoundRect(4, aiY - ph / 2, pw, ph, 3, C_AMBER);
    t.fillRoundRect(W - 4 - pw, myY - ph / 2, pw, ph, 3, C_GREEN);
    t.fillRect(bx - 3, by - 3, 6, 6, C_TEXT);
    if (me != prevMe || ai != prevAiScore) hud();

    if (!run) {
      t.setTextDatum(TC_DATUM);
      t.setTextColor(me >= 5 ? C_GOOD : (ai >= 5 ? C_BAD : C_MUTED), C_BG);
      t.drawString(me >= 5 ? "YOU WIN - TAP" : (ai >= 5 ? "AI WINS - TAP" : "TAP TO SERVE"),
                   W / 2, (top + bot) / 2 - 10, 2);
      t.setTextDatum(TL_DATUM);
      if (me >= 5 || ai >= 5) { me = 0; ai = 0; }
    }
  }
}

// ---------------------------------------------------------------------------
// REACTION - tap the instant the block turns green
// ---------------------------------------------------------------------------
void reaction(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();
  Preferences p;
  uint16_t best = 0;
  if (p.begin("cydgame", true)) {
    best = p.getUShort("react", 0);
    p.end();
  }

  for (;;) {
    t.fillScreen(C_BG);
    ui.header("REACTION", true);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("wait for green", W / 2, 60, 2);
    if (best) {
      char b[28];
      snprintf(b, sizeof(b), "best %u ms", best);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(b, W / 2, 88, 1);
    }
    ui.footer("TAP = GO   BOOT = BACK");

    int x = 0, y = 0;
    if (!ui.waitTap(x, y, true)) return;
    if (ui.isBack(x, y)) return;

    uint32_t wait = 900 + (esp_random() % 2400);
    t.fillScreen(C_BG);
    ui.header("REACTION", true);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("WAIT...", W / 2, 90, 4);
    uint32_t start = millis();
    bool early = false;
    while (millis() - start < wait) {
      int rx, ry;
      if (ui.touch().read(rx, ry)) {
        if (ui.isBack(rx, ry)) return;
        early = true;
        break;
      }
      if (digitalRead(0) == LOW) { while (digitalRead(0) == LOW) delay(10); return; }
      delay(2);
    }

    uint32_t at = millis();
    bool slow = false;
    if (!early) {
      t.fillScreen(C_GOOD);
      t.setTextDatum(TC_DATUM);
      t.setTextColor(C_BG, C_GOOD);
      t.drawString("TAP", W / 2, 90, 4);
      at = millis();   // start timing once the prompt is actually on screen
      while (!ui.touch().pressed()) {
        if (digitalRead(0) == LOW) { while (digitalRead(0) == LOW) delay(10); return; }
        if (millis() - at > 5000) { slow = true; break; }
        delay(1);
      }
      if (!slow) { at = millis() - at; ui.waitRelease(400); }
      if (slow && ui.touch().pressed()) ui.waitRelease(200);
    }

    t.fillScreen(C_BG);
    ui.header("REACTION", true);
    t.setTextDatum(TC_DATUM);
    char b[40];
    if (early || slow) {
      t.setTextColor(C_BAD, C_BG);
      t.drawString(early ? "TOO EARLY" : "TOO SLOW", W / 2, 80, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("tap to retry", W / 2, 116, 1);
    } else {
      t.setTextColor(at < 250 ? C_GOOD : C_AMBER, C_BG);
      snprintf(b, sizeof(b), "%lu ms", (unsigned long)at);
      t.drawString(b, W / 2, 76, 4);
      if (!best || at < best) {
        best = (uint16_t)(at > 65000 ? 65000 : at);
        Preferences q;
        if (q.begin("cydgame", false)) { q.putUShort("react", best); q.end(); }
        t.setTextColor(C_GREEN, C_BG);
        t.drawString("NEW BEST", W / 2, 116, 2);
      } else {
        snprintf(b, sizeof(b), "best %u ms", best);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString(b, W / 2, 116, 1);
      }
    }
    t.setTextDatum(TL_DATUM);
    ui.footer("TAP = AGAIN   BOOT = BACK");
    if (!ui.waitTap(x, y, true)) return;
    if (ui.isBack(x, y)) return;
  }
}

// ---------------------------------------------------------------------------
// MEMORY - repeat the growing colour sequence
// ---------------------------------------------------------------------------
void memory(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int H = t.height();
  const uint16_t padCol[4] = {0x07E0, 0xFD20, 0xF800, 0x4D5F};
  const char *padName[4] = {"1", "2", "3", "4"};
  const int top = 44;
  const int px[4] = {10, W / 2 + 4, 10, W / 2 + 4};
  const int py[4] = {top, top, top + 84, top + 84};
  const int pw = W / 2 - 14;
  const int ph = 78;

  uint8_t seq[32];
  uint8_t len = 0;
  Preferences p;
  uint8_t best = 0;
  if (p.begin("cydgame", true)) {
    best = p.getUChar("mem", 0);
    p.end();
  }

  for (;;) {
    len = 3;
    for (uint8_t i = 0; i < len; i++) seq[i] = esp_random() % 4;
    bool dead = false;
    bool won = false;

    while (!dead) {
      t.fillScreen(C_BG);
      ui.header("MEMORY", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      char b[28];
      snprintf(b, sizeof(b), "round %u   best %u", len - 2, best);
      t.drawString(b, 10, 30, 1);
      for (int i = 0; i < 4; i++) {
        t.fillRoundRect(px[i], py[i], pw, ph, 8, C_PANEL);
        t.drawRoundRect(px[i], py[i], pw, ph, 8, padCol[i]);
        t.setTextDatum(TC_DATUM);
        t.setTextColor(padCol[i], C_PANEL);
        t.drawString(padName[i], px[i] + pw / 2, py[i] + 28, 2);
      }
      t.setTextDatum(TL_DATUM);
      ui.footer("WATCH   BOOT = BACK");

      delay(420);
      for (uint8_t i = 0; i < len && !dead; i++) {
        int bx, by;
        if (ui.touch().read(bx, by)) {
          if (ui.isBack(bx, by)) return;
        }
        if (digitalRead(0) == LOW) { while (digitalRead(0) == LOW) delay(10); return; }
        int k = seq[i];
        t.fillRoundRect(px[k], py[k], pw, ph, 8, padCol[k]);
        delay(len > 8 ? 190 : 300);
        t.fillRoundRect(px[k], py[k], pw, ph, 8, C_PANEL);
        t.drawRoundRect(px[k], py[k], pw, ph, 8, padCol[k]);
        t.setTextDatum(TC_DATUM);
        t.setTextColor(padCol[k], C_PANEL);
        t.drawString(padName[k], px[k] + pw / 2, py[k] + 28, 2);
        t.setTextDatum(TL_DATUM);
        if (digitalRead(0) == LOW) { while (digitalRead(0) == LOW) delay(10); return; }
        delay(110);
      }

      for (uint8_t step = 0; step < len && !dead; step++) {
        int x = 0, y = 0;
        if (!ui.waitTap(x, y, true)) return;
        if (x < 48 && y < HEADER_H) return;
        int hit = -1;
        for (int i = 0; i < 4; i++) {
          if (x >= px[i] && x < px[i] + pw && y >= py[i] && y < py[i] + ph) hit = i;
        }
        if (hit < 0) { step--; continue; }
        if (hit != seq[step]) { dead = true; break; }
        t.fillRoundRect(px[hit], py[hit], pw, ph, 8, padCol[hit]);
        delay(90);
        t.fillRoundRect(px[hit], py[hit], pw, ph, 8, C_PANEL);
        t.drawRoundRect(px[hit], py[hit], pw, ph, 8, padCol[hit]);
        t.setTextDatum(TC_DATUM);
        t.setTextColor(padCol[hit], C_PANEL);
        t.drawString(padName[hit], px[hit] + pw / 2, py[hit] + 28, 2);
        t.setTextDatum(TL_DATUM);
      }

      if (!dead) {
        if (len - 2 > best) {
          best = len - 2;
          Preferences q;
          if (q.begin("cydgame", false)) { q.putUChar("mem", best); q.end(); }
        }
        if (len < 32) seq[len++] = esp_random() % 4;
        else { dead = true; won = true; }
      }
    }

    t.fillScreen(C_BG);
    ui.header("MEMORY", true);
    t.setTextDatum(TC_DATUM);
    t.setTextColor(won ? C_GOOD : C_BAD, C_BG);
    t.drawString(won ? "PERFECT" : "WRONG PAD", W / 2, 76, 2);
    t.setTextColor(C_TEXT, C_BG);
    char b[32];
    snprintf(b, sizeof(b), "reached round %u", len - 2);
    t.drawString(b, W / 2, 112, 2);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("tap = retry", W / 2, 138, 1);
    t.setTextDatum(TL_DATUM);
    int x, y;
    if (!ui.waitTap(x, y, true)) return;
  }
}

}  // namespace modules
