# SteamAnywhere

A single invisible exe. Add it to Steam as a Non-Steam Game, launch it, and
Steam's overlay stays active globally (over your desktop or any other app)
for as long as it's running. Stop it from Steam to turn it off.

No installer, no setup script, no registry edits. Just the exe.

## What makes this version solid instead of a quick hack

- **Survives device loss** (Alt+Tab out of an exclusive-mode app, lock
  screen, sleep/resume, resolution change) by detecting it and resetting
  the D3D9 device, instead of silently dying with a broken swapchain —
  this is the failure mode that kills most quick attempts at this.
- **Covers every monitor**, not just the primary one.
- **Per-monitor DPI aware**, so it's correctly sized on scaled displays.
- **Reacts to `WM_DISPLAYCHANGE`** (monitor plugged/unplugged, resolution
  changed) by resizing and forcing a device reset.
- **Single-instance guarded** so launching it twice (or Steam re-launching
  it) doesn't spawn duplicates.
- Capped at ~15 internal frames/sec, fully transparent, click-through, no
  taskbar entry, no tray icon — sits at a few MB of RAM and ~0% CPU.

## Getting the exe (no local compiling needed)

1. Push this repo to GitHub as-is.
2. **Actions** tab → a build kicks off automatically (MSVC, Windows runner).
3. Open the finished run → **Artifacts** → download `SteamAnywhere` → unzip.

Want a permanent link instead of digging through Artifacts each time? Tag a
commit:
```
git tag v1.0
git push origin v1.0
```
This creates a GitHub **Release** with `SteamAnywhere.exe` attached.

## Using it

1. Steam → **Add a Game** → **Add a Non-Steam Game** → browse to `SteamAnywhere.exe`.
2. Right-click it in your Library → **Properties** → confirm **Enable Steam Overlay** is checked.
3. (Optional) On that same Properties page, **General** tab, there's a
   **Launch Options** box — this is where every argument below goes.
4. Launch it from your Library like any game. Shift+Tab now works globally.
5. To stop it: right-click in Steam → **Stop**, or just quit it normally
   (it has no window to close, so use Steam's Stop button, or End Task in
   Task Manager if you need to).

## Launch arguments (control everything from Steam's Launch Options box)

Steam passes whatever you type in the **Launch Options** field straight
through as command-line arguments — no separate config file needed.

| Argument | Default | What it does |
|---|---|---|
| `-monitor=all` | `all` | Overlay covers every monitor |
| `-monitor=primary` | — | Overlay covers only your primary monitor |
| `-monitor=0,2` | — | Overlay covers only monitor indices 0 and 2 (bounding box of the two — one window can't cover disjoint regions) |
| `-timer=1800` | `0` (never) | Auto-close after this many seconds |
| `-fps=15` | `15` | Internal render loop rate, 1–60. Higher = more CPU, rarely needed |
| `-list-monitors` | — | Pops a messagebox listing detected monitor indices + resolutions, then exits — run this once standalone (not through Steam) to figure out your indices |
| `-log` | off | Writes a small debug log to `%TEMP%\SteamAnywhere.log` |
| `-help` | — | Messagebox with this same usage reference |

**Examples**, typed into Steam's Launch Options box:
```
-monitor=0 -timer=7200
```
Overlay only on monitor 0, auto-closes after 2 hours.

```
-monitor=primary -log
```
Primary monitor only, with debug logging on.

To find your monitor indices: run `SteamAnywhere.exe -list-monitors` by
double-clicking it directly (not through Steam) once — it'll show you the
list in a messagebox, then exit. Use those numbers in your Launch Options.

## Building it yourself instead of using Actions

```
cl /O2 /MT /EHsc src\dummy_overlay.cpp d3d9.lib user32.lib gdi32.lib shcore.lib shell32.lib /Fe:SteamAnywhere.exe /link /SUBSYSTEM:WINDOWS
```
(From an MSVC Developer Command Prompt.) MinGW works too — see the comment
at the top of `dummy_overlay.cpp` for the equivalent `g++` command.

## How it actually works

Steam's overlay doesn't draw over the whole desktop by default — it hooks
the graphics API calls (`Present()`, in this case D3D9) of whatever process
it launched. This exe exists purely to give it something to hook: an
invisible, click-through, always-on-top window with a D3D9 device attached,
rendering empty frames forever. Steam sees "a game actively rendering" and
keeps its overlay hook attached to it — and since the window is invisible
and covers the whole virtual desktop, the overlay effectively works
everywhere while this is running.
