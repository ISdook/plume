# Plume: notes for Claude Code

Plume is a Windows 10/11 x64 tray app that replaces Logitech G HUB for mice, keyboards and racing wheels. It talks
HID++ 2.0 to the devices directly. C++17, MinGW-w64, Dear ImGui 1.91.9 on DirectX 11 for the main window,
Direct2D/DirectWrite for the tray menu. One static exe plus an NSIS installer. See README.md for what users see.

## Layout

- `src/main.cpp`: entry point, single instance, config load.
- `src/app.cpp`, `src/app.h`: tray icon, tray thread, commands, on-screen DPI popup (OSD, GDI), self-update glue.
- `src/ui.cpp` + `src/ui_devices.inc`: the main window (ImGui). Settings is a section inside this window.
- `src/trayflyout.cpp`: the tray menu (Direct2D, per-pixel-alpha layered window). It does not use ImGui, so a
  restyle of the main window does not reach it; change it here too.
- `src/theme.cpp`, `src/theme.h`: one Palette for every window (Dark and OLED, accent, Glass style
  Liquid/Frosted/Solid, Glow and Glass strength sliders). Light and System themes were removed on purpose.
- `src/liquidglass.cpp`, `src/liquidglass.h`: the DX11 Liquid Glass pass (refraction, blur, rims) used by ui.cpp.
- `src/motion.h`: animation timings (fast 140 ms, standard 220 ms, emphasis 320 ms) and tweens.
- `src/icons.h`: the stroke icon set, baked into the ImGui fonts and drawn by Direct2D in the tray menu.
- `src/config.cpp`, `src/config.h`: `%APPDATA%\Plume\config.json` (profiles, per-mouse settings saved by "hwid",
  macros, app settings). Defaults that change get a one-time move flag (see `accentV2`, `glowV2`).
- `src/hidpp.cpp`, `device.cpp`, `keyboards.cpp`, `lighting.cpp`, `wheels.cpp`, `devicedb.cpp`: devices.
- `src/hooks.cpp`, `actions.cpp`: low-level hooks, macro recorder and playback, game detection.
- `src/updater.cpp`: self-update from GitHub Releases (checks SHA256SUMS.txt).
- `src/stress.inc`: stress and demo driver, compiled only into the stress build.
- `res/`: icon (`plume.ico`), the feather alone (`plume_mark.png`, RCDATA 2, used by the sidebar and tray menu
  header), manifest, `.rc`, installer bitmaps. `tools/make_icon.py` regenerates icon assets.

## Build

Linux (cross-compile): `sh build.sh` → `build/Plume.exe`. It clones Dear ImGui into `third_party/imgui` on the
first build. Needs `g++-mingw-w64-x86-64-posix` (mingw-w64). Windows: `CXX=g++ WINDRES=windres sh build.sh`.
`CHANGELOG.md` is built into the app as the "What's new" text.

## Tests

- Native: `g++ -std=c++17 -Wall tests/test_theme.cpp src/theme.cpp -o build/test_theme && ./build/test_theme`,
  and the same for `tests/test_motion.cpp` and `tests/test_icons.cpp` (no extra sources).
- Windows (run on Windows or under Wine): `test_logic` (config, DPI parsing, device db), `test_liquidglass`
  (HLSL compiles), `test_updater` (run it from a writable folder). Build them with:
  ```sh
  W="x86_64-w64-mingw32-g++-posix -std=c++17 -O1 -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00"
  $W tests/test_logic.cpp src/config.cpp src/devicedb.cpp src/lighting.cpp src/hidpp.cpp src/theme.cpp \
     -o build/test_logic.exe -static -lole32 -lshell32 -luuid -lhid -lsetupapi
  $W -Ithird_party/imgui tests/test_liquidglass.cpp src/liquidglass.cpp -o build/test_liquidglass.exe -static -ld3dcompiler_47
  $W tests/test_updater.cpp tests/updater_stubs.cpp src/updater.cpp -o build/test_updater.exe \
     -static -lwinhttp -lbcrypt -lole32 -lshell32 -luuid
  ```
- Stress build: `sh tests/build_stress.sh` → `build/stress/Plume-stress.exe`. Run it and it drives the window for
  ~4000 frames, idles 20 s and writes `stress.log` next to config.json (ImGui check failures, idle frames, CPU).
  Demo mode: `PLUME_DEMO=1` (a made-up connected mouse), `PLUME_PAGE=<page number>`, `PLUME_SETCAT=<settings
  page>`, `PLUME_FLYOUT=<file.bmp>` paints the tray menu to a BMP (for checking it where there is no tray).
- Only Wine has been used so far, never a real Windows PC. Under Wine: run as a non-root user; Wine's Direct2D
  ignores gradient transparency (the demo BMP paints gradients as solid cells), and Wine's DirectWrite spaces some
  semibold text oddly ("Open Plum e"); neither happens on Windows.

## Version and releases

- The version is set by hand in four places that must agree: `installer.nsi` (`!define VERSION`), `updater.nsi`,
  `src/app.h` (`PLUME_VERSION` and `PLUME_VERSION_W`), `res/plume.rc` (FILEVERSION/PRODUCTVERSION).
- `.github/workflows/release.yml` runs on every push to `main` that changes `installer.nsi`,
  `.github/workflows/release.yml` or `.github/RELEASE_NOTES.md`. It builds, deletes any existing release with the
  same version and publishes `vX.Y.Z` as latest. So editing any of those three files on `main` publishes a release,
  even without a version change. Only do that when the owner has said to release.
- For a release: bump the version in all four places, add a `CHANGELOG.md` section and update
  `.github/RELEASE_NOTES.md`, then push to `main`. Installs already on the same version don't auto-update to a
  replaced release.

## How the owner works

- Changes come in numbered rounds. Collect the round's list first; start only when the owner says go.
- When a round's work is done, send screenshots of the app (before/after) so the owner can spot fixes. A round is
  finished only when the owner says so; more can be added to the same round.
- Never bump the version, tag, release or touch the release trigger files without the owner's go-ahead.
- Test builds go to the owner as a ready-to-run exe inside a .zip (a bare .exe can arrive as .bin). The owner does not
  build anything themselves.
- App-wide rules: Settings is a section inside the main window (no pop-up or separate settings windows); the title
  bar follows the theme and glass style and stays OLED-friendly (pure black in OLED).

## Still open

- Round 1 (Liquid Glass, in-window Settings, theme title bar, zoom 67–150%, new feather icon, number centring, bug
  fixes) and Round 2 (centred zoom buttons, Glow starts at 0%, tray menu in the new look, pure black OSD in OLED) are
  merged here but not released. The version is still 2.0.0; 2.1.0 was the suggested next version. `CHANGELOG.md` and
  `.github/RELEASE_NOTES.md` have no entry for them yet.
- Round 1 also added a CI step that compiles `tests/test_liquidglass.cpp`. It was left out of `main`'s
  `release.yml` because editing that file publishes a release; add it back together with the next release. The
  step is on the `round-2` branch.
- The tray menu has only been seen under Wine; check it on a real Windows PC (Segoe UI, DPI scaling, the feather).
