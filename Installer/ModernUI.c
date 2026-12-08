/*
 * ModernUI - settings panel + installer for Winlator (runs inside Wine).
 * Custom-drawn flat UI with live preview, light/dark/auto theme, accent colours,
 * automatic text-contrast, file installer with verify / retry / restore.
 * LGPL 2.1 or later.
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

#define KEY_MODERN L"Software\\Wine\\ModernUI"
#define MAX_TARGETS 160
#define CLS L"MUICtl"

enum { T_LABEL, T_SWITCH, T_CHOICE, T_SWATCH, T_SLIDER, T_BUTTON, T_NAV, T_PREVIEW };
enum { PG_LOOK, PG_ELEM, PG_SIZE, PG_FILES, PG_LOG, PG_COUNT };
enum {
    ID_NAV = 100, ID_THEME, ID_SWATCH, ID_HEX, ID_AUTOTEXT, ID_DARKFROM, ID_LIGHTFROM, ID_SEGOE,
    ID_CAPBTN, ID_SOLID, ID_MODBTN, ID_EDGES, ID_SCROLL, ID_MENUS, ID_CTRLS,
    ID_CAPH, ID_CAPW, ID_BORDER, ID_SCRW,
    ID_C_COMDLG, ID_C_COMCTL, ID_C_USER32, ID_C_WIN32U, ID_EXTRA, ID_INSTALL, ID_RESTORE, ID_VERIFY,
    ID_APPLY, ID_RESET, ID_PREVIEW, ID_LOG
};

typedef struct { int type, val, min, max, pressed, primary; } Ctl;
typedef struct { WCHAR src[MAX_PATH]; WCHAR dst[MAX_PATH]; int done; } Target;

/* ------------------------------------------------------------ state */
static HINSTANCE g_inst;
static HWND g_hwnd, g_log, g_hex, g_extra, g_status;
static HWND g_page[PG_COUNT][24];
static int g_pagen[PG_COUNT], g_curpage = PG_LOOK;
static HWND g_apply, g_reset, g_preview, g_autoLbl[4];
static HFONT f_norm, f_bold, f_head, f_small;
static HBRUSH g_bgBrush, g_fieldBrush;
static WCHAR g_dir[MAX_PATH], g_logfile[MAX_PATH];
static Target g_t[MAX_TARGETS];
static int g_nt;

static const WCHAR *accent_names[] = { L"Blue", L"Purple", L"Green", L"Teal", L"Orange", L"Red", L"Pink", L"Gray" };
static const COLORREF accent_rgb[] = {
    RGB(0,120,212), RGB(135,100,184), RGB(16,137,62), RGB(0,153,188),
    RGB(247,99,12), RGB(209,52,56), RGB(227,0,140), RGB(105,121,126) };

typedef struct {
    int theme, accent, use_custom;
    COLORREF custom;
    int auto_text, dark_from, light_from, segoe;
    int cap_btn, solid, mod_btn, edges, scroll, menus, ctrls;
    int cap_h, cap_w, border, scr_w;
} Cfg;
static Cfg g;
static int g_loading;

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

static void update_palette(void)
{
    P.dark = effective_dark();
    P.accent = cur_accent();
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

/* mini Windows-11-style window used by the live preview */
static void paint_preview(HDC dc, RECT rc)
{
    COLORREF title = P.dark ? RGB(32,32,32) : RGB(243,243,243);
    COLORREF face  = P.dark ? RGB(43,43,43) : RGB(240,240,240);
    COLORREF win   = P.dark ? RGB(32,32,32) : RGB(255,255,255);
    COLORREF tt    = g.auto_text ? text_on(title) : (P.dark ? RGB(255,255,255) : RGB(0,0,0));
    COLORREF ft    = g.auto_text ? text_on(face)  : (P.dark ? RGB(255,255,255) : RGB(0,0,0));
    COLORREF edge  = blend(face, ft, 30);
    COLORREF acc   = P.accent, acct = P.accent_text;
    int w = rc.right - rc.left, x0 = rc.left, y0 = rc.top, bw = g.cap_btn ? 36 : 28, i;
    RECT r, body, t;

    rr(dc, rc, 10, face, blend(face, ft, 22), 1);
    /* title bar */
    r.left = x0 + 1; r.top = y0 + 1; r.right = x0 + w - 1; r.bottom = y0 + 30;
    fillc(dc, r, title);
    t = r; t.left += 12;
    txt(dc, L"ModernUI preview", &t, f_small, tt, DT_VCENTER | DT_SINGLELINE | DT_LEFT);
    {   /* caption glyphs */
        int cx = x0 + w - bw / 2 - 1, cy = y0 + 15;
        line(dc, cx - 5, cy, cx + 5, cy, tt, 1);                      /* close X at the far right */
        line(dc, cx - 5, cy - 5, cx + 5, cy + 5, tt, 1);
        line(dc, cx + 5, cy - 5, cx - 5, cy + 5, tt, 1);
        cx -= bw;
        { RECT sq = { cx - 5, cy - 5, cx + 5, cy + 5 }; box(dc, sq, tt, 1); }
        cx -= bw;
        line(dc, cx - 5, cy, cx + 5, cy, tt, 1);
    }
    /* body */
    body.left = x0 + 1; body.top = y0 + 30; body.right = x0 + w - 1; body.bottom = rc.bottom - 1;
    fillc(dc, body, face);
    r.left = x0 + 16; r.top = y0 + 42; r.right = x0 + w - 28; r.bottom = y0 + 62;
    txt(dc, L"Save changes to this file?", &r, f_bold, ft, DT_LEFT | DT_SINGLELINE);
    r.top += 22; r.bottom += 22;
    txt(dc, L"Buttons, boxes and menus update live.", &r, f_small, blend(face, ft, 65), DT_LEFT | DT_SINGLELINE);

    /* text box with accent underline */
    r.left = x0 + 16; r.top = y0 + 92; r.right = x0 + w - 28; r.bottom = y0 + 118;
    rr(dc, r, 6, win, edge, 1);
    line(dc, r.left + 3, r.bottom - 1, r.right - 3, r.bottom - 1, acc, 2);
    t = r; t.left += 8;
    txt(dc, L"Search...", &t, f_small, blend(win, tt, 50), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* dropdown */
    r.top = y0 + 128; r.bottom = y0 + 154;
    rr(dc, r, 6, win, edge, 1);
    t = r; t.left += 8;
    txt(dc, L"Dropdown", &t, f_small, g.auto_text ? text_on(win) : tt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    { int cx = r.right - 14, cy = (r.top + r.bottom) / 2;
      line(dc, cx - 4, cy - 2, cx, cy + 2, ft, 1); line(dc, cx, cy + 2, cx + 4, cy - 2, ft, 1); }

    /* checkbox, radio */
    r.left = x0 + 16; r.top = y0 + 166; r.right = r.left + 16; r.bottom = r.top + 16;
    rr(dc, r, 5, acc, acc, 1);
    line(dc, r.left + 4, r.top + 8, r.left + 7, r.top + 11, acct, 2); line(dc, r.left + 7, r.top + 11, r.left + 12, r.top + 5, acct, 2);
    t.left = r.right + 8; t.right = r.right + 100; t.top = r.top - 2; t.bottom = r.bottom + 2;
    txt(dc, L"Checked", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = x0 + 130; r.right = r.left + 16;
    rr(dc, r, 5, win, blend(win, tt, 55), 1);
    t.left = r.right + 8; t.right = r.right + 100;
    txt(dc, L"Unchecked", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    r.left = x0 + 16; r.top = y0 + 192; r.right = r.left + 16; r.bottom = r.top + 16;
    circle(dc, r.left + 8, r.top + 8, 8, acc, acc, 1); circle(dc, r.left + 8, r.top + 8, 3, acct, acct, 0);
    t.left = r.right + 8; t.right = r.right + 100; t.top = r.top - 2; t.bottom = r.bottom + 2;
    txt(dc, L"Radio", &t, f_small, ft, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    /* progress bar */
    r.left = x0 + 16; r.top = y0 + 224; r.right = x0 + w - 28; r.bottom = y0 + 230;
    rr(dc, r, 6, blend(face, ft, 15), blend(face, ft, 15), 0);
    r.right = r.left + (r.right - r.left) * 62 / 100;
    rr(dc, r, 6, acc, acc, 0);

    /* buttons (primary + normal) */
    r.left = x0 + w - 28 - 78 * 2 - 8; r.top = y0 + 246; r.right = r.left + 78; r.bottom = r.top + 28;
    rr(dc, r, 8, acc, acc, 1);
    txt(dc, L"Save", &r, f_small, acct, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    r.left = r.right + 8; r.right = r.left + 78;
    rr(dc, r, 8, P.dark ? blend(face, RGB(255,255,255), 8) : blend(face, RGB(255,255,255), 70), blend(face, ft, 18), 1);
    txt(dc, L"Cancel", &r, f_small, ft, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* context menu snippet */
    r.left = x0 + 16; r.top = y0 + 288; r.right = r.left + 150; r.bottom = r.top + 74;
    {
        COLORREF mb = P.dark ? RGB(43,43,43) : RGB(252,252,252);
        COLORREF mt = g.auto_text ? text_on(mb) : (P.dark ? RGB(255,255,255) : RGB(0,0,0));
        RECT it;
        rr(dc, r, 8, mb, blend(mb, mt, 22), 1);
        for (i = 0; i < 3; i++)
        {
            it.left = r.left + 5; it.right = r.right - 5; it.top = r.top + 5 + i * 22; it.bottom = it.top + 20;
            if (i == 1) rr(dc, it, 6, blend(mb, mt, 10), blend(mb, mt, 10), 0);
            it.left += 8;
            txt(dc, i == 0 ? L"Open" : (i == 1 ? L"Copy" : L"Delete"), &it, f_small, mt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    /* scrollbar sample */
    r.left = x0 + w - 24; r.top = y0 + 288; r.right = x0 + w - 12; r.bottom = r.top + 74;
    fillc(dc, r, blend(win, tt, P.dark ? 8 : 5));
    { RECT th = { r.left + 2, r.top + 14, r.right - 2, r.top + 46 }; fillc(dc, th, blend(win, tt, P.dark ? 30 : 27)); }
}

/* ------------------------------------------------------ custom control */
static void ctl_notify(HWND h, int code)
{
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static int nav_count = 5;
static const WCHAR *nav_names[] = { L"Appearance", L"Elements", L"Sizes", L"Install files", L"Log" };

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
        return TRUE;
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
    if (page >= 0 && g_pagen[page] < 24) g_page[page][g_pagen[page]++] = c;
    return c;
}
static void cset(HWND h, int v) { Ctl *c = (Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA); c->val = v; InvalidateRect(h, NULL, FALSE); }
static int  cget(HWND h) { return ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->val; }
static void crange(HWND h, int lo, int hi) { Ctl *c = (Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA); c->min = lo; c->max = hi; }
static void cprimary(HWND h) { ((Ctl *)GetWindowLongPtrW(h, GWLP_USERDATA))->primary = 1; }

static HWND dlg(int id) { return GetDlgItem(g_hwnd, id); }

/* ------------------------------------------------------- registry */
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
    g.cap_btn = g.solid = g.mod_btn = g.edges = g.scroll = g.menus = g.ctrls = 1;
    g.cap_h = 32; g.cap_w = 46; g.border = 1; g.scr_w = 17;
}

static void load_cfg(void)
{
    HKEY k = NULL;
    NONCLIENTMETRICSW n = { sizeof(n) };
    defaults();
    RegOpenKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, KEY_READ, &k);
    g.theme = get_dword(k, L"Theme", 0);
    g.accent = get_dword(k, L"AccentIndex", 0);
    g.use_custom = get_dword(k, L"UseCustomAccent", 0);
    g.custom = get_dword(k, L"CustomAccent", g.custom);
    g.auto_text = get_dword(k, L"AutoText", 1);
    g.dark_from = get_dword(k, L"DarkFrom", 19);
    g.light_from = get_dword(k, L"LightFrom", 7);
    g.segoe = get_dword(k, L"UseSegoe", 0);
    g.cap_btn = get_dword(k, L"CaptionButtons", 1);
    g.solid = get_dword(k, L"SolidCaption", 1);
    g.mod_btn = get_dword(k, L"ModernButtons", 1);
    g.edges = get_dword(k, L"FlatEdges", 1);
    g.scroll = get_dword(k, L"ModernScroll", 1);
    g.menus = get_dword(k, L"ModernMenus", 1);
    g.ctrls = get_dword(k, L"ModernControls", 1);
    if (k) RegCloseKey(k);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(n), &n, 0))
    {
        g.cap_h = n.iCaptionHeight; g.cap_w = n.iCaptionWidth; g.border = n.iBorderWidth; g.scr_w = n.iScrollWidth;
    }
    if (g.cap_h < 18 || g.cap_h > 60) g.cap_h = 32;
    if (g.cap_w < 16 || g.cap_w > 80) g.cap_w = 46;
    if (g.border < 1 || g.border > 8) g.border = 1;
    if (g.scr_w < 10 || g.scr_w > 30) g.scr_w = 17;
}

static void push_to_controls(void)
{
    WCHAR b[16];
    cset(dlg(ID_THEME), g.theme);
    cset(dlg(ID_AUTOTEXT), g.auto_text);
    cset(dlg(ID_SEGOE), g.segoe);
    cset(dlg(ID_DARKFROM), g.dark_from); cset(dlg(ID_LIGHTFROM), g.light_from);
    cset(dlg(ID_CAPBTN), g.cap_btn); cset(dlg(ID_SOLID), g.solid); cset(dlg(ID_MODBTN), g.mod_btn);
    cset(dlg(ID_EDGES), g.edges); cset(dlg(ID_SCROLL), g.scroll); cset(dlg(ID_MENUS), g.menus); cset(dlg(ID_CTRLS), g.ctrls);
    cset(dlg(ID_CAPH), g.cap_h); cset(dlg(ID_CAPW), g.cap_w); cset(dlg(ID_BORDER), g.border); cset(dlg(ID_SCRW), g.scr_w);
    _snwprintf(b, 16, L"%02X%02X%02X", GetRValue(g.custom), GetGValue(g.custom), GetBValue(g.custom));
    g_loading = 1;
    SetWindowTextW(g_hex, b);
    g_loading = 0;
}

static void pull_from_controls(void)
{
    WCHAR b[32];
    unsigned long v;
    g.theme = cget(dlg(ID_THEME)); g.auto_text = cget(dlg(ID_AUTOTEXT)); g.segoe = cget(dlg(ID_SEGOE));
    g.dark_from = cget(dlg(ID_DARKFROM)); g.light_from = cget(dlg(ID_LIGHTFROM));
    g.cap_btn = cget(dlg(ID_CAPBTN)); g.solid = cget(dlg(ID_SOLID)); g.mod_btn = cget(dlg(ID_MODBTN));
    g.edges = cget(dlg(ID_EDGES)); g.scroll = cget(dlg(ID_SCROLL)); g.menus = cget(dlg(ID_MENUS)); g.ctrls = cget(dlg(ID_CTRLS));
    g.cap_h = cget(dlg(ID_CAPH)); g.cap_w = cget(dlg(ID_CAPW)); g.border = cget(dlg(ID_BORDER)); g.scr_w = cget(dlg(ID_SCRW));
    GetWindowTextW(g_hex, b, 32);
    { WCHAR *p = b; if (*p == L'#') p++; v = wcstoul(p, NULL, 16);
      if (wcslen(p) == 6) g.custom = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255); }
}

/* ------------------------------------------------- apply to system */
static void apply_cfg(void)
{
    HKEY k;
    NONCLIENTMETRICSW n = { sizeof(n) };
    int dark = effective_dark(), i;
    COLORREF accent = cur_accent();

    if (!RegCreateKeyExW(HKEY_CURRENT_USER, KEY_MODERN, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL))
    {
        set_dword(k, L"Enabled", 1);
        set_dword(k, L"Theme", g.theme); set_dword(k, L"AccentIndex", g.accent);
        set_dword(k, L"UseCustomAccent", g.use_custom); set_dword(k, L"CustomAccent", g.custom);
        set_dword(k, L"AutoText", g.auto_text); set_dword(k, L"DarkFrom", g.dark_from); set_dword(k, L"LightFrom", g.light_from);
        set_dword(k, L"UseSegoe", g.segoe);
        set_dword(k, L"CaptionButtons", g.cap_btn); set_dword(k, L"SolidCaption", g.solid);
        set_dword(k, L"ModernButtons", g.mod_btn); set_dword(k, L"FlatEdges", g.edges);
        set_dword(k, L"ModernScroll", g.scroll); set_dword(k, L"ModernMenus", g.menus); set_dword(k, L"ModernControls", g.ctrls);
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
        COLORREF title  = dark ? RGB(32,32,32) : RGB(243,243,243);
        COLORREF title2 = dark ? RGB(43,43,43) : RGB(250,250,250);
        COLORREF face   = dark ? RGB(43,43,43) : RGB(240,240,240);
        COLORREF win    = dark ? RGB(32,32,32) : RGB(255,255,255);
        COLORREF menu   = dark ? RGB(43,43,43) : RGB(252,252,252);
        COLORREF def    = dark ? RGB(255,255,255) : RGB(0,0,0);
        COLORREF ttxt   = g.auto_text ? text_on(title) : def;
        COLORREF ttxt2  = blend(title2, ttxt, 55);
        COLORREF ftxt   = g.auto_text ? text_on(face) : def;
        COLORREF wtxt   = g.auto_text ? text_on(win) : def;
        COLORREF mtxt   = g.auto_text ? text_on(menu) : def;
        COLORREF htxt   = g.auto_text ? text_on(accent) : RGB(255,255,255);

        c[0]=title; c[1]=title2; c[2]=ttxt; c[3]=ttxt2; c[4]=title; c[5]=title2;
        c[6]=title; c[7]=title2; c[8]=blend(face, ftxt, 45);
        c[9]=face; c[10]=win; c[11]=wtxt; c[12]=ftxt; c[13]=menu; c[14]=mtxt; c[15]=menu;
        c[16]=accent; c[17]=htxt;
        c[18]=blend(face, ftxt, 40); c[19]=blend(face, win, dark ? 25 : 100); c[20]=blend(face, win, dark ? 15 : 60);
        c[21]=blend(face, ftxt, dark ? 70 : 55); c[22]=blend(face, ftxt, 50);
        c[23]=blend(win, wtxt, dark ? 8 : 5); c[24]=accent; c[25]=accent;
        SetSysColors((int)(sizeof(idx) / sizeof(idx[0])), idx, c);
        logf_(L"Colours applied (%s theme, accent #%02X%02X%02X, auto text %s)", dark ? L"dark" : L"light",
              GetRValue(accent), GetGValue(accent), GetBValue(accent), g.auto_text ? L"on" : L"off");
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
    logf_(L"Done. Restart apps / the container to see everything.");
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
    {
        int autoOn = cget(dlg(ID_THEME)) == 2;
        for (i = 0; i < 4; i++) ShowWindow(g_autoLbl[i], autoOn ? SW_SHOW : SW_HIDE);
    }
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
    pull_from_controls();
    update_palette();
    relayout_page();
    InvalidateRect(g_hwnd, NULL, TRUE);
    {
        HWND c;
        for (c = GetWindow(g_hwnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) InvalidateRect(c, NULL, FALSE);
    }
}

static HWND mkedit(int x, int y, int w, int h, int id, DWORD extra, int page)
{
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | extra, x, y, w, h, g_hwnd, (HMENU)(INT_PTR)id, g_inst, NULL);
    SendMessageW(e, WM_SETFONT, (WPARAM)f_norm, TRUE);
    if (page >= 0 && g_pagen[page] < 24) g_page[page][g_pagen[page]++] = e;
    return e;
}

static void create_ui(void)
{
    int X = 224, W = 360, y;
    HWND h;

    f_norm  = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_bold  = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_head  = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    f_small = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    mk(T_NAV, L"", 0, 0, 200, 640, ID_NAV, -1);

    /* ---- Appearance ---- */
    y = 24;
    mk(T_LABEL, L"Appearance", X, y, W, 34, 0, PG_LOOK); ((Ctl *)GetWindowLongPtrW(g_page[PG_LOOK][0], GWLP_USERDATA))->val = 1; y += 44;
    mk(T_LABEL, L"Theme", X, y, W, 22, 0, PG_LOOK); y += 24;
    mk(T_CHOICE, L"Light|Dark|Auto (by time)", X, y, W, 36, ID_THEME, PG_LOOK); y += 46;
    g_autoLbl[0] = mk(T_SLIDER, L"Switch to dark at (hour)", X, y, W, 44, ID_DARKFROM, PG_LOOK); crange(g_autoLbl[0], 0, 23);
    g_autoLbl[1] = mk(T_SLIDER, L"Switch to light at (hour)", X, y + 48, W, 44, ID_LIGHTFROM, PG_LOOK); crange(g_autoLbl[1], 0, 23);
    g_autoLbl[2] = g_autoLbl[0]; g_autoLbl[3] = g_autoLbl[1];
    y += 100;
    mk(T_LABEL, L"Accent colour", X, y, W, 22, 0, PG_LOOK); y += 26;
    mk(T_SWATCH, L"", X - 8, y, W, 36, ID_SWATCH, PG_LOOK); y += 40;
    mk(T_LABEL, L"Custom colour (hex RRGGBB):", X, y + 4, 200, 22, 0, PG_LOOK);
    g_hex = mkedit(X + 206, y, 90, 24, ID_HEX, WS_BORDER | ES_UPPERCASE, PG_LOOK); y += 40;
    mk(T_SWITCH, L"Auto-adjust text colour to the background", X, y, W, 32, ID_AUTOTEXT, PG_LOOK); y += 36;
    mk(T_SWITCH, L"Use Segoe UI font (if installed)", X, y, W, 32, ID_SEGOE, PG_LOOK);

    /* ---- Elements ---- */
    y = 24;
    mk(T_LABEL, L"Elements", X, y, W, 34, 0, PG_ELEM); ((Ctl *)GetWindowLongPtrW(g_page[PG_ELEM][0], GWLP_USERDATA))->val = 1; y += 44;
    mk(T_LABEL, L"Choose which parts get the Windows 11 style.", X, y, W, 22, 0, PG_ELEM); ((Ctl *)GetWindowLongPtrW(g_page[PG_ELEM][1], GWLP_USERDATA))->val = 2; y += 34;
    mk(T_SWITCH, L"Title bar caption buttons (win32u.so)", X, y, W, 34, ID_CAPBTN, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Solid title bar, no gradient (win32u.so)", X, y, W, 34, ID_SOLID, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Buttons, check boxes, radio buttons (user32)", X, y, W, 34, ID_MODBTN, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Flat borders, text boxes, toolbars (user32+win32u)", X, y, W, 34, ID_EDGES, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Modern scroll bars and drop-down arrows (user32)", X, y, W, 34, ID_SCROLL, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Modern context and cascading menus (win32u.so)", X, y, W, 34, ID_MENUS, PG_ELEM); y += 38;
    mk(T_SWITCH, L"Progress bars, tabs, sliders, toolbars (comctl32)", X, y, W, 34, ID_CTRLS, PG_ELEM);

    /* ---- Sizes ---- */
    y = 24;
    mk(T_LABEL, L"Sizes", X, y, W, 34, 0, PG_SIZE); ((Ctl *)GetWindowLongPtrW(g_page[PG_SIZE][0], GWLP_USERDATA))->val = 1; y += 54;
    h = mk(T_SLIDER, L"Title bar height (px)", X, y, W, 44, ID_CAPH, PG_SIZE); crange(h, 24, 48); y += 62;
    h = mk(T_SLIDER, L"Caption button width (px)", X, y, W, 44, ID_CAPW, PG_SIZE); crange(h, 30, 60); y += 62;
    h = mk(T_SLIDER, L"Window border width (px)", X, y, W, 44, ID_BORDER, PG_SIZE); crange(h, 1, 6); y += 62;
    h = mk(T_SLIDER, L"Scroll bar width (px)", X, y, W, 44, ID_SCRW, PG_SIZE); crange(h, 10, 24);

    /* ---- Install ---- */
    y = 24;
    mk(T_LABEL, L"Install files", 224, y, 660, 34, 0, PG_FILES); ((Ctl *)GetWindowLongPtrW(g_page[PG_FILES][0], GWLP_USERDATA))->val = 1; y += 44;
    mk(T_LABEL, L"Replaces the DLLs in the Wine package and in every container. Originals are saved as .orig.", 224, y, 660, 22, 0, PG_FILES); ((Ctl *)GetWindowLongPtrW(g_page[PG_FILES][1], GWLP_USERDATA))->val = 2; y += 34;
    mk(T_SWITCH, L"comdlg32.dll   open / save dialog, recent names", 224, y, 560, 34, ID_C_COMDLG, PG_FILES); y += 38;
    mk(T_SWITCH, L"comctl32.dll   progress bars, tabs, sliders, toolbars", 224, y, 560, 34, ID_C_COMCTL, PG_FILES); y += 38;
    mk(T_SWITCH, L"user32.dll   buttons, scroll bars, edges, message boxes, icons", 224, y, 560, 34, ID_C_USER32, PG_FILES); y += 38;
    mk(T_SWITCH, L"win32u.so   title bar and menus  (ADVANCED, can break startup)", 224, y, 560, 34, ID_C_WIN32U, PG_FILES); y += 46;
    mk(T_LABEL, L"Extra Wine prefix folder (optional), for example Z:\\home\\xuser-2\\.wine", 224, y, 660, 22, 0, PG_FILES); ((Ctl *)GetWindowLongPtrW(g_page[PG_FILES][6], GWLP_USERDATA))->val = 2; y += 26;
    g_extra = mkedit(224, y, 560, 26, ID_EXTRA, WS_BORDER | ES_AUTOHSCROLL, PG_FILES); y += 44;
    h = mk(T_BUTTON, L"Install / Replace", 224, y, 180, 38, ID_INSTALL, PG_FILES); cprimary(h);
    mk(T_BUTTON, L"Verify", 414, y, 140, 38, ID_VERIFY, PG_FILES);
    mk(T_BUTTON, L"Restore originals", 564, y, 180, 38, ID_RESTORE, PG_FILES); y += 58;
    g_status = mk(T_LABEL, L"", 224, y, 660, 40, 0, PG_FILES);
    ((Ctl *)GetWindowLongPtrW(g_status, GWLP_USERDATA))->val = 2;

    /* ---- Log ---- */
    mk(T_LABEL, L"Log", 224, 24, 300, 34, 0, PG_LOG); ((Ctl *)GetWindowLongPtrW(g_page[PG_LOG][0], GWLP_USERDATA))->val = 1;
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
        else if (id == ID_HEX && code == EN_CHANGE) { if (!g_loading) { g.use_custom = 1; refresh_all(); } }
        else if (code == 0x300)
        {
            if (id == ID_SWATCH && g.use_custom == 0) { }
            refresh_all();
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

    /* "/auto": apply light/dark by time of day silently (for container startup) */
    if (cmd && wcsstr(cmd, L"/auto"))
    {
        if (g.theme == 2) apply_cfg();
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
    wc.hbrBackground = NULL;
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
        const WCHAR *chk[] = { L"i386-windows\\comdlg32.dll", L"x86_64-windows\\comdlg32.dll", L"i386-windows\\comctl32.dll", L"x86_64-windows\\comctl32.dll",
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
