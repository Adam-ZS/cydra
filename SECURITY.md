# Security Policy

## Supported versions

| Version | Supported |
| --- | --- |
| 0.4.x | Yes |
| 0.3.x and older | No |

## What Cydra does

Cydra is an authorized-testing toolkit for the ESP32 Cheap Yellow Display. It
runs entirely on the board and includes both passive survey tools and active
wireless testing tools. Use it only on networks and devices you own or have
explicit, written permission to assess.

- **Local network services:** `SYSTEM -> WEB CTRL` starts the
  `CYDRA-CONTROL` access point and a browser dashboard at
  `http://192.168.4.1:8080`. The hotspot is WPA2 with a stored password
  (default `cydra123`; change it from `SYSTEM -> WEB PASS` or the dashboard).
  The dashboard page itself is served to anyone who joins the hotspot, and all
  `/api/*` routes require the 4-digit pair code shown on the device screen.
  Missing or wrong codes return `403`; eight wrong codes in a row lock pairing
  for 30 seconds. The connection is plain HTTP, not TLS, and a 4-digit code is
  not multi-factor authentication. Change the default password before using
  the dashboard around other people.
- **Assessment portals:** Evil Portal modes deliberately raise an access point
  for authorized captive-portal testing. Those APs are open (or use a stored
  key for a clone), and client traffic reaches the board's local HTTP and DNS
  servers by design. Do not leave a portal running around untrusted users or
  outside an authorized assessment.
- **Stored data:** touch calibration and brightness are kept in NVS. The active
  theme, best game scores, hotspot password, and failed-BSSID cache are also in
  NVS. Captured portal credentials and saved-network checks are stored in NVS
  under `cydsavedLogins` (a legacy `cydcreds` log is read as a fallback for
  counting). The live capture rail and visitor tables are kept in RAM for the
  current session. The SD browser and dashboard can append a short field log to
  `/cyd-log.txt`; it contains a timestamp, firmware version, and credential
  count, never credential values.
- **Serial debug:** default builds do not print captured credential values to
  serial. Those debug lines are gated behind `CYD_DEBUG`, which is not set in
  `platformio.ini`.
- **No telemetry:** Cydra does not phone home, upload data, or contact any
  service outside the local network you point it at.

## Reporting a vulnerability

If you find a security issue in Cydra itself, for example a memory-safety bug,
an unexpected network service, a dashboard or JSON injection, a pairing or
authentication bypass, or a way for captured data to escape the device, please
report it privately:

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
