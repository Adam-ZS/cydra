<p align="center">
  <a href="https://github.com/Adam-ZS/cydra"><img src="docs/assets/banner.svg" alt="Cydra banner: pocket 2.4 GHz wireless assessment console for the ESP32 Cheap Yellow Display" width="100%"></a>
</p>

<h1 align="center">Cydra</h1>

<p align="center">
  <strong>Pocket 2.4 GHz wireless assessment console for the ESP32 Cheap Yellow Display.</strong>
</p>

<p align="center">
  <a href="CHANGELOG.md"><img src="https://img.shields.io/badge/version-v0.6.0-35E07A?style=flat-square" alt="Version v0.6.0"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-F5A623?style=flat-square" alt="MIT license"></a>
  <a href="https://github.com/Adam-ZS/cydra/actions/workflows/ci.yml"><img src="https://img.shields.io/badge/CI-cyd28%20%2B%20cyd35-22B8CF?style=flat-square&amp;logo=githubactions&amp;logoColor=white" alt="CI builds cyd28 and cyd35"></a>
  <img src="https://img.shields.io/badge/board-ESP32%20CYD%202.8%20%2B%203.5-35E07A?style=flat-square&amp;logo=espressif&amp;logoColor=white" alt="Board: ESP32 CYD 2.8 and 3.5">
  <img src="https://img.shields.io/badge/radio-2.4%20GHz%20Wi--Fi%20%2B%20BLE-22B8CF?style=flat-square" alt="2.4 GHz Wi-Fi and BLE">
</p>

> [!WARNING]
> **Authorized testing only.** Use Cydra only on networks and devices you own or have explicit written permission to assess. Wireless transmission is regulated differently in every country; you are responsible for following local rules. Educational use only, no warranty.

## Overview

Cydra turns an ESP32 Cheap Yellow Display (CYD) into a self-contained 2.4 GHz wireless assessment console. It combines a touch-first terminal-style UI, 16 entries in the `WI-FI / TOUCH` menu (14 radio tools plus `CALIBRATE` and `TOUCH READ`), a full-clone Evil Portal workflow with a router-update captive page, Pass Test, WPS survey and capture, BLE scan and advertising tests, a BLE HID keyboard, four field apps, six games with a high-score board, 20 full-skin themes, an on-device SD manager and a mobile-first phone dashboard served from the board's own hotspot. Everything runs on the board: no laptop, no cloud account, no telemetry, no external service.

- **No companion app.** Tool logic, captive DNS and HTTP portal, credential store and dashboard all live in firmware. A phone, when used, is only a browser on the board's private hotspot.
- **Two panels, one codebase.** `cyd28` targets the 2.8-inch ILI9341 board (320x240 landscape); `cyd35` targets the 3.5-inch ST7796 board (480x320 landscape).
- **Local storage only.** Settings, scores and saved logins stay in NVS. The microSD card gets a file manager and a `/cyd-log.txt` session marker, never credential values.
- **Touch-first with a hard exit.** Large menu rows, explainer cards before tools, a full-width header X that acts as back on tool screens, and BOOT that always exits.
- **Hardware aware.** Onboard RGB status LED and LDR auto-brightness on the confirmed 2.8-inch CYD, plus a dimmed rotating ASCII art screensaver with a selectable idle timeout on both boards.
- **Open and readable.** One Arduino sketch split into focused modules, MIT licensed, with architecture, hardware, testing and FAQ docs in the repository.

## Videos

<div align="center">

https://github.com/user-attachments/assets/2452c58a-8e30-4db6-8f1e-99e10ba6bb7e

</div>

## Screenshots and visuals

<p align="center">
  <img src="docs/assets/feature-grid.svg" alt="Cydra feature grid: 16 tools, Evil Portal, BLE toolkit, 20 themes, phone dashboard, arcade, SD and NVS storage" width="100%">
</p>

<p align="center"><sub><strong>Feature grid.</strong> 16 tools, Evil Portal, BLE toolkit, 20 themes, phone dashboard, arcade and local storage.</sub></p>

<p align="center">
  <img src="docs/assets/portal-flow.svg" alt="Cydra Evil Portal flow: deauth, clone open or WPA2 portal, captive popup on phone, capture saved to the rail and NVS" width="100%">
</p>

<p align="center"><sub><strong>Evil Portal flow.</strong> Target selection, full clone, router-update captive page and captured login entry in the live rail and NVS.</sub></p>

<p align="center">
  <img src="docs/assets/web-dashboard.svg" alt="Cydra phone dashboard mockup with live status strip and Scan, Attack, Portal, Tools and Device tabs" width="86%">
</p>

<p align="center"><sub><strong>Phone dashboard.</strong> Mobile-first <code>CYDRA-CONTROL</code> console on port 8080 with a live status strip and five tabs.</sub></p>

<p align="center">
  <img src="docs/assets/theme-gallery.svg" alt="Cydra 20-theme gallery showing full-skin palettes, patterns, surfaces and mascots sampled from firmware theme.cpp" width="96%">
</p>

<p align="center"><sub><strong>Theme gallery.</strong> All 20 full-skin themes, including Dolphin and Shark, sampled from <code>firmware/cydra/theme.cpp</code>.</sub></p>

<p align="center">
  <img src="docs/assets/hardware-pinout.svg" alt="Cydra hardware pinout: ESP32 CYD board map and tables for display HSPI, XPT2046 touch, microSD VSPI, BOOT, RGB LED, LDR and backlight" width="100%">
</p>

<p align="center"><sub><strong>Hardware pinout.</strong> Board map and pin tables for the display HSPI bus, XPT2046 touch, microSD VSPI slot, BOOT, RGB status LED, LDR and backlight.</sub></p>

## What's new in v0.6.0

**The input and reliability release.** v0.6.0 rebuilds touch and tap handling across every screen, fixes the header X/back hit box, the Evil Twin network picker, the BLE spam picker, scrolling info screens and the Pass Test cache, hardens the web dashboard, and upgrades the screensaver to a rotating six-scene ASCII gallery on a selectable idle timeout. Full notes: [CHANGELOG.md](CHANGELOG.md) and [RELEASE_NOTES.md](RELEASE_NOTES.md).

- **Touch and navigation:** 1 us IRAM direct-GPIO XPT2046 reads with a 400 ms tap latch, a shared `waitTap` path for modal and picker screens, fixed tap handling in games and field apps, the exact header X/back hit box with 6 px slop, and no unintended header-band exits.
- **Pickers and scrolling:** Evil Twin network selection rebuilt on `waitTap` (row 0 taps, arrow bands, scrolling), the BLE SPAM picker fixed and redrawn on wake (`IPHONE`, `ANDROID`, `SAMSUNG`, `SWIFTPAIR`, `EVERYTHING`), System Info paging by swipe or content tap with page dots, and a scrollable portal capture rail with a pinned `NEW PASS` card.
- **Screensaver:** `SYSTEM -> SCREENSAVER` sets the idle timeout (OFF by default, 30 s, 1 min, 3 min); when it elapses the panel enters a dimmed rotating ASCII screensaver (ocean, party parrot, matrix rain, warp starfield, spinning donut, walking turtle; a new random scene every 15 s) with the backlight capped at 36. The first tap or BOOT wakes it, restores exact brightness and is swallowed.
- **Pass Test and radio:** shared Pass Test key list with a per-pair result cache stored per surface (`cydpasstest/tft` and `cydpasstest/web`) and merged on read, skip counters, cache clear and forget-hits actions; sniffer and association state protected by critical sections; improves BLE scan tap responsiveness and portal capture ordering.
- **Web dashboard hardening:** CR/LF credential escaping, printable-only portal passwords, failed NVS write reporting, 32-byte WPS SSID handling, `FastWebServer` destructor/close buffer cleanup, and per-client pairing lockout (8 failures from one client trigger 30 s up to 900 s; the pair code is not rotated and the correct code always works).
- **Build and docs:** shared `[env]` base flags in `platformio.ini`, refreshed architecture, FAQ, hardware, testing and security docs, a host-side screensaver rotation test in `tools/test_screensaver_rot.cpp`, and the Field Lens banner restored.

## Quick start

### Requirements

- **Board:** ESP32-2432S028R (2.8-inch CYD, PlatformIO env `cyd28`, ILI9341, 320x240) or ESP32-3248S035 (3.5-inch CYD, env `cyd35`, ST7796, 480x320).
- **Build:** PlatformIO Core and Python 3. PlatformIO is the supported build path; libraries are pinned to `TFT_eSPI 2.5.43` and `NimBLE-Arduino 1.4.3`.
- **Hardware:** a USB data cable (some cables are charge-only), the USB serial driver for your board (CP210x or CH340) and an optional FAT32 microSD card of 32 GB or less.
- **Runtime:** 2.4 GHz Wi-Fi and BLE only; the radio has no 5 GHz support.

### Build and flash

```bash
git clone https://github.com/Adam-ZS/cydra.git
cd cydra

# 2.8-inch CYD
pio run -e cyd28
pio run -e cyd28 -t upload

# 3.5-inch CYD
pio run -e cyd35
pio run -e cyd35 -t upload

# Serial log at 115200 baud
pio device monitor
```

- Add `--upload-port /dev/ttyUSB0` (or `COMx` on Windows) to select a port.
- No `pio` on PATH: use the PlatformIO virtualenv binary, for example `.venv/bin/pio`.
- Plain `pio run` builds only the default `cyd28` environment (`platformio.ini`); `pio run -e cyd28 -e cyd35` builds both. CI builds both in [`.github/workflows/ci.yml`](.github/workflows/ci.yml).
- Arduino IDE: use the PlatformIO pins (`espressif32@6.9.0`, `TFT_eSPI 2.5.43`, `NimBLE-Arduino 1.4.3`), open `firmware/cydra/cydra.ino` for **ESP32 Dev Module**, mirror the `-D` flags from `platformio.ini` into TFT_eSPI's `User_Setup.h`, select partition scheme **Huge APP (3MB No OTA/1MB SPIFFS)** (`huge_app.csv`) and add the `-Wl,--allow-multiple-definition` linker flag (required for the raw-frame sanity-check override). PlatformIO is the only fully supported build path.

### Release binaries

Each release publishes merged full-flash images for both panels and a checksum file on [GitHub Releases](https://github.com/Adam-ZS/cydra/releases/tag/v0.6.0):

| Asset | Board | Link |
| --- | --- | --- |
| `cydra-cyd28-full.bin` | 2.8-inch CYD (ILI9341) | [Download](https://github.com/Adam-ZS/cydra/releases/download/v0.6.0/cydra-cyd28-full.bin) |
| `cydra-cyd35-full.bin` | 3.5-inch CYD (ST7796) | [Download](https://github.com/Adam-ZS/cydra/releases/download/v0.6.0/cydra-cyd35-full.bin) |
| `SHA256SUMS` | Both images | [Download](https://github.com/Adam-ZS/cydra/releases/download/v0.6.0/SHA256SUMS) |

Flash the image that matches your panel at offset `0x0`:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd28-full.bin
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd35-full.bin
```

Use the image that matches your panel. A full image replaces the bootloader and partition table, so back up anything stored on the board first; flashing the wrong panel image can leave the display dark or distorted. To verify a download, compare its hash with `SHA256SUMS` before flashing.

### First boot and controls

1. **Power on.** The splash runs a boot self-test for panel size, touch calibration, heap, PSRAM and flash, then lands on the home grid with four tiles: `WI-FI`, `BLE`, `TOOLS` and `SYSTEM`.
2. **Calibrate if asked.** On first boot, or whenever BOOT is held through the splash, the touch wizard opens: tap each corner crosshair, then finish the fast tap battery. The mapping is stored in NVS and survives a reflash.
3. **Navigate.** Tap a tile or row to open it; Wi-Fi and System entries first show a short explainer card. The header X or BOOT goes back, and BOOT always exits. Long-press a Wi-Fi or BLE scan row for a detail overlay.
4. **Start the phone dashboard (optional).** `SYSTEM -> WEB CTRL` raises the `CYDRA-CONTROL` hotspot and shows a 4-digit pair code. Join the hotspot with password `cydra123` and open `http://192.168.4.1:8080`.

`SYSTEM -> SCREENSAVER` sets the idle timeout (OFF, 30 s, 1 min, 3 min; default OFF). When it elapses without touch, the panel enters a dimmed rotating ASCII art screensaver (six scenes: ocean, parrot, matrix, stars, donut, turtle; a new random scene every 15 s) with the backlight capped at 36; the first tap or BOOT wakes it, restores brightness and is swallowed.

| Action | Result |
| --- | --- |
| Tap the header X or anywhere on the top strip | Back one level; works inside tools and games |
| Press BOOT | Back / skip / stop / exit; cancels the deep sleep countdown |
| Hold BOOT through the boot splash | Force the touch calibration wizard |
| Long-press a scan row | Wi-Fi or BLE detail overlay |
| Long-press an SD row or empty space | SD action sheet (`INFO`, `RENAME`, `DELETE`, `NEW FOLDER`) |
| Drag a list vertically | Scroll; tap the right gutter to page on paged lists |
| Leave the device idle | Dimmed rotating ASCII art screensaver (new random scene every 15 s) after the timeout selected in `SYSTEM -> SCREENSAVER` (OFF by default; 30 s, 1 min or 3 min); first tap or BOOT wakes it, restores brightness and is swallowed |

> **Default hotspot password is `cydra123`.** Change it from `SYSTEM -> WEB PASS` before using the dashboard around other people. The new password must be 8 to 10 printable characters with no spaces and takes effect after a reboot. The 4-digit pair code is regenerated each time `WEB CTRL` opens; every `/api/*` call requires it, and repeated wrong codes from one client trigger a per-client lockout without changing the code.

## Toolkit summary

Menus follow on-device order: `WI-FI / TOUCH` (16 entries), `BLUETOOTH` (`BLE SCAN`, `BLE SPAM`), `TOOLS` (9 entries including games, field apps, SD card, BLE keys and diagnostics) and `SYSTEM` (11 entries). Every tool exits on the header X or BOOT.

| Area | Modules | Highlights |
| --- | --- | --- |
| **Evil Portal** | `CAPTIVE CLONE`, `DEAUTH CLONE`, `NEW SSID + PAGE` | Exact SSID and BSSID full clone; WPA2 saved or typed key with open fallback; router-update captive page; six provider login pages for `NEW SSID + PAGE` (`GOOGLE`, `INSTAGRAM`, `FACEBOOK`, `MICROSOFT`, `APPLE`, `EMAIL`). |
| **Deauth and beacons** | `DEAUTH FLOOD`, `TARGET DEAUTH`, `BEACON SPAM` | Unicast-first deauth with rotating reason codes; iOS-friendly beacon engine with `NAME SET`, WPA2 RSN IE and stable hashed BSSIDs. |
| **Load tests** | `AUTH FLOOD`, `PROBE FLOOD` | Rotating random MACs; auth flood pins an AP channel, probe flood hops from channel 6 with fresh random SSIDs. |
| **Wi-Fi survey** | `WI-FI SCAN`, `PROBE SNIFF`, `CHANNEL MAP`, `DEAUTH IDS`, `OPEN WIFI` | Blocking 2.4 GHz sweep with detail overlay, client probe collection, 13-channel density bars, live deauth monitor and open-AP join check. |
| **Pass Test and WPS** | `PASS TEST`, `SAVED CREDS`, `WPS SCAN`, `WPS CAPTURE` | Shared failed-BSSID cache, NVS credential log, WPS survey and on-screen EAPOL fields for offline `pixiewps` on a PC. |
| **BLE toolkit** | `BLE SCAN`, `BLE SPAM`, `BLE KEYS` | Passive advertising scan, `BLE SPAM` picker for `IPHONE`, `ANDROID`, `SAMSUNG`, `SWIFTPAIR` and `EVERYTHING` rotating payloads with tap-to-next-mode, and a HID keyboard advertising as `CYDRA KEYS`. No BLE deauth, jamming or GATT sniffing. |
| **Field apps and games** | `STOPWATCH`, `TIMER`, `DICE`, `PASSWORD GEN`; `SNAKE`, `ORBIT`, `MATRIX`, `PONG`, `REACTION`, `MEMORY`, `HIGH SCORES` | Local utilities under `TOOLS -> FIELD APPS`, six games with swipe, drag and tap controls, and saved best scores in NVS. |
| **Storage and diagnostics** | `SD CARD`, `COLOR TEST`, `SMILEY TEST`, `CALIBRATE`, `TOUCH READ`, `SYSTEM INFO`, `ABOUT` | FAT32 browser with `INFO`, `RENAME`, `DELETE` and `NEW FOLDER`; touch and display diagnostics; two-page system info. |

**Behavior notes:** clients using 802.11w (PMF) may ignore deauth and disassoc frames, and auth and probe floods are load tests that rarely disconnect anyone reliably. WPS PIN recovery is an offline step because the ESP32 SDK has no registrar API, and many modern APs disable WPS or reject handshakes. Captured credential values stay on the board: there is no cloud or telemetry upload, the SD card and `/cyd-log.txt` never receive them, and default builds do not print them to serial; they are visible on the device and through the local pair-gated dashboard over plain HTTP.

## Phone dashboard

`SYSTEM -> WEB CTRL` turns the CYD into an access point named `CYDRA-CONTROL` (channel 6, up to 8 stations) with an HTTP server on port 8080. Join it with the hotspot password (default `cydra123`), open `http://192.168.4.1:8080` and enter the 4-digit pair code shown on the device. The HTML page is served on the local hotspot without pairing; every API call and action requires the pair code, and nothing leaves the local hotspot.

| Tab | What it does |
| --- | --- |
| **Scan** | `Scan Wi-Fi`, network list with `2.4G chN` and RSSI, selected-network card with `Fake login page` and `Kick devices` shortcuts. |
| **Attack** | `Kick all devices` (deauth on channels 1 to 13), `Auth flood`, `Probe flood` and `Fake Wi-Fi names` (beacon engine). One test runs at a time. |
| **Portal** | Target card, `Page style` picker (styles 0 to 4), optional WPA2 passphrase for style 4, start/stop, visitor list with IP and OS, and `Captured logins` with `Show` and `Clear all`. |
| **Tools** | `Password test` (12-key sweep with shared fail cache), `WPS test`, `Listen` (probe sniff, channel map, deauth watch, 13-channel bars), `SD card` browser and `Fun` screen effects plus canvas Snake. |
| **Device** | Hotspot name, password and pair code, firmware version and uptime, live counters, brightness slider (24 to 255), `Change hotspot password` and `Restart device`. |

**Pairing and security.** Every `/api/*` route requires the 4-digit pair code shown on the CYD (query argument `k` or header `X-Pair`); missing or wrong codes return `403`. Eight wrong tries from one client trigger a per-client exponential lockout from 30 s up to 900 s; the pair code is not rotated, and the correct code still works and resets that client's failure count. The connection is plain HTTP on the local hotspot with a 4-digit code, not multi-factor authentication, so change the default AP password before using the dashboard around other people.

**SD file browser.** `GET /api/sd` lists folders and files (directories first, 100-entry cap, `more` flag, free and total bytes), `GET /api/sd/file` previews text files (checks the first and last 4 KB for binary content; files larger than 4 KB return only the last ~4 KB, and binary files return a size notice) and `GET /api/sd/raw` downloads a file. All three are pair-gated and reject absolute paths, backslashes, control bytes, `..` segments and paths over 200 characters. `SAVE SESSION MARKER` appends timestamp, firmware version and credential-entry count to `/cyd-log.txt`; credential values stay in NVS.

## Themes

`SYSTEM -> THEME` switches the whole look at runtime and stores the pick in NVS. Every theme carries an explicit 15-colour contrast-checked palette plus a skin descriptor: background pattern, panel and button shape, border ornament, icon glyphs, header, footer and tile chrome, brand tag, layered surface colours and an animated mascot. Indices 0 to 17 keep their original NVS slots, so saved picks survive firmware updates.

| Indices | Themes |
| --- | --- |
| `0` | **Field Lens** (default terminal green with the Cydra lens mark) |
| `1` | **Flipper** (flat Flipper-style row layout) |
| `2` | **Penguin** (card layout with an animated procedural penguin) |
| `3` to `17` | **Default, White, Dark Gray, Red, Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight, Purple, Magenta, Pink** (expanded palette themes with full-skin surfaces and shapes; **White** is the light theme) |
| `18` | **Dolphin** (ocean palette, waves and bubbles, pill shapes, animated procedural dolphin) |
| `19` | **Shark** (deep-sea sonar palette, sonar rings, chamfered corners, animated procedural shark) |

The picker lists Dolphin and Shark first, then the remaining themes as preview cards. Tapping a card live-previews the full UI; `KEEP` applies and saves it, while `CANCEL`, X or BOOT restores the previous look.

## Hardware and pins

| Signal | GPIO | Notes |
| --- | --- | --- |
| TFT MISO / MOSI / SCLK / CS / DC | 12 / 13 / 14 / 15 / 2 | HSPI bus |
| TFT RST | -1 | Tied to board reset; not driven |
| TFT BL | 21 (2.8-inch) / 27 (3.5-inch) | Backlight, PWM via LEDC channel 7 |
| Touch CLK / MOSI / MISO / CS / IRQ | 25 / 32 / 39 / 33 / 36 | XPT2046, bit-banged; IRQ also wakes from deep sleep |
| SD CS / CLK / MOSI / MISO | 5 / 18 / 23 / 19 | VSPI slot, FAT32 |
| RGB status LED | 4 / 16 / 17 | 2.8-inch CYD only; common anode, active low |
| LDR | 34 | 2.8-inch CYD only; auto-brightness input |
| BOOT | 0 | Back / exit, force calibration, wake source |

Both environments set `-DUSE_HSPI_PORT=1` so TFT_eSPI and the microSD slot use separate SPI buses. The CPU runs at 160 MHz; the radio is 2.4 GHz Wi-Fi (802.11 b/g/n, channels 1 to 13) and BLE. RGB status LED and LDR auto-brightness compile only for the confirmed 2.8-inch CYD (`ESP32-2432S028R`) and are inactive on the 3.5-inch build. Full pinout, bus, power and clone-board caveats: [docs/HARDWARE.md](docs/HARDWARE.md).

## Docs

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): module map, boot flow, touch and exit model, radio lifecycle, dashboard API and NVS persistence.
- [docs/HARDWARE.md](docs/HARDWARE.md): supported boards, pin map, buses, power, serial, flashing and hardware caveats.
- [docs/TESTING.md](docs/TESTING.md): build matrix, static checks and manual device test matrix.
- [docs/FAQ.md](docs/FAQ.md): pairing, portals, beacons, SD, field apps, board extras and troubleshooting.
- [CHANGELOG.md](CHANGELOG.md) and [RELEASE_NOTES.md](RELEASE_NOTES.md): full change history and v0.6.0 release notes.
- [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md), [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md), [LICENSE](LICENSE).

Repository links: [GitHub](https://github.com/Adam-ZS/cydra) | [Releases](https://github.com/Adam-ZS/cydra/releases) | [Latest release](https://github.com/Adam-ZS/cydra/releases/latest) | [Issues](https://github.com/Adam-ZS/cydra/issues) | [Actions](https://github.com/Adam-ZS/cydra/actions).

## License

MIT, see [LICENSE](LICENSE).

## Authorized testing only

Cydra is a **wireless assessment and diagnostics tool for authorized penetration testing and security research**. Use it only on networks and devices you own or have explicit, written permission to assess. Do not use it against, surveil, or disrupt networks you do not own. Several tools transmit management or advertising frames, and captive-portal simulations must only be run in a lab or against devices and users who have agreed to the test. Wireless scanning and transmission are regulated differently in every country; you are responsible for knowing and following the rules where you operate.

**Educational use only.** No responsibility is accepted for any misuse, damage, or legal consequences arising from the use of this firmware. No warranty is provided, express or implied.
