# Cydra v0.3.13

Portal listener re-arms cleanly, every header X exits, and the public tree has
parity with the personal build.

## Highlights
- **Portal restart fixed**: stopping the dashboard evil portal and starting it
  again re-binds the listener on port 80 every time; no reboot needed.
- **Header X everywhere**: WEB CTRL now exits on a header tap, plus Reaction
  idle/result screens. Memory playback exits on BOOT while idle.
- **Polish**: stray header underline removed; parity fixes landed across both
  trees (personal scan double-start guard, mode-2 rail capture, duplicate JSON
  version field).
- **v0.3.12 recap**: `EVIL PORTAL` restores `TWIN SSID` (SAME NAME / INVISIBLE /
  GUEST SUFFIX / CLONE BSSID) and `CLONE AUTH` (OPEN default, WPA2 when a key is
  stored); `/api/pass` POST-only + pairing 403/lock; WEB PASS 8-10 printable;
  scan/reaction/BLE/SD/brightness fixes.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)
