/*
 * ModernUI - settings panel + file installer for Winlator (runs inside Wine).
 *  - Settings: theme, accent colour, caption/button style, sizes, font
 *  - Files:    installs/restores comdlg32.dll, user32.dll, win32u.so
 * LGPL 2.1 or later.
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

enum {
    ID_THEME = 100, ID_ACCENT, ID_CAPBTN, ID_SOLID, ID_MODBTN, ID_SEGOE,
    ID_CAPH, ID_CAPW, ID_BORDER, ID_SCROLL,
    ID_APPLY, ID_RESET, ID_INSTALL, ID_RESTORE,
    ID_C_COMDLG, ID_C_USER32, ID_C_WIN32U, ID_LOG
};

#define KEY_MODERN L"Software\\Wine\\ModernUI"
#define MAX_TARGETS 128

typedef struct { WCHAR src[MAX_PATH]; WCHAR dst[MAX_PATH]; int done; } Target;

static HWND g_hwnd, g_log;
static HWND h_theme, h_accent, h_capbtn, h_solid, h_modbtn, h_segoe, h_caph, h_capw, h_border, h_scroll;
static HWND h_ccomdlg, h_cuser32, h_cwin32u;
static WCHAR g_dir[MAX_PATH], g_logfile[MAX_PATH];
static Target g_t[MAX_TARGETS];
static int g_nt;

static const WCHAR *accent_names[] = { L"Blue", L"Purple", L"Green", L"Teal", L"Orange", L"Red", L"Pink", L"Gray" };
static const COLORREF accent_rgb[] = {
    RGB(0,120,212), RGB(135,100,184), RGB(16,137,62), RGB(0,153,188),
    RGB(247,99,12), RGB(209,52,56), RGB(227,0,140), RGB(105,121,126) };

/* ------------------------------------------------------------ log */
static void logf_(const WCHAR *fmt, ...)
{
    WCHAR line[1024], full[1100];
    va_list ap;
    int len;
    FILE *fp;

    va_start(ap, fmt);
    _vsnwprintf(line, 1023, fmt, ap);
    va_end(ap);
    line[1023] = 0;
    _snwprintf(full, 1099, L"%s\r\n", line);
    len = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, len, len);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)full);
    SendMessageW(g_log, WM_VSCROLL, SB_BOTTOM, 0);
    UpdateWindow(g_log);
    fp = _wfopen(g_logfile, L"ab");
    if (fp) { fwrite(full, sizeof(WCHAR), wcslen(full), fp); fclose(fp); }
}

static BOOL exists(const WCHAR *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

/* ------------------------------------------------------- registry */
static void set_dword(HKEY k, const WCHAR *name, DWORD v)
{
    RegSetValueExW(k, name, 0, REG_DWORD, (BYTE *)&v, sizeof(v));
}

static DWORD get_dword(HKEY k, const WCHAR *name, DWORD def)
{
    DWORD v = def, size = sizeof(v), type;
    if (!k || RegQueryValueExW(k, name, NULL, &type, (BYTE *)&v, &size) || type != REG_DWORD) return def;
    return v;
}

static int get_num(HWND h, int def, int lo, int hi)
{
    WCHAR b[16];
    int v;
    GetWindowTextW(h, b, 16);
    v = _wtoi(b);
    if (v <= 0) v = def;
    return v < lo ? lo : (v > hi ? hi : v);
}

static void set_num(HWND h, int v)
{
    WCHAR b[16];
    _snwprintf(b, 16, L"%d", v);
    SetWindowTextW(h, b);
}

static void load_settings(void)
{
    HKEY k = NULL;
    NONCLIENTMETRICSW n = { sizeof(n) };

    RegOpenKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, KEY_READ, &k);
    SendMessageW(h_theme,  CB_SETCURSEL, get_dword(k, L"Theme", 0), 0);
    SendMessageW(h_accent, CB_SETCURSEL, get_dword(k, L"AccentIndex", 0), 0);
    SendMessageW(h_capbtn, BM_SETCHECK, get_dword(k, L"CaptionButtons", 1), 0);
    SendMessageW(h_solid,  BM_SETCHECK, get_dword(k, L"SolidCaption", 1), 0);
    SendMessageW(h_modbtn, BM_SETCHECK, get_dword(k, L"ModernButtons", 1), 0);
    SendMessageW(h_segoe,  BM_SETCHECK, get_dword(k, L"UseSegoe", 0), 0);
    if (k) RegCloseKey(k);

    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(n), &n, 0))
    {
        set_num(h_caph, n.iCaptionHeight);
        set_num(h_capw, n.iCaptionWidth);
        set_num(h_border, n.iBorderWidth);
        set_num(h_scroll, n.iScrollWidth);
    }
    else { set_num(h_caph, 32); set_num(h_capw, 46); set_num(h_border, 1); set_num(h_scroll, 17); }
}

static void apply_settings(void)
{
    HKEY k;
    int theme = (int)SendMessageW(h_theme, CB_GETCURSEL, 0, 0);
    int acc = (int)SendMessageW(h_accent, CB_GETCURSEL, 0, 0);
    int dark, i;
    COLORREF accent;
    NONCLIENTMETRICSW n = { sizeof(n) };

    if (theme < 0) theme = 0;
    if (acc < 0 || acc > 7) acc = 0;
    dark = theme == 1;
    accent = accent_rgb[acc];

    if (!RegCreateKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL))
    {
        set_dword(k, L"Enabled", 1);
        set_dword(k, L"Theme", theme);
        set_dword(k, L"AccentIndex", acc);
        set_dword(k, L"CaptionButtons", SendMessageW(h_capbtn, BM_GETCHECK, 0, 0) == BST_CHECKED);
        set_dword(k, L"SolidCaption",   SendMessageW(h_solid,  BM_GETCHECK, 0, 0) == BST_CHECKED);
        set_dword(k, L"ModernButtons",  SendMessageW(h_modbtn, BM_GETCHECK, 0, 0) == BST_CHECKED);
        set_dword(k, L"UseSegoe",       SendMessageW(h_segoe,  BM_GETCHECK, 0, 0) == BST_CHECKED);
        RegCloseKey(k);
        logf_(L"Saved HKCU\\%s", KEY_MODERN);
    }
    else logf_(L"FAIL: cannot write HKCU\\%s", KEY_MODERN);

    /* system colours */
    {
        INT idx[] = { COLOR_ACTIVECAPTION, COLOR_INACTIVECAPTION, COLOR_CAPTIONTEXT, COLOR_INACTIVECAPTIONTEXT,
                      COLOR_GRADIENTACTIVECAPTION, COLOR_GRADIENTINACTIVECAPTION, COLOR_ACTIVEBORDER,
                      COLOR_INACTIVEBORDER, COLOR_WINDOWFRAME, COLOR_BTNFACE, COLOR_WINDOW, COLOR_WINDOWTEXT,
                      COLOR_BTNTEXT, COLOR_MENU, COLOR_MENUTEXT, COLOR_MENUBAR, COLOR_HIGHLIGHT,
                      COLOR_HIGHLIGHTTEXT, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT, COLOR_3DLIGHT, COLOR_3DDKSHADOW,
                      COLOR_GRAYTEXT, COLOR_SCROLLBAR, COLOR_HOTLIGHT, COLOR_MENUHILIGHT };
        COLORREF c[sizeof(idx) / sizeof(idx[0])];
        COLORREF title  = dark ? RGB(32,32,32)    : RGB(243,243,243);
        COLORREF title2 = dark ? RGB(43,43,43)    : RGB(250,250,250);
        COLORREF ttxt   = dark ? RGB(255,255,255) : RGB(26,26,26);
        COLORREF ttxt2  = dark ? RGB(150,150,150) : RGB(125,125,125);
        COLORREF face   = dark ? RGB(43,43,43)    : RGB(240,240,240);
        COLORREF win    = dark ? RGB(32,32,32)    : RGB(255,255,255);
        COLORREF txt    = dark ? RGB(255,255,255) : RGB(0,0,0);
        COLORREF menu   = dark ? RGB(43,43,43)    : RGB(252,252,252);

        c[0]=title;  c[1]=title2; c[2]=ttxt; c[3]=ttxt2; c[4]=title; c[5]=title2;
        c[6]=title;  c[7]=title2; c[8]=dark ? RGB(80,80,80) : RGB(140,140,140);
        c[9]=face;   c[10]=win;   c[11]=txt; c[12]=txt; c[13]=menu; c[14]=txt; c[15]=menu;
        c[16]=accent; c[17]=RGB(255,255,255);
        c[18]=dark ? RGB(95,95,95) : RGB(160,160,160);
        c[19]=dark ? RGB(70,70,70) : RGB(255,255,255);
        c[20]=dark ? RGB(60,60,60) : RGB(227,227,227);
        c[21]=dark ? RGB(20,20,20) : RGB(105,105,105);
        c[22]=dark ? RGB(140,140,140) : RGB(109,109,109);
        c[23]=face;  c[24]=accent; c[25]=accent;
        SetSysColors((int)(sizeof(idx) / sizeof(idx[0])), idx, c);
        logf_(L"System colours applied (%s, accent %s)", dark ? L"Dark" : L"Light", accent_names[acc]);
    }

    /* sizes + font */
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(n), &n, 0))
    {
        n.iCaptionHeight = get_num(h_caph, 32, 18, 60);
        n.iCaptionWidth  = get_num(h_capw, 46, 16, 80);
        n.iBorderWidth   = get_num(h_border, 1, 1, 8);
        n.iPaddedBorderWidth = 0;
        n.iScrollWidth = n.iScrollHeight = get_num(h_scroll, 17, 10, 30);
        n.iSmCaptionHeight = max(n.iCaptionHeight - 8, 14);
        if (SendMessageW(h_segoe, BM_GETCHECK, 0, 0) == BST_CHECKED)
        {
            LOGFONTW *f[] = { &n.lfCaptionFont, &n.lfSmCaptionFont, &n.lfMenuFont, &n.lfStatusFont, &n.lfMessageFont };
            for (i = 0; i < 5; i++)
            {
                wcscpy(f[i]->lfFaceName, L"Segoe UI");
                f[i]->lfHeight = -12;
                f[i]->lfWeight = FW_NORMAL;
            }
        }
        if (SystemParametersInfoW(SPI_SETNONCLIENTMETRICS, sizeof(n), &n, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE))
            logf_(L"Sizes applied: title %d, button width %d, border %d, scrollbar %d",
                  n.iCaptionHeight, n.iCaptionWidth, n.iBorderWidth, n.iScrollWidth);
        else
            logf_(L"FAIL: SPI_SETNONCLIENTMETRICS error %lu", GetLastError());
    }
    logf_(L"Done. Close and reopen apps (or restart the container) to see everything.");
}

static void reset_settings(void)
{
    HKEY k;
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Control Panel\\Colors");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics");
    if (!RegCreateKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL))
    {
        set_dword(k, L"Enabled", 0);   /* DLLs fall back to the classic Wine look */
        RegCloseKey(k);
    }
    logf_(L"Reset: classic Wine look restored (colours + metrics deleted, ModernUI disabled).");
    logf_(L"Restart the container to finish.");
}

/* ------------------------------------------------------- installer */
static void add_target(const WCHAR *src, const WCHAR *dst)
{
    int i;
    if (g_nt >= MAX_TARGETS) return;
    for (i = 0; i < g_nt; i++) if (!_wcsicmp(g_t[i].dst, dst)) return;
    wcsncpy(g_t[g_nt].src, src, MAX_PATH - 1);
    wcsncpy(g_t[g_nt].dst, dst, MAX_PATH - 1);
    g_t[g_nt].done = 0;
    g_nt++;
}

static void add_pe_component(const WCHAR *file)
{
    WCHAR s32[MAX_PATH], s64[MAX_PATH], win[MAX_PATH], d[MAX_PATH], pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    _snwprintf(s32, MAX_PATH, L"%s\\i386-windows\\%s", g_dir, file);
    _snwprintf(s64, MAX_PATH, L"%s\\x86_64-windows\\%s", g_dir, file);
    GetWindowsDirectoryW(win, MAX_PATH);

    /* Wine package (used by new containers) */
    _snwprintf(d, MAX_PATH, L"Z:\\opt\\wine\\lib\\wine\\x86_64-windows\\%s", file); add_target(s64, d);
    _snwprintf(d, MAX_PATH, L"Z:\\opt\\wine\\lib\\wine\\i386-windows\\%s", file);   add_target(s32, d);
    /* this container */
    _snwprintf(d, MAX_PATH, L"%s\\system32\\%s", win, file);  add_target(s64, d);
    _snwprintf(d, MAX_PATH, L"%s\\syswow64\\%s", win, file);  if (exists(d)) add_target(s32, d);
    /* every container under Z:\home */
    wcscpy(pat, L"Z:\\home\\*");
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            _snwprintf(d, MAX_PATH, L"Z:\\home\\%s\\.wine\\drive_c\\windows\\system32\\%s", fd.cFileName, file);
            if (exists(d)) add_target(s64, d);
            _snwprintf(d, MAX_PATH, L"Z:\\home\\%s\\.wine\\drive_c\\windows\\syswow64\\%s", fd.cFileName, file);
            if (exists(d)) add_target(s32, d);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

static void build_targets(void)
{
    WCHAR s[MAX_PATH], d[MAX_PATH];
    g_nt = 0;
    if (SendMessageW(h_ccomdlg, BM_GETCHECK, 0, 0) == BST_CHECKED) add_pe_component(L"comdlg32.dll");
    if (SendMessageW(h_cuser32, BM_GETCHECK, 0, 0) == BST_CHECKED) add_pe_component(L"user32.dll");
    if (SendMessageW(h_cwin32u, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        _snwprintf(s, MAX_PATH, L"%s\\x86_64-unix\\win32u.so", g_dir);
        wcscpy(d, L"Z:\\opt\\wine\\lib\\wine\\x86_64-unix\\win32u.so");
        add_target(s, d);
    }
}

/* copy to <dst>.new then rename over dst: safe even if dst is loaded right now */
static int copy_one(Target *t, int restore)
{
    WCHAR bak[MAX_PATH + 8], tmp[MAX_PATH + 8], src[MAX_PATH];
    DWORD attr;

    _snwprintf(bak, MAX_PATH + 7, L"%s.orig", t->dst);
    _snwprintf(tmp, MAX_PATH + 7, L"%s.new", t->dst);

    if (restore)
    {
        if (!exists(bak)) { logf_(L"  skip  no backup: %s", t->dst); return 1; }
        wcscpy(src, bak);
    }
    else
    {
        wcscpy(src, t->src);
        if (!exists(src)) { logf_(L"  FAIL  source missing: %s", src); return 0; }
        if (exists(t->dst) && !exists(bak)) CopyFileW(t->dst, bak, TRUE);
    }

    attr = GetFileAttributesW(t->dst);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(t->dst, attr & ~FILE_ATTRIBUTE_READONLY);

    if (!CopyFileW(src, tmp, FALSE))
    {
        logf_(L"  FAIL  error %lu writing %s", GetLastError(), tmp);
        return 0;
    }
    if (!MoveFileExW(tmp, t->dst, MOVEFILE_REPLACE_EXISTING))
    {
        logf_(L"  FAIL  error %lu replacing %s", GetLastError(), t->dst);
        DeleteFileW(tmp);
        return 0;
    }
    logf_(L"  OK    %s", t->dst);
    return 1;
}

static void run_files(int restore)
{
    if (!restore && SendMessageW(h_cwin32u, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        if (MessageBoxW(g_hwnd,
            L"win32u.so is the core Unix-side window code of Wine.\n"
            L"If this build does not match your Winlator Wine, ALL graphical apps may fail to start.\n\n"
            L"Recovery: reinstall the Wine package in Winlator, or run this app's \"Restore originals\" "
            L"(only works if apps can still start).\n\nInstall win32u.so anyway?",
            L"Advanced component", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        {
            SendMessageW(h_cwin32u, BM_SETCHECK, BST_UNCHECKED, 0);
            logf_(L"win32u.so skipped.");
        }
    }

    build_targets();
    if (g_nt == 0) { logf_(L"Nothing selected."); return; }

    for (;;)
    {
        int i, failed = 0, tried = 0;
        logf_(L"--- %s (%d targets) ---", restore ? L"RESTORE originals" : L"INSTALL", g_nt);
        for (i = 0; i < g_nt; i++)
        {
            if (g_t[i].done) continue;
            tried++;
            if (copy_one(&g_t[i], restore)) g_t[i].done = 1; else failed++;
        }
        logf_(L"Done: %d tried, %d failed.", tried, failed);
        if (!failed)
        {
            logf_(L"All files done. Restart the container / Winlator.");
            MessageBoxW(g_hwnd, L"All files done.\nRestart the container.", L"ModernUI", MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (MessageBoxW(g_hwnd, L"Some files could not be replaced (see log).\nRetry the failed ones?",
                        L"ModernUI", MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
        {
            logf_(L"Stopped by user. Log saved to %s", g_logfile);
            return;
        }
        logf_(L"Retrying failed files...");
    }
}

/* -------------------------------------------------------------- UI */
static HFONT g_font;

static HWND mk(const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int w, int h, int id)
{
    DWORD ex = (!wcscmp(cls, L"EDIT")) ? WS_EX_CLIENTEDGE : 0;
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_hwnd, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void create_ui(void)
{
    int i, y = 10;
    g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    mk(L"BUTTON", L" Appearance ", BS_GROUPBOX, 8, y, 524, 150, 0);
    mk(L"STATIC", L"Theme", 0, 24, y + 26, 110, 20, 0);
    h_theme = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 140, y + 22, 150, 120, ID_THEME);
    SendMessageW(h_theme, CB_ADDSTRING, 0, (LPARAM)L"Light");
    SendMessageW(h_theme, CB_ADDSTRING, 0, (LPARAM)L"Dark");
    mk(L"STATIC", L"Accent colour", 0, 300, y + 26, 90, 20, 0);
    h_accent = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 394, y + 22, 126, 160, ID_ACCENT);
    for (i = 0; i < 8; i++) SendMessageW(h_accent, CB_ADDSTRING, 0, (LPARAM)accent_names[i]);
    h_capbtn = mk(L"BUTTON", L"Modern caption buttons (minimize / maximize / close)", BS_AUTOCHECKBOX, 24, y + 54, 490, 20, ID_CAPBTN);
    h_solid  = mk(L"BUTTON", L"Solid title bar (no gradient)", BS_AUTOCHECKBOX, 24, y + 78, 490, 20, ID_SOLID);
    h_modbtn = mk(L"BUTTON", L"Modern buttons, check boxes and radio buttons", BS_AUTOCHECKBOX, 24, y + 102, 490, 20, ID_MODBTN);
    h_segoe  = mk(L"BUTTON", L"Use Segoe UI font (only if installed in the container)", BS_AUTOCHECKBOX, 24, y + 126, 490, 20, ID_SEGOE);

    y += 160;
    mk(L"BUTTON", L" Sizes (pixels) ", BS_GROUPBOX, 8, y, 524, 84, 0);
    mk(L"STATIC", L"Title bar height", 0, 24, y + 26, 110, 20, 0);
    h_caph = mk(L"EDIT", L"32", ES_NUMBER, 140, y + 22, 60, 22, ID_CAPH);
    mk(L"STATIC", L"Caption button width", 0, 270, y + 26, 130, 20, 0);
    h_capw = mk(L"EDIT", L"46", ES_NUMBER, 404, y + 22, 60, 22, ID_CAPW);
    mk(L"STATIC", L"Border width", 0, 24, y + 54, 110, 20, 0);
    h_border = mk(L"EDIT", L"1", ES_NUMBER, 140, y + 50, 60, 22, ID_BORDER);
    mk(L"STATIC", L"Scrollbar width", 0, 270, y + 54, 130, 20, 0);
    h_scroll = mk(L"EDIT", L"17", ES_NUMBER, 404, y + 50, 60, 22, ID_SCROLL);

    y += 94;
    mk(L"BUTTON", L"Apply settings", BS_PUSHBUTTON, 8, y, 170, 30, ID_APPLY);
    mk(L"BUTTON", L"Reset to classic Wine look", BS_PUSHBUTTON, 186, y, 200, 30, ID_RESET);

    y += 42;
    mk(L"BUTTON", L" Files (replace DLLs in Wine package and containers) ", BS_GROUPBOX, 8, y, 524, 118, 0);
    h_ccomdlg = mk(L"BUTTON", L"comdlg32.dll  (open/save dialog, recent names)", BS_AUTOCHECKBOX, 24, y + 22, 490, 20, ID_C_COMDLG);
    h_cuser32 = mk(L"BUTTON", L"user32.dll  (modern buttons, new icons)", BS_AUTOCHECKBOX, 24, y + 44, 490, 20, ID_C_USER32);
    h_cwin32u = mk(L"BUTTON", L"win32u.so  (title bar + caption buttons; ADVANCED, can break startup)", BS_AUTOCHECKBOX, 24, y + 66, 490, 20, ID_C_WIN32U);
    SendMessageW(h_ccomdlg, BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(h_cuser32, BM_SETCHECK, BST_CHECKED, 0);
    mk(L"BUTTON", L"Install / Replace", BS_PUSHBUTTON, 24, y + 86, 160, 26, ID_INSTALL);
    mk(L"BUTTON", L"Restore originals", BS_PUSHBUTTON, 192, y + 86, 160, 26, ID_RESTORE);

    y += 126;
    g_log = mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL, 8, y, 524, 150, ID_LOG);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0x7fffffff, 0);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED)
        {
            switch (LOWORD(wp))
            {
            case ID_APPLY:   apply_settings(); break;
            case ID_RESET:   reset_settings(); load_settings(); break;
            case ID_INSTALL: run_files(0); break;
            case ID_RESTORE: run_files(1); break;
            }
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    WNDCLASSW wc = {0};
    MSG m;
    WCHAR *slash;
    RECT rc = { 0, 0, 540, 740 };
    int i;

    GetModuleFileNameW(NULL, g_dir, MAX_PATH);
    slash = wcsrchr(g_dir, L'\\');
    if (slash) *slash = 0;
    _snwprintf(g_logfile, MAX_PATH, L"%s\\modernui-log.txt", g_dir);

    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ModernUIPanel";
    RegisterClassW(&wc);

    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_hwnd = CreateWindowW(L"ModernUIPanel", L"ModernUI settings and setup",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hi, NULL);
    create_ui();
    load_settings();
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);

    DeleteFileW(g_logfile);
    logf_(L"Package folder: %s", g_dir);
    {
        const WCHAR *chk[] = { L"i386-windows\\comdlg32.dll", L"x86_64-windows\\comdlg32.dll",
                               L"i386-windows\\user32.dll", L"x86_64-windows\\user32.dll",
                               L"x86_64-unix\\win32u.so" };
        for (i = 0; i < 5; i++)
        {
            WCHAR p[MAX_PATH];
            _snwprintf(p, MAX_PATH, L"%s\\%s", g_dir, chk[i]);
            logf_(L"  %-32s [%s]", chk[i], exists(p) ? L"found" : L"MISSING");
        }
    }
    logf_(L"Originals are saved as <file>.orig. Log file: %s", g_logfile);

    while (GetMessageW(&m, NULL, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
