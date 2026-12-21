# Pitch Timer

<img src="res/app.png" alt="" width="72" align="right">

A free, open-source countdown timer for Windows that stays on top of **every screen at once**: the laptop, the projector, and any other monitor. It stays above a PowerPoint slideshow and its presenter view. CyberFreezeDev built it for the 8-minute member presentations at our BNI chapter, where the speaker presents from a laptop connected to a projector. It works for any talk, pitch, class or meeting with a time limit.

## Download

**[⬇ Download PitchTimer.zip (latest)](https://github.com/CyberFreezeDev-ORG/pitch-timer/releases/latest/download/PitchTimer.zip)**. Unzip it and double-click `PitchTimer.exe`. There is nothing to install. It runs on Windows 10 and 11.

All versions, checksums and the bare exe are on the [Releases page](https://github.com/CyberFreezeDev-ORG/pitch-timer/releases).

> **"Windows protected your PC"?** The exe is not code-signed yet, so SmartScreen warns on first run. Click **More info**, then **Run anyway**. You can check the download against the SHA-256 checksum on the release page, or build it yourself from this source (see [Build](#build)).

## What it does

- One 77 KB exe with no installer, no dependencies, no internet and no data collected. It uses about 2 MB of memory.
- The panel is see-through (10% by default). The digits stay solid, with a dark outline so they read on white slides as well as dark ones. The buttons sit in solid purple hexagons.
- Clicking the timer never takes focus from the slideshow, so the clicker and arrow keys keep working.
- At 00:00 it plays four beeps and flashes red. The beeps go to the default sound output, which is the projector's speakers if HDMI audio is selected.

## Use

| Action | How |
|---|---|
| Start / pause / resume | ▶ hexagon, or **Ctrl+Alt+S** from anywhere |
| Reset | ↻ hexagon. While the timer is running, click it twice: the first click turns it amber and the second resets. **Ctrl+Alt+R** resets at once. |
| Hide to tray | — hexagon, or **Ctrl+Alt+H** |
| Show again | Click the tray icon, press Ctrl+Alt+H, or run the exe again |
| Set minutes and seconds | **Double-click the digits** (or right-click → Set minutes and seconds…) and type both; Enter sets the time |
| Quick times | Right-click → Quick times (1–30 min) |
| Nudge the time | Scroll over the minutes for ±1 min, or over the seconds for ±5 s (hold Shift for ±1 s). This works when the timer is stopped or finished, not when paused. |
| See-through level | Right-click → Background: 10%, 25%, 50%, 85% or Solid. The panel firms up while the mouse is over it. |
| Move | Drag by the digits; right-click → Position picks a corner on every screen |
| Size | Ctrl+scroll on the digits, or right-click → Size |
| Start with Windows | Right-click → Start with Windows |
| Close | Right-click → Exit Pitch Timer |

The default is 8:00 in the bottom-right corner. The time, corner, size, see-through level and shown/hidden state are remembered in `HKCU\Software\CyberFreezeDev\PitchTimer`.

What the timer shows in each state:
- **Ready or running:** purple digits.
- **Paused:** dimmer digits with a blinking colon.
- **Last minute:** amber digits.
- **00:00:** red digits. The panel flashes solid red for 10 seconds, then the digits stay red until you reset or start again.
- **Hidden at 00:00:** the timer comes back by itself.

**Plugging in the projector later works:** when the screens change, it places a timer on each one.

**Screen sharing (Zoom, Meet, Teams):** viewers see the timer if you share the whole screen, but not if you share only the PowerPoint window.

Command line (optional): `PitchTimer.exe 8` or `PitchTimer.exe 0:30 /start` sets the time for that run and can start it immediately.

## Build

```sh
sh build.sh                 # MinGW gcc + windres (Git Bash); output: build/PitchTimer.exe
python tools/make_icon.py   # only to redraw res/app.ico (needs Pillow)
```

Source: `src/timer.c` (Win32 C, one file). `res/` holds the icon, manifest (per-monitor DPI, common controls v6) and version info. To package a release: `PitchTimer.exe` plus `dist/How to use.txt`, zipped as `PitchTimer.zip`.

## Licence

[MIT](LICENSE): free to use, change and share, including commercially. © 2026 CyberFreezeDev.
