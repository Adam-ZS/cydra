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

An iPhone remembers a WPA2 network by its SSID and can try that saved profile
when it sees an open clone with the same SSID and BSSID. The security mismatch
can make iOS report "Unable to connect" and fall back to the real AP. Cydra
avoids this where it can:

- If a valid key for the target is stored in Saved Creds (from an earlier
  capture or Pass Test), the portal raises a WPA2 clone with the exact SSID and
  target BSSID so the saved profile auto-joins.
- With no stored key, the device portal raises an open AP named
  `<SSID> Guest` with its own BSSID, so there is no saved-profile collision.
  On the dashboard, the `STYLE` picker offers same name (space), invisible
  (zero-width suffix), guest suffix (`_Guest`), and clone BSSID. With no stored
  key, prefer guest suffix or invisible; clone BSSID with no key is an open
  exact-name clone and the dashboard warns about it.
- Captive sheet timing depends on the phone completing association, DHCP, and
  its captive probe. The portals start with a calm window, hold quiet windows
  after joins and auth/assoc frames, pin the channel, use 100 TU beacons, point
  DHCP DNS option 6 at the portal, and answer iOS, Android, and Windows captive
  probe paths directly. After a capture is recorded, probes receive success
  responses so the phone stops flagging the network. Give a phone a few seconds
  after joining, and make sure it joined the clone rather than the real AP. For
  the dashboard portal, rejoin the clone SSID and open
  `http://192.168.4.1:8080`.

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
`{"ok":false}`. After 8 wrong codes in a row, pairing locks for 30 seconds.
Opening `WEB CTRL` again regenerates the code. The HTML page at `/` is served
on the hotspot without pairing, so keep the AP password set and control who can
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
`TOOLS -> TOUCH READ` shows raw and mapped coordinates for checking a panel.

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
app-only PlatformIO upload leaves stored settings in NVS intact.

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
Pins are CS 5, CLK 18, MOSI 23, MISO 19 on VSPI. The SD browser lists root files
and folders and can append `/cyd-log.txt`. Credential values are never written
to the card.

### 13. What BLE features are included? Can Cydra deauth or sniff BLE connections?

Cydra includes BLE scan, a BLE advertising test (non-connectable advertising
with Apple, Fast Pair, Swift Pair, and rotating modes), and a BLE HID keyboard
that advertises as `CYDRA KEYS` with an on-screen QWERTY. It does not include
BLE deauthentication, connection sniffing, or jamming. Use the advertising test
only on your own devices and in environments where you are authorized. NimBLE
is deinitialized when you leave each BLE screen.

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
lasts for the current session. The SD session marker writes firmware version,
timestamp, and entry count, never credential values. Default builds do not print
captured values to serial; the `CYD_DEBUG` define gates those debug lines and is
not set in `platformio.ini`. Clearing Saved Creds from the device or dashboard
removes the stored log; the dashboard clear also removes `/cyd-log.txt` if the
card is mounted.

### 16. Which games are included?

Six: Snake, Orbit, Matrix, Pong, Reaction, and Memory. They use touch controls
(swipe steering in Snake, tap-to-reverse in Orbit, drag paddle in Pong, and so
on), exit with the header X or BOOT, and store best scores in NVS under
`cydgame`.

### 17. What license is Cydra under? How do I contribute or report a problem?

MIT, see [LICENSE](../LICENSE). Read [CONTRIBUTING.md](../CONTRIBUTING.md) before
opening a pull request, use the GitHub issue templates for bugs and feature
requests, and see [TESTING.md](TESTING.md) for the build matrix and hardware
test checklist. Report security problems privately as described in
[SECURITY.md](../SECURITY.md) instead of opening a public issue. Participation
is covered by [CODE_OF_CONDUCT.md](../CODE_OF_CONDUCT.md).

### 18. Can I use the Arduino IDE instead of PlatformIO?

PlatformIO is the supported path. For an Arduino IDE build, install TFT_eSPI
and NimBLE-Arduino, select ESP32 Dev Module, and mirror the `-D` panel flags
from `platformio.ini` (driver, resolution, pins, `USE_HSPI_PORT`, fonts) in
TFT_eSPI's `User_Setup.h` or build settings. PlatformIO is recommended because
the flags stay in one place and both board environments build the same way.
