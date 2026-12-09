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
