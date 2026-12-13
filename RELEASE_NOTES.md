# Cydra v0.3.9

Clone-first twin, cleaner kicking, personal/public parity.

## Highlights
- Both portal twin modes adopt the target BSSID; the clone and the real AP
  collapse into one scan row. `_` suffix only if the MAC write fails.
- `CAPTIVE CLONE` kicks by unicast with a short broadcast bootstrap.
  `TWIN BROADCAST` is the blunt 150 ms broadcast option.
- Join race closed: assoc flag consumed after the live poll, three empty
  polls required before a broadcast.
- Kicker now learns clients while the clone wears the target MAC.
- Public build matches the personal one: sweep cadence, back tap, rawTx auth
  frames, open-network capability bits, menu intros.
- Dead `HOME ART` / `artPick()` removed.

## Flashing
- `dist/cydra-cyd28-full.bin` -> 0x0 (2.8" CYD)
- `dist/cydra-cyd35-full.bin` -> 0x0 (3.5" CYD)

Authorized testing only.
