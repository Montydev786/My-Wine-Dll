# ModernUI for Winlator (Wine 10.10 custom)

Original flat, Windows 11-style look-alike. No Microsoft files, fonts or icons are used.

## What is changed
| Component | What it does |
|-----------|--------------|
| comdlg32.dll | Open/Save dialogs: recent-names dropdown while typing, details view, faster listing |
| comctl32.dll | Progress bars (thin rounded track), plus flat tabs / sliders / toolbars / headers through the shared edge drawing |
| user32.dll   | Modern push buttons / check boxes / radio buttons, new flat icons (error, warning, info, question, shield, app) |
| win32u.so    | Title bar: solid colour, thin Win11-style minimize/maximize/restore/close glyphs (Unix side, ADVANCED) |

Colours, title-bar height, button width, border and scrollbar sizes and the font are standard Wine settings; the
settings panel writes them, so they need no DLL change.

## Which files are needed
- i386-windows\*.dll   (32-bit apps)   - comdlg32.dll, comctl32.dll, user32.dll
- x86_64-windows\*.dll (64-bit apps)   - comdlg32.dll, comctl32.dll, user32.dll
- x86_64-unix\win32u.so (one file, used by 32-bit and 64-bit apps)

## Install
1. GitHub: Actions -> "Build ModernUI v5" -> Run workflow. Download artifact **modernui-package**, unzip on the phone.
2. In Winlator run ModernUI_x64.exe (ModernUI_x86.exe if it does not start).
3. Tick the components, press **Install / Replace** (Retry appears if a copy fails). Originals are saved as `.orig`.
4. Use the top part of the same window to change theme, accent, sizes. Press **Apply settings**; restart apps.
5. **Restore originals** and **Reset to classic Wine look** undo everything.

## Known limits
- No rounded window corners, no hover highlight on caption buttons, no Mica/blur (Wine has no compositor).
- win32u.so replaces core Wine code. A build that does not match your Winlator can stop ALL graphical apps from
  starting; recovery = reinstall the Wine package in Winlator. Try user32/comdlg32 first.

License: LGPL 2.1 (same as Wine). Publish the source if you share the binaries.

## OS themes and theme files (.wtmx)
Panel page "OS themes": Win 11, Win 7, Ubuntu, FlowOS, Mint. Each sets title-bar colours, gradient on/off,
title-bar button style (flat / aero / circle / square), corner roundness, sizes and accent. Every colour can be
edited and saved as a `.wtmx` file (plain text, INI format) with "Save theme", restored with "Load theme", then "Apply".
The themes are original approximations of each design language; no vendor images or fonts are used.

## Hover effects
Title-bar buttons (win32u.so), push buttons / check boxes / radio buttons (user32) and menu items change colour
under the mouse. Needs the matching DLLs installed. "Open test window" in the panel shows the real drawing.

## Colours, Custom theme, save / restore
* **Colours page**: six ready palettes or four colours (accent, title bar, window background, buttons). Everything else is derived and text colour is auto-adjusted.
* Picking an OS theme sets **all** settings. Changing any setting switches the selector to **Custom**.
* **Save theme / Load theme** write a `.wtmx` text file with the whole theme **and** the panel state (style choice, colour boxes, install switches, extra prefix folder, window position, package folder).
* The same state is also kept in `HKCU\Software\Wine\ModernUI` and `...\Panel`, so the panel reopens as you left it.

## Window styles (.msstyles)
Put XP-format style folders in `styles\<name>\<name>.msstyles` (two samples are included). Panel page "Window styles":
activate / disable a style, or build a recoloured copy (per group: normal, hover, pressed). See `docs/STYLE_ANALYSIS.md`.

## Animated cursors
`user32` gets animated busy (`ocr_wait.ani`) and working-in-background (`ocr_appstarting.ani`) cursors. The workflow checks
which resource syntax `wrc` accepts; if it cannot embed .ani files the static cursors stay. Copies are in the package `cursors` folder.
`tools_make_cursors.py` regenerates them.

## Running the build
`build.yml` has **no automatic trigger**: Actions -> "Build ModernUI v5" -> Run workflow (the file must be on the default branch).


## Windows 10 taskbar + Start with liquid glass (explorer.exe)
Built from Winlator's own `programs/explorer` sources (folder `explorer/`), so desktop mode, notification icons,
app bars and window buttons keep working exactly like the original. Changed files: `shell10.c` (new), `systray.c`,
`startmenu.c`, `explorer_private.h`, `Makefile.in`.
* 40 px taskbar: start button, search box, task view (window list), icon-only window buttons with hover and
  accent underline, notification icons, clock, notification button, show-desktop strip.
* Start panel: left rail (menu, user, documents, pictures, settings, power), alphabetical app list, tiles,
  live search (type to search, Enter to open, "Run" for any command), power flyout (shut down / restart).
* Liquid glass: the backdrop is captured, blurred, saturated, refracted at the edges (with slight colour
  dispersion), tinted, given a top sheen and a rim light, all in software (no compositor needed).
* Switch it off with `HKCU\Software\Wine\ModernUI\Win10Shell = 0` (panel: Elements page).
* The accent colour comes from `HKCU\Software\Wine\ModernUI\Hilight` (set by the Colours page).
* Install it with the panel: Install files -> explorer.exe. The original is saved as `explorer.exe.orig`.

## win32u: install the PE and Unix part together
`win32u.dll` (PE side) and `win32u.so` (Unix side) must come from the same build. The package contains both and the
panel installs them as a pair.
