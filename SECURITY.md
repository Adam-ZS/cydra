# Security Policy

## Supported versions

| Version | Supported |
| --- | --- |
| 0.5.x | Yes |
| 0.4.x and older | No |

## What Cydra does

Cydra is an authorized-testing toolkit for the ESP32 Cheap Yellow Display. It
runs entirely on the board and includes both passive survey tools and active
wireless testing tools. Use it only on networks and devices you own or have
explicit, written permission to assess.

- **Legal and authorized-use scope:** Cydra is intended for penetration
  testers, red teams, security researchers, network administrators and makers
  assessing networks and clients they own or are authorized in writing to
  test. Do not use it to surveil, disrupt or collect data from networks or
  users without permission. Wireless transmission is regulated differently in
  every country; you are responsible for knowing and following local law.
- **Local network services:** `SYSTEM -> WEB CTRL` starts the
  `CYDRA-CONTROL` access point and a browser dashboard at
  `http://192.168.4.1:8080`. The hotspot is WPA2 with a stored password
  (default `cydra123`; change it from `SYSTEM -> WEB PASS` or the dashboard).
  The dashboard page itself is served to anyone who joins the hotspot, and
  every `/api/*` route requires the 4-digit pair code shown on the device
  screen. Missing or wrong codes return `403`; the code is regenerated each
  time `WEB CTRL` opens. After 8 wrong codes in a row from one client, that
  client gets an exponential lockout (30 s, 60 s, 120 s, 240 s, 480 s, capped
  at 15 min); the pair code is not rotated, and the correct code still works
  and resets that client's failure count. The connection is plain HTTP, not
  TLS, and a 4-digit code is not multi-factor authentication. Change the
  default hotspot password before using the dashboard around other people.
- **Assessment portals:** Evil Portal modes deliberately raise an access point
  for authorized captive-portal testing. Those APs are open or use a WPA2 key
  (saved or typed) for a clone, and client traffic reaches the board's local
  HTTP and DNS servers by design. Clone portals serve a router firmware-update
  themed page; `NEW SSID + PAGE` serves provider-styled social login pages.
  These pages are simulation templates for authorized tests only. Do not leave
  a portal running around untrusted users or outside an authorized assessment.
- **Credential storage, local only:** captured portal entries and Pass Test
  matches are stored in NVS under `cydsavedLogins/log` (capped at roughly 3500
  characters; a legacy `cydcreds` log is read only as a count fallback). NVS
  also holds calibration (`cydcal`), brightness, idle/screensaver, auto-bright
  and RGB LED settings (`cydset`), theme (`cydlook`), hotspot password
  (`cydweb/pass`), failed Pass Test BSSIDs (`cydpasstest/fail`) and game bests
  (`cydgame`). The live capture rail and portal visitor tables are RAM-only for
  the current session. Cydra has no cloud account, telemetry, or external
  upload, and never writes credential values to SD or serial in default
  builds; captured values are visible on the device and through the local
  pair-gated dashboard over plain HTTP.
- **SD card:** the device SD browser and the dashboard SD file browser
  (`/api/sd`, `/api/sd/file`, `/api/sd/raw`, pair-gated) read and manage files
  already on the card. `/cyd-log.txt` receives only a session marker:
  timestamp, firmware version and credential-entry count, never credential
  values. The SD browser can rename, delete or create folders on the card; the
  dashboard can preview text and download files. Do not use a card that holds
  unrelated personal data you cannot afford to expose to someone who has the
  device and its pair code.
- **Serial debug:** default builds do not print captured credential values to
  serial. Those debug lines are gated behind `CYD_DEBUG`, which is not set in
  `platformio.ini`.
- **No telemetry:** Cydra does not phone home, upload data, or contact any
  service outside the local network you point it at.

## Hardening in 0.6.x

- Dashboard pairing uses a per-client exponential lockout without pair-code
  rotation; a correct code always works.
- Pair-gated SD endpoints canonicalize relative paths (rejecting absolute
  paths, backslashes, control bytes, `..` segments and overlong paths), cap
  listings at 100 entries, detect binary previews, sanitize download filenames
  and send `nosniff`, `no-store` and `Referrer-Policy: no-referrer` headers.
- Dashboard and portal HTTP parsing buffers complete requests before parsing,
  caps request body size, bounds socket reads and writes with timeouts, and
  drops silent or partial clients so a stalled client cannot freeze the loop.
- Portal forms validate WPA2 passphrase length (8-63 printable characters),
  reject invalid posts without consuming a visitor capture, and never echo the
  submitted password. JSON and HTML output are escaped.
- Captured credential NVS writes are deferred until after the HTTP reply is
  sent; confirmed values are not printed unless `CYD_DEBUG` is defined.

## Reporting a vulnerability

If you find a security issue in Cydra itself, for example a memory-safety bug,
an unexpected network service, a dashboard or JSON injection, a pairing or
authentication bypass, an SD path traversal, or a way for captured data to
escape the device, please report it privately:

- Open a [private security advisory](https://github.com/Adam-ZS/cydra/security/advisories/new), or
- Contact the maintainer through GitHub.

Please include the board variant, firmware version, reproduction steps, and any
serial output, plus enough detail to reproduce the issue. Do not include real
captured third-party credentials, personal data, or data from networks you are
not authorized to test; use test values and your own equipment. Do not open a
public issue for an exploitable bug until a fix is available.

## Out of scope

- Vulnerabilities in third-party libraries (TFT_eSPI, NimBLE-Arduino, ESP-IDF).
  Report those upstream.
- Issues caused by modified firmware or by features added outside this
  repository.
- The security of networks or devices you test with Cydra. Use it only on
  systems you own or have explicit, written permission to test.
- Legal or regulatory questions about wireless testing in your jurisdiction.
