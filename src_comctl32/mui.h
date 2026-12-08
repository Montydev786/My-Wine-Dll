/*
 * ModernUI shared helpers (user32 + comctl32). LGPL 2.1 or later.
 * Settings: HKCU\Software\Wine\ModernUI  (DWORD values, default 1)
 *   Enabled, ModernButtons, FlatEdges, ModernScroll, ModernControls
 */
#ifndef MUI_H
#define MUI_H

#include "winreg.h"

enum { MUI_MASTER, MUI_BUTTONS, MUI_EDGES, MUI_SCROLL, MUI_CTRLS, MUI_COUNT };

static inline BOOL mui_flag(int which)
{
    static LONG loaded;
    static BYTE v[MUI_COUNT];

    if (!loaded)
    {
        static const WCHAR *names[MUI_COUNT] = { L"Enabled", L"ModernButtons", L"FlatEdges", L"ModernScroll", L"ModernControls" };
        BYTE tmp[MUI_COUNT];
        HKEY key;
        int i;

        for (i = 0; i < MUI_COUNT; i++) tmp[i] = 1;
        if (!RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\ModernUI", 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &key, NULL))
        {
            DWORD one = 1;
            for (i = 0; i < MUI_COUNT; i++)
            {
                DWORD d, size = sizeof(d), type;
                if (!RegQueryValueExW(key, names[i], NULL, &type, (BYTE *)&d, &size) && type == REG_DWORD) tmp[i] = d != 0;
            }
            /* tell the settings panel that this bitness really loads the modified DLL */
            RegSetValueExW(key, sizeof(void *) == 8 ? L"Seen64" : L"Seen32", 0, REG_DWORD, (BYTE *)&one, sizeof(one));
            RegCloseKey(key);
        }
        for (i = 0; i < MUI_COUNT; i++) v[i] = tmp[i];
        loaded = 1;
    }
    return which == MUI_MASTER ? v[0] : (v[0] && v[which]);
}

static inline COLORREF mui_blend(COLORREF a, COLORREF b, int pct_b)
{
    return RGB( (GetRValue(a) * (100 - pct_b) + GetRValue(b) * pct_b) / 100,
                (GetGValue(a) * (100 - pct_b) + GetGValue(b) * pct_b) / 100,
                (GetBValue(a) * (100 - pct_b) + GetBValue(b) * pct_b) / 100 );
}

static inline BOOL mui_dark(COLORREF c)
{
    return (30 * GetRValue(c) + 59 * GetGValue(c) + 11 * GetBValue(c)) / 100 < 128;
}

static inline COLORREF mui_track_color(void)
{
    COLORREF win = GetSysColor(COLOR_WINDOW);
    return mui_blend(win, GetSysColor(COLOR_WINDOWTEXT), mui_dark(win) ? 8 : 5);
}

static inline COLORREF mui_thumb_color(void)
{
    COLORREF win = GetSysColor(COLOR_WINDOW);
    return mui_blend(win, GetSysColor(COLOR_WINDOWTEXT), mui_dark(win) ? 30 : 27);
}

#endif /* MUI_H */
