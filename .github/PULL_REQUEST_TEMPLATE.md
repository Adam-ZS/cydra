## Summary

<!-- One or two sentences on what this changes and why. -->

## Type

- [ ] Bug fix
- [ ] New feature
- [ ] UI / theme
- [ ] Documentation
- [ ] Build / tooling

## Scope and public-tree checks

- [ ] This change stays inside the documented authorized-testing scope (no hidden network activity, telemetry, or personal data)
- [ ] No bundled credentials, secrets, or real captured values in code, docs, logs, or screenshots
- [ ] No private-build labels, personal marks, crude text, or local absolute paths added
- [ ] The authorized-testing disclaimer in `README.md` and docs is intact

## Tested on

- Board: <!-- 2.8" / 3.5" / both -->
- Environment: <!-- cyd28 / cyd35 -->
- PlatformIO version:
- Flash method: <!-- app upload / merged image at 0x0 / erased first -->
- Hardware verification: <!-- list what was hardware-verified, or say untested -->
- Not tested: <!-- what was not run and why -->

## Checklist

- [ ] `pio run -e cyd28` passes
- [ ] `pio run -e cyd35` passes
- [ ] Relevant checks in `docs/TESTING.md` were run and results are reported honestly (including YAML parse for `.github/` changes, dashboard JS syntax for `webui.cpp`, and relative-link / no em-or-en-dash checks for docs)
- [ ] `CHANGELOG.md` updated for user-visible changes
- [ ] `README.md` or the relevant `docs/` file updated when behavior, setup, or limits change
- [ ] Screenshots or a short clip attached for visual changes (with no captured values or personal data)
- [ ] Security issues are reported privately per `SECURITY.md`, not in this pull request

## Notes

<!-- Anything the reviewer should know, including trade-offs, untested parts, or follow-ups. -->
