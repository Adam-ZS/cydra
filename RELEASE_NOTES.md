# Cydra v0.3.11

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
