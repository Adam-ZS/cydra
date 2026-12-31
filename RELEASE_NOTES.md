# Cydra v0.4.0

Dashboard parity with the device tools, the probe/auth frame fixes, a working
failed-BSSID cache, a full-skin theme engine and UI polish across both panels.

## Highlights
- **Theme engine and 20 themes.** Themes 0 to 17 keep their saved NVS
  indices and gain explicit contrast-checked palettes, background patterns,
  panel and button shapes, border ornaments, icon glyphs, header/footer
  styles and mascots; White remains the light theme. New themes append at
  index 18 **Dolphin** (ocean palette, waves and bubbles, pill shapes, wave
  header/footer, original procedural dolphin) and index 19 **Shark**
  (deep-sea sonar palette, sonar rings, teeth and scanlines, chamfered
  corners, fin header, hazard footer, original procedural shark). The picker
  pages all 20 rows and previews each live; `uiPolishPalette()` is now an
  explicit-palette no-op override.
- **Phone dashboard redesigned.** Sticky status header (mode, frames, live
  channel), grouped cards, confirmation dialogs, toast feedback, 13-channel
  bars, dedicated Pass Test / WPS / Saved Credentials / SD cards, and honest
  `SAVE SESSION MARKER` wording (`/cyd-log.txt` stores a timestamp, firmware
  and credential count, never credential values).
- **Device Evil Portal and deauth upgrades.** A stored key for the target now
  raises a WPA2 clone with the exact SSID and target BSSID so saved profiles
  auto-join; an open target gets an exact open clone, hidden targets with a
  typed name stay hidden on their own BSSID, and other targets with no stored
  key fall back to an open `<SSID> Guest` with its own BSSID. Adds a 2 s calm
  start, 8 s quiet after join or auth/assoc, 6 s after capture, channel pin,
  100 TU beacons with extra raw beacons while open, max TX power restored on
  exit, DNS TTL 2 s, direct 200 login HTML for Android, iOS and Windows
  captive probes, form posts on every probe host, DHCP DNS option 6,
  hidden-target SSID entry, visitor IP and OS rows in the dashboard portal
  card, and a post-capture page that does not echo the submitted key.
  Deauth unicast kicks use the client's received channel with rotating reason
  codes; Target Deauth kicks observed clients with unicast frames and falls
  back to a broadcast deauth from the target BSSID while no client has been
  seen. WPS exits cleanly on back and skips hidden Pixie targets; Probe Sniff
  pages its list.
- **Web Evil Portal: known-key WPA2 clone and four open twin styles.** A
  non-open target with a stored key clones as WPA2 with the exact SSID.
  Without a key the `STYLE` picker keeps `same name (space)`, `invisible`
  (zero-width suffix), `guest suffix` (`_Guest`) and `clone BSSID` (exact
  SSID + target BSSID). Clone BSSID uses the stop/set_mac/start/verify
  sequence, forces the clone onto the target channel after `softAP()`, and
  restores the control AP's MAC when the portal stops. Adds a 2.5 s calm
  start, join pauses on STA-list changes, AP station events and auth/assoc
  frames, unicast kicks to real-AP clients with a broadcast fallback only while no guest is on a non-exact-BSSID clone, channel / 100 TU
  beacon / max TX power pinning restored on stop, DHCP DNS option 6 before
  DNS/HTTP, DNS TTL 2 s, and a deferred `/api/portal` reply.
- **Games upgraded.** Pong uses a drag-anywhere touch paddle with quick-tap
  serve and pause; Snake adds a two-turn swipe buffer, tap pause and saved
  best; Orbit adds tap-to-reverse steering with nodes and mines; Matrix adds
  tap-column surges; Reaction tracks session and all-time best; Memory is a
  4x4 tile match with saved best.
- **3.5-inch SPI fix.** `cyd35` sets `-DUSE_HSPI_PORT=1` so TFT_eSPI stays on
  HSPI and the SD slot's VSPI bus is free.
- **Dashboard hopping with a phone connected.** Deauth-all, beacon, probe load
  and recon keep the control AP parked on its home channel and take 40 ms
  peeks at each other channel; with no client they hop continuously. Web
  frames use the live channel for the DS parameter.
- **Web Pass Test rebuilt.** Open networks get a 3.5 s association wait;
  secured networks step through the 12-key list at 6.5 s per key. Hits are
  saved to Saved Creds and shown in the captured log. Visitor IPs print in
  the right octet order, and hotspot passwords are no longer cut to 8 chars
  (8-10 printable characters, no spaces, on both the device and `/api/pass`).
- **Pass Test failed-BSSID cache wired up.** Failures are written to NVS
  under `cydpasstest/fail`, skipped on later sweeps, and cleared by
  `CLEAR FAILED`.
- **Probe / Auth floods fixed.** Probe Flood sends a random MAC and a fresh
  random SSID per frame with the DS byte set to the live channel; probe and
  auth sequence fields are little-endian.
- **WPS survey pagination** via the right-gutter arrows.
- **BLE HID leak fixed**: the HID device object is freed before recreating and
  before `deinit`.
- **Splash + menu touch polish**: boot lines, READY and progress bar no longer
  overlap on 240/320 px panels; menu taps tolerate half-row jitter.

## Included tools
- 16 tools in `WI-FI / TOUCH`: 14 radio tools (scan, deauth flood/target,
  beacon, Evil Portal, Pass Test, WPS scan/capture, auth/probe floods, probe
  sniff, channel map, deauth ids, open Wi-Fi, saved creds) plus CALIBRATE and
  TOUCH READ; six arcade games (Snake, Orbit, Matrix, Pong, Reaction, Memory).

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)
