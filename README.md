# Metal Gear (MSX) — Diagonal Movement

**`metal-gear-mc-diagonal-movement`** — an ASI plugin that adds diagonal (8-way) movement for Snake in the MSX
version of **Metal Gear**, as included in *Metal Gear & Metal Gear 2: Solid Snake* (Metal Gear Solid Master
Collection Vol. 1, Steam).

- Plugin / archive name: `metal-gear-mc-diagonal-movement.asi` (v0.5.0)
- Target: `mg1.dll` 2.0.2 from the Steam release of Metal Gear & Metal Gear 2: Solid Snake
- The plugin only patches the memory of `mg1.dll` at runtime; game files are not modified.

## Features

- 8-way walking in the normal walking state. Diagonal speed is normalised: the same total speed as walking
  straight (the vector components come from the game's own 16-direction cos/sin tables, 45°: 2.83 px/tick per
  axis = 4.0 px/tick total).
- Wall sliding: when one axis of the diagonal is blocked, Snake keeps moving along the free axis.
  - `SlideSpeed=Full` (default): wall slide at normal straight-walk speed (4 px/tick).
  - `SlideSpeed=Projected`: wall slide at the diagonal's projected component (2.83 px/tick).
  - `WallSlide=0`: a blocked diagonal stops the player (no sliding along the wall).
- No corner cutting: if the diagonal step would overlap an obstacle, the player does not pass through it.
- 4-direction sprites are kept (no new art). `Facing` selects which animation a diagonal uses:
  `Horizontal` (left/right), `Vertical` (up/down), or `LastAxis` (the axis of the last real movement —
  straight walk or wall slide; a diagonal keeps the previous choice).
- Hotkeys: toggle the mod on/off and reload the INI at runtime (`F7` / `F8` by default).
- In special states (scripts, aiming, etc.) the mod steps aside and the vanilla logic runs.

## Requirements

- Steam version of *Metal Gear & Metal Gear 2: Solid Snake* (app 2131680) with `mg1.dll` 2.0.2.
- Ultimate ASI Loader in the game folder (`winhttp.dll` or `wininet.dll`). The plugin is an ASI and is not
  loaded without a loader; the mod does not bundle it. MGSHDFix and translation overlays set it up, or it can be
  installed from [Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader). The installer warns if
  neither DLL is present.

## Installation

### Installer

Download `metal-gear-mc-diagonal-movement-<version>-setup.exe` from the latest GitHub Release and run it. The
installer locates the Steam library folder that contains `MG and MG2` (Steam registry and `libraryfolders.vdf`),
lets you confirm the folder (it must contain `METAL GEAR.exe` and `mg1.dll`), copies the plugin and the default
INI and registers an uninstaller. It requests administrator rights (needed for the default
`C:\Program Files (x86)\Steam` location); if an older `metal-gear-mc-diagonal-movement.ini` already exists, it is
kept on reinstall. The installer is not code-signed, so Windows SmartScreen may show a warning.

### Manual (zip)

1. Download `metal-gear-mc-diagonal-movement-<version>.zip` from the latest GitHub Release and unpack it.
2. Copy `metal-gear-mc-diagonal-movement.asi` and `metal-gear-mc-diagonal-movement.ini` (optional; defaults are
   used without it) into the game folder, next to `METAL GEAR.exe`.
3. Start the game as usual (Steam -> Metal Gear / Metal Gear 2).
4. By default no log file is written. To check that the plugin loaded, found the addresses and installed its
   hooks, set `Log=1` in `metal-gear-mc-diagonal-movement.ini`: `metal-gear-mc-diagonal-movement.log` will
   appear in the game folder next to the executable.

Compatibility: the plugin does not touch game files and is meant to run together with MGSHDFix and
`MG12RussianOverlay.asi` (tested with MGSHDFix 5.0.4 and the Russian overlay). Only the `METAL GEAR.exe`
process is handled; `launcher.exe` and other executables in the folder are ignored.

Uninstall: use Apps & Features if the installer was used (an INI that already existed before installation is left
in place), or delete `metal-gear-mc-diagonal-movement.asi`, `metal-gear-mc-diagonal-movement.ini` and
`metal-gear-mc-diagonal-movement.log` from the game folder.

## Configuration (`metal-gear-mc-diagonal-movement.ini`)

Values are case-insensitive; comments start with `;` or `#`.

```ini
Enabled=1            ; 1/0 — enable/disable the mod
Facing=Horizontal    ; Horizontal | Vertical | LastAxis — which 4-way animation diagonals use
WallSlide=1          ; 1/0 — 1: slide along the free axis when the diagonal is blocked; 0: stop
SlideSpeed=Full      ; Full | Projected — wall-slide speed (4 px/tick or 2.83 px/tick)
ToggleKey=F7         ; runtime on/off hotkey (None disables)
ReloadKey=F8         ; INI reload hotkey (None disables)
Log=0                ; 1/0 — 1: write metal-gear-mc-diagonal-movement.log next to the game executable
```

- Diagonals are triggered by combinations of the movement keys (WASD by default): W+A, W+D, S+A, S+D.
- Hotkeys are handled only while the game window is in the foreground. Supported key names: `F1`–`F24`, a
  single letter/digit, or `Space`, `Tab`, `Enter`, `Esc`, `Insert`, `Delete`, `Home`, `End`, `PageUp`,
  `PageDown`, `Left`, `Up`, `Right`, `Down`, `Pause`, `Backspace`; `None` disables a key.
  `ToggleKey` flips the mod at runtime (log: `hotkey: toggle -> enabled/disabled`); `ReloadKey` re-reads the INI
  without restarting and logs the effective settings.

## Diagnostics and logging

Logging is off by default (`Log=0`), so no log file is created in the game folder. Set `Log=1` in
`metal-gear-mc-diagonal-movement.ini` (press `ReloadKey` or restart the game) to write
`metal-gear-mc-diagonal-movement.log` next to the game executable.

The log contains:

- `metal-gear-mc-diagonal-movement.log` starts with version, PID, process name, effective config, signature
  scans, resolved globals, vector table values and hook installation. On startup the previous log is kept as
  `metal-gear-mc-diagonal-movement.log.prev` before a fresh log is opened;
- `config: warning: ...` / `config reloaded: warning: ...` — malformed lines, unknown keys, invalid values or
  keys, and identical `ToggleKey`/`ReloadKey` (line number included; the invalid entry is ignored and
  `config:` still prints the effective values);
- `dir-mask: 0x....` for every change of the direction bit mask (up to 400);
- `move: ...` — event-based movement log: one line per change of mode (`diag` / `x-only` / `y-only`), direction
  mask, animation or speed (up to 200 lines);
- `diag skipped: bits=0x.... reason=...` — why a diagonal was not applied: `d8c`, `d88`, `telescope`,
  `r12+0x3c`, `both-axes-blocked`, `blocked-wallslide-off`, `invalid-player`, `zero-walk-speed`, `invalid-box`.
  A repeated reason is logged once per episode;
- `safety-net push: ...` — a two-axis collision correction when a diagonal or slide still overlapped a room
  object;
- `stats: moves=... diag=... slide=... safety=... stuck=... guardSkips=... otherSkips=...` — every 60 seconds and
  on hotkey actions;
- `... log limit reached` — once per log category when its cap is hit.

If a diagonal "stops working", the log shows whether the direction pair reached the game at all and which filter
rejected it. Gamepad note: the game's input layer converts the analog stick into a 4-bit direction mask; if the
stick is tilted closer to one axis than to 45°, only one direction bit may arrive (same as vanilla behaviour).
In the log this looks like a single bit (`0x1000`, `0x2000`, `0x4000` or `0x8000`) instead of a pair (e.g.
`0x5000`).

## Known limitations

- Visuals: the game only has 4-direction sprites, so on a diagonal Snake faces left/right (or up/down with
  `Facing=Vertical` / `Facing=LastAxis`), not diagonally.
- Gameplay balance changes: the player gains freedom in stealth and boss fights; enemy behaviour is unchanged.
- Diagonal movement works in the normal walking state. In special states (scripted movement, aiming, etc.)
  movement stays vanilla.
- Collisions with the room's object list (doors/triggers) are processed by the game itself after the move, with
  a two-axis safety-net pushback if a diagonal or slide still overlaps an object. Solid object-list obstacles may
  therefore feel less smooth to slide along than cell-map walls.
- The plugin is tied to `mg1.dll` 2.0.2: addresses are resolved via byte signatures plus strict build validation
  (timestamp, image size, layout, table values). On any other build the plugin disables itself and says so in
  the log.

## Building from source

Requires a 64-bit GCC (MinGW-w64, e.g. w64devkit) with C++23 support:

```bat
cd src
if not exist ..\dist mkdir ..\dist
gcc -O2 -I. -c Zydis.c -o Zydis.o
g++ -O2 -std=c++23 -I. -c safetyhook.cpp -o safetyhook.o
g++ -O2 -std=c++23 -I. -c metal_gear_mc_diagonal_movement.cpp -o metal-gear-mc-diagonal-movement.o
g++ -shared -o ..\dist\metal-gear-mc-diagonal-movement.asi metal-gear-mc-diagonal-movement.o safetyhook.o Zydis.o -static -static-libgcc -static-libstdc++ -Wl,-s
copy ..\config\metal-gear-mc-diagonal-movement.ini ..\dist\metal-gear-mc-diagonal-movement.ini
```

or simply run `src\build.bat` (creates `dist\`, builds the ASI and copies the default INI from `config\` next to
it). The movement decision logic lives in `src/metal_gear_mc_diagonal_movement_core.h`. Copy the built ASI and
INI from `dist\` into the game folder as described under Manual (zip).

## Tests

- `tests/test_core.cpp` — host unit tests of the pure decision logic (diagonals, slides, `WallSlide=0`,
  corners, `SlideSpeed=Projected`, animation slots): 161 checks.
- `tests/smoke_check.py` — static smoke test of the target `mg1.dll` (timestamp/size, 8 signatures and their
  RVAs, cos/sin tables, label bytes) and of the package (ASI export `InitializeASI`, `SHA256SUMS.txt`,
  zip contents/hashes, installer). Checks whose input is missing (unbuilt `dist/`, `mg1.dll`, `SHA256SUMS.txt`,
  zip, installer) are reported as `SKIP` unless `REQUIRE_ZIP=1` / `REQUIRE_INSTALLER=1` are set (the release
  workflow sets both). Run `src\build.bat` first to let the package checks run locally.
- `tests/run_tests.bat [path-to-w64devkit-bin] [game_dir]` — compiles and runs the unit tests and the smoke
  check. Both arguments are optional; the game folder defaults to `MG_DIR` or the standard Steam location. If
  `mg1.dll` is not found (for example in CI), the target-layout checks are skipped; without a local build the
  package checks are skipped as well.
- `.github/workflows/ci.yml` runs the build (plugin source with `-Wall -Wextra`), unit tests and smoke check on
  every push and pull request (without `mg1.dll`, so target-layout checks are skipped there).

## Releases

Every `v*` tag (or a manual run of the `Release` workflow) builds the plugin on a Windows runner, runs the unit
tests, packages the zip, compiles the Inno Setup installer (`installer/setup.iss`) and attaches the ASI, INI, zip,
installer and `SHA256SUMS.txt` to the GitHub Release. The version is taken from the tag and passed to the build
as `MOD_VERSION`. To verify a download, compare the asset hash with `SHA256SUMS.txt` (`sha256sum -c
SHA256SUMS.txt` or PowerShell `Get-FileHash <file> -Algorithm SHA256`).

## How it works

In short:

- `mg1.dll` is a native x64 port of the MSX game, not a ROM emulator.
- In the player tick (`mg1.dll+0x8330`, fragments at `0x8330` and `0x850F`), after reading the held direction
  bits (`DAT_180033B14`: up `0x1000`, left `0x2000`, right `0x4000`, down `0x8000`), vanilla logic picks one of
  four directions, calls `setAnim` (`0x7660`) and `setDir` (`0x76B0`) with a vector from the 16-direction
  cos/sin tables (22.5° steps) and `speed = walkSpeed`, then jumps to the integration label `0x8D34`
  (`0x77A0`: `x += dirX*speed; y -= dirY*speed`).
- The plugin places a mid-hook at `0x8B6B` (start of the direction decision). For diagonal key pairs it calls
  `setAnim`/`setDir` itself using 45° table indices (2/6/10/14 — already normalised speed) and the step speed,
  probes walls with the game's cell-map probe `0x61E0` (8 px cells, solid mask 1) on both axes (the vanilla
  wall logic only checks the single "dominant" axis, which is why a raw diagonal vector slips through walls),
  and jumps to `0x8D34`.
- Object-list collisions (`0x3440`, mode 2) are left to the game after the move, preserving door/trigger side
  effects; a second mid-hook at `0x8D9B` is the two-axis pushback safety net (vanilla `0x7580` pushes along a
  single dominant axis, which is wrong for diagonals).
- A third mid-hook at `0x8DA8` clears the diagonal-tick flag.

## Repository layout

- `config/` — default `metal-gear-mc-diagonal-movement.ini` (copied next to the built ASI and shipped in the zip)
- `src/` — plugin source, core header, vendored SafetyHook (Boost 1.0) and amalgamated Zydis (MIT), `build.bat`
- `tests/` — host unit tests, static smoke test, runner
- `installer/` — Inno Setup script (`setup.iss`) for the Windows installer
- `.github/workflows/ci.yml` — GitHub Actions CI (push/PR → build, unit tests, smoke check)
- `.github/workflows/release.yml` — GitHub Actions release pipeline (tag → build → tests → zip + installer → release)
- `dist/` — generated build output, not tracked: `src\build.bat` writes the ASI there and copies the default
  INI; the release workflow assembles the zip, installer and `SHA256SUMS.txt` there
- `README.md`, `CHANGELOG.md`, `THIRD_PARTY_NOTICES.md`, `LICENSE`

## License

Plugin source code: MIT (see [LICENSE](LICENSE)).
Third-party libraries: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) (SafetyHook — Boost Software License
1.0; Zydis — MIT). No game files are included in this repository. Not affiliated with or endorsed by Konami.
Version history: [CHANGELOG.md](CHANGELOG.md).
