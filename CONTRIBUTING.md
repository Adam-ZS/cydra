# Contributing to Cydra

Thanks for taking a look. Cydra is a small project, so the rules are short.

## Scope

Cydra is an **authorized-testing toolkit** for the ESP32 Cheap Yellow Display.
It includes passive survey tools and active wireless assessment tools. Keep
contributions inside that documented scope:

- No hidden network activity, telemetry, or remote control.
- No personal data collection, exfiltration, or bundled credentials.
- No destructive features that brick, erase, or persistently modify a target.
- No features that only work against devices you do not own or have permission
  to test.
- Keep the `CYDRA-CONTROL` dashboard local to the board's hotspot.

Display, touch, storage, system, UI, and documentation improvements are always
welcome.

## Before you open a PR

1. Build both targets:

   ```bash
   pio run -e cyd28
   pio run -e cyd35
   ```

2. Keep the diff focused. One topic per pull request.
3. Match the existing style: two-space indent, `C_*` palette constants, no
   dynamic allocation in hot paths.
4. Test on real hardware when you can, and say which board and panel you used.
5. Update `CHANGELOG.md` for user-visible changes.

## Reporting bugs

Include:

- Board variant (2.8" or 3.5") and panel driver.
- PlatformIO or Arduino IDE version.
- What you expected, what happened, and the serial log if there is one.
- A photo of the screen when the issue is visual.

## Code of conduct

By participating you agree to follow [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).
Be decent, assume good faith, and keep criticism about the code.
