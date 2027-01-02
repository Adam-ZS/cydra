# Cydra hardware guide

This page covers the two CYD boards supported by the public Cydra firmware: the
pin map, buses, display and touch details, power, serial, flashing, and the
hardware quirks worth knowing before wiring or debugging a board. For build and
test commands see [TESTING.md](TESTING.md); for firmware internals see
[ARCHITECTURE.md](ARCHITECTURE.md).

Cydra is an authorized-testing toolkit. Use it only on networks and devices
you own or have explicit, written permission to assess.

## Supported boards

| Board | Env | Panel | Native resolution | Cydra UI | Driver flag | Backlight |
| --- | --- | --- | --- | --- | --- | --- |
| ESP32-2432S028R (2.8" CYD) | `cyd28` | ILI9341 | 240x320 | 320x240 landscape (rotation 1) | `ILI9341_2_DRIVER` | GPIO 21 |
| ESP32-3248S035 (3.5" CYD) | `cyd35` | ST7796 | 320x480 | 480x320 landscape (rotation 1) | `ST7796_DRIVER` | GPIO 27 |

Other CYD-like boards and clones can use different panels, touch controllers,
backlight pins, or USB wiring. The build flags in `platformio.ini` cover only
the two boards above; if a clone uses a different panel, the display or
backlight may not work without a new environment.

## ESP32 module and firmware resources

- ESP32 module (ESP32-WROOM-32 class) with dual-core Xtensa LX6 CPU. The chip
  supports up to 240 MHz; Cydra sets the CPU clock to 160 MHz in `setup()` to
  keep the UI responsive while drawing less current than the default 240 MHz.
- 2.4 GHz Wi-Fi (802.11 b/g/n) and Bluetooth LE. Cydra uses the Arduino Wi-Fi
  stack and `NimBLE-Arduino` 1.4.3 for BLE scan, the advertising test, and the
  HID keyboard. There is no 5 GHz radio.
- Typical CYD boards carry 4 MB flash and 520 KB SRAM with no PSRAM. Cydra does
  not require PSRAM. The build uses the `esp32dev` board definition and the
  `huge_app.csv` partition table.
- Radio operation is 2.4 GHz only; channels 1 to 13 are used by the hopping
  tools. The number of channels permitted in your country may be lower.

## Pin map

### Display (HSPI)

| Signal | GPIO | Notes |
| --- | --- | --- |
| TFT MISO | 12 | ESP32 boot strapping pin (MTDI); used as MISO |
| TFT MOSI | 13 | |
| TFT SCLK | 14 | |
| TFT CS | 15 | |
| TFT DC | 2 | |
| TFT RST | -1 | Not driven by a GPIO; panel resets with the board |
| TFT BL | 21 (2.8") / 27 (3.5") | PWM backlight via LEDC channel 7 |
| TFT MISO/MOSI/SCLK/CS/DC | see above | Both builds use `-DUSE_HSPI_PORT=1` |

TFT SPI runs at 40 MHz write and 20 MHz read in `platformio.ini`.

### Touch (XPT2046, bit-banged)

| Signal | GPIO |
| --- | --- |
| Touch CLK | 25 |
| Touch MOSI | 32 |
| Touch MISO | 39 |
| Touch CS | 33 |
| Touch IRQ | 36 |

The touch controller is not on the display SPI bus. `TouchXPT` bit-bangs these
pins so touch input does not contend with TFT updates. GPIO36 is input-only and
has no internal pull-up, so the driver clears stale latches and primes the
panel at boot instead of trusting a floating IRQ line.

### SD card (VSPI)

| Signal | GPIO |
| --- | --- |
| SD CS | 5 |
| SD CLK | 18 |
| SD MOSI | 23 |
| SD MISO | 19 |

The SD slot uses `SPIClass sdSPI(VSPI)`. On the 3.5" board, TFT_eSPI must stay
on HSPI so VSPI is free for the SD slot. The `cyd35` environment therefore sets
`-DUSE_HSPI_PORT=1` just like `cyd28`. Without that flag, the 3.5" build can
have TFT and SD traffic fighting over the same pins. If you flash a 3.5" board
and the SD card will not mount, check that this flag is present.

### Buttons and wake pins

| Signal | GPIO | Use |
| --- | --- | --- |
| BOOT | 0 | Back / skip / stop; force calibration when held through the splash; wake source from deep sleep |
| Touch IRQ | 36 | Wake source from deep sleep (active low) |

BOOT is configured as an input with pull-up. The shared exit poll requires
25 ms of continuous low to register, and screens that poll `exitRequested()`
react to BOOT or a tap in the header band (`y < 40`). BOOT held during the boot
splash waits for release before the calibration wizard starts.

### Onboard extras (confirmed 2.8" CYD only)

| Signal | GPIO | Notes |
| --- | --- | --- |
| RGB status LED R / G / B | 4 / 16 / 17 | Common-anode, active low; PWM via LEDC |
| LDR (light sensor) | 34 | Input-only ADC; raw is high in the dark on the CYD |

`config.h` enables these only when `TFT_BL == 21` (`CYD_HAS_RGB_LED` and
`CYD_HAS_LDR`), which matches the confirmed 2.8" ESP32-2432S028R board. The
3.5" CYD has different wiring, so both features compile out there and
`SYSTEM -> STATUS LED` / `SYSTEM -> AUTO-BRIGHT` have no hardware effect. On
the 2.8" board the RGB LED shows boot, idle, scan, portal and error patterns
and the LDR feeds smoothed auto-brightness (40..255).

## Buses and why HSPI matters

The ESP32 has two general-purpose SPI peripherals used here:

- **HSPI** carries the TFT on both boards (`USE_HSPI_PORT=1`).
- **VSPI** carries the SD card on pins 5, 18, 19, 23, mounted lazily at 10 MHz
  with fallbacks to 4 MHz and 1 MHz.

Keeping them separate avoids pin conflicts between TFT_eSPI and the SD library,
and avoids reconfiguring the TFT pins when a card is mounted or released. The SD
browser releases the bus (`SD.end()`, `sdSPI.end()`, CS high) when it exits;
`webui::sdReleased()` clears the dashboard's cached mount state so the next SD
access remounts the card.

## Display and touch behavior

- Landscape rotation is fixed at rotation 1 in `UI::begin()`. All layout
  constants assume the landscape sizes above.
- Brightness uses PWM on the backlight pin (5 kHz, 8-bit). The saved level is
  clamped to at least 24 out of 255 so a stored very low value or a power cycle
  cannot leave the panel looking dead. Brightness persists in NVS under
  `cydset/bright`.
- Splash lines and menus are sized from the detected panel width and height,
  so the 240 px and 320 px layouts both fit.
- The XPT2046 is rotated relative to the LCD. With no stored calibration, the
  fallback mapping swaps raw Y to screen X (`TOUCH_FALLBACK_SWAP_XY = 1`) and
  maps raw values 200 to 3900 across the panel. That fallback is approximate.
- Run `CALIBRATE` for accurate touch. It is the first entry in the
  `WI-FI / TOUCH` menu so it stays reachable even when touch is misaligned.
  Four corner targets are sampled, the derived mapping is verified with a
  center tap, and the result is stored in NVS (`cydcal`). It survives a normal
  firmware upload because the NVS partition is not rewritten by an app-only
  flash. Holding BOOT through the splash forces the wizard; erasing the whole
  flash removes the stored calibration.
- The driver bridges dropped samples with the last good point for up to 80 ms
  while the IRQ line is still low, then smooths drag reads with an EMA filter.
  If drags feel jumpy, check the panel seating and re-run calibration before
  suspecting the firmware.

## Power and USB

- Power comes from the USB port. Cydra has no battery charging or power
  management code.
- `DEEP SLEEP` in the SYSTEM menu shows a countdown, turns off the radios and
  backlight, and enters `esp_deep_sleep`. It arms GPIO36 (touch IRQ) as an ext0
  wake source and GPIO0 (BOOT) as an ext1 wake source, both active low. BOOT
  during the countdown cancels sleep.
- Waking from deep sleep restarts the firmware from `setup()`.
- Backlight brightness, CPU clock, and radio use affect current draw. If a
  board browns out or reboots during radio tools, try a different USB port or a
  shorter data cable before changing the firmware. USB ports on hubs and
  front-panel headers can sag under bursts.
- The USB connector and USB-serial chip vary between CYD batches. Use a
  data-capable cable; a charge-only cable will power the board but no serial
  port will appear. Depending on the fitted bridge (commonly CH340 or CP210x),
  a driver may be needed on Windows.

## Serial and flashing

### Serial console

- Monitor speed is 115200 in `platformio.ini` (8N1).
- At boot the firmware prints a banner with `Cydra` and the version (0.6.0 in
  this tree) plus the reset reason.
  `UI::begin()` logs `[UI] panel WxH, touch calibrated|uncalibrated` and the
  `[CAL]` calibration map. Touch calibration prints corner and center values.
  Portal and theme code prints `[PORTAL]` and `[THEME]` lines. Portal tests log
  gateway, MAC, and channel results as they start.

Useful commands from the `cydra` folder:

```bash
# build only
pio run -e cyd28
pio run -e cyd35

# build and upload to a specific port
pio run -e cyd28 -t upload --upload-port /dev/ttyUSB0
pio run -e cyd35 -t upload --upload-port /dev/ttyUSB0

# serial monitor (115200 from platformio.ini)
pio device monitor
```

On Linux the port is usually `/dev/ttyUSB0` (or `/dev/ttyACM0`); on macOS
`/dev/cu.usbserial-*`; on Windows `COMx`. Upload speed defaults to 921600. If
the board does not enter the bootloader automatically, hold BOOT, tap reset or
replug the board while holding BOOT, release BOOT, and run the upload again.
Source sketches build from `firmware/cydra/cydra.ino` with the TFT flags from
`platformio.ini`; PlatformIO is the supported build path.

### Prebuilt merged images

Release images are merged full-flash binaries:

- `dist/cydra-cyd28-full.bin` for the 2.8" board
- `dist/cydra-cyd35-full.bin` for the 3.5" board

Flash the matching image at offset `0x0`:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 dist/cydra-cyd28-full.bin
```

Use `dist/cydra-cyd35-full.bin` on the 3.5" board. A merged image replaces the
bootloader and partition table, so back up anything stored on the board first.
Flashing the wrong panel image can leave the display dark or distorted; flash
the image that matches the board.

## Known hardware-only caveats

- **3.5" SD conflict:** `cyd35` requires `-DUSE_HSPI_PORT=1`. It is set in this
  repository. Custom build flags or an old checkout without it can leave the
  SD card unmountable on the 3.5" board.
- **Touch orientation and fallback:** the fallback map swaps axes and is only a
  rough safety net. Always calibrate on a fresh NVS. The saved calibration is
  specific to the panel and survives app-only reflashes, not a full erase.
- **GPIO36 has no pull-up:** do not rely on an internal pull-up on the touch IRQ
  line, and avoid adding long wires to it. The init code samples the panel a
  few times to clear ghost presses.
- **GPIO12 is a strapping pin:** it is wired as TFT MISO on these boards. Do not
  add external pull-ups to that line.
- **2.8-inch extras are board-specific:** the RGB LED (GPIO 4/16/17) and LDR
  (GPIO 34) paths are built only for the confirmed 2.8" pinout. Clones that
  route those pins differently can show wrong LED colors or incorrect
  auto-brightness; disable `STATUS LED` and `AUTO-BRIGHT` on such boards.
- **Raw frame injection:** `platformio.ini` passes
  `-Wl,--allow-multiple-definition` so the firmware's
  `ieee80211_raw_frame_sanity_check` stub replaces the precompiled one. Removing
  it or building without the flag can break deauth, beacon, and portal kick
  transmission.
- **One radio, two roles:** a single 2.4 GHz radio serves the softAP, sniffer,
  and raw TX. The dashboard AP parks on a phone's channel and takes 40 ms peeks
  at other channels while a phone is connected; hopping continuously would drop
  the phone. A portal clone replaces the control AP, so the phone must rejoin
  the clone SSID and reopen `http://192.168.4.1:8080`.
- **SD cards:** FAT32 only, 32 GB or smaller. exFAT and larger cards are not
  supported by this firmware. The slot is mounted with retries at 10, 4, and
  1 MHz; a missing card or failed FAT32 mount shows `MOUNT FAILED` (`no card
  or FAT32 mount failed`) with auto-retry plus `RETRY` / `EXIT`. `NO CARD`
  appears only in the SD header info when no card is detected.
- **Portal softAP behavior:** portals start as plain `WIFI_AP` on the target
  channel. Forcing the STA channel before `softAP()` was observed to make the
  AP fail to come up on some CYD boards, so the firmware configures the AP
  first, then pins the channel and verifies the clone MAC where applicable.
- **No hardware self-test suite:** the repository has no automated hardware
  tests. Display, touch, SD, BLE, and RF behavior depend on the specific board,
  card, phone, and RF environment. Use [TESTING.md](TESTING.md) and record what
  was actually verified on hardware.
- **Full-image flashing replaces bootloader and partitions:** an app-only
  `pio run -e <env> -t upload` is less invasive when you only need to update
  firmware. Use the merged binary for recovery or when a board has no working
  bootloader/partition table.
