# Contributing to Cydra

Thanks for taking a look. Cydra is a small project, so the rules are short.

## Scope and authorized use

Cydra is an **authorized-testing toolkit** for the ESP32 Cheap Yellow Display.
It includes passive survey tools and active wireless assessment tools. Use it
only on networks and devices you own or have explicit, written permission to
assess. Keep contributions inside that documented scope:

- No hidden network activity, telemetry, or remote control.
- No personal data collection, exfiltration, or bundled credentials.
- No destructive features that brick, erase, or persistently modify a target.
- No features that only work against devices you do not own or have permission
  to test.
- Keep the `CYDRA-CONTROL` dashboard local to the board's hotspot.

Display, touch, storage, system, radio, UI, and documentation improvements are
welcome.

## Public repository hygiene and sanitization

Everything in this repository is public. Before you push:

- Do not include real captured credentials, real SSIDs or BSSIDs, tokens,
  personal data, or local absolute paths in code, docs, issues, or screenshots.
- Do not include private-build labels, personal marks or names, crude text, or
  development-chat exports in the public tree. Keep private notes, tooling
  blocklists, and scratch scripts outside the repository.
- Keep the authorized-testing disclaimer intact in the README and docs. Do not
  water down warnings about using the tools only on authorized systems.
- Use plain ASCII punctuation in documentation: no em dashes or en dashes.
  Markdown and YAML must remain valid; check relative links resolve.
- Do not commit build output, editor folders, or binaries; release images are
  handled separately.
- If a change touches the dashboard HTML, keep it inside `webui.cpp` as plain
  sanitized code: no external scripts, no analytics, no remote assets and no
  personal endpoints. Portal pages are local-only simulation templates.

## Build

PlatformIO is the supported build path. From the repository root:

```bash
pio run -e cyd28
pio run -e cyd35
```

If `pio` is not on your `PATH`, use your virtualenv binary (for example
`.venv/bin/pio`). To keep PlatformIO's package cache inside the project:

```bash
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd28
PLATFORMIO_CORE_DIR="$PWD/.pio-core" pio run -e cyd35
```

Both environments must build for a pull request. CI (`.github/workflows/ci.yml`)
runs the same `cyd28` and `cyd35` matrix on pushes and pull requests with
cached PlatformIO packages; it has no deploy, publish or secret steps. For
flashing, serial capture, static checks, and the manual hardware matrix, see
[docs/TESTING.md](docs/TESTING.md).

## Style

- Follow `.editorconfig`: UTF-8, LF line endings, two-space indentation, no
  trailing whitespace.
- Match the surrounding C++ style and naming. Use the `C_*` palette globals for
  colors so themes keep working; use `UI` helpers for headers, footers, buttons,
  soft surfaces, and text fitting.
- Keep module boundaries: `cydra.ino` owns menus and app-level state
  (screensaver, high scores, field app entry), `modules.cpp` owns device
  screens and games, `wifi_tests.cpp` owns device radio tools, `webui.cpp` owns
  the hotspot dashboard and its engines, `board_io.cpp` owns the 2.8-inch RGB
  LED and LDR helpers, and `fieldapps.cpp` owns the standalone field apps.
- Guard board-specific extras with `CYD_HAS_RGB_LED` and `CYD_HAS_LDR` from
  `config.h`; do not assume 2.8-inch wiring on the 3.5-inch build.
- Avoid dynamic allocation in radio and draw hot paths. Wi-Fi and NimBLE
  callbacks use fixed buffers, critical sections where needed, and no heap
  allocation. Keep large snapshots static or off the loop stack.
- Long-running screens should poll the screensaver-aware wait helpers or call
  `ui.screensaverReset()` where the existing pattern does, and must leave a
  reliable header X / BOOT exit.
- Check layout on both panel widths (320 px and 480 px landscape) when a change
  touches geometry, splash, menus, or overlays.
- Keep comments accurate. If code changes behavior, update its comment in the
  same diff.
- Keep documentation factual and consistent with the code. Public docs must not
  claim hardware verification for something that was not observed on hardware.
- Mention new NVS keys or changed API routes in `docs/ARCHITECTURE.md` and
  user-visible behavior in `CHANGELOG.md`.

## Testing and pull requests

- Keep the diff focused: one topic per pull request.
- Update `CHANGELOG.md` for user-visible changes, and update `README.md` or the
  relevant `docs/` file when behavior or setup changes.
- Run the build matrix (`pio run -e cyd28` and `pio run -e cyd35`) and the
  checks in [docs/TESTING.md](docs/TESTING.md) that apply: dashboard JS syntax
  when `webui.cpp` changes, YAML parse for `.github/` changes, relative-link
  check, no em/en dashes, and `git diff --check`.
- Test on real hardware when you can, and say which board and panel you used.
  Report results as **hardware-verified**, **untested**, or **failed** with
  steps and serial output. Use the pull request template checklist.
- Do not include screenshots that show real credentials or unrelated personal
  information.
- A pull request should state its scope, single topic, verification results and
  any untested behavior. Reviewers may ask for a split if it mixes radio,
  dashboard, UI and documentation changes.

## Reporting bugs and requesting features

Use the GitHub issue templates. For a bug report, include:

- Board variant (2.8" or 3.5") and panel driver.
- Cydra version from `SYSTEM -> ABOUT` and how you flashed it.
- PlatformIO or Arduino IDE version.
- What you expected, what happened, and the serial log if there is one.
- A photo of the screen when the issue is visual, with any captured values
  removed.

For security issues in Cydra itself, do not open a public issue. Follow
[SECURITY.md](SECURITY.md) and report privately.

## Code of conduct

By participating you agree to follow [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).
Be decent, assume good faith, and keep criticism about the code.
