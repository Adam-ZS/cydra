# Cydra v0.3.3: carrier, parity, honesty

## Fixed

- **Deauth flood actually transmits.** A carrier softAP is raised before the
  first frame, so management frames leave through an interface that owns the
  radio instead of being silently dropped by an unassociated station.
- **AP-registry sweep is wired in.** Every learned BSSID gets a broadcast
  deauth plus disassoc every 250 ms, with a 1.5 ms settle after each channel
  change; the screen reports channel, learned APs, and frame count.
- **Portal association is reliable.** Mode 0 keeps a distinct MAC, unicast
  kicks target only the real AP's clients, and the station list is polled
  every 120 ms.
- **Unbounded touch waits removed.** Three waits in `ui.cpp` that could park
  the firmware now use `waitRelease(200)`.
- **Scan errors are reported.** `WIFI_SCAN_FAILED` no longer reads as
  "zero networks".
- **Splash prints the measured panel size**, not a fixed 320x240.
- **Deep sleep wakes on BOOT as well as touch.**
- **SYSTEM intros match their rows**, and THEME reports eighteen palettes.

## Changed

- Home art is a static backpack frame; animation is gone so the SPI bus is
  free for touch sampling.
- `HOME ART` only lists packs that exist on the SD card.
- TOOLS is feature-identical between the personal and public builds: BLE HID
  keyboard, Pong, Reaction, Memory included.
- Public ABOUT line no longer carries personal notes.

## Artifacts

`cydra-cyd28-full.bin` (merge at 0x0) and `cydra-cyd35-full.bin`.
