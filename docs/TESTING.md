# Testing Cydra

Cydra has no automated test suite. The GitHub Actions workflow
(`.github/workflows/ci.yml`) compiles both PlatformIO environments (`cyd28`
and `cyd35`) on push and pull request; it does not run hardware checks. The
verification path is:

1. Build both PlatformIO environments.
2. Run the static and documentation checks touched by your change.
3. Run the relevant manual checks on a physical board.
4. Report exactly what you ran and what you observed.

A successful compile proves the code builds. It does not prove touch, display,
SD, BLE, or RF behavior. Only mark an item **hardware-verified** when you
observed it on a real board and recorded the setup. Otherwise mark it
**untested**.

All radio tests must be run only on networks and devices you own or have
explicit, written permission to test. Use your own test AP and your own client
devices for the active tools.

## Build matrix

Run from the repository root. If `pio` is not on your `PATH`, use your
PlatformIO virtualenv binary, for example `.venv/bin/pio`.

```bash
# both supported targets
pio run -e cyd28
pio run -e cyd35

# optional: keep PlatformIO's package cache inside the project
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd35
```

Build matrix:

| Target | Hardware | Expected result |
| --- | --- | --- |
| `cyd28` | ESP32-2432S028R (2.8", ILI9341, backlight GPIO 21) | Build succeeds with no errors |
| `cyd35` | ESP32-3248S035 (3.5", ST7796, backlight GPIO 27) | Build succeeds with no errors |

Building both environments is required for a pull request, including docs
changes that sit next to the firmware. Warnings are not errors, but report any
new warnings in your PR notes. The `-Wl,--allow-multiple-definition` link flag
is expected and needed for the raw 802.11 sanity-check override.

### Flashing for hardware tests

```bash
pio run -e cyd28 -t upload --upload-port /dev/ttyUSB0
pio run -e cyd35 -t upload --upload-port /dev/ttyUSB0
```

Use the correct environment and port for your board (see
[HARDWARE.md](HARDWARE.md)). For a clean NVS state (no saved calibration,
password, theme, scores, or credentials), erase the flash with `esptool.py
--chip esp32 --port PORT erase_flash` before uploading again. Erasing removes
all stored settings; back up anything you want to keep first.

## Serial capture

The monitor speed is 115200 (`monitor_speed` in `platformio.ini`), with the
ESP32 exception decoder filter enabled. Capture the log while testing so
portal, calibration, and crash details are available if something fails:

```bash
pio device monitor | tee /tmp/cydra-serial.log
```

If `pio` cannot open the port, check that another monitor is not holding it and
that your user has permission to access the serial device. The boot banner
includes the Cydra version (0.4.0 in this tree) and the reset reason; `[UI]`
and `[CAL]` lines show the detected panel, touch calibration state, and
calibration values. Device portal startup logs `[PORTAL]` lines. WPS capture
shows its fields on screen rather than serial in this tree. Captured credential
values are not printed to serial in default builds; they are behind the
optional `CYD_DEBUG` define, which is not set in `platformio.ini`.

## Static and documentation checks

Run these when they apply to your change.

### Dashboard JavaScript syntax

The dashboard HTML lives in the `DASH` raw string in
`firmware/cydra/webui.cpp` and contains one inline `<script>` block. If you edit
it, extract the script and check it with Node.js:

```bash
python3 - <<'PY'
import pathlib, re, subprocess, tempfile
src = pathlib.Path("firmware/cydra/webui.cpp").read_text(encoding="utf-8")
dash = re.search(r'const char DASH\[\] PROGMEM = R"HTML\((.*?)\)HTML";', src, re.S).group(1)
for i, js in enumerate(re.findall(r"<script>(.*?)</script>", dash, re.S)):
    with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as fh:
        fh.write(js)
        path = fh.name
    subprocess.run(["node", "--check", path], check=True)
    print(f"script {i}: syntax OK")
PY
```

If `node` is not installed, note that in the PR and mark the browser-based
smoke check as untested rather than skipping it silently.

### API JSON checks

Pair with the device first, then use the 4-digit code shown on `WEB CTRL` to
pull real responses and validate them as JSON. Replace `1234` with your code
and keep this on your own hotspot:

```bash
curl -s "http://192.168.4.1:8080/api/status?k=1234" | python3 -m json.tool
curl -s "http://192.168.4.1:8080/api/scan?k=1234" | python3 -m json.tool
```

Missing or wrong codes must return `403` with `{"ok":false}`:

```bash
curl -s -o /dev/null -w "%{http_code}\n" "http://192.168.4.1:8080/api/status"
```

### GitHub templates (YAML)

After editing anything under `.github/`, validate the YAML:

```bash
python3 - <<'PY'
import glob, yaml
for path in sorted(glob.glob(".github/**/*.yml", recursive=True)):
    with open(path, encoding="utf-8") as fh:
        yaml.safe_load(fh)
    print("ok", path)
PY
```

The issue forms use GitHub's issue-form schema (`name`, `description`,
`body` with `type`/`attributes`, unique `id` fields, and `validations` only on
supported input types). Check the rendered preview on GitHub when changing
form fields.

### Documentation and public-tree checks

- From the repository root, verify that no em dashes (U+2014) or en dashes
  (U+2013) were introduced in documentation:

  ```bash
  grep -RInP '\x{2013}|\x{2014}' docs CONTRIBUTING.md SECURITY.md .github && \
    echo "dash found" || echo "no em or en dashes"
  ```

- Check whitespace and conflict markers with `git diff --check`.
- Check that every relative Markdown link resolves to a file in the tree. The
  documentation links to `README.md`, `CONTRIBUTING.md`, `SECURITY.md`,
  `LICENSE`, `CODE_OF_CONDUCT.md`, and the files in `docs/`.
- Public-tree hygiene: review `git diff` for private-build labels, personal
  names, crude text, real captured credentials or SSIDs, tokens, and local
  absolute paths. Run your private blocklist grep against the diff before
  pushing, and keep the blocklist itself outside the public repository so the
  banned strings are not added to this tree.
- `README.md` and `CHANGELOG.md` must agree with the firmware behavior you
  changed. Do not claim a feature is hardware-verified unless someone ran it.

## Manual device test matrix

Run what applies to your change on at least one physical board. Test both
`cyd28` and `cyd35` when the change touches display geometry, touch, SD, or
panel-specific code. Keep a test log with the result column filled in as
`hardware-verified`, `untested`, or `failed` plus a note.

### Boot, display, and touch

| Check | What to verify |
| --- | --- |
| Boot banner and splash | Serial prints the Cydra version and reset reason; splash lines, READY pill, progress bar, and version fit without overlap on both 240 px and 320 px wide panels. |
| Panel and colors | Color test shows distinct bars with no dead pixels or tint; smiley test animates and returns. |
| First-boot calibration | On an erased board the calibration wizard starts; four corner taps and the center check complete; touch then lands on the intended tile and menu row. |
| Forced calibration | Hold BOOT while powering on; release after the splash; the wizard starts even with valid stored calibration. |
| Calibration persistence | Reboot and upload the app again without erasing; calibration still works and `[CAL]` shows stored values. |
| Touch read and fallback | `TOOLS -> TOUCH READ` reports raw and mapped coordinates; BACK and QUIT leave; with no stored calibration the warning is shown. |
| Brightness | SYSTEM -> BRIGHTNESS and dashboard brightness change the panel; a reboot restores the saved level and never boots below the visible floor. |

### Exit, X, and BOOT behavior

| Check | What to verify |
| --- | --- |
| Header X | Tapping the top header band leaves every screen that draws the back X, including long-running tools. |
| BOOT exit and back | BOOT leaves screens and long-running tools; a slow tap does not open two screens because menus wait for finger lift. |
| Stop controls | `DEAUTH FLOOD`, `TARGET DEAUTH`, `BEACON SPAM`, `PASS TEST`, `WPS SCAN`, `WPS CAPTURE`, `AUTH FLOOD`, `PROBE FLOOD`, `PROBE SNIFF`, `CHANNEL MAP`, `DEAUTH IDS`, and `WEB CTRL` stop on BOOT and on the documented tap/header X control. |
| No trapped screens | On both boards, header X and BOOT return from games and from the SD mount-failure screen. |

### Wi-Fi survey and recon tools

| Check | What to verify |
| --- | --- |
| `WI-FI SCAN` | Lists 2.4 GHz APs with SSID, channel, RSSI, and encryption; hidden SSIDs show as hidden; results are sorted by signal; tap rescans; exit works while a scan is running. |
| `PROBE SNIFF` | Collects probe requests while hopping; list pages with the right-edge rail; tap or BOOT exits and returns to the menu. |
| `CHANNEL MAP` | Bars respond to nearby traffic per channel 1 to 13; exit works. |
| `DEAUTH IDS` | Counts deauth and disassoc frames; recent events show channel and subtype; running an authorized deauth test against your own AP increments the counters. |
| `OPEN WIFI` | Lists open APs; connects to your own open test AP; shows IP and signal; exit returns cleanly. |
| Re-entry after survey | Run a survey tool, exit, and run it again; the second run scans normally. |

### Active wireless tools (own test AP and clients only)

| Check | What to verify |
| --- | --- |
| `DEAUTH FLOOD` | With your own AP and client: client, kick, AP, and TX counters update; a test client is disconnected; tap, header X, or BOOT stops it; the radio works normally for the next tool. |
| `TARGET DEAUTH` | Picks one test AP and pins its channel; only clients observed on that AP are kicked; broadcast fallback is used only before any client is seen; stop works. |
| `BEACON SPAM` | Each name set (`ALL`, `ARABIC ONLY`, `ENGLISH ONLY`) produces beacon bursts with distinct fake BSSIDs while hopping 1 to 13; tap or BOOT stops it. |
| `AUTH FLOOD` | Targets the selected test AP and increments the auth frame count; tap or BOOT stops it. |
| `PROBE FLOOD` | Frame counter rises while channels hop; the on-screen text matches the build; tap or BOOT stops it. |
| `PASS TEST` find | Against your own test AP with one of the five device keys, the sweep reports the match, shows the key on the results screen, and writes it to `SAVED CREDS`. |
| `PASS TEST` cache | After a full miss, the BSSID is reported as skipped on the next sweep and in `tested / skipped`; `CLEAR FAILED` wipes the cache and the AP is tested again. |
| `SAVED CREDS` | Newest entries are first; entries persist across reboot; clearing empties the list and survives reboot. Open APs are recorded as open. |
| `WPS SCAN` | On your own WPS-enabled test AP, the AP appears with channel and RSSI; long lists page with the rail; tap rescans; exit stops the sweep. |
| `WPS CAPTURE` | Scans for WPS APs, lists visible targets, starts a capture on your test AP, and updates the EAPOL frame count, M1 to M8 message rail, and registrar public key on screen; hidden APs are skipped; stop and the 60 second timeout exit cleanly. |

### Evil Portal on the device

Use your own test AP and your own client phones. Record phone model and OS.

| Check | What to verify |
| --- | --- |
| Captive clone, no stored key | After scanning and picking your test AP, the clone starts as an open AP named `<SSID> Guest` (trimmed to 32 bytes) with its own BSSID, not the target BSSID. |
| Captive sheet and capture | A phone that joins the open clone shows the login page or captive sheet; submitting a test value reaches the confirmation page, which does not echo the submitted value; Saved Creds and the on-screen capture rail receive the entry. |
| Post-capture behavior | After submission, subsequent captive probe paths receive OS success responses so the phone stops flagging the network; the visitor row shows OS and IP. |
| Captive clone, stored key | Save a valid key for your test SSID first (portal or Pass Test). The clone starts as WPA2 with the exact SSID and target BSSID; a phone with that saved profile auto-joins without "Unable to connect" and shows the captive sheet. |
| Deauth clone | Pick your test AP: clone starts with no deauth during the calm window; kicks run faster than CAPTIVE CLONE; once a test phone joins the clone, broadcast kicks stop and only unicast kicks for other real-AP clients continue. |
| Quiet windows | Joining the clone is not interrupted by a kick burst during handshake; after capture there is a quiet gap before kicks resume. |
| Hidden target | Pick a hidden AP, enter a typed SSID, and confirm the clone starts hidden with that SSID; pressing back cancels cleanly. |
| `NEW SSID + PAGE` | Starts an unrelated SSID with no deauth; each provider page (GOOGLE, INSTAGRAM, FACEBOOK, MICROSOFT, APPLE, EMAIL) loads; submitting the form records the entry and shows the confirmation page. |
| Clean exit | Exiting by header X, BOOT, or tap stops HTTP and DNS, restores the factory softAP MAC, turns Wi-Fi off, and a later portal or dashboard starts with the normal MAC and no stale state. |
| Re-entry | Start a portal, stop it, then start another portal and the web dashboard; all start cleanly on both boards. |

### Phone dashboard (`CYDRA-CONTROL`)

| Check | What to verify |
| --- | --- |
| Join and open | `SYSTEM -> WEB CTRL` shows SSID, password, address `http://192.168.4.1:8080`, and a 4-digit pair code; a phone joins `CYDRA-CONTROL` with the stored password and loads the page. |
| Pairing | The page asks for the pair code; a wrong code fails; eight wrong codes lock pairing for 30 seconds; the correct code works and resets the failure count; reopening `WEB CTRL` regenerates the code. API calls without a code return HTTP 403 `{"ok":false}`. |
| Hotspot password | `SYSTEM -> WEB PASS` and the dashboard reject values outside 8 to 10 printable non-space characters; an accepted 9 or 10 character password is shown masked and works after reopening `WEB CTRL` or rebooting. The saved password is not truncated. |
| Status header and scan | Sticky header shows mode, counters, and live channel; `SCAN` fills the network list; selecting a network works for radio tools and portal. |
| Deauth all and target | Starting from the phone increments counters; the phone stays associated while scans hop because the AP parks on the home channel and peeks; STOP returns to idle. |
| Beacon, auth load, probe load | Each mode starts and stops from the dashboard; counters change; none can start while a portal is live and return the portal-running error. |
| Recon modes | Probe sniff, channel map, and deauth IDs start from the phone; channel bars update; stop works. |
| Web portal, stored key | With a stored key for a non-open test network, the portal clones it as WPA2 with the exact SSID; the API reply is not cut off; rejoin the clone SSID and open `http://192.168.4.1:8080`; captures appear in Saved Credentials with visitor OS and IP. |
| Web portal, twin styles | Without a key, test each `STYLE`: same name (space), invisible (zero-width suffix), guest suffix (`_Guest`), and clone BSSID. Clone BSSID uses the target SSID and BSSID and warns when the target is secured with no saved key. |
| Web portal stop | `STOP PORTAL` returns the radio to `CYDRA-CONTROL` on the original control MAC and channel; the dashboard remains reachable at `192.168.4.1:8080`. |
| Web portal exit | Leaving `WEB CTRL` while a portal is live tears down the portal, servers, DNS, and radio; re-entering `WEB CTRL` shows the original AP and a new pair code. |
| Web Pass Test | Starts after a scan; open networks get the association wait; secured networks step the 12-key list; hits appear in Saved Credentials; stop/clear work. |
| Web WPS | Scan lists WPS results; capture starts and stop/60 second timeout ends it; status log fields update. |
| Saved credentials and SD | Saved list shows entries; `SAVE SESSION MARKER` appends a header to `/cyd-log.txt` with timestamp, firmware version, and credential count, and contains no credential values; clear removes saved credentials and the SD session log. |
| Device and security | Brightness buttons change the panel; reboot works; effects (globe, radar, color) draw on the CYD and exit back to the `WEB CTRL` info screen on BOOT or tap. |

### SD card

| Check | What to verify |
| --- | --- |
| Mount and browse | A FAT32 card of 32 GB or less mounts; files and folders open; the browser pages correctly; exit releases the bus. |
| Field log | The SD browser or dashboard marker appends to `/cyd-log.txt`; the file contains version, timestamp, and counts, never credential values. |
| Bad or missing card | No card shows `NO CARD`; a non-FAT32 or oversized card shows `MOUNT FAILED` with the reason; RETRY and EXIT work. |
| 3.5" SD | On `cyd35`, the card mounts and browses with `-DUSE_HSPI_PORT=1` set. Removing that flag is a useful failure check if SD issues are reported. |
| Remount | Leaving and re-entering the SD browser or dashboard SD card mounts again after the card is removed and reinserted. |

### BLE

| Check | What to verify |
| --- | --- |
| `BLE SCAN` | Lists nearby BLE advertisers with name or address and RSSI, sorted by signal; rail paging works; header X or BOOT exits and the radio returns to normal Wi-Fi tools. |
| `BLE SPAM` (advertising test) | Tap cycles `APPLE`, `FASTPAIR`, `SWIFTPAIR`, and `ALL`; the packet counter rises; exit stops advertising and deinitializes BLE. Observe only on your own devices. |
| `BLE KEYS` | Advertises as `CYDRA KEYS`; pairing from your own host shows the pairing state and then `LINKED`; the on-screen keyboard types characters into the host; TEST sends a test key; repeated enter/exit sessions still pair and no stale state blocks re-entry. |
| BLE cleanup | After any BLE screen, run a Wi-Fi tool and another BLE screen; both still work. |

### Games

| Check | What to verify |
| --- | --- |
| Snake | Swipe steers with the two-turn buffer; tap pauses; header X and BOOT exit; best score persists across reboot. |
| Orbit | Tap reverses the satellite; nodes collect and mines are avoided; best orbit persists; exit works. |
| Matrix | Glyph rain runs; tapping a column produces a bright surge; exit works. |
| Pong | Dragging anywhere moves the paddle; a quick tap serves and pauses; CPU rallies; exit works. |
| Reaction | Tap on green registers; session and all-time best are tracked; exit works. |
| Memory | 4x4 tiles flip, matches clear, mismatches flip back; best run persists; exit works. |

### System, recovery, and re-entry

| Check | What to verify |
| --- | --- |
| System info and about | Chip, cores and clock, flash, sketch, heap, low-water, uptime, die temperature, reset reason, SDK, MAC, and version are shown. |
| Themes | Picker pages all 20 rows through the right gutter (`first-last/20` footer, swatch chips, `NOW` marker); tapping a row previews it live with an `n/20` counter; KEEP persists across reboot; CANCEL, header X, and BOOT restore the previous look. Verify card and Flipper list layouts and the Penguin header character. |
| Dolphin and Shark themes | Select index 18 Dolphin: ocean palette, waves and bubbles background, pill panels and buttons, wave header/footer, animated procedural dolphin in header/home/splash. Select index 19 Shark: deep-sea sonar palette, sonar rings, teeth and scanlines background, chamfered corners, fin header, hazard footer, animated procedural shark. Both render without garbled glyphs or clipped chrome. |
| White theme and explicit palettes | White (index 4) is the light theme with readable dark text on light panels; legacy themes 0-17 show their upgraded palettes with no washed-out surfaces, and `uiPolishPalette()` does not recolour any skin. |
| Theme pattern and shape hooks | On themes with background patterns, the pattern stays behind panels, menus and text on both 240 and 320 px panels; buttons, tiles, borders and icons follow the active shape, border and icon style; home and splash repaint cleanly on theme change. |
| Theme NVS save and compatibility | KEEP then reboot restores the saved theme from `cydlook/theme` (u8). A board with an older saved index 0-17 still boots into the same index after flashing; indices 18 and 19 persist as well. Erasing NVS falls back to index 0 Field Lens. |
| Deep sleep | Countdown starts; BOOT cancels it; if it sleeps, the backlight and radios turn off; touch or BOOT wakes the board and the firmware boots from the splash. |
| Reboot | SYSTEM -> REBOOT and the dashboard reboot both restart cleanly without unplugging. |
| Tool-to-tool recovery | After each radio tool, immediately open another radio tool or the dashboard; no tool leaves Wi-Fi off, promiscuous mode on, or a clone MAC behind. |
| Bad touch recovery | With deliberately bad calibration, hold BOOT through the splash to enter the wizard, or use the first row of `WI-FI / TOUCH`. |
| Crash and boot recovery | A panic prints a decoded backtrace in the monitor and the next boot reports the reset reason. If a board does not boot after flashing, flash the matching merged image at offset `0x0`; if it will not enumerate, hold BOOT while plugging in or resetting to enter the ROM bootloader, or use `erase_flash` and reflash. |
| Re-entry after reflash | App-only upload keeps calibration, theme, password, scores, and saved credentials; erase and full-image flash start from defaults with the calibration wizard. |

## Reporting results

Use a short block like this in your pull request or issue:

```text
Board: ESP32-2432S028R (cyd28) / ESP32-3248S035 (cyd35)
Firmware: 0.4.0, commit or PR head
Build: pio run -e cyd28 / -e cyd35, PlatformIO version
Flash: app upload / dist/cydra-cyd28-full.bin at 0x0 / erased first
Host: phone model and OS, serial port, SD card size and format
Test AP / client: your own equipment used for radio tests

Hardware-verified:
- [item]: observed result, serial lines or file if relevant
Untested:
- [item]: why it was not run (no second board, no SD card, and so on)
Failed:
- [item]: expected vs actual, steps, log excerpt, issue link
```

Status rules:

- **hardware-verified**: you ran the check on a physical board and saw the
  expected result. Include the board, environment, and anything that affects
  the result (phone OS for portal and BLE, card for SD, channel for RF).
- **untested**: not run on hardware. This is a valid and honest status.
- **failed**: observed behavior differed from expected; include steps, serial
  log excerpt, and a linked issue if one exists.

Do not mark RF, portal, touch, or SD behavior as verified based on a clean
build, a code read, or a simulator. If you only built the firmware, say so.
