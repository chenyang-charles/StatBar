<p align="center">
  <img src="docs/images/icon.png" width="76" alt="">
</p>
<h1 align="center">StatBar</h1>
<p align="center">
  Network speed, CPU, GPU, optional temperatures and disk I/O on your Windows 11 taskbar.
</p>
<p align="center">
  <a href="https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar.exe"><strong>Download StatBar.exe</strong></a> ·
  <a href="https://github.com/chenyang-charles/StatBar/releases/latest">Releases & checksums</a> ·
  <a href="README.zh-CN.md">简体中文</a>
</p>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/bar-dark.png">
    <img src="docs/images/bar-light.png" width="476" alt="Download and upload speeds, CPU and GPU pies, and disk read and write rates">
  </picture>
</p>
<p align="center"><sub>Windows 11 x64 · Portable · No admin rights required · MIT</sub></p>

## Is the download still moving?

A game update can stop downloading while it unpacks files. Watch **↓** and **W** together to see whether the network has gone quiet while the disk is still writing. Click the strip for the last 60 samples. Keep the readings visible during a full-screen video or turn on automatic hiding in Settings.

<p align="center">
  <img src="docs/images/overview-en.png" width="43%" alt="Light theme with four charts and the current readings">
  &nbsp;&nbsp;
  <img src="docs/images/settings-en.png" width="43%" alt="Dark settings panel with adapter, interval and placement controls">
</p>
<p align="center"><sub>Light overview and dark settings. The app renders these screenshots with sample data.</sub></p>

## Get started

1. Download [StatBar.exe](https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar.exe) or the [portable ZIP](https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar-win-x64.zip). The ZIP includes the executable, both guides and the license. Extract it first.
2. Run **StatBar.exe**. The first reading takes about a second. Look between Widgets and Start on the primary display, then near the system tray. If neither gap fits, the strip floats above the bottom-right corner.
3. Click the strip for exact values and charts. Right-click it or the pulse icon in the tray for **Settings**. Click **中文** or **English** at the top of Settings to switch languages.

The release is unsigned. Compare the output of `Get-FileHash .\StatBar.exe -Algorithm SHA256` with [SHA256SUMS.txt](https://github.com/chenyang-charles/StatBar/releases/latest/download/SHA256SUMS.txt) for the same release. You can also build from source below.

## Read the strip

| Indicator | What it measures |
| --- | --- |
| ↓ / ↑ | Download and upload rates. Automatic mode prefers active physical adapters to avoid counting VPN traffic twice. Pick an adapter for a specific interface. |
| CPU · blue | Busy time across logical processors during the sample interval. This can differ from frequency-adjusted Task Manager readings. |
| GPU · teal | Utilization of the busiest GPU engine, summed across processes using that engine. Requires Windows GPU Engine counters. |
| R / W | Combined read and write rates of accessible physical drives. |

The pies fill clockwise from the top. A dash means the counter is warming up or unavailable. Speeds use decimal prefixes. **B/s** means bytes per second and **b/s** means bits per second. Disk rates always use bytes. Hover over a condensed strip for full units. In very tight spaces the pies stack, and purple and orange dots show disk activity.

## Show CPU and GPU temperatures

In **Settings → Temperature (°C)**, select **CPU**, **GPU** or both. Each option adds a number beside the utilization pie and in the overview. The charts still show utilization. In a narrow gap, hover over the strip to see the full readings.

<p align="center">
  <img src="docs/images/bar-temperature.png" width="524" alt="Example strip with a 57°C CPU and a 43°C GPU">
</p>

- **GPU** uses the [Windows graphics driver reading](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_adapter_perfdata). StatBar prefers a discrete GPU when available. On multi-GPU PCs the busiest engine can be on a different adapter.
- **CPU zone** works without extra software if the firmware exposes a [Windows thermal zone](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/acpi-defined-devices) with an explicit CPU name. This is a regional temperature. StatBar labels it **CPU zone** and ignores generic zones such as `TZ00`, which can report a fixed value.
- **CPU core or package** readings take precedence when available. StatBar reads the hottest core from [Core Temp](https://www.alcpu.com/CoreTemp/) or a package or die sensor from [HWiNFO](https://www.hwinfo.com/) with **Shared Memory Support** enabled. [HWiNFO's free 64-bit edition](https://www.hwinfo.com/licenses/) turns sharing off after 12 hours. StatBar does not install or start either app.

Both options default to off. Selecting one also shows the matching pie. Hiding the pie turns off its temperature. A dash means the sensor has no usable reading. StatBar checks enabled sensors at the normal refresh interval and stops checking them when paused. External sensor apps control their own sampling.

On a PC without a CPU-labelled zone or a running sensor app, the CPU temperature stays blank (—). For example, on [13th Gen Intel Core processors](https://cdrdv2-public.intel.com/743844/743844-015.pdf#page=83), direct access to the on-chip sensors via processor registers requires [kernel mode](https://learn.microsoft.com/en-us/cpp/intrinsics/readmsr?view=msvc-170). StatBar runs in user mode. It checks for missing sensor apps every 30 seconds while CPU temperature is on. Toggle the option off and on to check immediately.

## Make it yours

- **Pick the metrics.** Turn off any group to stop collecting it. Choose a 1, 2, 5 or 10 second interval. At the default interval you get roughly two minutes of history.
- **Choose a position.** Weather and Tray use free space on the primary bottom taskbar. Drag the strip to float it elsewhere on that display. Right-click and select **Move to bottom right** to bring it back.
- **Match your desktop.** Select System, Light or Dark and one of three sizes. Available taskbar space can limit the final size.
- **Keep the mouse free.** Enable click-through to interact with the window underneath. Open the tray menu or run StatBar again to reach Settings. Start with Windows is opt-in.

StatBar paints a transparent window over a free taskbar area. When Start raises the taskbar, a click-through copy shows the same readings. A second click on Start can leave the taskbar in front even after the menu closes. The copy keeps updating from the same image until the main strip is back in front. StatBar does not inject code into Explorer or reserve space.

StatBar shrinks to avoid new buttons and waits for a larger gap to settle before expanding. It can keep a previously confirmed position for up to 900 ms while Explorer is unavailable. If no usable gap remains, the strip floats above the taskbar. Use **Float** to keep it there.

## What runs in the background?

StatBar is a native C++17 application using Win32 and GDI+. It reads system counters locally, keeps at most 60 samples in RAM and draws charts only while the overview is open. There is no account, telemetry or background service.

The sampling thread uses below-normal priority and requests EcoQoS. The transparent taskbar strip reuses unchanged columns. At full width, changes to the speed numbers alone leave the arrows, R/W labels and units in place. GPU sampling skips sorting when Windows returns counters in order. After 16 consecutive small snapshots, StatBar releases excess buffer space left over from peak GPU activity.

**Full-screen readings are on by default** for new installations and after a reset. If the taskbar moves off screen during full screen, a docked strip can float in the bottom-right corner until it returns. Enable **Settings → Hide and pause in full screen** to hide the strip and stop sampling when the primary display goes full screen. Upgrades keep your saved choice.

Exclusive full-screen games and windows above StatBar can still obscure it. StatBar pauses when fully covered, when the taskbar auto-hides outside full screen while docked, when the session locks or disconnects, during sleep and when the display turns off.

While paused, the worker sleeps and releases counter and drawing resources. Window notifications trigger a refresh. A 30-second visibility check backs up missed notifications during full screen or occlusion. Locking the session or turning off the display stops periodic checks. After a brief interruption the strip can show the last reading for about a second while counters warm up. Charts start a new history on resume.

## Configuration and shortcuts

Settings are saved immediately in `%LOCALAPPDATA%\StatBar\settings.ini`. Quit first if editing it by hand. The optional startup entry lives in the current user's Windows Run key. Reset keeps the language and startup choice.

| INI field | Values |
| --- | --- |
| `Metrics` | Add Network 1, CPU 2, GPU 4 and Disk 8. Use 15 for all four. |
| `CpuTemperature`, `GpuTemperature` | 0 off (default), 1 on. Include the corresponding CPU or GPU in `Metrics`. |
| `Interval` / `Scale` | Seconds 1, 2, 5, 10 / size 90, 100, 120 |
| `Theme` | 0 system, 1 light, 2 dark |
| `Position` | 0 floating corner, 1 tray, 2 custom, 3 weather |
| `X`, `Y` | Logical pixels from the top-left of the primary work area for a custom position |
| `Adapter` | Empty for automatic, or a GUID saved by the adapter picker |
| `HideFullscreen` | 0 keeps readings visible by default, 1 hides and pauses in full screen. |
| `Bits`, `PassThrough`, `English` | 1 enables each option. Set English to 0 for Simplified Chinese. |

Run `StatBar.exe --details`, `--settings` or `--quit`. In the panel, use Tab to move between controls, Enter or Space to select and Esc to close. To uninstall, disable startup, quit from the tray and remove the executable and the settings folder.

## Build and contribute

Use Visual Studio 2022 with Desktop development with C++ and a Windows SDK. In a fresh PowerShell window or x64 Native Tools prompt at the repository root, quit any running copy from this folder first.

```powershell
.\build.cmd
.\build.cmd test
```

The first command builds a standalone x64 executable with a statically linked C++ runtime. The second checks configuration, units, session transitions, placement and sampling. To test a running instance, compile `.\build.cmd visibility`. Use `.\build\visibility.exe --always` to check continuous full-screen sampling with the default settings, or `--occlusion` to check pausing under a covering window. To test automatic hiding, enable **Hide and pause in full screen**, run `--interactive` and activate the test window. It simulates a browser entering and exiting full screen.

With the strip docked, run `.\build\visibility.exe --taskbar` to test taskbar stacking. The test minimizes and restores its own window, then checks recovery at the start of each transition, during the animation and 750 ms later. Use `.\build\visibility.exe --lower` to verify that monitoring resumes when a covering window moves behind the strip without changing its position.

To check Start on Windows 11, run `.\build\visibility.exe --start`, click Start, wait two seconds and click it again. Repeat with the Windows key. The test checks for a matching copy while the taskbar is in front and a smooth return to the main strip once Windows lowers it. The test sends no keystrokes.

[Report a bug or suggest an improvement](https://github.com/chenyang-charles/StatBar/issues). For layout issues, include your Windows build, display scaling, taskbar alignment and a cropped screenshot with personal details removed. Pull requests are welcome. See the [MIT license](LICENSE).

Sharing StatBar? Use the [English](https://raw.githubusercontent.com/chenyang-charles/StatBar/main/media/StatBar-en.png) or [Chinese](https://raw.githubusercontent.com/chenyang-charles/StatBar/main/media/StatBar-zh.png) preview image and link to the [latest release](https://github.com/chenyang-charles/StatBar/releases/latest).
