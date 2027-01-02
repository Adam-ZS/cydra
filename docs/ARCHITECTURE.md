# Cydra architecture

This document describes the public Cydra firmware in `firmware/cydra/`. It
covers the module boundaries, boot flow, input and exit model, radio
lifecycles, phone dashboard, and the storage and memory strategy. It does not
describe any other build or private variant.

For the user-facing tool guide see [README.md](../README.md). For board and
pinout details see [HARDWARE.md](HARDWARE.md). For build and test commands see
[TESTING.md](TESTING.md).

## Firmware module map

| Path | Responsibility |
| --- | --- |
| `firmware/cydra/cydra.ino` | Arduino entry points (`setup`, `loop`) and the menu tree: `wifiMenu`, `bleMenu`, `toolsMenu`, `gamesMenu`, `fieldAppsMenu`, `systemMenu`, plus `highScores` and `screensaverMenu`. Owns the SYSTEM screens for brightness, AP password, screensaver, auto-brightness, status LED, deep sleep, and reboot. |
| `firmware/cydra/config.h` | Firmware version, touch pins and fallback mapping, onboard-extras flags (`CYD_HAS_RGB_LED`, `CYD_HAS_LDR` for the confirmed 2.8" pinout), idle/auto-bright constants, runtime palette handles (`extern uint16_t C_*`), and shared layout constants. TFT driver and pins are injected through `platformio.ini` build flags. |
| `firmware/cydra/board_io.h/.cpp` | Onboard extras for the confirmed 2.8" CYD: non-blocking RGB status LED patterns (boot, idle, scan, portal, error) on GPIO 4/16/17 and smoothed LDR auto-brightness on GPIO 34. Persists `led`, `ledbri`, `autob` in `cydset`; compiles out on the 3.5" build. |
| `firmware/cydra/fieldapps.h/.cpp` | Standalone field utilities drawn through `UI`: `STOPWATCH`, `TIMER`, `DICE`, and `PASSWORD GEN`. No radio access and no storage. |
| `firmware/cydra/touch.h/.cpp` | `TouchXPT`, a bit-banged XPT2046 driver. Throttled polling, median-of-three axis sampling with retry on noisy spread, Z1/Z2 pressure gate, IRQ dropout bridge, release debounce, jitter hysteresis, drag/long-press/swipe helpers, `TouchStats` counters, and calibration validation plus load/save in NVS. |
| `firmware/cydra/ui.h/.cpp` | `UI`, which owns `TFT_eSPI` and `TouchXPT`. Display init, backlight PWM, skin-aware soft surfaces, header/footer chrome, home grid, menus, buttons, text input, splash, screensaver tick, calibration wizard, shape/border/pattern/mascot hooks, and the shared exit helpers. |
| `firmware/cydra/theme.h/.cpp` | Twenty runtime full-skin themes (indices 0 to 19). `themeApply` rewrites the `C_*` palette globals, layout, legacy decoration id, layered surface colors and soft-edge metadata; the choice is stored in NVS. |
| `firmware/cydra/modules.h/.cpp` | Display, touch, storage, system, BLE, and arcade screens: smiley, Wi-Fi scan with detail overlay, BLE scan with detail overlay, BLE advertising test, two-page system info, touch read, color test, about, theme preview-card picker, six games, SD card manager (info/rename/delete/new folder), BLE HID keyboard. |
| `firmware/cydra/wifi_tests.h/.cpp` | Device-side 2.4 GHz tools and the shared raw-frame engine: client/AP tracking, raw TX, deauth bursts, opening Wi-Fi connect, deauth flood and target deauth, beacon spam, Evil Portal, Pass Test, WPS scan and capture, auth and probe floods, probe sniff, channel map, deauth monitor, saved credentials, and the live capture rail. |
| `firmware/cydra/webui.h/.cpp` | `webui::control`, the `CYDRA-CONTROL` hotspot and phone dashboard. Hosts the HTTP server on port 8080, JSON API, pairing, dashboard-side radio engines, web portal, web Pass Test, web WPS, SD helpers, and screen effects. `webui::sdReleased` clears the cached SD mount state. |
| `platformio.ini` | Two build environments (`cyd28`, `cyd35`), pinned libraries, panel flags, and partition table selection. |
| `tools/make_assets.py`, `tools/render_docs.py` | Regenerate `docs/banner.png`, `docs/device-trio.png`, and `docs/social-preview.png` with Pillow. Not part of the firmware. |

### Dependency direction

- `cydra.ino` drives `ui`, `theme`, `modules`, `wifi_tests`, and `webui`.
- `modules`, `wifi_tests`, and `webui` draw through the `UI` object and read
  the palette globals declared in `config.h`.
- `webui` reuses low-level helpers from `wifi_tests` (`sniffStart`,
  `sniffStop`, `sniffCopy`, `sniffSetCloneMac`, `sniffAssocPending`,
  `sendDeauth`, `railPush`, `railClear`, `railNewest`) so the device and
  dashboard share one sniffer, one deauth frame builder, and one capture rail.
- `ui` depends on `touch` and `theme`; `theme` depends only on `config.h`.

## Build targets

Both environments target `esp32dev` with the Arduino framework, PlatformIO
platform `espressif32@6.9.0`, and `board_build.partitions = huge_app.csv`.
Libraries are pinned to `bodmer/TFT_eSPI@2.5.43` and
`h2zero/NimBLE-Arduino@1.4.3`.

| Environment | Board | Panel driver | Panel size | UI orientation | Backlight | TFT SPI |
| --- | --- | --- | --- | --- | --- | --- |
| `cyd28` (default) | ESP32-2432S028R | `ILI9341_2_DRIVER` | 240x320 | Rotation 1, 320x240 landscape | GPIO 21 | HSPI |
| `cyd35` | ESP32-3248S035 | `ST7796_DRIVER` | 320x480 | Rotation 1, 480x320 landscape | GPIO 27 | HSPI |

Shared build flags include `-DUSE_HSPI_PORT=1`, `-DCORE_DEBUG_LEVEL=0`, the
TFT pin map, enabled TFT_eSPI fonts (GLCD, 2, 4, 6, 7, 8, GFXFF, smooth font),
and SPI frequencies (40 MHz write, 20 MHz read). Both environments also pass
`-Wl,--allow-multiple-definition` because `wifi_tests.cpp` supplies an
`ieee80211_raw_frame_sanity_check` stub that overrides the precompiled
net80211 symbol; the linker must prefer the firmware definition for raw
802.11 transmission to work.

`-DUSE_HSPI_PORT=1` keeps TFT_eSPI on HSPI on both boards. On the 3.5" board
this leaves the SD slot's VSPI bus free. Serial monitor speed is 115200 and
default upload speed is 921600.

## Boot and initialization flow

1. `setup()` starts `Serial` at 115200, waits 150 ms, and prints a banner with
   the firmware version and reset reason.
2. `themeInit()` loads the saved theme from NVS (`cydlook/theme`).
   `uiPolishPalette()` is now a no-op override kept for API compatibility,
   because each theme already carries explicit contrast-checked palette
   values.
3. GPIO 0 (the BOOT button) is configured as an input with pull-up.
   `setCpuFrequencyMhz(160)` sets the CPU clock for the session.
4. `ui.begin()` initializes the TFT, sets landscape rotation, fills the screen,
   and starts the backlight on LEDC channel 7 (5 kHz, 8-bit). Brightness is
   loaded from `cydset/bright` with a floor of 24 so the panel never boots
   black. It then calls `_touch.begin()` with the landscape dimensions.
   `_touch.begin()` loads calibration from `cydcal`, clears pending latches,
   and performs three priming reads. `[UI]` and `[CAL]` lines are printed to
   serial.
5. `ui.splash()` paints the brand screen and a short self-test list: boot,
   panel, touch calibration state, storage (unchecked), and radios
   (unchecked), plus the version and a `hold BOOT: touch cal` hint.
6. If BOOT was held during power-up, `setup()` waits for release and forces the
   calibration wizard. Otherwise it runs the wizard only when no valid
   calibration record exists.
7. `loop()` calls `ui.home()` to draw the 2x2 category grid (`WI-FI`, `BLE`,
   `TOOLS`, `SYSTEM`) and dispatches the selected menu. Menus loop until back,
   then `loop()` returns to the home grid with no persistent state of its own.

## UI, touch, and exit model

### Display and palette

`UI` is the only owner of the `TFT_eSPI` instance. Screens are drawn
imperatively with TFT_eSPI primitives and the `C_*` palette globals; there are
no image assets in the firmware. Layout constants:

- `HEADER_H` 32 px: full-width header with title, and a back X when `back` is
  true.
- `FOOTER_H` 18 px: hint line at the bottom.
- `UI_GUTTER` 24 px: right-hand rail used by lists and menus for paging and
  scroll position, so row hit boxes never overlap the rail.
- `MENU_ROW_H` 46 px: finger-sized menu rows.

`theme.cpp` defines 20 themes in a static `ThemeDef THEMES[]` table, with
`kThemeCount = 20`. Each `ThemeDef` starts with the original header fields
(`name`, `pri`, `sec`, `bg`, `layout`, `deco`) and appends the full-skin data:

- Explicit palette: `panel`, `panel2`, `border`, `cyan`, `text`, `muted`,
  `good`, `warn`, `bad`, `sel`, `pressed`, `track`, plus optional `sea`, `foam`
  and `mark` mascot/danger extras (0 derives them). No auto-lifting runs on
  these values.
- Skin descriptors: `pattern` (`THEME_PATTERN_*`), `shape` (`THEME_SHAPE_*`),
  `mascot` (`THEME_MASCOT_*`), `borderStyle` (`THEME_BORDER_*`), `icon`
  (`THEME_ICON_*`), brand `tag`, `header`, `footer`, `tile` chrome variants,
  `speed` (mascot tick ms) and `flags`.
- `layout` 0 is card rows and 1 is the flat Flipper-style list; legacy `deco`
  is 0 none, 1 penguin, 2 dolphin, 3 shark.

`themeApply(i, persist)` copies the explicit row into the `C_*` globals
(`C_BG`, `C_PANEL`, `C_PANEL2`, `C_GREEN`/`C_ACCENT`, `C_GREEN_DIM`, `C_AMBER`/
`C_ACCENT2`, `C_CYAN`, `C_TEXT`, `C_MUTED`, `C_GOOD`, `C_BAD`, `C_WARN`,
`C_SEL`, `C_PRESSED`, `C_TRACK`, `C_SEA`, `C_FOAM`, `C_MARK`), then sets the
layout, decoration id and current index. Accessors: `themeCount()`,
`themeName()`, `themeCurrent()`, `themeLayout()`, `themePenguin()`,
`themeDeco()`, `themeMascot()`, `themePattern()`, `themeShape()`,
`themeBorder()`, `themeIcon()`, `themeTag()`, `themeHeader()`,
`themeFooter()`, `themeTile()`, `themeSpeed()` and `themeFlags()`. The skin
accessors take an optional index (-1 for the active theme) so the picker can
inspect another theme without switching. `themeColors(i, out[11])` fills the
11-slot preview view and `themeFull(i, out[15])` fills the full palette
including `warn`, `sel`, `pressed` and `track`; both copy explicit table
entries. `themePreviewColors()` in `ui.cpp` forwards to `themeColors()`.

NVS stability: `cydlook/theme` stores the theme index as a u8. Indices 0 to 17
are unchanged (0 Field Lens, 1 Flipper, 2 Penguin, 3 Default, 4 White, 5 Dark
Gray, 6 Red, 7 Orange, 8 Yellow, 9 Lime, 10 Green, 11 Dark Green, 12 Lt Blue,
13 Blue, 14 Midnight, 15 Purple, 16 Magenta, 17 Pink). New themes only append:
18 Dolphin (index 18, ocean palette, waves and bubbles, pill shapes, wave
header/footer, procedural dolphin) and 19 Shark (index 19, deep-sea sonar
palette, sonar rings, teeth and scanlines, chamfered shapes, fin header,
hazard footer, procedural shark). White (index 4) is the light theme.

`uiPolishPalette()` is now an explicit-palette no-op override (both overloads,
in `ui.cpp`); themes carry contrast-checked colours, so it must never overwrite
a skin's surfaces or accents. Because `C_*` are runtime globals, any screen
that draws with them picks up a theme change on its next redraw.

Skin hooks in `ui.cpp`: `paintBackground()` calls the base fill and then
`skinPattern()` with `themePattern()`, `C_BG`, `C_GREEN`, `C_AMBER` and
`C_PANEL2` (waves and bubbles for Dolphin, sonar rings, teeth and scanlines
for Shark, plus scanlines, waves, bubbles, radar, hex, grid and stars for
other themes). `skinFill()`, `skinOutline()`, `glassPanel()`, `button()`,
`drawTile()` and the header/footer selectors read `themeShape()`
(rounded, pill, chamfer, sharp), `themeBorder()` (plain, double, bracket,
glow), `themeIcon()` (classic, angular, dot, ring), `themeHeader()`,
`themeFooter()`, `themeTile()` and `themeTag()`. `drawDolphin()` and
`drawShark()` are original procedural mascots animated at `themeSpeed()` on
the splash and home screens; `drawPenguin()` and the aperture/globe helpers
cover the legacy decorations.

The theme picker (`themePick()` in `modules.cpp`) lists all `themeCount()` (20)
themes as preview cards with mini-skin samples, palette dots and a `NOW`
marker, with Dolphin and Shark listed first. It uses one column by three rows
on the 320x240 panel and two columns by three rows on the 480x320 panel, with
right-gutter paging. Tapping a card calls `themeApply(idx, false)` and
`uiPolishPalette()`, then paints a live preview with an `n/20` counter. `KEEP`
calls `themeApply(idx, true)` to persist in NVS; `CANCEL`, header X and BOOT
restore the original theme with `themeApply(orig, false)`.

### Touch input

The XPT2046 sits on its own pins (25, 32, 39, 33, 36) and is bit-banged through
`TouchXPT`, not shared with the TFT SPI bus. Key behaviors:

- `readRaw()` polls at most about 83 Hz and takes a median-of-three conversion
  per axis, retrying once when the spread exceeds 500 raw counts. Values
  outside the 80..4015 window or with released/railed Z1/Z2 pressure readings
  are treated as no press. A still-asserted IRQ line bridges a dropped sample
  with the last good point for up to 80 ms so drags do not stutter, and release
  needs a 24 ms debounce.
- `read()` maps raw values to screen coordinates using stored calibration, or
  the fallback mapping when none exists. The fallback swaps axes
  (`TOUCH_FALLBACK_SWAP_XY = 1`) because the controller is mounted 90 degrees
  off from the LCD.
- `readSmooth()` applies an EMA filter with 3 px jitter hysteresis and is used
  for drags, paddles, and swipes; drags arm at 18 px travel. `pressed()` and
  `read()` serve continuous input. `longPress()` and `swipe()` expose one-shot
  gestures, and `stats()` returns the `TouchStats` counters shown in TOUCH READ.
- On a valid release edge, the driver latches the tap coordinates. `takeTap()`
  consumes the latch once, so a slow main loop still sees a quick tap.
  `peekLatch()`, `hasLatch()`, and `clearLatch()` support non-blocking polling.
- Stored calibration is checked with `calibrationSane()` (raw range, span over
  300 counts on both axes, consistent swap flag); invalid records are rejected
  and TOUCH READ warns when no valid calibration is stored.
- `calibrateTouch()` runs a four-corner raw-sample wizard (`TOUCH_CAL_INSET`
  36 px inside each corner) with up to five attempts, derives the axis map
  from the left and right tap pairs, and verifies it with a center-tap check.
  On success it writes the calibration record (magic `0xC1D8`) to NVS
  namespace `cydcal`, so it survives application reflashes. The serial log
  prints the raw corners, derived map, and center error.
- `modules::touchTest` is read-only: it never modifies stored calibration and
  shows an uncalibrated warning plus large BACK and QUIT targets.

### Exit contract

Long-running screens and tools poll `UI::exitRequested(bool anyTap = false)`.
It returns true for either:

- BOOT held low for at least 25 ms, edge-triggered once per press without a
  blocking `while (LOW)` stall, or
- a latched tap inside the header band (`y < HEADER_H + 8`), or any latched tap
  when `anyTap` is true.

It consumes the latch when it returns true and draws nothing. This is how the
header X and BOOT work uniformly in tools that never return to the menu while
active. `backTapped()` is the header-only variant. `waitTap(x, y, allowBoot)`
is the blocking counterpart for simple screens: it drains pre-existing
presses, waits for release, accepts a tap when at least one sample lands,
consumes the latch, waits for finger lift, and returns false for BOOT or a
header-band tap. `waitRelease()` performs a bounded wait for lift after a
screen-changing action.

Menus use `ui.menu()` (returns the selected index or -1 on back) and
`ui.home()` (returns the 2x2 tile index). Taps are only committed after a
short settle window, with vertical tolerance of half a row and horizontal
tolerance of 24 px. Tools exit and clean up their radio state before returning
to the menu, so re-entry starts from a known state.

## Radio lifecycle and device tools

The ESP32 has one 2.4 GHz radio. On the device side each tool owns the radio
while its loop runs: it selects the required Wi-Fi mode, configures promiscuous
mode or a softAP, runs until exit, then tears down and restores defaults
(`restoreWifiDefaults()` re-enables auto reconnect and disables modem sleep,
and the tool switches to `WIFI_OFF`). No two device tools run at once.

### Shared raw-frame engine (`wifi_tests.cpp`)

- **Frame sanity stub:** `ieee80211_raw_frame_sanity_check` returns 0. The
  linker flag `-Wl,--allow-multiple-definition` is required for this override.
- **Sniffer:** `startClientSniff()` puts the radio in promiscuous mode with
  `clientSniffer` as the callback. The callback is marked `IRAM_ATTR` and runs
  in the Wi-Fi task, so it uses fixed arrays, critical sections (`portMUX_TYPE`),
  and no heap allocation. It parses management and data frames:
  - Data frames resolve AP and client addresses from ToDS/FromDS bits, count
    EAPOL frames, and mark an association in progress when EAPOL traffic targets
    the clone BSSID.
  - Association and authentication frames addressed to the clone BSSID set the
    assoc-pending flag and add the client to a short per-MAC join guard
    (6 slots, 600 ms) so a phone joining the clone is not kicked mid
    handshake.
  - Beacons and probe responses teach the AP table (up to 40 entries).
  - Association and reassociation requests add client entries (up to 80).
    Probe requests can also teach clients when probe learning is enabled and a
    target AP filter is active.
- **Client table:** `copyClients()` drops entries older than 15 seconds; stale
  clients are not returned to callers.
- **Raw TX:** `rawTx()` sends through `esp_wifi_80211_tx`. If the radio is in
  AP or APSTA mode it tries `WIFI_IF_AP` first and falls back to `WIFI_IF_STA`;
  in STA mode the order is reversed. It retries on `ESP_ERR_NO_MEM` and updates
  `gTxOk` / `gTxFail` counters used by status screens.
- **Deauth burst:** `sendDeauthBurst()` builds 26-byte deauth and disassociation
  frames in both directions (AP to client and client to AP), three repeats of
  four frames per target. Reason codes rotate through 0x07, 0x01, and 0x02.
  Sequence numbers use a shared counter.
- **Client kicks:** `kickLearned()` sends unicast kicks round-robin for clients
  learned on one BSSID, skipping joined or join-guarded MACs and honoring a
  caller budget. `kickSweep()` sends broadcast deauth and disassoc frames to
  every learned AP, channel by channel.
- **Interface helper:** `carrierAp()` makes sure an AP interface exists when a
  raw-TX tool needs one, and records the AP MAC so the board never treats its
  own AP as a target.

### Survey and recon tools

| Tool | Implementation | Radio behavior |
| --- | --- | --- |
| `WI-FI SCAN` | `modules::wifiScan` | Reliable blocking STA sweeps (the async scan does not complete on this ESP32 core), with retry and radio reset on failure; hidden networks included; results sorted by RSSI; rows show `chN RSSI`; `Scan failed` screen with tap to retry; `2.4G ONLY` footer; tap rescans. |
| `PROBE SNIFF` | `wifi_tests::probeSniff` | Promiscuous management filter with `probeCb`, hops channels every 150 ms, keeps a paged list of MAC, SSID, and RSSI. |
| `CHANNEL MAP` | `wifi_tests::channelMap` | Promiscuous frame counting per channel 1 to 13 with `chanCb`. |
| `DEAUTH IDS` | `wifi_tests::deauthIds` | Promiscuous monitor with `idsCb`, counts deauth and disassoc frames and keeps recent events with channel and subtype. |
| `PROBE SNIFF`, `CHANNEL MAP`, `DEAUTH IDS` share | `reconStart()` / `reconStop()` | Helpers set the promiscuous filter and callback; tools stop promiscuous mode and power Wi-Fi off on exit. |
| `OPEN WIFI` | `wifi_tests::openConnect` | Lists open APs, connects as a station, and shows IP and signal. |

### Assessment tools

- **`DEAUTH FLOOD` and `TARGET DEAUTH`** (`wifi_tests::deauth`):
  - `DEAUTH FLOOD` prepares a carrier AP if needed, starts the unfiltered
    sniffer, hops channels 1 to 13 every 90 ms, runs a broadcast kick sweep
    over learned APs every 12 ms, and sends unicast client kicks every fourth
    sweep. Counters for clients, kicks, APs, and TX success/fail are drawn
    live. Tap, header X, or BOOT stops it and switches Wi-Fi off.
  - `TARGET DEAUTH` scans and lets the operator pick one AP, pins the target
    channel, starts a filtered sniffer for that BSSID, and sends unicast kicks
    only to clients it has observed. Broadcast frames are a fallback while no
    client has been seen. It uses the same exit and cleanup path.
- **`BEACON SPAM`** (`wifi_tests::beaconTest`): raises a hidden carrier softAP
  and asks for a `NAME SET` (`ALL`, `ARABIC ONLY`, `ENGLISH ONLY`, `REALISTIC`,
  `RANDOM MIX`). It rotates up to 30 visible names, three copies per name,
  parks on channels 6, 1 and 11 for 2.8 s each, and emits WPA2-PSK/CCMP RSN
  information elements with ESS, privacy and short-slot capabilities, 100 TU
  beacons, a rising TSF and a stable FNV-1a BSSID (locally administered
  unicast) per SSID. Tap or BOOT stops it.
- **`EVIL PORTAL`** (`wifi_tests::portalTest`):
  - Modes: `CAPTIVE CLONE`, `DEAUTH CLONE`, and `NEW SSID + PAGE`.
  - Target clones scan up to 24 networks and let the operator pick one. A
    hidden target prompts for a typed SSID. `NEW SSID + PAGE` asks for a name
    and one of six provider login pages (GOOGLE, INSTAGRAM, FACEBOOK, MICROSOFT,
    APPLE, EMAIL) and sends no deauth.
  - Clone choice: every non-hidden target, open or secured/WPA2, becomes a
    full clone with the exact target SSID and exact target BSSID, so identical
    SSID and BSSID merge with the real AP into one scan entry and the original
    is not listed separately. On a non-open target where
    `validWpa2Key(knownKeyFor(ssid))` is true (8 to 63 printable ASCII
    characters), `CLONE AUTH` lists `WPA2 SAVED KEY` first with `OPEN AP` as
    the fallback. Without a valid saved key, `CLONE AUTH` offers
    `OPEN AP - NO KEY` or `ENTER WPA2 KEY` (typed 8-63 printable characters).
    Open targets stay open. If the target MAC cannot be set or verified, the
    clone aborts. Hidden targets with a typed name stay hidden, open, with the
    exact typed SSID on our own BSSID. The portal logs
    `[PORTAL] full clone choice mode=... ssid=... auth=... bssid=... hidden=... targetOpen=... knownKey=...`.
  - AP startup: plain `WIFI_AP`, full-clone BSSID write with stop, set_mac,
    start, verify, then `softAPConfig(192.168.4.1/24)` and `softAP`. A zero
    `softAPIP()` aborts startup. Channels 12 and 13 use a temporary 1-13
    country override (EU, restored on exit) because the default `01` country
    rejects them. The clone waits 250 ms at startup, raises the beacon
    interval to 100 TU if needed, raises TX power to the hardware maximum
    (saved and restored on exit), pins the channel (re-pinned if it drifts),
    and points DHCP DNS option 6 at the AP IP before starting DNS and HTTP.
    DNS TTL is 60 seconds, and the softAP inactive timeout is raised to
    3600 seconds (restored on exit) so phones are not dropped mid-entry.
  - DNS/DHCP setup stops the DHCP server, writes `ESP_NETIF_DNS_MAIN`, applies
    the domain-name-server option and restarts the DHCP server, logging errors
    without aborting the portal; old DNS settings are restored on exit.
  - Deauth cadence (CAPTIVE CLONE and DEAUTH CLONE): sniffer tracks real-AP
    clients and clone association traffic. While the clone has no guest, kicks
    run every 180 ms in CAPTIVE CLONE and every 120 ms in DEAUTH CLONE, pairing
    unicast kicks for learned real-AP clients with a broadcast burst when no
    guard or recent-join entry is active. Once a guest joins, broadcasts stop
    and only unicast kicks remain for other real-AP clients, every 240 ms.
    Association/auth traffic toward the clone arms a 600 ms join guard and
    recently seen station MACs keep a 1.2 s grace window; the station table is
    re-polled before every
    unicast and broadcast burst, and DNS/HTTP plus touch/BOOT are serviced
    inside bursts. Learned-on-clone clients and guard-listed MACs are skipped.
  - Captive pages: portal HTTP handlers are registered before
    `server.begin()`. The HTTP server on port 80 answers Android, iOS, and
    Windows captive probe paths directly with the login page before capture, including
    `/captiveportal/generate_204`; `/wpad.dat` and `/favicon.ico` return 404
    before capture. Form posts are accepted on every probe host. After a
    visitor submits, `/generate_204`, `/gen_204`, `/captiveportal/generate_204`
    and other probes return 204, while Apple probes get the 200 Success HTML,
    Windows probes get 200 `Microsoft NCSI` or `Microsoft Connect Test`, and
    `/success.txt` returns 200 `success`, so the phone stops flagging the
    network. The confirmation page never echoes the submitted key. The `NEW SSID + PAGE` mode serves provider-style login
    pages with a `/social` form endpoint.
  - Visitor table holds six entries keyed by IP, with OS detection from
    `User-Agent`. Captures call `saveCred()` and push onto the four-row RAM
    capture rail. Default builds do not print captured values to serial;
    `CYD_DEBUG` gates those debug lines.
  - Exit on header X, BOOT, or tap restores the factory softAP MAC, restores
    the saved Wi-Fi country and defaults, clears visitors and the capture rail,
    and turns Wi-Fi off.
- **`PASS TEST`** (`wifi_tests::credTest`): menu offers `RUN SWEEP` and
  `CLEAR FAILED`. A sweep scans up to 24 visible networks and tries the five
  keys `12345678`, `123456789`, `1234567890`, `password`, and `11111111`
  against each secured AP, up to 3.8 s per key with a 1.2 s early-fail grace,
  and tests open APs once with a 3 s wait. Tested BSSIDs that fail all keys are
  appended to the comma-separated list in NVS `cydpasstest/fail` (capped at 400
  characters) and skipped on later sweeps. Matches are written with
  `saveCred()` to `cydsavedLogins/log`. `CLEAR FAILED` removes the NVS key.
  BOOT or tap stops a sweep.
- **`WPS SCAN`** (`wifi_tests::wpsScan`): passive 15 second sweep of channels 1
  to 13 (600 ms per channel) for beacon WPS vendor information elements.
  Results are stored in a fixed 24-entry table and shown in a paged list.
- **`WPS CAPTURE`** (`wifi_tests::wpsPixie`): scans for WPS APs for up to 9 s,
  lets the operator pick a visible target (hidden targets are skipped), starts
  a WPS session, and sniffs EAPOL and WPS data for M1 to M8 messages, the auth
  type, registrar public key, and enrollee/registrar nonces. The screen shows
  the EAPOL frame count, the M1 to M8 message rail, and the first bytes of the
  registrar public key. Capture stops on exit or after 60 s; captured fields
  are not printed to serial in this tree.
- **`AUTH FLOOD`** (`wifi_tests::authLoad`): scans for an AP, pins its channel,
  and sends authentication frames with rotating random MACs and little-endian
  sequence fields until BOOT, tap, or header X.
- **`PROBE FLOOD`** (`wifi_tests::probeLoad`): hops channels starting at 6 every
  200 ms and sends probe requests with a random MAC, a fresh random SSID (4 to
  12 printable characters), the live DS channel, and little-endian sequence
  fields until stopped.
- **`SAVED CREDS`** (`wifi_tests::savedLogins`): reads `cydsavedLogins/log`,
  pages newest-first entries, and can clear the saved list from the screen.

## Web dashboard and pairing

### Control AP lifecycle

`webui::control(UI &ui)` is entered from `SYSTEM -> WEB CTRL`. On entry it
resets web state, saves the previous sleep and auto-reconnect preferences, then
starts `WIFI_AP` with:

- SSID `CYDRA-CONTROL`, channel 6, up to 8 stations.
- Password from NVS `cydweb/pass` (`readWebPass()`, default `cydra123`, padded
  to a minimum of 8 characters). The device and dashboard both enforce 8 to 10
  printable non-space characters when setting a new password.
- A 4-digit pairing code generated with `esp_random()` (1000 to 9999) for this
  `WEB CTRL` session.
- HTTP server on port 8080 (`FastWebServer server(8080)`), a `WebServer`
  subclass with bounded request/response handling. Its `stop()`/`close()`
  tears down the listener and bounded handler state. `beginApi()` registers
  routes once per boot because the base `WebServer::stop()` does not
  unregister handlers; `server.begin()` is called on every visit.

While the dashboard is open, `control()` services the portal DNS/HTTP servers
when a web portal is active, processes server requests, polls
`ui.exitRequested()` (header X or BOOT), handles deferred portal start/stop
requests, runs `tick()` for the radio engines, and updates the panel. It polls
touch at 20 Hz while a portal is live and 40 Hz otherwise. Leaving `WEB CTRL`
tears down the portal, engines, AP, DNS, and both servers in order, restores
sleep and auto-reconnect preferences, and powers Wi-Fi off.

### Pairing

The control AP being up is not treated as authorization. Every `/api/*` route
calls `pairOk()` first:

- The code is accepted as query argument `k` or header `X-Pair`.
- Missing or wrong codes get `403` with `{"ok":false}`.
- After 8 wrong codes supplied in a row by one client, that client locks out
  exponentially (30 s, then 60/120/240/480 and a 900 s cap) without rotating
  the pair code. A valid code always works, even during lockout, and resets
  that client's failure counter and lock level.
- Opening `WEB CTRL` again regenerates the code. The `GET /` dashboard HTML
  page itself is served without pairing; it prompts for the code.

### HTTP API

| Route | Arguments | Behavior |
| --- | --- | --- |
| `GET /` | none | Dashboard HTML (`DASH`, stored in program memory) with `Cache-Control: no-store`. |
| `GET /api/pair` | `k` | Validates the code; 200 `{"ok":true}` or 403 `{"ok":false}`. |
| `GET /api/status` | none | Full status JSON: mode, message, counters, 13 channel buckets, portal SSID and hits, `portalAuth` (`open` or `wpa2`, shown on the portal card), visitor list (IP in octet order and OS), Pass Test state and log, WPS state and log, password length, firmware version, effect, uptime. |
| `GET /api/scan` | optional `start` | With `start`, stops conflicting jobs and queues a blocking sweep in `tick()` (200 ms per channel, about 3 s; refused while a portal is live). The handler replies immediately and the page polls `?list=1`; returns the current scan list as JSON. A failed sweep sets `scan failed` and clears the list. |
| `GET /api/deauth` | `all=1` or `i=N` | Starts deauth-all or target deauth for scanned network `N`; refused while a portal is live. |
| `GET /api/beacon` | `on=1` or `on=0` | Starts or stops web beacon mode; refused while a portal is live. |
| `GET /api/auth` | none | Starts auth-load mode; refused while a portal is live. |
| `GET /api/probeload` | none | Starts probe-load mode; refused while a portal is live. |
| `GET /api/recon` | `m=probe`, `m=chan`, or `m=ids` | Starts a recon mode; refused while a portal is live. |
| `GET /api/stop` | none | Stops portal if active, stops engines, returns to idle. |
| `GET /api/portal` | `on=1&i=N&t=0..4` or `on=0` | Schedules portal start for scanned network `N` with twin style `t` (`0` Open full clone (exact name + BSSID), `1` Open clone (zero-width copy), `2` Open clone (name + `_Guest`), `3` Open clone (own BSSID), `4` WPA2 exact clone (saved or typed key; OPEN fallback)), or schedules stop. The reply is sent and flushed before the radio changes, so the request completes before the control AP goes away. |
| `GET /api/passtest` | `clear=1` or `run=1` | Clears failed cache and progress, or starts Pass Test; refused while a portal is live. |
| `GET /api/wps` | `scan`, `start=N`, `stop` | Starts WPS scan, starts capture on WPS result `N`, or stops the active scan/capture. |
| `GET /api/savedLogins` | optional `clear=1` | Returns saved log lines as a JSON array. `clear=1` removes the NVS log, resets visitors, hits, and the capture rail, and removes `/cyd-log.txt` if the SD card is mounted. |
| `GET /api/bright` | `v` | Clamps brightness to 24..255, applies it, stores it in `cydset/bright`. |
| `POST /api/pass` | form/body value or `v` | Validates 8 to 10 printable non-space characters and stores the hotspot password in `cydweb/pass`. |
| `GET /api/reboot` | none | Sends OK, waits 250 ms, calls `ESP.restart()`. |
| `GET /api/fun` | `m=globe`, `radar`, `color`, or empty | Runs a screen effect on the CYD or restores the info screen. |
| `GET /api/sd` | optional `path` | Mounts SD on demand, returns free/total bytes and up to 100 directory entries (directories sorted first) with a `more` flag. Paths are canonical relative paths; traversal, absolute paths, backslashes and control bytes are rejected. |
| `GET /api/sd/file` | `path` | Pair-gated text preview: checks the first and last 4 KB for binary content, returns files up to 4 KB in full and only the last ~4 KB of larger text files (`X-SD-Tail: 1`), or a binary size notice. Path is canonicalized like `/api/sd`. |
| `GET /api/sd/raw` | `path` | Pair-gated download of a card file with a sanitized ASCII attachment filename and bounded write timeouts. |
| `GET` or `POST /api/save` | none | Appends a session marker to `/cyd-log.txt` on SD: timestamp, firmware version, credential entry count. Never writes credential values. |

All `/api/*` routes are pair-gated: missing or wrong codes return `403 {"ok":false}`.
After 8 wrong codes from one client, that client locks out exponentially (30 s,
then 60/120/240/480 and 900 s cap) without rotating the pair code; a valid code
always works. The dashboard server buffers complete
request headers and declared body before parsing, rejects bodies over 1536
bytes, drops silent or partial clients after 700 ms, and bounds response
writes. Unmatched routes return 404 `no`.

### Dashboard engines and hopping

`webui.cpp` keeps a `Mode` enum:
`M_IDLE`, `M_DEAUTH_ALL`, `M_DEAUTH_AP`, `M_BEACON`, `M_AUTH`,
`M_PROBE_LOAD`, `M_RECON_PROBE`, `M_RECON_CHAN`, `M_RECON_IDS`, `M_PORTAL`.

`tick()` runs on every control loop iteration and is ordered by ownership:

1. **Stop grace:** after a stop request, engines wait 250 ms.
2. **Portal owns the radio:** while `gPortalOn`, the tick pins the clone
   channel, retries the DNS bind every 500 ms if needed, polls the softAP
   station list every 25 ms, remembers MACs that joined the clone, and arms a
   450 ms join-progress hold on station list changes, AP station events,
   assoc/auth frames, and newly guard-protected clone MACs. Kicks run every
   140 ms while the clone is empty and every 240 ms while a guest is
   associated; each tick re-polls the station list, sends up to 2 unicast
   kicks to real-AP clients that are not in the own STA list, not guard-listed
   and never joined, and while zero stations are associated and no join hold
   is active also sends a broadcast deauth/disassoc burst. `tick()`
   returns before any other engine runs.
3. **Pass Test:** `ptStep()` advances the `PT_OFF`, `PT_RUN`, `PT_DONE` state
   machine. It uses a 12-key list (`12345678`, `123456789`, `1234567890`,
   `password`, `password1`, `qwerty123`, `11111111`, `00000000`, `admin123`,
   `1234abcd`, `12345678a`, `internet`), a 3.5 s association wait for open
   networks, and 6.5 s per key for secured networks. Hits call `saveCred()` and
   `railPush()`. Hidden networks are skipped. Failed BSSIDs are kept in
   `cydpasstest/fail` using the same helper pattern as the device tool.
4. **Blocking scan:** when `gScanPending` is set, `tick()` disables auto
   reconnect, disconnects stale STA attempts, runs a blocking
   `WiFi.scanNetworks(false, true, false, 200)` (about 3 s) and stores the
   result via `collectScan()` into a fixed 24-entry table. On failure it calls
   `esp_wifi_scan_stop()` + `WiFi.scanDelete()`, clears the list and sets
   `scan failed`.
5. **WPS:** `WPS_SCAN` runs a 6 second scan hopping channels 1 to 13 (420 ms
   steps), or parks on the home channel and peeks while a phone is associated.
   `WPS_RUN` stops after 60 s. `wpsScanStop()` and `wpsPixieStop()` clean up
   promiscuous mode and return to the idle state.
6. **Hopping engines:** `webHop(periodMs, offMs)` checks `apBusy()`. With no
   phone on the control AP, the radio hops continuously across channels 1 to
   13 every `periodMs`. With an associated phone, the radio stays parked on the
   phone's home channel and peeks at the next channel for `offMs` (40 ms) in
   each cycle, returning before the next poll. This keeps the dashboard
   connected while still sampling every channel.
7. **Engine switch:** each mode sends its frames only on the live channel:
   deauth-all kicks sniffed clients on the live channel; target deauth kicks
   clients on the target channel every 110 ms; beacon sends six bait beacons per
   gap (15 ms on a peek, 90 ms otherwise); auth sends four frames every 18 ms;
   probe load sends five frames every 12 ms and hops; recon modes hop at 160 ms
   (probe) or 140 ms (channel/deauth) with 40 ms peeks.

`stopAll()` resets the mode, stops timers and WPS capture if needed, returns to
the dashboard's AP mode/channel, and clears pending scan state.

### Dashboard portal

`portalStart(idx, twin)` and `portalStop()` implement the phone-side Evil
Portal:

- The target must exist in the latest scan and must not be hidden.
- The `STYLE` picker selects the clone style. Open and secured targets default
  to style 0 `Open full clone (exact name + BSSID)` with OPEN auth: exact
  target SSID and exact target BSSID, so identical SSID and BSSID merge with
  the real AP into one scan entry and the original is not listed separately.
  Styles:
  - `t=0` `Open full clone (exact name + BSSID)`: open auth, exact target
    SSID and exact target BSSID for open and secured targets
  - `t=1` `Open clone (zero-width copy)`: open clone with a zero-width space
    suffix and own BSSID
  - `t=2` `Open clone (name + _Guest)`: open clone with an `_Guest` suffix and
    own BSSID
  - `t=3` `Open clone (own BSSID)`: open clone with the exact target SSID on
    own BSSID; the status line notes when a secured target has no saved key
  - `t=4` `WPA2 exact clone (saved or typed key; OPEN fallback)`: WPA2 with
    the exact target SSID and exact target BSSID using a typed passphrase or
    the saved key from `knownKeyFor(ssid)`; requires a secured target and a
    valid key, otherwise falls back to style 0
- The clone AP starts on the target channel with up to 8 stations. Styles 0
  and 4 copy the target BSSID using the stop/set_mac/start/verify sequence and
  force the channel after `softAP()`; the portal card reports auth `OPEN` or
  `WPA2` through `portalAuth`. If the target MAC cannot be set or verified,
  the clone aborts and the control AP is restored with its original MAC so the
  dashboard is never lost. `portalStop()` restores the original control AP MAC and restarts
  `CYDRA-CONTROL` on channel 6 with the stored password, then restores saved
  TX power and radio preferences.
- Radio tuning: 100 TU beacon interval, maximum TX power
  (saved and restored), channels 12 and 13 use a 1-13 country override restored
  on stop, DNS/HTTP start before DHCP option 6 is set, DNS TTL is 60 s, and
  the portal HTTP server on port 80 plus wildcard DNS run alongside the
  control server on 8080. The DNS setup stops the DHCP server, writes DNS,
  applies option 6 and restarts DHCP, and start aborts if `softAPIP()` is
  still `0.0.0.0`. The softAP inactive timeout is raised to 3600 s and
  restored on stop. The control server on
  8080 keeps running in software while the control AP's SSID is replaced by
  the clone; the operator rejoins the clone and opens
  `http://192.168.4.1:8080`. The portal card shows the live auth state via
  `portalAuth` (`open` or `wpa2`).
- The dashboard's `/api/portal` handler does not switch APs inline. It sets
  `gPortalReq` / `gPortalStopReq`, sends and flushes the reply, and the control
  loop performs the switch a few milliseconds later (`delay(4)` plus
  `portalStart`/`portalStop`). This prevents the HTTP response from being cut
  off when the softAP changes.
- Visitor tracking mirrors the device portal: up to 6 visitors keyed by IP,
  OS from `User-Agent`, per-IP completion state. Clone portals serve the
  router firmware-update page (`Firmware Update Required`), `NEW SSID + PAGE`
  serves provider-styled social pages, and the confirmation page never echoes
  the submitted key. Invalid WPA2 posts (not 8-63 printable characters) show
  the error page without consuming the visitor's capture. Captures call
  `saveCred()` and `railPush()`; the NVS flush is deferred until after the
  HTTP reply is sent. Captive probe paths (`/generate_204`,
  `/captiveportal/generate_204`, `/hotspot-detect.html`, `/ncsi.txt`,
  `/connecttest.txt`, `/success.txt`, and others) answer with the login page
  before capture and 204 or OS-specific 200 success responses afterwards;
  `/wpad.dat` and `/favicon.ico` return 404 before capture. Stopping the portal
  clears visitors, hits and the capture rail.
- While the portal is live, `tick()` polls the clone station list every 25 ms,
  remembers every MAC that joined, suppresses kicks during join handshakes and
  captures, re-polls before every unicast and broadcast send, and never kicks
  a joined guest. Empty clones kick every 140 ms; occupied clones send at most
  two unicast kicks to real-AP clients every 240 ms and broadcast only while
  zero stations are associated and no join hold is active (including
  exact-BSSID clones). DNS/HTTP are serviced inside the burst loop. Captured
  keys appear in the dashboard Saved Credentials list.

### Dashboard Pass Test, WPS, and SD notes

- Web Pass Test differs from the device sweep in key count (12 keys instead of
  5) and timing (3.5 s open association wait, 6.5 s per key).
- Web WPS scan stores up to 24 results in fixed buffers and exposes scan,
  capture start, and stop via `/api/wps`. Status text includes collected
  message bitmask, public key fields, and nonce fields for the active capture.
- `sdMount()` lazily initializes VSPI on pins 18, 19, 23, and 5 at 10 MHz, then
  4 MHz, then 1 MHz. It caches mount success. `webui::sdReleased()` clears the
  cached state so the next access (or the device SD browser) remounts the card.
- `/api/sd` lists at most 100 directory entries (directories first) and sets
  `more` when truncated; `/api/sd/file` checks the first/last 4 KB for binary
  content, previews files up to 4 KB in full and larger text files as their
  last ~4 KB (`X-SD-Tail: 1`), with a binary notice; `/api/sd/raw` downloads
  with a sanitized ASCII filename. All three
  canonicalize `path` and reject absolute paths, backslashes, control bytes,
  `..` segments and paths over 200 characters.
- `/api/save` writes only a header/marker. `/api/savedLogins?clear=1` clears
  saved NVS credentials as well as the SD session log file.

### Screen effects

`/api/fun` sets `gFx` (globe, radar, or color wash). When no portal is active
the control loop draws the effect on the CYD with `fxFrame()`. Tapping or
pressing BOOT exits the effect and repaints the `WEB CTRL` info screen.

## Persistence, memory, and flash strategy

### NVS map

| Namespace | Key | Type | Contents | Writer |
| --- | --- | --- | --- | --- |
| `cydcal` | calibration fields and `magic` | bytes/u16 | Touch calibration (`magic` = `0xC1D8`, axis swap/invert flags, raw min/max). | `TouchXPT::saveCalibration` |
| `cydset` | `bright` | u8 | Backlight level (clamped to 24..255 on load/apply). | `cydra.ino` brightness screen, `ui.begin`, `/api/bright` |
| `cydset` | `idle` | u8 | Screensaver timeout index: 0 off (default), 1 30 s, 2 1 min, 3 3 min. | `cydra.ino` screensaver menu |
| `cydset` | `autob` | bool | LDR auto-brightness enable (2.8" CYD only). | `board_io::setAutoBright`, `SYSTEM -> AUTO-BRIGHT` |
| `cydset` | `led`, `ledbri` | bool, u8 | RGB status LED enable and global brightness scale (2.8" CYD only). | `board_io`, `SYSTEM -> STATUS LED` |
| `cydlook` | `theme` | u8 | Active theme index (0 to 19); 0-17 keep legacy slots, 18 Dolphin, 19 Shark. | `theme.cpp` |
| `cydweb` | `pass` | string | Dashboard AP password (default `cydra123`; rule is 8 to 10 printable non-space characters). | `cydra.ino` WEB PASS screen, `/api/pass` |
| `cydsavedLogins` | `log` | string | Captured and Pass Test credentials as `ssid | value` lines; trimmed to roughly 3500 characters by line. | `wifi_tests::saveCred`, `webui::saveCred` |
| `cydpasstest` | `fail` | string | Comma-separated failed BSSIDs, capped near 400 characters. | `credTest`, web Pass Test |
| `cydgame` | `snake`, `orbit`, `react`, `mem2` | u16/u8 | Best scores for Snake, Orbit, Reaction, Memory; also read by the `HIGH SCORES` screen. | `modules.cpp` games, `cydra.ino` high scores |

`modules.cpp` also reads legacy namespace `cydcreds` as a fallback when
counting saved credentials on the SD screen. Credential values are kept in NVS
and shown on demand; they are not uploaded anywhere and are not written to SD.

### RAM and fixed buffers

The firmware avoids dynamic allocation in radio and draw hot paths:

- Client table: 80 entries, snapshot copies on stack/static arrays.
- AP table: 40 entries.
- Join guard: 6 MACs with 600 ms timestamps, plus an 8-entry recent-join
  cache with 1.2 s grace so power-saving phones are not kicked mid-join.
- Portal and dashboard visitors: 6 entries each; capture rail: 4 entries in RAM
  only.
- Wi-Fi scan tables: 24 networks on device portal/Pass Test and dashboard.
- WPS scan tables: 24 entries (fixed struct arrays).
- SD listing: up to 100 entries; pagination in fixed-size rows.
- Shared tables touched from Wi-Fi callbacks are protected by `portMUX_TYPE`
  critical sections or declared volatile where appropriate. Callbacks that run
  in the Wi-Fi task are marked `IRAM_ATTR` and avoid `String` and heap use.
- `String` is used for NVS log assembly, JSON output, and HTML template
  replacement in the main control path, with explicit length caps (saved
  credential log, failed BSSID list, visitor counts, and field truncation such
  as 127-character portal inputs).
- NimBLE is initialized only when a BLE screen needs it (BLE scan, BLE
  advertising test, BLE keyboard) and is deinitialized when leaving those
  screens. The BLE HID code frees its `NimBLEHIDDevice` before recreating it
  and before deinit.

### Flash and assets

- Partition table is `huge_app.csv` for the 4 MB ESP32 flash layout used by the
  CYD boards, giving the application a larger partition than the default
  scheme.
- No bitmap assets are stored in flash: all marks, icons, tiles, charts, and
  game sprites are drawn with TFT_eSPI primitives. Fonts are the compiled
  TFT_eSPI fonts enabled by build flags.
- Dashboard HTML is one program-memory raw string (`DASH`). Portal pages and
  email/social templates are program-memory strings (`PROGMEM` / `FPSTR`).
- Cydra creates one pinned application task, `backgroundTask` (`cydHw`, core
  0, 3072-byte stack, 20 ms cadence) for `board_io::tick()`. Wi-Fi and NimBLE
  callbacks run in SDK tasks; display, web, and radio loops run in the Arduino
  loop task.

## Cross-cutting limits

- One radio: a device tool or the dashboard portal owns the radio while
  active. The dashboard parks on its home channel with brief peeks while a
  phone is associated, and the portal replaces the control AP until stopped.
- Scan and credential limits: stored credential log and failed-BSSID cache are
  length-capped; WPS, scan, visitor, and client tables have fixed capacities
  listed above.
- The dashboard API uses a 4-digit pairing code over plain HTTP on the local
  hotspot. The AP password and pairing code are the access controls.
- BLE support covers scanning, the advertising test screen, and the HID
  keyboard; there are no BLE deauthentication or sniffing tools in this tree.
- Legal and authorized-use requirements are in [README.md](../README.md) and
  [SECURITY.md](../SECURITY.md).
