#include "fieldapps.h"

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <esp_system.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"

namespace {
inline bool inRect(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

// Module-owned loops must poll the screensaver every pass. When it owns the
// panel, skip drawing and input; repaint when it wakes.
bool ssActive(UI &ui, uint32_t ms = 8) {
  if (!ui.screensaverTick()) return false;
  delay(ms);
  return true;
}

bool ssJustWoke(UI &ui) {
  if (!ui.screensaverJustWoke()) return false;
  ui.waitRelease(500);
  ui.touch().clearLatch();
  return true;
}
}  // namespace

namespace fieldapps {

// ---------------------------------------------------------------------------
// STOPWATCH - start/stop, split lap, reset. Time is millis-based, not frame
// based, so display throttling never affects accuracy.
// ---------------------------------------------------------------------------
void stopwatch(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int cardX = 8, cardY = 42, cardW = W - 16, cardH = 100;
  const int btnY = 164, btnH = 44, btnW = (W - 32) / 3;
  const int btnX[3] = {8, 8 + btnW + 8, 8 + 2 * (btnW + 8)};
  bool running = false;
  uint32_t baseMs = 0, startAt = 0, lapBase = 0, lastLap = 0;
  uint32_t shownCs = 0xFFFFFFFFUL, lastPaint = 0;
  bool dirtyLap = true, lastRun = false, lastReset = false;

  auto elapsed = [&]() -> uint32_t {
    return baseMs + (running ? (uint32_t)(millis() - startAt) : 0);
  };
  auto canReset = [&]() -> bool {
    return running || baseMs != 0 || lastLap != 0 || lapBase != 0;
  };
  auto fmtTime = [](uint32_t ms, char *out) {
    if (ms > 5999990UL) ms = 5999990UL;  // cap display at 99:59.99
    uint32_t cs = ms / 10;
    uint32_t mins = cs / 6000;
    cs %= 6000;
    uint32_t secs = cs / 100;
    uint32_t hund = cs % 100;
    snprintf(out, 12, "%02lu:%02lu.%02lu", (unsigned long)mins,
             (unsigned long)secs, (unsigned long)hund);
  };
  auto drawCtl = [&]() {
    lastRun = running;
    lastReset = canReset();
    ui.button(btnX[0], btnY, btnW, btnH, running ? "STOP" : "START",
              running ? 1 : 0, 2);
    ui.button(btnX[1], btnY, btnW, btnH, "LAP", running ? 0 : 2, 2);
    ui.button(btnX[2], btnY, btnW, btnH, "RESET", lastReset ? 0 : 2, 2);
  };
  auto paintTime = [&](bool force) {
    uint32_t now = millis();
    uint32_t ms = elapsed();
    uint32_t cs = ms / 10;
    if (!force && (cs == shownCs || now - lastPaint < 30)) return;
    shownCs = cs;
    lastPaint = now;
    char tb[12];
    fmtTime(ms, tb);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(C_GREEN, C_PANEL);
    t.drawString(tb, W / 2, cardY + 40, 4);
  };
  auto paintLap = [&]() {
    if (!dirtyLap) return;
    dirtyLap = false;
    char lb[12], line[32];
    fmtTime(lastLap, lb);
    snprintf(line, sizeof(line), "LAST LAP  %s", lb);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(C_AMBER, C_PANEL);
    t.drawString(line, W / 2, cardY + 78, 2);
  };

  auto drawAll = [&]() {
    ui.paintBackground();
    ui.header("STOPWATCH", true);
    ui.footer("START/STOP   LAP   RESET   BOOT = BACK");
    ui.glassPanel(cardX, cardY, cardW, cardH, 12, C_PANEL);
    drawCtl();
    shownCs = 0xFFFFFFFFUL;
    paintTime(true);
    dirtyLap = true;
    paintLap();
  };
  ui.screensaverReset();
  drawAll();

  bool wasDown = false;
  int tapX = 0, tapY = 0;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      drawAll();
      wasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) {
      ui.settleExit();
      return;
    }
    int x = 0, y = 0;
    bool force = false;
    bool down = ui.touch().read(x, y);
    if (down) {
      if (!wasDown) {
        tapX = x;
        tapY = y;
      }
      wasDown = true;
    } else if (wasDown) {
      wasDown = false;
      x = tapX;
      y = tapY;
      if (ui.isBack(x, y)) {
        ui.settleExit();
        return;
      }
      if (inRect(x, y, btnX[0], btnY, btnW, btnH)) {
        if (running) {
          baseMs += (uint32_t)(millis() - startAt);
          running = false;
          force = true;
        } else {
          startAt = millis();
          running = true;
        }
      } else if (inRect(x, y, btnX[1], btnY, btnW, btnH)) {
        if (running) {
          uint32_t e = elapsed();
          lastLap = e - lapBase;
          lapBase = e;
          dirtyLap = true;
        }
      } else if (inRect(x, y, btnX[2], btnY, btnW, btnH)) {
        if (canReset()) {
          baseMs = 0;
          startAt = 0;
          lapBase = 0;
          lastLap = 0;
          running = false;
          shownCs = 0xFFFFFFFFUL;
          dirtyLap = true;
          force = true;
        }
      }
    }
    if (lastRun != running || lastReset != canReset()) drawCtl();
    paintTime(force);
    paintLap();
    delay(2);
  }
}

// ---------------------------------------------------------------------------
// TIMER - quick presets, then countdown with tap-to-pause/resume on the big
// card and a RESET button. Starts running as soon as a preset is chosen.
// ---------------------------------------------------------------------------
void timer(UI &ui) {
  static const char *const items[] = {"1 MINUTE", "3 MINUTES", "5 MINUTES",
                                      "10 MINUTES"};
  static const uint8_t mins[4] = {1, 3, 5, 10};
  int sel = ui.menu("TIMER", items, 4, true);
  if (sel < 0) return;

  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int cardX = 8, cardY = 42, cardW = W - 16, cardH = 114;
  const int btnW = 160, btnH = 44, btnX = (W - btnW) / 2, btnY = 164;
  const uint32_t totalMs = (uint32_t)mins[sel] * 60000UL;
  bool running = true, finished = false;
  uint32_t remainMs = totalMs, lastTick = millis();
  int shownSec = -1, shownSt = -1;

  auto stateCode = [&]() -> int {
    if (finished) return 3;                     // TIME UP
    if (running) return 2;                      // RUNNING
    return remainMs == totalMs ? 0 : 1;         // READY / PAUSED
  };

  auto drawAll = [&]() {
    ui.paintBackground();
    ui.header("TIMER", true);
    ui.footer("TAP = PAUSE/RESUME   RESET   BOOT = BACK");
    ui.glassPanel(cardX, cardY, cardW, cardH, 12, C_PANEL);
    ui.button(btnX, btnY, btnW, btnH, "RESET", 0, 2);
  };
  ui.screensaverReset();
  drawAll();

  bool wasDown = false;
  int tapX = 0, tapY = 0;
  for (;;) {
    uint32_t now = millis();
    if (running) {
      uint32_t dt = now - lastTick;
      lastTick = now;
      if (dt >= remainMs) {
        remainMs = 0;
        running = false;
        finished = true;
      } else {
        remainMs -= dt;
      }
    }
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      shownSec = -1;
      shownSt = -1;
      drawAll();
      wasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) {
      ui.settleExit();
      return;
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
      x = tapX;
      y = tapY;
      if (ui.isBack(x, y)) {
        ui.settleExit();
        return;
      }
      if (inRect(x, y, btnX, btnY, btnW, btnH)) {
        running = false;
        finished = false;
        remainMs = totalMs;
        lastTick = now;
      } else if (inRect(x, y, cardX, cardY, cardW, cardH)) {
        if (finished) {
          finished = false;
          remainMs = totalMs;
          running = true;
          lastTick = now;
        } else if (running) {
          running = false;
        } else {
          running = true;
          lastTick = now;
        }
      }
    }

    int secs = (int)((remainMs + 999UL) / 1000UL);
    int st = stateCode();
    if (secs != shownSec || st != shownSt) {
      shownSec = secs;
      shownSt = st;
      char tb[12];
      snprintf(tb, sizeof(tb), "%02lu:%02lu", (unsigned long)(secs / 60),
               (unsigned long)(secs % 60));
      t.setTextDatum(MC_DATUM);
      t.setTextColor(finished ? C_BAD : (running ? C_GREEN : C_AMBER), C_PANEL);
      t.drawString(tb, W / 2, cardY + 40, 6);
      t.fillRect(cardX + 8, cardY + 77, cardW - 16, 20, C_PANEL);
      const char *msg;
      uint16_t scol;
      if (st == 3) {
        msg = "TIME UP - TAP AGAIN";
        scol = C_BAD;
      } else if (st == 2) {
        msg = "RUNNING - TAP TO PAUSE";
        scol = C_GOOD;
      } else if (st == 1) {
        msg = "PAUSED - TAP TO RESUME";
        scol = C_AMBER;
      } else {
        msg = "READY - TAP TO START";
        scol = C_AMBER;
      }
      t.setTextColor(scol, C_PANEL);
      t.drawString(msg, W / 2, cardY + 88, 2);
    }
    delay(5);
  }
}

// ---------------------------------------------------------------------------
// DICE - tap to roll. Three eased half-flips squeeze the die horizontally,
// swap faces at the narrowest point, hop, then settle on the esp_random roll.
// ---------------------------------------------------------------------------
void dice(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  const int stageX = 8, stageY = 42, stageW = W - 16, stageH = 110;
  const int bedW = 104, bedH = 98, bedX = (W - bedW) / 2, bedY = stageY + 6;
  const int cx = W / 2, cy = stageY + stageH / 2, dieH = 78;
  const int histW = 30, histH = 24, histGap = 5, histY = 174;
  const int histX0 = (W - (8 * histW + 7 * histGap)) / 2;
  uint8_t face = 1, target = 1, seq[3] = {1, 2, 3}, hist[8] = {0};
  int hn = 0;
  bool rolling = false;
  uint32_t rollStart = 0;

  auto clearBed = [&]() {
    t.fillRoundRect(bedX, bedY, bedW, bedH, 12, C_BG);
    t.drawRoundRect(bedX, bedY, bedW, bedH, 12, C_GREEN_DIM);
  };
  auto drawDie = [&](int dw, int top, uint8_t v) {
    int rad = dw / 6;
    if (rad > 12) rad = 12;
    if (rad < 5) rad = 5;
    ui.glassPanel(cx - dw / 2, top, dw, dieH, rad, C_PANEL2);
    int sx = dw * 26 / 100;
    int sy = dieH * 26 / 100;
    int r = dw / 15;
    if (r < 3) r = 3;
    int my = top + dieH / 2;
    auto dot = [&](int gx, int gy) {
      t.fillCircle(cx + gx * sx, my + gy * sy, r, C_GREEN);
    };
    switch (v) {
      case 1:
        dot(0, 0);
        break;
      case 2:
        dot(-1, -1);
        dot(1, 1);
        break;
      case 3:
        dot(-1, -1);
        dot(0, 0);
        dot(1, 1);
        break;
      case 4:
        dot(-1, -1);
        dot(1, -1);
        dot(-1, 1);
        dot(1, 1);
        break;
      case 5:
        dot(-1, -1);
        dot(1, -1);
        dot(0, 0);
        dot(-1, 1);
        dot(1, 1);
        break;
      default:  // 6
        dot(-1, -1);
        dot(1, -1);
        dot(-1, 0);
        dot(1, 0);
        dot(-1, 1);
        dot(1, 1);
        break;
    }
  };
  auto drawHist = [&]() {
    char b[4];
    for (int i = 0; i < 8; i++) {
      int px = histX0 + i * (histW + histGap);
      if (i < hn) {
        snprintf(b, sizeof(b), "%u", (unsigned)hist[i]);
        ui.pill(px, histY, histW, histH, b,
                i == hn - 1 ? C_AMBER : C_TEXT, C_PANEL2);
      } else {
        ui.pill(px, histY, histW, histH, "-", C_MUTED, C_PANEL);
      }
    }
  };
  auto beginRoll = [&]() {
    rolling = true;
    rollStart = millis();
    target = (uint8_t)(esp_random() % 6U + 1U);
    for (int i = 0; i < 3; i++)
      seq[i] = (uint8_t)(esp_random() % 6U + 1U);
  };
  auto finishRoll = [&]() {
    rolling = false;
    face = target;
    if (hn < 8) {
      hist[hn++] = face;
    } else {
      for (int i = 1; i < 8; i++) hist[i - 1] = hist[i];
      hist[7] = face;
    }
    clearBed();
    drawDie(78, cy - dieH / 2, face);
    drawHist();
  };

  auto drawAll = [&]() {
    ui.paintBackground();
    ui.header("DICE", true);
    ui.footer("TAP = ROLL   BOOT = BACK");
    ui.termText("RECENT ROLLS", histX0, 158, 1, C_MUTED, C_BG, TL_DATUM);
    ui.glassPanel(stageX, stageY, stageW, stageH, 12, C_PANEL);
    clearBed();
    drawDie(78, cy - dieH / 2, face);
    drawHist();
  };
  ui.screensaverReset();
  drawAll();

  bool wasDown = false;
  int tapX = 0, tapY = 0;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      drawAll();
      wasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) {
      ui.settleExit();
      return;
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
      x = tapX;
      y = tapY;
      if (ui.isBack(x, y)) {
        ui.settleExit();
        return;
      }
      if (!rolling) beginRoll();
    }
    if (rolling) {
      uint32_t now = millis();
      float u = (float)(uint32_t)(now - rollStart) / 650.0f;
      if (u >= 1.0f) {
        finishRoll();
      } else {
        float e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        float ph = e * 3.0f;
        int dw = 36 + (int)(42.0f * fabsf(cosf(ph * PI)) + 0.5f);
        int frame = (int)(ph + 0.5f);
        uint8_t f = frame >= 3 ? target : seq[frame % 3];
        int oy = -(int)(sinf(u * PI) * 6.0f + 0.5f);
        clearBed();
        drawDie(dw, cy - dieH / 2 + oy, f);
      }
      delay(12);
    } else {
      delay(5);
    }
  }
}

// ---------------------------------------------------------------------------
// PASSWORD GEN - length chips + 3 character-set presets. Any non-header tap
// regenerates; display wraps at 12 chars over two centered lines.
// ---------------------------------------------------------------------------
void passwordGen(UI &ui) {
  TFT_eSPI &t = ui.tft();
  const int W = t.width();
  static const int lens[4] = {8, 12, 16, 24};
  static const char *const lenLbl[4] = {"8 CH", "12 CH", "16 CH", "24 CH"};
  static const char *const modeLbl[3] = {"LETTERS", "LTR+DIG", "ALL+SYM"};
  static const char *const L =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
  static const char *const D = "0123456789";
  static const char *const S = "!@#$%^&*-_=+?";
  const int m = 8, gap = 8, rowW = W - 2 * m;
  const int lenW = (rowW - 3 * gap) / 4, lenY = 42, lenH = 32;
  const int modeW = (rowW - 2 * gap) / 3, modeY = 82, modeH = 32;
  const int cardX = m, cardY = 122, cardW = rowW, cardH = 86;
  int lenIdx = 1, preset = 2;  // default: 12 chars, letters+digits+symbols
  char pass[32];

  auto drawLenRow = [&]() {
    for (int i = 0; i < 4; i++)
      ui.button(m + i * (lenW + gap), lenY, lenW, lenH, lenLbl[i],
                i == lenIdx ? 1 : 0, 2);
  };
  auto drawModeRow = [&]() {
    for (int i = 0; i < 3; i++)
      ui.button(m + i * (modeW + gap), modeY, modeW, modeH, modeLbl[i],
                i == preset ? 1 : 0, 2);
  };
  auto makePass = [&]() {
    char pool[112];
    int pn = 0;
    auto add = [&](const char *s) {
      while (*s) pool[pn++] = *s++;
    };
    add(L);
    if (preset >= 1) add(D);
    if (preset >= 2) add(S);
    int len = lens[lenIdx];
    for (int i = 0; i < len; i++)
      pass[i] = pool[esp_random() % (uint32_t)pn];
    // Seed one char from each required class, then shuffle for random slots.
    if (preset >= 1) pass[0] = D[esp_random() % 10U];
    if (preset >= 2) pass[1] = S[esp_random() % (uint32_t)strlen(S)];
    for (int i = len - 1; i > 0; i--) {
      uint32_t j = esp_random() % (uint32_t)(i + 1);
      char tmp = pass[i];
      pass[i] = pass[j];
      pass[j] = tmp;
    }
    pass[len] = 0;
  };
  auto drawScreen = [&]() {
    ui.glassPanel(cardX, cardY, cardW, cardH, 12, C_PANEL);
    int len = lens[lenIdx];
    const int cx = W / 2;
    t.setTextDatum(MC_DATUM);
    t.setTextColor(C_GREEN, C_PANEL);
    if (len <= 12) {
      t.drawString(pass, cx, cardY + 28, 2);
    } else {
      int cut = (len + 1) / 2;
      char l1[16], l2[16];
      memcpy(l1, pass, (size_t)cut);
      l1[cut] = 0;
      int rem = len - cut;
      memcpy(l2, pass + cut, (size_t)rem);
      l2[rem] = 0;
      t.drawString(l1, cx, cardY + 20, 2);
      t.drawString(l2, cx, cardY + 40, 2);
    }
    int bits = len * (preset == 0 ? 57 : (preset == 1 ? 60 : 66)) / 10;
    const char *word;
    uint16_t col;
    if (bits < 48) {
      word = "WEAK";
      col = C_BAD;
    } else if (bits < 68) {
      word = "FAIR";
      col = C_AMBER;
    } else if (bits < 88) {
      word = "GOOD";
      col = C_GOOD;
    } else if (bits < 112) {
      word = "STRONG";
      col = C_GREEN;
    } else {
      word = "EXCELLENT";
      col = C_CYAN;
    }
    char sb[32];
    snprintf(sb, sizeof(sb), "STRENGTH: %s", word);
    t.setTextColor(col, C_PANEL);
    t.drawString(sb, cx, cardY + 68, 2);
  };

  auto drawAll = [&]() {
    ui.paintBackground();
    ui.header("PASSWORD", true);
    ui.footer("TAP = NEW   CHIPS = OPTIONS   BOOT = BACK");
    drawLenRow();
    drawModeRow();
    drawScreen();
  };
  ui.screensaverReset();
  makePass();
  drawAll();

  bool wasDown = false;
  int tapX = 0, tapY = 0;
  for (;;) {
    if (ssActive(ui)) continue;
    if (ssJustWoke(ui)) {
      drawAll();
      wasDown = false;
      continue;
    }
    if (ui.exitRequested(false)) {
      ui.settleExit();
      return;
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
      x = tapX;
      y = tapY;
      if (ui.isBack(x, y)) {
        ui.settleExit();
        return;
      }
      int hit = -1;
      for (int i = 0; i < 4; i++) {
        if (inRect(x, y, m + i * (lenW + gap), lenY, lenW, lenH)) {
          hit = i;
          break;
        }
      }
      if (hit >= 0) {
        if (lenIdx != hit) {
          lenIdx = hit;
          drawLenRow();
        }
      } else {
        for (int i = 0; i < 3; i++) {
          if (inRect(x, y, m + i * (modeW + gap), modeY, modeW, modeH)) {
            hit = i;
            break;
          }
        }
        if (hit >= 0 && preset != hit) {
          preset = hit;
          drawModeRow();
        }
      }
      makePass();
      drawScreen();
    }
    delay(5);
  }
}

}  // namespace fieldapps
