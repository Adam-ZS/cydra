<div align="center">

<img src="docs/banner.svg" alt="Cydra Field Lens: pocket wireless assessment console for the ESP32 Cheap Yellow Display" width="100%">

<p><strong>A pocket wireless assessment console for the ESP32 Cheap Yellow Display.</strong></p>

<p>
<a href="#whats-new-in-v040"><img src="docs/badges/version.svg" alt="Release v0.4.0"></a>
<a href="#hardware-and-pins"><img src="docs/badges/boards.svg" alt="Boards: 2.8 and 3.5 inch CYD"></a>
<a href="#quick-start"><img src="docs/badges/build.svg" alt="Build: PlatformIO"></a>
<a href="#feature-matrix"><img src="docs/badges/toolkit.svg" alt="Toolkit: 16 tools (14 radio tools + 2 touch diagnostics) and BLE"></a>
<a href="#license"><img src="docs/badges/license.svg" alt="License: MIT"></a>
</p>

<p><a href="#quick-start">Quick start</a> &middot; <a href="#tool-guide">Tool guide</a> &middot; <a href="#phone-dashboard">Phone dashboard</a> &middot; <a href="#docs-and-links">Docs</a> &middot; <a href="#contributing-and-security">Contributing</a></p>

</div>

> [!WARNING]
> **Authorized testing only.** Use Cydra only on networks and devices you own or have explicit, written permission to assess. **Educational use only.** No responsibility is accepted for any misuse, damage, or legal consequences arising from the use of this firmware. No warranty is provided, express or implied. Wireless transmission is regulated differently in every country; you are responsible for knowing and following the rules where you operate.

**Cydra** turns a yellow ESP32 CYD board into a self-contained 2.4 GHz wireless assessment console: a terminal-style touch UI, 16 tools in the Wi-Fi/touch menu (14 radio tools plus CALIBRATE and TOUCH READ), a captive-portal workflow, WPS survey and capture, BLE scan, spam and HID keyboard, a phone dashboard served from the board's own hotspot, 20 runtime themes, an SD browser, diagnostics and six games. Everything runs on the board: no laptop, no cloud account, no telemetry, no external service. Every icon, tile and the Cydra lens mark is drawn in code.

## Why Cydra

![Why Cydra](docs/features-grid.svg)

- **No companion app.** Tool logic, captive DNS/HTTP portal, credential store and dashboard all live in firmware. A phone, if used at all, is just a browser on the board's private hotspot.
- **Touch-first with a hard exit.** Finger-sized 46 px rows, a full-width header X that acts as back on tool screens, and BOOT that always exits.
- **Two panels, one codebase.** `cyd28` for the 2.8" ILI9341 board (320x240 landscape) and `cyd35` for the 3.5" ST7796 board (480x320 landscape).
- **On-board storage only.** Settings and saved logins stay in NVS. The SD card gets a browser and a `/cyd-log.txt` session marker, never credential values.

## Feature matrix

| Area | Tools | Highlights |
| --- | --- | --- |
| **2.4 GHz survey** | WI-FI SCAN, PROBE SNIFF, CHANNEL MAP, DEAUTH IDS | SSID, channel, RSSI, encryption, hidden APs; 13-channel bars |
| **Deauth + frame tests** | DEAUTH FLOOD / TARGET DEAUTH, BEACON SPAM, AUTH FLOOD, PROBE FLOOD | Channel hopping, unicast kicks, rotating reason codes, random MACs and SSIDs |
| **Evil Portal** | CAPTIVE CLONE, DEAUTH CLONE, NEW SSID + PAGE | Stored-key WPA2 exact clone, exact open clone for open targets, or open `<SSID> Guest` fallback; calm and quiet windows; direct captive probes |
| **Pass Test + creds** | PASS TEST, SAVED CREDS, failed-BSSID cache | 5-key device sweep, 12-key dashboard sweep, shared NVS cache, NVS credential log |
| **WPS** | WPS SCAN, WPS CAPTURE | 15 s passive survey; EAPOL rail and registrar public key on screen; offline `pixiewps` on a PC |
| **BLE** | BLE SCAN, BLE SPAM, BLE KEYS | Advert scan, Apple / Fast Pair / Swift Pair spam modes, HID keyboard `CYDRA KEYS` |
| **Phone dashboard** | `CYDRA-CONTROL` hotspot on `:8080` | Pair-code API, grouped cards, portal twin styles, 13-channel bars, Pass Test, WPS, saved creds, SD, Snake, FX |
| **Device + UI** | THEME, BRIGHTNESS, CALIBRATE, TOUCH READ, COLOR TEST, SMILEY TEST, SYSTEM INFO, ABOUT, OPEN WIFI | 20 full-skin themes with live preview, calibration wizard, diagnostics, deep sleep, reboot |
| **Storage** | SD CARD, field log | FAT32 up to 32 GB, folder browsing, `/cyd-log.txt` session markers |
| **Arcade** | SNAKE, ORBIT, MATRIX, PONG, REACTION, MEMORY | Swipe, drag and tap controls; best scores in NVS |

## What's new in v0.4.0

- **Theme engine and 20 themes.** All 20 themes now render full skins: explicit contrast-checked palettes, background patterns, panel and button shapes, border ornaments, icon glyphs, header and footer styles and original procedural mascots. Legacy indices 0 to 17 are upgraded (including the light **White** theme); new themes append at 18 **Dolphin** (ocean palette, waves and bubbles, pill shapes, wave header and footer, animated dolphin) and 19 **Shark** (deep-sea sonar palette, sonar rings, teeth and scanlines, chamfered corners, fin header, hazard footer, animated shark). Saved theme indices keep their NVS slots.
- **Phone dashboard redesigned.** Sticky status header (mode, frames, live channel), grouped cards, confirmation modals, toast feedback, 13-channel bars, dedicated Pass Test, WPS, Saved Credentials, SD and Device cards. `SAVE SESSION MARKER` writes only a timestamp, firmware version and entry count to `/cyd-log.txt`.
- **Device Evil Portal upgrades.** A stored key raises a WPA2 clone with the exact SSID and target BSSID; open targets get an exact open clone, hidden targets with a typed name stay hidden on their own BSSID, and other targets with no stored key fall back to an open `<SSID> Guest` AP with its own BSSID. Adds a 2 s calm window, 8 s quiet after a join or auth/assoc frame, 6 s after a capture, pinned channel, 100 TU beacons, max TX restored on exit, DNS TTL 2 s, direct answers for Android/iOS/Windows captive probes, hidden-target SSID entry, and a confirmation page that never echoes the submitted key.
- **Dashboard portal twins.** Known-key WPA2 clone (exact SSID), or four open twin styles: same name (space), invisible twin, guest suffix, and clone BSSID with a MAC swap that restores the control AP MAC when the portal stops. Starting the portal moves the control AP to the clone: rejoin it and reopen `192.168.4.1:8080`.
- **Deauth and frame fixes.** Unicast kicks use the client's received channel with rotating reason codes; TARGET DEAUTH kicks observed clients with unicast frames and falls back to a broadcast deauth from the target BSSID while no client has been seen. Probe and Auth floods write little-endian sequence fields; Probe Flood sends a random MAC and a fresh random SSID (4-12 printable characters) per frame with the DS parameter set to the live channel.
- **Shared Pass Test failed-BSSID cache.** Device sweeps and dashboard sweeps now read and write the same NVS list under `cydpasstest/fail`, so a BSSID that failed on one side is skipped on the other. `CLEAR FAILED` on the device and `RESET` on the dashboard both clear it.
- **WPS polish.** WPS capture shows EAPOL progress (M1 to M8 rail), frame count and the registrar public key on screen only (no serial dump; PIN recovery is offline). WPS scan results page through the right gutter, Pixie skips hidden targets, and dashboard WPS scan parks on the control channel while a phone is associated.
- **BLE SPAM.** New entry in the BLE menu with `APPLE`, `FASTPAIR`, `SWIFTPAIR` and `ALL` modes. Non-connectable adverts rotate about every 100 ms; tap cycles the mode, X or BOOT exits. BLE scope stays scan, advertising and HID: there is no BLE deauth or connection sniffing.
- **Games upgraded.** Pong drag-anywhere paddle with quick-tap serve and pause; Snake swipe steering with a two-turn buffer, tap pause and saved best; Orbit tap-to-reverse with nodes and mines; Matrix tap-column surges; Reaction session and all-time best; Memory 4x4 tile match with saved best.
- **3.5-inch SPI fix.** `cyd35` sets `-DUSE_HSPI_PORT=1` so TFT_eSPI stays on HSPI and the microSD slot's VSPI bus stays free.

Full history: [CHANGELOG.md](CHANGELOG.md) and [RELEASE_NOTES.md](RELEASE_NOTES.md).

## Quick start

### Hardware

| Board | Env | Panel | Landscape UI | Backlight | Extra |
| --- | --- | --- | --- | --- | --- |
| ESP32-2432S028R (2.8" CYD) | `cyd28` | ILI9341 | 320x240 | GPIO 21 | microSD (optional) |
| ESP32-3248S035 (3.5" CYD) | `cyd35` | ST7796 | 480x320 | GPIO 27 | microSD (optional) |

You need a USB data cable (some cables are charge-only) and optionally a FAT32 microSD card of 32 GB or less. Both builds assume the standard CYD pin map in [Hardware and pins](#hardware-and-pins).

### Build and flash with PlatformIO

```bash
git clone https://github.com/Adam-ZS/cydra.git
cd cydra

# 2.8" CYD
pio run -e cyd28
pio run -e cyd28 -t upload

# 3.5" CYD
pio run -e cyd35
pio run -e cyd35 -t upload

# serial log at 115200 baud
pio device monitor
```

- **Requirements:** PlatformIO Core, Python 3, and the USB serial driver for your board (CP210x or CH340). Libraries are pinned by PlatformIO: `TFT_eSPI 2.5.43` and `NimBLE-Arduino 1.4.3`.
- **Cache inside the repo:** `PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28`.
- **Custom port:** add `--upload-port /dev/ttyUSB0` (or `COMx` on Windows).
- **No `pio` on PATH:** use the PlatformIO virtualenv binary, for example `.venv/bin/pio`.
- **Arduino IDE:** install **TFT_eSPI** and **NimBLE-Arduino**, open `firmware/cydra/cydra.ino` for **ESP32 Dev Module**, and mirror the `-D` flags from `platformio.ini` for your board into TFT_eSPI's `User_Setup.h` (driver, resolution, pins, `USE_HSPI_PORT`). PlatformIO is the supported path.

### Prebuilt firmware and merged images

Each release ships a merged full-flash image for both panels. Flash at offset `0x0`:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 dist/cydra-cyd28-full.bin
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 dist/cydra-cyd35-full.bin
```

Use the image that matches your panel. A full image replaces the bootloader and partition table, so back up anything stored on the board first. Flashing the wrong panel image can leave the display dark or distorted.

Optional: build your own merged image from a PlatformIO build:

```bash
esptool.py --chip esp32 merge_bin -o cydra-cyd28-full.bin \
  --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 .pio/build/cyd28/bootloader.bin \
  0x8000 .pio/build/cyd28/partitions.bin \
  0x10000 .pio/build/cyd28/firmware.bin
```

Swap `cyd28` for `cyd35` for the 3.5" board. For a clean NVS state, run `esptool.py --chip esp32 --port PORT erase_flash` before uploading again (this wipes calibration, theme, password, scores and saved creds).

## First boot and controls

1. **Power on.** The splash shows boot self-test lines for panel size and touch calibration (stored or fallback), lists storage and radios as unchecked, then runs touch calibration if needed and lands on the home screen.
2. **Calibrate if asked.** On first boot, or whenever BOOT is held through the splash, the touch wizard opens: tap each corner crosshair exactly, then finish the fast tap battery. The mapping is stored in NVS and survives a reflash.
3. **Pick a category.** The home grid has four tiles: `WI-FI` (16 tools: 14 radio tools plus CALIBRATE and TOUCH READ), `BLE` (advert scan), `TOOLS` (games, SD, BLE keys, display tests) and `SYSTEM` (info, themes, brightness, web control, deep sleep, reboot).
4. **Start the phone dashboard (optional).** `SYSTEM -> WEB CTRL` raises the `CYDRA-CONTROL` hotspot and shows a 4-digit pair code. Join the hotspot with password `cydra123` and open `http://192.168.4.1:8080`.

![Cydra field workflow](docs/workflow.svg)

| Action | Result |
| --- | --- |
| Tap a tile or menu row | Open that category or tool |
| Tap the header X (or anywhere on the top strip) | Back one level; works inside tools and games |
| Press BOOT | Back / skip / stop / exit; cancels deep sleep countdown |
| Hold BOOT through the boot splash | Force the touch calibration wizard |
| Drag a list vertically | Scroll; tap the right gutter to page on paged lists |
| Swipe in Snake, drag in Pong, tap in Orbit / Matrix / Reaction / Memory | Game controls; X or BOOT leaves |

Menus paint an amber frame on touch-down and wait for the finger to lift before returning, so a slow tap never opens two screens. Lists show a live scroll bar and a `first-last/total` footer.

> **Default hotspot password is `cydra123`.** Change it from `SYSTEM -> WEB PASS` before using the dashboard around other people. The new password must be 8-10 printable characters with no spaces and takes effect after a reboot. The 4-digit pair code is regenerated each time `WEB CTRL` opens; every `/api/*` call requires it, and 8 wrong codes lock pairing for 30 seconds.

## Device UI

![Cydra device UI](docs/device-ui.svg)

- **Header band:** title, round amber X back button, and the Cydra aperture mark. On the home screen the header also carries the brand, a small animated globe and a version (or `AP ON`) pill.
- **Home grid:** 2x2 jumbo tiles with index chips, labels, subtitles and line glyphs. Theme layout flag can switch the same grid to flat Flipper-style rows.
- **Lists:** 46 px card rows with index chips and chevrons; the right gutter shows pager arrows, a live knob and the page range in the footer.
- **Every pixel is code:** the lens mark, icons, splash progress bar, colour bars and smiley are drawn with TFT_eSPI primitives. There are no image files in the firmware.

## Tool guide

Menus are listed in on-device order inside the `WI-FI / TOUCH` menu (16 items: 14 radio tools plus CALIBRATE and TOUCH READ), the `BLUETOOTH` menu, the `TOOLS` menu and the `SYSTEM` menu. Every tool exits on the header X, a tap where noted, or BOOT.

### Wi-Fi survey and touch

- **CALIBRATE:** corner targets plus a fast tap battery. Stored in NVS. Also available from `TOOLS` and at the top of the Wi-Fi menu so a drifting panel can always be recovered.
- **TOUCH READ:** live raw and mapped coordinates for validating the panel and finding dead zones or edge drift.
- **OPEN WIFI:** lists open 2.4 GHz access points only, joins the selected one, then shows the IP and signal strength. Useful for connectivity checks.
- **WI-FI SCAN:** passive 2.4 GHz survey listing SSID, channel, RSSI and encryption; hidden networks show as `<hidden>`. The radio is 2.4 GHz only (channels 1-13), so a dual-band router's 5 GHz SSID appears here via its 2.4 GHz radio; see [docs/FAQ.md](docs/FAQ.md). Tap anywhere to rescan, scroll the list with a drag or the gutter, BOOT exits.
- **PROBE SNIFF:** collects probe requests from nearby clients (MAC, SSID, RSSI), hopping channels every 150 ms into a paged rolling list.
- **CHANNEL MAP:** live frame density for channels 1 to 13. Taller bars mean a busier channel; useful for picking a quiet channel before an engagement.
- **DEAUTH IDS:** counts deauthentication and disassociation frames around you and keeps recent events with channel and subtype.

### Deauth, beacon and frame tests

- **DEAUTH FLOOD / TARGET DEAUTH** (submenu): `DEAUTH FLOOD` hops channels 1 to 13, sniffs clients and sends broadcast plus client deauthentication kicks to every learned AP. `TARGET DEAUTH` picks one AP, sniffs its clients on that channel, and sends unicast deauth/disassoc kicks using the client's received channel with rotating reason codes to clients it has observed on that AP; while no client has been seen it sends a broadcast deauth from the target BSSID as fallback. Both report frames sent and clients seen and stop on tap or BOOT.
- **BEACON SPAM:** generates beacon frames with a spoofed BSSID per bait name and a rotating SSID list, hopping channels 1 to 13.
- **AUTH FLOOD:** scans for an AP, pins its channel, and sends authentication frames with rotating random MACs and little-endian sequence fields.
- **PROBE FLOOD:** hops channels starting at 6 (200 ms dwell) and sends probe requests with a random MAC, a fresh random SSID (4-12 printable characters), the live DS channel and little-endian sequence fields.

**Behavior notes:** clients using 802.11w (PMF) may ignore deauth and disassoc frames, and some devices simply roam or reconnect. Auth and Probe floods are table/behavior load tests and rarely disconnect anyone reliably. Counters and effects depend on channel, regulatory domain and nearby hardware. Use these tools only against networks and clients you are authorized to test.

### Evil Portal

The `EVIL PORTAL` menu offers three modes:

- **CAPTIVE CLONE:** scans, lets you pick a target (hidden targets accept a typed SSID), and raises a clone. When a valid key for the target is stored (from Saved Creds or Pass Test), the clone is WPA2 with the exact SSID and target BSSID so a phone's saved profile can auto-join. An open target gets an exact open clone with the target SSID and BSSID. A hidden target with a typed name keeps that SSID hidden on its own BSSID. Any other non-open target with no stored key becomes an open AP named `<SSID> Guest` (trimmed to 32 bytes) with its own BSSID, so a saved WPA2 profile is not collided with. While the clone is empty it kicks real-AP clients unicast-first with short broadcast fallback; once a guest joins, broadcasts stop and only unicast kicks for remaining real-AP clients continue.
- **DEAUTH CLONE:** the same clone with a faster deauth cadence (120 ms gap when empty, 240 ms unicast when a guest is present). It never broadcasts while a guest is on the clone.
- **NEW SSID + PAGE:** raises an unrelated SSID with a choice of six provider-style login pages; sends no deauth.

![Evil Portal flow](docs/evil-twin-flow.svg)

How the portal behaves:

- **Calm and quiet windows.** A clone starts with a 2 s calm window (2.5 s on the dashboard). After a join or auth/assoc frame, kicks hold for 8 s; after a capture they hold for 6 s. The target channel is pinned (re-pinned if it drifts), beacons stay at 100 TU, and TX power is raised to the hardware cap and restored on exit. Open device clones add extra raw beacons; WPA2 clones skip them so phones see no security mismatch.
- **Captive handling.** The device portal answers Android, iOS and Windows captive probe paths with the login page directly, accepts form posts on every probe host, replies with an OS-matched success page after capture so the phone stops flagging the network, points DHCP DNS option 6 at the portal and serves wildcard DNS with a 2 s TTL.
- **iOS and client quirks.** Some phones need a manual browser open or a tap on the captive sheet before the login page appears. Clients with randomized/private MAC addresses, VPNs or saved-profile conflicts may not auto-join; behavior varies by OS version and device.
- **Capture visibility.** The device keeps a live four-row capture rail for the current session. The dashboard portal card lists visitor IP and OS, and captured keys appear under Saved Credentials. Victim-facing pages never display captured keys, and the confirmation page never echoes the submitted key. Default builds do not print captured values to serial. Exiting restores the factory softAP MAC and radio settings.

### Pass Test and credentials

- **PASS TEST (device):** menu offers `RUN SWEEP` and `CLEAR FAILED`. A sweep scans up to 24 visible networks and tries `12345678`, `123456789`, `1234567890`, `password` and `11111111` against each secured AP: up to 3.8 s per key with a 1.2 s early-fail grace; open APs get one 3 s test. Failed BSSIDs are stored in NVS under `cydpasstest/fail` and skipped on later sweeps (`CLEAR FAILED` wipes the list). Matches are written to Saved Creds. Stop any time with BOOT or a tap.
- **Shared cache:** the dashboard Pass Test reads and writes the same `cydpasstest/fail` list; `RESET` on the dashboard card clears it for both.
- **SAVED CREDS:** shows logins saved by the portal or Pass Test, newest first, ten rows per page, stored in NVS under `cydsavedLogins`. The gutter pages; tapping asks `KEEP` or `CLEAR ALL`.
- **No cloud, no upload:** credential values stay on the board. Export is manual from the device screen; the SD card and `/cyd-log.txt` never receive credential values.

### WPS

- **WPS SCAN:** passive 15 s sweep of channels 1 to 13 for the WPS vendor information element in beacons, then lists SSID, channel and RSSI. Results page through the right gutter; tap rescans.
- **WPS CAPTURE:** scans up to 9 s for WPS APs (hidden targets are skipped), lets you pick a named target, then starts a WPS session and sniffs EAPOL/WPS frames for up to 60 s. The screen shows capture status, the M1 to M8 message rail, the EAPOL frame count and the first bytes of the registrar public key. Captured fields are shown on screen only; they are not dumped to serial in default builds. The ESP32 SDK has no registrar API, so PIN recovery is an offline step: use `pixiewps` on a PC with the collected values. Many modern APs disable WPS or reject WPS handshakes, so results depend on the target.

### BLE

- **BLE SCAN:** continuous passive BLE advertising scan. Results are paged; tap the side of the screen to page, X or BOOT exits.
- **BLE SPAM:** advertising stress test with four modes: `APPLE` (proximity pairing), `FASTPAIR` (Google Fast Pair), `SWIFTPAIR` (Microsoft Swift Pair) and `ALL` (rotates every 100 ms). Sends non-connectable adverts and counts packets sent; tap cycles the mode, X or BOOT exits.
- **BLE KEYS:** BLE HID keyboard advertising as `CYDRA KEYS` with an on-screen lowercase and digit QWERTY keyboard (number row, QWERTY rows, punctuation, SPACE, DEL, ENTER) plus a `TEST` button that types `test`. Pair it from a host's Bluetooth settings. `TAP = TYPE`, `BOOT = EXIT`.
- **Limits:** Cydra covers BLE scan, advertising tests and HID keyboard only. There is no BLE deauth/jamming, no GATT connection sniffing and no BLE exploit tooling. Advertising floods only affect nearby BLE scanners and pairing pop-ups, over a short range.

### Tools: arcade, SD and display tests

The `TOOLS` menu holds `GAMES`, `SD CARD`, `BLE SCAN`, `BLE KEYS`, `SMILEY TEST`, `CALIBRATE`, `COLOR TEST` and `TOUCH READ`.

- **SD CARD:** pages through the card root, opens folders and appends a short session marker to `/cyd-log.txt` (firmware version, free heap, whether credentials are on file). Uses the VSPI slot: CS 5, CLK 18, MOSI 23, MISO 19. FAT32, 32 GB or less.
- **COLOR TEST:** full-screen bars for checking panel tint and dead pixels. **SMILEY TEST:** display proof-of-life with a blink animation. **TOUCH READ / CALIBRATE:** as above.

| Game | Controls | Saved |
| --- | --- | --- |
| **SNAKE** | Swipe to steer (20 px threshold, two-turn buffer), tap to pause | Best score in NVS |
| **ORBIT** | Tap to reverse the satellite; collect green nodes, dodge red mines | Best orbit in NVS |
| **MATRIX** | Tap a column to drop a bright surge on falling glyph rain | None |
| **PONG** | Drag anywhere to move the paddle, quick tap serves and pauses | None |
| **REACTION** | Tap as soon as the stage turns green | Session and all-time best |
| **MEMORY** | Tap to flip 4x4 tiles, clear matched pairs | Best run in NVS |

### System

- **SYSTEM INFO:** chip model and revision, CPU cores and clock, flash size, sketch size, free heap and low-water mark, uptime, die temperature, reset reason, SDK version and MAC.
- **ABOUT:** version, build and feature summary.
- **THEME:** 20 runtime themes (see [Themes](#themes)).
- **BRIGHTNESS:** dim to full (floor 24 of 255); persisted in NVS under `cydset`.
- **WEB CTRL:** starts the `CYDRA-CONTROL` hotspot, HTTP server on port 8080 and a fresh 4-digit pair code.
- **WEB PASS:** changes the hotspot password (8-10 printable characters, no spaces, stored in full, applied after reboot; masked on screen).
- **DEEP SLEEP:** radios and backlight off; wake by touching the screen (GPIO 36) or pressing BOOT (GPIO 0). BOOT cancels the countdown.
- **REBOOT:** clean restart.

## Phone dashboard

![Cydra phone dashboard mockup](docs/dashboard-mockup.svg)

`SYSTEM -> WEB CTRL` turns the CYD into an access point named `CYDRA-CONTROL` (channel 6, up to 8 stations). Join it with the hotspot password (default `cydra123`), open `http://192.168.4.1:8080`, and enter the 4-digit pair code shown on the device the first time. The page is served entirely by the board; nothing leaves the local hotspot.

- **Header and live status:** sticky header with mode, frame count, live channel, pair chip and an online pill. The status card shows probes, deauth, disassoc and portal hits plus `STOP ALL`.
- **Cards:** `SCAN & NETWORKS` (scan, select target), `ACTIVE RADIO TESTS` (deauth flood, beacon spam, auth flood, probe flood, beacon off, stop tests), `EVIL PORTAL` (style picker, target, start/stop, visitors), `RECON & CHANNEL MAP` (probe sniff, channel map, deauth IDS, 13 channel bars), `PASS TEST`, `WPS SCAN & CAPTURE`, `SAVED CREDENTIALS`, `DEVICE & SECURITY` (hotspot info, password change, brightness MAX/MED/LOW, reboot), `SD CARD & LOGS` (`READ SD`, `SAVE SESSION MARKER`), and `SNAKE & DEVICE FX` (canvas Snake plus GLOBE, RADAR, COLOUR WASH, STOP FX).
- **Portal on the dashboard:** with a stored key for the selected non-open network, the portal clones it as WPA2 with the exact SSID so saved profiles auto-join. Without a key, the `STYLE` picker offers four open twins: `Same name (space)`, `Invisible twin` (zero-width suffix), `Guest suffix` (`_Guest`) and `Clone BSSID` (exact SSID plus target BSSID; warns when the target is locked with no saved key). Clone BSSID uses a MAC swap (the ESP32 radio must accept the target MAC), forces the clone onto the target channel after `softAP()`, and restores the control AP MAC when the portal stops. The portal starts with a 2.5 s calm window, pauses kicks on STA-list changes, station events, auth/assoc frames and captures, and keeps kicks unicast to real-AP clients and adds a broadcast fallback only when no guest is on a non-exact-BSSID clone.
- **Portal switch:** starting the portal replaces the control AP with the clone. Rejoin the cloned SSID and open `http://192.168.4.1:8080` again; stopping the portal restores `CYDRA-CONTROL` on channel 6. The API reply is sent before the switch so the request completes first.
- **Dashboard Pass Test:** runs a 12-key list (`12345678`, `123456789`, `1234567890`, `password`, `password1`, `qwerty123`, `11111111`, `00000000`, `admin123`, `1234abcd`, `12345678a`, `internet`). Open networks get a 3.5 s association wait; secured networks step at 6.5 s per key. Hits go to Saved Creds; failures share the on-device failed-BSSID cache, and `RESET` clears it.
- **Hopping while connected:** with a phone on the control AP, hop engines keep the AP parked on its home channel and take 40 ms peeks at each other channel in turn; with no client they hop continuously across 1-13. WPS scan (6 s, 420 ms per channel) parks on the home channel and peeks while a phone is connected.
- **Pairing security:** every `/api/*` route requires the pair code shown on the CYD; missing or wrong codes return `403 {"ok":false}`. After 8 wrong tries pairing locks for 30 s, and the code is regenerated each time `WEB CTRL` opens.
- **`SAVE SESSION MARKER`:** appends a short header to `/cyd-log.txt` on the card: timestamp, firmware version and credential-entry count. Credential values stay in NVS and never reach SD.

## Architecture

![Cydra architecture](docs/architecture.svg)

The firmware is one Arduino sketch split into modules: `ui.cpp` (theme-aware drawing, touch, menus and exits), `modules.cpp` (Wi-Fi scan, BLE, SD browser, diagnostics, games), `wifi_tests.cpp` (device 2.4 GHz tools and shared capture rail), `webui.cpp` (control AP, pair-gated HTTP API, dashboard and server-side portal), `theme.cpp` (20 themes) and `touch.cpp` (bit-banged XPT2046 driver with smoothing). NVS holds settings, scores and saved credentials; the microSD card holds user files and the log marker. Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Themes

`SYSTEM -> THEME` switches the whole look at runtime and stores the pick in NVS. The picker pages all 20 rows through the right gutter, draws background / accent / secondary swatches and marks the active look `NOW`; tapping a row previews it live with a `n/20` counter. The preview screen shows six swatches (background, panel, text, accent, amber, bad) with hex values and `KEEP` / `CANCEL`; X or BOOT restores the previous look.

Twenty themes ship: **Field Lens, Flipper, Penguin, Default, White, Dark Gray, Red, Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight, Purple, Magenta, Pink, Dolphin, Shark.** Indices 0 to 17 are the upgraded legacy palettes (Flipper and Penguin keep their flat and card layouts and header character, and White is the light theme). Each carries an explicit 15-colour palette that is already contrast-checked, plus full-skin descriptors: background pattern, panel and button shape, border ornament, icon glyphs, header, footer and tile style, brand tag and animated mascot. Index 18, **Dolphin**, is an ocean skin with waves and bubbles, pill-shaped panels and buttons, a wave header and footer and an original procedural dolphin. Index 19, **Shark**, is a deep-sea sonar skin with sonar rings, teeth and scanlines, chamfered corners, a fin header, hazard footer and an original procedural shark. NVS indices 0 to 17 are unchanged, so saved picks survive the update.

![Cydra 20-theme gallery](docs/theme_gallery.svg)

**Dolphin skin** (waves, bubbles, pill chrome, sonar rings, procedural mascot)

![Dolphin theme preview](docs/theme_preview_dolphin.svg)

**Shark skin** (sonar palette, teeth, chamfer chrome, fang header, hazard footer)

![Shark theme preview](docs/theme_preview_shark.svg)

## Hardware and pins

| Signal | GPIO | Notes |
| --- | --- | --- |
| TFT MISO | 12 | HSPI; boot strapping pin |
| TFT MOSI | 13 | HSPI |
| TFT SCLK | 14 | HSPI |
| TFT CS | 15 | HSPI |
| TFT DC | 2 | HSPI |
| TFT RST | -1 | Tied to board reset; not driven |
| TFT BL | 21 (2.8") / 27 (3.5") | Backlight, PWM |
| Touch CLK / MOSI / MISO / CS / IRQ | 25 / 32 / 39 / 33 / 36 | XPT2046, bit-banged; IRQ also wakes from deep sleep |
| SD CS / CLK / MOSI / MISO | 5 / 18 / 23 / 19 | VSPI slot, FAT32 |
| BOOT | 0 | Back/exit, force calibration, wake source |

Both envs set `-DUSE_HSPI_PORT=1` so TFT_eSPI and the microSD slot use separate SPI buses. CPU runs at 160 MHz; 2.4 GHz Wi-Fi and BLE only (no 5 GHz). Full pinout, power and hardware caveats: [docs/HARDWARE.md](docs/HARDWARE.md).

## Troubleshooting

| Problem | What to check |
| --- | --- |
| Blank screen or wrong colours | Wrong panel image/env. Flash `cyd28` (2.8" ILI9341) or `cyd35` (3.5" ST7796) to match the board. |
| Touch offset or dead edges | Run `CALIBRATE` (top of Wi-Fi menu or TOOLS), or hold BOOT through the splash. |
| SD card not detected | FAT32, 32 GB or less; reseat the card. On 3.5", confirm `cyd35` still defines `-DUSE_HSPI_PORT=1`. |
| Dashboard will not load | Join `CYDRA-CONTROL` (default password `cydra123`), then open `http://192.168.4.1:8080` (port 8080). After starting the portal, rejoin the cloned SSID and reopen the same URL. |
| `Pair code needed` / 403 | Enter the 4-digit code shown on the CYD's `WEB CTRL` screen. After 8 wrong tries wait 30 s; reopening `WEB CTRL` issues a new code. |
| Captive login does not pop up | Open a browser manually to a captive probe host; check for private/random MAC, VPN or saved-profile conflicts. Behavior varies by OS and device. |
| Deauth shows frames sent but no effect | Client may use 802.11w (PMF) or reconnect instantly. Test with a client you control. |
| Pass Test skips a network | It is in the shared `cydpasstest/fail` cache. Clear it with `CLEAR FAILED` (device) or `RESET` (dashboard). |
| WPS capture shows nothing | Target may have WPS disabled or reject WPS; Pixie skips hidden targets. PIN recovery runs offline with `pixiewps`. |
| Upload fails or port busy | Close `pio device monitor`, check the port (`/dev/ttyUSB0`, `/dev/ttyACM0`, `COMx`), and if needed hold BOOT, tap reset, release BOOT and retry the upload. |
| BLE spam has no visible effect | It only sends non-connectable adverts over a short range; nearby BLE scanners and pairing pop-ups may react. No BLE deauth exists. |

## Project layout

```text
cydra/
├── firmware/cydra/         # cydra.ino, ui, modules, wifi_tests, webui, theme, touch, config
├── docs/                   # SVG artwork + diagrams, PNG exports, ARCHITECTURE / HARDWARE / TESTING / FAQ
│   └── badges/             # local SVG badges used in this README
├── tools/
│   ├── make_assets.py      # regenerates the PNG art in docs/
│   └── render_docs.py      # renders banner, device trio and social preview PNGs
├── dist/                   # merged full-flash images: cydra-cyd28-full.bin, cydra-cyd35-full.bin
├── platformio.ini          # cyd28 and cyd35 environments
├── CHANGELOG.md            # full change history
├── RELEASE_NOTES.md        # release summary
├── CONTRIBUTING.md         # PR scope and checklist
├── SECURITY.md             # private vulnerability reporting
└── LICENSE                 # MIT
```

## Docs and links

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): module map, boot flow, touch and exit model, radio lifecycle, dashboard API, memory and persistence.
- [docs/HARDWARE.md](docs/HARDWARE.md): supported boards, pin map, buses, display and touch behavior, power, serial, flashing, hardware caveats.
- [docs/TESTING.md](docs/TESTING.md): build matrix, static and documentation checks, manual device test matrix.
- [docs/FAQ.md](docs/FAQ.md): short answers to common questions.
- [CHANGELOG.md](CHANGELOG.md) &middot; [RELEASE_NOTES.md](RELEASE_NOTES.md) &middot; [CONTRIBUTING.md](CONTRIBUTING.md) &middot; [SECURITY.md](SECURITY.md) &middot; [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) &middot; [LICENSE](LICENSE)
- Artwork: `docs/banner.svg`, `docs/features-grid.svg`, `docs/device-ui.svg`, `docs/evil-twin-flow.svg`, `docs/dashboard-mockup.svg`, `docs/architecture.svg`, `docs/workflow.svg`, `docs/social-preview.svg`, `docs/badges/*.svg`. PNG exports (`docs/banner.png`, `docs/device-trio.png`, `docs/social-preview.png`) are regenerated with `python3 tools/make_assets.py` and `python3 tools/render_docs.py`.

## Contributing and security

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) first, keep changes inside the documented authorized-assessment scope, build both `cyd28` and `cyd35`, and update `CHANGELOG.md` for user-visible changes. See [docs/TESTING.md](docs/TESTING.md) for what to verify on hardware.

For security issues in Cydra itself (memory-safety bugs, unexpected network services, dashboard injection, data escaping the device), report privately as described in [SECURITY.md](SECURITY.md). The dashboard is local to the `CYDRA-CONTROL` hotspot, every `/api/*` route requires the pair code, and the default hotspot password `cydra123` should be changed from `SYSTEM -> WEB PASS` before use around other people.

## Authorized testing only

Cydra is a **wireless assessment and diagnostics tool for authorized penetration testing and security research**. It is intended for penetration testers, red teams, security researchers, network administrators and makers who need a small, readable field device without a laptop.

Use it only on networks and devices you own or have explicit, written permission to assess. Do not use it against, surveil, or disrupt networks you do not own. Wireless scanning and transmission are regulated differently in every country; you are responsible for knowing and following the rules where you operate. Several tools transmit management or advertising frames, and captive-portal simulations must only be run in a lab or against devices and users who have agreed to the test.

**Educational use only.** No responsibility is accepted for any misuse, damage, or legal consequences arising from the use of this firmware. No warranty is provided, express or implied.

## License

MIT, see [LICENSE](LICENSE).
