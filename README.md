# Cydra

**A small field lens for the ESP32 Cheap Yellow Display.**

Cydra turns a 2.8" or 3.5" CYD board into a pocket survey and diagnostics tool: a
clean terminal-style UI, receive-only wireless scanning, touch and display
checks, a file browser, and a few tiny games for the quiet moments.

[![PlatformIO](https://img.shields.io/badge/PlatformIO-ESP32-35E07A?style=flat-square)](https://platformio.org/)
[![Board](https://img.shields.io/badge/board-ESP32--2432S028R%20%2F%20ESP32--3248S035-F5A623?style=flat-square)](#hardware)
[![License](https://img.shields.io/badge/license-MIT-35E07A?style=flat-square)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.1.0-F5A623?style=flat-square)](https://github.com/Adam-ZS/cydra/releases)

![Cydra banner](docs/banner.png)

## What it is

Cydra is a hand-rolled firmware for the yellow ESP32 CYD boards. It is built for
**penetration testers, security researchers, network administrators, and makers**
who want a small, readable field device without a laptop. Every wireless feature is
**receive-only**: Cydra listens, lists, and reports. It does not inject frames,
capture handshakes, open captive portals, or store credentials.

The UI is a dark terminal theme drawn with TFT_eSPI primitives. No image assets,
no web dashboard, no cloud account. Flash it, tap the screen, and go.

> **For authorized penetration testing and security research.** Use Cydra only on
> networks and devices you own or have explicit, written permission to test.
> **Educational use only.** No responsibility is accepted for any misuse, damage,
> or legal consequences arising from the use of this firmware. No warranty is
> provided, express or implied.

![Cydra screens](docs/device-trio.png)

## Features at a glance

| Category | What you get |
| --- | --- |
| **Wireless survey** | Receive-only Wi-Fi scan (SSID, channel, RSSI, encryption, hidden networks) and BLE advertisement scan |
| **Touch and display** | Touch calibration, live raw/mapped touch read, colour test, smiley test, brightness control |
| **System** | Chip model, cores, flash size, free heap, MAC, deep sleep, reboot |
| **Storage** | SD card browser and one-tap field log |
| **Arcade** | Snake, Orbit, and Matrix |
| **Interface** | 2.8" and 3.5" panel support, 2×2 home grid, finger-sized rows, BOOT-to-go-back |

## Features

### Wireless survey

- **Wi-Fi scan** — SSID, channel, RSSI, encryption type, and hidden networks.
  Results are sorted by signal and can be opened for detail.
- **BLE scan** — nearby advertisements with address, name, and RSSI for five
  seconds, then the BLE stack is released.
- **Receive-only by design** — the radio is used for passive discovery; there is
  no transmit path in the survey modules.

### Touch and display

- **Touch calibration wizard** — corner targets plus a fast tap battery; the
  result is stored in NVS and survives a reflash.
- **Live touch read** — raw and mapped coordinates for finding dead zones or a
  sticky edge.
- **Color test** — full-screen bars for checking panel tint and dead pixels.
- **Smiley test** — a simple display proof-of-life with a blink animation.
- **Brightness** — dim to full from the touch UI, persisted across boots.

### System

- **System info** — chip model, core count, flash size, free heap, and MAC.
- **Deep sleep** — radios off, panel backlight off, wake by touch or BOOT.
- **Reboot** — clean restart without unplugging the board.

### Storage

- **SD card browser** — page through the card root, open folders, and write a
  short field log with one tap.

### Arcade

- **Snake** — swipe to steer, tap the header to leave.
- **Orbit** — a small wireframe solar-system toy.
- **Matrix** — falling glyph rain, because every terminal needs one.

### Interface

- 2.8" (240×320) and 3.5" (320×480) panel support.
- Finger-sized menu rows and a 2×2 home grid.
- BOOT button always means back or skip.
- All graphics are drawn in code — the Cydra lens mark, the tiles, the icons.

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

To keep PlatformIO's package cache inside the project instead of your home
directory:

```bash
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28
```

### Prebuilt firmware

Each release includes a merged image for both panels. Flash it at offset `0x0`
with esptool:

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 write_flash 0x0 cydra-cyd28-full.bin
```

Use `cydra-cyd35-full.bin` for the 3.5" board. A full image replaces the
bootloader and partition table, so back up anything you keep on the board first.

### Arduino IDE

1. Install **TFT_eSPI** and **NimBLE-Arduino** from the Library Manager.
2. Copy `firmware/cydra/User_Setup_CYD28.h` (or `User_Setup_CYD35.h`) over the
   TFT_eSPI library's `User_Setup.h`.
3. Open `firmware/cydra/cydra.ino`, select **ESP32 Dev Module**, and upload.

## Controls

| Action | Result |
| --- | --- |
| Tap a tile | Open a category |
| Tap a menu row | Open a tool |
| Tap the header X | Back one level |
| BOOT button | Back / skip / exit |
| Hold BOOT at power-on | Force touch calibration |

## Project layout

```
cydra/
├── firmware/cydra/       # sketch, UI, modules, touch driver, board setup
├── docs/                 # banner, social preview, device screens
├── tools/make_assets.py  # regenerates the README artwork
└── platformio.ini        # cyd28 and cyd35 environments
```

## Intended use

Cydra is a **passive survey and diagnostics tool for authorized penetration
testing and security research**. It is intended for penetration testers, security
researchers, network administrators, and makers who need a quick read on the
wireless environment or a way to check a CYD build.

Use it only on networks and devices you own or have explicit, written permission
to test. Wireless scanning is regulated differently in every country; you are
responsible for knowing and following the rules where you operate.

**Educational use only.** No responsibility is accepted for any misuse, damage,
or legal consequences arising from the use of this firmware. No warranty is
provided, express or implied.

## Contributing

Issues and pull requests are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md)
first, and keep the project receive-only: no frame injection, no capture, no
credential storage.

## License

MIT — see [LICENSE](LICENSE).
