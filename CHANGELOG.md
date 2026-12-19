# Changelog

## Unreleased
- GitHub Actions release workflow (`.github/workflows/release.yml`): on a `v*` tag (or manual dispatch) builds the
  ASI with the tag version from a clean state (`set -euo pipefail`), runs host unit tests, packages the zip,
  compiles the Inno Setup installer, writes `SHA256SUMS.txt` in `sha256sum`-compatible format (ASI, INI, zip,
  installer), verifies that every listed file exists and matches, fails on unmatched release assets and attaches
  everything to the GitHub Release. Actions updated (`actions/checkout@v7`, `softprops/action-gh-release@v3`).
- Inno Setup installer (`installer/setup.iss`): finds the Steam library folder containing `MG and MG2` (Steam
  registry + `libraryfolders.vdf`), validates the folder (`METAL GEAR.exe`, `mg1.dll`), warns if Ultimate ASI
  Loader (`winhttp.dll` / `wininet.dll`) is missing, copies the plugin and a default INI (an existing INI is kept
  on reinstall), registers an uninstaller; requests administrator rights (with a per-user override dialog).
- `tests/smoke_check.py`: validates `SHA256SUMS.txt` (format, listed files, hashes), the zip's ASI and INI
  hashes, and the installer; `REQUIRE_ZIP=1` / `REQUIRE_INSTALLER=1` turn missing release artifacts into
  failures; skips target-layout checks when `mg1.dll` is absent and package checks when the ASI is not built.
- Version string can be overridden at build time (`-DMOD_VERSION=...`).
- Built artifacts are no longer tracked in git: `dist/` is generated and ignored, the default INI moved to
  `config/`, `src/build.bat` copies it next to the built ASI, and the ASI, zip, installer and `SHA256SUMS.txt`
  are published by the release workflow only.

## Unreleased
- Logging is disabled by default (`Log=0`): no log file is created in the game folder unless `Log=1` is set
  in the INI (for diagnostics).
- Config diagnostics: malformed lines, unknown keys, invalid values/keys and identical
  `ToggleKey`/`ReloadKey` are reported in the log with the line number; an invalid hotkey value keeps the
  previous/default binding instead of silently disabling the hotkey.
- The hotkey thread is always started, independent of the initial key bindings.
- Log rotation: the previous run's log is kept as `metal-gear-mc-diagonal-movement.log.prev` before a new log
  is opened.
- CI workflow (`.github/workflows/ci.yml`) on push/pull request: builds the ASI (plugin source compiled with
  `-Wall -Wextra`), runs the unit tests and the smoke check (target-layout checks are skipped without
  `mg1.dll`).

## 0.5.0 — quick-wins package
- `Facing=LastAxis`: diagonal animation follows the axis of the last real movement (cardinal walk or
  wall slide); a diagonal itself keeps the previous choice. `Horizontal` / `Vertical` stay as fixed modes.
- `SlideSpeed=Full|Projected`: `Full` (default) slides at normal straight speed (4 px/tick),
  `Projected` keeps only the diagonal's projected component (2.83 px/tick). Probes use the exact step
  of the chosen mode.
- Hotkeys: `ToggleKey` (default F7) flips the mod on/off at runtime, `ReloadKey` (default F8) re-reads
  the INI and logs the effective config. Keys only react while the game window is in the foreground.
- Diagnostics: move lines are event-based (one line per mode/direction change), repeated skip reasons
  are logged once per episode, periodic `stats:` summary every 60 s and on toggle/reload, explicit
  "log limit reached" notices.
- Core decision logic extracted into `src/metal_gear_mc_diagonal_movement_core.h`; host unit tests in `tests/test_core.cpp`
  (161 checks) and static smoke test `tests/smoke_check.py` (mg1.dll layout, signatures, tables,
  labels, ASI export, zip contents/hashes).
- Packaging: `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md`; English documentation.

## 0.4.0 — review fixes
- Process gate: only `METAL GEAR.exe` initializes the mod and writes the log; `launcher.exe` and other
  processes in the folder are ignored (they used to truncate `metal-gear-mc-diagonal-movement.log` and wait 60 s for mg1.dll).
- Collision: pre-move veto now uses only the room cell map (`0x61E0`); object-list collisions (`0x3440`,
  mode 2) are processed by the game itself after the move (door/trigger side effects preserved), with a
  two-axis pushback safety net at `0x8D9B`.
- `WallSlide=0` now really stops a blocked diagonal instead of letting vanilla pick one held direction.
- Strict build validation (timestamp, image size, signature positions, label bytes, cos/sin tables);
  transactional hook installation with rollback; extra skip reasons and log-cap notices; INI `#` comments
  and case-insensitive values; fixed move/slide counters.

## 0.3.0
- Wall slide at full straight-walk speed (unit axis vector, 4 px/tick) instead of the projected
  2.83 px/tick that felt like a random slowdown.
- `dir-mask` diagnostic logging of every direction-mask change; skip log caps.

## 0.2.0 — wall collision fix
- Added room cell-map probes (`0x61E0`, mask 1) for both axes of the diagonal and of the single-axis
  slide candidates. Previously only the object-list probe (`0x3440`) was used, which is empty in normal
  rooms, so diagonal vectors passed through walls and objects.

## 0.1.0 — first working prototype
- ASI plugin hooking mg1.dll 2.0.2 (Steam Master Collection): mid-hook at `0x8B6B` overrides the 4-way walk
  decision for diagonals using the game's 16-direction cos/sin tables (normalised speed), 4-direction
  animations, wall sliding, safety net at `0x8D9B`, INI options `Enabled`, `Facing`, `WallSlide`, `Log`.
