# Changelog

## [0.4.0] - 2026-12-31

### Added
- Theme engine with 20 full-skin themes. Themes 0-17 keep their NVS
  indices and layouts with upgraded explicit 15-colour contrast-checked
  palettes (White remains the light theme); new theme 18 Dolphin (ocean
  palette, waves and bubbles, pill shapes, wave header/footer, original
  procedural dolphin) and 19 Shark (deep-sea sonar palette, sonar rings,
  teeth and scanlines, chamfer shapes, fin header, hazard footer, original
  procedural shark). Skin hooks cover background patterns, panel/button
  shapes, border ornaments, icon glyphs, header/footer/tile styles, brand
  tag and animated mascots. `uiPolishPalette()` is now an explicit-palette
  no-op override so saved skins are never recoloured.

### Changed
- Wi-Fi scan lists, device scan pickers and the phone dashboard now label AP channels as `2.4G chN`, with a 2.4 GHz-only note on scan screens and in the FAQ, so a shared-name 5 GHz SSID is not mistaken for 5 GHz support. Mock art examples renamed from `HomeNet-5G` to `HomeNet`.
- Phone dashboard redesigned: sticky status header (mode, frames, channel),
  grouped cards, confirm modals, toast feedback, 13-channel bars, dedicated
  Pass Test / WPS scan+capture / Saved Credentials / SD cards, and
  `SAVE SESSION MARKER` wording (`/cyd-log.txt` stores a timestamp, firmware
  and credential count, never credential values).
- Device Evil Portal: Android/iOS/Windows captive probe paths with per-probe
  form posts, DHCP DNS option 6, hidden clone SSID entry, capture
  confirmation no longer echoes the key, visitor IP and OS rows in the
  dashboard portal card.
- Device deauth: unicast kicks use client channel from RX metadata, reason
  codes rotate, Target Deauth disables probe learning; WPS back exits cleanly
  and Pixie skips hidden targets; Probe Sniff list pages.
- Web/API: `/api/save` reports the marker-only result, WPS stop/start
  validation, WPS scan parks on the control channel while a phone is
  associated, UTF-8-safe JSON escaping, `sdReleased()` remount helper,
  `saveCred()` append-then-newline trim.
- UI/BLE/System: BLE HID server callback handling fixed, brightness label
  width clamp, OPEN WIFI naming, deep sleep BOOT cancel check, SD log reads
  the newest 260 lines, `waitTap()` waits for a held finger to release,
  `CYDRA_VERSION` used in About, splash skip fixed.
- Device Evil Portal cloning and radio tuning: a stored valid key now raises
  a WPA2 clone with the exact SSID and target BSSID (saved profiles
  auto-join); open targets get an exact open clone, hidden targets with a
  typed name stay hidden on their own BSSID, and other targets without a
  stored key fall back to an open AP named `<SSID> Guest` with its own BSSID.
  Adds a 2 s calm start, 8 s quiet after a
  join or auth/assoc frame, 6 s after capture, 500 ms channel re-pin, 100 TU
  beacon interval, raw beacon supplement for open non-hidden clones, max TX
  power restored on exit, DNS TTL 2 s, and direct 200 login HTML for
  iOS/Android/Windows captive probes.
- Phone dashboard Evil Portal: stored-key WPA2 clone with exact SSID; open
  styles remain same-name, zero-width, `_Guest` and clone BSSID. Adds a
  2.5 s calm start, join pause on STA-list changes, AP station events and
  auth/assoc frames, unicast kicks to real-AP clients with a broadcast fallback only while no guest is on a non-exact-BSSID clone,
  channel / 100 TU beacon / max TX power pinning restored on stop, DHCP DNS
  option 6 set before DNS/HTTP, DNS TTL 2 s, and a deferred `/api/portal`
  reply so the clone starts after the response is sent.
- Games: Pong rewritten with a drag-anywhere touch paddle and tap
  serve/pause; Snake (two-turn input buffer, tap pause, saved best), Orbit
  (tap-to-reverse satellite, nodes and mines, saved best), Matrix (tap-column
  surges), Reaction (session and all-time best) and Memory (4x4 tile match,
  saved best) upgraded.
- Build: `cyd35` now sets `-DUSE_HSPI_PORT=1` to match `cyd28`, keeping
  TFT_eSPI on HSPI so the SD slot's VSPI bus is free.
- Touch/UI: shared tap latch (`TouchXPT::takeTap()`) and `UI::exitRequested()`
  helper for header X / BOOT checks in tool loops, on both builds.

### Fixed
- Web Evil Portal: added the `CLONE BSSID` twin (exact SSID + cloned BSSID),
  with the stop/set_mac/start/verify sequence, post-softAP channel force, and
  control-AP MAC restore on portal stop.
- Web dashboard hopping while a phone is associated: home-channel park with
  40 ms off-channel peeks for deauth-all, beacon, probe load and recon; live
  channel in DS parameters for web beacons and probe-load frames.
- Web Pass Test: open APs now wait 3.5 s for association, secured keys take
  6.5 s each across the 12-key list, hits are saved to Saved Creds and the
  captured rail.
- Web visitor IP list: octets print in the correct order.
- Hotspot password: removed the 8-character truncation from `readWebPass()`;
  short stored values are only padded to the 8-character minimum. `/api/pass`
  now matches the device rule (8-10 printable non-space characters).
- Pass Test failed-BSSID cache: failures are recorded to NVS under
  `cydpasstest/fail`, skipped on later sweeps, counted as `skipped` in the
  results, and wiped by `CLEAR FAILED`.
- Probe Flood: random MAC + fresh random SSID per frame, DS parameter set to
  the current channel, little-endian sequence fields. Auth Flood sequence
  fields fixed to little-endian as well (both firmwares).
- WPS survey: results now paginate with the right-gutter arrows.
- BLE keyboard: `NimBLEHIDDevice` is freed before recreating and before
  `NimBLEDevice::deinit`, stopping the per-session leak.
- Boot splash: boot lines, READY and progress bar stack cleanly on both
  240 px and 320 px panels. Menu taps tolerate finger jitter up to half a row
  (`MENU_ROW_H / 2` vertical, 24 px horizontal).

## [0.3.16] - 2026-12-30

### Fixed
- Learned client/AP tables: `seen` timestamp, 15 s expiry in copy functions,
  oldest-entry eviction when full, round-robin `kickLearned` cursor so stale
  MACs cannot starve fresh clients.
- Portal join always gets the full 3 s quiet window (was only applied if the
  previous window had already expired).
- Theme picker on the 2.8" screen: swatch pitch/height and button row adapt
  to height, fixing `BAD` swatch overlapping `KEEP` / `CANCEL`; list view
  reserves arrow space so paging arrows never cover the last row.
- Removed unused portal locals; updated mode intros and comments to
  `CAPTIVE CLONE` / `DEAUTH CLONE`.

## [0.3.15] - 2026-12-30

### Fixed
- Evil Portal: every twin mode is a full clone (exact SSID + exact target
  BSSID, no TWIN SSID picker, no trailing-space/`_Guest`/`_` fallbacks).
  BSSID clone uses the stop -> set_mac -> start -> verify sequence; AP keeps
  the cloned MAC.
- Deauth now actually reaches clients while the portal is up: broadcast kick
  only while the clone has zero clients, unicast-only once a guest joined,
  removed the 5 s join lockout, 3 s quiet after a join, 6 s after a capture,
  2.5 s on auth/assoc.
- `DEAUTH CLONE` replaces `TWIN BROADCAST` in the portal mode menu.
- Raw 802.11 sends use driver sequence numbers (`en_sys_seq = true`).
- Theme picker: palette chips on every row, `NOW` marker, gutter paging, live
  preview, real `KEEP` / `CANCEL` buttons with pressed feedback, header
  X / BOOT cancel, KEEP persists to NVS.
- Menu selection highlight held 55 ms so clicks are visible.

## [0.3.14] - 2026-12-30

### Fixed
- Beacon Spam transmits from the station interface again; injected beacons no
  longer vanish behind an AP-mode carrier.
- Evil portal: HTTP/DNS start right after the clone AP (3 s dead air removed),
  unicast kicks slowed to 450 ms, each kick burst re-checks the station list,
  calm start extended to 8 s.
- WEB CTRL: PAIR CODE stays visible during the live refresh.
- Pass Test: 1.2 s failure grace, 3.8 s per key, cached failed BSSIDs no
  longer skipped, tap stops the sweep.
- Snake: 14 px swipe threshold with 90 ms cooldown and touch dropout tolerance.

## [0.3.13] - 2026-12-19

### Fixed
- Dashboard evil portal: `portalBegin()` no longer wraps `portal.begin()` in
  the one-shot registration guard, so STOP then START listens again (C1).
- WEB CTRL honours the header X (`ui.backTapped()`); Reaction exits via header
  X on idle and result screens; Memory playback accepts BOOT while idle.
- Removed stray header underline artifact; public tree parity re-verified.

## [0.3.12] - 2026-12-19

### Fixed
- Evil twin portal: TWIN SSID picker restored (SAME NAME, INVISIBLE, GUEST
  SUFFIX, CLONE BSSID) and CLONE AUTH open-first prompt; removed forced
  same-BSSID and forced WPA2 clone regressions.
- `/api/pass` requires pairing and is POST-only; gated API routes return
  403 JSON; pairing throttles after 8 wrong codes.
- Device WEB PASS validates 8-10 printable chars, no padding, masked output.
- Snake growth keeps the old tail cell; Reaction times out after 5 s; Memory
  accepts BOOT during input; BLE TEST redraws with status and link refresh;
  SD viewer trims lines from the correct offset; credential clear wipes rail.
- Portal handler set registered once per boot; WPS SSID bounds in public;
  UTF-8-safe SSID trimming; single-quote HTML escape; failed scan resets
  pending flag; dedicated SD SPI; brightness clamped on save/runtime; chevron
  erase width covers full chevron travel; Pong score labels; scan intro text.
- Removed dead homart files; README/RELEASE_NOTES corrected (20 px snake
  swipe, boot splash calibration hold, no Home Art claim, pairing 403).

## [0.3.11] - 2026-12-19

### Security
- Dashboard requires the 4-digit pair code shown on the WEB CTRL screen;
  all `/api/*` routes except `/api/pair` return 403 without it.
- Hotspot password endpoint validates 8-10 printable characters on GET and POST.

### Data
- Credential clear resets visitors/hits and removes `/cyd-log.txt`.
- SD save appends a session header and reports only credential counts.
- SD free/total reported with 64-bit sizes; >100 files flagged as truncated.

### UI
- Menu chevron trail erase fixed; brightness restored with a 24 floor.
- Pink and Dark Gray themes re-tuned for contrast; dashboard narrow-screen wrap.

## [0.3.10] - 2026-12-18

### Fixed
- Clone MAC is now written while the radio is OFF, before the AP starts.
  Previously the write landed on a half-started interface, silently failed,
  and every twin fell back to the `_` suffix with no deauth.
- 32-byte SSIDs are kept intact; trimming to 31 happens only in the suffix
  fallback.
- Personal auth flood now uses rawTx (was transmitting on a non-existent STA
  interface and silently counting frames).
- Association pending flag gates the TX path directly, so a join cannot be
  broadcast-kicked before the next station-list poll.
- Quiet window after an association flag shortened to 1.8 s; pending is only
  consumed after the live poll.
- Duplicate station-list poll removed.
- Unicast per-pass budget 12 -> 8.
- One three-frame broadcast burst per 150 ms in mode 1.
- Beacon spam: 120 ms dwell per channel, delay(1) per loop so handsets
  actually see the beacons; channel-set failures fall back to channel 1.
- Mode-2 SSID trimmed to 32 bytes in public build, dead `lastDisassoc` removed,
  status word parity (`KICK`), mode label field 156 px.
- Docs: mode names, burst wording, bootstrap wording, parity claim.

## [0.3.9] - 2026-12-14

### Changed
- Both twin modes now clone the target BSSID; the `_` suffix is only the
  fallback when the radio refuses the MAC write, and the panel says
  `CLONE FAILED - SUFFIXED`.
- Portal modes renamed: `CAPTIVE CLONE`, `TWIN BROADCAST`, `NEW SSID + PAGE`.
  Mode 1 has its own 150 ms broadcast cadence instead of duplicating mode 0.
- The sniffer no longer early-returns on association frames addressed to the
  clone, so unicast kick learning works while the clone wears the target MAC.
- The association flag is consumed after the live station-list poll, and a
  broadcast bootstrap needs three empty polls 400 ms apart.
- Public build aligned: header back tap, rawTx for auth frames, open-network
  beacon capability bits, matching SYSTEM intros.
- Serial credential prints wrapped in `CYD_DEBUG` (personal).

### Removed
- Dead `artPick()` and the `HOME ART` menu entry.
- Mode-2 SSIDs are UTF-8 trimmed to 32 bytes before `softAP()`.

## [0.3.8] - 2026-12-13

### Fixed
- Portal: probe learning disabled during the portal (kicker had been chasing
  phones that were only probing), Deauth + Clone kicks, visible `_` suffix
  applied before `softAP()` and mirrored in `shownSsid`.
- Portal status screen stops on any tap again.
- Snake continuous steering with dominant-axis gating and turn cooldown.
- SD viewer counter/page-flip edge cases, pong HUD overlap.
- WebUI beacon parser bounds clamp.

## [0.3.7] - 2026-12-13

### Fixed
- Evil portal mode 0 uses a distinct BSSID plus a visible `_` suffix instead
  of a MAC clone, restoring reliable joins on Android and iOS.
- Kicker filters learned clients by target BSSID, polls every 120 ms and keeps
  a 5 s quiet window after a join.
- iOS captive sheet redirects and post-capture probe replies.
- SD save appends instead of truncating, mount retries at 10/4/1 MHz.
- Text-input counter overlap, hidden-SSID badge, BLE double-init.

## [0.3.6] - 2026-12-12

### Fixed
- iOS "failed to join" on the evil twin: the open clone no longer relies on a
  `_` suffix (iOS normalises a trailing space away and matches the saved
  profile).
  A `_` suffix is used instead, and the clone is raised as WPA2 with the stored
  key automatically when one exists.
- Portal kicks no longer hit clients associated to the clone, and a join grace
  window is armed from sniffed association/auth frames.
- Mode `DEAUTH + CLONE` no longer broadcasts deauth (it shares the BSSID and
  was evicting its own guest).
- Join flapping triggers a 30 s radio back-off instead of an infinite retry
  race.

### Changed
- Captive password and success pages redesigned (glass card, mesh background,
  password reveal, submit spinner, error shake, success progress bar).
- Menus draw a press frame on touch-down and hold the touch until release.
- Snake reads swipe direction continuously instead of on release.

## [0.3.5] - 2026-12-12

### Removed
- Dead `homeArt()` / `homeArtPack()` leftovers; the home backdrop lives in
  `UI::home()` now.

## [0.3.4] - 2026-12-12

### Fixed
- Sniffer helpers `learnAp` and `pixieTake` are IRAM-resident, so a flash
  write or SD flush during sniffing cannot vector into unmapped flash.

## [0.3.3] - 2026-12-12

### Fixed
- Deauth flood now raises a carrier AP and uses the learned-AP sweep, so
  frames leave the radio instead of being dropped by an idle station.
- Portal: distinct MAC in mode 0, unicast kicks filtered to the real AP,
  120 ms association polling.
- Three unbounded touch waits replaced with `waitRelease(200)`.
- Negative scan results reported as a busy scan, not as zero networks.
- SYSTEM intros realigned; THEME says eighteen palettes.
- Deep sleep wakes on BOOT too.

### Changed
- Home art is a static backdrop; the pack list only shows files on the card.

## [0.3.2] - 2026-12-12

### Fixed
- Portal joins no longer fail intermittently: mode 0 keeps a distinct BSSID
  and appends a trailing space to the SSID, unicast deauth is filtered to the
  real AP's clients, and associated stations are polled every 120 ms.
- Deauth flood re-learns APs from beacons and probe responses and sweeps all
  channels with a per-channel settle delay instead of relying on unicast to a
  mostly empty client table.
- Menu rows and home tiles repaint correctly when the palette changes
  mid-session.

### Added
- `HOME ART` (HUI1 packs from SD), BLE HID keyboard, Pong, Reaction, Memory.
- Glass panel helper with rim, shadow and specular highlight.

## [0.3.1] - 2026-12-10

### Added
- Three new palettes and the Flipper-style list layout.

### Changed
- Deauth flood rewritten around a learned AP registry.

## [0.3.0] - 2026-12-09

### Added
- Theme picker now marks the active palette and previews real swatches
  (background, panel, text, accent, amber, bad) with hex values.
- Scroll position bar in the right gutter and `first-last/total` in the menu
  footer.
- Hold-and-drag scrolling: one row of list travel per row-height of finger
  movement.
- Boot splash progress bar and running version.
- System info: sketch size, low-water heap, uptime, reset reason, SDK version.

### Changed
- Touch driver bridges dropped conversions through the panel IRQ for 80 ms and
  exposes an EMA-filtered read for drags.
- `waitTap` accepts one clean sample in a 70 ms window; pre-tap release timeout
  cut to 500 ms.
- The full header strip is a back button on every screen, including long-running
  floods, sniffers, the portal, the dashboard and games.
- Menu footer uses `X = BACK` wording.

### Fixed
- Theme and brightness menu slots were swapped.
- Header X was drawn but never handled on most screens.
- BLE keyboard hit-tests used coordinates from a failed release read.

## [0.2.9] - 2026-12-08

### Added
- Runtime theme engine: 16 palettes (Field Lens plus the classic UI colour
  table), selectable on device under `SYSTEM > THEME`. Choosing one applies it
  live, paints a preview built from the same rows, buttons and status colours
  the rest of the firmware uses, and stores the pick in NVS under `cydlook`.
- Panels, button fills, borders and body text are derived from three colours
  (primary, secondary, background), so every screen follows the pick without
  any per-screen work.
## [0.2.8] - 2026-12-08

### Changed
- Both deauth modes (`EVIL.PORTAL + DEAUTH` and `DEAUTH + CLONE`) now raise the
  portal as a BSSID clone automatically: same SSID, same MAC address as the
  target, so the clone and the real AP collapse into a single entry in a
  phone's scan list instead of sitting there as two rows. The separate
  `TWIN SSID` prompt is gone from these modes.
- MAC adoption retries on a stopped interface when the live attempt is refused,
  and verifies the result with `esp_wifi_get_mac()`. If the address cannot be
  taken the SSID gets the one-space suffix so the clone stays a separate
  profile instead of colliding with a saved key, and the screen says
  `BSSID CLONE FAILED`.

# Changelog

All notable changes to Cydra are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.2.7] - 2026-12-07

### Fixed

- `INVISIBLE` twin style now actually hides the clone: the softAP is raised with
  `ssid_hidden = 1` and the SSID is kept byte-exact, so a phone that already has
  the profile still joins it while the network never appears in a scan list. It
  previously appended a trailing space and broadcast normally, which produced a
  second visible row instead of an invisible one.
- A failed `esp_wifi_set_mac()` during `CLONE BSSID` was only printed to serial,
  leaving the clone beaconing under its own address with no visible cause. The
  portal screen now shows `BSSID CLONE FAILED` in red when the interface refused
  the address.
- SD card access now creates its own `SPIClass` on VSPI and releases only that
  bus on exit (`SD.end()`, then `sdSPI.end()`, then CS high). It used the global
  `SPI` object before, so leaving the file browser deinitialised the same
  peripheral object the card shared with everything else.

## [0.2.6] - 2026-12-07

### Fixed
- Dashboard portal answered every successful submission with a "wrong password"
  page, which read like a failed login and hid the fact that the entry had been
  stored. It now returns a plain "connected" confirmation.
- Recorded entries never reached the device-screen rail: the dashboard portal
  kept its own log, so nothing appeared on the screen. Both paths now feed one
  shared four-row rail, and the panel shows the most recent pair directly.
- After a recording, dashboard captive probes still returned the login page, so
  phones kept treating the network as unauthenticated. They now return the
  connected answers (`204`, `Success`, `Microsoft NCSI`).
## [0.2.5] - 2026-12-06

### Fixed
- Deauth burst had no idea whether the clone already had clients. It kept
  firing every 130 ms, so a phone that joined the clone was pushed off again
  roughly a tenth of a second later; Android reports that join-evict-retry
  loop as a wrong password and the captive form never reached the server. The
  burst now stops the moment a station appears on the softAP and stays quiet
  for a couple of seconds after it drops.
- The dashboard portal mode applies the same station check before it sweeps
  clients of the target AP.

## [0.2.4] - 2026-12-04

### Added
- `CLONE AUTH` prompt: when the target SSID already has a key in the local
  credential log, the clone can be raised as WPA2 with that key instead of an
  open AP. Phones holding a saved profile for the SSID then associate instead
  of failing the join with a password error.

### Changed
- Captured keys are no longer rendered on victim-facing portal pages. The
  panel was reachable by anyone using the clone, so it now lives only on the
  device screen (live session rail, four newest entries) and in the phone
  dashboard's Saved Credentials section.
- The device capture rail shows the current session only; keys from earlier
  runs are no longer replayed from NVS at portal start.

### Fixed
- Portal form posts to an absolute `http://192.168.4.1/login` address, and
  every captive probe path accepts the submission. A relative action resolved
  against the probe host, so the page just re-rendered and nothing was saved.
- After a key is recorded the captive probes answer as a connected network
  (`204` for `generate_204`, `Success` for Apple, `Microsoft NCSI` for
  Windows) instead of repeating the login page, which left Android looping on
  the sign-in sheet.
- WPS registrar-key TLV was read with an 8-bit tag, so `0x103C` never matched
  and the public key and nonces stayed empty.
- WPS TLV parsing allocated `String` objects inside the promiscuous-mode
  callback; it now writes into fixed buffers.
- Probe flood frame could write past the SSID field for 32-byte names.
- Network scan and WPS scan now run asynchronously instead of blocking the
  web server for the whole sweep.
- Network list and BLE list gained paging, so entries past the first screen
  are reachable.
- Calibration no longer hangs when the centre tap is missed; it times out and
  returns to the previous calibration.
- Channel hopping is suppressed while a client is associated to the clone,
  which was dropping the phone mid-session.
- Portal visitor rows expire after two minutes; the SSID in the page title is
  HTML-escaped; twin SSIDs are trimmed before the zero-width and suffix
  markers so the 32-byte limit cannot cut them off.
- Brightness changes from the dashboard apply immediately.
- Portal broadcasts now carry an incrementing sequence number, so drivers do
  not drop them as replays.
- Credential log uses one `ssid | key` format everywhere and rolls over at
  roughly 3.5 KB.
- SD browser paging no longer overlaps the save button, and the SPI bus is
  released on exit.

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

- The legacy personal splash animation, closing card, and old branding
  strings.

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
