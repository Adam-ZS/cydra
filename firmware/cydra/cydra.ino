// Cydra - a hand-rolled field tool for the ESP32 Cheap Yellow Display.
//
// PlatformIO:  pio run -e cyd28 -t upload   (ILI9341_2_DRIVER, 240x320 panel
//              rotated to 320x240 landscape, TFT_BL on GPIO 21)
//              pio run -e cyd35 -t upload   (ST7796_DRIVER, 320x480 panel
//              rotated to 480x320 landscape, TFT_BL on GPIO 27)
// Arduino IDE: install TFT_eSPI + NimBLE-Arduino and mirror those TFT_* /
//              TFT_BL / driver defines from platformio.ini into User_Setup.h.

#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include "config.h"
#include "ui.h"
#include "modules.h"
#include "wifi_tests.h"
#include "webui.h"
#include "theme.h"

UI ui;

static void wifiMenu() {
  static const char *items[] = {
      "CALIBRATE",
      "TOUCH READ",
      "OPEN WIFI",
      "WI-FI SCAN",
      "DEAUTH FLOOD",
      "BEACON SPAM",
      "EVIL PORTAL",
      "PASS TEST",
      "WPS SCAN",
      "WPS CAPTURE",
      "AUTH FLOOD",
      "PROBE FLOOD",
      "PROBE SNIFF",
      "CHANNEL MAP",
      "DEAUTH IDS",
      "SAVED CREDS",
  };

  static const char *intros[] = {
      "Touchscreen calibration.\nTap each cross exactly at its centre, then complete the fast tap battery.\nThe result is stored in NVS and survives a reflash.",
      "Live raw and mapped touch values.\nUse it to validate the panel and find dead zones or edge drift.\nBACK and QUIT return to this menu, BOOT always exits.",
      "Join an open 2.4 GHz access point for connectivity checks.\nLists open networks only, connects, then shows IP and signal strength.",
      "Passive 2.4 GHz survey.\nLists SSID, channel, RSSI and encryption; hidden networks show as <hidden>.\nTap = rescan, edge arrow = scroll, BOOT exits.",
      "Deauthentication submenu.\nDEAUTH FLOOD hops channels 1 to 13, sniffs clients and sends broadcast plus client kicks continuously.\nTARGET DEAUTH picks one AP, sniffs its clients and sends unicast kicks on that channel, with broadcast fallback until a client is seen.",
      "Beacon spam.\nGenerates beacon frames with spoofed BSSIDs and rotating bait SSIDs, hopping channels 1 to 13.\nUse it to assess scanner and client behavior under load.",
      "Evil portal assessment.\nClones the target SSID: WPA2 exact SSID and BSSID with a saved key, an exact open clone for open targets, or an open <SSID> Guest fallback, with portal-safe deauthentication and a captive page.\nCAPTIVE CLONE = unicast-first kicks, DEAUTH CLONE = faster kick cadence, NEW SSID + PAGE = fresh SSID with provider login pages.",
      "Common-key validation.\nTries 12345678, 123456789, 1234567890, password and 11111111 against every visible AP, one attempt per key.\nOpen APs are tested without a key. Failed BSSIDs are cached and skipped on the next sweep.",
      "Passive WPS survey.\nSniffs beacons for the WPS vendor information element while hopping channels 1 to 13.\nLists SSID, channel and RSSI; tap = rescan, edge arrows scroll.",
      "WPS handshake collection.\nPick a discovered WPS AP, then capture its EAPOL exchange (M1-M8 rail, frame count and registrar public key) shown on screen only; no serial dump in default builds.",
      "Authentication load test.\nPick a target AP, then sends authentication frames with rotating random MACs to measure association-table behavior.",
      "Probe request load test.\nSends probe requests with randomized MACs and randomized SSIDs while hopping channels 1 to 13.",
      "Probe request survey.\nCollects MAC, SSID and RSSI from nearby clients while hopping channels every 150 ms.",
      "Channel utilization map.\nLive frame density for channels 1 to 13.\nUse it to pick a quiet channel before an engagement.",
      "Deauthentication monitor.\nCounts deauth and disassociation frames around you and keeps recent events with channel and subtype.",
      "Assessment credential store.\nShows logins saved by the portal or PASS TEST, newest first; gutter pages, tap = clear prompt (KEEP / CLEAR ALL).\nStored in NVS under cydsavedLogins.",
  };
  static_assert(sizeof(items) / sizeof(items[0]) == sizeof(intros) / sizeof(intros[0]),
                "wifi menu/intro count mismatch");
  // CALIBRATE and TOUCH READ live at the top of this menu on purpose: if the
  // touch map drifts, the top-left tile and the first row are usually still
  // reachable, so the panel can always be recalibrated without a computer.
  for (;;) {
    int sel = ui.menu("WI-FI / TOUCH", items, 16, true);
    if (sel < 0) return;
    if (!ui.intro(items[sel], intros[sel])) continue;
    switch (sel) {
      case 0: ui.calibrateTouch(); break;
      case 1: modules::touchTest(ui); break;
      case 2: wifi_tests::openConnect(ui); break;
      case 3: modules::wifiScan(ui); break;
      case 4: wifi_tests::deauth(ui); break;
      case 5: wifi_tests::beaconTest(ui); break;
      case 6: wifi_tests::portalTest(ui); break;
      case 7: wifi_tests::credTest(ui); break;
      case 8: wifi_tests::wpsScan(ui); break;
      case 9: wifi_tests::wpsPixie(ui); break;
      case 10: wifi_tests::authLoad(ui); break;
      case 11: wifi_tests::probeLoad(ui); break;
      case 12: wifi_tests::probeSniff(ui); break;
      case 13: wifi_tests::channelMap(ui); break;
      case 14: wifi_tests::deauthIds(ui); break;
      case 15: wifi_tests::savedLogins(ui); break;
      default: break;
    }
  }
}

static void bleMenu() {
  static const char *items[] = {
      "BLE SCAN",
      "BLE SPAM",
  };
  for (;;) {
    int sel = ui.menu("BLUETOOTH", items, 2, true);
    if (sel < 0) return;
    if (sel == 0) modules::bleScan(ui);
    else if (sel == 1) modules::bleSpam(ui);
  }
}

static void gamesMenu();

static void toolsMenu() {
  static const char *items[] = {
      "GAMES",
      "SD CARD",
      "BLE SCAN",
      "BLE KEYS",
      "SMILEY TEST",
      "CALIBRATE",
      "COLOR TEST",
      "TOUCH READ",
  };
  for (;;) {
    int sel = ui.menu("TOOLS", items, 8, true);
    if (sel < 0) return;
    switch (sel) {
      case 0: gamesMenu(); break;
      case 1: modules::sdFiles(ui); break;
      case 2: modules::bleScan(ui); break;
      case 3: modules::bleKeyboard(ui); break;
      case 4: modules::smiley(ui); break;
      case 5: ui.calibrateTouch(); break;
      case 6: modules::colorTest(ui); break;
      case 7: modules::touchTest(ui); break;
      default: break;
    }
  }
}

static void gamesMenu() {
  static const char *items[] = {
      "SNAKE",
      "ORBIT",
      "MATRIX",
      "PONG",
      "REACTION",
      "MEMORY",
  };
  for (;;) {
    int sel = ui.menu("GAMES", items, 6, true);
    if (sel < 0) return;
    switch (sel) {
      case 0: modules::snake(ui); break;
      case 1: modules::orbit(ui); break;
      case 2: modules::matrix(ui); break;
      case 3: modules::pong(ui); break;
      case 4: modules::reaction(ui); break;
      case 5: modules::memory(ui); break;
      default: break;
    }
  }
}

static void systemMenu() {
  static const char *items[] = {
      "SYSTEM INFO",
      "ABOUT",
      "THEME",
      "BRIGHTNESS",
      "WEB CTRL",
      "WEB PASS",
      "DEEP SLEEP",
      "REBOOT",
  };
  static const char *sysIntro[] = {
      "Serial and radio summary for this board.\nChip, flash size, heap and MAC.",
      "Version, build and feature summary.",
      "Repaint the whole UI.\nTwenty palettes, live preview, saved to NVS.\nHeaders, buttons, rails and text all follow the pick.",
      "Panel backlight from dim to full.",
      "Turns the CYD into a control hotspot with a phone dashboard.\nJoin CYDRA-CONTROL, then scan, deauth and beacon from the browser.",
      "Changes the dashboard hotspot password.\n8 to 10 printable characters, no spaces.",
      "Powers down after a short countdown.\nTouch or BOOT wakes it, and BOOT cancels before sleep.",
      "Restarts the firmware.",
  };
  static_assert(sizeof(items) / sizeof(items[0]) == sizeof(sysIntro) / sizeof(sysIntro[0]),
                "system menu/intro count mismatch");
  for (;;) {
    int sel = ui.menu("SYSTEM", items, 8, true);
    if (sel < 0) return;
    if (!ui.intro(items[sel], sysIntro[sel])) continue;
    switch (sel) {
      case 0: modules::systemInfo(ui); break;
      case 1: modules::about(ui); break;
      case 2: modules::themePick(ui); break;
      case 3: {
        uint8_t level = ui.brightness();
        TFT_eSPI &t = ui.tft();
        int W = t.width();
        int tw = W - 40;
        bool done = false;

        auto drawBright = [&]() {
          ui.paintBackground();
          ui.header("BRIGHTNESS", true);
          t.setTextDatum(TL_DATUM);
          t.setTextColor(C_GREEN, C_BG);
          char buf[32];
          snprintf(buf, sizeof(buf), "level %d / 255", level);
          t.drawString(buf, 12, 52, 2);

          t.drawRoundRect(20, 106, tw, 14, 7, C_MUTED);
          int fill = (level * (tw - 4)) / 255;
          if (fill > 0) t.fillRoundRect(22, 108, fill, 10, 5, C_AMBER);
          t.fillCircle(20 + (level * tw) / 255, 113, 9, C_GREEN);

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
            if (x >= 12 && x <= 82) {
              level = (level >= 16) ? level - 16 : 0;
            } else if (x >= W - 82 && x <= W - 12) {
              level = (level <= 239) ? level + 16 : 255;
            }
          } else if (y >= 92 && y < 136) {
            int nv = (x - 20) * 255 / tw;
            if (nv < 0) nv = 0;
            if (nv > 255) nv = 255;
            level = (uint8_t)nv;
          }
          if (level < 24) level = 24;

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
      case 4:
        webui::control(ui);
        break;
      case 5: {
        char np[13] = "";
        if (ui.textInput("AP PASSWORD", np, sizeof(np))) {
          size_t n = strlen(np);
          bool ok = (n >= 8 && n <= 10);
          for (size_t i = 0; i < n; i++)
            if (np[i] < 0x21 || np[i] > 0x7e) ok = false;
          if (ok) {
            Preferences pw;
            if (pw.begin("cydweb", false)) {
              pw.putString("pass", np);
              pw.end();
            }
          }
          ui.paintBackground();
          ui.header("WEB PASS", true);
          ui.tft().setTextDatum(TL_DATUM);
          if (ok) {
            ui.tft().setTextColor(C_GOOD, C_BG);
            ui.tft().drawString("password saved", 12, 60, 2);
            ui.tft().setTextColor(C_TEXT, C_BG);
            char mask[14];
            memset(mask, '*', n < 12 ? n : 11);
            mask[n < 12 ? n : 11] = 0;
            ui.tft().drawString(mask, 12, 88, 3);
          } else {
            ui.tft().setTextColor(C_BAD, C_BG);
            ui.tft().drawString("rejected", 12, 60, 2);
            ui.tft().setTextColor(C_TEXT, C_BG);
            ui.tft().drawString("need 8-10 chars", 12, 88, 2);
            ui.tft().drawString("no spaces", 12, 112, 2);
          }
          ui.footer("TAP = BACK");
          int px, py;
          ui.waitTap(px, py, true);
        }
        break;
      }
      case 6:
        ui.paintBackground();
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
            if (digitalRead(0) == LOW) {
              while (digitalRead(0) == LOW) delay(10);
              break;
            }
            ui.backlightOff();
            delay(300);
            esp_sleep_enable_ext0_wakeup(GPIO_NUM_36, 0);
            // BOOT is also RTC-capable; allow either pad to wake the board.
            esp_sleep_enable_ext1_wakeup(1ULL << 0, ESP_EXT1_WAKEUP_ALL_LOW);
            esp_deep_sleep_start();
          }
        }
        break;
      case 7:
        ui.paintBackground();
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
  themeInit();                    // after Serial so the theme log is visible
  uiPolishPalette();              // refine surfaces/contrast for the active theme

  pinMode(0, INPUT_PULLUP);       // BOOT button = back / skip

  // 160 MHz keeps the UI smooth, Wi-Fi happy, and draws less current than the
  // default 240 MHz. The radio work still has plenty of headroom.
  setCpuFrequencyMhz(160);

  ui.begin();

  // Instant proof of life, before any touch input is needed.
  ui.splash();

  // First boot, or BOOT held while powering up: run the touch wizard.
  bool forceCal = (digitalRead(0) == LOW);
  if (forceCal) {
    // BOOT is still held here. If we enter the wizard now its first
    // waitRawPress() sees the same LOW and bails out, so wait for release.
    while (digitalRead(0) == LOW) delay(20);
    delay(200);
  }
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
      "16 tools: recon+test",
      "advert scan",
      "games + SD + test",
      "themes + web + info",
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
