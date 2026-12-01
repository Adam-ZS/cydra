// Cydra - a small field lens for the ESP32 Cheap Yellow Display.
//
// A hand-rolled UI for the 2.8" and 3.5" CYD boards: passive Wi-Fi and BLE
// surveys, touch and display diagnostics, a few tiny games, and a file
// browser. Nothing here injects frames, captures handshakes, or writes to
// other devices.
//
// PlatformIO:  pio run -e cyd28 -t upload
// Arduino IDE: install TFT_eSPI + NimBLE-Arduino, then copy User_Setup_CYD28.h
//              (or User_Setup_CYD35.h) over the library's User_Setup.h.

#include <Arduino.h>
#include <esp_sleep.h>
#include <Preferences.h>
#include "config.h"
#include "ui.h"
#include "modules.h"

UI ui;

static void wifiMenu() {
  static const char *items[] = {
      "CALIBRATE",
      "TOUCH READ",
      "WI-FI SCAN",
  };
  static const char *intros[] = {
      "Touchscreen calibration.\nTap each cross exactly at its centre, then let the fast tap battery finish.\nThe result is stored in NVS and survives a reflash.",
      "Live raw and mapped touch values.\nUse it to spot dead zones or a sticky edge.\nBACK and QUIT return to this menu, BOOT always exits.",
      "Passive 2.4 GHz survey.\nLists SSID, channel and signal strength.\nThe radio only listens; no frames are sent.",
  };

  for (;;) {
    int sel = ui.menu("WI-FI / TOUCH", items, 3, true);
    if (sel < 0) return;
    if (!ui.intro(items[sel], intros[sel])) continue;
    switch (sel) {
      case 0: ui.calibrateTouch(); break;
      case 1: modules::touchTest(ui); break;
      case 2: modules::wifiScan(ui); break;
      default: break;
    }
  }
}

static void bleMenu() {
  static const char *items[] = {
      "BLE SCAN",
  };
  for (;;) {
    int sel = ui.menu("BLUETOOTH", items, 1, true);
    if (sel < 0) return;
    if (sel == 0) modules::bleScan(ui);
  }
}

static void toolsMenu() {
  static const char *items[] = {
      "SNAKE",
      "ORBIT",
      "MATRIX",
      "SD CARD",
      "SMILEY TEST",
      "TOUCH READ",
      "COLOR TEST",
      "CALIBRATE",
  };
  for (;;) {
    int sel = ui.menu("TOOLS", items, 8, true);
    if (sel < 0) return;
    switch (sel) {
      case 0: modules::snake(ui); break;
      case 1: modules::orbit(ui); break;
      case 2: modules::matrix(ui); break;
      case 3: modules::sdFiles(ui); break;
      case 4: modules::smiley(ui); break;
      case 5: modules::touchTest(ui); break;
      case 6: modules::colorTest(ui); break;
      case 7: ui.calibrateTouch(); break;
      default: break;
    }
  }
}

static void systemMenu() {
  static const char *items[] = {
      "SYSTEM INFO",
      "ABOUT",
      "BRIGHTNESS",
      "DEEP SLEEP",
      "REBOOT",
  };
  static const char *sysIntro[] = {
      "Serial and radio summary for this board.\nChip, flash size, heap and MAC.",
      "Version, build and credits.",
      "Panel backlight from dim to full.",
      "Stops the radios and powers down. BOOT wakes it.",
      "Restarts the firmware.",
  };
  for (;;) {
    int sel = ui.menu("SYSTEM", items, 5, true);
    if (sel < 0) return;
    if (!ui.intro(items[sel], sysIntro[sel])) continue;
    switch (sel) {
      case 0: modules::systemInfo(ui); break;
      case 1: modules::about(ui); break;
      case 2: {
        uint8_t level = ui.brightness();
        TFT_eSPI &t = ui.tft();
        int W = t.width();
        bool done = false;

        auto drawBright = [&]() {
          t.fillScreen(C_BG);
          ui.header("BRIGHTNESS", true);
          t.setTextDatum(TL_DATUM);
          t.setTextColor(C_GREEN, C_BG);
          char buf[32];
          snprintf(buf, sizeof(buf), "level %d / 255", level);
          t.drawString(buf, 12, 52, 2);

          t.drawRoundRect(20, 106, 280, 14, 7, C_MUTED);
          int fill = (level * 276) / 255;
          if (fill > 0) t.fillRoundRect(22, 108, fill, 10, 5, C_AMBER);
          t.fillCircle(20 + (level * 280) / 255, 113, 9, C_GREEN);

          t.fillRoundRect(12, 150, 70, 44, 8, C_PANEL);
          t.drawRoundRect(12, 150, 70, 44, 8, C_GREEN_DIM);
          t.fillTriangle(56, 160, 56, 184, 34, 172, C_GREEN);

          t.fillRoundRect(W - 82, 150, 70, 44, 8, C_PANEL);
          t.drawRoundRect(W - 82, 150, 70, 44, 8, C_GREEN_DIM);
          t.fillTriangle(W - 56, 160, W - 56, 184, W - 34, 172, C_GREEN);

          t.setTextColor(C_MUTED, C_BG);
          t.drawString("DIM", 14, 136, 1);
          t.setTextDatum(TR_DATUM);
          t.drawString("MAX", W - 14, 136, 1);
          t.setTextDatum(TL_DATUM);
          ui.footer("TAP TRACK OR ARROWS    X = BACK");
        };

        while (!done) {
          drawBright();
          int x, y;
          if (!ui.waitTap(x, y, true)) break;
          if (x < 48 && y < HEADER_H) break;

          uint8_t before = level;
          if (y >= 150 && y < 194) {
            if (x < W / 2) {
              level = (level >= 16) ? level - 16 : 0;
            } else {
              level = (level <= 239) ? level + 16 : 255;
            }
          } else if (y >= 92 && y < 136) {
            int nv = (x - 20) * 255 / 280;
            if (nv < 0) nv = 0;
            if (nv > 255) nv = 255;
            level = (uint8_t)nv;
          }

          if (level != before) {
            ui.setBrightness(level);
            Preferences p;
            p.begin("cydset", false);
            p.putUChar("bright", level);
            p.end();
          }
        }
        break;
      }
      case 3:
        ui.tft().fillScreen(C_BG);
        ui.header("DEEP SLEEP", false);
        ui.tft().setTextDatum(TL_DATUM);
        ui.tft().setTextColor(C_AMBER, C_BG);
        ui.tft().drawString("touch screen to wake", 12, 80, 2);
        ui.tft().setTextColor(C_MUTED, C_BG);
        ui.tft().drawString("BOOT = CANCEL", 12, 110, 1);
        for (int i = 0; i < 6; i++) {
          if (digitalRead(0) == LOW) {
            while (digitalRead(0) == LOW) delay(10);
            break;
          }
          delay(100);
          if (i == 5) {
            ui.backlightOff();
            delay(300);
            esp_sleep_enable_ext0_wakeup(GPIO_NUM_36, 0);
            esp_deep_sleep_start();
          }
        }
        break;
      case 4:
        ui.tft().fillScreen(C_BG);
        ui.header("SYSTEM", false);
        ui.tft().setTextDatum(TL_DATUM);
        ui.tft().setTextColor(C_AMBER, C_BG);
        ui.tft().drawString("REBOOTING...", 12, 80, 4);
        delay(600);
        ESP.restart();
        break;
      default: break;
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println();
  Serial.println("=================================");
  Serial.println(" Cydra " CYDRA_VERSION);
  Serial.printf(" reset reason: %d\n", (int)esp_reset_reason());
  Serial.println("=================================");

  pinMode(0, INPUT_PULLUP);       // BOOT button = back / skip

  // 160 MHz keeps the UI smooth and the board cool. The surveys are receive
  // only, so there is no transmit path that needs the extra headroom.
  setCpuFrequencyMhz(160);

  ui.begin();
  ui.splash();

  // First boot, or BOOT held while powering up: run the touch wizard.
  bool forceCal = (digitalRead(0) == LOW);
  if (forceCal || !ui.touchCalibrated()) {
    ui.calibrateTouch();
  }
}

void loop() {
  static const char *labels[] = {
      "WI-FI",
      "BLE",
      "TOOLS",
      "SYSTEM",
  };
  static const char *subs[] = {
      "passive survey",
      "passive scan",
      "display + touch",
      "info + tools",
  };

  int sel = ui.home("", labels, subs, 4);
  switch (sel) {
    case 0: wifiMenu(); break;
    case 1: bleMenu(); break;
    case 2: toolsMenu(); break;
    case 3: systemMenu(); break;
    default: break;
  }
}
