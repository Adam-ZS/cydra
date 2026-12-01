# Contributing to Cydra

Thanks for taking a look. Cydra is a small project, so the rules are short.

## Scope

Cydra is a **receive-only survey and diagnostics** firmware. Contributions must
keep it that way:

- No frame injection, deauthentication, beacon flooding, or captive portals.
- No handshake capture, credential collection, or credential storage.
- No hidden network activity, telemetry, or remote control.
- No features that only work by attacking another device.

Display, touch, storage, system, and UI improvements are always welcome.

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
