# Cydra v0.3.16

Full-clone evil portal with working deauth, a rebuilt theme picker, a small
menu polish pass, and the independent-review fixes.

## Highlights
- **Evil Portal full clone**: `CAPTIVE CLONE` and `DEAUTH CLONE` always use
  the exact target SSID and BSSID, so the clone merges with the real AP in the
  phone's scan list. `TWIN SSID` picker and suffix fallbacks removed.
- **BSSID clone verified on hardware**: set_mac runs after `WiFi.mode(AP)` +
  stop + start + verify, and the softAP keeps the cloned MAC.
- **Deauth while portal is up**: unicast-first kicks every 160 ms while the
  clone is empty (4-frame broadcast fallback only if no client is learned),
  unicast-only every 240 ms once a guest is joined, quiet windows after join
  (3 s), auth/assoc (2.5 s) and capture (6 s).
- **Theme picker rebuilt**: swatch chips per row, active `NOW` badge, gutter
  paging, live preview with hex swatches, real `KEEP` / `CANCEL` buttons with
  pressed feedback, header X / BOOT cancel.
- **Raw 802.11 sends** use driver sequence numbers (`en_sys_seq = true`).
- **Review fixes**: learned clients expire after 15 s with oldest-entry
  eviction and round-robin kicks; fresh joins always get 3 s quiet; theme
  preview no longer overlaps buttons on the 2.8" screen.
- **Recap**: v0.3.14 beacon STA tx, portal HTTP/DNS start, PAIR CODE redraw,
  Pass Test grace, Snake steering; v0.3.13 header X exits and listener re-arm.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

