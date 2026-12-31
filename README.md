<p align="center">
  <img src="docs/assets/banner.svg" alt="Cydra banner: pocket wireless assessment console for the ESP32 Cheap Yellow Display" width="100%">
</p>

<h1 align="center">Cydra</h1>

<p align="center">
  <strong>Pocket 2.4 GHz wireless assessment console for the ESP32 Cheap Yellow Display.</strong><br>
  Touch-first firmware for 2.8-inch and 3.5-inch CYD boards. Survey, test, portal workflow, phone dashboard, field apps and arcade, all on one yellow brick.
</p>

<p align="center">
  <a href="#whats-new-in-v050"><img src="docs/assets/badges.svg" alt="Cydra v0.5.0 badges: authorized testing only, ESP32 CYD 2.8 and 3.5, PlatformIO, MIT license, 16 tools, BLE scan and HID, 20 themes, NVS and microSD, web dashboard on port 8080" width="92%"></a>
</p>

<p align="center">
  <img src="docs/assets/pulse.svg" alt="Cydra link pulse: animated status trace on channel 6, 2.4 GHz, with frames and clients" width="72%">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/ESP32-2.4%20GHz%20only-35E07A?style=for-the-badge&amp;logo=espressif&amp;logoColor=white" alt="ESP32 2.4 GHz only">
  <img src="https://img.shields.io/badge/storage-NVS%20%2B%20microSD-22B8CF?style=for-the-badge" alt="Storage: NVS and microSD">
  <img src="https://img.shields.io/badge/cloud-none-F5A623?style=for-the-badge" alt="No cloud">
  <img src="https://img.shields.io/badge/telemetry-none-FF5D6C?style=for-the-badge" alt="No telemetry">
  <img src="https://img.shields.io/badge/themes-20-35E07A?style=for-the-badge" alt="20 themes">
  <img src="https://img.shields.io/badge/field%20apps-4-22B8CF?style=for-the-badge" alt="4 field apps">
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> &middot;
  <a href="#visual-tour">Visual tour</a> &middot;
  <a href="#feature-matrix">Feature matrix</a> &middot;
  <a href="#toolkit-and-attack-modules">Toolkit</a> &middot;
  <a href="#phone-dashboard">Phone dashboard</a> &middot;
  <a href="#themes">Themes</a> &middot;
  <a href="#roadmap">Roadmap</a>
</p>

> [!WARNING]
> **Authorized testing only.** Use Cydra only on networks and devices you own or have explicit, written permission to assess. **Educational use only.** No responsibility is accepted for any misuse, damage, or legal consequences arising from the use of this firmware. No warranty is provided, express or implied. Wireless transmission is regulated differently in every country; you are responsible for knowing and following the rules where you operate.

**Cydra** turns an ESP32 Cheap Yellow Display into a self-contained 2.4 GHz wireless assessment console: a terminal-style touch UI, 16 tools in the `WI-FI / TOUCH` menu (14 radio tools plus CALIBRATE and TOUCH READ), a full-clone Evil Portal workflow with router-update and provider login pages, Pass Test, WPS survey and capture, BLE scan and advertising tests, HID keyboard, four field apps, six games with a high-score board, 20 full-skin themes, an on-device SD manager and a mobile-first phone dashboard served from the board's own hotspot. Everything runs on the board: no laptop, no cloud account, no telemetry, no external service. Every icon, tile, mascot and the Cydra lens mark is drawn in code.

## Table of contents

- [Why Cydra](#why-cydra)
- [Visual tour](#visual-tour)
- [What's new in v0.5.0](#whats-new-in-v050)
- [Quick start](#quick-start)
  - [Hardware](#hardware)
  - [Build and flash](#build-and-flash)
  - [First boot and controls](#first-boot-and-controls)
- [Feature matrix](#feature-matrix)
- [Toolkit and attack modules](#toolkit-and-attack-modules)
  - [Wi-Fi survey and touch](#wi-fi-survey-and-touch)
  - [Deauth, beacon and frame tests](#deauth-beacon-and-frame-tests)
  - [Evil Portal](#evil-portal)
  - [Pass Test and credentials](#pass-test-and-credentials)
  - [WPS scan and capture](#wps-scan-and-capture)
  - [BLE toolkit](#ble-toolkit)
  - [Field apps and arcade](#field-apps-and-arcade)
  - [System settings](#system-settings)
- [Phone dashboard](#phone-dashboard)
- [Architecture](#architecture)
- [Themes](#themes)
- [Hardware and pins](#hardware-and-pins)
- [Troubleshooting](#troubleshooting)
- [Roadmap](#roadmap)
- [Project layout](#project-layout)
- [Docs and links](#docs-and-links)
- [Contributing and security](#contributing-and-security)
- [Authorized testing only](#authorized-testing-only)
- [Credits](#credits)
- [License](#license)

## Why Cydra

<p align="center">
  <img src="docs/assets/feature-grid.svg" alt="Cydra feature grid: 16 tools, Evil Portal, BLE toolkit, 20 themes, phone dashboard, arcade, SD and NVS storage, touch-first UI" width="100%">
</p>

| | |
| --- | --- |
| **No companion app.** Tool logic, captive DNS and HTTP portal, credential store and dashboard all live in firmware. A phone, if used at all, is just a browser on the board's private hotspot. | **Touch-first with a hard exit.** Finger-sized 46 px rows, explainer cards before tools, a full-width header X that acts as back on tool screens, and BOOT that always exits. |
| **Two panels, one codebase.** `cyd28` for the 2.8-inch ILI9341 board (320x240 landscape) and `cyd35` for the 3.5-inch ST7796 board (480x320 landscape). | **On-board storage only.** Settings, scores and saved logins stay in NVS. The microSD card gets a file manager and a `/cyd-log.txt` session marker, never credential values. |
| **Mobile dashboard.** `CYDRA-CONTROL` hotspot on `:8080` with a tabbed mobile layout, pair-code API, live status strip and SD file browser. | **All pixels in code.** No image files in firmware and no front-end framework. Icons, mascots, surfaces, captions and artwork are drawn or generated in-repo. |
| **Hardware aware.** Optional RGB status LED and LDR auto-brightness on the confirmed 2.8-inch CYD, an idle black-screen dolphin clock, and a backlight dimmer that wakes on a swallowed first tap. | **Open and readable.** One Arduino sketch split into focused modules, MIT licensed, with architecture, hardware, testing and FAQ docs in the repository. |

## Visual tour

A quick look at the interface and flow before the details.

<p align="center">
  <img src="docs/assets/demo-edit.gif" alt="Animated preview of Cydra in use: touch UI, wireless tools, portal workflow and phone dashboard" width="92%">
</p>

<p align="center"><sub>Animated demo preview. The full clip walks through the on-device UI and the phone dashboard.</sub></p>

<p align="center">
  <img src="docs/device-trio.png" alt="Three Cydra screens on the Cheap Yellow Display: home grid, scan results and theme preview" width="100%">
</p>

| Device UI and menus | Field workflow |
| :---: | :---: |
| <img src="docs/device-ui.svg" alt="Annotated Cydra device UI mockup showing the home grid and paged Wi-Fi menu" width="100%"> | <img src="docs/workflow.svg" alt="Cydra field workflow: power on, calibrate, survey, assess permitted targets, record results" width="100%"> |

<p align="center">
  <img src="docs/assets/web-dashboard.svg" alt="Cydra mobile phone dashboard with Scan, Attack, Portal, Tools and Device tabs" width="100%">
</p>

<p align="center">
  <img src="docs/assets/screensaver-dolphin.svg" alt="Cydra idle screen after 10 seconds without touch: pure black screen with a white and cyan dolphin mark and a live clock" width="86%">
</p>

<p align="center"><sub>Idle screen after 10 s without touch: pure black, dolphin mark and clock. The wake tap is swallowed. More visuals: the <a href="#evil-portal">Evil Portal flow</a>, <a href="#architecture">architecture diagram</a>, <a href="#themes">20-theme gallery</a>, <a href="docs/social-preview.png">social preview card</a>.</sub></p>

## What's new in v0.5.0

<p align="center">
  <img src="docs/assets/release-v0.5.0.svg" alt="Cydra v0.5.0 release banner: ESP32 CYD wireless assessment console for 2.8 and 3.5 inch boards, PlatformIO, MIT license" width="100%">
</p>

**The field-console release.** Cydra v0.5.0 finishes the Evil Twin flow, rebuilds the beacon engine for modern iOS scanning, turns the dashboard into a mobile-first console and adds board extras, field apps and a high-score board. Full notes: [RELEASE_NOTES.md](RELEASE_NOTES.md) and [CHANGELOG.md](CHANGELOG.md).

| Area | Highlights |
| --- | --- |
| **Evil Twin** | Router-update captive page (`Firmware Update Required` / `INSTALL UPDATE`, then `Firmware update complete`), saved or typed WPA2 keys, WPA2 saved key first when available, repaired DNS and DHCP ordering, join-safe deauth, per-visitor capture completion and 300 s clone client timeout. |
| **Beacon engine** | iOS-friendly `BEACON SPAM` with `NAME SET` (ALL, ARABIC ONLY, ENGLISH ONLY, REALISTIC, RANDOM MIX), Arabic, English and real-world SSID pools, WPA2 RSN IE, stable hashed BSSIDs, 100 TU beacons and parking on channels 6/1/11. |
| **Mobile dashboard** | Bottom tabs (`Scan`, `Attack`, `Portal`, `Tools`, `Device`), modals, toasts, brightness slider, SD file browser with text preview and download, exponential pair-code lockout and bounded HTTP handling. |
| **Board extras** | RGB status LED (boot rainbow, idle, scan, portal and error patterns), LDR auto-brightness and a screensaver timeout on the confirmed 2.8-inch CYD. |
| **Field apps and games** | `STOPWATCH`, `TIMER`, `DICE`, `PASSWORD GEN` under `TOOLS -> FIELD APPS`, plus `HIGH SCORES` in `GAMES`. |
| **SD manager and details** | On-device SD actions (`INFO`, `RENAME`, `DELETE`, `NEW FOLDER`), Wi-Fi scan and BLE scan detail overlays, two-page `SYSTEM INFO`, BLE keyboard shift/caps layer and touch diagnostics. |
| **Themes and touch** | Rebuilt theme picker with preview cards and live preview, layered soft surfaces, shaped chrome, animated mascots, redesigned boot splash and a new XPT2046 driver with filtering, pressure gating and gesture helpers. |

<details>
<summary><strong>More v0.5.0 changes</strong></summary>

- **Dashboard security:** every `/api/*` route requires the 4-digit pair code (sent as `k` or `X-Pair`). Eight wrong codes trigger an exponential lockout (30 s, then 60, 120, 240, 480 and 900 s) and rotate the code. HTTP request and response handling is bounded so a slow or partial client cannot stall the device.
- **Evil Portal networking:** DNS setup stops the DHCP server, writes DNS, applies DHCP option 6 and restarts DHCP; portal start fails cleanly if `softAPIP()` is `0.0.0.0`; DNS TTL is 60 s; clone client timeout is 300 s; joined guests are never kicked; recent-join protection is 1.2 s and the association/auth guard is 600 ms.
- **Capture flow:** WPA2 posts validate 8 to 63 printable characters; invalid posts show an error without consuming a capture or writing NVS. Completed phones keep receiving success replies while a second phone still gets the login page. Confirmation pages never echo the submitted key.
- **SD hardening:** canonical path checks reject absolute paths, backslashes, control bytes, `..` segments and paths over 200 characters. Directories sort first, delete accepts empty folders only, and binary previews return a size notice instead of garbage.
- **Touch driver:** polling around 83 Hz, median-of-three axis reads, pressure gating, 24 ms release debounce, 80 ms dropout bridge, 3 px jitter hysteresis, 18 px drag threshold and calibration sanity checks (`TOUCH READ` warns when uncalibrated).
- **Persistence:** app-only uploads keep NVS settings and saved theme indices 0 to 19. Prebuilt merged images replace the bootloader and partition table; back up first.

</details>

## Quick start

### Hardware

| Board | Env | Panel | Landscape UI | Backlight | Extras |
| --- | --- | --- | --- | --- | --- |
| ESP32-2432S028R (2.8-inch CYD) | `cyd28` | ILI9341 | 320x240 | GPIO 21 | RGB status LED, LDR auto-brightness, microSD (optional) |
| ESP32-3248S035 (3.5-inch CYD) | `cyd35` | ST7796 | 480x320 | GPIO 27 | microSD (optional) |

You need a USB data cable (some cables are charge-only) and optionally a FAT32 microSD card of 32 GB or less. Both builds assume the standard CYD pin map in [Hardware and pins](#hardware-and-pins). The RGB status LED and LDR auto-brightness are compiled only for the confirmed 2.8-inch CYD; they are inactive on the 3.5-inch build.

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

# serial log at 115200 baud
pio device monitor
```

- **Requirements:** PlatformIO Core, Python 3, and the USB serial driver for your board (CP210x or CH340). Libraries are pinned by PlatformIO: `TFT_eSPI 2.5.43` and `NimBLE-Arduino 1.4.3`.
- **Keep the cache inside the repo:** `PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28`.
- **Custom port:** add `--upload-port /dev/ttyUSB0` (or `COMx` on Windows).
- **No `pio` on PATH:** use the PlatformIO virtualenv binary, for example `.venv/bin/pio`.
- **Arduino IDE:** install **TFT_eSPI** and **NimBLE-Arduino**, open `firmware/cydra/cydra.ino` for **ESP32 Dev Module**, and mirror the `-D` flags from `platformio.ini` for your board into TFT_eSPI's `User_Setup.h` (driver, resolution, pins, `USE_HSPI_PORT`). PlatformIO is the supported path.
- **Both environments:** `pio run` builds `cyd28` and `cyd35`; the CI workflow in `.github/workflows/ci.yml` builds both.

### Prebuilt firmware and merged images

Each release ships a merged full-flash image for both panels in [`dist/`](dist). Flash at offset `0x0`:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 dist/cydra-cyd28-full.bin
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 dist/cydra-cyd35-full.bin
```

Use the image that matches your panel. A full image replaces the bootloader and partition table, so back up anything stored on the board first. Flashing the wrong panel image can leave the display dark or distorted.

<details>
<summary><strong>Build your own merged image</strong></summary>

From a PlatformIO build:

```bash
esptool.py --chip esp32 merge_bin -o cydra-cyd28-full.bin \
  --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 .pio/build/cyd28/bootloader.bin \
  0x8000 .pio/build/cyd28/partitions.bin \
  0x10000 .pio/build/cyd28/firmware.bin
```

Swap `cyd28` for `cyd35` for the 3.5-inch board. For a clean NVS state, run `esptool.py --chip esp32 --port PORT erase_flash` before uploading again. That wipes calibration, theme, settings, scores and saved credentials.

</details>

### First boot and controls

1. **Power on.** The splash shows a log card with boot self-test lines for panel size and touch calibration (stored or fallback), lists storage and radios as unchecked, then shows a `READY` chip and lands on the home grid.
2. **Calibrate if asked.** On first boot, or whenever BOOT is held through the splash, the touch wizard opens: tap each corner crosshair exactly, then finish the fast tap battery. The mapping is stored in NVS and survives a reflash.
3. **Pick a category.** The home grid has four tiles: `WI-FI` (16 tools: 14 radio tools plus CALIBRATE and TOUCH READ), `BLE` (scan and advertising tests), `TOOLS` (games, field apps, SD card, BLE keys, display and touch tests) and `SYSTEM` (info, themes, brightness, web control, screensaver, auto-bright, status LED, deep sleep, reboot).
4. **Start the phone dashboard (optional).** `SYSTEM -> WEB CTRL` raises the `CYDRA-CONTROL` hotspot and shows a 4-digit pair code. Join the hotspot with password `cydra123` and open `http://192.168.4.1:8080`.

| Action | Result |
| --- | --- |
| Tap a tile or menu row | Open that category or tool. Wi-Fi and System entries first show a short explainer card (`TAP = START`, `BOOT = BACK`). |
| Tap the header X (or anywhere on the top strip) | Back one level; works inside tools and games |
| Press BOOT | Back / skip / stop / exit; cancels the deep sleep countdown |
| Hold BOOT through the boot splash | Force the touch calibration wizard |
| Long-press a Wi-Fi or BLE scan row | Row detail overlay: full SSID, BSSID, channel, auth, RSSI and band; or BLE name, address, type, RSSI, service UUIDs and manufacturer data |
| Long-press an SD row or empty space | SD action sheet (`INFO`, `RENAME`, `DELETE`, `NEW FOLDER`) |
| Drag a list vertically | Scroll; tap the right gutter to page on paged lists |
| Swipe in Snake, drag in Pong, tap in Orbit / Matrix / Reaction / Memory | Game controls; X or BOOT leaves |
| Leave the device idle | After 10 s without touch the panel shows the black dolphin-and-clock idle screen; `SYSTEM -> SCREENSAVER` sets the backlight dim timeout (OFF, 30 s, 1 min, 3 min). The first tap or BOOT wakes it and is swallowed. |

Menus paint an amber frame on touch-down and wait for the finger to lift before returning, so a slow tap never opens two screens. Lists show a live scroll bar and a `first-last/total` footer.

> **Default hotspot password is `cydra123`.** Change it from `SYSTEM -> WEB PASS` before using the dashboard around other people. The new password must be 8 to 10 printable characters with no spaces and takes effect after a reboot. The 4-digit pair code is regenerated each time `WEB CTRL` opens; every `/api/*` call requires it, and repeated wrong codes trigger a lockout.

## Feature matrix

| Area | Tools | Highlights |
| --- | --- | --- |
| **2.4 GHz survey** | WI-FI SCAN, PROBE SNIFF, CHANNEL MAP, DEAUTH IDS | Blocking sweep with retry, SSID, `2.4G chN`, RSSI, encryption, hidden APs; row detail overlay; 13-channel bars; live deauth monitor |
| **Deauth and frame tests** | DEAUTH FLOOD / TARGET DEAUTH, BEACON SPAM, AUTH FLOOD, PROBE FLOOD | Channel hopping, unicast kicks with rotating reasons, iOS-friendly beacon sets (Arabic, English, realistic, random), random MACs and SSIDs |
| **Evil Portal** | CAPTIVE CLONE, DEAUTH CLONE, NEW SSID + PAGE | Exact SSID and BSSID full clone, WPA2 saved or typed key, open fallback, hidden typed-name targets, router-update captive page, six provider login pages |
| **Pass Test and creds** | PASS TEST, SAVED CREDS, failed-BSSID cache | 5-key device sweep, 12-key dashboard sweep, shared NVS cache, NVS credential log |
| **WPS** | WPS SCAN, WPS CAPTURE | 15 s passive survey; EAPOL rail and registrar public key on screen; offline `pixiewps` on a PC |
| **BLE** | BLE SCAN, BLE SPAM, BLE KEYS | Advert scan with detail overlay, Apple / Fast Pair / Swift Pair spam modes, HID keyboard `CYDRA KEYS` with shift/caps layer |
| **Phone dashboard** | `CYDRA-CONTROL` hotspot on `:8080` | Pair-code API with exponential lockout, mobile tabs, portal styles 0 to 4, 13-channel bars, Pass Test, WPS, saved creds, SD file browser, Snake, FX |
| **Field apps** | STOPWATCH, TIMER, DICE, PASSWORD GEN | Centisecond stopwatch with laps, 1/3/5/10-minute timer, animated die with roll history, password generator with length and charset presets |
| **Device and UI** | THEME, BRIGHTNESS, CALIBRATE, TOUCH READ, COLOR TEST, SMILEY TEST, SYSTEM INFO, ABOUT, OPEN WIFI | 20 full-skin themes, preview-card picker, calibration wizard, two-page diagnostics, deep sleep, screensaver, auto-bright, status LED, reboot |
| **Storage** | SD CARD, field log | FAT32 up to 32 GB, browser with rename/delete/new folder/info, `/cyd-log.txt` session markers, dashboard preview and download |
| **Arcade** | SNAKE, ORBIT, MATRIX, PONG, REACTION, MEMORY, HIGH SCORES | Swipe, drag and tap controls; best scores in NVS; six-card high-score board |

## Toolkit and attack modules

Menus are listed in on-device order inside `WI-FI / TOUCH` (16 items: 14 radio tools plus CALIBRATE and TOUCH READ), `BLUETOOTH` (2 items), `TOOLS` (9 items) and `SYSTEM` (11 items). Every tool exits on the header X, a tap where noted, or BOOT. Wi-Fi and System tools show an explainer card before starting.

<p align="center">
  <img src="docs/assets/attacks-showcase.svg" alt="Cydra wireless toolkit showcase: Evil Twin, Deauth, Beacon Spam, Probe Flood, Auth Flood and WPS Capture cards" width="100%">
</p>

### Wi-Fi survey and touch

- **CALIBRATE:** corner targets plus a fast tap battery. Stored in NVS, validated by `calibrationSane()`, and available from `TOOLS` and the top of the Wi-Fi menu so a drifting panel can always be recovered.
- **TOUCH READ:** live raw and mapped coordinates plus `TouchStats` counters (samples, raw/Z values, rejects) for validating the panel and finding dead zones or edge drift. Warns when calibration is missing or out of range.
- **OPEN WIFI:** lists open 2.4 GHz access points only, joins the selected one, then shows the IP and signal strength. Useful for connectivity checks.
- **WI-FI SCAN:** blocking 2.4 GHz survey listing SSID, channel, RSSI and encryption. Hidden networks show as `<hidden>`, encrypted SSIDs carry ` *`, rows show `2.4G chN` and `RSSI`, and the footer reads `2.4G ONLY`. Up to 64 networks are listed strongest first. Tap to rescan, tap the right gutter to page, header X or BOOT exits. Long-press a row for a detail overlay with the full SSID, BSSID, channel, auth, RSSI and band. A failed sweep shows an explicit `Scan failed` screen with tap to retry. The radio is 2.4 GHz only (channels 1 to 13), so a dual-band router's 5 GHz SSID appears here via its 2.4 GHz radio; see [docs/FAQ.md](docs/FAQ.md).
- **PROBE SNIFF:** collects probe requests from nearby clients (MAC, SSID, RSSI), hopping channels every 150 ms into a paged rolling list.
- **CHANNEL MAP:** live frame density for channels 1 to 13. Taller bars mean a busier channel; useful for picking a quiet channel before an engagement.
- **DEAUTH IDS:** counts deauthentication and disassociation frames around you and keeps recent events with channel and subtype.

### Deauth, beacon and frame tests

- **DEAUTH FLOOD / TARGET DEAUTH** (submenu): `DEAUTH FLOOD` hops channels 1 to 13, sniffs clients and sends broadcast plus client deauthentication kicks to every learned AP. `TARGET DEAUTH` picks one AP, sniffs its clients on that channel, and sends unicast deauth/disassoc kicks using the client's received channel with rotating reason codes to clients it has observed on that AP; while no client has been seen it sends a broadcast deauth from the target BSSID as fallback. Both report frames sent and clients seen and stop on tap or BOOT.
- **BEACON SPAM:** iOS-friendly beacon engine with a `NAME SET` picker: `ALL`, `ARABIC ONLY`, `ENGLISH ONLY`, `REALISTIC` and `RANDOM MIX` across Arabic, English and real-world SSID pools. It rotates up to 30 visible names, three copies per name, parks on channels 6, 1 and 11 for 2.8 s each, and emits WPA2-PSK/CCMP RSN information elements with ESS, privacy and short-slot capabilities, 100 TU beacons, a rising TSF and a stable FNV-1a BSSID (locally administered unicast) per SSID. The dashboard beacon engine uses the same hashed BSSID and RSN scheme and parks on channels 6/1/11 when no phone is on the control AP.
- **AUTH FLOOD:** scans for an AP, pins its channel, and sends authentication frames with rotating random MACs and little-endian sequence fields.
- **PROBE FLOOD:** hops channels starting at 6 (200 ms dwell) and sends probe requests with a random MAC, a fresh random SSID (4 to 12 printable characters), the live DS channel and little-endian sequence fields.

**Behavior notes:** clients using 802.11w (PMF) may ignore deauth and disassoc frames, and some devices simply roam or reconnect. Auth and Probe floods are table and behavior load tests and rarely disconnect anyone reliably. Counters and effects depend on channel, regulatory domain and nearby hardware. Use these tools only against networks and clients you are authorized to test.

### Evil Portal

<p align="center">
  <img src="docs/assets/portal-flow.svg" alt="Cydra Evil Portal flow: scan target, start full clone, captive page, join and capture, confirm and restore" width="100%">
</p>

The `EVIL PORTAL` menu offers three modes:

- **CAPTIVE CLONE:** scans, lets you pick a target (hidden targets accept a typed SSID), and raises a full clone. Every non-hidden target, open or secured/WPA2, gets the exact target SSID and exact target BSSID, so identical SSID and BSSID merge with the real AP into one scan entry and the original is not listed separately. A secured target with a valid saved WPA2 key (8 to 63 printable ASCII) shows `CLONE AUTH`: `WPA2 SAVED KEY` (default) or `OPEN AP`. A secured target with no valid saved key shows `OPEN AP - NO KEY` (default) or `ENTER WPA2 KEY`; an invalid typed key shows a notice and starts open. Open targets start open with no menu. A hidden target with a typed name stays hidden, open, with the exact typed SSID on our own BSSID. If the target MAC cannot be set or verified, the clone aborts and the radio is restored. While the clone is empty it kicks real-AP clients unicast-first with a short broadcast fallback; once a guest joins, broadcasts stop and only unicast kicks for remaining real-AP clients continue.
- **DEAUTH CLONE:** the same full clone with a faster kick cadence (120 ms gap when empty, 240 ms unicast when a guest is present). It never broadcasts while a guest is on the clone.
- **NEW SSID + PAGE:** raises an unrelated SSID (up to 32 bytes, default `Free_WiFi`) with a choice of six provider-styled login pages: `GOOGLE`, `INSTAGRAM`, `FACEBOOK`, `MICROSOFT`, `APPLE` and `EMAIL`. Each page has its own layout, colors, logo and error copy, and posts to `/social`. This mode sends no deauth.

**Captive pages.** Clone portals present a router firmware-update page: `Firmware Update Required` with an `INSTALL UPDATE` button, followed by `Firmware update complete` and `Router reconnecting...`. The password field validates 8 to 63 printable characters before posting. Captured values are shown in the live capture rail, in the dashboard portal card and under Saved Credentials. Victim-facing pages and confirmation screens never echo the submitted password. Default builds do not print captured values to serial.

**Dashboard portal styles.** The dashboard `Portal` tab copies a network and serves the same router-update login page, with these styles:

| Style | Name | Auth | SSID and BSSID |
| --- | --- | --- | --- |
| `0` (default) | Open full clone (exact name + BSSID) | OPEN | Exact target SSID and exact target BSSID; merges with the real AP |
| `1` | Open clone (zero-width copy) | OPEN | Target SSID plus a zero-width space, own BSSID |
| `2` | Open clone (name + `_Guest`) | OPEN | Target SSID plus `_Guest`, own BSSID |
| `3` | Open clone (own BSSID) | OPEN | Exact target SSID, own BSSID |
| `4` | WPA2 exact clone (saved or typed key; OPEN fallback) | WPA2 or OPEN | Exact target SSID and exact target BSSID |

Styles 0 and 4 copy the target BSSID; if the radio cannot set and verify it, the clone aborts and `CYDRA-CONTROL` is restored. Style 4 uses a typed passphrase (8 to 63 printable characters) or the saved key for that SSID, and falls back to the open full clone when the target is open or neither key is valid. Styles 1, 2 and 3 keep the control AP MAC. The portal card shows the live auth state (`OPEN` or `WPA2`) from `portalAuth`.

**Portal switch.** Starting the portal replaces the control AP with the clone. Rejoin the cloned SSID and open `http://192.168.4.1:8080` again; stopping the portal restores `CYDRA-CONTROL` on channel 6. The API reply is sent before the radio switches so the request completes first.

<details>
<summary><strong>Captive portal behavior in detail</strong></summary>

- **Calm and quiet windows.** A device clone starts with a 2 s calm window (2.5 s on the dashboard). After a join or auth/assoc frame, kicks hold for 8 s; after a capture they hold for 6 s. The target channel is pinned and re-pinned if it drifts, beacons stay at 100 TU, and TX power is raised to the hardware cap and restored on exit. Channels 12 and 13 use a temporary 1 to 13 country override that is restored on exit.
- **Join-safe deauth.** Recent-join protection lasts 1.2 s for power-saving phones that briefly vanish from the softAP station list, with a 600 ms association/auth guard. The station list is re-polled before every unicast or broadcast burst, joined guests are never kicked, and DNS, HTTP and touch/BOOT remain responsive inside bursts. Dashboard clones poll the station list every 25 ms and kick every 140 ms while empty and 240 ms while occupied (two unicast kicks per burst).
- **Captive networking.** Handlers are registered before the server starts, and DNS and HTTP start before DHCP option 6 is set. DNS setup stops the DHCP server, writes DNS, applies option 6 and restarts DHCP. Portal start fails cleanly if `softAPIP()` is `0.0.0.0`. DNS TTL is 60 s so iOS keeps the captive address alive, and the clone client timeout is 300 s.
- **Captive probes.** The portal answers Android, iOS and Windows captive probe paths directly (including `/captiveportal/generate_204`), returns 404 for `/wpad.dat` and `/favicon.ico` before capture, and accepts form posts on every probe host.
- **After capture.** Probes return 204 on `/generate_204`, `/captiveportal/generate_204` and other probes, or the matching OS 200 success response (Apple Success HTML, Windows NCSI/Connect Test, `/success.txt`) so the phone stops flagging the network. Completion is tracked per visitor: a phone that already submitted keeps receiving success replies while a second phone still gets the login page.
- **Validation and cleanup.** Invalid WPA2 posts show the error page without consuming a capture or writing NVS. Credential writes are deferred until after the HTTP response is sent. Exiting clears visitors and the capture rail and restores the factory softAP MAC and radio settings.
- **iOS and client quirks.** Some phones need a manual browser open or a tap on the captive sheet before the login page appears. Clients with randomized or private MAC addresses, VPNs or saved-profile conflicts may not auto-join. Behavior varies by OS version and device.

</details>

### Pass Test and credentials

- **PASS TEST (device):** menu offers `RUN SWEEP` and `CLEAR FAILED`. A sweep scans up to 24 visible networks and tries `12345678`, `123456789`, `1234567890`, `password` and `11111111` against each secured AP: up to 3.8 s per key with a 1.2 s early-fail grace; open APs get one 3 s test. Failed BSSIDs are stored in NVS under `cydpasstest/fail` and skipped on later sweeps. Matches are written to Saved Creds. Stop any time with BOOT or a tap.
- **Dashboard Pass Test:** runs a 12-key list (`12345678`, `123456789`, `1234567890`, `password`, `password1`, `qwerty123`, `11111111`, `00000000`, `admin123`, `1234abcd`, `12345678a`, `internet`). Open networks get a 3.5 s association wait; secured networks step at 6.5 s per key. Hits go to Saved Creds; failures share the on-device failed-BSSID cache, and `RESET` clears it for both sides.
- **SAVED CREDS:** shows logins saved by the portal or Pass Test, newest first, ten rows per page, stored in NVS under `cydsavedLogins`. The gutter pages; tapping asks `KEEP` or `CLEAR ALL`.
- **No cloud, no upload:** credential values stay on the board. Export is manual from the device screen; the SD card and `/cyd-log.txt` never receive credential values.

### WPS scan and capture

- **WPS SCAN:** passive 15 s sweep of channels 1 to 13 for the WPS vendor information element in beacons, then lists SSID, channel and RSSI. Results page through the right gutter; tap rescans.
- **WPS CAPTURE:** scans up to 9 s for WPS APs (hidden targets are skipped), lets you pick a named target, then starts a WPS session and sniffs EAPOL and WPS frames for up to 60 s. The screen shows capture status, the M1 to M8 message rail, the EAPOL frame count and the first bytes of the registrar public key. Captured fields are shown on screen only and are not dumped to serial in default builds.
- **Offline recovery:** the ESP32 SDK has no registrar API, so PIN recovery is an offline step. Use `pixiewps` on a PC with the collected values. Many modern APs disable WPS or reject WPS handshakes, so results depend on the target.

### BLE toolkit

- **BLE SCAN:** continuous passive BLE advertising scan. Results are paged; tap the side of the screen to page, X or BOOT exits. Tap a row for a detail overlay with the device name, address and type, RSSI, service UUIDs and manufacturer data hex (all bounded).
- **BLE SPAM:** advertising stress test with four modes: `APPLE` (Apple proximity pairing), `FASTPAIR` (Google Fast Pair), `SWIFTPAIR` (Microsoft Swift Pair) and `ALL` (rotates every 100 ms). Sends non-connectable adverts and counts packets sent; tap cycles the mode, X or BOOT exits.
- **BLE KEYS:** BLE HID keyboard advertising as `CYDRA KEYS` with an on-screen QWERTY keyboard, number row, punctuation, `SPACE`, `DEL`, `ENTER`, a shift/caps layer (long-press a letter row to toggle caps) and a `TEST` button that types `test`. Shifted symbols resolve to their base HID usage with the shift modifier. Pair it from a host's Bluetooth settings. `TAP = TYPE`, `BOOT = EXIT`.
- **Limits:** Cydra covers BLE scan, advertising tests and HID keyboard only. There is no BLE deauth or jamming, no GATT connection sniffing and no BLE exploit tooling. Advertising floods only affect nearby BLE scanners and pairing pop-ups over a short range.

### Field apps and arcade

The `TOOLS` menu holds `GAMES`, `FIELD APPS`, `SD CARD`, `BLE SCAN`, `BLE KEYS`, `SMILEY TEST`, `CALIBRATE`, `COLOR TEST` and `TOUCH READ`.

<p align="center">
  <img src="docs/assets/field-apps.svg" alt="Cydra field apps and games cards: Stopwatch, Timer, Dice, Password Gen, Games and SD Card Log" width="100%">
</p>

<details>
<summary><strong>Field apps</strong></summary>

| App | Controls and behavior |
| --- | --- |
| **STOPWATCH** | Millis-based centisecond timing with `START` / `STOP`, `LAP` and `RESET`; 99:59.99 cap. Timing does not depend on frame rate. |
| **TIMER** | 1, 3, 5 or 10 minute presets, tap to pause and resume, `RESET` button and a `TIME UP` state. |
| **DICE** | Tap to roll with an eased three-frame roll animation, a settling face and recent-roll history of up to 8 rolls. |
| **PASSWORD GEN** | 8, 12, 16 or 24 characters; `LETTERS`, `LTR+DIG` or `ALL+SYM` presets; guarantees one character from each required class, shuffles the output and shows a strength estimate. Any non-header tap regenerates. |

</details>

<details>
<summary><strong>SD card, display tests and games</strong></summary>

- **SD CARD:** pages through folders on a FAT32 card up to 32 GB and appends a short session marker to `/cyd-log.txt`. Long-press a row (or empty space for `NEW FOLDER`) to open the action sheet: `INFO` (full name, type, size and path), `RENAME`, `DELETE` (empty folders only, asks `CANCEL` / `DELETE`) and `NEW FOLDER`. Uses the VSPI slot: CS 5, CLK 18, MOSI 23, MISO 19.
- **COLOR TEST:** full-screen bars for checking panel tint and dead pixels. **SMILEY TEST:** display proof-of-life with a blink animation.
- **GAMES:** `SNAKE`, `ORBIT`, `MATRIX`, `PONG`, `REACTION`, `MEMORY` and `HIGH SCORES`.

| Game | Controls | Saved score |
| --- | --- | --- |
| **SNAKE** | Swipe to steer (20 px threshold, two-turn buffer), double-tap to pause | Best points in NVS (`cydgame/snake`) |
| **ORBIT** | Tap to reverse the satellite; collect green nodes, dodge red mines | Best points in NVS (`cydgame/orbit`) |
| **MATRIX** | Tap a column to drop a bright surge on falling glyph rain | Not stored yet (`--` on the board) |
| **PONG** | Drag anywhere to move the paddle 1:1, quick tap serves and pauses | Not stored yet (`--` on the board) |
| **REACTION** | Tap as soon as the stage turns green | Session and all-time best in ms (`cydgame/react`) |
| **MEMORY** | Tap to flip 4x4 tiles, clear matched pairs | Best moves in NVS (`cydgame/mem2`) |
| **HIGH SCORES** | Six cards reading the saved `cydgame` bests | Snake and Orbit points, Reaction ms, Memory moves |

</details>

### System settings

The `SYSTEM` menu holds `SYSTEM INFO`, `ABOUT`, `THEME`, `BRIGHTNESS`, `WEB CTRL`, `WEB PASS`, `SCREENSAVER`, `AUTO-BRIGHT`, `STATUS LED`, `DEEP SLEEP` and `REBOOT`.

- **SYSTEM INFO:** two pages via the right-rail pager. Page 1 shows chip model and revision, CPU cores and clock, flash size, sketch size, free heap and low-water mark, uptime, die temperature, reset reason, SDK version and MAC. Page 2 adds PSRAM, flash and partition sizes, STA and AP MACs, die temperature, NVS entry stats and SD mount status.
- **ABOUT:** version, build and feature summary.
- **THEME:** 20 runtime full-skin themes with preview cards and live preview (see [Themes](#themes)).
- **BRIGHTNESS:** dim to full (floor 24 of 255); persisted in NVS under `cydset`.
- **WEB CTRL:** starts the `CYDRA-CONTROL` hotspot, HTTP server on port 8080 and a fresh 4-digit pair code.
- **WEB PASS:** changes the hotspot password (8 to 10 printable characters, no spaces, stored in full, applied after reboot, masked on screen).
- **SCREENSAVER:** `OFF`, `30 SECONDS`, `1 MINUTE` or `3 MINUTES` idle timeout; dims the backlight to 24 and stores the choice in `cydset/idle`. Separately, after 10 s without touch the panel switches to a pure black screen with the white and cyan dolphin mark and a live clock. The wake tap or BOOT is swallowed.
- **AUTO-BRIGHT:** LDR-driven brightness (smoothed, 40 to 255) on the confirmed 2.8-inch CYD; stored in `cydset`. Compiles out on the 3.5-inch build.
- **STATUS LED:** enables or disables the onboard RGB LED and its patterns (boot rainbow fade, idle breathing, scan sweep, portal pulse, error flash) on the confirmed 2.8-inch CYD; stored in `cydset`. Compiles out on the 3.5-inch build.
- **DEEP SLEEP:** radios and backlight off; wake by touching the screen (GPIO 36) or pressing BOOT (GPIO 0). BOOT cancels the countdown.
- **REBOOT:** clean restart.

## Phone dashboard

<p align="center">
  <img src="docs/assets/web-dashboard.svg" alt="Cydra mobile phone dashboard mockup with live status strip and Scan, Attack, Portal, Tools and Device tabs" width="100%">
</p>

`SYSTEM -> WEB CTRL` turns the CYD into an access point named `CYDRA-CONTROL` (channel 6, up to 8 stations). Join it with the hotspot password (default `cydra123`), open `http://192.168.4.1:8080`, and enter the 4-digit pair code shown on the device the first time. The page is served entirely by the board; nothing leaves the local hotspot.

| Tab | What it does |
| --- | --- |
| **Scan** | Big `Scan Wi-Fi` button, network list with `2.4G chN` and RSSI, selected-network card with `Fake login page` and `Kick devices` shortcuts. Scanning stops any running test and is refused while a portal is live. |
| **Attack** | `Kick all devices` (deauth on channels 1 to 13), `Auth flood`, `Probe flood` and `Fake Wi-Fi names` (beacon engine). One test runs at a time; starting a new one stops the old one. |
| **Portal** | Target card, `Page style` picker (styles 0 to 4), optional WPA2 passphrase for style 4, start/stop, visitor list with IP and OS, and `Captured logins` with `Show` and `Clear all`. |
| **Tools** | `Password test` (12-key sweep, shared fail cache, reset), `WPS test` (scan and handshake capture), `Listen` (probe sniff, channel map, deauth watch and 13-channel bars), `SD card` (folder browser, text preview, download and session marker) and `Fun` (canvas Snake with touch pad and arrows, plus `Globe`, `Radar`, `Colour wash` and `Stop effects` drawn on the CYD). |
| **Device** | Hotspot name, password and pair code, firmware version and uptime, live counters (sent, probes, portal hits, deauth, disassoc), brightness slider (24 to 255), `Change hotspot password` and `Restart device`. |

**Status strip and feedback.** A sticky header carries the `CYDRA` mark, pair chip, online pill, live mode, channel, frame count and probe count. A running job shows a banner with `Stop`. Confirmation modals guard destructive actions, toasts report results, and the page adapts to narrow phone screens and safe areas.

**Hopping while connected.** With a phone on the control AP, hop engines keep the AP parked on its home channel and take 40 ms peeks at each other channel in turn; with no client they hop continuously across 1 to 13. Beacon mode parks on channels 6/1/11 when no phone is connected. WPS scan (6 s, 420 ms per channel) parks on the home channel and peeks while a phone is connected.

**Pairing security.** Every `/api/*` route requires the 4-digit pair code shown on the CYD (query argument `k` or header `X-Pair`). Missing or wrong codes return `403 {"ok":false}`. Eight wrong tries trigger a lockout of 30 s, doubling through 60, 120, 240, 480 and 900 s, and a lockout rotates the code and refreshes the panel. Reopening `WEB CTRL` issues a new code. The connection is plain HTTP on the local hotspot with a 4-digit code, which is not multi-factor authentication; change the default AP password before using the dashboard around other people.

**SD file browser.** `GET /api/sd` lists folders and files (directories first, 100-entry cap, `more` flag, free and total bytes). `GET /api/sd/file` previews text files (first and last 4 KB; binary files return a size notice). `GET /api/sd/raw` downloads a file with a sanitized ASCII filename. All three are pair-gated, send `nosniff` and no-store headers, and reject absolute paths, backslashes, control bytes, `..` segments and paths over 200 characters.

**`SAVE SESSION MARKER`:** appends a short header to `/cyd-log.txt` on the card: timestamp, firmware version and credential-entry count. Credential values stay in NVS and never reach SD.

<details>
<summary><strong>Dashboard HTTP API</strong></summary>

| Route | Arguments | Behavior |
| --- | --- | --- |
| `GET /` | none | Dashboard HTML with `Cache-Control: no-store`. |
| `GET /api/pair` | `k` | Validates the code; 200 `{"ok":true}` or 403 `{"ok":false}`. |
| `GET /api/status` | none | Status JSON: mode, message, counters, 13 channel buckets, portal SSID and `portalAuth`, visitor IP and OS list, Pass Test, WPS, password length, firmware version, effect and uptime. |
| `GET /api/scan` | optional `start` | `start` stops conflicting jobs and queues a blocking 2.4 GHz sweep (about 3 s, refused while a portal is live); the list is returned as JSON. |
| `GET /api/deauth` | `all=1` or `i=N` | Starts deauth-all or target deauth for scanned network `N`; refused while a portal is live. |
| `GET /api/beacon` | `on=1` or `on=0` | Starts or stops the web beacon engine; refused while a portal is live. |
| `GET /api/auth` | none | Starts auth-load mode; refused while a portal is live. |
| `GET /api/probeload` | none | Starts probe-load mode; refused while a portal is live. |
| `GET /api/recon` | `m=probe`, `m=chan` or `m=ids` | Starts a passive recon mode. |
| `GET /api/stop` | none | Stops the portal if active, stops engines and returns to idle. |
| `GET /api/portal` | `on=1&i=N&t=0..4` (optional `key`) or `on=0` | Schedules portal start for scanned network `N` with style `t` and optional WPA2 passphrase for style 4, or schedules stop. Reply is sent before the radio switches. |
| `GET /api/passtest` | `clear=1` or `run=1` | Clears the failed cache and progress, or starts Pass Test; refused while a portal is live. |
| `GET /api/wps` | `scan`, `start=N`, `stop` | Starts WPS scan, starts capture on WPS result `N`, or stops the active scan or capture. |
| `GET /api/savedLogins` | optional `clear=1` | Returns saved log lines as a JSON array. `clear=1` removes the NVS log, visitors, hits and the capture rail, and removes `/cyd-log.txt` when the SD card is mounted. |
| `GET /api/bright` | `v` | Clamps brightness to 24 to 255, applies it and stores `cydset/bright`. |
| `POST /api/pass` | form/body value or `v` | Validates 8 to 10 printable non-space characters and stores the hotspot password in `cydweb/pass`. |
| `GET /api/reboot` | none | Sends OK, waits 250 ms and restarts the ESP32. |
| `GET /api/fun` | `m=globe`, `radar`, `color` or `off` | Runs a screen effect on the CYD or restores the info screen. |
| `GET /api/sd` | optional `path` | Lists a directory: directories first, up to 100 entries, `more` flag, free and total bytes. |
| `GET /api/sd/file` | `path` | Previews text files (first and last 4 KB); binary files return a size notice. |
| `GET /api/sd/raw` | `path` | Downloads a file with a sanitized ASCII filename. |
| `GET` or `POST /api/save` | none | Appends a session marker to `/cyd-log.txt`: timestamp, firmware version and credential entry count. Never writes credential values. |

Unmatched routes return 404 `no`.

</details>

## Architecture

<p align="center">
  <img src="docs/assets/architecture.svg" alt="Cydra architecture diagram: device UI, radio engine, phone dashboard, NVS storage and microSD" width="100%">
</p>

```mermaid
flowchart TD
    BOOT[CYD boot and self-test] --> HOME[Touch home grid]
    HOME --> DEV[Device tools]
    HOME --> WEB[Phone dashboard on CYDRA-CONTROL]
    DEV --> ENGINE[Shared 2.4 GHz raw-frame engine and capture rail]
    WEB --> ENGINE
    DEV --> NVS[(NVS: settings, scores, saved logins)]
    WEB --> NVS
    DEV --> SD[(microSD: file manager and log marker)]
    WEB --> SD
```

The firmware is one Arduino sketch split into modules. `ui.cpp` owns TFT_eSPI drawing, theme-aware chrome, touch menus, explainer cards and exit helpers. `theme.cpp` holds the 20 full-skin theme tables. `touch.cpp` is the bit-banged XPT2046 driver. `modules.cpp` covers Wi-Fi scan, BLE scan and advertising tests, BLE HID keyboard, SD manager, diagnostics and the arcade. `wifi_tests.cpp` carries the device 2.4 GHz tools, Evil Portal, Pass Test, WPS and the shared capture rail. `webui.cpp` serves the control AP, pair-gated HTTP API, mobile dashboard and server-side portal. `fieldapps.cpp` adds the stopwatch, timer, dice and password generator, and `board_io.cpp` drives the 2.8-inch status LED and LDR auto-brightness. Full details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

| Module | Responsibility |
| --- | --- |
| `firmware/cydra/cydra.ino` | Arduino `setup` and `loop`, menu tree, calibration, screensaver timing, status LED hooks and serial keys |
| `firmware/cydra/ui.cpp` | Display init, backlight PWM, skin-aware header and footer, home grid, menus, buttons, text input, splash, calibration wizard, pattern and mascot hooks, exit helpers |
| `firmware/cydra/theme.cpp` | 20 runtime full-skin themes (indices 0 to 19): explicit palettes, layout, shape, border, pattern, icon, chrome, mascot and metadata |
| `firmware/cydra/touch.cpp` | `TouchXPT`: bit-banged XPT2046, median-of-three reads, pressure gating, dropout bridge, jitter hysteresis, gestures and calibration in NVS |
| `firmware/cydra/modules.cpp` | Wi-Fi scan, BLE scan, BLE SPAM, BLE HID keyboard, SD card manager, system info, touch read, display tests, about, theme picker and six games |
| `firmware/cydra/wifi_tests.cpp` | Device 2.4 GHz tools, Evil Portal, Pass Test, WPS, auth and probe floods, probe sniff, channel map, deauth monitor, saved credentials and capture rail |
| `firmware/cydra/webui.cpp` | `CYDRA-CONTROL` hotspot, HTTP server on port 8080, pairing and lockout, dashboard, radio engines, server-side portal, SD endpoints and screen effects |
| `firmware/cydra/fieldapps.cpp` | Stopwatch, timer, dice and password generator |
| `firmware/cydra/board_io.cpp` | Onboard RGB status LED patterns and LDR auto-brightness for the confirmed 2.8-inch CYD |
| `firmware/cydra/config.h` | Firmware version, pin definitions, fallback touch map, layout constants and runtime palette globals |
| `platformio.ini` | `cyd28` and `cyd35` environments, pinned libraries, TFT flags and partition table |
| `tools/` | `make_assets.py` and `render_docs.py` for reproducible artwork and docs renders (Pillow, not firmware) |

<details>
<summary><strong>Persistence: NVS map</strong></summary>

| Namespace | Key | Contents |
| --- | --- | --- |
| `cydcal` | calibration fields and `magic` | Touch calibration (`magic` = `0xC1D8`, axis flags, raw min/max) |
| `cydset` | `bright`, `idle`, LED and auto-bright keys | Backlight level, screensaver timeout, status LED enable and brightness, LDR auto-bright |
| `cydlook` | `theme` | Active theme index (0 to 19); indices 0 to 17 keep their original slots |
| `cydweb` | `pass` | Dashboard hotspot password (default `cydra123`) |
| `cydsavedLogins` | `log` | Captured and Pass Test credentials, newest first, trimmed by line |
| `cydpasstest` | `fail` | Failed BSSIDs skipped by device and dashboard sweeps |
| `cydgame` | `snake`, `orbit`, `react`, `mem2` | Best scores for Snake and Orbit (points), Reaction (ms) and Memory (moves) |

Credential values live only in NVS. The microSD card holds user files and the `/cyd-log.txt` session marker (timestamp, firmware version and credential count), never credential values.

</details>

## Themes

<p align="center">
  <img src="docs/assets/theme-gallery.svg" alt="Cydra 20-theme gallery showing full-skin palettes, patterns, surfaces and mascots" width="100%">
</p>

`SYSTEM -> THEME` switches the whole look at runtime and stores the pick in NVS. The rebuilt picker lists Dolphin and Shark first, then the remaining themes, as preview cards with mini-skin samples and palette dots. Cards page through the right gutter and mark the active look. Tapping a card live-previews the full UI; `KEEP` applies and saves it, while `CANCEL`, X or BOOT restores the previous look.

Every theme carries an explicit 15-colour contrast-checked palette, plus a skin descriptor: background pattern, panel and button shape, border ornament, icon glyphs, header, footer and tile chrome, brand tag, layered surface colors and animated mascot. Indices 0 to 17 keep their original NVS slots, so saved picks survive firmware updates.

| Indices | Themes | Character |
| --- | --- | --- |
| `0` | **Field Lens** | Default terminal green with the Cydra lens mark |
| `1` | **Flipper** | Flat Flipper-style row layout |
| `2` | **Penguin** | Card layout with an animated procedural penguin |
| `3` to `17` | **Default, White, Dark Gray, Red, Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight, Purple, Magenta, Pink** | Upgraded legacy palettes with full-skin surfaces and shapes; **White** is the light theme |
| `18` | **Dolphin** | Ocean palette, waves and bubbles, pill shapes, wave header and footer, animated procedural dolphin |
| `19` | **Shark** | Deep-sea sonar palette, sonar rings, teeth and scanlines, chamfered corners, fin header, hazard footer, animated procedural shark |

| Dolphin skin | Shark skin |
| :---: | :---: |
| <img src="docs/theme_preview_dolphin.svg" alt="Cydra Dolphin theme preview with ocean palette, pill shapes and dolphin mascot" width="100%"> | <img src="docs/theme_preview_shark.svg" alt="Cydra Shark theme preview with deep-sea sonar palette, chamfered corners and shark mascot" width="100%"> |

## Hardware and pins

<p align="center">
  <img src="docs/assets/hardware-pinout.svg" alt="Cydra hardware pinout: ESP32 CYD board map and tables for display HSPI, XPT2046 touch, microSD VSPI, BOOT, RGB LED, LDR and backlight" width="100%">
</p>

| Signal | GPIO | Notes |
| --- | --- | --- |
| TFT MISO | 12 | HSPI; boot strapping pin |
| TFT MOSI | 13 | HSPI |
| TFT SCLK | 14 | HSPI |
| TFT CS | 15 | HSPI |
| TFT DC | 2 | HSPI |
| TFT RST | -1 | Tied to board reset; not driven |
| TFT BL | 21 (2.8-inch) / 27 (3.5-inch) | Backlight, PWM via LEDC channel 7 |
| Touch CLK / MOSI / MISO / CS / IRQ | 25 / 32 / 39 / 33 / 36 | XPT2046, bit-banged; IRQ also wakes from deep sleep |
| SD CS / CLK / MOSI / MISO | 5 / 18 / 23 / 19 | VSPI slot, FAT32 |
| RGB status LED | 4 / 16 / 17 | 2.8-inch CYD only; common anode, active low |
| LDR | 34 | 2.8-inch CYD only; auto-brightness input |
| BOOT | 0 | Back/exit, force calibration, wake source |

Both envs set `-DUSE_HSPI_PORT=1` so TFT_eSPI and the microSD slot use separate SPI buses. The CPU runs at 160 MHz; the radio is 2.4 GHz Wi-Fi (802.11 b/g/n, channels 1 to 13) and BLE, with no 5 GHz support. Full pinout, bus, power and clone-board caveats: [docs/HARDWARE.md](docs/HARDWARE.md).

## Troubleshooting

| Problem | What to check |
| --- | --- |
| Blank screen or wrong colours | Wrong panel image or environment. Flash `cyd28` (2.8-inch ILI9341) or `cyd35` (3.5-inch ST7796) to match the board. |
| Touch offset or dead edges | Run `CALIBRATE` (top of the Wi-Fi menu or `TOOLS`), or hold BOOT through the splash. Use `TOUCH READ` to inspect raw values and counters. |
| SD card not detected | FAT32, 32 GB or less; reseat the card. On 3.5-inch, confirm `cyd35` still defines `-DUSE_HSPI_PORT=1`. |
| Dashboard will not load | Join `CYDRA-CONTROL` (default password `cydra123`), then open `http://192.168.4.1:8080` (port 8080). After starting the portal, rejoin the cloned SSID and reopen the same URL. |
| `Pair code needed` or 403 | Enter the 4-digit code shown on the CYD `WEB CTRL` screen. After 8 wrong tries a lockout starts at 30 s (up to 15 min) and the code rotates; reopening `WEB CTRL` issues a new code. |
| Captive login does not pop up | Open a browser manually to a captive probe host; check for private or random MAC, VPN or saved-profile conflicts. Behavior varies by OS and device. |
| Portal clone aborts and control AP returns | The radio refused the target BSSID. Try style `3` (own BSSID) or another target. |
| Deauth shows frames sent but no effect | The client may use 802.11w (PMF) or reconnect instantly. Test with a client you control. |
| Beacon spam shows nothing | Beacons advertise bait names only, with no data service. Use an authorized test client to confirm. |
| Pass Test skips a network | It is in the shared `cydpasstest/fail` cache. Clear it with `CLEAR FAILED` (device) or `RESET` (dashboard). |
| WPS capture shows nothing | The target may have WPS disabled or reject WPS; Pixie skips hidden targets. PIN recovery runs offline with `pixiewps`. |
| Upload fails or port busy | Close `pio device monitor`, check the port (`/dev/ttyUSB0`, `/dev/ttyACM0`, `COMx`), and if needed hold BOOT, tap reset, release BOOT and retry the upload. |
| BLE spam has no visible effect | It only sends non-connectable adverts over a short range; nearby BLE scanners and pairing pop-ups may react. No BLE deauth exists. |
| No status LED or auto-brightness | Both are compiled only for the confirmed 2.8-inch CYD (`ESP32-2432S028R`). They are inactive on the 3.5-inch build. |
| Screen dims or shows the dolphin clock by itself | The screensaver fired. The first tap or BOOT wakes it and is swallowed. Change the backlight timeout in `SYSTEM -> SCREENSAVER`. |
| Dashboard is stuck busy after a bad request | The HTTP handler is bounded and drops slow or partial clients; wait a moment, then reload the page and re-enter the pair code. |

## Roadmap

<p align="center">
  <img src="docs/assets/roadmap.svg" alt="Cydra public roadmap timeline: Field Lens shipped, v0.5.0 Release Pack current, Theme Workshop next and Field Research exploring" width="100%">
</p>

Cydra ships in small, testable increments. The roadmap is indicative; shipped changes are tracked in [RELEASE_NOTES.md](RELEASE_NOTES.md) and [CHANGELOG.md](CHANGELOG.md). No dates or delivery promises.

| Track | State | Notes |
| --- | --- | --- |
| **v0.5.0 Release Pack** | Current | Public artwork and docs, release badge and banners, theme gallery refresh and the sanitized SVG asset pack |
| **Theme Workshop** | Next | More skins with the same engine, a community skin workflow, more mascot variants and shared layout presets |
| **Field Research** | Exploring | Hardware notes and tests, expanded board pinouts, deeper BLE tooling docs, test coverage and guides |

## Project layout

```text
cydra/
├── firmware/cydra/          # cydra.ino, board_io, config, fieldapps, modules, theme, touch, ui, webui, wifi_tests
├── docs/
│   ├── assets/              # README banner, feature grid, diagrams, theme gallery, demo GIF
│   ├── badges/              # local SVG badges used in this README
│   ├── ARCHITECTURE.md      # module map, boot flow, touch and exit model, radio lifecycle, API, persistence
│   ├── FAQ.md               # common questions
│   ├── HARDWARE.md          # boards, pin map, buses, power, serial, flashing, caveats
│   ├── TESTING.md           # build matrix, static checks, manual device test matrix
│   └── *.svg / *.png        # artwork, device mockups, workflow and theme previews
├── tools/
│   ├── make_assets.py       # regenerates artwork and device mockups with Pillow
│   └── render_docs.py       # renders banner, device trio and social preview PNGs
├── dist/                    # merged full-flash images: cydra-cyd28-full.bin, cydra-cyd35-full.bin
├── platformio.ini           # cyd28 and cyd35 environments
├── CHANGELOG.md             # full change history
├── RELEASE_NOTES.md         # release summary, upgrade notes and known limitations
├── CONTRIBUTING.md          # PR scope and checklist
├── SECURITY.md              # private vulnerability reporting
├── CODE_OF_CONDUCT.md       # community expectations
└── LICENSE                  # MIT
```

## Docs and links

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): module map, boot flow, touch and exit model, radio lifecycle, dashboard API, memory and persistence.
- [docs/HARDWARE.md](docs/HARDWARE.md): supported boards, pin map, buses, display and touch behavior, power, serial, flashing, hardware caveats.
- [docs/TESTING.md](docs/TESTING.md): build matrix, static and documentation checks, manual device test matrix.
- [docs/FAQ.md](docs/FAQ.md): short answers on pairing, portals, beacons, SD, field apps, board extras and troubleshooting.
- [CHANGELOG.md](CHANGELOG.md) &middot; [RELEASE_NOTES.md](RELEASE_NOTES.md) &middot; [CONTRIBUTING.md](CONTRIBUTING.md) &middot; [SECURITY.md](SECURITY.md) &middot; [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) &middot; [LICENSE](LICENSE)
- Artwork: `docs/assets/` holds `banner.svg`, `badges.svg`, `pulse.svg`, `feature-grid.svg`, `attacks-showcase.svg`, `portal-flow.svg`, `field-apps.svg`, `web-dashboard.svg`, `architecture.svg`, `theme-gallery.svg`, `screensaver-dolphin.svg`, `hardware-pinout.svg`, `roadmap.svg`, `release-v0.5.0.svg` and `demo-edit.gif`. Existing art remains in `docs/`: `device-trio.png`, `device-ui.svg`, `workflow.svg`, `theme_preview_dolphin.svg`, `theme_preview_shark.svg`, `theme_gallery.svg`, `social-preview.png` and local badges in `docs/badges/`. PNG exports are regenerated with `python3 tools/make_assets.py` and `python3 tools/render_docs.py`.

<details>
<summary><strong>Social preview card</strong></summary>

<p align="center">
  <img src="docs/social-preview.png" alt="Cydra social preview card: 16 tools, 20 themes, one yellow brick" width="100%">
</p>

</details>

## Contributing and security

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) first, keep changes inside the documented authorized-assessment scope, build both `cyd28` and `cyd35`, and update `CHANGELOG.md` for user-visible changes. See [docs/TESTING.md](docs/TESTING.md) for what to verify on hardware.

For security issues in Cydra itself (memory-safety bugs, unexpected network services, dashboard injection, data escaping the device), report privately as described in [SECURITY.md](SECURITY.md). The dashboard is local to the `CYDRA-CONTROL` hotspot, every `/api/*` route requires the pair code, and the default hotspot password `cydra123` should be changed from `SYSTEM -> WEB PASS` before use around other people.

## Authorized testing only

Cydra is a **wireless assessment and diagnostics tool for authorized penetration testing and security research**. It is intended for penetration testers, red teams, security researchers, network administrators and makers who need a small, readable field device without a laptop.

Use it only on networks and devices you own or have explicit, written permission to assess. Do not use it against, surveil, or disrupt networks you do not own. Wireless scanning and transmission are regulated differently in every country; you are responsible for knowing and following the rules where you operate. Several tools transmit management or advertising frames, and captive-portal simulations must only be run in a lab or against devices and users who have agreed to the test.

**Educational use only.** No responsibility is accepted for any misuse, damage, or legal consequences arising from the use of this firmware. No warranty is provided, express or implied.

## Credits

- **Espressif** for the ESP32, the Arduino core and the Wi-Fi and BLE stacks.
- **PlatformIO** for the build system and library management.
- **Bodmer** for TFT_eSPI 2.5.43, which drives both supported panels.
- **h2zero** for NimBLE-Arduino 1.4.3, which powers BLE scan, advertising tests and the HID keyboard.
- **pixiewps** project for offline WPS PIN recovery used alongside the on-screen capture fields.
- **Everyone testing on real CYD hardware** who reports board revisions, clone quirks, panel differences and field results.
- Artwork, UI icons, mascots and diagrams are original and generated in-repo; no third-party images are bundled in the firmware.

## License

MIT, see [LICENSE](LICENSE).
