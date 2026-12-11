/*
 * explorer.c - Windows 10 style shell for Wine / Winlator with "liquid glass" panels.
 *   desktop (wallpaper + icons), taskbar (start, search, task view, running apps, tray, clock),
 *   start panel (rail, app list, search results, tiles, power flyout).
 * Glass = backdrop capture -> blur -> saturation -> edge lens refraction (with colour dispersion)
 *         -> tint -> top sheen -> rim light, all rendered in software (no compositor needed).
 * Original artwork only: no Microsoft logos, icons or wallpapers are used.
 * LGPL 2.1 or later.
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <math.h>

#define TB_H        40
#define START_W     672
#define START_H     740
#define RAIL_W      48
#define LIST_W      304
#define MAXAPPS     320
#define MAXWIN      40
#define MAXDESK     48
#define MAXHITS     600

static int SW, SH;
static COLORREF g_accent = RGB(0, 120, 215);
static HFONT fUI, fSm, fBold, fHead, fTitle;
static HINSTANCE g_inst;
static HWND g_desk, g_tb, g_start;

/* =============================================================== surfaces */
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

/* box blur, horizontal then vertical, radius r, repeated 'passes' times (3 passes ~ gaussian) */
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
    DWORD *tmp = (DWORD *)HeapAlloc(GetProcessHeap(), 0, (size_t)s->w * s->h * 4);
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

static inline DWORD mix(DWORD a, DWORD b, int t /*0..256 = amount of b*/)
{
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return ((DWORD)(ar + ((br - ar) * t >> 8)) << 16) | ((DWORD)(ag + ((bg - ag) * t >> 8)) << 8) | (DWORD)(ab + ((bb - ab) * t >> 8));
}
static inline DWORD rgbd(COLORREF c) { return ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c); }

static void blend_rect(Surf *s, RECT r, COLORREF c, int alpha /*0..255*/)
{
    int x, y;
    DWORD d = rgbd(c);
    if (r.left < 0) r.left = 0; if (r.top < 0) r.top = 0;
    if (r.right > s->w) r.right = s->w; if (r.bottom > s->h) r.bottom = s->h;
    for (y = r.top; y < r.bottom; y++)
        for (x = r.left; x < r.right; x++) s->px[(size_t)y * s->w + x] = mix(s->px[(size_t)y * s->w + x], d, alpha + (alpha >> 7));
}

/* =============================================================== liquid glass */
typedef struct { int corner, lens, tint_a, sheen_a, rim_a, dispersion; COLORREF tint; } GlassP;

/* out = glass look of 'bk' (already blurred/saturated, same size) */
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
            int rr, gg, bb, e, dmin;
            float fe;

            if (L > 0)
            {
                if (dxl < L) { float t = 1.0f - (float)dxl / L; shx = (int)(t * t * L * 0.85f); }
                else if (dxr < L) { float t = 1.0f - (float)dxr / L; shx = -(int)(t * t * L * 0.85f); }
                if (dyt < L) { float t = 1.0f - (float)dyt / L; shy = (int)(t * t * L * 0.85f); }
                else if (dyb < L) { float t = 1.0f - (float)dyb / L; shy = -(int)(t * t * L * 0.85f); }
            }
            if (shx || shy)
            {   /* refraction with slight colour dispersion (R bends most, B least) */
                int d2 = p->dispersion;
                DWORD pr = bk->px[(size_t)clampi(y + shy, 0, h - 1) * w + clampi(x + shx, 0, w - 1)];
                DWORD pg = bk->px[(size_t)clampi(y + shy * (100 - d2) / 100, 0, h - 1) * w + clampi(x + shx * (100 - d2) / 100, 0, w - 1)];
                DWORD pb = bk->px[(size_t)clampi(y + shy * (100 - 2 * d2) / 100, 0, h - 1) * w + clampi(x + shx * (100 - 2 * d2) / 100, 0, w - 1)];
                rr = (pr >> 16) & 255; gg = (pg >> 8) & 255; bb = pb & 255;
                /* brighten the lens edge a little: light gathers where the glass bends */
                { int k = (abs(shx) + abs(shy)) * 40 / (L + 1); rr = clampi(rr + k, 0, 255); gg = clampi(gg + k, 0, 255); bb = clampi(bb + k, 0, 255); }
            }
            else { DWORD q = bk->px[(size_t)y * w + x]; rr = (q >> 16) & 255; gg = (q >> 8) & 255; bb = q & 255; }
            o = ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bb;

            o = mix(o, tint, p->tint_a);                                   /* tint */
            if (y < sheen_h && p->sheen_a) o = mix(o, 0xFFFFFF, p->sheen_a * (sheen_h - y) / sheen_h);   /* top sheen */

            dmin = dxl < dxr ? dxl : dxr; if (dyt < dmin) dmin = dyt; if (dyb < dmin) dmin = dyb;
            fe = (float)dmin + 0.5f;
            if (R > 0)
            {   /* distance to the rounded rectangle edge */
                int cx = x < R ? R : (x >= w - R ? w - 1 - R : -1), cy = y < R ? R : (y >= h - R ? h - 1 - R : -1);
                if (cx >= 0 && cy >= 0) { float dx = (float)(x - cx), dy = (float)(y - cy); fe = (float)R - sqrtf(dx * dx + dy * dy); }
            }
            e = (int)(fe * 4);
            if (e < 7 && p->rim_a)
            {   /* rim light: bright on the top-left, dim on the bottom-right */
                int dirf = 90 + 166 * (w + h - x - y) / (w + h);
                int a = p->rim_a * dirf / 256 * (7 - (e < 0 ? 0 : e)) / 7;
                o = mix(o, 0xFFFFFF, clampi(a, 0, 256));
            }
            else if (e < 28 && p->rim_a) o = mix(o, 0xFFFFFF, p->rim_a / 10 * (28 - e) / 28);   /* inner glow */
            out->px[(size_t)y * w + x] = o;
        }
}

/* =============================================================== text helpers */
static void txt(HDC dc, const WCHAR *s, RECT *r, HFONT f, COLORREF c, UINT fmt)
{
    HFONT of = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, r, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}

static void gline(HDC dc, int x1, int y1, int x2, int y2, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = (HPEN)SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, NULL); LineTo(dc, x2, y2);
    SelectObject(dc, op); DeleteObject(pen);
}

static void gbox(HDC dc, RECT r, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = (HPEN)SelectObject(dc, pen);
    HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pen);
}

static void gfill(HDC dc, RECT r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void gcircle(HDC dc, int cx, int cy, int rad, COLORREF fill, COLORREF line_c, int use_line, int use_fill)
{
    HPEN pen = CreatePen(use_line ? PS_SOLID : PS_NULL, 1, line_c), op = (HPEN)SelectObject(dc, pen);
    HBRUSH br = use_fill ? CreateSolidBrush(fill) : (HBRUSH)GetStockObject(NULL_BRUSH), ob = (HBRUSH)SelectObject(dc, br);
    Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pen);
    if (use_fill) DeleteObject(br);
}

static COLORREF cmix(COLORREF a, COLORREF b, int pct)
{
    return RGB((GetRValue(a) * (100 - pct) + GetRValue(b) * pct) / 100,
               (GetGValue(a) * (100 - pct) + GetGValue(b) * pct) / 100,
               (GetBValue(a) * (100 - pct) + GetBValue(b) * pct) / 100);
}

/* =============================================================== glyphs (original line art) */
static void glyph_logo(HDC dc, int cx, int cy, COLORREF c)
{   /* four panes (generic window symbol) */
    RECT a = { cx - 9, cy - 9, cx - 1, cy - 1 }, b = { cx + 1, cy - 9, cx + 9, cy - 1 };
    RECT d = { cx - 9, cy + 1, cx - 1, cy + 9 }, e = { cx + 1, cy + 1, cx + 9, cy + 9 };
    gfill(dc, a, c); gfill(dc, b, c); gfill(dc, d, c); gfill(dc, e, c);
}
static void glyph_search(HDC dc, int cx, int cy, COLORREF c)
{
    gcircle(dc, cx + 2, cy - 2, 6, 0, c, 1, 0);
    gline(dc, cx - 2, cy + 2, cx - 8, cy + 8, c, 2);
}
static void glyph_taskview(HDC dc, int cx, int cy, COLORREF c)
{
    RECT m = { cx - 7, cy - 6, cx + 7, cy + 6 }, l = { cx - 11, cy - 4, cx - 9, cy + 4 }, r = { cx + 9, cy - 4, cx + 11, cy + 4 };
    gbox(dc, m, c, 1); gfill(dc, l, c); gfill(dc, r, c);
}
static void glyph_menu(HDC dc, int cx, int cy, COLORREF c)
{
    gline(dc, cx - 8, cy - 6, cx + 8, cy - 6, c, 1); gline(dc, cx - 8, cy, cx + 8, cy, c, 1); gline(dc, cx - 8, cy + 6, cx + 8, cy + 6, c, 1);
}
static void glyph_user(HDC dc, int cx, int cy, COLORREF c)
{
    gcircle(dc, cx, cy - 4, 4, 0, c, 1, 0);
    Arc(dc, cx - 8, cy + 1, cx + 9, cy + 18, cx + 9, cy + 9, cx - 8, cy + 9);
}
static void glyph_docs(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 6, cy - 8, cx + 7, cy + 9 };
    gbox(dc, r, c, 1);
    gline(dc, cx - 3, cy - 3, cx + 4, cy - 3, c, 1); gline(dc, cx - 3, cy + 1, cx + 4, cy + 1, c, 1); gline(dc, cx - 3, cy + 5, cx + 2, cy + 5, c, 1);
}
static void glyph_pics(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 9, cy - 7, cx + 10, cy + 8 };
    POINT p[4] = { { cx - 8, cy + 6 }, { cx - 3, cy - 1 }, { cx + 1, cy + 4 }, { cx + 4, cy + 1 } };
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = (HPEN)SelectObject(dc, pen);
    gbox(dc, r, c, 1);
    Polyline(dc, p, 4);
    SelectObject(dc, op); DeleteObject(pen);
    gcircle(dc, cx + 5, cy - 3, 2, 0, c, 1, 0);
}
static void glyph_gear(HDC dc, int cx, int cy, COLORREF c)
{
    int i;
    gcircle(dc, cx, cy, 6, 0, c, 1, 0);
    gcircle(dc, cx, cy, 2, 0, c, 1, 0);
    for (i = 0; i < 8; i++)
    {
        double a = i * 3.14159265 / 4;
        gline(dc, cx + (int)(6.5 * cos(a)), cy + (int)(6.5 * sin(a)), cx + (int)(9.5 * cos(a)), cy + (int)(9.5 * sin(a)), c, 2);
    }
}
static void glyph_power(HDC dc, int cx, int cy, COLORREF c)
{
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = (HPEN)SelectObject(dc, pen);
    Arc(dc, cx - 8, cy - 7, cx + 9, cy + 10, cx + 5, cy - 6, cx - 4, cy - 6);
    SelectObject(dc, op); DeleteObject(pen);
    gline(dc, cx, cy - 10, cx, cy, c, 1);
}
static void glyph_speaker(HDC dc, int cx, int cy, COLORREF c)
{
    POINT p[6] = { { cx - 7, cy - 3 }, { cx - 3, cy - 3 }, { cx + 1, cy - 7 }, { cx + 1, cy + 7 }, { cx - 3, cy + 3 }, { cx - 7, cy + 3 } };
    HPEN pen = CreatePen(PS_SOLID, 1, c), op = (HPEN)SelectObject(dc, pen);
    Polyline(dc, p, 6);
    Arc(dc, cx - 2, cy - 5, cx + 6, cy + 5, cx + 2, cy - 5, cx + 2, cy + 5);
    SelectObject(dc, op); DeleteObject(pen);
}
static void glyph_network(HDC dc, int cx, int cy, COLORREF c)
{
    RECT m = { cx - 8, cy - 7, cx + 9, cy + 2 };
    gbox(dc, m, c, 1);
    gline(dc, cx, cy + 2, cx, cy + 6, c, 1); gline(dc, cx - 5, cy + 7, cx + 6, cy + 7, c, 1);
}
static void glyph_chevron(HDC dc, int cx, int cy, COLORREF c)
{
    gline(dc, cx - 4, cy + 2, cx, cy - 2, c, 1); gline(dc, cx, cy - 2, cx + 4, cy + 2, c, 1);
}
static void glyph_notify(HDC dc, int cx, int cy, COLORREF c)
{
    RECT r = { cx - 8, cy - 8, cx + 9, cy + 5 };
    gbox(dc, r, c, 1);
    gline(dc, cx - 3, cy + 5, cx - 6, cy + 9, c, 1); gline(dc, cx - 6, cy + 9, cx - 6, cy + 5, c, 1);
}

/* =============================================================== wallpaper */
static Surf g_wall;

static void make_wallpaper(void)
{
    WCHAR wp[MAX_PATH] = L"";
    int x, y;

    surf_init(&g_wall, SW, SH);
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wp, 0);
    if (wp[0])
    {
        HBITMAP b = (HBITMAP)LoadImageW(NULL, wp, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
        if (b)
        {
            BITMAP bm;
            HDC m = CreateCompatibleDC(g_wall.dc);
            int dw, dh;
            GetObject(b, sizeof(bm), &bm);
            SelectObject(m, b);
            dw = SW; dh = bm.bmHeight * SW / max(1, bm.bmWidth);
            if (dh < SH) { dh = SH; dw = bm.bmWidth * SH / max(1, bm.bmHeight); }
            SetStretchBltMode(g_wall.dc, HALFTONE);
            StretchBlt(g_wall.dc, (SW - dw) / 2, (SH - dh) / 2, dw, dh, m, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
            DeleteDC(m); DeleteObject(b);
            return;
        }
    }
    /* procedural default wallpaper: deep blue with a soft glow and light beams */
    for (y = 0; y < SH; y++)
        for (x = 0; x < SW; x++)
        {
            float fx = (float)x / SW, fy = (float)y / SH;
            float dx = fx - 0.68f, dy = fy - 0.42f;
            float glow = expf(-(dx * dx * 1.6f + dy * dy * 3.2f) * 5.0f);
            float u = fx * 0.9f + fy * 0.5f;
            float beam = 0.5f + 0.5f * sinf(u * 18.0f + 2.0f);
            float dark = 1.0f - 0.35f * fy;
            int r, g, b;
            beam = beam * beam * 0.10f * (1.0f - fy) * (0.3f + glow);
            r = (int)((6 + 40 * glow + 90 * beam) * dark);
            g = (int)((40 + 110 * glow + 130 * beam) * dark);
            b = (int)((90 + 150 * glow + 200 * beam) * dark);
            g_wall.px[(size_t)y * SW + x] = ((DWORD)clampi(r, 0, 255) << 16) | ((DWORD)clampi(g, 0, 255) << 8) | (DWORD)clampi(b, 0, 255);
        }
}

/* =============================================================== applications */
typedef struct { WCHAR name[96]; WCHAR path[MAX_PATH]; HICON icon; WCHAR letter; int builtin; } App;
static App g_apps[MAXAPPS];
static int g_napps;

static int find_exe(const WCHAR *name, WCHAR *out)
{
    return SearchPathW(NULL, name, L".exe", MAX_PATH, out, NULL) > 0;
}

static HICON icon_of(const WCHAR *path)
{
    SHFILEINFOW sfi;
    memset(&sfi, 0, sizeof(sfi));
    if (SHGetFileInfoW(path, 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) return sfi.hIcon;
    return LoadIconW(NULL, IDI_APPLICATION);
}

static void add_app(const WCHAR *name, const WCHAR *path, int builtin)
{
    int i;
    if (g_napps >= MAXAPPS) return;
    for (i = 0; i < g_napps; i++) if (!_wcsicmp(g_apps[i].name, name)) return;
    wcsncpy(g_apps[g_napps].name, name, 95);
    wcsncpy(g_apps[g_napps].path, path, MAX_PATH - 1);
    g_apps[g_napps].builtin = builtin;
    g_apps[g_napps].icon = icon_of(path);
    g_apps[g_napps].letter = 0;
    g_napps++;
}

static void scan_programs(const WCHAR *dir, int depth)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    _snwprintf(pat, MAX_PATH, L"%s\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        WCHAR full[MAX_PATH];
        if (fd.cFileName[0] == L'.') continue;
        _snwprintf(full, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 3) scan_programs(full, depth + 1); }
        else
        {
            size_t n = wcslen(fd.cFileName);
            if (n > 4 && !_wcsicmp(fd.cFileName + n - 4, L".lnk"))
            {
                WCHAR nm[96];
                wcsncpy(nm, fd.cFileName, 95); nm[95] = 0;
                nm[wcslen(nm) - 4] = 0;
                add_app(nm, full, 0);
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static int app_cmp(const void *a, const void *b) { return _wcsicmp(((const App *)a)->name, ((const App *)b)->name); }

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
    int i;

    for (i = 0; i < (int)(sizeof(bi) / sizeof(bi[0])); i++)
        if (find_exe(bi[i][1], p)) add_app(bi[i][0], p, 1);
    /* ModernUI settings app, if its folder is known */
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Wine\\ModernUI\\Panel", 0, KEY_READ, &k))
    {
        DWORD sz = sizeof(pd), type;
        if (!RegQueryValueExW(k, L"PackageDir", NULL, &type, (BYTE *)pd, &sz) && type == REG_SZ)
        {
            _snwprintf(p, MAX_PATH, L"%s\\ModernUI_x64.exe", pd);
            if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) add_app(L"ModernUI Settings", p, 1);
        }
        RegCloseKey(k);
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_COMMON_PROGRAMS, NULL, 0, p))) scan_programs(p, 0);
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, p))) scan_programs(p, 0);
    qsort(g_apps, g_napps, sizeof(App), app_cmp);
    for (i = 0; i < g_napps; i++)
    {
        WCHAR c = towupper(g_apps[i].name[0]);
        g_apps[i].letter = (c >= L'A' && c <= L'Z') ? c : L'#';
    }
}

static void run_path(const WCHAR *path)
{
    ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
}

/* =============================================================== desktop icons */
typedef struct { WCHAR name[80]; WCHAR path[MAX_PATH]; HICON icon; } DeskIcon;
static DeskIcon g_di[MAXDESK];
static int g_ndi, g_disel = -1;

static void load_desktop_icons(void)
{
    WCHAR dir[MAX_PATH], pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, dir))) return;
    _snwprintf(pat, MAX_PATH, L"%s\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        size_t n;
        if (fd.cFileName[0] == L'.' || g_ndi >= MAXDESK) continue;
        _snwprintf(g_di[g_ndi].path, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        wcsncpy(g_di[g_ndi].name, fd.cFileName, 79);
        n = wcslen(g_di[g_ndi].name);
        if (n > 4 && !_wcsicmp(g_di[g_ndi].name + n - 4, L".lnk")) g_di[g_ndi].name[n - 4] = 0;
        g_di[g_ndi].icon = icon_of(g_di[g_ndi].path);
        g_ndi++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void desk_icon_rect(int i, RECT *r)
{
    int rows = max(1, (SH - TB_H - 24) / 96), col = i / rows, row = i % rows;
    r->left = 12 + col * 84; r->top = 12 + row * 96; r->right = r->left + 80; r->bottom = r->top + 92;
}

static void desk_paint(HDC dc)
{
    int i;
    BitBlt(dc, 0, 0, SW, SH, g_wall.dc, 0, 0, SRCCOPY);
    for (i = 0; i < g_ndi; i++)
    {
        RECT r, t;
        desk_icon_rect(i, &r);
        if (i == g_disel)
        {   /* translucent selection box painted straight onto the wallpaper copy */
            HDC m = CreateCompatibleDC(dc);
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 90, 0 };
            HBITMAP b = CreateCompatibleBitmap(dc, r.right - r.left, r.bottom - r.top), ob;
            HBRUSH br = CreateSolidBrush(g_accent);
            RECT z = { 0, 0, r.right - r.left, r.bottom - r.top };
            ob = (HBITMAP)SelectObject(m, b);
            FillRect(m, &z, br);
            AlphaBlend(dc, r.left, r.top, z.right, z.bottom, m, 0, 0, z.right, z.bottom, bf);
            SelectObject(m, ob); DeleteObject(b); DeleteObject(br); DeleteDC(m);
        }
        DrawIconEx(dc, r.left + 20, r.top + 8, g_di[i].icon, 40, 40, 0, NULL, DI_NORMAL);
        t.left = r.left + 2; t.right = r.right - 2; t.top = r.top + 54; t.bottom = r.bottom;
        { RECT s = t; OffsetRect(&s, 1, 1); txt(dc, g_di[i].name, &s, fSm, RGB(0, 0, 0), DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS); }
        txt(dc, g_di[i].name, &t, fSm, RGB(255, 255, 255), DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    }
}

static LRESULT CALLBACK desk_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        desk_paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    {
        int i, hit = -1;
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        for (i = 0; i < g_ndi; i++) { RECT r; desk_icon_rect(i, &r); if (PtInRect(&r, pt)) hit = i; }
        if (m == WM_LBUTTONDBLCLK && hit >= 0) run_path(g_di[hit].path);
        if (hit != g_disel) { g_disel = hit; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* =============================================================== window list for the taskbar */
typedef struct { HWND hwnd; WCHAR title[100]; HICON icon; } TWin;
static TWin g_win[MAXWIN];
static int g_nwin;
static HWND g_minimized[MAXWIN];
static int g_nmin;

static HICON wnd_icon(HWND h)
{
    DWORD_PTR r = 0;
    HICON ic = NULL;
    if (SendMessageTimeoutW(h, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 80, &r) && r) ic = (HICON)r;
    if (!ic && SendMessageTimeoutW(h, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 80, &r) && r) ic = (HICON)r;
    if (!ic) ic = (HICON)GetClassLongPtrW(h, GCLP_HICON);
    if (!ic) ic = (HICON)GetClassLongPtrW(h, GCLP_HICONSM);
    if (!ic) ic = LoadIconW(NULL, IDI_APPLICATION);
    return ic;
}

static BOOL CALLBACK enum_cb(HWND h, LPARAM lp)
{
    WCHAR cls[64], title[100];
    LONG ex;
    if (g_nwin >= MAXWIN || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return TRUE;
    if (!GetWindowTextW(h, title, 100)) return TRUE;
    if (!GetClassNameW(h, cls, 64)) return TRUE;
    if (!wcsncmp(cls, L"Shell10_", 8) || !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return TRUE;
    g_win[g_nwin].hwnd = h;
    wcsncpy(g_win[g_nwin].title, title, 99);
    g_win[g_nwin].icon = wnd_icon(h);
    g_nwin++;
    return TRUE;
}

static int windows_changed(void)
{
    TWin old[MAXWIN];
    int on = g_nwin, i, changed;
    memcpy(old, g_win, sizeof(old));
    g_nwin = 0;
    EnumWindows(enum_cb, 0);
    changed = on != g_nwin;
    for (i = 0; !changed && i < g_nwin; i++) if (old[i].hwnd != g_win[i].hwnd || wcscmp(old[i].title, g_win[i].title)) changed = 1;
    return changed;
}

static void activate_window(HWND h)
{
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

static void show_desktop(void)
{
    int i;
    if (g_nmin)
    {
        for (i = 0; i < g_nmin; i++) if (IsWindow(g_minimized[i])) ShowWindow(g_minimized[i], SW_RESTORE);
        g_nmin = 0;
        return;
    }
    for (i = 0; i < g_nwin; i++)
        if (!IsIconic(g_win[i].hwnd) && g_nmin < MAXWIN) { ShowWindow(g_win[i].hwnd, SW_MINIMIZE); g_minimized[g_nmin++] = g_win[i].hwnd; }
}

/* =============================================================== taskbar */
enum { K_NONE, K_START, K_SEARCH, K_TASKVIEW, K_APP, K_CHEV, K_NET, K_VOL, K_CLOCK, K_NOTIFY, K_SHOWDESK };
typedef struct { RECT r; int kind, idx; } Hit;

static Surf g_tbBg, g_tbBuf;
static Hit g_tbHits[64];
static int g_ntbHits, g_tbHot = -1, g_tbDown = -1;
static int g_startOpen;
static DWORD g_lastHide;
static WCHAR g_query[128];

static void make_taskbar_bg(void)
{
    Surf cap;
    GlassP gp;
    int y;
    surf_free(&g_tbBg);
    surf_init(&g_tbBg, SW, TB_H);
    surf_init(&cap, SW, TB_H);
    memcpy(cap.px, g_wall.px + (size_t)(SH - TB_H) * SW, (size_t)SW * TB_H * 4);
    surf_blur(&cap, 14, 3);
    surf_saturate(&cap, 150, 0);
    gp.corner = 0; gp.lens = 0; gp.tint = RGB(14, 16, 22); gp.tint_a = 200; gp.sheen_a = 16; gp.rim_a = 0; gp.dispersion = 6;
    glass_render(&g_tbBg, &cap, &gp);
    /* thin bright line along the top edge: the glass rim */
    for (y = 0; y < 1; y++)
    {
        int x;
        for (x = 0; x < SW; x++) g_tbBg.px[(size_t)y * SW + x] = mix(g_tbBg.px[(size_t)y * SW + x], 0xFFFFFF, 46);
    }
    surf_free(&cap);
}

static void tb_add(RECT r, int kind, int idx)
{
    if (g_ntbHits < 64) { g_tbHits[g_ntbHits].r = r; g_tbHits[g_ntbHits].kind = kind; g_tbHits[g_ntbHits].idx = idx; g_ntbHits++; }
}

static void tb_paint(HDC out)
{
    Surf *s = &g_tbBuf;
    HDC dc = s->dc;
    COLORREF white = RGB(255, 255, 255);
    int i, x, right = SW;
    RECT r;
    WCHAR tm[40], dt[40];
    HWND fg = GetForegroundWindow();

    surf_copy(s, &g_tbBg);
    g_ntbHits = 0;

    /* ---- right side (tray) ---- */
    r.left = right - 6; r.right = right; r.top = 0; r.bottom = TB_H; tb_add(r, K_SHOWDESK, 0); right -= 6;
    r.left = right - 40; r.right = right; tb_add(r, K_NOTIFY, 0); right -= 40;
    r.left = right - 84; r.right = right; tb_add(r, K_CLOCK, 0); right -= 84;
    r.left = right - 30; r.right = right; tb_add(r, K_VOL, 0); right -= 30;
    r.left = right - 30; r.right = right; tb_add(r, K_NET, 0); right -= 30;
    r.left = right - 28; r.right = right; tb_add(r, K_CHEV, 0); right -= 28;

    /* ---- left side ---- */
    r.left = 0; r.top = 0; r.right = 48; r.bottom = TB_H; tb_add(r, K_START, 0);
    r.left = 48; r.right = 48 + 280; tb_add(r, K_SEARCH, 0);
    r.left = 328; r.right = 328 + 44; tb_add(r, K_TASKVIEW, 0);
    x = 372;
    for (i = 0; i < g_nwin && x + 48 <= right; i++)
    {
        r.left = x; r.right = x + 48; tb_add(r, K_APP, i);
        x += 48;
    }

    /* ---- hover / pressed backgrounds ---- */
    for (i = 0; i < g_ntbHits; i++)
    {
        int kind = g_tbHits[i].kind;
        if (kind == K_SEARCH) continue;
        if (i == g_tbHot || (kind == K_START && g_startOpen))
            blend_rect(s, g_tbHits[i].r, white, i == g_tbDown ? 60 : (kind == K_START && g_startOpen ? 52 : 30));
    }

    /* ---- start button ---- */
    glyph_logo(dc, 24, 20, (g_tbHot >= 0 && g_tbHits[g_tbHot].kind == K_START) || g_startOpen ? g_accent : white);

    /* ---- search box ---- */
    r.left = 48; r.top = 0; r.right = 328; r.bottom = TB_H;
    blend_rect(s, r, RGB(235, 235, 235), g_startOpen ? 244 : 232);
    glyph_search(dc, 70, 20, RGB(40, 40, 40));
    { RECT t = { 90, 0, 322, TB_H };
      if (g_query[0]) txt(dc, g_query, &t, fUI, RGB(20, 20, 20), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      else txt(dc, L"Type here to search", &t, fUI, RGB(90, 90, 90), DT_LEFT | DT_VCENTER | DT_SINGLELINE); }

    glyph_taskview(dc, 350, 20, white);

    /* ---- running apps ---- */
    for (i = 0; i < g_ntbHits; i++)
        if (g_tbHits[i].kind == K_APP)
        {
            int k = g_tbHits[i].idx, cx = (g_tbHits[i].r.left + g_tbHits[i].r.right) / 2;
            int active = g_win[k].hwnd == fg || GetAncestor(fg, GA_ROOT) == g_win[k].hwnd;
            RECT ul = { g_tbHits[i].r.left + (active ? 4 : 12), TB_H - 3, g_tbHits[i].r.right - (active ? 4 : 12), TB_H - 1 };
            if (active) blend_rect(s, g_tbHits[i].r, white, 26);
            DrawIconEx(dc, cx - 12, 8, g_win[k].icon, 24, 24, 0, NULL, DI_NORMAL);
            blend_rect(s, ul, active ? g_accent : RGB(170, 170, 170), 255);
        }

    /* ---- tray ---- */
    for (i = 0; i < g_ntbHits; i++)
    {
        int cx = (g_tbHits[i].r.left + g_tbHits[i].r.right) / 2;
        switch (g_tbHits[i].kind)
        {
        case K_CHEV:   glyph_chevron(dc, cx, 20, white); break;
        case K_NET:    glyph_network(dc, cx, 19, white); break;
        case K_VOL:    glyph_speaker(dc, cx, 20, white); break;
        case K_NOTIFY: glyph_notify(dc, cx, 19, white); break;
        case K_CLOCK:
        {
            RECT t = g_tbHits[i].r;
            GetTimeFormatW(LOCALE_USER_DEFAULT, TIME_NOSECONDS, NULL, NULL, tm, 40);
            GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, NULL, NULL, dt, 40);
            t.top = 4; t.bottom = 20; t.right -= 8;
            txt(dc, tm, &t, fSm, white, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            t.top = 20; t.bottom = 38;
            txt(dc, dt, &t, fSm, white, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case K_SHOWDESK:
        {
            RECT l = g_tbHits[i].r; l.right = l.left + 1;
            blend_rect(s, l, white, 90);
            break;
        }
        }
    }
    BitBlt(out, 0, 0, SW, TB_H, dc, 0, 0, SRCCOPY);
}

static int tb_hit(int x, int y)
{
    int i;
    POINT p = { x, y };
    for (i = g_ntbHits - 1; i >= 0; i--) if (PtInRect(&g_tbHits[i].r, p)) return i;
    return -1;
}

static void start_show(void);
static void start_hide(void);

static void task_view_menu(void)
{
    HMENU m = CreatePopupMenu();
    int i, cmd;
    POINT pt = { 330, SH - TB_H };
    if (!g_nwin) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"No open windows");
    for (i = 0; i < g_nwin; i++) AppendMenuW(m, MF_STRING, 1000 + i, g_win[i].title);
    cmd = TrackPopupMenu(m, TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RETURNCMD, pt.x, pt.y, 0, g_tb, NULL);
    DestroyMenu(m);
    if (cmd >= 1000 && cmd < 1000 + g_nwin) activate_window(g_win[cmd - 1000].hwnd);
}

static LRESULT CALLBACK tb_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        tb_paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) { if (windows_changed()) InvalidateRect(h, NULL, FALSE); }
        else if (wp == 2) InvalidateRect(h, NULL, FALSE);            /* clock + active window */
        return 0;
    case WM_MOUSEMOVE:
    {
        int hot = tb_hit((short)LOWORD(lp), (short)HIWORD(lp));
        TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE, h, 0 };
        TrackMouseEvent(&te);
        if (hot != g_tbHot) { g_tbHot = hot; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tbHot = -1; g_tbDown = -1; InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        g_tbDown = tb_hit((short)LOWORD(lp), (short)HIWORD(lp));
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
    {
        int i = tb_hit((short)LOWORD(lp), (short)HIWORD(lp)), down = g_tbDown;
        g_tbDown = -1;
        InvalidateRect(h, NULL, FALSE);
        if (i < 0 || i != down) return 0;
        switch (g_tbHits[i].kind)
        {
        case K_START:
        case K_SEARCH:
            if (g_startOpen) { if (g_tbHits[i].kind == K_START) start_hide(); }
            else if (GetTickCount() - g_lastHide > 250) start_show();
            break;
        case K_TASKVIEW: task_view_menu(); break;
        case K_APP:
        {
            HWND w = g_win[g_tbHits[i].idx].hwnd;
            if (w == GetForegroundWindow() && !IsIconic(w)) ShowWindow(w, SW_MINIMIZE); else activate_window(w);
            break;
        }
        case K_SHOWDESK: show_desktop(); break;
        case K_CLOCK: WinExec("control.exe timedate.cpl", SW_SHOWNORMAL); break;
        }
        return 0;
    }
    case WM_RBUTTONUP:
    {
        int i = tb_hit((short)LOWORD(lp), (short)HIWORD(lp));
        if (i >= 0 && g_tbHits[i].kind == K_APP)
        {
            HMENU mn = CreatePopupMenu();
            POINT pt;
            int cmd;
            AppendMenuW(mn, MF_STRING, 1, L"Close window");
            GetCursorPos(&pt);
            cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_BOTTOMALIGN, pt.x, pt.y, 0, h, NULL);
            DestroyMenu(mn);
            if (cmd == 1) PostMessageW(g_win[g_tbHits[i].idx].hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* =============================================================== start panel */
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
static int g_nstHits, g_stHot = -1, g_scroll, g_railOpen, g_powerOpen, g_listTotal;

static void sh_add(RECT r, int kind, int idx)
{
    if (g_nstHits < MAXHITS) { g_stHits[g_nstHits].r = r; g_stHits[g_nstHits].kind = kind; g_stHits[g_nstHits].idx = idx; g_nstHits++; }
}

static int find_app(const WCHAR *name)
{
    int i;
    for (i = 0; i < g_napps; i++) if (!_wcsicmp(g_apps[i].name, name)) return i;
    return -1;
}

static int query_matches(int *out)
{
    int n = 0, i, pass;
    WCHAR q[128];
    size_t ql;
    wcsncpy(q, g_query, 127); q[127] = 0;
    _wcslwr(q);
    ql = wcslen(q);
    if (!ql) return 0;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < g_napps; i++)
        {
            WCHAR nm[96];
            int dup = 0, k;
            wcsncpy(nm, g_apps[i].name, 95); nm[95] = 0;
            _wcslwr(nm);
            for (k = 0; k < n; k++) if (out[k] == i) dup = 1;
            if (dup) continue;
            if (pass == 0 ? !wcsncmp(nm, q, ql) : wcsstr(nm, q) != NULL) out[n++] = i;
        }
    return n;
}

static void do_run_query(void)
{
    WCHAR cmd[128];
    wcsncpy(cmd, g_query, 127); cmd[127] = 0;
    if (cmd[0]) ShellExecuteW(NULL, L"open", cmd, NULL, NULL, SW_SHOWNORMAL);
}

static void start_hide(void)
{
    if (!g_startOpen) return;
    ShowWindow(g_start, SW_HIDE);
    g_startOpen = 0;
    g_lastHide = GetTickCount();
    g_query[0] = 0;
    InvalidateRect(g_tb, NULL, FALSE);
}

static void start_show(void)
{
    int w = START_W, h = min(START_H, SH - TB_H - 8), x = 0, y = SH - TB_H - h;
    Surf cap;
    GlassP gp;
    HDC sd;
    HRGN rg;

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
    InvalidateRect(g_tb, NULL, FALSE);
}

static void draw_tile(Surf *s, RECT r, int appidx, int colidx, int hot)
{
    RECT t;
    COLORREF c = g_tilecol[colidx % 8];
    blend_rect(s, r, c, 215);
    if (hot) { gbox(s->dc, r, RGB(255, 255, 255), 2); }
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
    int searching = g_query[0] != 0;
    int hot = g_stHot;
    Hit oldh[1];
    (void)oldh;

    surf_copy(s, &g_stBg);
    g_nstHits = 0;

    if (!searching)
    {
        /* ---------------- app list (alphabetical groups) ---------------- */
        int total = 8, prev = 0;
        for (i = 0; i < g_napps; i++) { if (g_apps[i].letter != prev) { total += 32; prev = g_apps[i].letter; } total += 40; }
        g_listTotal = total;
        { int mx = max(0, total - (h - 8)); if (g_scroll > mx) g_scroll = mx; if (g_scroll < 0) g_scroll = 0; }
        y = 8 - g_scroll; prev = 0;
        for (i = 0; i < g_napps; i++)
        {
            if (g_apps[i].letter != prev)
            {
                prev = g_apps[i].letter;
                if (y + 32 > 0 && y < h)
                {
                    WCHAR hd[2] = { (WCHAR)prev, 0 };
                    r.left = lx + 16; r.right = lx + LIST_W; r.top = y; r.bottom = y + 32;
                    txt(dc, hd, &r, fBold, g_accent == 0 ? white : cmix(g_accent, white, 55), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                y += 32;
            }
            if (y + 40 > 0 && y < h)
            {
                int hi;
                r.left = lx; r.right = lx + LIST_W; r.top = y; r.bottom = y + 40;
                hi = (g_nstHits == hot);
                sh_add(r, S_APP, i);
                if (hi) blend_rect(s, r, white, 34);
                DrawIconEx(dc, lx + 12, y + 8, g_apps[i].icon, 24, 24, 0, NULL, DI_NORMAL);
                r.left = lx + 48; r.right -= 8;
                txt(dc, g_apps[i].name, &r, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
            y += 40;
        }

        /* ---------------- tiles ---------------- */
        {
            int group = -1, col = 0, ty = 20;
            static const WCHAR *gname[] = { L"Productivity", L"Tools and settings" };
            int ti, colidx = 0;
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
        /* ---------------- search results ---------------- */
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
        _snwprintf(run, 160, L"Run \"%s\"", g_query);
        r.left += 16; r.right -= 8;
        txt(dc, run, &r, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        /* preview of the best match on the right */
        if (nm)
        {
            RECT pr = { tx, 90, w - 16, h - 90 };
            blend_rect(s, pr, RGB(255, 255, 255), 22);
            DrawIconEx(dc, (pr.left + pr.right) / 2 - 32, pr.top + 50, g_apps[mi[0]].icon, 64, 64, 0, NULL, DI_NORMAL);
            r.left = pr.left; r.right = pr.right; r.top = pr.top + 130; r.bottom = r.top + 36;
            txt(dc, g_apps[mi[0]].name, &r, fHead, white, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            r.top += 38; r.bottom = r.top + 22;
            txt(dc, L"App", &r, fSm, dim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            r.left = pr.left + 20; r.right = pr.right - 20; r.top += 60; r.bottom = r.top + 44;
            sh_add(r, S_RESULT, mi[0]);
            if (g_nstHits - 1 == hot) blend_rect(s, r, white, 40); else blend_rect(s, r, white, 20);
            txt(dc, L"Open", &r, fBold, white, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    /* ---------------- rail (left strip) ---------------- */
    {
        int rw = g_railOpen ? 256 : RAIL_W, ix = RAIL_W / 2;
        static const WCHAR *lbl[] = { L"", L"User", L"Documents", L"Pictures", L"Settings", L"Power" };
        int kinds[6] = { S_MENU, S_USER, S_DOCS, S_PICS, S_SET, S_POWER };
        RECT rail = { 0, 0, rw, h };
        if (g_railOpen) blend_rect(s, rail, RGB(8, 10, 16), 170);
        else blend_rect(s, rail, RGB(8, 10, 16), 70);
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
                RECT t = { RAIL_W + 8, top, rw - 8, top + 48 };
                txt(dc, lbl[i], &t, fUI, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }
        if (g_railOpen)
        {
            RECT t = { RAIL_W + 8, 0, rw - 8, 48 };
            txt(dc, L"START", &t, fBold, white, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    /* ---------------- power flyout ---------------- */
    if (g_powerOpen)
    {
        static const WCHAR *pn[] = { L"Sleep", L"Shut down", L"Restart" };
        RECT fl = { RAIL_W + 6, h - 8 - 3 * 40 - 8, RAIL_W + 6 + 190, h - 8 };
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

static void start_click(int hi)
{
    Hit *hh;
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
        start_hide();
        if (ai >= 0) run_path(g_apps[ai].path);
        break;
    }
    case S_PWR_OPT:
        start_hide();
        if (hh->idx == 1) ExitWindowsEx(EWX_SHUTDOWN | EWX_FORCEIFHUNG, 0);
        else if (hh->idx == 2) ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG, 0);
        break;
    case S_APP: case S_TILE: case S_RESULT:
    { WCHAR path[MAX_PATH]; wcsncpy(path, g_apps[hh->idx].path, MAX_PATH - 1); path[MAX_PATH - 1] = 0; start_hide(); run_path(path); break; }
    case S_RUN: { WCHAR c[128]; wcsncpy(c, g_query, 127); c[127] = 0; start_hide(); if (c[0]) ShellExecuteW(NULL, L"open", c, NULL, NULL, SW_SHOWNORMAL); break; }
    }
}

static int st_hit(int x, int y)
{
    int i;
    POINT p = { x, y };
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
        size_t n = wcslen(g_query);
        if (wp == 27) { start_hide(); return 0; }
        if (wp == 8) { if (n) g_query[n - 1] = 0; }
        else if (wp == 13)
        {
            int mi[MAXAPPS], nm = query_matches(mi);
            if (nm) { WCHAR path[MAX_PATH]; wcsncpy(path, g_apps[mi[0]].path, MAX_PATH - 1); path[MAX_PATH - 1] = 0; start_hide(); run_path(path); }
            else if (n) { WCHAR c[128]; wcsncpy(c, g_query, 127); c[127] = 0; start_hide(); ShellExecuteW(NULL, L"open", c, NULL, NULL, SW_SHOWNORMAL); }
            return 0;
        }
        else if (wp >= 32 && n < 120) { g_query[n] = (WCHAR)wp; g_query[n + 1] = 0; g_scroll = 0; }
        InvalidateRect(h, NULL, FALSE);
        InvalidateRect(g_tb, NULL, FALSE);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) start_hide();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
