# Cydra v0.3.0 — Look and feel

Cydra 0.3.0 is a whole-interface release. The assessment tools are unchanged;
everything around them got rebuilt: runtime theming, a real back button, touch
that tracks a finger, and lists that scroll.

## Themes

`SYSTEM → THEME` now switches the entire palette on the running device and
remembers the choice in NVS.

- 18 palettes: Field Lens, Flipper, Penguin, Default, White, Dark Gray, Red,
  Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight, Purple,
  Magenta, Pink.
- The picker marks the active theme and opens a preview of real swatches —
  background, panel, text, accent, amber, bad — with their hex values, instead
  of fake sample rows.
- Themes carry layout, not just colour: card rows or a flat Flipper-style list,
  and Flipper/Penguin draw a small character in the header.
- Accent, text and status colours are lifted automatically when they sit too
  close to the background, so light and near-black palettes stay legible.
- The boot splash shows the running version.

## Touch

- Dropped conversions no longer read as a release. The driver bridges gaps
  through the panel's IRQ line for 80 ms, so a drag is a drag and not a series
  of taps.
- Mapped coordinates are EMA-filtered for drags (paddles, swipes); taps still
  use the raw point for accuracy.
- `waitTap` accepts a single clean sample in a 70 ms window instead of demanding
  two, and the "wait for the previous finger to lift" timeout dropped from
  1.5 s to 0.5 s.
- The whole header strip is a back button on every screen that draws the X —
  including floods, sniffers, the portal, the dashboard and every game. Fourteen
  long-running loops that ignored the header now honour it.

## Lists and navigation

- Hold and drag a menu to scroll a row per row-height of travel.
- The right gutter shows a live position bar; the footer shows
  `first-last/total` with `X = BACK`.
- Menu and screen exits no longer depend on a 46×32 corner target.

## System info

`SYSTEM → SYSTEM INFO` now reports flash size, sketch size, free and low-water
heap, uptime, die temperature, reset reason (power-on, software, crash,
watchdog, brownout, deep sleep), SDK version and MAC.

## Fixes

- Theme and brightness entries were wired to each other's handlers after a menu
  reshuffle; both now open what they say.
- The X icon was drawn on many screens but never handled; taps there were
  silently treated as "open" or "scroll".
- BLE keyboard hit-tests used coordinates from the failed release read, so keys
  could land on the wrong character.
- Snapshot and log lines still fit the panel after the new footer text.

## Flashing

Merged images are attached at full flash offsets:

| Board | File | Offset |
| --- | --- | --- |
| ESP32-2432S028R (2.8") | `cydra-cyd28-full.bin` | `0x0` |
| ESP32-3248S035 (3.5") | `cydra-cyd35-full.bin` | `0x0` |

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd28-full.bin
```

Or build from source:

```bash
pio run -e cyd28 -t upload
```

## Notes

- Authorized testing only. Nothing here is a licence to touch networks you do
  not own.
- WPS PIN recovery remains an offline step (`pixiewps`); the ESP32 SDK exposes
  the enrollee side only.
- Credentials stay on the board. The dashboard is unauthenticated on the local
  hotspot by design; set a hotspot password from `SYSTEM → WEB PASS`.
