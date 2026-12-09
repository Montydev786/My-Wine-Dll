# Season2.msstyles analysis

Format: XP-style visual style (PE/DLL with resources), the format Wine's built-in `uxtheme` loads.

| Item | Season2 |
|------|---------|
| Colour schemes | 3: NormalColor "Blue", normal2 "Orange", normal3 "Green" (COLORNAMES) |
| Sizes | 3: NormalSize, LargeFonts, ExtraLargeFonts (SIZENAMES) |
| Text resources | 9 x `<SIZE><COLOR>_INI` (about 127 KB each, UTF-16) + THEMES_INI |
| Bitmaps | 387 (RT_BITMAP): 282 x 24-bit (magenta = transparent), 96 x 32-bit with alpha, 9 x 8/1-bit |
| Name mapping | `ImageFile = normal2\Button.bmp` -> resource `NORMAL2_BUTTON_BMP` (upper case, `\`->`_`, `.bmp`->`_BMP`) |
| Picking the INI | FILERESNAMES index = sizeCount * colourIndex + sizeIndex (same rule as Wine's msstyles.c) |
| Sprites | one bitmap holds all states stacked (ImageLayout vertical, ImageCount N): normal, hot, pressed, disabled, (default) |
| Classes with images | Window 23, Scrollbar 10, Button 4, Tab 10, Spin 5, Trackbar 8, Toolbar 6, Rebar 5, Progress 4, Status 3, Header 2, Combobox 2, Edit/Listbox/Listview/Treeview/Tooltip/Dialog 1 each (+ shell classes that Wine does not use) |
| Colours in the INI | `[SysMetrics]` (ActiveCaption, GradientActiveCaption, Btnface, Window, Highlight, Menu ...) plus per-class text/border colour keys |

## What Wine does with a style
* Activated through `HKCU\Software\Microsoft\Windows\CurrentVersion\ThemeManager` (ThemeActive, DllName, ColorName, SizeName).
* Wine's `uxtheme` themes: common-controls v6 controls, scroll bars and dialogs (hover = state 2, pressed = state 3 of the sprite).
* Wine's `win32u` draws the **title bar and window frame itself**; msstyles cannot change that part. The OS themes /
  Colours pages and the modified `win32u.so` handle title bar colour, gradient, buttons and hover.

## How ModernUI modifies a style
1. Reads COLORNAMES / SIZENAMES / FILERESNAMES, finds the INI files of the chosen colour scheme.
2. Collects every bitmap the INI references, assigns it to a group (Title bar & frame / Buttons / Scroll bars / Other controls).
3. Recolours each sprite slice by state (normal / hover / pressed / disabled) by mapping brightness onto a ramp of the
   chosen colour; magenta key pixels and alpha are kept.
4. Optionally rewrites the `[SysMetrics]` colours, then writes the copy with `BeginUpdateResource/UpdateResource`.
5. Saves `styles\<name>-ModernUI\<name>-ModernUI.msstyles` and activates it.
