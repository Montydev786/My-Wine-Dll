/*
 * ModernUI - settings panel + installer for Winlator (runs inside Wine).
 * Custom-drawn flat UI with live preview, OS themes (Windows 11 / Windows 7 / Ubuntu / FlowOS / Mint),
 * editable colours, .wtmx theme files, test window, installer with verify / retry / restore.
 * The OS themes are original approximations of each design language (no vendor assets).
 * LGPL 2.1 or later.
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

#define KEY_MODERN L"Software\\Wine\\ModernUI"
#define MAX_TARGETS 160
#define CLS L"MUICtl"
#define AUTO_COL 0xFFFFFFFFu

enum { T_LABEL, T_SWITCH, T_CHOICE, T_SWATCH, T_SLIDER, T_BUTTON, T_NAV, T_PREVIEW };
enum { PG_LOOK, PG_OS, PG_ELEM, PG_SIZE, PG_FILES, PG_LOG, PG_COUNT };
enum {
    ID_NAV = 100, ID_THEME, ID_SWATCH, ID_HEX, ID_AUTOTEXT, ID_DARKFROM, ID_LIGHTFROM, ID_SEGOE,
    ID_CAPBTN, ID_MODBTN, ID_EDGES, ID_SCROLL, ID_MENUS, ID_CTRLS, ID_TEST,
    ID_CAPH, ID_CAPW, ID_BORDER, ID_SCRW,
    ID_OSTHEME, ID_GRAD, ID_CAPSTYLE, ID_RADIUS, ID_SAVETHEME, ID_LOADTHEME,
    ID_H_TA, ID_H_TI, ID_H_XA, ID_H_XI, ID_H_GA, ID_H_GI, ID_H_FACE, ID_H_WIN,
    ID_C_COMDLG, ID_C_COMCTL, ID_C_USER32, ID_C_WIN32U, ID_EXTRA, ID_INSTALL, ID_RESTORE, ID_VERIFY,
    ID_APPLY, ID_RESET, ID_PREVIEW, ID_LOG
};

typedef struct { int type, val, min, max, pressed, primary; } Ctl;
typedef struct { WCHAR src[MAX_PATH]; WCHAR dst[MAX_PATH]; int done; } Target;

/* ------------------------------------------------------------ state */
static HINSTANCE g_inst;
static HWND g_hwnd, g_log, g_hex, g_extra, g_status;
static HWND g_page[PG_COUNT][32];
static int g_pagen[PG_COUNT], g_curpage = PG_LOOK;
static HWND g_apply, g_reset, g_preview, g_autoLbl[2], g_hexe[8];
static HFONT f_norm, f_bold, f_head, f_small;
static HBRUSH g_bgBrush, g_fieldBrush;
static WCHAR g_dir[MAX_PATH], g_logfile[MAX_PATH];
static Target g_t[MAX_TARGETS];
static int g_nt, g_loading;

static const WCHAR *accent_names[] = { L"Blue", L"Purple", L"Green", L"Teal", L"Orange", L"Red", L"Pink", L"Gray" };
static const COLORREF accent_rgb[] = {
    RGB(0,120,212), RGB(135,100,184), RGB(16,137,62), RGB(0,153,188),
    RGB(247,99,12), RGB(209,52,56), RGB(227,0,140), RGB(105,121,126) };
static const WCHAR *os_names[] = { L"Windows 11", L"Windows 7", L"Ubuntu", L"FlowOS", L"Linux Mint" };

typedef struct {
    int os;
    int theme, accent, use_custom;
    COLORREF custom;
    int auto_text, dark_from, light_from, segoe;
    int cap_btn, mod_btn, edges, scroll, menus, ctrls;
    int cap_h, cap_w, border, scr_w;
    COLORREF title_a, title_i, ttxt_a, ttxt_i, grad_a, grad_i, face, win, wtxt, menu, mtxt, hi, hitxt;
    int grad_on, cap_style, radius;
    COLORREF close_col, hover_col, fill_col;   /* hover_col / fill_col may be AUTO_COL */
} Cfg;
static Cfg g;

static struct { COLORREF bg, card, text, sub, border, accent, accent_text, field; int dark; } P;

/* ---------------------------------------------------------- helpers */
static BOOL exists(const WCHAR *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static int lum(COLORREF c) { return (30 * GetRValue(c) + 59 * GetGValue(c) + 11 * GetBValue(c)) / 100; }
static COLORREF blend(COLORREF a, COLORREF b, int pct)
{
    return RGB((GetRValue(a) * (100 - pct) + GetRValue(b) * pct) / 100,
               (GetGValue(a) * (100 - pct) + GetGValue(b) * pct) / 100,
               (GetBValue(a) * (100 - pct) + GetBValue(b) * pct) / 100);
}
static COLORREF text_on(COLORREF bg) { return lum(bg) < 140 ? RGB(255,255,255) : RGB(26,26,26); }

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
    if (g_log)
    {
        len = GetWindowTextLengthW(g_log);
        SendMessageW(g_log, EM_SETSEL, len, len);
        SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)full);
        SendMessageW(g_log, WM_VSCROLL, SB_BOTTOM, 0);
    }
    fp = _wfopen(g_logfile, L"ab");
    if (fp) { fwrite(full, sizeof(WCHAR), wcslen(full), fp); fclose(fp); }
}


static int effective_dark(void)
{
    SYSTEMTIME st;
    if (g.theme == 0) return 0;
    if (g.theme == 1) return 1;
    GetLocalTime(&st);
    if (g.dark_from == g.light_from) return 0;
    if (g.dark_from > g.light_from) return st.wHour >= g.dark_from || st.wHour < g.light_from;
    return st.wHour >= g.dark_from && st.wHour < g.light_from;
}

static COLORREF cur_accent(void)
{
    return g.use_custom ? g.custom : accent_rgb[g.accent < 0 || g.accent > 7 ? 0 : g.accent];
}


/* ------------------------------------------------------- theme presets */
static void fill_win11(void)
{
    int dark = effective_dark(), a = g.auto_text;
    COLORREF def = dark ? RGB(255,255,255) : RGB(0,0,0);
    g.title_a = dark ? RGB(32,32,32) : RGB(243,243,243);
    g.title_i = dark ? RGB(43,43,43) : RGB(250,250,250);
    g.face    = dark ? RGB(43,43,43) : RGB(240,240,240);
    g.win     = dark ? RGB(32,32,32) : RGB(255,255,255);
    g.menu    = dark ? RGB(43,43,43) : RGB(252,252,252);
    g.ttxt_a  = a ? text_on(g.title_a) : def;
    g.ttxt_i  = blend(g.title_i, g.ttxt_a, 55);
    g.wtxt    = a ? text_on(g.win) : def;
    g.mtxt    = a ? text_on(g.menu) : def;
    g.hi      = cur_accent();
    g.hitxt   = a ? text_on(g.hi) : RGB(255,255,255);
    g.grad_on = 0; g.grad_a = g.title_a; g.grad_i = g.title_i;
    g.cap_style = 0; g.radius = 7;
    g.close_col = RGB(196,43,28); g.hover_col = AUTO_COL; g.fill_col = AUTO_COL;
    g.cap_h = 32; g.cap_w = 46; g.border = 1; g.scr_w = 17;
    g.os = 0;
}

static void fill_preset(int os)
{
    if (os == 0) { fill_win11(); return; }
    g.os = os;
    g.hover_col = AUTO_COL; g.fill_col = AUTO_COL;
    switch (os)
    {
    case 1: /* Windows 7 / Aero-like: blue gradient, rectangular glass buttons, red close */
        g.title_a = RGB(176,201,230); g.grad_a = RGB(215,228,242);
        g.title_i = RGB(206,215,226); g.grad_i = RGB(232,237,243);
        g.ttxt_a = RGB(0,0,0); g.ttxt_i = RGB(110,110,110);
        g.face = RGB(240,240,240); g.win = RGB(255,255,255); g.wtxt = RGB(0,0,0);
        g.menu = RGB(240,240,240); g.mtxt = RGB(0,0,0);
        g.hi = RGB(51,153,255); g.hitxt = RGB(255,255,255);
        g.grad_on = 1; g.cap_style = 1; g.radius = 6; g.close_col = RGB(199,80,80);
        g.cap_h = 26; g.cap_w = 30; g.border = 3; g.scr_w = 17;
        break;
    case 2: /* Ubuntu / Yaru-like: dark grey bar, warm text, orange accent, round buttons */
        g.title_a = RGB(51,51,51); g.title_i = RGB(62,62,62); g.grad_a = g.title_a; g.grad_i = g.title_i;
        g.ttxt_a = RGB(223,219,210); g.ttxt_i = RGB(150,148,142);
        g.face = RGB(45,45,45); g.win = RGB(36,36,36); g.wtxt = RGB(255,255,255);
        g.menu = RGB(51,51,51); g.mtxt = RGB(255,255,255);
        g.hi = RGB(233,84,32); g.hitxt = RGB(255,255,255);
        g.grad_on = 0; g.cap_style = 2; g.radius = 8; g.close_col = RGB(233,84,32);
        g.cap_h = 36; g.cap_w = 34; g.border = 1; g.scr_w = 14;
        break;
    case 3: /* FlowOS (approximation): clean light, teal accent, rounded square buttons */
        g.title_a = RGB(236,242,247); g.title_i = RGB(245,248,250); g.grad_a = g.title_a; g.grad_i = g.title_i;
        g.ttxt_a = RGB(32,45,60); g.ttxt_i = RGB(130,140,152);
        g.face = RGB(244,247,250); g.win = RGB(255,255,255); g.wtxt = RGB(32,45,60);
        g.menu = RGB(255,255,255); g.mtxt = RGB(32,45,60);
        g.hi = RGB(0,150,136); g.hitxt = RGB(255,255,255);
        g.grad_on = 0; g.cap_style = 3; g.radius = 12; g.close_col = RGB(229,57,53);
        g.cap_h = 34; g.cap_w = 40; g.border = 1; g.scr_w = 15;
        break;
    default: /* Linux Mint (Mint-Y like): light grey bar, green accent, round buttons */
        g.title_a = RGB(231,232,235); g.title_i = RGB(240,240,242); g.grad_a = g.title_a; g.grad_i = g.title_i;
        g.ttxt_a = RGB(51,51,51); g.ttxt_i = RGB(140,140,140);
        g.face = RGB(245,245,245); g.win = RGB(255,255,255); g.wtxt = RGB(40,40,40);
        g.menu = RGB(250,250,250); g.mtxt = RGB(40,40,40);
        g.hi = RGB(135,167,82); g.hitxt = RGB(255,255,255);
        g.grad_on = 0; g.cap_style = 2; g.radius = 6; g.close_col = RGB(218,70,63);
        g.cap_h = 32; g.cap_w = 30; g.border = 1; g.scr_w = 16;
        break;
    }
}

static void update_palette(void)
{
    P.dark = lum(g.win) < 128;
    P.accent = g.hi;
    P.accent_text = text_on(P.accent);
    P.bg     = P.dark ? RGB(32,32,32)    : RGB(243,243,243);
    P.card   = P.dark ? RGB(43,43,43)    : RGB(255,255,255);
    P.field  = P.dark ? RGB(50,50,50)    : RGB(255,255,255);
    P.text   = P.dark ? RGB(255,255,255) : RGB(26,26,26);
    P.sub    = P.dark ? RGB(170,170,170) : RGB(96,96,96);
    P.border = P.dark ? RGB(70,70,70)    : RGB(216,216,216);
    if (g_bgBrush) DeleteObject(g_bgBrush);
    if (g_fieldBrush) DeleteObject(g_fieldBrush);
    g_bgBrush = CreateSolidBrush(P.bg);
    g_fieldBrush = CreateSolidBrush(P.field);
}

/* ------------------------------------------------------ drawing kit */
static void rr(HDC dc, RECT r, int rad, COLORREF fill, COLORREF border, int use_border)
{
    HPEN pen = CreatePen(use_border ? PS_SOLID : PS_NULL, 1, border), op;
    HBRUSH br = CreateSolidBrush(fill), ob;
    op = SelectObject(dc, pen);
    ob = SelectObject(dc, br);
    RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, rad, rad);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(br); DeleteObject(pen);
}

static void circle(HDC dc, int cx, int cy, int rad, COLORREF fill, COLORREF border, int use_border)
{
    RECT r = { cx - rad, cy - rad, cx + rad, cy + rad };
    rr(dc, r, rad * 2, fill, border, use_border);
}

static void txt(HDC dc, const WCHAR *s, RECT *r, HFONT f, COLORREF c, UINT fmt)
{
    HFONT of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s, -1, r, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}

static void line(HDC dc, int x1, int y1, int x2, int y2, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, NULL);
    LineTo(dc, x2, y2);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void box(HDC dc, RECT r, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c), op = SelectObject(dc, pen);
    HBRUSH ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(pen);
}

static void fillc(HDC dc, RECT r, COLORREF c)
{
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}


/* caption button as drawn by win32u.so (style 0 flat, 1 aero rect, 2 circle, 3 rounded square) */
static void draw_cap_btn(HDC dc, RECT r, int kind /*0 min 1 max 2 close*/, int hot)
{
    int style = g.cap_style, w = r.right - r.left, h = r.bottom - r.top;
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, d, hs = 5;
    COLORREF bg = g.title_a, fg = text_on(bg), fill = 0, glyph;
    int paint = 0;
    RECT sh;

    if (g.ttxt_a) fg = g.ttxt_a;
    glyph = fg;
    if (style == 0)
    {
        if (hot) { fill = kind == 2 ? g.close_col : (g.hover_col != AUTO_COL ? g.hover_col : blend(bg, fg, 10)); paint = 1; }
    }
    else
    {
        fill = kind == 2 ? g.close_col : (g.fill_col != AUTO_COL ? g.fill_col : (style == 1 ? blend(bg, RGB(255,255,255), 35) : blend(bg, fg, 16)));
        if (hot) fill = kind == 2 ? blend(fill, RGB(255,255,255), 18) : (g.hover_col != AUTO_COL ? g.hover_col : blend(fill, fg, 14));
        paint = 1;
    }
    if (paint)
    {
        if (style == 2)      { d = min(min(w, h) - 4, 22); circle(dc, cx, cy, d / 2, fill, fill, 0); }
        else if (style == 3) { d = min(min(w, h) - 4, 22); sh.left = cx - d / 2; sh.right = cx + d / 2; sh.top = cy - d / 2; sh.bottom = cy + d / 2; rr(dc, sh, d / 3, fill, fill, 0); }
        else if (style == 1)
        {
            sh = r; sh.left += 1; sh.right -= 1; sh.top += 1; sh.bottom -= 1;
            rr(dc, sh, 6, fill, blend(bg, RGB(0,0,0), 45), 1);
            { RECT hl = { sh.left + 2, sh.top + 2, sh.right - 2, (sh.top + sh.bottom) / 2 }; fillc(dc, hl, blend(fill, RGB(255,255,255), 35)); }
        }
        else fillc(dc, r, fill);
        glyph = (kind == 2) ? RGB(255,255,255) : text_on(fill);
        if (style == 0 && kind != 2) glyph = fg;
    }
    if (style >= 2) hs = 4;
    if (kind == 0) line(dc, cx - hs, cy + 1, cx + hs + 1, cy + 1, glyph, 1);
    else if (kind == 1) { RECT sq = { cx - hs, cy - hs, cx + hs + 1, cy + hs + 1 }; box(dc, sq, glyph, 1); }
    else { line(dc, cx - hs, cy - hs, cx + hs + 1, cy + hs + 1, glyph, 1); line(dc, cx + hs, cy - hs, cx - hs - 1, cy + hs + 1, glyph, 1); }
}

/* mini window used by the live preview (follows the selected OS theme) */
static void paint_preview(HDC dc, RECT rc)
{
    COLORREF face = g.face, win = g.win, ft = g.wtxt, tt = g.ttxt_a;
    COLORREF edge = blend(face, ft, 30), acc = g.hi, acct = g.hitxt;
    int w = rc.right - rc.left, x0 = rc.left, y0 = rc.top, i, bwid = max(24, min(g.cap_w, 46)), ch = 30;
    RECT r, body, t;

    if (g.auto_text) { tt = text_on(g.title_a); ft = text_on(face); }
    rr(dc, rc, max(2, g.radius + 2), face, blend(face, ft, 22), 1);
    /* title bar (solid or gradient) */
    for (i = 0; i < w - 2; i++)
    {
        int pct = g.grad_on ? i * 100 / max(1, w - 3) : 0;
        r.left = x0 + 1 + i; r.right = r.left + 1; r.top = y0 + 1; r.bottom = y0 + ch;
        fillc(dc, r, blend(g.title_a, g.grad_a, pct));
    }
    t.left = x0 + 12; t.top = y0 + 1; t.right = x0 + w - 3 * bwid; t.bottom = y0 + ch;
    txt(dc, L"ModernUI preview", &t, f_small, tt, DT_VCENTER | DT_SINGLELINE | DT_LEFT);
    {
        RECT b;
        b.top = y0 + 3; b.bottom = y0 + ch - 3;
        b.right = x0 + w - 3; b.left = b.right - bwid; draw_cap_btn(dc, b, 2, 0);
        b.right = b.left; b.left = b.right - bwid; draw_cap_btn(dc, b, 1, 1);   /* middle button shown hovered */
        b.right = b.left; b.left = b.right - bwid; draw_cap_btn(dc, b, 0, 0);
    }
    body.left = x0 + 1; body.top = y0 + ch; body.right = x0 + w - 1; body.bottom = rc.bottom - 1;
    fillc(dc, body, face);
    r.left = x0 + 16; r.top = y0 + 42; r.right = x0 + w - 28; r.bottom = y0 + 62;
    txt(dc, L"Save changes to this file?", &r, f_bold, ft, DT_LEFT | DT_SINGLELINE);
    r.top += 22; r.bottom += 22;
    txt(dc, L"Buttons, boxes and menus update live.", &r, f_small, blend(face, ft, 65), DT_LEFT | DT_SINGLELINE);

    r.left = x0 + 16; r.top = y0 + 92; r.right = x0 + w - 28; r.bottom = y0 + 118;
    rr(dc, r, g.radius, win, edge, 1);
    line(dc, r.left + 3, r.bottom - 1, r.right - 3, r.bottom - 1, acc, 2);
    t = r; t.left += 8;
    txt(dc, L"Search...", &t, f_small, blend(win, g.wtxt, 50), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    r.top = y0 + 128; r.bottom = y0 + 154;
    rr(dc, r, g.radius, win, edge, 1);
    t = r; t.left += 8;
    txt(dc, L"Dropdown", &t, f_small, g.wtxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    { int cx = r.right - 14, cy = (r.top + r.bottom) / 2;
      line(dc, cx - 4, cy - 2, cx, cy + 2, g.wtxt, 1); line(dc, cx, cy + 2, cx + 4, cy - 2, g.wtxt, 1); }

    r.left = x0 + 16; r.top = y0 + 166; r.right = r.left + 16; r.bottom = r.top + 16;
    rr(dc, r, max(4, g.radius - 2), acc, acc, 1);
    line(dc, r.left + 4, r.top + 8, r.left + 7, r.top + 11, acct, 2); line(dc, r.left + 7, r.top + 11, r.left + 12, r.top + 5, acct, 2);
    t.left = r.right + 8; t.right = r.right + 100; t.top = r.top - 2; t.bottom = r.bottom + 2;
    txt(dc, L"Checked", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = x0 + 130; r.right = r.left + 16;
    rr(dc, r, max(4, g.radius - 2), win, blend(win, g.wtxt, 55), 1);
    t.left = r.right + 8; t.right = r.right + 100;
    txt(dc, L"Unchecked", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = x0 + 16; r.top = y0 + 192; r.right = r.left + 16; r.bottom = r.top + 16;
    circle(dc, r.left + 8, r.top + 8, 8, acc, acc, 1); circle(dc, r.left + 8, r.top + 8, 3, acct, acct, 0);
    t.left = r.right + 8; t.right = r.right + 100; t.top = r.top - 2; t.bottom = r.bottom + 2;
    txt(dc, L"Radio", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    r.left = x0 + 16; r.top = y0 + 224; r.right = x0 + w - 28; r.bottom = y0 + 230;
    rr(dc, r, 6, blend(face, ft, 15), blend(face, ft, 15), 0);
    r.right = r.left + (r.right - r.left) * 62 / 100;
    rr(dc, r, 6, acc, acc, 0);

    r.left = x0 + w - 28 - 78 * 2 - 8; r.top = y0 + 246; r.right = r.left + 78; r.bottom = r.top + 28;
    rr(dc, r, g.radius + 1, acc, acc, 1);
    txt(dc, L"Save", &r, f_small, acct, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    r.left = r.right + 8; r.right = r.left + 78;
    rr(dc, r, g.radius + 1, blend(face, RGB(255,255,255), lum(face) < 128 ? 8 : 70), blend(face, ft, 18), 1);
    txt(dc, L"Cancel", &r, f_small, ft, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    r.left = x0 + 16; r.top = y0 + 288; r.right = r.left + 150; r.bottom = r.top + 74;
    {
        COLORREF mb = g.menu, mt = g.auto_text ? text_on(mb) : g.mtxt;
        RECT it;
        rr(dc, r, g.radius + 1, mb, blend(mb, mt, 22), 1);
        for (i = 0; i < 3; i++)
        {
            it.left = r.left + 5; it.right = r.right - 5; it.top = r.top + 5 + i * 22; it.bottom = it.top + 20;
            if (i == 1) rr(dc, it, max(3, g.radius - 1), blend(mb, mt, 10), blend(mb, mt, 10), 0);
            it.left += 8;
            txt(dc, i == 0 ? L"Open" : (i == 1 ? L"Copy" : L"Delete"), &it, f_small, mt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    r.left = x0 + w - 24; r.top = y0 + 288; r.right = x0 + w - 12; r.bottom = r.top + 74;
    fillc(dc, r, blend(win, g.wtxt, lum(win) < 128 ? 8 : 5));
    { RECT th = { r.left + 2, r.top + 14, r.right - 2, r.top + 46 }; fillc(dc, th, blend(win, g.wtxt, lum(win) < 128 ? 30 : 27)); }
}

/* ------------------------------------------------------ custom control */
static void ctl_notify(HWND h, int code)
{
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static int nav_count = 6;
static const WCHAR *nav_names[] = { L"Appearance", L"OS themes", L"Elements", L"Sizes", L"Install files", L"Log" };

static void paint_ctl(HWND h, HDC dc, RECT rc, Ctl *c)
{
    WCHAR s[256];
    RECT r;
    int w = rc.right, hh = rc.bottom, i;

    GetWindowTextW(h, s, 256);
    fillc(dc, rc, c->type == T_NAV ? blend(P.bg, P.text, P.dark ? 4 : 3) : P.bg);

    switch (c->type)
    {
    case T_LABEL:
        r = rc;
        txt(dc, s, &r, c->val == 1 ? f_head : (c->val == 2 ? f_small : f_bold), c->val == 2 ? P.sub : P.text,
            DT_LEFT | DT_VCENTER | DT_WORDBREAK);
        break;
    case T_SWITCH:
    {
        RECT pill = { w - 46, (hh - 22) / 2, w - 2, (hh - 22) / 2 + 22 };
        r = rc; r.right = w - 56;
        txt(dc, s, &r, f_norm, P.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (c->val) { rr(dc, pill, 22, P.accent, P.accent, 1); circle(dc, pill.right - 12, pill.top + 11, 7, P.accent_text, P.accent_text, 0); }
        else        { rr(dc, pill, 22, P.bg, P.sub, 1);        circle(dc, pill.left + 11, pill.top + 11, 6, P.sub, P.sub, 0); }
        break;
    }
    case T_CHOICE:
    {
        const WCHAR *p0 = s, *p1;
        int n = 1, idx = 0, seg;
        for (i = 0; s[i]; i++) if (s[i] == L'|') n++;
        r = rc; r.left = 1; r.top = 1; r.right = w - 2; r.bottom = hh - 2;
        rr(dc, r, 8, P.field, P.border, 1);
        seg = (w - 4) / n;
        for (;;)
        {
            WCHAR tok[64];
            int len;
            RECT sr;
            p1 = wcschr(p0, L'|');
            len = p1 ? (int)(p1 - p0) : (int)wcslen(p0);
            if (len > 63) len = 63;
            wcsncpy(tok, p0, len); tok[len] = 0;
            sr.left = 3 + idx * seg; sr.top = 3; sr.right = 3 + (idx + 1) * seg - 1; sr.bottom = hh - 4;
            if (idx == c->val) { rr(dc, sr, 6, P.accent, P.accent, 1); txt(dc, tok, &sr, f_norm, P.accent_text, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
            else txt(dc, tok, &sr, f_norm, P.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            idx++;
            if (!p1) break;
            p0 = p1 + 1;
        }
        break;
    }
    case T_SWATCH:
        for (i = 0; i < 9; i++)
        {
            int cx = 16 + i * 34, cy = hh / 2;
            COLORREF col = i < 8 ? accent_rgb[i] : g.custom;
            circle(dc, cx, cy, 12, col, col, 0);
            if (i == 8) { line(dc, cx - 4, cy, cx + 4, cy, text_on(col), 2); line(dc, cx, cy - 4, cx, cy + 4, text_on(col), 2); }
            if ((i < 8 && !g.use_custom && g.accent == i) || (i == 8 && g.use_custom))
            {
                circle(dc, cx, cy, 15, P.bg, P.text, 1);
                circle(dc, cx, cy, 12, col, col, 0);
                if (i == 8) { line(dc, cx - 4, cy, cx + 4, cy, text_on(col), 2); line(dc, cx, cy - 4, cx, cy + 4, text_on(col), 2); }
            }
        }
        break;
    case T_SLIDER:
    {
        WCHAR v[16];
        int span = w - 8, pos;
        _snwprintf(v, 16, L"%d", c->val);
        r = rc; r.bottom = 22; r.right = w - 60;
        txt(dc, s, &r, f_norm, P.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        r = rc; r.bottom = 22; r.left = w - 58;
        txt(dc, v, &r, f_bold, P.sub, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        pos = 4 + (c->max > c->min ? (c->val - c->min) * span / (c->max - c->min) : 0);
        { RECT tr = { 4, 32, w - 4, 36 }; rr(dc, tr, 4, blend(P.bg, P.text, 20), P.border, 0); }
        { RECT tr = { 4, 32, pos, 36 }; rr(dc, tr, 4, P.accent, P.accent, 0); }
        circle(dc, pos, 34, 8, P.card, P.accent, 1);
        circle(dc, pos, 34, 4, P.accent, P.accent, 0);
        break;
    }
    case T_BUTTON:
    {
        COLORREF bgc = c->primary ? P.accent : P.card, fgc = c->primary ? P.accent_text : P.text;
        if (c->pressed) bgc = blend(bgc, P.dark ? RGB(255,255,255) : RGB(0,0,0), 14);
        r = rc; r.left = 1; r.top = 1; r.right = w - 2; r.bottom = hh - 2;
        rr(dc, r, 8, bgc, c->primary ? bgc : P.border, 1);
        txt(dc, s, &r, f_bold, fgc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        break;
    }
    case T_NAV:
    {
        RECT hdr = { 18, 14, w - 8, 52 };
        txt(dc, L"ModernUI", &hdr, f_head, P.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        for (i = 0; i < nav_count; i++)
        {
            RECT it = { 8, 66 + i * 44, w - 8, 66 + i * 44 + 38 };
            if (i == c->val)
            {
                rr(dc, it, 8, P.card, P.border, 1);
                { RECT bar = { 8, it.top + 9, 11, it.bottom - 9 }; rr(dc, bar, 3, P.accent, P.accent, 0); }
            }
            it.left += 18;
            txt(dc, nav_names[i], &it, i == c->val ? f_bold : f_norm, P.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        r.left = 18; r.right = w - 8; r.top = hh - 40; r.bottom = hh - 10;
        txt(dc, P.dark ? L"Dark theme active" : L"Light theme active", &r, f_small, P.sub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        break;
    }
    case T_PREVIEW:
        fillc(dc, rc, P.bg);
        r.left = 0; r.top = 0; r.right = w - 1; r.bottom = hh - 1;
        paint_preview(dc, r);
        break;
    }
}

static LRESULT CALLBACK ctl_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    Ctl *c = (Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m)
    {
    case WM_NCCREATE:
        c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*c));
        c->type = (int)(INT_PTR)((CREATESTRUCTW *)lp)->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)c);
        return DefWindowProcW(h, m, wp, lp);   /* stores the window text and sets up the frame */
    case WM_NCDESTROY:
        if (c) HeapFree(GetProcessHeap(), 0, c);
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps), mem;
        RECT rc;
        HBITMAP bmp, ob;
        GetClientRect(h, &rc);
        mem = CreateCompatibleDC(dc);
        bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        ob = SelectObject(mem, bmp);
        paint_ctl(h, mem, rc, c);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
    {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        RECT rc;
        GetClientRect(h, &rc);
        SetFocus(GetParent(h));
        if (c->type == T_SWITCH) { c->val = !c->val; InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300); }
        else if (c->type == T_CHOICE)
        {
            WCHAR s[256]; int n = 1, i;
            GetWindowTextW(h, s, 256);
            for (i = 0; s[i]; i++) if (s[i] == L'|') n++;
            c->val = min(n - 1, max(0, (x - 3) * n / max(1, rc.right - 4)));
            InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300);
        }
        else if (c->type == T_SWATCH)
        {
            int idx = (x - 16 + 17) / 34;
            if (idx >= 0 && idx <= 8)
            {
                if (idx < 8) { g.accent = idx; g.use_custom = 0; } else g.use_custom = 1;
                InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300);
            }
        }
        else if (c->type == T_SLIDER)
        {
            SetCapture(h); c->pressed = 1;
            c->val = c->min + (x - 4) * (c->max - c->min) / max(1, rc.right - 8);
            c->val = min(c->max, max(c->min, c->val));
            InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300);
        }
        else if (c->type == T_BUTTON) { SetCapture(h); c->pressed = 1; InvalidateRect(h, NULL, FALSE); }
        else if (c->type == T_NAV)
        {
            int idx = (y - 66) / 44;
            if (idx >= 0 && idx < nav_count && y >= 66) { c->val = idx; InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300); }
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (c->type == T_SLIDER && c->pressed)
        {
            RECT rc; int x = (short)LOWORD(lp);
            GetClientRect(h, &rc);
            c->val = c->min + (x - 4) * (c->max - c->min) / max(1, rc.right - 8);
            c->val = min(c->max, max(c->min, c->val));
            InvalidateRect(h, NULL, FALSE); ctl_notify(h, 0x300);
        }
        return 0;
    case WM_LBUTTONUP:
        if (c->pressed)
        {
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            RECT rc;
            c->pressed = 0;
            ReleaseCapture();
            GetClientRect(h, &rc);
            InvalidateRect(h, NULL, FALSE);
            if (c->type == T_BUTTON && PtInRect(&rc, pt)) ctl_notify(h, BN_CLICKED);
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static HWND mk(int type, const WCHAR *text, int x, int y, int w, int h, int id, int page)
{
    HWND c = CreateWindowExW(0, CLS, text, WS_CHILD | WS_VISIBLE, x, y, w, h, g_hwnd, (HMENU)(INT_PTR)id, g_inst, (LPVOID)(INT_PTR)type);
    if (page >= 0 && g_pagen[page] < 32) g_page[page][g_pagen[page]++] = c;
    return c;
}
static void cset(HWND h, int v) { Ctl *c = (Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA); c->val = v; InvalidateRect(h, NULL, FALSE); }
static int  cget(HWND h) { return ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->val; }
static void crange(HWND h, int lo, int hi) { Ctl *c = (Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA); c->min = lo; c->max = hi; }
static void cprimary(HWND h) { ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->primary = 1; }

static HWND dlg(int id) { return GetDlgItem(g_hwnd, id); }

/* ------------------------------------------------------- registry / theme files */
typedef struct { const WCHAR *name; int *p; } IntF;
typedef struct { const WCHAR *name; COLORREF *p; } ColF;

static IntF intf[] = {
    { L"OsTheme", &g.os }, { L"Theme", &g.theme }, { L"AccentIndex", &g.accent }, { L"UseCustomAccent", &g.use_custom },
    { L"AutoText", &g.auto_text }, { L"DarkFrom", &g.dark_from }, { L"LightFrom", &g.light_from }, { L"UseSegoe", &g.segoe },
    { L"CaptionButtons", &g.cap_btn }, { L"ModernButtons", &g.mod_btn }, { L"FlatEdges", &g.edges },
    { L"ModernScroll", &g.scroll }, { L"ModernMenus", &g.menus }, { L"ModernControls", &g.ctrls },
    { L"CapH", &g.cap_h }, { L"CapW", &g.cap_w }, { L"BorderW", &g.border }, { L"ScrollW", &g.scr_w },
    { L"GradientOn", &g.grad_on }, { L"CaptionStyle", &g.cap_style }, { L"ButtonRadius", &g.radius }
};
static ColF colf[] = {
    { L"CustomAccent", &g.custom }, { L"TitleActive", &g.title_a }, { L"TitleInactive", &g.title_i },
    { L"TitleTextActive", &g.ttxt_a }, { L"TitleTextInactive", &g.ttxt_i }, { L"GradActive", &g.grad_a },
    { L"GradInactive", &g.grad_i }, { L"Face", &g.face }, { L"Window", &g.win }, { L"WindowText", &g.wtxt },
    { L"Menu", &g.menu }, { L"MenuText", &g.mtxt }, { L"Hilight", &g.hi }, { L"HilightText", &g.hitxt },
    { L"CloseColor", &g.close_col }, { L"HoverColor", &g.hover_col }, { L"FillColor", &g.fill_col }
};
#define NINT (int)(sizeof(intf) / sizeof(intf[0]))
#define NCOL (int)(sizeof(colf) / sizeof(colf[0]))

static void set_dword(HKEY k, const WCHAR *name, DWORD v) { RegSetValueExW(k, name, 0, REG_DWORD, (BYTE *)&v, sizeof(v)); }
static DWORD get_dword(HKEY k, const WCHAR *name, DWORD def)
{
    DWORD v = def, size = sizeof(v), type;
    if (!k || RegQueryValueExW(k, name, NULL, &type, (BYTE *)&v, &size) || type != REG_DWORD) return def;
    return v;
}

static void defaults(void)
{
    memset(&g, 0, sizeof(g));
    g.custom = RGB(0, 120, 212);
    g.auto_text = 1; g.dark_from = 19; g.light_from = 7;
    g.cap_btn = g.mod_btn = g.edges = g.scroll = g.menus = g.ctrls = 1;
    fill_win11();
}

static void clamp_cfg(void)
{
    if (g.os < 0 || g.os > 4) g.os = 0;
    if (g.theme < 0 || g.theme > 2) g.theme = 0;
    if (g.accent < 0 || g.accent > 7) g.accent = 0;
    if (g.cap_style < 0 || g.cap_style > 3) g.cap_style = 0;
    if (g.cap_h < 18 || g.cap_h > 60) g.cap_h = 32;
    if (g.cap_w < 16 || g.cap_w > 80) g.cap_w = 46;
    if (g.border < 1 || g.border > 8) g.border = 1;
    if (g.scr_w < 10 || g.scr_w > 30) g.scr_w = 17;
    if (g.radius < 0 || g.radius > 16) g.radius = 7;
    if (g.dark_from < 0 || g.dark_from > 23) g.dark_from = 19;
    if (g.light_from < 0 || g.light_from > 23) g.light_from = 7;
}

static void load_cfg(void)
{
    HKEY k = NULL;
    int i;
    defaults();
    if (!RegOpenKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, KEY_READ, &k))
    {
        for (i = 0; i < NINT; i++) *intf[i].p = (int)get_dword(k, intf[i].name, (DWORD)*intf[i].p);
        for (i = 0; i < NCOL; i++) *colf[i].p = (COLORREF)get_dword(k, colf[i].name, (DWORD)*colf[i].p);
        RegCloseKey(k);
    }
    clamp_cfg();
}

static void push_to_controls(void)
{
    WCHAR b[16];
    int i;
    COLORREF *src[8] = { &g.title_a, &g.title_i, &g.ttxt_a, &g.ttxt_i, &g.grad_a, &g.grad_i, &g.face, &g.win };

    g_loading = 1;
    cset(dlg(ID_THEME), g.theme); cset(dlg(ID_AUTOTEXT), g.auto_text); cset(dlg(ID_SEGOE), g.segoe);
    cset(dlg(ID_DARKFROM), g.dark_from); cset(dlg(ID_LIGHTFROM), g.light_from);
    cset(dlg(ID_CAPBTN), g.cap_btn); cset(dlg(ID_MODBTN), g.mod_btn); cset(dlg(ID_EDGES), g.edges);
    cset(dlg(ID_SCROLL), g.scroll); cset(dlg(ID_MENUS), g.menus); cset(dlg(ID_CTRLS), g.ctrls);
    cset(dlg(ID_CAPH), g.cap_h); cset(dlg(ID_CAPW), g.cap_w); cset(dlg(ID_BORDER), g.border); cset(dlg(ID_SCRW), g.scr_w);
    cset(dlg(ID_OSTHEME), g.os); cset(dlg(ID_GRAD), g.grad_on); cset(dlg(ID_CAPSTYLE), g.cap_style); cset(dlg(ID_RADIUS), g.radius);
    _snwprintf(b, 16, L"%02X%02X%02X", GetRValue(g.custom), GetGValue(g.custom), GetBValue(g.custom));
    SetWindowTextW(g_hex, b);
    for (i = 0; i < 8; i++)
    {
        COLORREF c = *src[i];
        _snwprintf(b, 16, L"%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
        SetWindowTextW(g_hexe[i], b);
    }
    g_loading = 0;
}

static int parse_hex(HWND e, COLORREF *out)
{
    WCHAR b[32], *p = b;
    unsigned long v;
    GetWindowTextW(e, b, 32);
    if (*p == L'#') p++;
    if (wcslen(p) != 6) return 0;
    v = wcstoul(p, NULL, 16);
    *out = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
    return 1;
}

static void pull_from_controls(void)
{
    COLORREF *dst[8] = { &g.title_a, &g.title_i, &g.ttxt_a, &g.ttxt_i, &g.grad_a, &g.grad_i, &g.face, &g.win };
    int i;
    g.theme = cget(dlg(ID_THEME)); g.auto_text = cget(dlg(ID_AUTOTEXT)); g.segoe = cget(dlg(ID_SEGOE));
    g.dark_from = cget(dlg(ID_DARKFROM)); g.light_from = cget(dlg(ID_LIGHTFROM));
    g.cap_btn = cget(dlg(ID_CAPBTN)); g.mod_btn = cget(dlg(ID_MODBTN)); g.edges = cget(dlg(ID_EDGES));
    g.scroll = cget(dlg(ID_SCROLL)); g.menus = cget(dlg(ID_MENUS)); g.ctrls = cget(dlg(ID_CTRLS));
    g.cap_h = cget(dlg(ID_CAPH)); g.cap_w = cget(dlg(ID_CAPW)); g.border = cget(dlg(ID_BORDER)); g.scr_w = cget(dlg(ID_SCRW));
    g.grad_on = cget(dlg(ID_GRAD)); g.cap_style = cget(dlg(ID_CAPSTYLE)); g.radius = cget(dlg(ID_RADIUS));
    parse_hex(g_hex, &g.custom);
    for (i = 0; i < 8; i++) parse_hex(g_hexe[i], dst[i]);
}

/* .wtmx theme file = INI text file (backup / restore / share) */
static void ini_put(const WCHAR *path, const WCHAR *key, const WCHAR *val) { WritePrivateProfileStringW(L"WTMX", key, val, path); }

static BOOL save_wtmx(const WCHAR *path, const WCHAR *name)
{
    int i;
    WCHAR b[32];
    DeleteFileW(path);
    ini_put(path, L"Format", L"WTMX 1");
    ini_put(path, L"Name", name);
    for (i = 0; i < NINT; i++) { _snwprintf(b, 32, L"%d", *intf[i].p); ini_put(path, intf[i].name, b); }
    for (i = 0; i < NCOL; i++) { _snwprintf(b, 32, L"%08X", (unsigned)*colf[i].p); ini_put(path, colf[i].name, b); }
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static BOOL load_wtmx(const WCHAR *path)
{
    int i;
    WCHAR b[64];
    GetPrivateProfileStringW(L"WTMX", L"Format", L"", b, 64, path);
    if (wcsncmp(b, L"WTMX", 4)) return FALSE;
    for (i = 0; i < NINT; i++) *intf[i].p = GetPrivateProfileIntW(L"WTMX", intf[i].name, *intf[i].p, path);
    for (i = 0; i < NCOL; i++)
    {
        GetPrivateProfileStringW(L"WTMX", colf[i].name, L"", b, 64, path);
        if (b[0]) *colf[i].p = (COLORREF)wcstoul(b, NULL, 16);
    }
    clamp_cfg();
    return TRUE;
}

static BOOL file_dialog(BOOL save, WCHAR *path)
{
    OPENFILENAMEW o;
    WCHAR dir[MAX_PATH];
    memset(&o, 0, sizeof(o));
    _snwprintf(dir, MAX_PATH, L"%s\\themes", g_dir);
    CreateDirectoryW(dir, NULL);
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"ModernUI theme (*.wtmx)\0*.wtmx\0All files\0*.*\0\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrInitialDir = dir;
    o.lpstrDefExt = L"wtmx";
    o.Flags = OFN_NOCHANGEDIR | OFN_EXPLORER | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o);
}

/* ------------------------------------------------- apply to system */
static void apply_cfg(void)
{
    HKEY k;
    NONCLIENTMETRICSW n = { sizeof(n) };
    int i;

    if (!RegCreateKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL))
    {
        set_dword(k, L"Enabled", 1);
        for (i = 0; i < NINT; i++) set_dword(k, intf[i].name, (DWORD)*intf[i].p);
        for (i = 0; i < NCOL; i++) set_dword(k, colf[i].name, (DWORD)*colf[i].p);
        set_dword(k, L"SolidCaption", !g.grad_on);
        set_dword(k, L"ButtonGradient", g.cap_style == 1);
        RegCloseKey(k);
        logf_(L"Saved settings to HKCU\\%s", KEY_MODERN);
    }
    else logf_(L"FAIL: cannot write HKCU\\%s", KEY_MODERN);

    {
        INT idx[] = { COLOR_ACTIVECAPTION, COLOR_INACTIVECAPTION, COLOR_CAPTIONTEXT, COLOR_INACTIVECAPTIONTEXT,
                      COLOR_GRADIENTACTIVECAPTION, COLOR_GRADIENTINACTIVECAPTION, COLOR_ACTIVEBORDER,
                      COLOR_INACTIVEBORDER, COLOR_WINDOWFRAME, COLOR_BTNFACE, COLOR_WINDOW, COLOR_WINDOWTEXT,
                      COLOR_BTNTEXT, COLOR_MENU, COLOR_MENUTEXT, COLOR_MENUBAR, COLOR_HIGHLIGHT,
                      COLOR_HIGHLIGHTTEXT, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT, COLOR_3DLIGHT, COLOR_3DDKSHADOW,
                      COLOR_GRAYTEXT, COLOR_SCROLLBAR, COLOR_HOTLIGHT, COLOR_MENUHILIGHT };
        COLORREF c[sizeof(idx) / sizeof(idx[0])];
        int a = g.auto_text, dark = lum(g.win) < 128;
        COLORREF ttxt  = a ? text_on(g.title_a) : g.ttxt_a;
        COLORREF ttxt2 = a ? blend(g.title_i, ttxt, 55) : g.ttxt_i;
        COLORREF ftxt  = a ? text_on(g.face) : g.wtxt;
        COLORREF wtxt  = a ? text_on(g.win) : g.wtxt;
        COLORREF mtxt  = a ? text_on(g.menu) : g.mtxt;
        COLORREF htxt  = a ? text_on(g.hi) : g.hitxt;

        c[0]=g.title_a; c[1]=g.title_i; c[2]=ttxt; c[3]=ttxt2;
        c[4]=g.grad_on ? g.grad_a : g.title_a; c[5]=g.grad_on ? g.grad_i : g.title_i;
        c[6]=g.title_a; c[7]=g.title_i; c[8]=blend(g.face, ftxt, 45);
        c[9]=g.face; c[10]=g.win; c[11]=wtxt; c[12]=ftxt; c[13]=g.menu; c[14]=mtxt; c[15]=g.menu;
        c[16]=g.hi; c[17]=htxt;
        c[18]=blend(g.face, ftxt, 40); c[19]=blend(g.face, g.win, dark ? 25 : 100); c[20]=blend(g.face, g.win, dark ? 15 : 60);
        c[21]=blend(g.face, ftxt, dark ? 70 : 55); c[22]=blend(g.face, ftxt, 50);
        c[23]=blend(g.win, wtxt, dark ? 8 : 5); c[24]=g.hi; c[25]=g.hi;
        SetSysColors((int)(sizeof(idx) / sizeof(idx[0])), idx, c);
        SystemParametersInfoW(SPI_SETGRADIENTCAPTIONS, 0, (PVOID)(INT_PTR)g.grad_on, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        logf_(L"Colours applied (%s theme, gradient %s, auto text %s)", os_names[g.os], g.grad_on ? L"on" : L"off", a ? L"on" : L"off");
    }

    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(n), &n, 0))
    {
        n.iCaptionHeight = g.cap_h; n.iCaptionWidth = g.cap_w; n.iBorderWidth = g.border; n.iPaddedBorderWidth = 0;
        n.iScrollWidth = n.iScrollHeight = g.scr_w;
        n.iSmCaptionHeight = max(g.cap_h - 8, 14);
        if (g.segoe)
        {
            LOGFONTW *f[] = { &n.lfCaptionFont, &n.lfSmCaptionFont, &n.lfMenuFont, &n.lfStatusFont, &n.lfMessageFont };
            for (i = 0; i < 5; i++) { wcscpy(f[i]->lfFaceName, L"Segoe UI"); f[i]->lfHeight = -12; f[i]->lfWeight = FW_NORMAL; }
        }
        if (SystemParametersInfoW(SPI_SETNONCLIENTMETRICS, sizeof(n), &n, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE))
            logf_(L"Sizes applied: title %d, buttons %d, border %d, scrollbar %d", g.cap_h, g.cap_w, g.border, g.scr_w);
        else logf_(L"FAIL: SPI_SETNONCLIENTMETRICS error %lu", GetLastError());
    }
    logf_(L"Done. Close and reopen apps (or restart the container) to see everything.");
}

static void reset_cfg(void)
{
    HKEY k;
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Control Panel\\Colors");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics");
    if (!RegCreateKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL))
    { set_dword(k, L"Enabled", 0); RegCloseKey(k); }
    logf_(L"Reset: classic Wine look restored (colours + metrics deleted, ModernUI disabled). Restart the container.");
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

static void add_prefix(const WCHAR *prefix, const WCHAR *file, const WCHAR *s32, const WCHAR *s64)
{
    WCHAR d[MAX_PATH];
    if (!_wcsicmp(file, L"comctl32.dll"))
    {
        /* side-by-side (version 6) copies used by apps with a common-controls manifest */
        WIN32_FIND_DATAW fd;
        HANDLE h;
        _snwprintf(d, MAX_PATH, L"%s\\drive_c\\windows\\winsxs\\*", prefix);
        h = FindFirstFileW(d, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do {
                WCHAR f[MAX_PATH];
                if (!wcsstr(fd.cFileName, L"common-controls")) continue;
                _snwprintf(f, MAX_PATH, L"%s\\drive_c\\windows\\winsxs\\%s\\comctl32.dll", prefix, fd.cFileName);
                if (exists(f)) add_target(!_wcsnicmp(fd.cFileName, L"amd64", 5) ? s64 : s32, f);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    _snwprintf(d, MAX_PATH, L"%s\\drive_c\\windows\\system32\\%s", prefix, file);
    if (exists(d)) add_target(s64, d);
    _snwprintf(d, MAX_PATH, L"%s\\drive_c\\windows\\syswow64\\%s", prefix, file);
    if (exists(d)) add_target(s32, d);
}

static void add_pe_component(const WCHAR *file)
{
    WCHAR s32[MAX_PATH], s64[MAX_PATH], win[MAX_PATH], d[MAX_PATH], pat[MAX_PATH], pre[MAX_PATH], extra[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    _snwprintf(s32, MAX_PATH, L"%s\\i386-windows\\%s", g_dir, file);
    _snwprintf(s64, MAX_PATH, L"%s\\x86_64-windows\\%s", g_dir, file);
    GetWindowsDirectoryW(win, MAX_PATH);

    _snwprintf(d, MAX_PATH, L"Z:\\opt\\wine\\lib\\wine\\x86_64-windows\\%s", file); add_target(s64, d);
    _snwprintf(d, MAX_PATH, L"Z:\\opt\\wine\\lib\\wine\\i386-windows\\%s", file);   add_target(s32, d);
    _snwprintf(d, MAX_PATH, L"%s\\system32\\%s", win, file);  add_target(s64, d);
    _snwprintf(d, MAX_PATH, L"%s\\syswow64\\%s", win, file);  if (exists(d)) add_target(s32, d);

    wcscpy(pat, L"Z:\\home\\*");
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            _snwprintf(pre, MAX_PATH, L"Z:\\home\\%s\\.wine", fd.cFileName);
            add_prefix(pre, file, s32, s64);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!_wcsicmp(file, L"comctl32.dll"))
    {
        _snwprintf(pat, MAX_PATH, L"%s\\winsxs\\*", win);
        h = FindFirstFileW(pat, &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do {
                if (!wcsstr(fd.cFileName, L"common-controls")) continue;
                _snwprintf(d, MAX_PATH, L"%s\\winsxs\\%s\\comctl32.dll", win, fd.cFileName);
                if (exists(d)) add_target(!_wcsnicmp(fd.cFileName, L"amd64", 5) ? s64 : s32, d);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    GetWindowTextW(g_extra, extra, MAX_PATH);
    if (extra[0])
    {
        size_t n = wcslen(extra);
        while (n && (extra[n - 1] == L'\\' || extra[n - 1] == L' ')) extra[--n] = 0;
        add_prefix(extra, file, s32, s64);
    }
}

static void build_targets(void)
{
    WCHAR s[MAX_PATH];
    g_nt = 0;
    if (cget(dlg(ID_C_COMDLG))) add_pe_component(L"comdlg32.dll");
    if (cget(dlg(ID_C_COMCTL))) add_pe_component(L"comctl32.dll");
    if (cget(dlg(ID_C_USER32))) add_pe_component(L"user32.dll");
    if (cget(dlg(ID_C_WIN32U)))
    {
        _snwprintf(s, MAX_PATH, L"%s\\x86_64-unix\\win32u.so", g_dir);
        add_target(s, L"Z:\\opt\\wine\\lib\\wine\\x86_64-unix\\win32u.so");
    }
}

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
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(t->dst, attr & ~FILE_ATTRIBUTE_READONLY);
    if (!CopyFileW(src, tmp, FALSE)) { logf_(L"  FAIL  error %lu writing %s", GetLastError(), tmp); return 0; }
    if (!MoveFileExW(tmp, t->dst, MOVEFILE_REPLACE_EXISTING))
    { logf_(L"  FAIL  error %lu replacing %s", GetLastError(), t->dst); DeleteFileW(tmp); return 0; }
    logf_(L"  OK    %s", t->dst);
    return 1;
}

static DWORD file_hash(const WCHAR *p, DWORD *size_out)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    BYTE buf[65536];
    DWORD n, hsh = 2166136261u, total = 0, i;
    if (f == INVALID_HANDLE_VALUE) { *size_out = 0; return 0; }
    while (ReadFile(f, buf, sizeof(buf), &n, NULL) && n)
    {
        for (i = 0; i < n; i++) { hsh ^= buf[i]; hsh *= 16777619u; }
        total += n;
    }
    CloseHandle(f);
    *size_out = total;
    return hsh;
}

static void set_page(int p);

static void run_verify(void)
{
    int i, ok = 0, bad = 0;
    build_targets();
    logf_(L"--- VERIFY (%d targets) ---", g_nt);
    for (i = 0; i < g_nt; i++)
    {
        DWORD s1, s2, h1, h2;
        if (!exists(g_t[i].dst)) { logf_(L"  MISSING    %s", g_t[i].dst); bad++; continue; }
        h1 = file_hash(g_t[i].src, &s1); h2 = file_hash(g_t[i].dst, &s2);
        if (s1 && s1 == s2 && h1 == h2) { logf_(L"  IDENTICAL  %s", g_t[i].dst); ok++; }
        else { logf_(L"  DIFFERENT  %s  (not replaced)", g_t[i].dst); bad++; }
    }
    logf_(L"Verify: %d correct, %d wrong/missing.", ok, bad);
    set_page(PG_LOG);
}

static void run_files(int restore)
{
    if (!restore && cget(dlg(ID_C_WIN32U)) &&
        MessageBoxW(g_hwnd,
            L"win32u.so is core Unix-side window code of Wine.\n"
            L"If this build does not match your Winlator Wine, ALL graphical apps may fail to start.\n\n"
            L"Recovery: reinstall the Wine package in Winlator.\n\nInstall win32u.so anyway?",
            L"Advanced component", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    {
        cset(dlg(ID_C_WIN32U), 0);
        logf_(L"win32u.so skipped.");
    }
    build_targets();
    set_page(PG_LOG);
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
        { logf_(L"Stopped by user. Log saved to %s", g_logfile); return; }
        logf_(L"Retrying failed files...");
    }
}

static void refresh_seen(void)
{
    HKEY k = NULL;
    WCHAR b[160];
    RegOpenKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, KEY_READ, &k);
    _snwprintf(b, 160, L"Modified user32 loaded by:  64-bit apps = %s    32-bit apps = %s   (in this container)",
               get_dword(k, L"Seen64", 0) ? L"yes" : L"not yet", get_dword(k, L"Seen32", 0) ? L"yes" : L"not yet");
    if (k) RegCloseKey(k);
    SetWindowTextW(g_status, b);
}

/* -------------------------------------------------------------- test window */
static HWND g_test;
static void open_test_window(void);

static LRESULT CALLBACK testproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_CREATE:
    {
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HMENU bar = CreateMenu(), file = CreatePopupMenu(), edit = CreatePopupMenu(), sub = CreatePopupMenu();
        HWND c, tab;
        HMODULE cc = LoadLibraryW(L"comctl32.dll");
        INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS };
        BOOL (WINAPI *pInit)(const INITCOMMONCONTROLSEX *) = cc ? (void *)GetProcAddress(cc, "InitCommonControlsEx") : NULL;
        TCITEMW ti = { TCIF_TEXT };
        int i;

        AppendMenuW(file, MF_STRING, 1, L"Open...");
        AppendMenuW(file, MF_STRING, 2, L"Save");
        AppendMenuW(file, MF_SEPARATOR, 0, NULL);
        AppendMenuW(file, MF_STRING, 3, L"Exit");
        AppendMenuW(sub, MF_STRING, 5, L"Item A");
        AppendMenuW(sub, MF_STRING | MF_CHECKED, 6, L"Item B (checked)");
        AppendMenuW(edit, MF_STRING, 4, L"Copy");
        AppendMenuW(edit, MF_STRING | MF_GRAYED, 7, L"Paste (disabled)");
        AppendMenuW(edit, MF_POPUP, (UINT_PTR)sub, L"Cascading menu");
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"File");
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)edit, L"Edit");
        SetMenu(h, bar);
        if (pInit) pInit(&ic);

#define CH(cls, text, style, x, y, w_, h_, id) \
        do { c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | (style), x, y, w_, h_, h, (HMENU)(INT_PTR)(id), g_inst, NULL); \
             SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE); } while (0)
        CH(L"BUTTON", L"Push button", BS_PUSHBUTTON, 12, 12, 110, 30, 2001);
        CH(L"BUTTON", L"Default", BS_DEFPUSHBUTTON, 130, 12, 90, 30, 2002);
        CH(L"BUTTON", L"Check box", BS_AUTOCHECKBOX, 12, 54, 120, 22, 2003);
        SendMessageW(GetDlgItem(h, 2003), BM_SETCHECK, BST_CHECKED, 0);
        CH(L"BUTTON", L"Radio A", BS_AUTORADIOBUTTON, 140, 54, 80, 22, 2004);
        SendMessageW(GetDlgItem(h, 2004), BM_SETCHECK, BST_CHECKED, 0);
        CH(L"BUTTON", L"Radio B", BS_AUTORADIOBUTTON, 224, 54, 80, 22, 2005);
        CH(L"EDIT", L"Text box", WS_BORDER | ES_AUTOHSCROLL, 12, 86, 200, 24, 2006);
        c = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Text box (sunken)", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 224, 86, 150, 24, h, (HMENU)2007, g_inst, NULL);
        SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
        CH(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 12, 120, 200, 200, 2008);
        for (i = 1; i <= 4; i++) { WCHAR b[32]; _snwprintf(b, 32, L"Drop-down item %d", i); SendMessageW(GetDlgItem(h, 2008), CB_ADDSTRING, 0, (LPARAM)b); }
        SendMessageW(GetDlgItem(h, 2008), CB_SETCURSEL, 0, 0);
        c = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY, 224, 120, 150, 90, h, (HMENU)2009, g_inst, NULL);
        SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
        for (i = 1; i <= 12; i++) { WCHAR b[32]; _snwprintf(b, 32, L"List item %d", i); SendMessageW(c, LB_ADDSTRING, 0, (LPARAM)b); }
        SendMessageW(c, LB_SETCURSEL, 1, 0);
        CH(L"SCROLLBAR", L"", SBS_HORZ, 12, 156, 200, 17, 2010);
        SetScrollRange(GetDlgItem(h, 2010), SB_CTL, 0, 100, TRUE); SetScrollPos(GetDlgItem(h, 2010), SB_CTL, 30, TRUE);
        CH(L"msctls_progress32", L"", 0, 12, 184, 200, 16, 2011);
        SendMessageW(GetDlgItem(h, 2011), PBM_SETPOS, 62, 0);
        CH(L"msctls_trackbar32", L"", TBS_AUTOTICKS, 12, 208, 200, 30, 2012);
        tab = CreateWindowExW(0, L"SysTabControl32", L"", WS_CHILD | WS_VISIBLE, 12, 246, 362, 70, h, (HMENU)2013, g_inst, NULL);
        SendMessageW(tab, WM_SETFONT, (WPARAM)f, TRUE);
        ti.pszText = L"General"; SendMessageW(tab, TCM_INSERTITEMW, 0, (LPARAM)&ti);
        ti.pszText = L"Advanced"; SendMessageW(tab, TCM_INSERTITEMW, 1, (LPARAM)&ti);
        ti.pszText = L"About"; SendMessageW(tab, TCM_INSERTITEMW, 2, (LPARAM)&ti);
        CH(L"STATIC", L"Right-click anywhere for a context menu. Hover the title bar buttons.", 0, 12, 324, 362, 34, 2014);
#undef CH
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 2001) MessageBoxW(h, L"Do you want to save changes?\nThis is how a message box looks.", L"ModernUI test", MB_YESNOCANCEL | MB_ICONQUESTION);
        else if (LOWORD(wp) == 2002) MessageBoxW(h, L"Something needs your attention.", L"ModernUI test", MB_OK | MB_ICONWARNING);
        else if (LOWORD(wp) == 3) DestroyWindow(h);
        return 0;
    case WM_CONTEXTMENU:
    {
        HMENU pm = CreatePopupMenu(), sub = CreatePopupMenu();
        AppendMenuW(pm, MF_STRING, 1, L"Open");
        AppendMenuW(pm, MF_STRING, 2, L"Copy");
        AppendMenuW(pm, MF_SEPARATOR, 0, NULL);
        AppendMenuW(sub, MF_STRING, 5, L"Sub item 1");
        AppendMenuW(sub, MF_STRING, 6, L"Sub item 2");
        AppendMenuW(pm, MF_POPUP, (UINT_PTR)sub, L"More");
        AppendMenuW(pm, MF_STRING | MF_GRAYED, 7, L"Disabled");
        TrackPopupMenu(pm, TPM_RIGHTBUTTON, (short)LOWORD(lp), (short)HIWORD(lp), 0, h, NULL);
        DestroyMenu(pm);
        return 0;
    }
    case WM_DESTROY:
        g_test = NULL;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void open_test_window(void)
{
    static int registered;
    if (g_test && IsWindow(g_test)) { SetForegroundWindow(g_test); return; }
    if (!registered)
    {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = testproc; wc.hInstance = g_inst; wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.lpszClassName = L"MUITest";
        RegisterClassW(&wc);
        registered = 1;
    }
    g_test = CreateWindowExW(0, L"MUITest", L"ModernUI test window  -  real Wine drawing", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 400, 440, NULL, NULL, g_inst, NULL);
    ShowWindow(g_test, SW_SHOW);
    logf_(L"Test window opened: it uses the real (installed) DLLs, so compare it with the preview.");
}

/* -------------------------------------------------------------- UI */
static void relayout_page(void)
{
    int i, p;
    for (p = 0; p < PG_COUNT; p++)
        for (i = 0; i < g_pagen[p]; i++) ShowWindow(g_page[p][i], p == g_curpage ? SW_SHOW : SW_HIDE);
    ShowWindow(g_preview, g_curpage <= PG_SIZE ? SW_SHOW : SW_HIDE);
    ShowWindow(g_apply, g_curpage <= PG_SIZE ? SW_SHOW : SW_HIDE);
    ShowWindow(g_reset, g_curpage <= PG_SIZE ? SW_SHOW : SW_HIDE);
    if (g_curpage == PG_LOOK)
        for (i = 0; i < 2; i++) ShowWindow(g_autoLbl[i], cget(dlg(ID_THEME)) == 2 ? SW_SHOW : SW_HIDE);
    if (g_curpage == PG_FILES) refresh_seen();
}

static void set_page(int p)
{
    g_curpage = p;
    cset(dlg(ID_NAV), p);
    relayout_page();
}

static void refresh_all(void)
{
    HWND c;
    pull_from_controls();
    update_palette();
    relayout_page();
    InvalidateRect(g_hwnd, NULL, TRUE);
    for (c = GetWindow(g_hwnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) InvalidateRect(c, NULL, FALSE);
}

static HWND mkedit(int x, int y, int w, int h, int id, DWORD extra, int page)
{
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | extra, x, y, w, h, g_hwnd, (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(e, WM_SETFONT, (WPARAM)f_norm, TRUE);
    if (page >= 0 && g_pagen[page] < 32) g_page[page][g_pagen[page]++] = e;
    return e;
}

static void heading(const WCHAR *text, int page, int w)
{
    HWND h = mk(T_LABEL, text, 224, 24, w, 34, 0, page);
    ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->val = 1;
}

static HWND sublabel(const WCHAR *text, int x, int y, int w, int page)
{
    HWND h = mk(T_LABEL, text, x, y, w, 22, 0, page);
    ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->val = 2;
    return h;
}

static void create_ui(void)
{
    int X = 224, W = 360, y, i;
    HWND h;
    static const WCHAR *hexlbl[8] = { L"Title bar", L"Title (inactive)", L"Title text", L"Text (inactive)",
                                      L"Gradient end", L"Gradient (inact.)", L"Dialog face", L"Window" };

    f_norm  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_bold  = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_head  = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_small = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    mk(T_NAV, L"", 0, 0, 200, 640, ID_NAV, -1);

    /* ---- Appearance (Windows 11 generator) ---- */
    heading(L"Appearance", PG_LOOK, W); y = 62;
    sublabel(L"Windows 11 theme: light / dark / auto and accent colour.", X, y, W + 20, PG_LOOK); y += 30;
    mk(T_CHOICE, L"Light|Dark|Auto (by time)", X, y, W, 36, ID_THEME, PG_LOOK); y += 46;
    g_autoLbl[0] = mk(T_SLIDER, L"Switch to dark at (hour)", X, y, W, 44, ID_DARKFROM, PG_LOOK); crange(g_autoLbl[0], 0, 23);
    g_autoLbl[1] = mk(T_SLIDER, L"Switch to light at (hour)", X, y + 48, W, 44, ID_LIGHTFROM, PG_LOOK); crange(g_autoLbl[1], 0, 23);
    y += 100;
    mk(T_LABEL, L"Accent colour", X, y, W, 22, 0, PG_LOOK); y += 26;
    mk(T_SWATCH, L"", X - 8, y, W, 36, ID_SWATCH, PG_LOOK); y += 40;
    mk(T_LABEL, L"Custom colour (hex RRGGBB):", X, y + 4, 200, 22, 0, PG_LOOK);
    g_hex = mkedit(X + 206, y, 90, 24, ID_HEX, WS_BORDER | ES_UPPERCASE, PG_LOOK); y += 40;
    mk(T_SWITCH, L"Auto-adjust text colour to the background", X, y, W, 32, ID_AUTOTEXT, PG_LOOK); y += 36;
    mk(T_SWITCH, L"Use Segoe UI font (if installed)", X, y, W, 32, ID_SEGOE, PG_LOOK);

    /* ---- OS themes ---- */
    heading(L"OS themes", PG_OS, W); y = 62;
    sublabel(L"Win 11, Win 7, Ubuntu, FlowOS, Mint. Edit anything, then save a .wtmx.", X, y, W + 20, PG_OS); y += 28;
    mk(T_CHOICE, L"Win 11|Win 7|Ubuntu|FlowOS|Mint", X, y, W, 36, ID_OSTHEME, PG_OS); y += 44;
    mk(T_SWITCH, L"Title bar gradient", X, y, W, 32, ID_GRAD, PG_OS); y += 38;
    for (i = 0; i < 8; i++)
    {
        int col = i / 4, row = i % 4;
        int lx = X + col * 190, ly = y + row * 30;
        sublabel(hexlbl[i], lx, ly + 2, 104, PG_OS);
        g_hexe[i] = mkedit(lx + 106, ly, 72, 24, ID_H_TA + i, WS_BORDER | ES_UPPERCASE, PG_OS);
    }
    y += 128;
    sublabel(L"Title bar buttons style", X, y, W, PG_OS); y += 24;
    mk(T_CHOICE, L"Flat|Aero|Circle|Square", X, y, W, 36, ID_CAPSTYLE, PG_OS); y += 46;
    h = mk(T_SLIDER, L"Corner roundness", X, y, W, 44, ID_RADIUS, PG_OS); crange(h, 0, 16); y += 56;
    mk(T_BUTTON, L"Save theme (.wtmx)...", X, y, 176, 38, ID_SAVETHEME, PG_OS);
    mk(T_BUTTON, L"Load theme...", X + 184, y, 176, 38, ID_LOADTHEME, PG_OS);

    /* ---- Elements ---- */
    heading(L"Elements", PG_ELEM, W); y = 62;
    sublabel(L"Choose which parts get the modern style.", X, y, W, PG_ELEM); y += 34;
    mk(T_SWITCH, L"Title bar buttons, hover colours (win32u.so)", X, y, W, 34, ID_CAPBTN, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Buttons, check boxes, radio buttons (user32)", X, y, W, 34, ID_MODBTN, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Flat borders, text boxes, toolbars (user32+win32u)", X, y, W, 34, ID_EDGES, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Modern scroll bars and drop-down arrows (user32)", X, y, W, 34, ID_SCROLL, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Modern context and cascading menus (win32u.so)", X, y, W, 34, ID_MENUS, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Progress bars, tabs, sliders, toolbars (comctl32)", X, y, W, 34, ID_CTRLS, PG_ELEM); y += 50;
    mk(T_BUTTON, L"Open test window (real drawing)", X, y, 260, 38, ID_TEST, PG_ELEM);

    /* ---- Sizes ---- */
    heading(L"Sizes", PG_SIZE, W); y = 80;
    h = mk(T_SLIDER, L"Title bar height (px)", X, y, W, 44, ID_CAPH, PG_SIZE); crange(h, 20, 48); y += 62;
    h = mk(T_SLIDER, L"Caption button width (px)", X, y, W, 44, ID_CAPW, PG_SIZE); crange(h, 24, 60); y += 62;
    h = mk(T_SLIDER, L"Window border width (px)", X, y, W, 44, ID_BORDER, PG_SIZE); crange(h, 1, 6); y += 62;
    h = mk(T_SLIDER, L"Scroll bar width (px)", X, y, W, 44, ID_SCRW, PG_SIZE); crange(h, 10, 24);

    /* ---- Install ---- */
    heading(L"Install files", PG_FILES, 660); y = 62;
    sublabel(L"Replaces the DLLs in the Wine package and in every container. Originals are saved as .orig.", 224, y, 680, PG_FILES); y += 32;
    mk(T_SWITCH, L"comdlg32.dll   open / save dialog, recent names", 224, y, 560, 34, ID_C_COMDLG, PG_FILES); y += 38;
    mk(T_SWITCH, L"comctl32.dll   progress bars, tabs, sliders, toolbars", 224, y, 560, 34, ID_C_COMCTL, PG_FILES); y += 38;
    mk(T_SWITCH, L"user32.dll   buttons, scroll bars, edges, message boxes, icons", 224, y, 560, 34, ID_C_USER32, PG_FILES); y += 38;
    mk(T_SWITCH, L"win32u.so   title bar, hover and menus  (ADVANCED, can break startup)", 224, y, 560, 34, ID_C_WIN32U, PG_FILES); y += 46;
    sublabel(L"Extra Wine prefix folder (optional), for example Z:\\home\\xuser-2\\.wine", 224, y, 680, PG_FILES); y += 26;
    g_extra = mkedit(224, y, 560, 26, ID_EXTRA, WS_BORDER | ES_AUTOHSCROLL, PG_FILES); y += 44;
    h = mk(T_BUTTON, L"Install / Replace", 224, y, 180, 38, ID_INSTALL, PG_FILES); cprimary(h);
    mk(T_BUTTON, L"Verify", 414, y, 140, 38, ID_VERIFY, PG_FILES);
    mk(T_BUTTON, L"Restore originals", 564, y, 180, 38, ID_RESTORE, PG_FILES); y += 58;
    g_status = sublabel(L"", 224, y, 680, PG_FILES);

    /* ---- Log ---- */
    heading(L"Log", PG_LOG, 300);
    g_log = mkedit(224, 70, 690, 500, ID_LOG, WS_BORDER | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, PG_LOG);
    SendMessageW(g_log, EM_SETLIMITTEXT, 0x7fffffff, 0);

    /* ---- shared: preview + buttons ---- */
    g_preview = mk(T_PREVIEW, L"", 604, 24, 312, 380, ID_PREVIEW, -1);
    mk(T_LABEL, L"Live preview (before Apply)", 604, 410, 312, 20, 0, -1);
    g_apply = mk(T_BUTTON, L"Apply settings", 224, 572, 200, 40, ID_APPLY, -1); cprimary(g_apply);
    g_reset = mk(T_BUTTON, L"Reset to classic look", 436, 572, 200, 40, ID_RESET, -1);

    cset(dlg(ID_C_COMDLG), 1); cset(dlg(ID_C_COMCTL), 1); cset(dlg(ID_C_USER32), 1);
    crange(dlg(ID_DARKFROM), 0, 23); crange(dlg(ID_LIGHTFROM), 0, 23);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_ERASEBKGND:
    {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)wp, &rc, g_bgBrush);
        return 1;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, P.text);
        SetBkColor((HDC)wp, P.field);
        return (LRESULT)g_fieldBrush;
    case WM_COMMAND:
    {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_NAV && code == 0x300) { g_curpage = cget(dlg(ID_NAV)); relayout_page(); }
        else if (code == EN_CHANGE)
        {
            if (g_loading) return 0;
            if (id == ID_HEX) { pull_from_controls(); g.use_custom = 1; fill_win11(); push_to_controls(); refresh_all(); }
            else if (id >= ID_H_TA && id <= ID_H_WIN) refresh_all();
        }
        else if (code == 0x300)
        {
            switch (id)
            {
            case ID_THEME: case ID_SWATCH: case ID_AUTOTEXT: case ID_DARKFROM: case ID_LIGHTFROM:
                pull_from_controls(); fill_win11(); push_to_controls(); refresh_all(); break;
            case ID_OSTHEME:
                pull_from_controls(); fill_preset(cget(dlg(ID_OSTHEME))); push_to_controls(); refresh_all(); break;
            default:
                refresh_all(); break;
            }
        }
        else if (code == BN_CLICKED)
        {
            switch (id)
            {
            case ID_APPLY:   pull_from_controls(); update_palette(); apply_cfg(); break;
            case ID_RESET:   reset_cfg(); load_cfg(); push_to_controls(); refresh_all(); break;
            case ID_INSTALL: run_files(0); break;
            case ID_RESTORE: run_files(1); break;
            case ID_VERIFY:  run_verify(); break;
            case ID_TEST:    open_test_window(); break;
            case ID_SAVETHEME:
            {
                WCHAR path[MAX_PATH] = L"my-theme.wtmx", name[64], *s;
                pull_from_controls();
                if (file_dialog(TRUE, path))
                {
                    s = wcsrchr(path, L'\\'); wcsncpy(name, s ? s + 1 : path, 63); name[63] = 0;
                    if ((s = wcsrchr(name, L'.'))) *s = 0;
                    if (save_wtmx(path, name)) logf_(L"Theme saved: %s", path);
                    else logf_(L"FAIL: could not write %s", path);
                    set_page(PG_LOG);
                }
                break;
            }
            case ID_LOADTHEME:
            {
                WCHAR path[MAX_PATH] = L"";
                if (file_dialog(FALSE, path))
                {
                    if (load_wtmx(path)) { push_to_controls(); refresh_all(); logf_(L"Theme loaded: %s  (press Apply to use it)", path); }
                    else logf_(L"FAIL: %s is not a valid .wtmx theme file", path);
                }
                break;
            }
            }
        }
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show)
{
    WNDCLASSW wc = {0}, wc2 = {0};
    MSG m;
    WCHAR *slash;
    RECT rc = { 0, 0, 940, 640 };
    int i;

    g_inst = hi;
    GetModuleFileNameW(NULL, g_dir, MAX_PATH);
    slash = wcsrchr(g_dir, L'\\');
    if (slash) *slash = 0;
    _snwprintf(g_logfile, MAX_PATH, L"%s\\modernui-log.txt", g_dir);

    load_cfg();
    update_palette();

    /* "/auto": switch the Windows 11 theme by time of day silently (for container startup) */
    if (cmd && wcsstr(cmd, L"/auto"))
    {
        if (g.os == 0 && g.theme == 2) { fill_win11(); apply_cfg(); }
        return 0;
    }

    wc2.lpfnWndProc = ctl_proc;
    wc2.hInstance = hi;
    wc2.hCursor = LoadCursorW(NULL, IDC_HAND);
    wc2.lpszClassName = CLS;
    RegisterClassW(&wc2);

    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);   /* never leave the window white if painting fails */
    wc.lpszClassName = L"ModernUIPanel";
    RegisterClassW(&wc);

    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_hwnd = CreateWindowW(L"ModernUIPanel", L"ModernUI", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hi, NULL);
    create_ui();
    push_to_controls();
    update_palette();
    set_page(PG_LOOK);
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);

    DeleteFileW(g_logfile);
    logf_(L"Package folder: %s", g_dir);
    {
        const WCHAR *chk[] = { L"i386-windows\\comdlg32.dll", L"x86_64-windows\\comdlg32.dll",
                               L"i386-windows\\comctl32.dll", L"x86_64-windows\\comctl32.dll",
                               L"i386-windows\\user32.dll", L"x86_64-windows\\user32.dll", L"x86_64-unix\\win32u.so" };
        for (i = 0; i < 7; i++)
        {
            WCHAR p[MAX_PATH];
            _snwprintf(p, MAX_PATH, L"%s\\%s", g_dir, chk[i]);
            logf_(L"  %-32s [%s]", chk[i], exists(p) ? L"found" : L"MISSING");
        }
    }
    logf_(L"Tip: run  ModernUI_x64.exe /auto  at container start to switch light/dark by time.");

    while (GetMessageW(&m, NULL, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
