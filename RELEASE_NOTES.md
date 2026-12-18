# Cydra v0.3.10

Clone MAC fixed, auth flood fixed, beacons visible again.

## Highlights
- Twin MAC is set while the radio is off, before the AP starts: no more `_`
  suffix fallback and deauth actually reaches the real AP's clients.
- 32-byte SSIDs preserved (suffix trim only on failure).
- Auth flood uses rawTx (was dead on the AP-only interface).
- Assoc flag gates transmission directly; no broadcast mid-handshake.
- Beacon spam dwells 120 ms per channel with a 1 ms loop delay.
- Mode 1 sends one three-frame burst every 150 ms; unicast budget 8.
- Docs and parity cleaned.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.
