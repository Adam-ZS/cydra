# Cydra v0.3.7

Portal reliability and SD work.

## Highlights
- Distinct-BSSID evil portal (mode 0) with trailing-space twin; clone-BSSID only
  in the dedicated clone mode.
- Learned-client unicast kicker: 120 ms association poll, 2.5 s quiet per join,
  broadcast fallback only while the AP is empty.
- iOS captive sheet recovery and post-capture success probes.
- SD browser: 10/4/1 MHz mount, append logs, paged text viewer, binary guard.
- Hidden-SSID badge, password counter overlap fix, guarded BLE init.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.
