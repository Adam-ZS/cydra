# Security Policy

## Supported versions

| Version | Supported |
| --- | --- |
| 0.1.x | Yes |

## What Cydra does not do

Cydra is a receive-only survey and diagnostics firmware. It does not expose a
network service, accept remote commands, collect credentials, or store personal
data. The only files it writes are a short field log on the SD card, and the only
persistent settings are touch calibration and backlight level in NVS.

## Reporting a vulnerability

If you find a security issue in Cydra itself — for example, a memory-safety bug,
an unexpected network service, or a way for scanned data to be mishandled —
please report it privately:

- Open a [private security advisory](https://github.com/Adam-ZS/cydra/security/advisories/new), or
- Contact the maintainer through GitHub.

Please include the board variant, firmware version, reproduction steps, and any
serial output. Do not open a public issue for an exploitable bug until a fix is
available.

## Out of scope

- Vulnerabilities in third-party libraries (TFT_eSPI, NimBLE-Arduino, ESP-IDF).
  Report those upstream.
- Issues caused by modified firmware or by features added outside this repository.
- Legal or regulatory questions about wireless scanning in your jurisdiction.
