<p align="center"><img src="res/plume_256.png" width="96" alt=""></p>
<h1 align="center">Plume</h1>
<p align="center">A light replacement for <b>Logitech G HUB</b>, for Logitech <b>mice, keyboards and racing wheels</b>.</p>
<p align="center">
  <a href="https://github.com/ISdook/plume/releases/latest"><b>Download for Windows</b></a> ·
  <a href="CHANGELOG.md">What's new</a> ·
  <a href="LICENSE">MIT</a>
</p>

> **Unofficial project.** Not affiliated with, endorsed by, or sponsored by Logitech. Logitech, G HUB, LIGHTSPEED and
> PRO X SUPERLIGHT are trademarks of Logitech, used here only to say which devices Plume works with.

![DPI & Speed page in the Liquid Glass style](docs/screenshots/dpi-glass.png)

| Dark | OLED |
|---|---|
| ![Buttons page in the Dark style](docs/screenshots/buttons-dark.png) | ![Appearance settings in the OLED style](docs/screenshots/set-oled.png) |

*Plume 2.2.0 with a demo mouse and a made-up wallpaper, rendered under Wine with an open font in place of Segoe UI.*

## What Plume does

- **Mice**: DPI stages, a sniper DPI, polling rate, lighting, and any button as a key, mouse button or macro
- **Keyboards**: G-keys, M-keys, lighting effects, per-key colours and report rate
- **Racing wheels**: rotation range, centering spring, force strength, rev lights and a live test
- **Game profiles** that switch by themselves when you open a game
- **Macros**: auto-clicker, repeat a key, key combo, or record your own
- **Small**: one file of about 2 MB that sits in the tray and only redraws when something changes

## New in 2.2.0

<img src="docs/screenshots/tray-glass.png" alt="Tray menu in the Liquid Glass style" width="230" align="right">

**Three styles**, picked at the bottom of the side panel or in **Settings → Appearance**:

- **Dark**: clean charcoal with thin edges
- **OLED**: pure black
- **Liquid Glass**: clear glass over your desktop wallpaper that bends what's behind it, with **Glass strength**, **Glow** and **Transparency** sliders (Transparency lets your real desktop show through the window)

Every style shares the new layout:

- A floating side panel and one column of cards
- Menus and dialogs that grow out of the button you clicked
- A new tray menu and on-screen popup that match your style

Your accent colour and **Zoom** (67% to 150%, Ctrl + plus / minus) work in all three. The full list is in [What's new](CHANGELOG.md).

<br clear="right">

## Download

**[Get the latest release →](../../releases/latest)**

| File | Use it if… |
|---|---|
| `PlumeSetup-x.y.z.exe` | You want a normal install: pick the folder, Start menu + desktop shortcuts, starts with Windows, uninstaller. **Recommended.** |
| `Plume-x.y.z.exe` | You want the portable version: one file, run it from anywhere. |

Windows 10/11, 64-bit. Already have Plume? It updates itself, or use **Settings → Updates**.

The app isn't code-signed, so SmartScreen may say *"Windows protected your PC"*: click **More info → Run anyway**. Each release has a `SHA256SUMS.txt`, so you can check your download with `Get-FileHash` in PowerShell.

## Setup

1. **Quit G HUB** from its tray icon, or uninstall it. Two apps controlling the same mouse fight over its settings.
2. **Install Plume** with `PlumeSetup-x.y.z.exe` and keep **Start with Windows** ticked.
3. **Pick a device.** Plume opens on **Your devices** with every Logitech mouse, keyboard and racing wheel it has seen. Click one, and its pages show in the side panel.
4. **Set your DPI** on **DPI & Speed**: up to 5 stages (the DPI button cycles them), a sniper DPI and the polling rate. The limits come from your mouse, so a PRO X SUPERLIGHT 2 goes to 32,000 DPI and 8000 Hz, and the first SUPERLIGHT to 25,600 DPI and 1000 Hz.
5. **Add your games**: **Game profiles → New profile → Add a running program** (start the game first) or **Browse**. Plume switches to that profile while the game is in focus, then back to **Desktop**.

**Buttons**: click a button on the mouse picture and choose a key, mouse button, macro, DPI up / down / cycle or DPI shift.

**Macros**: **New macro**, pick a kind, then set how it runs (once per press, while held, or on / off) and the key or mouse button that starts it. Each macro has its own switch.

**Tray menu**: right-click the tray icon for battery, profiles, DPI stages, updates, Settings and Exit. The keyboard works too (arrows, Enter, Esc).

### Skipping dialogue in gacha games

Plume comes with a **Skip dialogues (gacha)** macro for story quests with no Skip button. Point at the dialogue box and press **F8** to click 10 times a second; press **F8** again to stop. It also stops when you switch windows. Change the key or speed on the Macros page, or switch it off there.

**Genshin Impact, Honkai: Star Rail and Zenless Zone Zero run as administrator, so Plume must too**: use **Restart as administrator** on the macro, or turn on **Start with administrator rights** in Settings → Advanced.

## Settings

Open **Settings** from the side panel, the tray menu, or with Ctrl + comma. Ctrl + F searches them.

| Setting | What it does | Default |
|---|---|---|
| Start with Windows | Starts quietly in the tray when you sign in | on |
| Start minimized | Opening Plume yourself also goes straight to the tray | off |
| Keep running in the tray | Closing the window keeps your settings working | on |
| Battery level in the tray icon | The tray icon shows a battery gauge instead of the feather (a mouse with its cable for cable mice) | on |
| Automatic game profiles | Switches profiles when a linked game is in focus | on |
| On-screen popup | Shows the new DPI or profile for a moment (hidden in exclusive fullscreen) | on |
| Hand control back to the mouse on exit | When Plume closes, the mouse goes back to its onboard profile | on |
| Update automatically | Checks this repo's Releases every 6 hours and installs new versions while you're not in a game | on |
| Start with administrator rights | Needed for remaps and macros inside games that run as admin | off |

## Supported devices

### Mice
Any Logitech mouse that speaks HID++ 2.0 (roughly everything since 2013). Each model keeps **its own** DPI stages, polling rate and button choices, and a new mouse starts from your previous mouse's setup. Cable-only mice don't show a battery.

| Feature | How Plume does it |
|---|---|
| DPI | `0x2201` Adjustable DPI or `0x2202` Extended DPI |
| Polling rate | `0x8060` (up to 1000 Hz) or `0x8061` (up to 8000 Hz) |
| DPI button, G-keys, wheel tilt | `0x8110` Mouse Button Spy + its remap table (G-series) or `0x1B04` Reprogrammable Controls |
| Lighting | `0x8070` / `0x8071` effects |
| Software mode | `0x8100` Onboard Profiles (switched back on exit) |
| Battery | `0x1000`, `0x1001` or `0x1004` |

**G502 family** (G502, HERO, LIGHTSPEED, X, X PLUS): all buttons work: G4 / G5 (back / forward), G6 sniper, G7 / G8, G9, wheel tilt.

### Keyboards
Logitech G and MX keyboards with HID++ 2.0 (cable, LIGHTSPEED, Bolt or Unifying).

| Feature | How Plume does it |
|---|---|
| G-keys, M-keys, MR key | `0x8010`, `0x8020`, `0x8030`: any key, mouse button or macro |
| Lighting | `0x8070` / `0x8071` effects (fixed colour, breathing, colour cycle, wave...), `0x8081` per-key colours, `0x8040` brightness |
| F-keys or media keys first | `0x40A0` / `0x40A2` / `0x40A3` |
| Report rate | `0x8060` |
| Windows key off in games | Plume's own keyboard hook (works with any keyboard) |

Nothing changes on a keyboard until you pick something in Plume; its own lighting stays until you turn on *Plume controls the lighting*.

### Racing wheels
| Wheel | What Plume can set |
|---|---|
| G29, G923 (PlayStation / PC), G27, G25, Driving Force GT | rotation range, centering spring, rev lights (G27 / G29 / G923); switches a wheel stuck in "Driving Force" compatibility mode to its full mode |
| G920, G923 (Xbox / PC) | rotation range and force strength (HID++ `0x8123`), once the wheel is in PC mode |
| PRO Racing Wheel, Driving Force, MOMO | buttons, pedals and the live test |

Every wheel gets a live test (steering, pedals, buttons) and its buttons can press keys or start macros. **Force feedback in games still goes through Logitech's wheel driver** (installed with G HUB); Plume sets the wheel up, it doesn't replace that driver. A G920 / G923 for Xbox starts in Xbox mode; Logitech's driver switches it to PC mode once.

Plume draws its own pictures of each device family; they are not Logitech product photos.

Tested in an emulator so far. If something doesn't work with your device, please [open an issue](../../issues) with its name (**Settings → Devices & profiles** shows the HID++ features it found).

## FAQ

**Does it need Logitech drivers?** No, Windows' own HID driver is enough. The exception is force feedback *in games* on a racing wheel, which needs Logitech's wheel driver.

**Will anti-cheat ban me?** Plume doesn't touch games. Some anti-cheats (Valorant's, for example) don't allow macros, so don't use macros there.

**How do updates work?** Plume asks GitHub for the latest Release, downloads it, checks it against `SHA256SUMS.txt`, then replaces itself (or runs the installer silently if it lives in Program Files).

**Where are my settings?** In `%APPDATA%\Plume\config.json`. **Settings → Backup & data → Open folder** takes you there.

## Build from source

Cross-compiles from Linux with MinGW-w64 (posix threads) and NSIS:

```sh
./build.sh                 # -> build/Plume.exe (downloads Dear ImGui on the first run)
makensis installer.nsi     # -> build/PlumeSetup-x.y.z.exe
```

To publish a new version: bump the version in `installer.nsi`, `updater.nsi`, `src/app.h` and `res/plume.rc`, add it to `CHANGELOG.md`
and `.github/RELEASE_NOTES.md`, and push to `main`. GitHub Actions builds both exe files, creates the `vX.Y.Z` tag and publishes the Release.

<details>
<summary><b>What each source file does</b></summary>

| File | What it does |
|---|---|
| `src/hidpp.cpp` | Talks to devices over HID++ 2.0 (USB cable, LIGHTSPEED, Bolt or Unifying receiver). |
| `src/device.cpp` | Finds the mouse, reads what it supports (DPI ranges, polling rates, extra buttons), applies settings, battery, reconnects after sleep. |
| `src/keyboards.cpp` | Keyboards: G-keys, M-keys, MR, F-key mode, report rate, battery. |
| `src/lighting.cpp` | Lighting effects, per-key colours and brightness for keyboards and RGB mice. |
| `src/wheels.cpp` | Racing wheels: rotation range, centering spring, force strength, rev lights, buttons, live test. |
| `src/devicedb.cpp`, `src/art.cpp` | Which picture each device gets, and Plume's own drawings of mice, keyboards and wheels. |
| `src/config.cpp` | Profiles, per-mouse settings and macros, saved to `%APPDATA%\Plume\config.json`. |
| `src/theme.cpp` | The three styles (Dark, OLED, Liquid Glass) and the accent colour: one palette shared by the window, tray menu and OSD; contrast-checked accent text. |
| `src/backdrop.cpp` | The picture behind Liquid Glass: your wallpaper, softened and kept dark enough to read on. |
| `src/liquidglass.cpp` | The DirectX 11 Liquid Glass pass: refraction, blur and light on the edges. |
| `src/motion.h`, `src/icons.h` | Animation timings and the line icon set. |
| `src/hooks.cpp` | Side/middle button hook, macro recorder, and game detection (which app is in focus). |
| `src/actions.cpp` | Macro engine: plays keys and clicks with ~0.1 ms timing. |
| `src/ui.cpp`, `src/ui_devices.inc` | The window (Dear ImGui + DirectX 11): your devices, then each device's pages. Only draws when something changes. |
| `CHANGELOG.md` | Version history, built into the app's *What's new* window. |
| `src/updater.cpp` | Checks GitHub Releases, downloads and verifies the new version, installs it. |
| `src/app.cpp`, `src/trayicon.cpp` | Tray icon (can show battery %), on-screen DPI popup, start with Windows. |
| `src/trayflyout.cpp` | The tray menu (right-click the tray icon), drawn with Direct2D. |
| `installer.nsi` | The setup wizard (NSIS). |
| `.github/workflows/release.yml` | Builds Plume on GitHub and publishes a Release when the installer script, release notes or workflow change on `main`. |
| `tests/` | Theme, motion, icon, settings, shader and updater tests, plus a stress build that drives the window. |

</details>

## Thanks

Protocol details were learned from the open documentation and source of the Linux kernel's `hid-lg4ff` and
`hid-logitech-hidpp` drivers, Solaar, libratbag and OpenLogi. Plume's code is its own.

## License

MIT, see [LICENSE](LICENSE). Uses [Dear ImGui](https://github.com/ocornut/imgui) and [JSON for Modern C++](https://github.com/nlohmann/json) (both MIT), see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
