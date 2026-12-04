# Changelog

All notable changes to Cydra are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.2.3] - 2026-12-04

### Changed
- The live capture panel is now part of every portal page instead of being
  opt-in through `?panel=1`.

## [0.2.2] - 2026-12-04

### Fixed
- Clone portal no longer drops off the air after a minute or two. The
  deauthentication loop was firing up to eighty unicast bursts plus ten
  broadcast reasons every 80 ms, which starved the softAP's beacon queue.
  It now sends one broadcast burst every 130 ms, pauses for seven seconds
  after a credential is captured, and leaves promiscuous mode off while the
  portal is running.
- Client list on the portal screen printed IP octets in reverse order
  (`192.168.4.10` showed as `10.4.168.192`).
- `CLONE BSSID` twin style added so the clone and the real AP collapse into a
  single scan-list entry.
- Captured keys can be watched live on the portal page with `?panel=1`; the
  side panel polls `/api/captured`.

### Changed
- Portal visitor rows now age out after 12 seconds instead of showing
  `JOINED` for any visitor as soon as one client was associated.
- Commit authorship normalised to the repository owner.

## [0.2.1]

### Fixed
- Learn nearby client MACs from probe requests so idle stations can be deauthenticated, not just stations actively passing data.
- Retry raw 802.11 TX up to 8 times when the ESP32 driver reports `ESP_ERR_NO_MEM`, so deauth frames are not silently dropped under load.
 - 2026-12-02

### Fixed

- EvilPortal + Deauth and Deauth + Clone now send management frames through
  the active interface and keep the clone running after clients join.
- Portal capture pauses deauthentication long enough for the page to render
  and post, so captured keys are not lost to the join/retry loop.
- Pass Test now tries five common keys and shows SSID and password side by
  side, with long keys scaled to fit the panel.
- Saved Creds uses the same two-column layout.

### Changed

- Feature names now follow the familiar Bruce layout: Target Deauth, Deauth
  Flood, Beacon Spam, EvilPortal + Deauth, Deauth + Clone, Pass Test, Auth
  Flood, Probe Flood, Saved Creds.

## [0.2.0] - 2026-12-01

### Added

- Full 2.4 GHz wireless assessment suite: deauthentication test, beacon test,
  captive portal assessment, common-key validation, WPS survey, WPS capture,
  authentication load test, and probe request load test.
- Probe request survey, live channel utilization map, and deauthentication
  monitor.
- `CYDRA-CONTROL` phone dashboard with scan, active tests, portal, recon,
  credentials, brightness, password, and reboot controls.
- Captured portal credentials stored in NVS and viewable from the device.
- SD field log includes the current firmware version.

### Changed

- Wi-Fi menu expanded to 16 tools; home subtitle now reads "survey + test".
- About screen lists the full feature set and the authorized-testing notice.
- README, SECURITY, CONTRIBUTING, and issue/PR templates updated for the full
  toolkit.
- Firmware version bumped to `0.2.0`.

### Removed

- The old love-letter splash animation, the crude closing card, the AF mark, and
  all legacy branding strings.

## [0.1.0] - 2026-12-01

### Added

- Terminal-style touch UI for the 2.8" ESP32-2432S028R and 3.5" ESP32-3248S035.
- Passive 2.4 GHz Wi-Fi survey with SSID, channel, RSSI, and encryption type.
- Passive BLE scan with address, name, and RSSI.
- Touch calibration wizard stored in NVS, plus live touch read.
- Color test, smiley test, and persistent brightness control.
- System info, deep sleep, and reboot tools.
- SD card browser and one-tap field log.
- Snake, Orbit, and Matrix toys.
- Code-drawn Cydra lens mark and category icons.

### Notes

- First public release, focused on survey and diagnostics.
