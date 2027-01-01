// Cydra - a hand-rolled field tool for the ESP32 Cheap Yellow Display.
//
// PlatformIO:  pio run -e cyd28 -t upload   (ILI9341_2_DRIVER, 240x320 panel
//              rotated to 320x240 landscape, TFT_BL on GPIO 21)
//              pio run -e cyd35 -t upload   (ST7796_DRIVER, 320x480 panel
//              rotated to 480x320 landscape, TFT_BL on GPIO 27)
// Arduino IDE: install TFT_eSPI + NimBLE-Arduino and mirror those TFT_* /
//              TFT_BL / driver defines from platformio.ini into User_Setup.h.

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <WiFi.h>
#include <lwip/apps/sntp.h>
#include <stdlib.h>
#include <time.h>
#include <esp_sleep.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "config.h"
#include "board_io.h"
#include "ui.h"
#include "modules.h"
#include "wifi_tests.h"
#include "webui.h"
#include "theme.h"
#include "fieldapps.h"

UI ui;

// --- Wall clock: no RTC on the CYD, SNTP syncs whenever STA has internet ---
// POSIX TZ for local wall time (build host: Asia/Dubai, UTC+4, no DST).
// Change to your zone, e.g. "UTC0" or "CET-1CEST,M3.5.0,M10.5.0/3".
static const char *const kClockTz = "<+04>-4";

// Arm SNTP without touching TZ (set once in setup). Tools join STA only
// briefly, so re-arm once on each WiFi connect edge; the SNTP client survives
// WiFi.mode(WIFI_OFF) between tools.
static void clockSyncArm() {
  if (sntp_enabled()) sntp_stop();
  sntp_setoperatingmode(SNTP_OPMODE_POLL);
  sntp_setservername(0, "pool.ntp.org");
  sntp_setservername(1, "time.google.com");
  sntp_init();
}

static void onStaGotIp(WiFiEvent_t event) {
  (void)event;
  clockSyncArm();
}

// --- Idle dimmer, boot helpers, serial keys --------------------------------
static volatile uint8_t gIdleIdx = 0;
static volatile bool gIdleArmed = false;
static volatile bool gIdleDim = false;
static volatile uint32_t gIdleLast = 0;
static volatile uint8_t gManualBright = 128;
static volatile bool gAutoBrightPaused = false;
static volatile bool gIdleWakePending = false;
static volatile uint32_t gWakePendingUntil = 0;

static const char *const kIdleLabels[4] = {"OFF", "30 SECONDS", "1 MINUTE",
                                           "3 MINUTES"};
static const uint32_t kIdleMs[4] = {0, IDLE_TIMEOUT_30S, IDLE_TIMEOUT_1M,
                                    IDLE_TIMEOUT_3M};

static void idleArm() {
  ui.touch().clearLatch();
  ui.screensaverReset();
  gIdleLast = millis();
  gIdleArmed = true;
}

static void idleDisarm() {
  gIdleArmed = false;
  gIdleLast = millis();
  ui.screensaverReset();
}

static uint8_t clampBright(uint8_t v) { return v < 24 ? 24 : v; }

static uint8_t idleWakeLevel() {
  if (board_io::hasLdr() && board_io::autoBright()) {
    uint8_t l = board_io::ldrBrightness();
    if (l >= 24) return l;
  }
  return clampBright(gManualBright);
}

static void idleRestore() {
  gIdleDim = false;
  uint8_t target = idleWakeLevel();
  if (ui.brightness() != target) ui.setBrightness(target);
  gIdleLast = millis();
}

// Returns true when it consumed the tap / BOOT that woke a dimmed screen.
static bool idleSwallowWake() {
  if (!gIdleDim && !gIdleWakePending) return false;
  gIdleWakePending = false;
  idleRestore();
  ui.screensaverReset();
  ui.waitRelease(120);
  ui.touch().clearLatch();
  return true;
}

// Consumes the wake tap, restores backlight and restarts the idle timer when
// the screensaver has just exited. The caller repaints its own screen.
static bool screenSaverWake() {
  if (ui.screensaverActive()) return false;
  if (!ui.screensaverJustWoke()) return false;
  bool wakeDim = gIdleDim || gIdleWakePending;
  gIdleWakePending = false;
  if (wakeDim) idleRestore();
  gIdleLast = millis();
  ui.waitRelease(1500);
  ui.touch().clearLatch();
  ui.screensaverReset();
  return true;
}

// Idle dimmer/auto-bright/backlight bookkeeping runs on the loop task only;
// backgroundTask handles non-UI work (board I/O) and never touches UI/touch/PWM.
static void idleTick() {
  static uint32_t lastRun = 0;
  uint32_t now = millis();
  if ((uint32_t)(now - lastRun) < 20) return;
  lastRun = now;
  if (ui.screensaverActive()) {
    gIdleLast = now;
    return;
  }

  // Keep a wake latch alive while the finger / BOOT is still down, then
  // expire it if the tap never returned to an ino-owned screen.
  if (gIdleWakePending) {
    if (ui.touch().hasLatch() || digitalRead(0) == LOW)
      gWakePendingUntil = now + 450;
    else if ((int32_t)(now - gWakePendingUntil) >= 0)
      gIdleWakePending = false;
  }

  if (gIdleDim) {
    if (ui.touch().hasLatch() || digitalRead(0) == LOW) {
      gIdleWakePending = true;
      gWakePendingUntil = now + 450;
      idleRestore();
    } else {
      uint8_t cur = ui.brightness();
      if (cur > IDLE_DIM_LEVEL) {
        uint8_t next = cur > IDLE_DIM_LEVEL + 10 ? cur - 10 : IDLE_DIM_LEVEL;
        ui.setBrightness(next);
      }
    }
  } else {
    if (board_io::hasLdr() && board_io::autoBright() && !gAutoBrightPaused) {
      static uint32_t lastAuto = 0;
      if ((uint32_t)(now - lastAuto) >= 250) {
        lastAuto = now;
        uint8_t target = board_io::ldrBrightness();
        if (target < 24) target = 24;
        int cur = ui.brightness();
        if (cur < 24) cur = 24;
        int diff = (int)target - cur;
        if (diff > 2 || diff < -2) {
          int step = diff / 4;
          if (step == 0) step = diff > 0 ? 1 : -1;
          int next = cur + step;
          if (next < 24) next = 24;
          if (next > 255) next = 255;
          ui.setBrightness((uint8_t)next);
        }
      }
    } else if (!board_io::autoBright()) {
      uint8_t cur = ui.brightness();
      if (cur >= 24) gManualBright = cur;
    }

    if (gIdleArmed) {
      uint8_t idx = gIdleIdx;
      uint32_t timeout = kIdleMs[idx & 3];
      if (timeout && (uint32_t)(now - gIdleLast) >= timeout) {
        if (ui.touch().hasLatch() || digitalRead(0) == LOW)
          gIdleLast = now;
        else
          gIdleDim = true;
      }
    }
  }
}

enum : uint8_t { SS_WAIT_TAP = 0, SS_WAIT_CANCEL, SS_WAIT_WOKE };

// Tap/BOOT wait for ino-owned screens. Unlike ui.waitTap, it polls the
// screensaver so an idle screen goes dark, swallows the wake tap and reports
// SS_WAIT_WOKE so the caller can repaint.
static uint8_t ssWaitTap(int &x, int &y, bool allowBoot) {
  uint32_t t0 = millis();
  while (ui.touch().pressed() && millis() - t0 < 500) delay(10);
  if (ui.touch().pressed()) {
    while (ui.touch().pressed() && millis() - t0 < 3500) delay(10);
    if (ui.touch().pressed()) return SS_WAIT_CANCEL;
  }
  ui.touch().clearLatch();

  for (;;) {
    bool active = ui.screensaverTick();
    if (active) {
      idleTick();
      delay(10);
      continue;
    }
    if (screenSaverWake()) return SS_WAIT_WOKE;
    idleTick();
    if (allowBoot && digitalRead(0) == LOW) {
      delay(25);
      if (digitalRead(0) == LOW) {
        while (digitalRead(0) == LOW) delay(10);
        ui.touch().clearLatch();
        return SS_WAIT_CANCEL;
      }
    }
    int tx = 0, ty = 0;
    if (ui.touch().takeTap(tx, ty)) {
      x = tx;
      y = ty;
      uint32_t rel = millis();
      while (ui.touch().pressed() && millis() - rel < 1500) delay(8);
      ui.touch().clearLatch();
      ui.screensaverReset();
      return SS_WAIT_TAP;
    }
    delay(6);
  }
}

static void idleSetTimeout(uint8_t idx) {
  if (idx > 3) idx = 0;
  gIdleIdx = idx;
  Preferences p;
  if (p.begin("cydset", false)) {
    p.putUChar("idle", idx);
    p.end();
  }
  gIdleLast = millis();
  if (idx == 0 && gIdleDim) idleRestore();
}

static void autoBrightSet(bool on) {
  if (!board_io::hasLdr()) on = false;
  board_io::setAutoBright(on);
  if (gIdleDim) return;
  if (on) {
    uint8_t l = board_io::ldrBrightness();
    if (l >= 24) ui.setBrightness(l);
  } else {
    ui.setBrightness(clampBright(gManualBright));
  }
}

static void backgroundTask(void *) {
  for (;;) {
    board_io::tick();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static const char *wakeName(esp_sleep_wakeup_cause_t c) {
  switch (c) {
    case ESP_SLEEP_WAKEUP_EXT0: return "touch";
    case ESP_SLEEP_WAKEUP_EXT1: return "boot";
    case ESP_SLEEP_WAKEUP_TIMER: return "timer";
    default: return "power-on";
  }
}

static void serialKeys() {
  while (Serial.available() > 0) {
    int c = Serial.read();
    if (c == 'h' || c == 'H') {
      Serial.printf("[HEAP] free %u KB, min %u KB, psram %u KB, uptime %lu s\n",
                    (unsigned)(ESP.getFreeHeap() / 1024),
                    (unsigned)(ESP.getMinFreeHeap() / 1024),
                    (unsigned)(ESP.getPsramSize() / 1024),
                    (unsigned long)(millis() / 1000));
    } else if (c == 'r' || c == 'R') {
      Serial.println("[CMD] reboot");
      delay(40);
      ESP.restart();
    }
  }
}

static void bootDiagScreen() {
  TFT_eSPI &t = ui.tft();
  ui.paintBackground();
  ui.header("BOOT DIAG", false);
  t.setTextDatum(TL_DATUM);
  char l1[40], l2[40], l3[48], l4[40];
  snprintf(l1, sizeof(l1), "FW %s", CYDRA_VERSION);
  snprintf(l2, sizeof(l2), "HEAP %u KB FREE",
           (unsigned)(ESP.getFreeHeap() / 1024));
  snprintf(l3, sizeof(l3), "PSRAM %u KB  FLASH %u MB",
           (unsigned)(ESP.getPsramSize() / 1024),
           (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)));
  snprintf(l4, sizeof(l4), "TOUCH CAL %s",
           ui.touchCalibrated() ? "OK" : "NEEDED");
  t.setTextColor(C_GREEN, C_BG);
  t.drawString(l1, 12, 48, 2);
  t.setTextColor(C_TEXT, C_BG);
  t.drawString(l2, 12, 78, 2);
  t.drawString(l3, 12, 108, 2);
  t.setTextColor(ui.touchCalibrated() ? C_GOOD : C_AMBER, C_BG);
  t.drawString(l4, 12, 138, 2);
  ui.footer("TAP / BOOT = SKIP");
  uint32_t t0 = millis();
  while (millis() - t0 < 950) {
    if (digitalRead(0) == LOW) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(200);
      break;
    }
    delay(15);
  }
  ui.waitRelease(120);
  ui.touch().clearLatch();
}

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
      "Passive 2.4 GHz survey.\nLists SSID, channel, RSSI and encryption; hidden networks show as <hidden>.\nTap = rescan, right gutter = page, BOOT exits.",
      "Deauthentication submenu.\nDEAUTH FLOOD hops channels 1 to 13, sniffs clients and sends broadcast plus client kicks continuously.\nTARGET DEAUTH picks one AP, sniffs its clients and sends unicast kicks on that channel, with broadcast fallback until a client is seen.",
      "Beacon spam.\nGenerates beacon frames with spoofed BSSIDs and rotating bait SSIDs, hopping channels 1 to 13.\nUse it to assess scanner and client behavior under load.",
      "Evil portal assessment.\nClones a chosen AP with exact SSID and BSSID, with portal-safe deauthentication and a captive page.\nLocked targets with a valid saved key offer CLONE AUTH: OPEN AP (default) or WPA2; hidden targets need a typed name and use own BSSID.\nCAPTIVE CLONE = unicast-first kicks, DEAUTH CLONE = faster kick cadence, NEW SSID + PAGE = fresh SSID with provider login pages.",
      "Common-key validation.\nTries 12345678, 123456789, 1234567890, password and 11111111 against every visible AP, one attempt per key.\nOpen APs are tested without a key. Failed BSSIDs are cached and skipped on the next sweep.",
      "Passive WPS survey.\nSniffs beacons for the WPS vendor information element while hopping channels 1 to 13.\nLists SSID, channel and RSSI; tap = rescan, right gutter arrows = page.",
      "WPS handshake collection.\nPick a discovered WPS AP, then capture its EAPOL exchange (M1-M8 rail, frame count and registrar public key) shown on screen only; no serial dump in default builds.",
      "Authentication load test.\nPick a target AP, then sends authentication frames with rotating random MACs to measure association-table behavior.",
      "Probe request load test.\nSends probe requests with randomized MACs and randomized SSIDs while hopping channels 1 to 13.",
      "Probe request survey.\nCollects MAC, SSID and RSSI from nearby clients while hopping channels every 150 ms.",
      "Channel utilization map.\nLive frame density for channels 1 to 13.\nUse it to pick a quiet channel before an engagement.",
      "Deauthentication monitor.\nCounts deauth and disassociation frames around you and keeps recent events with channel and subtype.",
      "Assessment credential store.\nShows logins saved by the portal or PASS TEST, newest first; gutter pages, tap = clear prompt (KEEP / CLEAR ALL).\nStored in NVS under cydsavedLogins.",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  static_assert(sizeof(items) / sizeof(items[0]) == sizeof(intros) / sizeof(intros[0]),
                "wifi menu/intro count mismatch");
  // CALIBRATE and TOUCH READ live at the top of this menu on purpose: if the
  // touch map drifts, the top-left tile and the first row are usually still
  // reachable, so the panel can always be recalibrated without a computer.
  for (;;) {
    idleArm();
    int sel = ui.menu("WI-FI / TOUCH", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    idleArm();
    bool go = ui.intro(items[sel], intros[sel]);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (!go) continue;
    if (sel == 6)
      board_io::setLedMode(BOARD_LED_PORTAL);
    else if (sel >= 2 && sel <= 14)
      board_io::setLedMode(BOARD_LED_SCAN);
    else
      board_io::setLedMode(BOARD_LED_IDLE);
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
    board_io::setLedMode(BOARD_LED_IDLE);
  }
}

static void bleMenu() {
  static const char *items[] = {
      "BLE SCAN",
      "BLE SPAM",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("BLUETOOTH", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    board_io::setLedMode(BOARD_LED_SCAN);
    if (sel == 0) modules::bleScan(ui);
    else if (sel == 1) modules::bleSpam(ui);
    board_io::setLedMode(BOARD_LED_IDLE);
  }
}

static void gamesMenu();

static void fieldAppsMenu() {
  static const char *items[] = {
      "STOPWATCH",
      "TIMER",
      "DICE",
      "PASSWORD GEN",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("FIELD APPS", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    switch (sel) {
      case 0: fieldapps::stopwatch(ui); break;
      case 1: fieldapps::timer(ui); break;
      case 2: fieldapps::dice(ui); break;
      case 3: fieldapps::passwordGen(ui); break;
      default: break;
    }
  }
}

// Best scores from the shared "cydgame" NVS namespace (keys written by
// modules.cpp: snake/orbit points, react ms, mem2 moves; matrix and pong
// never saved a score).
static void highScores() {
  uint16_t snakeBest = 0, orbitBest = 0, reactBest = 0;
  uint8_t memBest = 0;
  Preferences p;
  if (p.begin("cydgame", true)) {
    snakeBest = p.getUShort("snake", 0);
    orbitBest = p.getUShort("orbit", 0);
    reactBest = p.getUShort("react", 0);
    memBest = p.getUChar("mem2", 0);
    p.end();
  }

  static const char *names[6] = {"SNAKE", "ORBIT", "MATRIX",
                                 "PONG", "REACTION", "MEMORY"};
  char vals[6][16];
  if (snakeBest)
    snprintf(vals[0], sizeof(vals[0]), "%u pts", (unsigned)snakeBest);
  else
    snprintf(vals[0], sizeof(vals[0]), "--");
  if (orbitBest)
    snprintf(vals[1], sizeof(vals[1]), "%u pts", (unsigned)orbitBest);
  else
    snprintf(vals[1], sizeof(vals[1]), "--");
  snprintf(vals[2], sizeof(vals[2]), "--");
  snprintf(vals[3], sizeof(vals[3]), "--");
  if (reactBest)
    snprintf(vals[4], sizeof(vals[4]), "%u ms", (unsigned)reactBest);
  else
    snprintf(vals[4], sizeof(vals[4]), "--");
  if (memBest)
    snprintf(vals[5], sizeof(vals[5]), "%u moves", (unsigned)memBest);
  else
    snprintf(vals[5], sizeof(vals[5]), "--");

  auto drawScores = [&]() {
    TFT_eSPI &t = ui.tft();
    int W = t.width();
    int H = t.height();
    const int mx = 10, gap = 8, top = 44;
    int cw = (W - 2 * mx - gap) / 2;
    int ch = (H - top - 26 - 2 * gap) / 3;

    ui.paintBackground();
    ui.header("HIGH SCORES", true);
    t.setTextDatum(TL_DATUM);
    for (int i = 0; i < 6; i++) {
      int x = mx + (i % 2) * (cw + gap);
      int y = top + (i / 2) * (ch + gap);
      bool has = vals[i][0] != '-';
      t.fillRoundRect(x + 1, y + 2, cw, ch, 8, ui.shade(C_BG, -24));
      t.fillRoundRect(x, y, cw, ch, 8, C_PANEL);
      t.drawRoundRect(x, y, cw, ch, 8, C_GREEN_DIM);
      t.fillRoundRect(x + 4, y + 8, 3, ch - 16, 1,
                      has ? C_AMBER : C_GREEN_DIM);
      t.setTextColor(C_MUTED, C_PANEL);
      t.drawString(names[i], x + 13, y + 7, 1);
      t.setTextColor(has ? C_GREEN : C_MUTED, C_PANEL);
      t.drawString(vals[i], x + 13, y + ch - 24, 2);
    }
    ui.footer("TAP / BOOT = BACK");
  };

  for (;;) {
    drawScores();
    idleArm();
    int tx = 0, ty = 0;
    uint8_t ev = ssWaitTap(tx, ty, true);
    idleDisarm();
    if (ev == SS_WAIT_WOKE) continue;
    if (idleSwallowWake()) continue;
    break;
  }
}

static void toolsMenu() {
  static const char *items[] = {
      "GAMES",
      "FIELD APPS",
      "SD CARD",
      "BLE SCAN",
      "BLE KEYS",
      "SMILEY TEST",
      "CALIBRATE",
      "COLOR TEST",
      "TOUCH READ",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("TOOLS", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    if (sel == 3 || sel == 4)
      board_io::setLedMode(BOARD_LED_SCAN);
    else
      board_io::setLedMode(BOARD_LED_IDLE);
    switch (sel) {
      case 0: gamesMenu(); break;
      case 1: fieldAppsMenu(); break;
      case 2: modules::sdFiles(ui); break;
      case 3: modules::bleScan(ui); break;
      case 4: modules::bleKeyboard(ui); break;
      case 5: modules::smiley(ui); break;
      case 6: ui.calibrateTouch(); break;
      case 7: modules::colorTest(ui); break;
      case 8: modules::touchTest(ui); break;
      default: break;
    }
    board_io::setLedMode(BOARD_LED_IDLE);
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
      "HIGH SCORES",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("GAMES", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    switch (sel) {
      case 0: modules::snake(ui); break;
      case 1: modules::orbit(ui); break;
      case 2: modules::matrix(ui); break;
      case 3: modules::pong(ui); break;
      case 4: modules::reaction(ui); break;
      case 5: modules::memory(ui); break;
      case 6: highScores(); break;
      default: break;
    }
  }
}

static void screensaverMenu() {
  char labels[4][24];
  for (;;) {
    for (int i = 0; i < 4; i++)
      snprintf(labels[i], sizeof(labels[i]), "%s%s", kIdleLabels[i],
               i == gIdleIdx ? "  *" : "");
    const char *const ptrs[4] = {labels[0], labels[1], labels[2], labels[3]};
    const int count = sizeof(ptrs) / sizeof(ptrs[0]);
    idleArm();
    int sel = ui.menu("SCREENSAVER", ptrs, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    idleSetTimeout((uint8_t)sel);
    return;
  }
}

static void autoBrightMenu() {
  char labels[2][16];
  bool cur = board_io::autoBright() && board_io::hasLdr();
  snprintf(labels[0], sizeof(labels[0]), "OFF%s", cur ? "" : "  *");
  snprintf(labels[1], sizeof(labels[1]), "ON%s", cur ? "  *" : "");
  const char *const ptrs[2] = {labels[0], labels[1]};
  const int count = sizeof(ptrs) / sizeof(ptrs[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("AUTO-BRIGHT", ptrs, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    autoBrightSet(sel == 1);
    return;
  }
}

static void ledMenu() {
  char labels[2][16];
  bool cur = board_io::ledEnabled();
  snprintf(labels[0], sizeof(labels[0]), "OFF%s", cur ? "" : "  *");
  snprintf(labels[1], sizeof(labels[1]), "ON%s", cur ? "  *" : "");
  const char *const ptrs[2] = {labels[0], labels[1]};
  const int count = sizeof(ptrs) / sizeof(ptrs[0]);
  for (;;) {
    idleArm();
    int sel = ui.menu("STATUS LED", ptrs, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    board_io::setLedEnabled(sel == 1);
    board_io::setLedMode(BOARD_LED_IDLE);
    return;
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
      "SCREENSAVER",
      "AUTO-BRIGHT",
      "STATUS LED",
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
      "Screensaver timeout.\nDimmed animated ASCII dolphin screensaver.\nTap or BOOT wakes it and is swallowed.\nOff / 30s / 1m / 3m, saved to NVS.",
      "Panel brightness follows the onboard LDR.\nSmoothed, 40..255; overrides manual while on.\nSaved to NVS.",
      "Onboard RGB LED shows idle / scan / portal / error.\nNon-blocking patterns; saved to NVS.\nConfirmed on the 2.8\" CYD only.",
      "Powers down after a short countdown.\nTouch or BOOT wakes it, and BOOT cancels before sleep.",
      "Restarts the firmware.",
  };
  const int count = sizeof(items) / sizeof(items[0]);
  static_assert(sizeof(items) / sizeof(items[0]) == sizeof(sysIntro) / sizeof(sysIntro[0]),
                "system menu/intro count mismatch");
  for (;;) {
    idleArm();
    int sel = ui.menu("SYSTEM", items, count, true);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (sel < 0) return;
    char introBuf[160];
    const char *introText = sysIntro[sel];
    if (sel == 6) {
      snprintf(introBuf, sizeof(introBuf),
               "Screensaver timeout.\nCurrent: %s.\nAnimated ASCII ocean, dimmed; tap or BOOT wakes and is swallowed.",
               kIdleLabels[gIdleIdx]);
      introText = introBuf;
    } else if (sel == 7) {
      snprintf(introBuf, sizeof(introBuf),
               "Auto-brightness.\nCurrent: %s.\nSmoothed LDR (GPIO34) drives the backlight.",
               (board_io::autoBright() && board_io::hasLdr()) ? "ON" : "OFF");
      introText = introBuf;
    } else if (sel == 8) {
      snprintf(introBuf, sizeof(introBuf),
               "Status RGB LED.\nCurrent: %s.\nIdle / scan / portal / error patterns.",
               board_io::ledEnabled() ? "ON" : "OFF");
      introText = introBuf;
    }
    idleArm();
    bool go = ui.intro(items[sel], introText);
    idleDisarm();
    if (idleSwallowWake()) continue;
    if (!go) continue;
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

        bool brightSaveErr = false;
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
          ui.footer(brightSaveErr ? "NVS SAVE FAILED    X = BACK"
                                  : "TAP TRACK OR ARROWS    X = BACK");
        };

        gAutoBrightPaused = true;
        while (!done) {
          drawBright();
          int x = 0, y = 0;
          idleArm();
          uint8_t ev = ssWaitTap(x, y, true);
          idleDisarm();
          if (ev == SS_WAIT_WOKE) continue;
          if (idleSwallowWake()) continue;
          if (ev != SS_WAIT_TAP) break;
          if (ui.isBack(x, y)) {
            ui.waitRelease(1200);
            break;
          }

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
          if (level > 255) level = 255;

          if (level != before) {
            gManualBright = level;
            if (board_io::autoBright()) board_io::setAutoBright(false);
            ui.setBrightness(level);
            Preferences p;
            bool saved = false;
            if (p.begin("cydset", false)) {
              saved = p.putUChar("bright", (uint8_t)level) != 0;
              p.end();
            }
            brightSaveErr = !saved;
            if (brightSaveErr) Serial.println("[BRIGHT] NVS save failed");
          }
        }
        gAutoBrightPaused = false;
        break;
      }
      case 4:
        board_io::setLedMode(BOARD_LED_PORTAL);
        webui::control(ui);
        board_io::setLedMode(BOARD_LED_IDLE);
        break;
      case 5: {
        char np[13] = "";
        if (ui.textInput("AP PASSWORD", np, sizeof(np))) {
          size_t n = strlen(np);
          bool ok = (n >= 8 && n <= 10);
          for (size_t i = 0; i < n; i++)
            if (np[i] < 0x21 || np[i] > 0x7e) ok = false;
          bool saved = false;
          if (ok) {
            Preferences pw;
            if (pw.begin("cydweb", false)) {
              saved = pw.putString("pass", np) > 0;
              pw.end();
            }
          }
          auto drawPassResult = [&]() {
            ui.paintBackground();
            ui.header("WEB PASS", true);
            ui.tft().setTextDatum(TL_DATUM);
            if (ok && saved) {
              ui.tft().setTextColor(C_GOOD, C_BG);
              ui.tft().drawString("password saved", 12, 60, 2);
              ui.tft().setTextColor(C_TEXT, C_BG);
              char mask[14];
              memset(mask, '*', n < 12 ? n : 11);
              mask[n < 12 ? n : 11] = 0;
              ui.tft().drawString(mask, 12, 88, 3);
              ui.tft().setTextColor(C_AMBER, C_BG);
              ui.tft().drawString("restart WEB CTRL to apply", 12, 140, 1);
            } else if (ok) {
              ui.tft().setTextColor(C_BAD, C_BG);
              ui.tft().drawString("save failed", 12, 60, 2);
              ui.tft().setTextColor(C_TEXT, C_BG);
              ui.tft().drawString("NVS write error", 12, 88, 2);
              board_io::flashError();
            } else {
              ui.tft().setTextColor(C_BAD, C_BG);
              ui.tft().drawString("rejected", 12, 60, 2);
              ui.tft().setTextColor(C_TEXT, C_BG);
              ui.tft().drawString("need 8-10 chars", 12, 88, 2);
              ui.tft().drawString("no spaces", 12, 112, 2);
              board_io::flashError();
            }
            ui.footer("TAP = BACK");
          };
          for (;;) {
            drawPassResult();
            int px = 0, py = 0;
            uint8_t ev = ssWaitTap(px, py, true);
            if (ev == SS_WAIT_WOKE) continue;
            break;
          }
          board_io::setLedMode(BOARD_LED_IDLE);
        }
        break;
      }
      case 6: screensaverMenu(); break;
      case 7: autoBrightMenu(); break;
      case 8: ledMenu(); break;
      case 9:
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
            board_io::setLedMode(BOARD_LED_OFF);
            ui.backlightOff();
            delay(300);
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
            esp_sleep_enable_ext0_wakeup(GPIO_NUM_36, 0);
            // BOOT is also RTC-capable; allow either pad to wake the board.
            esp_sleep_enable_ext1_wakeup(1ULL << 0, ESP_EXT1_WAKEUP_ALL_LOW);
            esp_deep_sleep_start();
          }
        }
        board_io::setLedMode(BOARD_LED_IDLE);
        break;
      case 10:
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

  WiFi.onEvent(onStaGotIp, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  setenv("TZ", kClockTz, 1);
  tzset();
  clockSyncArm();  // start SNTP; real time appears once STA has internet

  ui.begin();
  board_io::init();
  {
    Preferences p;
    if (p.begin("cydset", true)) {
      gIdleIdx = p.getUChar("idle", 0);
      if (gIdleIdx > 3) gIdleIdx = 0;
      p.end();
    }
  }
  gManualBright = ui.brightness();

  esp_reset_reason_t rr = esp_reset_reason();
  esp_sleep_wakeup_cause_t wake = esp_sleep_get_wakeup_cause();
  bool deepWake =
      (rr == ESP_RST_DEEPSLEEP) || (wake != ESP_SLEEP_WAKEUP_UNDEFINED);
  Serial.printf(
      "[BOOT] fw %s | heap %u KB | psram %u KB | flash %u MB | cpu %u MHz | wake %s\n",
      CYDRA_VERSION, (unsigned)(ESP.getFreeHeap() / 1024),
      (unsigned)(ESP.getPsramSize() / 1024),
      (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
      (unsigned)getCpuFrequencyMhz(), wakeName(wake));

  bool bootHeld = (digitalRead(0) == LOW);
  bool touchHeld = !deepWake && ui.touch().pressed();
  if (touchHeld) {
    ui.waitRelease(250);
    ui.touch().clearLatch();
  }
  if (deepWake) {
    if (wake == ESP_SLEEP_WAKEUP_EXT1) {
      uint32_t t0 = millis();
      while (digitalRead(0) == LOW && millis() - t0 < 1500) delay(10);
    }
    ui.waitRelease(300);
    ui.touch().clearLatch();
  }

  // Instant proof of life, before any touch input is needed. A held touch or
  // BOOT skips the long reel; deep-sleep wake goes straight back to the UI.
  bool skipSplash = deepWake || bootHeld || touchHeld;
  if (!skipSplash) {
    ui.splash();
    bootDiagScreen();
  }

  // First boot, or BOOT held while powering up: run the touch wizard.
  // Waking from deep sleep via BOOT must not trigger the wizard.
  bool forceCal = !deepWake && (digitalRead(0) == LOW);
  if (forceCal) {
    // BOOT is still held here. If we enter the wizard now its first
    // waitRawPress() sees the same LOW and bails out, so wait for release.
    while (digitalRead(0) == LOW) delay(20);
    delay(200);
  }
  if (forceCal || !ui.touchCalibrated()) {
    ui.calibrateTouch();
  }
  if (!ui.touchCalibrated())
    board_io::flashError();
  else
    board_io::setLedMode(BOARD_LED_IDLE);

  xTaskCreatePinnedToCore(backgroundTask, "cydHw", 3072, nullptr, 1, nullptr,
                          0);
}

void loop() {
  if (ui.screensaverTick()) {
    idleTick();
    delay(10);
    return;
  }
  if (screenSaverWake()) {
    // Wake tap swallowed and dim restored; ui.home() repaints fresh below.
  }
  idleTick();
  serialKeys();
  static const char *labels[] = {
      "WI-FI",
      "BLE",
      "TOOLS",
      "SYSTEM",
  };
  static const char *subs[] = {
      "16 tools: recon+test",
      "advert scan",
      "games + field apps + SD",
      "dim + LED + web + info",
  };
  const int homeCount = sizeof(labels) / sizeof(labels[0]);

  idleArm();
  int sel = ui.home("", labels, subs, homeCount);
  idleDisarm();
  if (idleSwallowWake()) return;
  switch (sel) {
    case 0: wifiMenu(); break;
    case 1: bleMenu(); break;
    case 2: toolsMenu(); break;
    case 3: systemMenu(); break;
    default: break;
  }
}
