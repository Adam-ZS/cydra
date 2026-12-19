# Cydra v0.3.12

Portal reliability restored, dashboard auth hardened, independent audit fixes.

## Highlights
- **Evil twin flow restored**: `TWIN SSID` picker is back (SAME NAME default
  with own BSSID + trailing space, INVISIBLE, GUEST SUFFIX, CLONE BSSID), and
  `CLONE AUTH` lets you choose OPEN AP (default) or WPA2 with a stored key.
- **Dashboard pairing enforced**: `/api/pass` is POST-only and guarded; all
  gated routes return `403 {"ok":false}` instead of hanging; 8 wrong pair
  codes lock pairing for 30 s.
- **Device WEB PASS**: only 8-10 printable characters, no padding, masked
  confirmation.
- **Audit fixes**: Snake tail growth, Reaction 5 s timeout, Memory BOOT exit,
  BLE TEST redraw + link state refresh, SD viewer offset base, rail clear,
  portal route registration once, WPS SSID bounds, UTF-8-safe SSID trimming,
  brightness floor applied at runtime/save, chevron erase width.
- **Parity + docs**: failed-scan reset, dedicated SD SPI, single-quote HTML
  escape and scan text aligned across personal/public; dead Home Art files and
  docs claims removed.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.

---

## Previous: v0.3.11

Audit hardening for the dashboard, SD logging and themes.

## Highlights
- **PAIR CODE**: the WEB CTRL screen shows a 4-digit code; the dashboard asks
  for it once and sends it as `?k=` (or `X-Pair`). All `/api/*` routes need it.
- **Password check**: hotspot password must be 8-10 printable characters; the
  endpoint accepts GET and POST and returns a clear error otherwise.
- **Clear**: wipes saved credentials, visitors, hits and `/cyd-log.txt`.
- **Save**: appends to `cyd-log.txt`, never overwrites, never writes passwords.
- **SD info**: 64-bit free/total, first 100 files with a truncation flag.
- **Themes/UI**: Pink (#3008 bg) and Dark Gray contrast raised, menu chevron
  trail fixed, stored brightness floor 24, dashboard wraps on small screens.
- **Parity**: personal and public builds share all portal/sniffer/flood code.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.
