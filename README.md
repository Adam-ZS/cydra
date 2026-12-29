# Cydra

**A pocket wireless assessment tool for the ESP32 Cheap Yellow Display.**

Cydra turns a 2.8" or 3.5" CYD board into a compact field console for authorized
wireless assessments: a terminal-style UI, 2.4 GHz survey and test tools, WPS
capture, a captive-portal assessment workflow, a phone dashboard, eighteen runtime
themes, touch and display diagnostics, an SD browser, and a small arcade for
the quiet moments.

[![PlatformIO](https://img.shields.io/badge/PlatformIO-ESP32-35E07A?style=flat-square)](https://platformio.org/)
[![Board](https://img.shields.io/badge/board-ESP32--2432S028R%20%2F%20ESP32--3248S035-F5A623?style=flat-square)](#hardware)
[![License](https://img.shields.io/badge/license-MIT-35E07A?style=flat-square)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.3.14-F5A623?style=flat-square)](https://github.com/Adam-ZS/cydra/releases)

![Cydra banner](docs/banner.png)

## What it is

Cydra is hand-rolled firmware for the yellow ESP32 CYD boards, built for
**authorized penetration testing, wireless security assessments, network
administration, and maker work**. Everything runs on the board: no laptop, no
cloud account, no external service.

The interface is a dark terminal theme drawn with TFT_eSPI primitives. Every
icon, tile, and the Cydra lens mark are code. There are no image assets in the
firmware.

> **Authorized testing only.** Use Cydra only on networks and devices you own or
> have explicit, written permission to assess. **Educational use only.** No
> responsibility is accepted for any misuse, damage, or legal consequences
> arising from the use of this firmware. No warranty is provided, express or
> implied. Wireless transmission is regulated differently in every country; you
> are responsible for knowing and following the rules where you operate.

![Cydra screens](docs/device-trio.png)

## What's new in v0.3.14

- **Beacon Spam works again.** Beacons now transmit from the station
  interface; an AP-mode carrier silently dropped injected frames.
- **Evil portal join reliability.** HTTP and DNS start immediately after the
  clone AP (3 s dead-air delay removed), unicast kicks slow to 450 ms, and
  every kick burst re-reads the station list to hold a quiet window for a
  joining phone. Calm start extended to 8 s.
- **PAIR CODE stays on screen.** WEB CTRL's 400 ms live refresh no longer
  wipes the pairing code.
- **Pass Test is thorough.** 1.2 s grace before trusting a failure status,
  3.8 s per key, cached failed BSSIDs are no longer skipped, and tap stops
  the sweep.
- **Snake steering.** 14 px swipes, 90 ms cooldown, touch-dropout tolerance.
- **v0.3.13**: header X exits everywhere, portal listener re-arms after STOP,
  WEB CTRL / Reaction / Memory parity.
- **v0.3.12 recap**: `EVIL PORTAL` restores the `TWIN SSID` picker
  (SAME NAME / INVISIBLE / GUEST SUFFIX / CLONE BSSID) and the `CLONE AUTH`
  choice when a key is known, defaulting to OPEN.
- **Dashboard auth hardened.** `/api/pass` is POST-only and requires the pair
  code; every failed gated request now answers `403 {"ok":false}` instead of
  hanging. Eight wrong codes lock pairing for 30 seconds.
- **Device WEB PASS fixed.** The on-device password screen accepts only 8–10
  printable characters, does not pad short keys, and masks the password on
  screen.
- **Independent audit fixes.** Snake no longer duplicates its tail cell on
  growth, Reaction times out after 5 seconds, Memory lets BOOT exit during
  input, the BLE keyboard TEST button redraws with link status, the SD text
  viewer trims lines from the correct offset, and clearing credentials also
  wipes the in-RAM capture rail.
- **Portal routing.** Captive handler set is registered once per boot; WPS
  SSID extraction is bounds-checked; SSID trimming is UTF-8 safe; HTML
  escaping covers single quotes; public and personal parity restored for
  failed scans, SD SPI and scan tap text.
- **Docs corrected.** Removed the dead Home Art row and files, matched the
  20 px snake swipe threshold and the boot-splash calibration hold, and
  documented only what the code actually does.

## Feature matrix

| Area | Tools |
| --- | --- |
| **2.4 GHz survey** | Wi-Fi scan, probe request survey, channel utilization map, deauthentication monitor |
| **2.4 GHz assessment** | Deauth Flood (target unicast), Beacon Spam, Evil Portal (twin / broadcast / new SSID), Pass Test, WPS Scan, WPS Capture, Auth Flood, Probe Flood |
| **Credential workflow** | Portal capture, Pass Test results, Saved Creds viewer, failed-key cache |
| **Phone dashboard** | `CYDRA-CONTROL` hotspot, scan, active tests, portal, recon, credentials, brightness, reboot |
| **Look and feel** | 18 themes, live swatch preview, card and Flipper list layouts, scroll bars |
| **Touch and display** | Calibration wizard, live touch read, colour test, smiley test, brightness |
| **System** | Chip, flash, sketch, heap and low-water, uptime, die temp, reset reason, SDK, MAC, deep sleep, reboot |
| **Storage** | SD browser, field log |
| **Arcade** | Snake, Orbit, Matrix, Pong, Reaction, Memory |
| **Keyboard** | BLE HID keyboard with an on-screen QWERTY; pairs as `CYDRA KEYS` |

## Tools in detail

### 2.4 GHz survey

- **Wi-Fi scan**: passive scan of 2.4 GHz access points. Shows SSID, channel,
  RSSI, encryption type, and hidden networks, sorted by signal. Tap anywhere
  to rescan.
- **Probe request survey**: collects probe requests from nearby clients:
  MAC, SSID, and RSSI. Hops channels every 150 ms and keeps a rolling list.
- **Channel utilization map**: live frame density for channels 1 to 13. Taller
  bars mean a busier channel. Useful before choosing where to sit.
- **Deauthentication monitor**: counts deauthentication and disassociation
  frames around you and keeps recent events with channel and subtype.

### 2.4 GHz assessment

- **Deauth Flood**: selects an authorized AP, sniffs its channel, and
  sends unicast deauthentication frames to associated clients. Use it to verify
  whether the AP enforces management-frame protection (802.11w) and whether
  clients reconnect as expected. The screen reports frames sent and clients
  seen.
- **Beacon Spam**: generates beacon frames with randomized BSSIDs and a
  rotating list of common SSIDs, hopping channels 1 to 13. Use it to assess
  scanner behavior, client preference, and monitoring coverage under a busy
  beacon environment.
- **Evil Portal** raises a twin AP (or a fresh SSID) and serves the captive
  page. Three portal modes, followed by the `TWIN SSID` picker on twin modes:
  - `CAPTIVE CLONE` raises the twin AP and kicks clients of the real AP by
    unicast, falling back to a short broadcast burst only while nobody is
    joined.
  - `TWIN BROADCAST` uses the same twin AP with a three-frame broadcast kick
    every 150 ms while no guest is joined.
  - `NEW SSID + PAGE` raises an unrelated SSID with a choice of provider
    login pages and sends no deauth.
  Both twin modes then offer `TWIN SSID`:
  - `SAME NAME` (default) uses its own BSSID and adds a trailing space to
    the SSID, so phones holding the real profile can still join the clone.
  - `INVISIBLE` hides the clone SSID while keeping the exact target name.
  - `GUEST SUFFIX` appends `_Guest` to the name.
  - `CLONE BSSID` tries to copy the target BSSID so the scan entry merges;
    if the radio refuses the MAC write it falls back to its own BSSID with a
    trailing `_` suffix.
  When a key for the target SSID is already stored (`SAVED CREDS` or
  `PASS TEST`), `CLONE AUTH` offers `OPEN AP` (default) or `WPA2 (key)`.
  The AP holds a short quiet window after opening and pauses kicks while a
  guest is connected. Captured keys stay on the operator side: the device
  keeps a live four-row rail for the current session only, and the phone
  dashboard lists them under Saved Credentials. Victim-facing portal pages
  never display captured keys.
- **Pass Test**: tries five common keys
  against every visible AP:
  - `12345678`
  - `123456789`
  - `1234567890`
  - `password`
  - `11111111`

  One attempt per key per AP, 1800 ms per attempt. Open APs are tested without a
  key. A failed BSSID is cached in NVS under `cydpasstest` and skipped on the
  next sweep; `CLEAR FAILED` resets that list. A match is written to Saved
  Creds, and the results screen reports the match count and points at that
  screen; long SSIDs scale to fit the panel. Stop at any time with BOOT or a
  tap.
- **WPS survey**: finds access points advertising the WPS vendor information
  element and reports model, manufacturer, and flags.
- **WPS capture**: collects the WPS EAPOL exchange (M1-M8, nonces, registrar
  key) and dumps it to serial for offline analysis. The ESP32 SDK has no
  registrar API, so PIN recovery is an offline `pixiewps` step on a PC.
- **Auth Flood**: sends authentication frames with rotating
  random MACs to measure association-table behavior and client impact.
- **Probe Flood**: sends probe requests for a rotating set of
  common SSIDs to measure client and scanner response under load.

### Credential workflow

- **Saved Creds**: pages through every login recorded by the portal or found
  by `PASS TEST`. Stored in NVS under `cydsavedLogins`; survives a reboot
  until cleared.
- **Failed-key cache**: `PASS TEST` remembers BSSIDs that did not match, so
  repeat sweeps are faster. Clear it from the `PASS TEST` menu.
- **No cloud, no upload**: credentials stay on the board. Export is manual:
  read them from the device screen, or use the serial log.

### Phone dashboard

- Start `CYDRA-CONTROL` from `SYSTEM → WEB CTRL`. Join the hotspot and open
  `http://192.168.4.1:8080`.
- Dashboard sections: scan, active tests, portal, recon, credentials,
  brightness, password, reboot.
- Default hotspot password is `cydra123`. Change it from `SYSTEM → WEB PASS`
  before use around other people; the new password must be 8–10 printable
  characters and takes effect after a reboot. The on-device `SYSTEM → WEB PASS`
  screen enforces the same rule and masks the saved password.
- The dashboard asks for the 4-digit **PAIR CODE** shown on the CYD's `WEB CTRL`
  screen the first time. Every `/api/*` route except `/api/pair` requires it;
  missing or wrong codes return `403 {"ok":false}`, and repeated wrong codes
  lock pairing for 30 seconds. The code is regenerated each time `WEB CTRL`
  is opened.
- The dashboard stays available across the portal's soft-AP switch; rejoin the
  cloned SSID and reopen the panel.

### Touch and display

- **Calibration wizard**: corner targets plus a fast tap battery. The result is
  stored in NVS and survives a reflash. Hold BOOT through the boot splash to force it.
- **Live touch read**: raw and mapped coordinates for validating the panel,
  finding dead zones, or checking edge drift.
- **Smoothed drag**: reads are bridged through the panel's IRQ line for 80 ms
  when a conversion drops out mid-drag, then filtered with an EMA, so paddles
  and swipes track the finger instead of stepping.
- **Header is a button**: the whole top strip returns to the previous screen on
  every screen that shows the X, including games and long-running tests that
  own their loop. BOOT is still the hard exit.
- **Colour test**: full-screen bars for panel tint and dead pixels.
- **Smiley test**: display proof-of-life with a blink animation.
- **Brightness**: dim to full from the touch UI, persisted in NVS under
  `cydset`.

### System

- **System info**: chip model, core count, flash size, free heap, and MAC.
- **Deep sleep**: radios off, backlight off, wake by touch or BOOT.
- **Reboot**: clean restart without unplugging the board.

### Storage

- **SD browser**: pages through the card root, opens folders, and writes
  `/cyd-log.txt` with the firmware version and a short field snapshot.
- **Card support**: FAT32, 32 GB or smaller. Pins: CS 5, CLK 18, MOSI 23,
  MISO 19.

### Arcade

- **Snake**: swipe to steer (registered mid-swipe, not on release),
  tap the header to leave.
- **Orbit**: a small wireframe solar-system toy.
- **Matrix**: falling glyph rain.

### Interface

- 2.8" (240×320) and 3.5" (320×480) panel support.
- Finger-sized menu rows and a 2×2 home grid.
- Hold and drag a list to scroll; the right gutter shows position as a live bar
  and the footer shows `first-last/total`.
- BOOT always means back or skip; the header band is a full-width back button.
- All graphics are drawn in code: the lens mark, tiles, and category icons.
- Boot splash reports panel, touch, NVS and radio checks with a progress bar and
  the running version.

### Themes

`SYSTEM → THEME` switches the whole palette at runtime and stores the pick in
NVS. Each entry previews real swatches (background, panel, text, accent, amber,
bad) with their hex values, and the active theme is marked with `*`.

Eighteen palettes ship: Field Lens, Flipper, Penguin, Default, White, Dark
Gray, Red, Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight,
Purple, Magenta, Pink.

Themes carry a layout flag as well as colours: card rows or a flat Flipper-style
list, and Flipper and Penguin also draw a small character in the header. Accent,
text and status colours are lifted automatically when they would sit too close
to the background, so every theme stays readable.

## Hardware

| Board | Panel | Resolution | Backlight |
| --- | --- | --- | --- |
| ESP32-2432S028R | ILI9341 | 240×320 | GPIO 21 |
| ESP32-3248S035 | ST7796 | 320×480 | GPIO 27 |

Shared pin map:

| Signal | GPIO |
| --- | --- |
| TFT MISO | 12 |
| TFT MOSI | 13 |
| TFT SCLK | 14 |
| TFT CS | 15 |
| TFT DC | 2 |
| TFT RST | -1 |
| Touch CLK | 25 |
| Touch MOSI | 32 |
| Touch MISO | 39 |
| Touch CS | 33 |
| Touch IRQ | 36 |
| BOOT button | 0 |

## Build and flash

PlatformIO is the supported path.

```bash
git clone https://github.com/Adam-ZS/cydra.git
cd cydra

# 2.8" CYD
pio run -e cyd28
pio run -e cyd28 -t upload

# 3.5" CYD
pio run -e cyd35
pio run -e cyd35 -t upload

# serial log
pio device monitor
```

To keep PlatformIO's package cache inside the project:

```bash
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28
```

### Prebuilt firmware

Each release includes a merged image for both panels. Flash at offset `0x0`:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd28-full.bin
```

Use `cydra-cyd35-full.bin` for the 3.5" board. A full image replaces the
bootloader and partition table, so back up anything stored on the board first.

### Arduino IDE

1. Install **TFT_eSPI** and **NimBLE-Arduino** from the Library Manager.
2. The panel is defined by build flags in `platformio.ini`
   (`-DUSER_SETUP_LOADED=1` plus the CYD pin map), so TFT_eSPI's own
   `User_Setup.h` is not used. Pick the matching env or copy the flags.
3. Open `firmware/cydra/cydra.ino`, select **ESP32 Dev Module**, and upload.

## Controls

| Action | Result |
| --- | --- |
| Tap a tile | Open a category |
| Tap a menu row | Open a tool |
| Tap the header X | Back one level |
| BOOT button | Back / skip / exit |
| Hold BOOT through the boot splash | Force touch calibration |
| Swipe on a list | Drag-scroll, one row per row travelled |
| Swipe in Snake | Turn the snake as soon as the finger moves 20 px |

Menus paint an amber frame on touch-down, a second frame on commit, and wait for
the finger to lift before returning, so a slow tap never opens two screens.

## Project layout

```
cydra/
├── firmware/cydra/       # sketch, UI, modules, touch driver, board setup
├── docs/                 # banner, social preview, device screens
├── tools/make_assets.py  # regenerates the README artwork
└── platformio.ini        # cyd28 and cyd35 environments
```

## Intended use

Cydra is a **wireless assessment and diagnostics tool for authorized
penetration testing and security research**. It is intended for penetration
testers, red teams, security researchers, network administrators, and makers who
need a small, readable field device without a laptop.

Use it only on networks and devices you own or have explicit, written permission
to assess. Do not use it against, surveil, or disrupt networks you do not own.
Wireless scanning and transmission are regulated differently in every country;
you are responsible for knowing and following the rules where you operate.

**Educational use only.** No responsibility is accepted for any misuse, damage,
or legal consequences arising from the use of this firmware. No warranty is
provided, express or implied.

## Contributing

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md)
first, and keep changes inside the documented authorized-assessment scope.

## License

MIT, see [LICENSE](LICENSE).
