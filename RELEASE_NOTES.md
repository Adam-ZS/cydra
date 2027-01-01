# Cydra v0.5.0

![Cydra banner](docs/banner.png)

Cydra v0.5.0 is the field-console release. Evil Twin gains a router-update
captive flow, saved or typed WPA2 keys, repaired DNS/DHCP ordering and deauth
that no longer trips over its own guests. The beacon engine is rebuilt for
modern iOS scanning, the dashboard becomes a mobile-first console with an SD
file browser, and the board picks up status LED, auto-brightness, screensaver,
field apps, touch gestures and high scores.

**Authorized testing only.** Use Cydra only on networks and devices you own or
have explicit written permission to assess. Wireless transmission is regulated
differently in every country; you are responsible for following the rules where
you operate.

## Highlights

- **Evil Twin, finished.** `CAPTIVE CLONE` and `DEAUTH CLONE` build a full clone
  with the exact target SSID and BSSID. A secured target with a saved WPA2 key
  now offers `WPA2 SAVED KEY` first (with `OPEN AP` as fallback); without a
  saved key, `CLONE AUTH` offers `OPEN AP - NO KEY` or `ENTER WPA2 KEY`. The
  dashboard's style 4 accepts a typed passphrase or the saved key and falls
  back to the open full clone. Clone captures now use a router firmware-update
  page ("Firmware Update Required" / "INSTALL UPDATE") with a matching
  "Firmware update complete" success page.
- **DNS/DHCP repaired and deauth continuity hardened.** DNS setup stops the
  DHCP server, writes DNS, sets option 6 and restarts DHCP; portal start aborts
  if the AP IP is still `0.0.0.0`; DNS TTL is 60 s so iOS keeps the captive
  address alive; clone client timeout is 3600 s. Deauth protects phones that are
  joining (600 ms assoc/auth guard, 1.2 s recent-join grace), re-polls the
  station list before every kick, never kicks a guest, and keeps DNS/HTTP and
  STOP taps responsive inside bursts.
- **iOS beacon engine.** `BEACON SPAM` gains a `NAME SET` picker (ALL, ARABIC
  ONLY, ENGLISH ONLY, REALISTIC, RANDOM MIX) over Arabic, English and
  real-world SSID pools. Beacons advertise a WPA2-PSK/CCMP RSN IE, stable
  FNV-1a BSSIDs, 100 TU, rotating TSF and park on channels 6/1/11 for 2.8 s.
  The dashboard beacon engine uses the same RSN/hash scheme and channel
  parking.
- **Mobile dashboard + SD file browser.** The phone dashboard is now a
  bottom-tab layout (Scan, Attack, Portal, Tools, Device) with modals, toasts
  and a brightness slider. A new SD card card browses folders, previews text
  files (first/last 4 KB, binary notice) and downloads files, all behind the
  4-digit pair code and canonical path checks.
- **Board extras.** On the confirmed 2.8" CYD: RGB status LED (GPIO 4/16/17)
  with boot, idle, scan, portal and error patterns, plus LDR auto-brightness
  (GPIO 34) and a `SCREENSAVER` timeout (OFF / 30 s / 1 m / 3 m) that wakes on
  first tap or BOOT. New `FIELD APPS`: Stopwatch, Timer, Dice, Password Gen.
  `GAMES` adds a `HIGH SCORES` board.
- **Touch, UI and themes.** New XPT2046 driver with median filtering, pressure
  gating, jitter hysteresis, release debounce, long-press and swipe helpers,
  plus touch diagnostics. Themes gain layered soft surfaces, shaped chrome,
  animated mascots, a redesigned boot splash and preview cards in the picker.
  Twenty themes keep their saved indices.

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
  `PASS TEST` with shared failed-BSSID cache and `SAVED CREDS`.

### Dashboard (`CYDRA-CONTROL`, port 8080)
- Mobile tab layout, live status strip (mode, channel, frames), 13-channel
  bars, scan/select target, active radio tests, portal styles 0-4, Pass Test
  (12 keys), WPS scan/capture, Saved Credentials, SD file browser/preview/
  download, session marker, brightness, hotspot password, Snake and screen FX.
- Pairing on every `/api/*` route, exponential lockout (30 s up to 15 min)
  with pair-code rotation on lockout, bounded HTTP request/response handling.

### Device extras and tools
- `FIELD APPS`: `STOPWATCH`, `TIMER`, `DICE`, `PASSWORD GEN`.
- `GAMES`: `SNAKE`, `ORBIT`, `MATRIX`, `PONG`, `REACTION`, `MEMORY`,
  `HIGH SCORES`.
- `TOOLS`: `SD CARD` with on-device rename/delete/new folder/info, BLE scan
  with device detail, `BLE SPAM` (APPLE / FASTPAIR / SWIFTPAIR / ALL),
  `BLE KEYS` HID keyboard with shift/caps layer, display and touch tests.
- `SYSTEM`: two-page `SYSTEM INFO`, `ABOUT`, `THEME` (20 themes), `BRIGHTNESS`,
  `WEB CTRL`, `WEB PASS`, `SCREENSAVER`, `AUTO-BRIGHT`, `STATUS LED`,
  `DEEP SLEEP`, `REBOOT`.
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
  preserved. If you use the dashboard, change the default `cydra123` hotspot
  password from `SYSTEM -> WEB PASS` before using it around other people.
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
- **SD cards:** FAT32, 32 GB or less. The dashboard SD browser previews text
  files up to the first and last 4 KB and downloads files over the local
  hotspot; it is not a general-purpose file server.
- **Dashboard security model:** plain HTTP on the local hotspot with a 4-digit
  pair code is not multi-factor authentication. Change the default AP password
  and only use the dashboard on your own equipment.
- **No hardware-in-the-loop CI:** builds are verified; every RF, touch, panel
  and phone interaction is environment-dependent. Test on your own board and
  report what you observe.

## Verification

CI builds both `cyd28` and `cyd35` environments cleanly on pushes and pull
requests. The build check does not exercise radio, display, touch, SD or BLE
hardware. Treat features as verified only on the board and firmware you tested;
report the board, environment, flash method and results (hardware-verified,
untested, or failed) when opening an issue or pull request. Security issues in
Cydra itself should be reported privately as described in
[SECURITY.md](SECURITY.md).

## Documentation and assets

- [README.md](README.md): overview, quick start, tool guide, dashboard guide.
- [CHANGELOG.md](CHANGELOG.md): full version history, including this release.
- [docs/FAQ.md](docs/FAQ.md): common questions on pairing, portals, beacons,
  SD, field apps, board extras and troubleshooting.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and
  [docs/HARDWARE.md](docs/HARDWARE.md): module map, NVS layout, pinout and
  hardware caveats.
- [docs/TESTING.md](docs/TESTING.md): build matrix, static checks, hardware
  test matrix.
- [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md):
  contribution rules and private vulnerability reporting.
- Artwork: `docs/banner.png` (above), `docs/dashboard-mockup.svg`,
  `docs/device-trio.png`, `docs/theme_gallery.svg`,
  `docs/evil-twin-flow.svg`, `docs/workflow.svg`, `docs/architecture.svg`.
  Theme previews: `docs/theme_preview_dolphin.svg` and
  `docs/theme_preview_shark.svg`.
