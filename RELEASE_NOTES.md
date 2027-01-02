# Cydra v0.6.0

![Cydra Field Lens banner](docs/banner.svg)

Cydra v0.6.0 is the input and reliability release. It fixes touch and tap
handling across the device UI, repairs the header X/back target, the Evil
Twin network picker, the BLE SPAM picker, scrolling info screens and the Pass
Test cache, hardens the web dashboard, and replaces the single-scene ocean
screensaver with a rotating six-scene ASCII screensaver on a selectable idle
timeout.

**Authorized testing only.** Use Cydra only on networks and devices you own or
have explicit written permission to assess. Wireless transmission is regulated
differently in every country; you are responsible for following the rules where
you operate.

## Highlights

- **Touch and input reliability.** The XPT2046 driver now clocks conversions
  with IRAM direct-GPIO register writes at a 1 us half-period (about 50 us per
  read) and holds a 400 ms tap latch after release. Modal, picker and detail
  screens moved off the old blocking wait loop onto the shared `UI::waitTap`
  path, which redraws on wake and swallows the wake tap. Games, field apps and
  the SD browser now track press and release edges so taps are not lost to
  latch clears or loop timing.
- **Header X/back.** The back button hit box follows the drawn X rectangle
  plus 6 px of finger slop instead of accepting the whole header band.
  `waitTap`, `exitRequested`, `backTapped` and menus share the same check, so
  X works on every screen that draws it and the header band no longer exits a
  tool by accident. On the `WEB CTRL` dashboard the header draws no X; exit
  with BOOT or STOP.
- **Evil Twin network picker.** Network selection was rebuilt on `waitTap`.
  Row 0 taps register, the scroll arrow bands cover the right edge
  (W-32..W-8), scrolling works on long lists and all four callers use the new
  path. The portal capture rail is now a scrollable, newest-first feed of
  captures and visitor visits with the latest capture pinned in a `NEW PASS`
  card, a page counter and auto-reset to the top on each new capture.
- **BLE SPAM picker.** The device-type picker (`IPHONE`, `ANDROID`,
  `SAMSUNG`, `SWIFTPAIR`, `EVERYTHING`) now uses the shared wait path,
  redraws after wake, starts the selected mode on tap, advances modes on tap
  while running and exits on X.
- **Scrolling info screens.** System Info pages by a vertical swipe of 36 px
  or more, by tapping the page content, or with the right gutter; page dots
  and a footer hint show the two pages. About stays a single page. The
  BLE scan list also processes row and gutter taps correctly again.
- **Rotating ASCII screensaver.** `SYSTEM -> SCREENSAVER` drives the
  screensaver directly on both boards with OFF (default), 30 seconds, 1 minute
  and 3 minutes stored in `cydset/idle`; the legacy 10 s idle dimmer was
  retired. When the timeout elapses the panel enters a dimmed rotating ASCII
  gallery with six animated scenes (ocean, party parrot, matrix rain, warp
  starfield, spinning donut, walking turtle). A new random scene that never
  repeats the current one starts every 15 s with no clock; the backlight is
  capped at 36, and the first tap or BOOT restores the exact pre-screensaver
  brightness and is swallowed.
- **Pass Test cache.** Pass Test now shares one key list between the device
  and the dashboard and stores per-pair results in `cydpasstest/tft` and
  `cydpasstest/web` as bounded `M`/`H` tokens. Both surfaces read the merged
  cache without clobbering each other, skipped pairs are counted and shown,
  cache clear works from both surfaces, and clearing captured logins forgets
  hits. This fixes stale single-string fail caches that skipped open networks
  or let one surface overwrite the other.
- **Web dashboard hardening.** Credential values escape CR and LF (and decode
  them back), portal login password posts accept only printable characters,
  `/api/pass` reports a failed NVS write, WPS copies SSIDs up to the 32-byte
  field limit and checks config errors, and `FastWebServer` frees request
  buffers in its destructor and `close()`. Pairing now uses a per-client
  lockout table: 8 wrong codes from one client cost 30 s, then 60, 120, 240,
  480 and 900 s (15 min cap). The pair code is not rotated, the correct code
  always works and resets that client, and other clients are unaffected.
- **Stability and performance.** Wait loops no longer sample touch on every
  tick, the ocean screensaver redraws only dirty regions with
  `startWrite`/`endWrite`, the Arduino loop task stack is raised to 12 KB for
  portal and HTTP work, and client sniffer and association flags use critical
  sections plus an atomic pending flag. The shared `platformio.ini` base
  environment keeps panel flags isolated per board.
- **Documentation and tests.** Added the host-side rotation test
  `tools/test_screensaver_rot.cpp` (15 s boundary, wrap-safe timing, phase
  anchoring, seeding, no-repeat scene picker and printable ASCII scene check).
  Architecture, FAQ, hardware, testing and security docs were updated for the
  current behavior, including BLE SPAM mode names, SD preview limits, SD
  mount failure text and the Field Lens README banner.

## Feature list

### Wireless assessment
- **Evil Portal:** `CAPTIVE CLONE`, `DEAUTH CLONE`, `NEW SSID + PAGE`.
  Full clone for non-hidden targets, hidden typed-name target support, WPA2
  saved-key default and typed-key option, open fallback, provider-styled
  Google / Instagram / Facebook / Microsoft / Apple / Email social pages for
  `NEW SSID + PAGE`, router-update captive pages for clones, per-visitor
  capture completion, Arabic-localized prompt for non-ASCII SSIDs.
- **Beacon and frame tools:** iOS-friendly `BEACON SPAM` with five name sets,
  `DEAUTH FLOOD`, `TARGET DEAUTH`, `AUTH FLOOD`, `PROBE FLOOD`, unicast kicks
  with rotating reasons, random MAC/SSID probe frames with live DS channel
  and little-endian sequence fields.
- **Survey and recon:** `WI-FI SCAN` blocking 2.4 GHz sweep with row detail
  overlay, `PROBE SNIFF`, `CHANNEL MAP`, `DEAUTH IDS`, `OPEN WIFI`,
  `WPS SCAN`, `WPS CAPTURE` with M1-M8 rail and registrar public key, and
  `PASS TEST` with shared per-pair cache and `SAVED CREDS`.

### Dashboard (`CYDRA-CONTROL`, port 8080)
- Mobile tab layout, live status strip (mode, channel, frames), 13-channel
  bars, scan/select target, active radio tests, portal styles 0-4, Pass Test
  (12 keys), WPS scan/capture, Saved Credentials, SD file browser/preview/
  download, session marker, brightness, hotspot password, Snake and screen FX.
- Pairing on every `/api/*` route, per-client exponential lockout (30 s up to
  15 min) without code rotation, a valid code always accepted, bounded HTTP
  request/response handling.

### Device extras and tools
- `FIELD APPS`: `STOPWATCH`, `TIMER`, `DICE`, `PASSWORD GEN`.
- `GAMES`: `SNAKE`, `ORBIT`, `MATRIX`, `PONG`, `REACTION`, `MEMORY`,
  `HIGH SCORES`.
- `TOOLS`: `SD CARD` with on-device rename/delete/new folder/info, BLE scan
  with device detail, `BLE SPAM` (`IPHONE` / `ANDROID` / `SAMSUNG` /
  `SWIFTPAIR` / `EVERYTHING`), `BLE KEYS` HID keyboard with shift/caps layer,
  display and touch tests.
- `SYSTEM`: two-page `SYSTEM INFO`, `ABOUT`, `THEME` (20 themes), `BRIGHTNESS`,
  `WEB CTRL`, `WEB PASS`, `SCREENSAVER` (OFF / 30 s / 1 min / 3 min),
  `AUTO-BRIGHT`, `STATUS LED`, `DEEP SLEEP`, `REBOOT`.
- `BLE`: scan, advertising stress test, HID keyboard. No BLE deauth, GATT
  sniffing or jamming.

## Upgrade and install

- **PlatformIO (recommended):**
  ```bash
  pio run -e cyd28 -t upload   # 2.8" ESP32-2432S028R
  pio run -e cyd35 -t upload   # 3.5" ESP32-3248S035
  ```
  An app-only upload keeps NVS settings (calibration, theme, brightness,
  screensaver, LED/auto-bright, scores, saved credentials, hotspot password).
- **Prebuilt merged images:** download `cydra-cyd28-full.bin` or
  `cydra-cyd35-full.bin` from the
  [Releases page](https://github.com/Adam-ZS/cydra/releases/latest) and flash
  at offset `0x0` with `esptool.py`:
  - `cydra-cyd28-full.bin` for the 2.8" board
  - `cydra-cyd35-full.bin` for the 3.5" board
  A merged image replaces bootloader and partition table; back up anything on
  the board first and never cross-flash the panel images.
- **Clean state:** `esptool.py --chip esp32 --port PORT erase_flash` wipes NVS
  (calibration, theme, password, saved credentials, scores) before reflashing.
- **After upgrading:** existing theme indices 0-19 and saved NVS keys are
  preserved. Pass Test cache keys changed to per-surface per-pair tokens under
  `cydpasstest/tft` and `cydpasstest/web`; the old `cydpasstest/fail` string is
  ignored and can be cleared from the Pass Test screen. The screensaver
  defaults to OFF until a timeout is selected in `SYSTEM -> SCREENSAVER`. If
  you use the dashboard, change the default `cydra123` hotspot password from
  `SYSTEM -> WEB PASS` before using it around other people.
- **Checksums:** verify downloaded images against the attached `SHA256SUMS`
  asset (`sha256sum -c SHA256SUMS`) before flashing.

## Known limitations

- **2.4 GHz only:** the ESP32 radio covers 802.11 b/g/n channels 1-13. 5 GHz
  networks are never visible or joinable.
- **WPA3 / PMF:** clients using 802.11w (PMF) may ignore deauthentication and
  disassociation frames. WPA3/SAE-only networks, transition-mode quirks, and
  clients that roam or reconnect instantly can limit deauth effects. Auth and
  probe floods are load/behavior tests, not reliable disconnects.
- **Clone behavior depends on the target radio and clients:** the exact-BSSID
  clone requires the ESP32 radio to accept and verify the target MAC; if not,
  the clone aborts and restores the control AP. Saved-profile conflicts,
  randomized/private MACs, VPNs and iOS/Android captive-sheet timing still
  vary by device; some phones need a manual browser open.
- **Hardware scope:** RGB status LED (GPIO 4/16/17) and LDR auto-brightness
  (GPIO 34) are compiled only for the confirmed 2.8" CYD (`CYD_HAS_RGB_LED` /
  `CYD_HAS_LDR`). They are inactive on the 3.5" build, which has different
  wiring. Clone-a-CYD boards with different pinouts are unsupported without
  new build flags.
- **WPS:** many modern APs disable WPS or reject registrar handshakes. PIN
  recovery is offline with `pixiewps` using fields shown on screen only.
- **SD cards:** FAT32, 32 GB or less. The dashboard SD browser checks the
  first and last 4 KB for binary content, previews only the last ~4 KB of
  larger text files and downloads files over the local hotspot; it is not a
  general-purpose file server.
- **Dashboard security model:** plain HTTP on the local hotspot with a 4-digit
  pair code is not multi-factor authentication. Change the default AP password
  and only use the dashboard on your own equipment.
- **No hardware-in-the-loop CI:** builds are verified; every RF, touch, panel
  and phone interaction is environment-dependent. Test on your own board and
  report what you observe.

## Verification

CI builds both `cyd28` and `cyd35` environments cleanly on pushes and pull
requests. The host rotation test can be run with:

```bash
g++ -std=gnu++11 -I firmware/cydra tools/test_screensaver_rot.cpp -o /tmp/ss_rot_test
/tmp/ss_rot_test firmware/cydra/ss_scenes.h
```

The builds and host test do not exercise radio, display, touch, SD or BLE
hardware. Treat features as verified only on the board and firmware you
tested; report the board, environment, flash method and results
(hardware-verified, untested, or failed) when opening an issue or pull
request. Security issues in Cydra itself should be reported privately as
described in [SECURITY.md](SECURITY.md).

## Documentation and assets

- [README.md](README.md): overview, quick start, tool guide, dashboard guide.
- [CHANGELOG.md](CHANGELOG.md): full version history, including this release.
- [docs/FAQ.md](docs/FAQ.md): common questions on pairing, portals, beacons,
  SD, field apps, board extras and troubleshooting.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and
  [docs/HARDWARE.md](docs/HARDWARE.md): module map, NVS layout, pinout and
  hardware caveats.
- [docs/TESTING.md](docs/TESTING.md): build matrix, static checks, hardware
  test matrix and the host screensaver rotation test.
- [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md):
  contribution rules and private vulnerability reporting.
- Artwork: `docs/banner.svg` (above), `docs/banner.png`,
  `docs/dashboard-mockup.svg`, `docs/device-trio.png`,
  `docs/theme_gallery.svg`, `docs/evil-twin-flow.svg`, `docs/workflow.svg`,
  `docs/architecture.svg`. Theme previews: `docs/theme_preview_dolphin.svg`
  and `docs/theme_preview_shark.svg`.
