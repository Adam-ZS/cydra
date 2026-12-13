# Cydra v0.3.8

Portal reliability, steering and storage.

## Highlights
- Probe learning is disabled while the portal runs, so kicks only hit clients
  associated with the target AP. Deauth + Clone now kicks too.
- Twin name uses a visible `_` suffix applied before the AP starts; the panel
  shows the same name the radio broadcasts.
- Portal screen stops on any tap; header X and BOOT still work.
- Snake: continuous drag steering, dominant-axis gating, 110 ms cooldown.
- SD browser: mount retries, append logs, paged text viewer, binary guard.
- Dark-mode captive pages, safe-area padding, keyboard hint.
- Dead panel HTML / branding header removed; BLE init guarded.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.
