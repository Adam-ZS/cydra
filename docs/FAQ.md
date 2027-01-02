# Cydra FAQ

Short answers to common questions. For tool-by-tool details see
[README.md](../README.md); for board and pinout details see
[HARDWARE.md](HARDWARE.md).

### 1. What is Cydra?

Cydra is firmware for the ESP32 Cheap Yellow Display boards (2.8" and 3.5"). It
turns the board into a pocket 2.4 GHz wireless assessment console with a
terminal-style touch UI: Wi-Fi survey and test tools, WPS scan and capture, a
captive portal assessment workflow, a phone dashboard over its own hotspot,
themes, an SD browser, BLE scan and HID keyboard, and a small arcade. It ships
20 themes: Field Lens, Flipper, Penguin, Default, White (light), Dark Gray,
Red, Orange, Yellow, Lime, Green, Dark Green, Lt Blue, Blue, Midnight, Purple,
Magenta, Pink, Dolphin and Shark.

### 2. Is it legal to use Cydra?

Cydra is an authorized-testing toolkit. Use it only on networks and devices you
own or have explicit, written permission to assess. Wireless scanning and
transmission are regulated differently in every country; you are responsible
for knowing and following the rules where you operate. It is provided for
educational use only, with no warranty and no responsibility accepted for
misuse, damage, or legal consequences. See [README.md](../README.md).

### 3. Why does my iPhone say "Unable to connect" or not show the captive sheet?

An iPhone remembers a WPA2 network by its SSID and BSSID, and a security
mismatch or a second visible entry can make iOS report "Unable to connect" or
show the real AP separately. Cydra's full clone copies both the exact target
SSID and exact target BSSID for every non-hidden target, open and secured
alike, so identical SSID and BSSID merge with the real AP into one scan entry
and the original is not listed separately:

- On the device portal, CAPTIVE CLONE and DEAUTH CLONE make that full clone.
  For a secured target with a valid saved WPA2 key (8-63 printable ASCII),
  `CLONE AUTH` lists `WPA2 SAVED KEY` first (saved profiles can auto-join),
  with `OPEN AP` as the explicit fallback. Without a valid saved key, the menu
  offers `OPEN AP - NO KEY` or `ENTER WPA2 KEY` (typed 8-63 printable
  characters). If the target MAC cannot be set or verified, the clone aborts.
  Hidden targets with a typed name stay hidden, open, on our own BSSID with
  the exact typed SSID. Serial logs `[PORTAL] full clone choice ...`.
- On the dashboard, style 0 `Open full clone (exact name + BSSID)` is the
  default for open and secured targets, with OPEN auth and the exact target
  SSID and BSSID. The `STYLE` picker offers `0` `Open full clone (exact name +
  BSSID)`, `1` `Open clone (zero-width copy)`, `2` `Open clone (name +
  _Guest)`, `3` `Open clone (own BSSID)`, and `4` `WPA2 exact clone (saved or
  typed key; OPEN fallback)`. Style 4 uses a typed passphrase or the saved key
  and falls back to the open full clone when neither is valid. Styles 0 and 4
  copy the target BSSID; if the MAC cannot be set or verified, the clone
  aborts and the control AP is restored, and stopping the portal restores the
  control AP MAC. The portal card shows the live auth state (`OPEN` or
  `WPA2`) from `portalAuth`.
- Clone portals serve a router firmware-update page (`Firmware Update
  Required` / `INSTALL UPDATE`); `NEW SSID + PAGE` serves provider-styled
  social login pages. Both are simulation pages for authorized tests only.
- Captive sheet timing depends on the phone completing association, DHCP, and
  its captive probe. The portals protect joining phones with a 600 ms
  association/auth guard and a 1.2 s recent-join grace for power-saving
  phones, never kick a joined guest, pin the channel, use 100 TU beacons,
  raise the clone AP inactive timeout to 3600 s, start DNS and HTTP
  before DHCP option 6, use a 60 s DNS TTL, and use a 1-13 country override
  restored on exit for channels 12 and 13. DNS setup stops the DHCP server,
  writes DNS, applies option 6 and restarts the server; portal start fails
  cleanly if the AP IP is still `0.0.0.0`. The portals answer iOS, Android and
  Windows captive probe paths directly (including
  `/captiveportal/generate_204`; `/wpad.dat` and `/favicon.ico` return 404
  before capture). After a capture is recorded, probes return 204 or the
  matching OS 200 success response (Apple Success HTML, Windows NCSI/Connect
  Test, `/success.txt`) so the phone stops flagging the network.
  Give a phone a few seconds after joining, and make sure it joined the clone
  rather than the real AP. For the dashboard portal, rejoin the clone SSID and
  open `http://192.168.4.1:8080`.

### 4. Why does my 5 GHz Wi-Fi show up?

The classic ESP32 in the CYD (ESP32-WROOM-32 class) has a 2.4 GHz radio only:
802.11 b/g/n on channels 1 to 13, with no 5 GHz transceiver. It cannot scan or
join a 5 GHz-only network (channels 36 and up). Your 5 GHz SSID still appears
in the scan list because most routers share one SSID across both bands (band
steering), or a 2.4 GHz access point or extender uses the same name. The entry
you see is that name on 2.4 GHz, and the channel shown is its 2.4 GHz channel.
Only dual-band chips such as the ESP32-C5 can see and use 5 GHz.

### 5. What is the default hotspot password, and how do I change it?

The `CYDRA-CONTROL` hotspot defaults to `cydra123`. Change it from
`SYSTEM -> WEB PASS` on the CYD or from the dashboard device card before using
it around other people. The new password must be 8 to 10 printable characters
with no spaces; it is stored under `cydweb/pass`, and you must reopen
`WEB CTRL` or reboot for it to take effect.

### 6. What is the pair code?

Every time `WEB CTRL` starts, the CYD generates and shows a 4-digit pair code.
The dashboard asks for it once. Every `/api/*` request must include it (as `k`
query argument or `X-Pair` header); missing or wrong codes get HTTP 403 with
`{"ok":false}`. After 8 wrong codes in a row from one client, that client gets
an exponential lockout: 30 s, then 60, 120, 240, 480 and 900 s (15 min cap).
The pair code is not rotated, and the correct code still works and resets that
client's failure count; other clients are unaffected. Opening `WEB CTRL` again
regenerates the code and refreshes the panel. The HTML page at `/` is served on
the hotspot without pairing, so keep the AP password set and control who can
join the hotspot.

### 7. Why does the SD card fail on the 3.5" board?

The 3.5" build must keep the TFT on HSPI so the SD slot's VSPI bus (pins 5, 18,
19, 23) is free. `platformio.ini` sets `-DUSE_HSPI_PORT=1` for both `cyd28` and
`cyd35`. Check that this flag is present if you use custom build flags. Also
use a FAT32 card of 32 GB or less, make sure it is fully seated, and use RETRY
on the mount screen.

### 8. Touch is rotated, offset, or misses taps. What should I do?

Run `CALIBRATE`. It is the first row of the `WI-FI / TOUCH` menu so it stays
reachable even with bad touch mapping. You can also hold BOOT while powering
on, through the splash, to force the calibration wizard. The factory fallback
map swaps axes because the touch controller is rotated 90 degrees relative to
the LCD, but it is only an approximation. Calibration is stored in NVS under
`cydcal` and survives a normal app-only upload; a full erase removes it.
The touch driver filters noisy reads, checks XPT2046 pressure channels, bridges
brief dropouts, applies jitter hysteresis and validates calibration spans and
axis flags on load. `TOOLS -> TOUCH READ` shows raw and mapped coordinates,
pressure and sample counters, and warns when no valid calibration is stored.

### 9. How do I exit a screen or stop a running test?

Tap the header band (the top strip with the X) or press BOOT. Menus and tools
use a shared exit poll: BOOT must be low for about 25 ms, and any tap in the
header band counts as back. Long-running radio tests, games, and the SD mount
screen all poll this, so the X and BOOT work even while a tool owns its loop.
Many tests also stop on a normal screen tap. If a screen ever fails to respond,
BOOT is the hard exit.

### 10. How do I build, flash, or update the firmware?

PlatformIO is the supported path:

```bash
pio run -e cyd28          # build for the 2.8" board
pio run -e cyd28 -t upload
pio run -e cyd35          # build for the 3.5" board
pio run -e cyd35 -t upload
pio device monitor        # 115200 baud
```

Release merged images (`dist/cydra-cyd28-full.bin`,
`dist/cydra-cyd35-full.bin`) can be flashed at offset `0x0` with `esptool.py`.
Back up anything stored on the board
first, because a merged image replaces the bootloader and partition table. An
app-only PlatformIO upload leaves stored settings in NVS intact. CI builds
both environments on pushes and pull requests; it does not flash hardware.

### 11. The board will not boot, or I flashed the wrong image. Can I recover it?

Flash the matching merged image at offset `0x0` (`dist/cydra-cyd28-full.bin`
for the 2.8" board, `dist/cydra-cyd35-full.bin` for the 3.5" board), or run
the matching `pio run -e cyd28 -t upload` / `cyd35 -t upload`. If upload does not start, hold
BOOT while plugging in or resetting the board to force the ROM bootloader, and
use a data-capable USB cable. If the flash layout is corrupt, run
`esptool.py --chip esp32 --port PORT erase_flash` and flash again; this erases
NVS, including calibration, passwords, scores, and saved credentials. A wrong
panel image usually gives a dark or distorted screen rather than a dead board.
The ESP32 ROM bootloader is normally recoverable; hardware damage is not.

### 12. Which SD cards are supported?

FAT32 cards of 32 GB or smaller. exFAT and larger cards are not supported.
Pins are CS 5, CLK 18, MOSI 23, MISO 19 on VSPI. The device SD browser lists
files and folders, appends `/cyd-log.txt`, and supports long-press INFO,
RENAME, DELETE (empty folders only) and NEW FOLDER. The pair-gated dashboard SD
browser lists folders (directories first, up to 100 entries), previews text
files (checks the first and last 4 KB for binary content; files larger than
4 KB return only the last ~4 KB, and binary files show a size notice) and
downloads files. Credential values are never written to the card.

### 13. What BLE features are included? Can Cydra deauth or sniff BLE connections?

Cydra includes BLE scan with a device detail overlay (address and type, RSSI,
bounded service UUID list and manufacturer data hex), a BLE advertising test
(non-connectable advertising with `IPHONE`, `ANDROID`, `SAMSUNG`, `SWIFTPAIR`
and `EVERYTHING` rotating modes, chosen from the on-screen picker and advanced
with a tap), and a BLE HID keyboard that advertises as `CYDRA KEYS` with an
on-screen QWERTY and a shift/caps layer (long-press a letter row to toggle
caps). It does not include BLE deauthentication, connection sniffing, or
jamming. Use the advertising test only on your own devices and in environments
where you are authorized. NimBLE is deinitialized when you leave each BLE
screen.

### 14. What keys does Pass Test try?

The device `PASS TEST` tries five keys against each visible AP: `12345678`,
`123456789`, `1234567890`, `password`, and `11111111`. It waits up to 3.8 s per
key with a 1.2 s early-fail grace, and tests open APs once. Matches are saved
to Saved Creds. Failed BSSIDs are cached under `cydpasstest/fail` and skipped
on later sweeps until you use `CLEAR FAILED`.

The dashboard Pass Test uses a 12-key list: `12345678`, `123456789`,
`1234567890`, `password`, `password1`, `qwerty123`, `11111111`, `00000000`,
`admin123`, `1234abcd`, `12345678a`, and `internet`. Open networks get a 3.5 s
association wait and secured networks get 6.5 s per key. Hits are saved to
Saved Creds, and the dashboard clear control resets the failed-key cache.

### 15. Where are captured credentials stored? Are they uploaded anywhere?

No. There is no cloud account, telemetry, or external upload. Captured and Pass
Test entries are stored in NVS under `cydsavedLogins/log` (capped at roughly
3500 characters, oldest lines dropped first) and shown in `SAVED CREDS` on the
device and in the dashboard. The live capture rail on screen is RAM only and
lasts for the current session. Credential NVS writes are deferred until after
the portal HTTP reply is sent. The SD session marker writes firmware version,
timestamp, and entry count, never credential values. Default builds do not print
captured values to serial; the `CYD_DEBUG` define gates those debug lines and is
not set in `platformio.ini`. Clearing Saved Creds from the device or dashboard
removes the stored log; the dashboard clear also removes `/cyd-log.txt` if the
card is mounted. The dashboard SD preview/download routes read only files on
the card and are gated by the pair code.

### 16. Which games are included?

Six: Snake, Orbit, Matrix, Pong, Reaction, and Memory. They use touch controls
(swipe steering in Snake, tap-to-reverse in Orbit, drag paddle in Pong, and so
on), exit with the header X or BOOT, and store best scores in NVS under
`cydgame`. The `GAMES -> HIGH SCORES` screen shows the saved bests for all six
games (Matrix and Pong show `--` because they do not store a score). After the
idle timeout selected in `SYSTEM -> SCREENSAVER`, the dimmed rotating ASCII
screensaver starts; the first tap or BOOT wakes the screen, restores brightness and does
not act on the game.

### 17. What license is Cydra under? How do I contribute or report a problem?

MIT, see [LICENSE](../LICENSE). Read [CONTRIBUTING.md](../CONTRIBUTING.md) before
opening a pull request, use the GitHub issue templates for bugs and feature
requests, and see [TESTING.md](TESTING.md) for the build matrix and hardware
test checklist. Report security problems privately as described in
[SECURITY.md](../SECURITY.md) instead of opening a public issue. Participation
is covered by [CODE_OF_CONDUCT.md](../CODE_OF_CONDUCT.md).

### 18. Can I use the Arduino IDE instead of PlatformIO?

PlatformIO is the supported path. For an Arduino IDE build, use the PlatformIO
pins (`espressif32@6.9.0`, `TFT_eSPI 2.5.43`, `NimBLE-Arduino 1.4.3`), select
ESP32 Dev Module, mirror the `-D` panel flags from `platformio.ini` (driver,
resolution, pins, `USE_HSPI_PORT`, fonts) in TFT_eSPI's `User_Setup.h` or build
settings, select partition scheme **Huge APP (3MB No OTA/1MB SPIFFS)**
(`huge_app.csv`), and add the `-Wl,--allow-multiple-definition` linker flag
(required for the raw-frame sanity-check override). PlatformIO is the only
fully supported build path because the flags stay in one place and both board
environments build the same way.

### 19. Why does WI-FI SCAN show no networks?

WI-FI SCAN runs a blocking 2.4 GHz sweep with retries and a radio reset on
failure, so it pauses for a few seconds and then shows the result list. If the
sweep fails it shows `Scan failed` with `Tap to retry.`; tap anywhere outside
the header to retry, and tap the right gutter to page when the list is long.
If the list is empty:

- **Check the footer.** The scan footer reads `2.4G ONLY`, and each row shows
  `chN RSSI` on the right.
- **Leave WEB CTRL or a portal first.** WI-FI SCAN switches the radio to
  station mode, so stop any active control AP or portal session before
  scanning.
- **Only 2.4 GHz is visible.** 5 GHz-only SSIDs and 5 GHz-only channels never
  appear; hidden 2.4 GHz APs show as `<hidden>`. A shared-name router appears
  here only if it still beacons on 2.4 GHz (see FAQ 4).
- **Move closer and retry.** Weak or distant APs can be missed; put the board
  in the same room as the AP and run the scan again.
- **Reboot and try once more.** If it still reports zero after a retry and a
  reboot, reflash the firmware and test again; if the board still finds no
  networks where a phone finds 2.4 GHz APs, the radio or antenna may be the
  fault.

### 20. What are the Field Apps?

`TOOLS -> FIELD APPS` holds four local utilities: `STOPWATCH` (millis-based
centisecond timing with START/STOP, LAP and RESET), `TIMER` (1, 3, 5 or 10
minute presets with tap pause/resume and a TIME UP state), `DICE` (animated
roll with an 8-roll history) and `PASSWORD GEN` (8/12/16/24 characters using
LETTERS, LTR+DIG or ALL+SYM sets, shuffled with guaranteed character classes
and a strength rating). They use `esp_random()` for rolls and passwords and
store nothing on the network.

### 21. Why do STATUS LED or AUTO-BRIGHT do nothing on my 3.5-inch board?

The RGB status LED (GPIO 4/16/17) and LDR (GPIO 34) are confirmed only on the
2.8" ESP32-2432S028R CYD pinout. Both features are compiled in only when
`TFT_BL == 21` (`CYD_HAS_RGB_LED` / `CYD_HAS_LDR`); the 3.5" CYD has different
wiring, so both are inactive there. On the 2.8" board the LED shows boot
rainbow, idle breathing, scan sweep, portal pulse and error flash patterns, is
toggleable in `SYSTEM -> STATUS LED`, and auto-brightness follows the smoothed
LDR in `SYSTEM -> AUTO-BRIGHT` (40..255; manual brightness change turns it
off). Both preferences live in `cydset`.

### 22. How does the screensaver work?

`SYSTEM -> SCREENSAVER` offers OFF (default), 30 SECONDS, 1 MINUTE and
3 MINUTES (stored as `cydset/idle`). When the selected timeout elapses without
input, the panel enters a dimmed rotating animated ASCII screensaver (six
scenes: ocean, party parrot, matrix rain, warp starfield, spinning donut and
walking turtle; a new random scene every 15 s, no clock) with the backlight
capped at 36. The first tap or BOOT press wakes the screen, restores
the saved brightness and is swallowed, so it does not activate the control
underneath; tap again to act. Screens that poll the shared wait helpers and
screensaver tick repaint themselves after waking.

### 23. Why do BEACON SPAM names appear as secured WPA2 networks?

The beacon engine advertises a WPA2-PSK/CCMP RSN IE so iOS and modern scanners
list the names instead of filtering open spam beacons. `NAME SET` chooses ALL,
ARABIC ONLY, ENGLISH ONLY, REALISTIC or RANDOM MIX over the built-in pools.
Beacons park on channels 6/1/11 for 2.8 s each, send three copies per visible
name with 100 TU beacons and a rising TSF, and derive a stable locally
administered BSSID from the SSID hash. The dashboard beacon engine uses the
same RSN and hash scheme and takes 40 ms peeks when a phone is on the control
AP. Only use it in an authorized test area; nearby devices will see the names.

### 24. What are the router-update and social login pages?

Clone portals serve a `Firmware Update Required` page whose submit button reads
`INSTALL UPDATE`, followed by a `Firmware update complete` success page;
`NEW SSID + PAGE` serves Google, Instagram, Facebook, Microsoft, Apple or Email
styled login templates. These are simulation pages for authorized captive
portal assessments. They do not install firmware and do not authenticate
anywhere. Only run portals on networks and with users who have agreed to the
test.
