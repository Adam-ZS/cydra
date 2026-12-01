# Security Policy

## Supported versions

| Version | Supported |
| --- | --- |
| 0.2.x | Yes |
| 0.1.x | No |

## What Cydra does

Cydra is an authorized-testing toolkit for the ESP32 Cheap Yellow Display. It
runs entirely on the board and includes both passive survey tools and active
wireless testing tools.

- **Network services:** the SYSTEM menu can start a `CYDRA-CONTROL` access point
  with a browser dashboard. The dashboard is unauthenticated on the local
  hotspot by default; change the hotspot password from `SYSTEM → WEB PASS`
  before using it around other people.
- **Stored data:** touch calibration and backlight level are kept in NVS.
  Captured portal credentials and saved-network checks are stored in NVS under
  `cydcreds`. The SD browser can write a short field log to the card.
- **No telemetry:** Cydra does not phone home, upload data, or contact any
  service outside the local network you point it at.

## Reporting a vulnerability

If you find a security issue in Cydra itself — for example, a memory-safety bug,
an unexpected network service, a dashboard injection, or a way for captured data
to escape the device — please report it privately:

- Open a [private security advisory](https://github.com/Adam-ZS/cydra/security/advisories/new), or
- Contact the maintainer through GitHub.

Please include the board variant, firmware version, reproduction steps, and any
serial output. Do not open a public issue for an exploitable bug until a fix is
available.

## Out of scope

- Vulnerabilities in third-party libraries (TFT_eSPI, NimBLE-Arduino, ESP-IDF).
  Report those upstream.
- Issues caused by modified firmware or by features added outside this repository.
- The security of networks or devices you test with Cydra. Use it only on
  systems you own or have explicit, written permission to test.
- Legal or regulatory questions about wireless testing in your jurisdiction.
