/*
 * ModernUI shared helpers (user32 + comctl32). LGPL 2.1 or later.
 * Settings: HKCU\Software\Wine\ModernUI (DWORD values)
 *   flags (default 1): Enabled, ModernButtons, FlatEdges, ModernScroll, ModernControls
 *   ints: ButtonRadius (default 7), ButtonGradient (default 0)
 *   colours (0xFFFFFFFF = automatic): ButtonFill, ButtonHover, ButtonPressed, ScrollThumb
 */
#ifndef MUI_H
#define MUI_H

#include "winreg.h"

enum { MUI_MASTER, MUI_BUTTONS, MUI_EDGES, MUI_SCROLL, MUI_CTRLS, MUI_COUNT };
enum { MUI_RADIUS, MUI_BTNGRAD, MUI_INTCOUNT };
enum { MUI_C_BTN, MUI_C_BTNHOT, MUI_C_BTNDOWN, MUI_C_THUMB, MUI_COLCOUNT };
#define MUI_AUTOCOL 0xFFFFFFFFu

static BYTE mui_v[MUI_COUNT];
static int mui_i[MUI_INTCOUNT];
static DWORD mui_c[MUI_COLCOUNT];
static LONG mui_loaded;

static inline void mui_load(void)
{
    static const WCHAR *names[MUI_COUNT] = { L"Enabled", L"ModernButtons", L"FlatEdges", L"ModernScroll", L"ModernControls" };
    static const WCHAR *inames[MUI_INTCOUNT] = { L"ButtonRadius", L"ButtonGradient" };
    static const WCHAR *cnames[MUI_COLCOUNT] = { L"ButtonFill", L"ButtonHover", L"ButtonPressed", L"ScrollThumb" };
    DWORD ctmp[MUI_COLCOUNT] = { MUI_AUTOCOL, MUI_AUTOCOL, MUI_AUTOCOL, MUI_AUTOCOL };
    BYTE tmp[MUI_COUNT];
    int itmp[MUI_INTCOUNT] = { 7, 0 };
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
        for (i = 0; i < MUI_INTCOUNT; i++)
        {
            DWORD d, size = sizeof(d), type;
            if (!RegQueryValueExW(key, inames[i], NULL, &type, (BYTE *)&d, &size) && type == REG_DWORD) itmp[i] = (int)d;
        }
        for (i = 0; i < MUI_COLCOUNT; i++)
        {
            DWORD d, size = sizeof(d), type;
            if (!RegQueryValueExW(key, cnames[i], NULL, &type, (BYTE *)&d, &size) && type == REG_DWORD) ctmp[i] = d;
        }
        /* tell the settings panel that this bitness really loads the modified DLL */
        RegSetValueExW(key, sizeof(void *) == 8 ? L"Seen64" : L"Seen32", 0, REG_DWORD, (BYTE *)&one, sizeof(one));
        RegCloseKey(key);
    }
    for (i = 0; i < MUI_COUNT; i++) mui_v[i] = tmp[i];
    for (i = 0; i < MUI_INTCOUNT; i++) mui_i[i] = itmp[i];
    for (i = 0; i < MUI_COLCOUNT; i++) mui_c[i] = ctmp[i];
    if (mui_i[MUI_RADIUS] < 0) mui_i[MUI_RADIUS] = 0;
    if (mui_i[MUI_RADIUS] > 20) mui_i[MUI_RADIUS] = 20;
    mui_loaded = 1;
}

static inline BOOL mui_flag(int which)
{
    if (!mui_loaded) mui_load();
    return which == MUI_MASTER ? mui_v[0] : (mui_v[0] && mui_v[which]);
}

static inline int mui_int(int which)
{
    if (!mui_loaded) mui_load();
    return mui_i[which];
}

static inline DWORD mui_color(int which)
{
    if (!mui_loaded) mui_load();
    return mui_c[which];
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
    DWORD over = mui_color(MUI_C_THUMB);
    COLORREF win = GetSysColor(COLOR_WINDOW);
    if (over != MUI_AUTOCOL) return (COLORREF)over;
    return mui_blend(win, GetSysColor(COLOR_WINDOWTEXT), mui_dark(win) ? 30 : 27);
}

#endif /* MUI_H */
