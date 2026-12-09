#include "modules.h"

#include <Arduino.h>
#include <WiFi.h>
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

    if (n == 0) {
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("Nothing in range. Tap to rescan.", 12, 70, 2);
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
    NimBLEDevice::init("Cydra");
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

  t.fillScreen(C_BG);
  ui.header("SYSTEM INFO");

  int y = 44;
  const int step = 20;
  infoLine(t, y, "Chip", chip); y += step;
  infoLine(t, y, "Cores", cores); y += step;
  infoLine(t, y, "Flash", flash); y += step;
  infoLine(t, y, "Free heap", heap); y += step;
  infoLine(t, y, "Uptime", up); y += step;
  infoLine(t, y, "Die temp", temp); y += step;
  infoLine(t, y, "Panel", PANEL_NAME); y += step;
  infoLine(t, y, "Touch", ui.touchCalibrated() ? "calibrated" : "fallback"); y += step;

  String mac = WiFi.macAddress();
  infoLine(t, y, "MAC", mac.c_str());

  ui.footer("BOOT = BACK");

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
    int x, y;
    if (ui.touch().read(x, y)) {
      // BACK button (top-left)
      if (x >= 12 && x < 116 && y >= 60 && y < 112) {
        while (ui.touch().pressed()) delay(10);
        break;
      }
      // QUIT button (top-right)
      if (x >= W - 124 && x < W - 12 && y >= 60 && y < 112) {
        while (ui.touch().pressed()) delay(10);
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
  t.drawString("v" CYDRA_VERSION "  //  field build", 12, 80, 1);

  t.setTextColor(C_TEXT, C_BG);
  t.drawString("Deauth + beacon tests", 12, 96, 1);
  t.drawString("Portal + credential tests", 12, 110, 1);
  t.drawString("WPS survey + capture", 12, 124, 1);
  t.drawString("Auth/probe load tests", 12, 138, 1);
  t.drawString("Channel map + deauth IDS", 12, 152, 1);
  t.drawString("Phone panel + SD logs", 12, 166, 1);

  t.setTextColor(C_MUTED, C_BG);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Authorized testing only.", 12, 186, 1);
  t.drawString("Use on networks you own.", 12, 200, 1);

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
  uint32_t speed = 150;

  auto put = [&](int cx, int cy, uint16_t col) {
    t.fillRect(cx * cell, y0 + cy * cell, cell, cell, col);
  };

  auto reset = [&]() {
    len = 4;
    dx = 1;
    dy = 0;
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
  bool wasDown = false;
  int px = 0, py = 0, lx = 0, ly = 0;

  for (;;) {
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      return;
    }

    int tx = 0, ty = 0;
    bool down = ui.touch().read(tx, ty);
    if (down) {
      lx = tx;
      ly = ty;
      if (!wasDown) {
        px = tx;
        py = ty;
      }
    }
    if (!down && wasDown) {
      int ddx = lx - px, ddy = ly - py;
      if (abs(ddx) > 26 || abs(ddy) > 26) {
        if (abs(ddx) > abs(ddy)) {
          if (dx == 0) { dx = ddx > 0 ? 1 : -1; dy = 0; }
        } else {
          if (dy == 0) { dy = ddy > 0 ? 1 : -1; dx = 0; }
        }
      } else if (py < HEADER_H || ly < HEADER_H) {
        return;
      }
    }
    wasDown = down;

    if (millis() - last < speed) {
      delay(6);
      continue;
    }
    last = millis();

    int nx = sx[0] + dx, ny = sy[0] + dy;
    bool hit = nx < 0 || ny < 0 || nx >= cols || ny >= rows;
    for (int i = 1; i < len && !hit; i++)
      if (sx[i] == nx && sy[i] == ny) hit = true;
    if (hit) break;

    bool ate = (nx == fx && ny == fy);
    if (!ate) put(sx[len - 1], sy[len - 1], C_BG);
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
        sx[len] = sx[len - 1];
        sy[len] = sy[len - 1];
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
  t.drawString("GAME OVER", W / 2, y0 + rows * cell / 2 - 20, 3);
  char b[32];
  snprintf(b, sizeof(b), "score %d", score);
  t.setTextColor(C_AMBER, C_BG);
  t.drawString(b, W / 2, y0 + rows * cell / 2 + 8, 2);
  t.setTextDatum(TL_DATUM);
  delay(180);
  int x, y;
  ui.waitTap(x, y, true);
}

// ---------------------------------------------------------------------------
// ORBIT - a rotating wireframe globe. Pure maths, no assets.
// ---------------------------------------------------------------------------
void orbit(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width(), H = t.height();
  int r = (W < H ? W : H) / 3;
  int cx = W / 2, cy = HEADER_H + (H - HEADER_H - FOOTER_H) / 2;

  t.fillScreen(C_BG);
  ui.header("ORBIT", true);
  ui.footer("TAP = BACK");

  for (int i = 0; i < 110; i++)
    t.drawPixel(random(W), random(HEADER_H + 2, H - FOOTER_H),
                t.color565(0, random(25, 90), 0));

  float ang = 0.0f;
  for (;;) {
    t.fillRect(cx - r - 26, cy - r - 26, (r + 26) * 2, (r + 26) * 2, C_BG);
    for (int i = 0; i < 26; i++) {
      int x = cx - r - 24 + (int)((i * 37 + (int)(ang * 9)) % (r * 2 + 48));
      int y = cy - r - 24 + (int)((i * 53) % (r * 2 + 48));
      t.drawPixel(x, y, t.color565(0, 40 + (i % 4) * 14, 0));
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
      if (y[i] - cw >= top) {
        t.setTextColor(C_BG, C_BG);
        t.drawChar(glyph[random(0, strlen(glyph))], x, y[i] - cw, 2);
      }
      t.setTextColor(t.color565(0, 80, 0), C_BG);
      t.drawChar(glyph[random(0, strlen(glyph))], x, y[i] - cw / 2, 2);
      t.setTextColor(C_GREEN, C_BG);
      t.drawChar(glyph[random(0, strlen(glyph))], x, y[i], 2);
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

  t.fillScreen(C_BG);
  ui.header("SD CARD", true);
  ui.footer("TAP = NEXT   BOTTOM LEFT = SAVE LOG   BOOT = BACK");
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("mounting...", 12, 44, 2);

  SPI.begin(18, 19, 23, 5);
  bool ok = SD.begin(5, SPI, 4000);
  if (!ok) {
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
    return;
  }

  uint64_t total = SD.totalBytes();
  uint64_t used = SD.usedBytes();
  char cap[64];
  snprintf(cap, sizeof(cap), "%.1f / %.1f MB used", used / 1048576.0,
           total / 1048576.0);

  static char names[64][28];
  static uint32_t sizes[64];
  static bool dirs[64];
  int count = 0;
  File root = SD.open("/");
  for (;;) {
    File f = root.openNextFile();
    if (!f) break;
    if (count < 64) {
      snprintf(names[count], sizeof(names[0]), "%s", f.name());
      sizes[count] = f.size();
      dirs[count] = f.isDirectory();
      count++;
    }
    f.close();
  }
  root.close();

  int page = 0;
  const int perPage = 7;

  auto draw = [&]() {
    t.fillScreen(C_BG);
    ui.header("SD CARD", true);
    t.setTextDatum(TL_DATUM);
    char b[48];
    snprintf(b, sizeof(b), "%s  %d files", cap, count);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString(b, 12, 40, 1);

    int y = 56;
    for (int i = 0; i < perPage; i++) {
      int n = page * perPage + i;
      if (n >= count) break;
      t.fillRect(6, y - 2, W - 12, 18, C_PANEL);
      t.setTextColor(dirs[n] ? C_AMBER : C_TEXT, C_PANEL);
      char line[44];
      if (dirs[n])
        snprintf(line, sizeof(line), "/%s", names[n]);
      else
        snprintf(line, sizeof(line), "%s", names[n]);
      char fit[44];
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
    ui.footer("TAP = NEXT   BOTTOM LEFT = SAVE LOG   BOOT = BACK");
  };

  draw();

  for (;;) {
    if (digitalRead(0) == LOW) {
      while (digitalRead(0) == LOW) delay(10);
      SD.end();
      SPI.end();
      return;
    }
    int x, y;
    if (!ui.waitTap(x, y, true)) {
      SD.end();
      SPI.end();
      return;
    }
    if (y >= H - FOOTER_H - 28 && y <= H - FOOTER_H - 4 && x >= 6 && x <= 138) {
      File f = SD.open("/cyd-log.txt", FILE_WRITE);
      if (f) {
        f.printf("NULLSEC CYD-LITE log\n");
        f.printf("firmware %s\n\n", CYDRA_VERSION);
        f.printf("-- credentials --\n");
        Preferences p;
        if (p.begin("cydcreds", true)) {
          f.print(p.getString("log", "(none)\n"));
          p.end();
        }
        f.printf("\n-- saved --\n");
        f.close();
        t.fillRoundRect(6, H - FOOTER_H - 28, 132, 24, 5, C_GOOD);
        ui.termText("SAVED", 72, H - FOOTER_H - 24, 2, C_BG, C_GOOD, TC_DATUM);
        delay(700);
        draw();
      }
      continue;
    }
    page = (page + 1) * perPage >= count ? 0 : page + 1;
    draw();
  }
}

// Palette picker. Bruce's UI colour set, one line per look. Choosing a name
// applies it and paints a preview built from the same components the rest of
// the firmware uses, so the buttons, rows and status colours are all visible
// before you commit to it.
void themePick(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const uint8_t n = themeCount();
  char names[24][28];

  for (uint8_t i = 0; i < n && i < 24; i++) {
    // Mark the look that is actually in use instead of making the user guess.
    snprintf(names[i], sizeof(names[i]), "%c%s", i == themeCurrent() ? '*' : ' ',
             themeName(i));
  }
  const char *ptrs[24];
  for (uint8_t i = 0; i < n && i < 24; i++) ptrs[i] = names[i];

  for (;;) {
    int sel = ui.menu("THEME", ptrs, n, true);
    if (sel < 0) return;
    themeApply((uint8_t)sel, true);

    uint16_t c[11];
    themeColors((uint8_t)sel, c);

    t.fillScreen(C_BG);
    ui.header("PREVIEW", true);
    t.setTextDatum(TL_DATUM);
    char b[44];
    snprintf(b, sizeof(b), "%u/%u  %s", (unsigned)(sel + 1), (unsigned)n,
             themeName(sel));
    t.setTextColor(C_GREEN, C_BG);
    t.drawString(b, 12, 40, 2);

    static const char *lab[6] = {"BG", "PANEL", "TEXT", "ACCENT", "AMBER", "BAD"};
    static const uint8_t slot[6] = {0, 1, 7, 3, 5, 10};
    for (int i = 0; i < 6; i++) {
      int y = 66 + i * 24;
      t.fillRect(12, y, 42, 18, c[slot[i]]);
      t.drawRect(12, y, 42, 18, C_MUTED);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString(lab[i], 64, y + 5, 1);
      t.setTextColor(C_MUTED, C_BG);
      snprintf(b, sizeof(b), "#%04X", c[slot[i]]);
      t.drawString(b, W - 60, y + 5, 1);
    }

    ui.footer("TAP = NEXT    BOOT = BACK");
    int x, y;
    if (!ui.waitTap(x, y, true)) return;
  }
}

}  // namespace modules
