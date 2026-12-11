/*
 * shell10.c - Windows 10 style taskbar + start panel with "liquid glass" for Wine's explorer.
 *
 * Plugs into the existing taskbar (systray.c): the real taskbar buttons and notification icons are kept,
 * only the drawing, layout offsets and the start menu are replaced. Original artwork only.
 *
 * Glass = backdrop capture -> blur -> saturation -> edge lens refraction with colour dispersion
 *         -> tint -> top sheen -> rim light, rendered in software (works without a compositor).
 *
 * Registry (HKCU\Software\Wine\ModernUI): Win10Shell (DWORD, default 1) switches this look on / off.
 *
 * Copyright (C) the ModernUI project. LGPL 2.1 or later.
 */
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include "wine/debug.h"
#include "explorer_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(shell10);

#define TB_H        40
#define START_W     672
#define START_H     740
#define RAIL_W      48
#define LIST_W      304
#define MAXAPPS     320
#define MAXHITS     600
#define LEFT_RESERVE  324   /* search box (280) + task view (44) */
#define RIGHT_RESERVE 130   /* clock (84) + notification button (40) + show-desktop strip (6) */

static HWND g_tray;
static int g_w, g_h, g_sw, g_sh;
static HFONT fUI, fSm, fBold, fHead;
static COLORREF g_accent = RGB(0, 120, 215);

/* ===================================================================== surfaces */
typedef struct { int w, h; DWORD *px; HBITMAP bmp; HDC dc; HGDIOBJ old; } Surf;

static int surf_init(Surf *s, int w, int h)
{
    BITMAPINFO bi;
    HDC sd = GetDC(NULL);
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    memset(s, 0, sizeof(*s));
    s->bmp = CreateDIBSection(sd, &bi, DIB_RGB_COLORS, (void **)&s->px, NULL, 0);
    s->dc = CreateCompatibleDC(sd);
    ReleaseDC(NULL, sd);
    if (!s->bmp || !s->dc) return 0;
    s->old = SelectObject(s->dc, s->bmp);
    s->w = w; s->h = h;
    return 1;
}

static void surf_free(Surf *s)
{
    if (s->dc) { SelectObject(s->dc, s->old); DeleteDC(s->dc); }
    if (s->bmp) DeleteObject(s->bmp);
    memset(s, 0, sizeof(*s));
}

static void surf_copy(Surf *d, const Surf *s)
{
    if (d->px && s->px && d->w == s->w && d->h == s->h) memcpy(d->px, s->px, (size_t)s->w * s->h * 4);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static int iabs(int v) { return v < 0 ? -v : v; }

static int isqrt(int v)
{
    int r = 0, bit = 1 << 28;
    if (v <= 0) return 0;
    while (bit > v) bit >>= 2;
    while (bit)
    {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

static void blur_pass(DWORD *src, DWORD *dst, int w, int h, int r, int vertical)
{
    int n = vertical ? w : h, len = vertical ? h : w, stride = vertical ? w : 1, step = vertical ? 1 : w;
    int win = 2 * r + 1, i, k;
    for (i = 0; i < n; i++)
    {
        DWORD *in = src + (size_t)i * step, *out = dst + (size_t)i * step;
        int sr = 0, sg = 0, sb = 0;
        for (k = -r; k <= r; k++)
        {
            DWORD p = in[(size_t)clampi(k, 0, len - 1) * stride];
            sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255;
        }
        for (k = 0; k < len; k++)
        {
            DWORD a, b;
            out[(size_t)k * stride] = ((DWORD)(sr / win) << 16) | ((DWORD)(sg / win) << 8) | (DWORD)(sb / win);
            a = in[(size_t)clampi(k - r, 0, len - 1) * stride];
            b = in[(size_t)clampi(k + r + 1, 0, len - 1) * stride];
            sr += (int)((b >> 16) & 255) - (int)((a >> 16) & 255);
            sg += (int)((b >> 8) & 255) - (int)((a >> 8) & 255);
            sb += (int)(b & 255) - (int)(a & 255);
        }
    }
}

static void surf_blur(Surf *s, int r, int passes)
{
    DWORD *tmp = HeapAlloc(GetProcessHeap(), 0, (size_t)s->w * s->h * 4);
    int p;
    if (!tmp || r < 1) { if (tmp) HeapFree(GetProcessHeap(), 0, tmp); return; }
    for (p = 0; p < passes; p++)
    {
        blur_pass(s->px, tmp, s->w, s->h, r, 0);
        blur_pass(tmp, s->px, s->w, s->h, r, 1);
    }
    HeapFree(GetProcessHeap(), 0, tmp);
}

static void surf_saturate(Surf *s, int sat_pct, int add)
{
    size_t i, n = (size_t)s->w * s->h;
    for (i = 0; i < n; i++)
    {
        DWORD p = s->px[i];
        int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255, gray = (r * 30 + g * 59 + b * 11) / 100;
        r = clampi(gray + (r - gray) * sat_pct / 100 + add, 0, 255);
        g = clampi(gray + (g - gray) * sat_pct / 100 + add, 0, 255);
        b = clampi(gray + (b - gray) * sat_pct / 100 + add, 0, 255);
        s->px[i] = ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
    }
}

static inline DWORD mix(DWORD a, DWORD b, int t /* 0..256 = amount of b */)
{
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return ((DWORD)(ar + ((br - ar) * t >> 8)) << 16) | ((DWORD)(ag + ((bg - ag) * t >> 8)) << 8) | (DWORD)(ab + ((bb - ab) * t >> 8));
}
static inline DWORD rgbd(COLORREF c) { return ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c); }

static void blend_rect(Surf *s, RECT r, COLORREF c, int alpha /* 0..255 */)
{
    int x, y;
    DWORD d = rgbd(c);
    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > s->w) r.right = s->w;
    if (r.bottom > s->h) r.bottom = s->h;
    for (y = r.top; y < r.bottom; y++)
        for (x = r.left; x < r.right; x++)
            s->px[(size_t)y * s->w + x] = mix(s->px[(size_t)y * s->w + x], d, alpha + (alpha >> 7));
}

/* ===================================================================== liquid glass */
typedef struct { int corner, lens, tint_a, sheen_a, rim_a, dispersion; COLORREF tint; } GlassP;

static void glass_render(Surf *out, const Surf *bk, const GlassP *p)
{
    int w = out->w, h = out->h, x, y, L = p->lens, R = p->corner;
    DWORD tint = rgbd(p->tint);
    int sheen_h = h * 45 / 100;

    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
        {
            int shx = 0, shy = 0, dxl = x, dxr = w - 1 - x, dyt = y, dyb = h - 1 - y;
            DWORD o;
            int rr, gg, bb, e, dmin, fe4;

            if (L > 0)
            {   /* lens: content bends towards the centre near the edges (quadratic falloff) */
                if (dxl < L) { int t = L - dxl; shx = t * t * 85 / (L * 100); }
                else if (dxr < L) { int t = L - dxr; shx = -(t * t * 85 / (L * 100)); }
                if (dyt < L) { int t = L - dyt; shy = t * t * 85 / (L * 100); }
                else if (dyb < L) { int t = L - dyb; shy = -(t * t * 85 / (L * 100)); }
            }
            if (shx || shy)
            {   /* refraction with colour dispersion: R bends most, B least */
                int d2 = p->dispersion;
                DWORD pr = bk->px[(size_t)clampi(y + shy, 0, h - 1) * w + clampi(x + shx, 0, w - 1)];
                DWORD pg = bk->px[(size_t)clampi(y + shy * (100 - d2) / 100, 0, h - 1) * w + clampi(x + shx * (100 - d2) / 100, 0, w - 1)];
                DWORD pb = bk->px[(size_t)clampi(y + shy * (100 - 2 * d2) / 100, 0, h - 1) * w + clampi(x + shx * (100 - 2 * d2) / 100, 0, w - 1)];
                int k = (iabs(shx) + iabs(shy)) * 40 / (L + 1);   /* light gathers where the glass bends */
                rr = clampi(((pr >> 16) & 255) + k, 0, 255);
                gg = clampi(((pg >> 8) & 255) + k, 0, 255);
                bb = clampi((pb & 255) + k, 0, 255);
            }
            else { DWORD q = bk->px[(size_t)y * w + x]; rr = (q >> 16) & 255; gg = (q >> 8) & 255; bb = q & 255; }
            o = ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bb;

            o = mix(o, tint, p->tint_a);
            if (y < sheen_h && p->sheen_a) o = mix(o, 0xFFFFFF, p->sheen_a * (sheen_h - y) / sheen_h);

            dmin = dxl < dxr ? dxl : dxr; if (dyt < dmin) dmin = dyt; if (dyb < dmin) dmin = dyb;
            fe4 = dmin * 4 + 2;
            if (R > 0)
            {
                int cx = x < R ? R : (x >= w - R ? w - 1 - R : -1), cy = y < R ? R : (y >= h - R ? h - 1 - R : -1);
                if (cx >= 0 && cy >= 0) { int dx = x - cx, dy = y - cy; fe4 = R * 4 - isqrt(16 * (dx * dx + dy * dy)); }
            }
            e = fe4;
            if (e < 7 && p->rim_a)
            {   /* rim light: bright on the top-left, dim on the bottom-right */
                int dirf = 90 + 166 * (w + h - x - y) / (w + h);
                int a = p->rim_a * dirf / 256 * (7 - (e < 0 ? 0 : e)) / 7;
                o = mix(o, 0xFFFFFF, clampi(a, 0, 256));
            }
            else if (e < 28 && p->rim_a) o = mix(o, 0xFFFFFF, p->rim_a / 10 * (28 - e) / 28);
            out->px[(size_t)y * w + x] = o;
        }
}

/* ===================================================================== drawing helpers */
static void txt(HDC dc, const WCHAR *s, RECT *r, HFONT f, COLORREF c, UINT fmt)
{
    HFONT of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, r, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}

static void gline(HDC dc, int x1, int y1, int x2, int y2, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, NULL); LineTo(dc, x2, y2);
    SelectObject(dc, op); DeleteObject(pen);
}

static void gbox(HDC dc, RECT r, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = SelectObject(dc, pen);
    HBRUSH ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pen);
}

static void gfill(HDC dc, RECT r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void gcircle(HDC dc, int cx, int cy, int rad, COLORREF c)
{
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = SelectObject(dc, pen);
    HBRUSH ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pen);
}

static COLORREF cmix(COLORREF a, COLORREF b, int pct)
{
    return RGB((GetRValue(a) * (100 - pct) + GetRValue(b) * pct) / 100,
               (GetGValue(a) * (100 - pct) + GetGValue(b) * pct) / 100,
               (GetBValue(a) * (100 - pct) + GetBValue(b) * pct) / 100);
}

static void glyph_logo(HDC dc, int cx, int cy, COLORREF c)
{   /* four panes: a generic window symbol */
    RECT a = { cx - 9, cy - 9, cx - 1, cy - 1 }, b = { cx + 1, cy - 9, cx + 9, cy - 1 };
    RECT d = { cx - 9, cy + 1, cx - 1, cy + 9 }, e = { cx + 1, cy + 1, cx + 9, cy + 9 };
    gfill(dc, a, c); gfill(dc, b, c); gfill(dc, d, c); gfill(dc, e, c);
}
static void glyph_search(HDC dc, int cx, int cy, COLORREF c) { gcircle(dc, cx + 2, cy - 2, 6, c); gline(dc, cx - 2, cy + 2, cx - 8, cy + 8, c, 2); }
static void glyph_taskview(HDC dc, int cx, int cy, COLORREF c)
{
    RECT m = { cx - 7, cy - 6, cx + 7, cy + 6 }, l = { cx - 11, cy - 4, cx - 9, cy + 4 }, r = { cx + 9, cy - 4, cx + 11, cy + 4 };
    gbox(dc, m, c, 1); gfill(dc, l, c); gfill(dc, r, c);
}
static void glyph_notify(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 8, cy - 8, cx + 9, cy + 5 };
    gbox(dc, r, c, 1);
    gline(dc, cx - 3, cy + 5, cx - 6, cy + 9, c, 1); gline(dc, cx - 6, cy + 9, cx - 6, cy + 5, c, 1);
}
static void glyph_menu(HDC dc, int cx, int cy, COLORREF c)
{ gline(dc, cx - 8, cy - 6, cx + 8, cy - 6, c, 1); gline(dc, cx - 8, cy, cx + 8, cy, c, 1); gline(dc, cx - 8, cy + 6, cx + 8, cy + 6, c, 1); }
static void glyph_user(HDC dc, int cx, int cy, COLORREF c)
{ gcircle(dc, cx, cy - 4, 4, c); Arc(dc, cx - 8, cy + 1, cx + 9, cy + 18, cx + 9, cy + 9, cx - 8, cy + 9); }
static void glyph_docs(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 6, cy - 8, cx + 7, cy + 9 };
    gbox(dc, r, c, 1);
    gline(dc, cx - 3, cy - 3, cx + 4, cy - 3, c, 1); gline(dc, cx - 3, cy + 1, cx + 4, cy + 1, c, 1); gline(dc, cx - 3, cy + 5, cx + 2, cy + 5, c, 1);
}
static void glyph_pics(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 9, cy - 7, cx + 10, cy + 8 };
    POINT p[4];
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = SelectObject(dc, pen);
    p[0].x = cx - 8; p[0].y = cy + 6; p[1].x = cx - 3; p[1].y = cy - 1; p[2].x = cx + 1; p[2].y = cy + 4; p[3].x = cx + 4; p[3].y = cy + 1;
    gbox(dc, r, c, 1);
    Polyline(dc, p, 4);
    SelectObject(dc, op); DeleteObject(pen);
    gcircle(dc, cx + 5, cy - 3, 2, c);
}
static void glyph_gear(HDC dc, int cx, int cy, COLORREF c)
{
    static const int dx[8] = { 10, 7, 0, -7, -10, -7, 0, 7 }, dy[8] = { 0, 7, 10, 7, 0, -7, -10, -7 };
    int i;
    gcircle(dc, cx, cy, 6, c); gcircle(dc, cx, cy, 2, c);
    for (i = 0; i < 8; i++) gline(dc, cx + dx[i] * 65 / 100, cy + dy[i] * 65 / 100, cx + dx[i] * 95 / 100, cy + dy[i] * 95 / 100, c, 2);
}
static void glyph_power(HDC dc, int cx, int cy, COLORREF c)
{
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = SelectObject(dc, pen);
    Arc(dc, cx - 8, cy - 7, cx + 9, cy + 10, cx + 5, cy - 6, cx - 4, cy - 6);
    SelectObject(dc, op); DeleteObject(pen);
    gline(dc, cx, cy - 10, cx, cy, c, 1);
}

/* ===================================================================== helpers: strings */
static void wcopy(WCHAR *dst, const WCHAR *src, int cap)
{
    lstrcpynW(dst, src, cap);
}

static WCHAR wlower(WCHAR c) { return (WCHAR)(ULONG_PTR)CharLowerW((LPWSTR)(ULONG_PTR)c); }
static WCHAR wupper(WCHAR c) { return (WCHAR)(ULONG_PTR)CharUpperW((LPWSTR)(ULONG_PTR)c); }

static int ci_prefix(const WCHAR *hay, const WCHAR *needle)
{
    while (*needle) { if (wlower(*hay) != wlower(*needle)) return 0; hay++; needle++; }
    return 1;
}

static int ci_contains(const WCHAR *hay, const WCHAR *needle)
{
    for (; *hay; hay++) if (ci_prefix(hay, needle)) return 1;
    return 0;
}

/* ===================================================================== settings */
BOOL shell10_enabled(void)
{
    static int state = -1;
    if (state < 0)
    {
        HKEY k;
        DWORD v = 1, sz = sizeof(v), type, hi;
        state = 1;
        if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\ModernUI", 0, KEY_READ, &k))
        {
            if (!RegQueryValueExW(k, L"Win10Shell", NULL, &type, (BYTE *)&v, &sz) && type == REG_DWORD) state = v != 0;
            sz = sizeof(hi);
            if (!RegQueryValueExW(k, L"Hilight", NULL, &type, (BYTE *)&hi, &sz) && type == REG_DWORD && hi != 0xFFFFFFFFu)
                g_accent = (COLORREF)hi;
            RegCloseKey(k);
        }
    }
    return state;
}

int shell10_tray_reserve(void) { return shell10_enabled() ? RIGHT_RESERVE : 0; }
int shell10_left_reserve(void) { return shell10_enabled() ? LEFT_RESERVE : 0; }

/* ===================================================================== applications */
typedef struct { WCHAR name[96]; WCHAR path[MAX_PATH]; HICON icon; WCHAR letter; } App;
static App g_apps[MAXAPPS];
static int g_napps;
static DWORD g_appsTick;

static HICON icon_of(const WCHAR *path)
{
    SHFILEINFOW sfi;
    memset(&sfi, 0, sizeof(sfi));
    if (SHGetFileInfoW(path, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) return sfi.hIcon;
    return LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
}

static void add_app(const WCHAR *name, const WCHAR *path)
{
    int i;
    if (g_napps >= MAXAPPS) return;
    for (i = 0; i < g_napps; i++) if (!lstrcmpiW(g_apps[i].name, name)) return;
    wcopy(g_apps[g_napps].name, name, 96);
    wcopy(g_apps[g_napps].path, path, MAX_PATH);
    g_apps[g_napps].icon = icon_of(path);
    g_apps[g_napps].letter = 0;
    g_napps++;
}

static void scan_programs(const WCHAR *dir, int depth)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wsprintfW(pat, L"%s\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        WCHAR full[MAX_PATH];
        int n;
        if (fd.cFileName[0] == L'.') continue;
        wsprintfW(full, L"%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 3) scan_programs(full, depth + 1); continue; }
        n = lstrlenW(fd.cFileName);
        if (n > 4 && !lstrcmpiW(fd.cFileName + n - 4, L".lnk"))
        {
            WCHAR nm[96];
            wcopy(nm, fd.cFileName, 96);
            nm[lstrlenW(nm) - 4] = 0;
            add_app(nm, full);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void load_apps(void)
{
    static const WCHAR *bi[][2] = {
        { L"Calculator", L"calc.exe" }, { L"Command Prompt", L"cmd.exe" }, { L"Control Panel", L"control.exe" },
        { L"File Manager", L"winefile.exe" }, { L"Notepad", L"notepad.exe" }, { L"Registry Editor", L"regedit.exe" },
        { L"Task Manager", L"taskmgr.exe" }, { L"Uninstaller", L"uninstaller.exe" }, { L"WordPad", L"wordpad.exe" },
        { L"Wine Configuration", L"winecfg.exe" }
    };
    WCHAR p[MAX_PATH], pd[MAX_PATH];
    HKEY k;
    int i, j;

    for (i = 0; i < g_napps; i++) if (g_apps[i].icon) DestroyIcon(g_apps[i].icon);
    g_napps = 0;
    for (i = 0; i < (int)(sizeof(bi) / sizeof(bi[0])); i++)
        if (SearchPathW(NULL, bi[i][1], L".exe", MAX_PATH, p, NULL) > 0) add_app(bi[i][0], p);
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\ModernUI\\Panel", 0, KEY_READ, &k))
    {
        DWORD sz = sizeof(pd), type;
        if (!RegQueryValueExW(k, L"PackageDir", NULL, &type, (BYTE *)pd, &sz) && type == REG_SZ)
        {
            wsprintfW(p, L"%s\\ModernUI_x64.exe", pd);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) add_app(L"ModernUI Settings", p);
        }
        RegCloseKey(k);
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_COMMON_PROGRAMS, NULL, 0, p))) scan_programs(p, 0);
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, p))) scan_programs(p, 0);

    for (i = 1; i < g_napps; i++)   /* insertion sort by name */
    {
        App t = g_apps[i];
        for (j = i - 1; j >= 0 && lstrcmpiW(g_apps[j].name, t.name) > 0; j--) g_apps[j + 1] = g_apps[j];
        g_apps[j + 1] = t;
    }
    for (i = 0; i < g_napps; i++)
    {
        WCHAR c = wupper(g_apps[i].name[0]);
        g_apps[i].letter = (c >= L'A' && c <= L'Z') ? c : L'#';
    }
    g_appsTick = GetTickCount();
}

static void run_path(const WCHAR *path) { ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL); }

static int find_app(const WCHAR *name)
{
    int i;
    for (i = 0; i < g_napps; i++) if (!lstrcmpiW(g_apps[i].name, name)) return i;
    return -1;
}

/* ===================================================================== taskbar */
enum { K_NONE, K_SEARCH, K_TASKVIEW, K_CLOCK, K_NOTIFY, K_SHOWDESK };
typedef struct { RECT r; int kind, idx; } Hit;

static Surf g_tbBg, g_tbBuf, g_btn;
static int g_hotItem, g_downItem;
static HWND g_hotBtn;
static int g_startOpen;
static DWORD g_lastHide;
static WCHAR g_query[128];
static HWND g_start;

static void tb_items(RECT out[6])
{
    int w = g_w;
    memset(out, 0, 6 * sizeof(RECT));
    out[K_SEARCH].left = 48; out[K_SEARCH].right = 328; out[K_SEARCH].bottom = g_h;
    out[K_TASKVIEW].left = 328; out[K_TASKVIEW].right = 372; out[K_TASKVIEW].bottom = g_h;
    out[K_SHOWDESK].left = w - 6; out[K_SHOWDESK].right = w; out[K_SHOWDESK].bottom = g_h;
    out[K_NOTIFY].left = w - 46; out[K_NOTIFY].right = w - 6; out[K_NOTIFY].bottom = g_h;
    out[K_CLOCK].left = w - 130; out[K_CLOCK].right = w - 46; out[K_CLOCK].bottom = g_h;
}

static void make_tb_bg(void)
{
    Surf cap;
    GlassP gp;
    int x;
    surf_free(&g_tbBg); surf_free(&g_tbBuf);
    surf_init(&g_tbBg, g_w, g_h);
    surf_init(&g_tbBuf, g_w, g_h);
    surf_init(&cap, g_w, g_h);
    /* backdrop = the wallpaper strip behind the taskbar */
    SetViewportOrgEx(cap.dc, 0, -(g_sh - g_h), NULL);
    PaintDesktop(cap.dc);
    SetViewportOrgEx(cap.dc, 0, 0, NULL);
    surf_blur(&cap, 14, 3);
    surf_saturate(&cap, 150, 0);
    gp.corner = 0; gp.lens = 0; gp.tint = RGB(14, 16, 22); gp.tint_a = 200; gp.sheen_a = 16; gp.rim_a = 0; gp.dispersion = 6;
    glass_render(&g_tbBg, &cap, &gp);
    for (x = 0; x < g_w; x++) g_tbBg.px[x] = mix(g_tbBg.px[x], 0xFFFFFF, 46);   /* glass rim along the top edge */
    surf_free(&cap);
}

static void make_fonts(void)
{
    if (fUI) return;
    fUI    = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    fSm    = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    fBold  = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    fHead  = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

/* called by systray.c whenever the taskbar is (re)positioned */
void shell10_resize( HWND tray, int width, int height )
{
    RECT wa;
    g_tray = tray; g_w = width; g_h = height;
    g_sw = GetSystemMetrics( SM_CXSCREEN ); g_sh = GetSystemMetrics( SM_CYSCREEN );
    make_fonts();
    make_tb_bg();
    SetTimer( tray, 100, 80, NULL );
    SetTimer( tray, 101, 15000, NULL );
    SetRect( &wa, 0, 0, g_sw, g_sh - height );
    SystemParametersInfoW( SPI_SETWORKAREA, 0, &wa, SPIF_SENDCHANGE );
}

static void tb_paint(HDC out)
{
    Surf *s = &g_tbBuf;
    HDC dc = s->dc;
    COLORREF white = RGB(255, 255, 255);
    RECT it[6], r;
    WCHAR tm[40], dt[40];
    int i;

    if (!s->px) return;
    surf_copy(s, &g_tbBg);
    tb_items(it);
    for (i = 1; i < 6; i++)
        if (i != K_SEARCH && i == g_hotItem) blend_rect(s, it[i], white, i == g_downItem ? 60 : 30);

    /* search box */
    blend_rect(s, it[K_SEARCH], RGB(235, 235, 235), g_startOpen ? 246 : 232);
    glyph_search(dc, 70, g_h / 2, RGB(40, 40, 40));
    r = it[K_SEARCH]; r.left = 90; r.right -= 6;
    if (g_query[0]) txt(dc, g_query, &r, fUI, RGB(20, 20, 20), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    else txt(dc, L"Type here to search", &r, fUI, RGB(90, 90, 90), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    glyph_taskview(dc, 350, g_h / 2, white);
    glyph_notify(dc, (it[K_NOTIFY].left + it[K_NOTIFY].right) / 2, g_h / 2 - 1, white);

    GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, NULL, NULL, tm, 40);
    GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, NULL, NULL, dt, 40);
    r = it[K_CLOCK]; r.top = 4; r.bottom = 20; r.right -= 8;
    txt(dc, tm, &r, fSm, white, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    r.top = 20; r.bottom = 38;
    txt(dc, dt, &r, fSm, white, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    { RECT l = it[K_SHOWDESK]; l.right = l.left + 1; blend_rect(s, l, white, 90); }

    BitBlt(out, 0, 0, g_w, g_h, dc, 0, 0, SRCCOPY);
}

static int tb_hit(int x, int y)
{
    RECT it[6];
    POINT p = { x, y };
    int i;
    tb_items(it);
    for (i = 1; i < 6; i++) if (PtInRect(&it[i], p)) return i;
    return 0;
}

/* background of the taskbar under a child window (used by owner-drawn buttons and tray icons) */
void shell10_paint_tray_bg( HWND child, HDC hdc )
{
    RECT rc;
    POINT p = { 0, 0 };
    if (!g_tbBg.dc) return;
    GetClientRect( child, &rc );
    MapWindowPoints( child, g_tray, &p, 1 );
    BitBlt( hdc, 0, 0, rc.right, rc.bottom, g_tbBg.dc, p.x, p.y, SRCCOPY );
}

static HICON wnd_icon(HWND h)
{
    DWORD_PTR r = 0;
    HICON ic = NULL;
    if (SendMessageTimeoutW(h, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 80, &r) && r) ic = (HICON)r;
    if (!ic && SendMessageTimeoutW(h, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 80, &r) && r) ic = (HICON)r;
    if (!ic) ic = (HICON)GetClassLongPtrW(h, GCLP_HICON);
    if (!ic) ic = (HICON)GetClassLongPtrW(h, GCLP_HICONSM);
    if (!ic) ic = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    return ic;
}

/* owner-draw of one taskbar button: win == NULL is the start button */
void shell10_draw_button( const DRAWITEMSTRUCT *dis, HWND win, BOOL active )
{
    RECT rc;
    POINT p = { 0, 0 };
    int w, h, y, hot, down;
    COLORREF white = RGB(255, 255, 255);
    HDC dc;

    GetClientRect( dis->hwndItem, &rc );
    w = rc.right; h = rc.bottom;
    if (!g_tbBg.px || w <= 0 || h <= 0) return;
    if (g_btn.w < w || g_btn.h < h) { surf_free(&g_btn); surf_init(&g_btn, max(w, 64), max(h, TB_H)); }
    MapWindowPoints( dis->hwndItem, g_tray, &p, 1 );
    for (y = 0; y < h; y++) memcpy( g_btn.px + (size_t)y * g_btn.w, g_tbBg.px + (size_t)(p.y + y) * g_tbBg.w + p.x, (size_t)w * 4 );
    dc = g_btn.dc;
    hot = (dis->hwndItem == g_hotBtn);
    down = (dis->itemState & ODS_SELECTED) != 0;
    {
        RECT all = { 0, 0, w, h };
        if (!win)
        {
            if (hot || g_startOpen || down) blend_rect(&g_btn, all, white, down ? 60 : (g_startOpen ? 52 : 30));
            glyph_logo( dc, w / 2, h / 2, (hot || g_startOpen) ? g_accent : white );
        }
        else
        {
            RECT ul = { active ? 4 : 12, h - 3, w - (active ? 4 : 12), h - 1 };
            if (active) blend_rect(&g_btn, all, white, 26);
            else if (hot || down) blend_rect(&g_btn, all, white, down ? 44 : 26);
            DrawIconEx( dc, w / 2 - 12, (h - 24) / 2 - 1, wnd_icon(win), 24, 24, 0, NULL, DI_NORMAL );
            blend_rect(&g_btn, ul, active ? g_accent : RGB(170, 170, 170), 255);
        }
    }
    BitBlt( dis->hDC, 0, 0, w, h, dc, 0, 0, SRCCOPY );
}

/* ---------------------------------------------------------------- windows list (task view, show desktop) */
#define MAXWIN 40
static HWND g_wins[MAXWIN];
static WCHAR g_wtitle[MAXWIN][80];
static int g_nwins;
static HWND g_minimized[MAXWIN];
static int g_nmin;

static BOOL CALLBACK enum_cb(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    if (g_nwins >= MAXWIN || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    if (!GetWindowTextW(h, g_wtitle[g_nwins], 80)) return TRUE;
    g_wins[g_nwins++] = h;
    return TRUE;
}

static void list_windows(void) { g_nwins = 0; EnumWindows(enum_cb, 0); }

static void show_desktop(void)
{
    int i;
    if (g_nmin)
    {
        for (i = 0; i < g_nmin; i++) if (IsWindow(g_minimized[i])) ShowWindow(g_minimized[i], SW_RESTORE);
        g_nmin = 0;
        return;
    }
    list_windows();
    for (i = 0; i < g_nwins; i++)
        if (!IsIconic(g_wins[i]) && g_nmin < MAXWIN) { ShowWindow(g_wins[i], SW_MINIMIZE); g_minimized[g_nmin++] = g_wins[i]; }
}

static void task_view_menu(void)
{
    HMENU m = CreatePopupMenu();
    int i, cmd;
    list_windows();
    if (!g_nwins) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"No open windows");
    for (i = 0; i < g_nwins; i++) AppendMenuW(m, MF_STRING, 1000 + i, g_wtitle[i]);
    cmd = TrackPopupMenu(m, TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RETURNCMD, 330, g_sh - g_h, 0, g_tray, NULL);
    DestroyMenu(m);
    if (cmd >= 1000 && cmd < 1000 + g_nwins)
    {
        if (IsIconic(g_wins[cmd - 1000])) ShowWindow(g_wins[cmd - 1000], SW_RESTORE);
        SetForegroundWindow(g_wins[cmd - 1000]);
    }
}

static void start_show(void);
static void start_hide(void);

void shell10_start_toggle( HWND tray )
{
    if (!g_tray) g_tray = tray;
    if (g_startOpen) start_hide();
    else if (GetTickCount() - g_lastHide > 250) start_show();
}

/* returns TRUE when the message was handled */
BOOL shell10_tray_proc( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res )
{
    *res = 0;
    switch (msg)
    {
    case WM_ERASEBKGND:
        *res = 1;
        return TRUE;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint( hwnd, &ps );
        tb_paint( dc );
        EndPaint( hwnd, &ps );
        return TRUE;
    }
    case WM_TIMER:
        if (wp == 100)
        {   /* hover tracking for the child buttons (they do not receive hover notifications) */
            POINT pt;
            RECT rc;
            HWND hot = NULL;
            GetCursorPos( &pt );
            GetWindowRect( hwnd, &rc );
            if (PtInRect( &rc, pt ))
            {
                ScreenToClient( hwnd, &pt );
                hot = ChildWindowFromPoint( hwnd, pt );
                if (hot == hwnd) hot = NULL;
            }
            if (hot != g_hotBtn)
            {
                HWND old = g_hotBtn;
                g_hotBtn = hot;
                if (old && IsWindow( old )) InvalidateRect( old, NULL, FALSE );
                if (hot) InvalidateRect( hot, NULL, FALSE );
            }
            return TRUE;
        }
        if (wp == 101) { InvalidateRect( hwnd, NULL, FALSE ); return TRUE; }
        return FALSE;
    case WM_MOUSEMOVE:
    {
        int hot = tb_hit( (short)LOWORD(lp), (short)HIWORD(lp) );
        TRACKMOUSEEVENT te;
        te.cbSize = sizeof(te); te.dwFlags = TME_LEAVE; te.hwndTrack = hwnd; te.dwHoverTime = 0;
        TrackMouseEvent( &te );
        if (hot != g_hotItem) { g_hotItem = hot; InvalidateRect( hwnd, NULL, FALSE ); }
        return TRUE;
    }
    case WM_MOUSELEAVE:
        g_hotItem = 0; g_downItem = 0; InvalidateRect( hwnd, NULL, FALSE );
        return TRUE;
    case WM_LBUTTONDOWN:
        g_downItem = tb_hit( (short)LOWORD(lp), (short)HIWORD(lp) );
        InvalidateRect( hwnd, NULL, FALSE );
        return TRUE;
    case WM_LBUTTONUP:
    {
        int i = tb_hit( (short)LOWORD(lp), (short)HIWORD(lp) ), down = g_downItem;
        g_downItem = 0;
        InvalidateRect( hwnd, NULL, FALSE );
        if (i && i == down)
            switch (i)
            {
            case K_SEARCH:   if (!g_startOpen) shell10_start_toggle( hwnd ); break;
            case K_TASKVIEW: task_view_menu(); break;
            case K_SHOWDESK: show_desktop(); break;
            case K_CLOCK:    WinExec( "control.exe timedate.cpl", SW_SHOWNORMAL ); break;
            }
        return TRUE;
    }
    }
    return FALSE;
}

/* ===================================================================== start panel */
enum { S_NONE, S_MENU, S_USER, S_DOCS, S_PICS, S_SET, S_POWER, S_APP, S_TILE, S_PWR_OPT, S_RESULT, S_RUN };
typedef struct { const WCHAR *name; int wide; int group; } TileDef;
static const TileDef g_tiledefs[] = {
    { L"Notepad", 0, 0 }, { L"WordPad", 0, 0 }, { L"Calculator", 0, 0 }, { L"File Manager", 1, 0 }, { L"Task Manager", 0, 0 },
    { L"Command Prompt", 0, 1 }, { L"Registry Editor", 0, 1 }, { L"Control Panel", 0, 1 }, { L"Wine Configuration", 1, 1 },
    { L"Uninstaller", 0, 1 }, { L"ModernUI Settings", 1, 1 }
};
static const COLORREF g_tilecol[] = { RGB(0,120,215), RGB(0,153,188), RGB(135,100,184), RGB(16,137,62), RGB(247,99,12),
                                      RGB(0,99,177), RGB(195,0,82), RGB(73,130,5) };

static Surf g_stBg, g_stBuf;
static Hit g_stHits[MAXHITS];
static int g_nstHits, g_stHot = -1, g_scroll, g_railOpen, g_powerOpen;

static void sh_add(RECT r, int kind, int idx)
{
    if (g_nstHits < MAXHITS) { g_stHits[g_nstHits].r = r; g_stHits[g_nstHits].kind = kind; g_stHits[g_nstHits].idx = idx; g_nstHits++; }
}

static int query_matches(int *out)
{
    int n = 0, i, pass, k;
    if (!g_query[0]) return 0;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < g_napps; i++)
        {
            int dup = 0;
            for (k = 0; k < n; k++) if (out[k] == i) dup = 1;
            if (dup) continue;
            if (pass == 0 ? ci_prefix(g_apps[i].name, g_query) : ci_contains(g_apps[i].name, g_query)) out[n++] = i;
        }
    return n;
}

static void start_hide(void)
{
    if (!g_startOpen) return;
    ShowWindow(g_start, SW_HIDE);
    g_startOpen = 0;
    g_lastHide = GetTickCount();
    g_query[0] = 0;
    InvalidateRect(g_tray, NULL, FALSE);
    if (g_tray) { HWND c; for (c = GetWindow(g_tray, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) InvalidateRect(c, NULL, FALSE); }
}

static void draw_tile(Surf *s, RECT r, int appidx, int colidx, int hot)
{
    RECT t;
    blend_rect(s, r, g_tilecol[colidx % 8], 215);
    if (hot) gbox(s->dc, r, RGB(255, 255, 255), 2);
    DrawIconEx(s->dc, (r.left + r.right) / 2 - 16, r.top + 18, g_apps[appidx].icon, 32, 32, 0, NULL, DI_NORMAL);
    t.left = r.left + 8; t.right = r.right - 6; t.top = r.bottom - 26; t.bottom = r.bottom - 4;
    txt(s->dc, g_apps[appidx].name, &t, fSm, RGB(255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void start_paint(HDC out)
{
    Surf *s = &g_stBuf;
    HDC dc = s->dc;
    int w = s->w, h = s->h, i, y, lx = RAIL_W, tx = RAIL_W + LIST_W + 8;
    COLORREF white = RGB(255, 255, 255), dim = RGB(190, 196, 206);
    RECT r;
    int searching = g_query[0] != 0, hot = g_stHot;

    surf_copy(s, &g_stBg);
    g_nstHits = 0;

    if (!searching)
    {
        int total = 8, prev = 0, mx;
        for (i = 0; i < g_napps; i++) { if (g_apps[i].letter != prev) { total += 32; prev = g_apps[i].letter; } total += 40; }
        mx = total - (h - 8); if (mx < 0) mx = 0;
        if (g_scroll > mx) g_scroll = mx;
        if (g_scroll < 0) g_scroll = 0;
        y = 8 - g_scroll; prev = 0;
        for (i = 0; i < g_napps; i++)
        {
            if (g_apps[i].letter != prev)
            {
                prev = g_apps[i].letter;
                if (y + 32 > 0 && y < h)
                {
                    WCHAR hd[2];
                    hd[0] = (WCHAR)prev; hd[1] = 0;
                    r.left = lx + 16; r.right = lx + LIST_W; r.top = y; r.bottom = y + 32;
                    txt(dc, hd, &r, fBold, cmix(g_accent, white, 55), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += 32;
            }
            if (y + 40 > 0 && y < h)
            {
                r.left = lx; r.right = lx + LIST_W; r.top = y; r.bottom = y + 40;
                sh_add(r, S_APP, i);
                if (g_nstHits - 1 == hot) blend_rect(s, r, white, 34);
                DrawIconEx(dc, lx + 12, y + 8, g_apps[i].icon, 24, 24, 0, NULL, DI_NORMAL);
                r.left = lx + 48; r.right -= 8;
                txt(dc, g_apps[i].name, &r, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            y += 40;
        }

        {
            int group = -1, col = 0, ty = 20, ti, colidx = 0;
            static const WCHAR *gname[] = { L"Productivity", L"Tools and settings" };
            for (ti = 0; ti < (int)(sizeof(g_tiledefs) / sizeof(g_tiledefs[0])); ti++)
            {
                int ai = find_app(g_tiledefs[ti].name), units = g_tiledefs[ti].wide ? 2 : 1;
                if (ai < 0) continue;
                if (g_tiledefs[ti].group != group)
                {
                    group = g_tiledefs[ti].group;
                    if (col) { col = 0; ty += 104; }
                    if (ti) ty += 14;
                    r.left = tx; r.right = w - 16; r.top = ty; r.bottom = ty + 24;
                    txt(dc, gname[group], &r, fSm, dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    ty += 28;
                }
                if (col + units > 3) { col = 0; ty += 104; }
                r.left = tx + col * 104; r.top = ty; r.right = r.left + units * 100 + (units - 1) * 4; r.bottom = ty + 100;
                sh_add(r, S_TILE, ai);
                draw_tile(s, r, ai, colidx++, g_nstHits - 1 == hot);
                col += units;
            }
        }
    }
    else
    {
        int mi[MAXAPPS], nm = query_matches(mi), k;
        WCHAR run[160];
        y = 16;
        r.left = lx + 16; r.right = tx; r.top = y; r.bottom = y + 24;
        txt(dc, nm ? L"Best match" : L"No apps found", &r, fBold, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += 30;
        for (k = 0; k < nm; k++)
        {
            int rowh = k == 0 ? 60 : 40;
            if (k == 1)
            {
                r.left = lx + 16; r.right = tx; r.top = y + 6; r.bottom = y + 30;
                txt(dc, L"Apps", &r, fBold, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                y += 34;
            }
            if (y + rowh > h - 60) break;
            r.left = lx; r.right = tx - 4; r.top = y; r.bottom = y + rowh;
            sh_add(r, S_RESULT, mi[k]);
            if (g_nstHits - 1 == hot || k == 0) blend_rect(s, r, white, k == 0 ? 36 : 30);
            DrawIconEx(dc, lx + 12, y + (rowh - 28) / 2, g_apps[mi[k]].icon, 28, 28, 0, NULL, DI_NORMAL);
            r.left = lx + 52; r.right -= 8;
            txt(dc, g_apps[mi[k]].name, &r, k == 0 ? fBold : fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += rowh;
        }
        r.left = lx; r.right = tx - 4; r.top = h - 54; r.bottom = h - 10;
        sh_add(r, S_RUN, 0);
        if (g_nstHits - 1 == hot) blend_rect(s, r, white, 30);
        wsprintfW(run, L"Run \"%s\"", g_query);
        r.left += 16; r.right -= 8;
        txt(dc, run, &r, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        if (nm)
        {
            RECT pr;
            pr.left = tx; pr.top = 90; pr.right = w - 16; pr.bottom = h - 90;
            blend_rect(s, pr, white, 22);
            DrawIconEx(dc, (pr.left + pr.right) / 2 - 32, pr.top + 50, g_apps[mi[0]].icon, 64, 64, 0, NULL, DI_NORMAL);
            r.left = pr.left; r.right = pr.right; r.top = pr.top + 130; r.bottom = r.top + 36;
            txt(dc, g_apps[mi[0]].name, &r, fHead, white, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            r.top += 38; r.bottom = r.top + 22;
            txt(dc, L"App", &r, fSm, dim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            r.left = pr.left + 20; r.right = pr.right - 20; r.top += 60; r.bottom = r.top + 44;
            sh_add(r, S_RESULT, mi[0]);
            blend_rect(s, r, white, g_nstHits - 1 == hot ? 40 : 20);
            txt(dc, L"Open", &r, fBold, white, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    {   /* rail */
        int rw = g_railOpen ? 256 : RAIL_W, ix = RAIL_W / 2;
        static const WCHAR *lbl[] = { L"", L"User", L"Documents", L"Pictures", L"Settings", L"Power" };
        static const int kinds[6] = { S_MENU, S_USER, S_DOCS, S_PICS, S_SET, S_POWER };
        RECT rail;
        rail.left = 0; rail.top = 0; rail.right = rw; rail.bottom = h;
        blend_rect(s, rail, RGB(8, 10, 16), g_railOpen ? 170 : 70);
        for (i = 0; i < 6; i++)
        {
            int top = i == 0 ? 0 : h - 48 * (6 - i), cy = top + 24;
            r.left = 0; r.right = rw; r.top = top; r.bottom = top + 48;
            sh_add(r, kinds[i], 0);
            if (g_nstHits - 1 == hot || (i == 5 && g_powerOpen)) blend_rect(s, r, white, 40);
            switch (i)
            {
            case 0: glyph_menu(dc, ix, cy, white); break;
            case 1: glyph_user(dc, ix, cy, white); break;
            case 2: glyph_docs(dc, ix, cy, white); break;
            case 3: glyph_pics(dc, ix, cy, white); break;
            case 4: glyph_gear(dc, ix, cy, white); break;
            case 5: glyph_power(dc, ix, cy, white); break;
            }
            if (g_railOpen && i > 0)
            {
                RECT t;
                t.left = RAIL_W + 8; t.top = top; t.right = rw - 8; t.bottom = top + 48;
                txt(dc, lbl[i], &t, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }
        if (g_railOpen)
        {
            RECT t;
            t.left = RAIL_W + 8; t.top = 0; t.right = rw - 8; t.bottom = 48;
            txt(dc, L"START", &t, fBold, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    if (g_powerOpen)
    {
        static const WCHAR *pn[] = { L"Sleep", L"Shut down", L"Restart" };
        RECT fl;
        fl.left = RAIL_W + 6; fl.top = h - 8 - 3 * 40 - 8; fl.right = fl.left + 190; fl.bottom = h - 8;
        blend_rect(s, fl, RGB(10, 12, 20), 225);
        gbox(dc, fl, RGB(90, 96, 110), 1);
        for (i = 0; i < 3; i++)
        {
            r.left = fl.left + 4; r.right = fl.right - 4; r.top = fl.top + 4 + i * 40; r.bottom = r.top + 40;
            sh_add(r, S_PWR_OPT, i);
            if (g_nstHits - 1 == hot) blend_rect(s, r, white, 40);
            r.left += 14;
            txt(dc, pn[i], &r, fUI, i == 0 ? RGB(130, 134, 144) : white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    BitBlt(out, 0, 0, w, h, dc, 0, 0, SRCCOPY);
}

static void open_folder(int csidl)
{
    WCHAR p[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, csidl, NULL, 0, p))) ShellExecuteW(NULL, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

static void run_text(const WCHAR *c)
{
    WCHAR cmd[128];
    wcopy(cmd, c, 128);
    start_hide();
    if (cmd[0]) ShellExecuteW(NULL, L"open", cmd, NULL, NULL, SW_SHOWNORMAL);
}

static void start_click(int hi)
{
    Hit *hh;
    WCHAR path[MAX_PATH];
    if (hi < 0 || hi >= g_nstHits) { if (g_powerOpen) { g_powerOpen = 0; InvalidateRect(g_start, NULL, FALSE); } return; }
    hh = &g_stHits[hi];
    switch (hh->kind)
    {
    case S_MENU:  g_railOpen = !g_railOpen; g_powerOpen = 0; InvalidateRect(g_start, NULL, FALSE); break;
    case S_POWER: g_powerOpen = !g_powerOpen; InvalidateRect(g_start, NULL, FALSE); break;
    case S_USER:  start_hide(); open_folder(CSIDL_PROFILE); break;
    case S_DOCS:  start_hide(); open_folder(CSIDL_PERSONAL); break;
    case S_PICS:  start_hide(); open_folder(CSIDL_MYPICTURES); break;
    case S_SET:
    {
        int ai = find_app(L"ModernUI Settings");
        if (ai < 0) ai = find_app(L"Wine Configuration");
        if (ai >= 0) wcopy(path, g_apps[ai].path, MAX_PATH); else path[0] = 0;
        start_hide();
        if (path[0]) run_path(path);
        break;
    }
    case S_PWR_OPT:
        start_hide();
        if (hh->idx == 1) ExitWindows(0, 0);
        else if (hh->idx == 2) ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG, 0);
        break;
    case S_APP: case S_TILE: case S_RESULT:
        wcopy(path, g_apps[hh->idx].path, MAX_PATH);
        start_hide();
        run_path(path);
        break;
    case S_RUN: run_text(g_query); break;
    }
}

static int st_hit(int x, int y)
{
    int i;
    POINT p;
    p.x = x; p.y = y;
    for (i = g_nstHits - 1; i >= 0; i--) if (PtInRect(&g_stHits[i].r, p)) return i;
    return -1;
}

static LRESULT CALLBACK start_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (g_stBuf.px) start_paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
    {
        int hot = st_hit((short)LOWORD(lp), (short)HIWORD(lp));
        if (hot != g_stHot) { g_stHot = hot; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP:
        start_click(st_hit((short)LOWORD(lp), (short)HIWORD(lp)));
        return 0;
    case WM_MOUSEWHEEL:
        g_scroll -= (short)HIWORD(wp) / 120 * 80;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CHAR:
    {
        int n = lstrlenW(g_query);
        if (wp == 27) { start_hide(); return 0; }
        if (wp == 8) { if (n) g_query[n - 1] = 0; }
        else if (wp == 13)
        {
            int mi[MAXAPPS], nm = query_matches(mi);
            if (nm) { WCHAR path[MAX_PATH]; wcopy(path, g_apps[mi[0]].path, MAX_PATH); start_hide(); run_path(path); }
            else if (n) run_text(g_query);
            return 0;
        }
        else if (wp >= 32 && n < 120) { g_query[n] = (WCHAR)wp; g_query[n + 1] = 0; g_scroll = 0; }
        InvalidateRect(h, NULL, FALSE);
        InvalidateRect(g_tray, NULL, FALSE);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) start_hide();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void start_show(void)
{
    static int registered;
    int w = START_W, h = START_H, x = 0, y;
    Surf cap;
    GlassP gp;
    HDC sd;
    HRGN rg;

    make_fonts();
    if (h > g_sh - g_h - 8) h = g_sh - g_h - 8;
    y = g_sh - g_h - h;
    if (!registered)
    {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = start_proc; wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW); wc.lpszClassName = L"Shell10_Start";
        RegisterClassW(&wc);
        registered = 1;
    }
    if (!g_start)
        g_start = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Shell10_Start", L"Start", WS_POPUP, x, y, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_start) return;
    if (!g_napps || GetTickCount() - g_appsTick > 30000) load_apps();

    if (g_stBg.w != w || g_stBg.h != h)
    {
        surf_free(&g_stBg); surf_free(&g_stBuf);
        surf_init(&g_stBg, w, h); surf_init(&g_stBuf, w, h);
    }
    surf_init(&cap, w, h);
    sd = GetDC(NULL);
    BitBlt(cap.dc, 0, 0, w, h, sd, x, y, SRCCOPY | CAPTUREBLT);
    ReleaseDC(NULL, sd);
    surf_blur(&cap, 16, 3);
    surf_saturate(&cap, 150, 6);
    gp.corner = 10; gp.lens = 24; gp.tint = RGB(18, 22, 34); gp.tint_a = 150; gp.sheen_a = 40; gp.rim_a = 190; gp.dispersion = 8;
    glass_render(&g_stBg, &cap, &gp);
    surf_free(&cap);

    g_query[0] = 0; g_scroll = 0; g_powerOpen = 0; g_railOpen = 0; g_stHot = -1;
    SetWindowPos(g_start, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    rg = CreateRoundRectRgn(0, 0, w + 1, h + 1, 20, 20);
    SetWindowRgn(g_start, rg, FALSE);
    g_startOpen = 1;
    SetForegroundWindow(g_start);
    SetFocus(g_start);
    InvalidateRect(g_start, NULL, FALSE);
    InvalidateRect(g_tray, NULL, FALSE);
    { HWND c; for (c = GetWindow(g_tray, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) InvalidateRect(c, NULL, FALSE); }
}
