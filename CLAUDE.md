# Plume: notes for Claude Code

Plume is a Windows 10/11 x64 tray app that replaces Logitech G HUB for mice, keyboards and racing wheels. It talks
HID++ 2.0 to the devices directly. C++17, MinGW-w64, Dear ImGui 1.91.9 on DirectX 11 for the main window,
Direct2D/DirectWrite for the tray menu. One static exe plus an NSIS installer. See README.md for what users see.

## Layout

- `src/main.cpp`: entry point, single instance, config load.
- `src/app.cpp`, `src/app.h`: tray icon, tray thread, commands, self-update glue.
- `src/ui.cpp` + `src/ui_devices.inc`: the main window (ImGui). Settings is a section inside this window.
- `src/trayflyout.cpp`: the tray menu and the on-screen DPI popup (Direct2D, per-pixel-alpha layered windows). They
  do not use ImGui, so a restyle of the main window does not reach them; change them here too.
- `src/softglass.h`: the same glass on the CPU, laid over the tray menu's and popup's finished bitmap (edge light,
  bending drops). Keep it in step with the shader in `liquidglass.cpp`.
- `src/theme.cpp`, `src/theme.h`: one Palette for every window. Three separate styles (`Mode`): Dark, OLED and Clear
  (shown as "Liquid Glass"; "glass" in config.json), plus the accent. The owner wants Dark and OLED WITHOUT liquid
  glass; Background, Glass strength and Glow belong to Liquid Glass only. Light and System were removed on purpose.
- `src/backdrop.h`, `src/backdrop.cpp`: the picture behind Liquid Glass: the desktop wallpaper (or colours made from the
  accent), 640 px wide, blurred, brightness capped at `kMaxLum` so text stays readable. ui.cpp draws it as the canvas and
  under menus; trayflyout.cpp draws the part of the wallpaper the menu sits on.
- `src/liquidglass.cpp`, `src/liquidglass.h`: the DX11 Liquid Glass pass (refraction, blur, rims) used by ui.cpp, only in the
  Liquid Glass style.
- Transparency (Liquid Glass only): the real desktop shows through the main window. Only a window made with
  `WS_EX_NOREDIRECTIONBITMAP` and a DirectComposition swap chain can do that (`createComposed()` in ui.cpp), so the
  window is made again the first time the slider leaves 0; at 0 everything is the ordinary window. The glass then uses
  `psClear` (premultiplied alpha). Wine has no DirectComposition: there it falls back, and pictures are made with
  `PLUME_FAKEDESK=<desktop picture>` in the stress build (tour command `see N`).
- `src/motion.h`: springs (`Springs`: speed `f`, damping `z`) for everything that moves, plus tweens (fast 140 ms,
  standard 220 ms, emphasis 320 ms) for plain fades. Sliding drops stretch with their spring's speed.
- `src/icons.h`: the stroke icon set, baked into the ImGui fonts and drawn by Direct2D in the tray menu.
- `src/config.cpp`, `src/config.h`: `%APPDATA%\Plume\config.json` (profiles, per-mouse settings saved by "hwid",
  macros, app settings). Defaults that change get a one-time move flag (see `accentV2`).
- `src/hidpp.cpp`, `device.cpp`, `keyboards.cpp`, `lighting.cpp`, `wheels.cpp`, `devicedb.cpp`: devices.
- `src/hooks.cpp`, `actions.cpp`: low-level hooks, macro recorder and playback, game detection.
- `src/shortcuts.cpp`: after an update, moves existing shortcuts to the current icon. New icon art needs a new icon
  resource ID (`kIconId` and `res/plume.rc`), or Windows keeps showing the cached old one.
- `src/updater.cpp`: self-update from GitHub Releases (checks SHA256SUMS.txt).
- `src/stress.inc`: stress and demo driver, compiled only into the stress build.
- `res/`: icon (`plume.ico`), the feather alone (`plume_mark.png`, RCDATA 2, used by the sidebar and tray menu
  header), manifest, `.rc`, installer bitmaps. `tools/make_icon.py` regenerates icon assets.

## The look (Round 3, from the owner's Liquid Glass template)

- Floating side panel (it becomes the Settings list while Settings is open), one column of cards, window buttons in a
  glass pill at the top right. Radii: panels 24, cards 22, menus 18, controls are pills.
- One layout, motion and set of menus for all three styles. Dark and OLED: flat translucent fills with thin hairlines,
  OLED pure black. Liquid Glass: clear panes with one edge line, bright where it faces the upper left.
- In Liquid Glass the parts that move are clear drops that bend what is under them (plain pills in Dark and OLED): `glassDrop()` in ui.cpp and `drop()` in
  trayflyout.cpp. One hover lens per group of controls flows from item to item (`lensHover()`).
- Menus, dialogs and tooltips swell out of the control that opened them and drain back into it (`overlayMotion()`,
  `setOpener()`). Menu rows go through `menuItem()`, `menuNote()` and `menuLine()`.

## Build

Linux (cross-compile): `sh build.sh` → `build/Plume.exe`. It clones Dear ImGui into `third_party/imgui` on the
first build. Needs `g++-mingw-w64-x86-64-posix` (mingw-w64). Windows: `CXX=g++ WINDRES=windres sh build.sh`.
`CHANGELOG.md` is built into the app as the "What's new" text.

## Tests

- Native: `g++ -std=c++17 -Wall tests/test_theme.cpp src/theme.cpp -o build/test_theme && ./build/test_theme`,
  the same for `tests/test_backdrop.cpp` (also with `src/theme.cpp`),
  and for `tests/test_motion.cpp`, `tests/test_icons.cpp` and `tests/test_softglass.cpp` (no extra sources).
- Windows (run on Windows or under Wine): `test_logic` (config, DPI parsing, device db), `test_liquidglass`
  (HLSL compiles), `test_shortcuts` (needs `Plume.exe` beside it), `test_updater` (run it from a writable folder). Build them with:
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
  Demo mode: `PLUME_DEMO=1` (a made-up connected mouse), `PLUME_WALL=<picture>` (the wallpaper to pretend), `PLUME_PAGE=<page number>`, `PLUME_SETCAT=<settings
  page>`.
- Tour (pictures and films of the app): `PLUME_DEMO=1 PLUME_TOUR=<script>` plays a script of pointer moves, clicks and
  page changes on a fixed clock and saves chosen frames, however slow the machine is. The commands are listed in
  `src/stress.inc`; `stage on` shows the tray menu and the popup, which no tray is needed for.
- Only Wine has been used so far, never a real Windows PC. Under Wine: run as a non-root user; Wine's Direct2D
  ignores gradient transparency (the demo paints the tray menu's gradients as solid cells), and Wine's DirectWrite spaces some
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

- 2.2.3 is the released version (2.2.0 was Round 3, the redesign; 2.2.1 added Transparency; 2.2.2 fixed it; 2.2.3 the
  gauge tray icon, `src/trayicon.cpp`, design "C4" chosen by the owner).
- The owner confirmed see-through works on their PC (captionless window). The minimise animation of that window is
  not confirmed yet.
- The tray menu has only been seen under Wine; check it on a real Windows PC (Segoe UI, DPI scaling, the feather).
- README screenshots live in `docs/screenshots/`. They were rendered under Wine in demo mode with Selawik
  (Microsoft's open Segoe UI stand-in) renamed to "Segoe UI" in the Wine prefix.
