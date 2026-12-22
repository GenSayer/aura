/* What the Windows port's secondary windows share (windows_win.h): the
 * AuTool window class and its list, controls with the port's font, text
 * measuring, the page blit, and the small dialogs the models wait for.
 *
 * The dialogs are windows with a message loop of their own, run by
 * run_dialog: the other windows of Aura are disabled and au_win.modal is
 * set until the dialog is answered. They use no dialog templates, whose
 * units follow a font the old systems lack; every control is measured in
 * the port's font instead. */
#include "windows_win.h"

#include "dither_win.h"

#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>

#define TOOL_CLASS "AuraTool"
#define PANE_CLASS "AuraPane"
#define DIALOG_CLASS "AuraDialog"

#define TICK_MS 250

static AuTool *tools;

/* ---- Text and pixels ---- */

void au_win_text_extent(HDC dc, const char *ansi, int len, SIZE *out)
{
    out->cx = out->cy = 0;
    if (au_win.win32s)
        GetTextExtentPointA(dc, ansi, len, out);
    else
        GetTextExtentPoint32A(dc, ansi, len, out);
}

int au_win_text_width(HWND hwnd, const char *ansi)
{
    HDC dc = GetDC(hwnd);
    HFONT old = au_win.ui_font ? SelectObject(dc, au_win.ui_font) : NULL;
    SIZE sz = {0, 0};
    au_win_text_extent(dc, ansi, (int)strlen(ansi), &sz);
    if (old)
        SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return sz.cx;
}

int au_win_line_height(HWND hwnd)
{
    HDC dc = GetDC(hwnd);
    HFONT old = au_win.ui_font ? SelectObject(dc, au_win.ui_font) : NULL;
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    if (old)
        SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return tm.tmHeight;
}

int au_win_text_height(HWND hwnd, const char *ansi, int width)
{
    HDC dc = GetDC(hwnd);
    HFONT old = au_win.ui_font ? SelectObject(dc, au_win.ui_font) : NULL;
    RECT r = {0, 0, width > 1 ? width : 1, 0};
    DrawTextA(dc, *ansi ? ansi : " ", -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_LEFT);
    if (old)
        SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return r.bottom;
}

/* ---- A 256-colour display ----
 * Windows would draw a 32-bit image there in its own 20 colours alone, so
 * Aura selects a palette of its own and gives Windows indices into it
 * (dither_win.h). Both are made at the first drawing. */

static HPALETTE palette;
static AuDither *dither;

static void palette_free(void)
{
    if (palette)
        DeleteObject(palette);
    palette = NULL;
    au_dither_free(dither);
    dither = NULL;
}

/* False: not such a display, or Windows refused. */
static bool palette_ready(HDC dc)
{
    if (!(GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) || GetDeviceCaps(dc, SIZEPALETTE) != 256)
        return false;
    if (palette)
        return true;
    const int n = AU_DITHER_STATIC;
    PALETTEENTRY own[2 * AU_DITHER_STATIC];
    if (GetSystemPaletteEntries(dc, 0, (UINT)n, own) != (UINT)n ||
        GetSystemPaletteEntries(dc, (UINT)(256 - n), (UINT)n, own + n) != (UINT)n)
        return false;
    uint8_t rgb[2 * AU_DITHER_STATIC][3];
    for (int i = 0; i < 2 * n; i++) {
        rgb[i][0] = own[i].peRed;
        rgb[i][1] = own[i].peGreen;
        rgb[i][2] = own[i].peBlue;
    }
    dither = au_dither_new(rgb);
    struct {
        WORD version, count;
        PALETTEENTRY e[256];
    } lp;
    lp.version = 0x300;
    lp.count = 256;
    for (int i = 0; i < 256; i++) {
        const uint8_t *c = au_dither_colour(dither, i);
        lp.e[i].peRed = c[0];
        lp.e[i].peGreen = c[1];
        lp.e[i].peBlue = c[2];
        /* Places of their own, in this order, so that Windows need not
         * translate the indices. */
        lp.e[i].peFlags = i < n || i >= 256 - n ? 0 : PC_NOCOLLAPSE;
    }
    palette = CreatePalette((const LOGPALETTE *)(const void *)&lp);
    if (!palette)
        palette_free();
    return palette != NULL;
}

void au_win_palette_message(HWND hwnd, UINT msg, WPARAM wp)
{
    switch (msg) {
    case WM_SYSCOLORCHANGE: /* some of the system's 20 follow its scheme */
    case WM_DISPLAYCHANGE:
        palette_free();
        RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
        return;
    case WM_PALETTECHANGED:
        if ((HWND)wp == hwnd || IsChild(hwnd, (HWND)wp))
            return; /* this window's own doing */
        break;
    case WM_QUERYNEWPALETTE: break;
    default: return;
    }
    /* Painting realizes the palette: in front it gets its colours, and
     * behind another window the nearest there are. */
    HDC dc = GetDC(hwnd);
    if (!dc)
        return;
    bool ready = palette_ready(dc);
    if (ready) {
        HPALETTE old = SelectPalette(dc, palette, FALSE);
        RealizePalette(dc);
        SelectPalette(dc, old, TRUE);
    }
    ReleaseDC(hwnd, dc);
    if (ready)
        RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

static void blit_dithered(HDC dc, const uint32_t *px, int stride, int w, int h, int x, int y)
{
    enum { BAND = 32 };
    struct {
        BITMAPINFOHEADER h;
        WORD index[256];
    } bmi;
    memset(&bmi.h, 0, sizeof bmi.h);
    bmi.h.biSize = sizeof bmi.h;
    bmi.h.biWidth = w;
    bmi.h.biPlanes = 1;
    bmi.h.biBitCount = 8;
    bmi.h.biCompression = BI_RGB;
    for (int i = 0; i < 256; i++)
        bmi.index[i] = (WORD)i;
    size_t row = ((size_t)w + 3) & ~(size_t)3;
    uint8_t *out = au_alloc(row * BAND);
    HPALETTE old = SelectPalette(dc, palette, FALSE);
    RealizePalette(dc);
    for (int at = 0; at < h; at += BAND) {
        int n = h - at < BAND ? h - at : BAND;
        for (int j = 0; j < n; j++)
            au_dither_row(dither, px + (size_t)(at + j) * (size_t)stride, w, x, y + at + j, out + (size_t)j * row);
        bmi.h.biHeight = -n; /* top-down */
        SetDIBitsToDevice(dc, x, y + at, (DWORD)w, (DWORD)n, 0, 0, 0, (UINT)n, out, (const BITMAPINFO *)(const void *)&bmi,
                          DIB_PAL_COLORS);
    }
    SelectPalette(dc, old, TRUE);
    au_free(out);
}

/* For Windows 3.1, whose GDI draws neither 32-bit images nor rows from the
 * top, and Win32s, which refuses DIB_PAL_COLORS: 24-bit images, or 8-bit
 * ones with the palette's own colours on a 256-colour display, with rows
 * from the bottom. px is the first pixel of a w by h part drawn at (x, y).
 * Each image stays under 64 KB, a segment of the 16-bit GDI. */
static void blit_win32s(HDC dc, bool dithered, const uint32_t *px, int stride, int w, int h, int x, int y)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD colour[256];
    } bmi;
    memset(&bmi, 0, sizeof bmi);
    size_t row = ((size_t)w * (dithered ? 1 : 3) + 3) & ~(size_t)3;
    int band = (int)(0xF000 / row);
    band = band < 1 ? 1 : band > h ? h : band;
    bmi.h.biSize = sizeof bmi.h;
    bmi.h.biWidth = w;
    bmi.h.biPlanes = 1;
    bmi.h.biBitCount = dithered ? 8 : 24;
    bmi.h.biCompression = BI_RGB;
    HPALETTE old = NULL;
    if (dithered) {
        for (int i = 0; i < 256; i++) {
            const uint8_t *c = au_dither_colour(dither, i);
            bmi.colour[i].rgbRed = c[0];
            bmi.colour[i].rgbGreen = c[1];
            bmi.colour[i].rgbBlue = c[2];
        }
        old = SelectPalette(dc, palette, FALSE);
        RealizePalette(dc);
    }
    uint8_t *out = au_calloc(row * (size_t)band);
    for (int at = 0; at < h; at += band) {
        int n = h - at < band ? h - at : band;
        for (int j = 0; j < n; j++) {
            const uint32_t *in = px + (size_t)(at + j) * (size_t)stride;
            uint8_t *o = out + (size_t)(n - 1 - j) * row;
            if (dithered) {
                au_dither_row(dither, in, w, x, y + at + j, o);
                continue;
            }
            for (int i = 0; i < w; i++, o += 3) {
                o[0] = (uint8_t)in[i];
                o[1] = (uint8_t)(in[i] >> 8);
                o[2] = (uint8_t)(in[i] >> 16);
            }
        }
        bmi.h.biHeight = n;
        SetDIBitsToDevice(dc, x, y + at, (DWORD)w, (DWORD)n, 0, 0, 0, (UINT)n, out,
                          (const BITMAPINFO *)(const void *)&bmi, DIB_RGB_COLORS);
    }
    au_free(out);
    if (dithered)
        SelectPalette(dc, old, TRUE);
}

void au_win_blit(HDC dc, const void *bits, int width, int height, const RECT *area)
{
    int x0 = area->left > 0 ? area->left : 0, y0 = area->top > 0 ? area->top : 0;
    int x1 = area->right < width ? area->right : width, y1 = area->bottom < height ? area->bottom : height;
    if (x1 <= x0 || y1 <= y0)
        return;
    bool dithered = palette_ready(dc);
    if (au_win.win32s) {
        blit_win32s(dc, dithered, (const uint32_t *)bits + (size_t)y0 * (size_t)width + x0, width, x1 - x0, y1 - y0,
                    x0, y0);
        return;
    }
    if (dithered) {
        blit_dithered(dc, (const uint32_t *)bits + (size_t)y0 * (size_t)width + x0, width, x1 - x0, y1 - y0, x0, y0);
        return;
    }
    /* A DIB of just the rows to draw. Naming rows of the whole top-down
     * image by SetDIBitsToDevice's source y does not work: Windows 95
     * and NT 3.51 count them from the other end than later systems. */
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -(y1 - y0); /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    const char *rows = (const char *)bits + (size_t)y0 * (size_t)width * 4;
    SetDIBitsToDevice(dc, x0, y0, (DWORD)(x1 - x0), (DWORD)(y1 - y0), x0, 0, 0, (UINT)(y1 - y0), rows, &bmi,
                      DIB_RGB_COLORS);
}

void au_win_set_text(HWND hwnd, const char *utf8)
{
    char *a = au_win_to_ansi(utf8 ? utf8 : "");
    int n = GetWindowTextLengthA(hwnd);
    char *old = au_alloc((size_t)n + 1);
    old[0] = 0;
    GetWindowTextA(hwnd, old, n + 1);
    if (strcmp(old, a))
        SetWindowTextA(hwnd, a);
    au_free(old);
    au_free(a);
}

char *au_win_get_text(HWND hwnd)
{
    int n = GetWindowTextLengthA(hwnd);
    char *a = au_alloc((size_t)n + 1);
    a[0] = 0;
    GetWindowTextA(hwnd, a, n + 1);
    char *u = au_win_from_ansi(a);
    au_free(a);
    return u;
}

/* '&' doubled, so a button shows it instead of underlining a letter. */
static char *button_text(const char *utf8)
{
    AuBuf b;
    au_buf_init(&b);
    for (const char *p = utf8; *p; p++) {
        if (*p == '&')
            au_buf_append(&b, "&", 1);
        au_buf_append(&b, p, 1);
    }
    char *a = au_win_to_ansi(au_buf_cstr(&b));
    au_buf_free(&b);
    return a;
}

/* The screen less the taskbar; the whole screen on NT 3.51, which has
 * none. */
static RECT work_area(void)
{
    RECT r = {0, 0, 0, 0};
    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &r, 0) || r.right <= r.left || r.bottom <= r.top) {
        r.left = r.top = 0;
        r.right = GetSystemMetrics(SM_CXSCREEN);
        r.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    return r;
}

void au_win_fit(HWND hwnd)
{
    RECT a = work_area(), r;
    GetWindowRect(hwnd, &r);
    int w = r.right - r.left, h = r.bottom - r.top, x = r.left, y = r.top;
    if (w > a.right - a.left)
        w = a.right - a.left;
    if (h > a.bottom - a.top)
        h = a.bottom - a.top;
    if (x + w > a.right)
        x = a.right - w;
    if (y + h > a.bottom)
        y = a.bottom - h;
    if (x < a.left)
        x = a.left;
    if (y < a.top)
        y = a.top;
    if (x != r.left || y != r.top || w != r.right - r.left || h != r.bottom - r.top)
        SetWindowPos(hwnd, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

HWND au_win_control(HWND parent, const char *cls, const char *text, DWORD style, DWORD ex, int id)
{
    char *a = !_stricmp(cls, "BUTTON") ? button_text(text ? text : "") : au_win_to_ansi(text ? text : "");
    if (!_stricmp(cls, "STATIC"))
        style |= SS_NOPREFIX;
    HWND h = CreateWindowExA(ex, cls, a, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent, (HMENU)(INT_PTR)id,
                             au_win.inst, NULL);
    au_free(a);
    if (h && au_win.ui_font)
        SendMessageA(h, WM_SETFONT, (WPARAM)au_win.ui_font, FALSE);
    au_win_dark_control(h);
    return h;
}

/* ---- Tools ---- */

AuTool *au_win_tools(void)
{
    return tools;
}

AuTool *au_win_tool_of(HWND hwnd)
{
    for (AuTool *t = tools; hwnd && t; t = t->next)
        if (t->hwnd && (t->hwnd == hwnd || IsChild(t->hwnd, hwnd)))
            return t;
    return NULL;
}

/* Labels, check boxes and read-only fields on the button colour: NT 3.51
 * paints them on the window colour otherwise. */
static LRESULT label_color(HDC dc)
{
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
}

static LRESULT CALLBACK tool_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    AuTool *t = (AuTool *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (!t)
        return DefWindowProcA(hwnd, msg, wp, lp);
    if (au_win.wheel_msg && msg == au_win.wheel_msg) { /* IntelliPoint on Windows 95 */
        msg = AU_WM_MOUSEWHEEL;
        wp = MAKEWPARAM(0, (WORD)wp);
    }
    au_win_palette_message(hwnd, msg, wp);
    LRESULT dark;
    if (au_win_dark_message(hwnd, msg, wp, lp, &dark))
        return dark;
    switch (msg) {
    case WM_QUERYNEWPALETTE: return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) {
            HWND f = GetFocus();
            if (f && IsChild(hwnd, f))
                t->focus = f;
        }
        break;
    case WM_SETFOCUS:
        if (t->focus && IsWindow(t->focus) && IsWindowEnabled(t->focus))
            SetFocus(t->focus);
        break;
    case WM_CLOSE:
        if (au_win.modal)
            return 0;
        break;
    case WM_NCDESTROY: {
        AuTool **pp = &tools;
        while (*pp && *pp != t)
            pp = &(*pp)->next;
        if (*pp)
            *pp = t->next;
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);
        t->hwnd = NULL;
        if (t->destroyed)
            t->destroyed(t);
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: return label_color((HDC)wp);
    default: break;
    }
    /* The menu bar's shortcuts work here too. */
    if (msg == WM_COMMAND && !lp && LOWORD(wp) >= AU_ID_CMD) {
        au_win_command(au_win_front(), LOWORD(wp));
        return 0;
    }
    if (t->proc) {
        bool done = false;
        LRESULT r = t->proc(t, msg, wp, lp, &done);
        if (done)
            return r;
    }
    if (msg == WM_ERASEBKGND && au_win_dark_erase(hwnd, (HDC)wp))
        return 1;
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK pane_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    LRESULT dark;
    if (au_win_dark_message(hwnd, msg, wp, lp, &dark))
        return dark;
    if (msg == WM_ERASEBKGND && au_win_dark_erase(hwnd, (HDC)wp))
        return 1;
    switch (msg) {
    case WM_COMMAND:
    case AU_WM_MOUSEWHEEL:
        return SendMessageA(GetParent(hwnd), msg, wp, lp);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: return label_color((HDC)wp);
    case WM_VSCROLL: return SendMessageA(GetParent(hwnd), msg, wp, (LPARAM)hwnd);
    default: return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

HWND au_win_pane(HWND parent, DWORD style)
{
    HWND h = CreateWindowA(PANE_CLASS, "", WS_CHILD | WS_CLIPCHILDREN | style, 0, 0, 10, 10, parent, NULL,
                           au_win.inst, NULL);
    au_win_dark_control(h); /* its scroll bar */
    return h;
}

bool au_win_tool_create(AuTool *t, const char *title, DWORD style, int x, int y, int width, int height)
{
    RECT r = {0, 0, width, height};
    AdjustWindowRect(&r, style, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    char *a = au_win_to_ansi(title);
    t->hwnd = CreateWindowA(TOOL_CLASS, a, style | WS_CLIPCHILDREN, x, y, w, h, NULL, NULL, au_win.inst, NULL);
    au_free(a);
    if (!t->hwnd)
        return false;
    au_win_dark_window(t->hwnd);
    /* CW_USEDEFAULT cascades off small screens, and a place saved on a
     * larger screen, or on one since unplugged, may be off this one. A
     * place on a second screen that is there is kept. */
    RECT wr, work = work_area();
    GetWindowRect(t->hwnd, &wr);
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    bool second = x != CW_USEDEFAULT && vw > 0 && (wr.left >= work.right || wr.left < work.left) && wr.left >= vx &&
                  wr.left + 40 < vx + vw && wr.top >= 0 && wr.top + 40 < work.bottom;
    if (!second)
        au_win_fit(t->hwnd);
    SetWindowLongPtrA(t->hwnd, GWLP_USERDATA, (LONG_PTR)t);
    t->next = tools;
    tools = t;
    return true;
}

void au_win_tool_show(AuTool *t)
{
    ShowWindow(t->hwnd, IsIconic(t->hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(t->hwnd);
}

bool au_win_tool_filter(MSG *m)
{
    AuTool *t = m->hwnd ? au_win_tool_of(m->hwnd) : NULL;
    if (!t || au_win.modal)
        return false;
    if (au_win_translate_accel(t->hwnd, m))
        return true;
    return t->filter && t->filter(t, m);
}

void au_win_tools_tick(void)
{
    static uint32_t last;
    uint32_t now = au_win_ms();
    if (!tools || now - last < TICK_MS)
        return;
    last = now;
    /* A tick changes its own window only; no tool closes in it. */
    for (AuTool *t = tools; t; t = t->next)
        if (t->tick)
            t->tick(t);
}

void au_win_tools_close(void)
{
    while (tools)
        DestroyWindow(tools->hwnd);
}

/* ---- Scroll bars ---- */

/* Win32s: what each bar was last given. A window that is gone leaves its
 * place to the next one. */
#define BARS 32
static struct {
    HWND hwnd;
    int bar;
    SCROLLINFO si;
    int last;  /* the greatest position: the range without the page */
    int shift; /* the bar has positions >> shift */
} bars[BARS];

static int bar_of(HWND hwnd, int bar)
{
    for (int i = 0; i < BARS; i++)
        if (bars[i].hwnd == hwnd && bars[i].bar == bar)
            return i;
    return -1;
}

void au_win_set_scroll(HWND hwnd, int bar, const SCROLLINFO *si)
{
    int i = -1;
    if (au_win.win32s && (i = bar_of(hwnd, bar)) < 0) {
        for (i = BARS - 1; i >= 0 && bars[i].hwnd && IsWindow(bars[i].hwnd); i--)
            ;
    }
    if (i < 0) {
        SetScrollInfo(hwnd, bar, si, TRUE);
        return;
    }
    SCROLLINFO s = *si;
    if (s.nPage && s.nMax >= (int)s.nPage - 1)
        s.nMax -= (int)s.nPage - 1;
    int shift = 0;
    while (s.nMax >> shift > 0x7FFF)
        shift++;
    bars[i].hwnd = hwnd;
    bars[i].bar = bar;
    bars[i].si = *si;
    bars[i].last = s.nMax;
    bars[i].shift = shift;
    s.nMax >>= shift;
    s.nPos >>= shift;
    s.nPage = 0;
    SetScrollInfo(hwnd, bar, &s, TRUE);
}

void au_win_get_scroll(HWND hwnd, int bar, WPARAM wp, SCROLLINFO *si)
{
    int i = au_win.win32s ? bar_of(hwnd, bar) : -1;
    memset(si, 0, sizeof *si);
    si->cbSize = sizeof *si;
    si->fMask = SIF_ALL;
    if (i < 0) {
        GetScrollInfo(hwnd, bar, si);
        return;
    }
    *si = bars[i].si;
    /* The thumb's place comes with the message; its end is the end. */
    int to = (int)HIWORD(wp);
    si->nTrackPos = to >= bars[i].last >> bars[i].shift ? bars[i].last : to << bars[i].shift;
}

/* ---- Dialogs ---- */

typedef struct Dialog {
    HWND hwnd;
    HWND edit; /* ask_text and show_text */
    HWND before; /* what had the keyboard */
    bool done, ok;
} Dialog;

static LRESULT CALLBACK dialog_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Dialog *d = (Dialog *)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    if (d && msg == WM_COMMAND && HIWORD(wp) == BN_CLICKED && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        d->ok = LOWORD(wp) == IDOK;
        d->done = true;
        return 0;
    }
    if (d && msg == WM_CLOSE) {
        d->done = true;
        return 0;
    }
    if (d && msg == DM_GETDEFID)
        return MAKELONG(IDOK, DC_HASDEFID);
    LRESULT dark;
    if (au_win_dark_message(hwnd, msg, wp, lp, &dark))
        return dark;
    if (msg == WM_ERASEBKGND && au_win_dark_erase(hwnd, (HDC)wp))
        return 1;
    if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN)
        return label_color((HDC)wp);
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* Registers wc with Aura's icon, large and small: the small one is the
 * 16-pixel art, not the 32-pixel one shrunk (the title bar and the
 * taskbar of Windows 95, NT 4 and later). NT 3.51 shows only the large. */
bool au_win_register_class(WNDCLASSA *wc)
{
    HICON big = LoadIconA(au_win.inst, MAKEINTRESOURCEA(1));
    int sm = GetSystemMetrics(SM_CXSMICON);
    HICON small = big ? (HICON)LoadImageA(au_win.inst, MAKEINTRESOURCEA(1), IMAGE_ICON, sm > 0 ? sm : 16,
                                          sm > 0 ? sm : 16, 0)
                      : NULL;
    wc->hIcon = big ? big : LoadIconA(NULL, IDI_APPLICATION);
    WNDCLASSEXA ex;
    memset(&ex, 0, sizeof ex);
    ex.cbSize = sizeof ex;
    ex.style = wc->style;
    ex.lpfnWndProc = wc->lpfnWndProc;
    ex.hInstance = wc->hInstance;
    ex.hIcon = wc->hIcon;
    ex.hIconSm = small;
    ex.hCursor = wc->hCursor;
    ex.hbrBackground = wc->hbrBackground;
    ex.lpszClassName = wc->lpszClassName;
    if (RegisterClassExA(&ex))
        return true;
    return RegisterClassA(wc) != 0;
}

bool au_win_tools_register(void)
{
    static const struct {
        const char *name;
        WNDPROC proc;
    } cls[] = {{TOOL_CLASS, tool_proc}, {PANE_CLASS, pane_proc}, {DIALOG_CLASS, dialog_proc}};
    for (size_t i = 0; i < sizeof cls / sizeof cls[0]; i++) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = cls[i].proc;
        wc.hInstance = au_win.inst;
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = cls[i].name;
        if (!au_win_register_class(&wc))
            return false;
    }
    return true;
}

static bool dialog_open(Dialog *d, HWND owner, const char *title)
{
    memset(d, 0, sizeof *d);
    char *a = au_win_to_ansi(title);
    d->hwnd = CreateWindowExA(WS_EX_DLGMODALFRAME, DIALOG_CLASS, a, WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, 100, 100,
                              owner, NULL, au_win.inst, NULL);
    au_free(a);
    if (!d->hwnd)
        return false;
    SetWindowLongPtrA(d->hwnd, GWLP_USERDATA, (LONG_PTR)d);
    au_win_dark_window(d->hwnd);
    return true;
}

/* OK (and Cancel) at the bottom right of a dialog width by y pixels so
 * far; sizes the dialog and centres it over its owner. */
static void dialog_finish(Dialog *d, HWND owner, int width, int y, bool cancel)
{
    int lh = au_win_line_height(d->hwnd), bh = lh + 10, bw = au_win_text_width(d->hwnd, "Cancel") + 36;
    int x = width - 10 - bw;
    HWND ok = au_win_control(d->hwnd, "BUTTON", "OK", BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP, 0, IDOK);
    if (cancel) {
        HWND c = au_win_control(d->hwnd, "BUTTON", "Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0, IDCANCEL);
        MoveWindow(c, x, y, bw, bh, FALSE);
        x -= bw + 8;
    }
    MoveWindow(ok, x, y, bw, bh, FALSE);
    RECT r = {0, 0, width, y + bh + 10}, o = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    RECT work = work_area();
    int sw = work.right, sh = work.bottom;
    AdjustWindowRectEx(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    if (owner && !IsIconic(owner))
        GetWindowRect(owner, &o);
    int w = r.right - r.left, h = r.bottom - r.top;
    int px = (o.left + o.right - w) / 2, py = (o.top + o.bottom - h) / 2;
    if (px + w > sw)
        px = sw - w;
    if (py + h > sh)
        py = sh - h;
    MoveWindow(d->hwnd, px < work.left ? work.left : px, py < work.top ? work.top : py, w, h, FALSE);
}

/* Destroys hwnd, with what it owns and holds, without its own procedure:
 * that would free the model's part, which code on the stack may use. */
static void drop_window(HWND hwnd)
{
    if (!hwnd)
        return;
    SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)DefWindowProcA);
    DestroyWindow(hwnd);
}

void au_win_drop_windows(void)
{
    for (AuTool *t = tools; t; t = t->next)
        drop_window(t->hwnd);
    for (AuWin *w = au_win.wins; w; w = w->next)
        drop_window(w->hwnd);
    drop_window(au_win.msg_hwnd);
}

void au_win_enable_windows(bool on)
{
    for (AuWin *w = au_win.wins; w; w = w->next)
        EnableWindow(w->hwnd, on);
    for (AuTool *t = tools; t; t = t->next)
        EnableWindow(t->hwnd, on);
    if (au_win.find_dlg)
        EnableWindow(au_win.find_dlg, on);
}

/* Runs the dialog until it is answered; the caller then reads its
 * controls and calls dialog_close. */
static void run_dialog(Dialog *d, HWND focus)
{
    au_win_modal_begin();
    d->before = GetFocus();
    au_win_enable_windows(false);
    ShowWindow(d->hwnd, SW_SHOW);
    SetForegroundWindow(d->hwnd);
    SetFocus(focus);
    MSG m;
    while (!d->done) {
        BOOL r = GetMessageA(&m, NULL, 0, 0);
        if (r <= 0) {
            if (r == 0)
                PostQuitMessage((int)m.wParam);
            break;
        }
        if (!IsDialogMessageA(d->hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
}

static void dialog_close(Dialog *d, HWND owner)
{
    /* Enabled first, so Windows gives the keyboard back to the owner and
     * not to another program. */
    au_win_enable_windows(true);
    DestroyWindow(d->hwnd);
    if (owner)
        SetForegroundWindow(owner);
    if (d->before && IsWindow(d->before))
        SetFocus(d->before);
    au_win_modal_end();
}

char *au_win_ask_text(HWND owner, const char *title, const char *prompt, const char *initial)
{
    Dialog d;
    if (au_win.modal || !dialog_open(&d, owner, title))
        return NULL;
    int lh = au_win_line_height(d.hwnd), width = 340;
    char *pa = au_win_to_ansi(prompt ? prompt : "");
    int ph = au_win_text_height(d.hwnd, pa, width - 20);
    au_free(pa);
    MoveWindow(au_win_control(d.hwnd, "STATIC", prompt, SS_LEFT, 0, -1), 10, 10, width - 20, ph, FALSE);
    d.edit = au_win_control(d.hwnd, "EDIT", initial, ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 10);
    MoveWindow(d.edit, 10, 14 + ph, width - 20, lh + 8, FALSE);
    SendMessageA(d.edit, EM_SETSEL, 0, (LPARAM)-1);
    dialog_finish(&d, owner, width, 14 + ph + lh + 8 + 12, true);
    run_dialog(&d, d.edit);
    char *out = d.ok ? au_win_get_text(d.edit) : NULL;
    dialog_close(&d, owner);
    return out;
}

int au_win_choose(HWND owner, const char *title, const char *const *items, int n, int current)
{
    Dialog d;
    HWND radio[16];
    if (n > 16)
        n = 16;
    if (au_win.modal || n <= 0 || !dialog_open(&d, owner, title))
        return -1;
    int lh = au_win_line_height(d.hwnd), width = 240, y = 12;
    for (int i = 0; i < n; i++) {
        char *a = au_win_to_ansi(items[i]);
        int w = au_win_text_width(d.hwnd, a) + 50;
        au_free(a);
        if (w > width)
            width = w;
    }
    for (int i = 0; i < n; i++) {
        radio[i] = au_win_control(d.hwnd, "BUTTON", items[i],
                                  BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP | WS_TABSTOP : 0), 0, 10 + i);
        MoveWindow(radio[i], 14, y, width - 28, lh + 4, FALSE);
        y += lh + 8;
    }
    int sel = current >= 0 && current < n ? current : 0;
    if (current >= 0)
        SendMessageA(radio[sel], BM_SETCHECK, BST_CHECKED, 0);
    dialog_finish(&d, owner, width, y + 8, true);
    run_dialog(&d, radio[sel]);
    int out = -1;
    for (int i = 0; d.ok && i < n; i++)
        if (SendMessageA(radio[i], BM_GETCHECK, 0, 0) == BST_CHECKED)
            out = i;
    dialog_close(&d, owner);
    return out;
}

int au_win_message(HWND owner, const char *text, UINT type)
{
    enum { ICON = 32, MARGIN = 14, WIDEST = 380 };
    Dialog d;
    char *a = au_win_to_ansi(text);
    bool cancel = (type & 0xF) == MB_OKCANCEL;
    if (!dialog_open(&d, owner, "Aura")) {
        int r = MessageBoxA(owner, a, "Aura", type);
        au_free(a);
        return r;
    }
    /* As wide as the longest line, up to WIDEST, where lines wrap. */
    int w = 150;
    for (char *line = a; line;) {
        char *end = strchr(line, '\n');
        if (end)
            *end = 0;
        int lw = au_win_text_width(d.hwnd, line) + 4;
        w = lw > w ? lw : w;
        if (end)
            *end = '\n';
        line = end ? end + 1 : NULL;
    }
    w = w > WIDEST ? WIDEST : w;
    int x = MARGIN + ICON + MARGIN, h = au_win_text_height(d.hwnd, a, w), room = h > ICON ? h : ICON;
    au_free(a);
    HWND icon = au_win_control(d.hwnd, "STATIC", NULL, SS_ICON, 0, -1);
    SendMessageA(icon, STM_SETICON,
                 (WPARAM)LoadIconA(NULL, (type & 0xF0) == MB_ICONQUESTION ? IDI_QUESTION : IDI_ASTERISK), 0);
    SetWindowPos(icon, NULL, MARGIN, MARGIN, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    HWND label = au_win_control(d.hwnd, "STATIC", text, SS_LEFT, 0, -1);
    MoveWindow(label, x, MARGIN + (room - h) / 2, w, h, FALSE);
    dialog_finish(&d, owner, x + w + MARGIN, MARGIN + room + MARGIN, cancel);
    MessageBeep(type & 0xF0);
    run_dialog(&d, GetDlgItem(d.hwnd, IDOK));
    /* With OK alone, every way out is OK, as in the system's. */
    int r = d.ok || !cancel ? IDOK : IDCANCEL;
    dialog_close(&d, owner);
    return r;
}

static char *with_crlf(const char *utf8)
{
    AuBuf b;
    au_buf_init(&b);
    for (const char *p = utf8; *p; p++) {
        if (*p == '\n' && (p == utf8 || p[-1] != '\r'))
            au_buf_append(&b, "\r", 1);
        au_buf_append(&b, p, 1);
    }
    char *a = au_win_to_ansi(au_buf_cstr(&b));
    au_buf_free(&b);
    return a;
}

void au_win_show_text(HWND owner, const char *title, const char *text)
{
    Dialog d;
    if (au_win.modal || !dialog_open(&d, owner, title))
        return;
    int lh = au_win_line_height(d.hwnd), width = 440, height = lh * 14;
    d.edit = au_win_control(d.hwnd, "EDIT", NULL, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                            WS_EX_CLIENTEDGE, 10);
    MoveWindow(d.edit, 10, 10, width - 20, height, FALSE);
    char *a = with_crlf(text ? text : "");
    SetWindowTextA(d.edit, a);
    au_free(a);
    dialog_finish(&d, owner, width, 10 + height + 10, false);
    run_dialog(&d, GetDlgItem(d.hwnd, IDOK));
    dialog_close(&d, owner);
}

/* ---- System dialogs ---- */

/* SHBrowseForFolder's, once its dialog is made. */
static int CALLBACK folder_made(HWND hwnd, UINT msg, LPARAM lp, LPARAM data)
{
    (void)lp;
    (void)data;
    if (msg == BFFM_INITIALIZED)
        au_win_dark_dialog(hwnd);
    return 0;
}

char *au_win_choose_folder(HWND owner, const char *title, const char *current)
{
    char path[MAX_PATH] = "";
    char *ta = au_win_to_ansi(title);
    bool ok = false;
    if (au_win.modal) {
        au_free(ta);
        return NULL;
    }
    au_win_modal_begin();
    if (au_win.explorer) {
        BROWSEINFOA bi;
        char display[MAX_PATH];
        memset(&bi, 0, sizeof bi);
        bi.hwndOwner = owner;
        bi.pszDisplayName = display;
        bi.lpszTitle = ta;
        bi.ulFlags = BIF_RETURNONLYFSDIRS;
        if (au_win.dark_ui)
            bi.lpfn = folder_made;
        LPITEMIDLIST id = SHBrowseForFolderA(&bi);
        if (id) {
            ok = SHGetPathFromIDListA(id, path);
            LPMALLOC m;
            if (SUCCEEDED(SHGetMalloc(&m))) {
                m->lpVtbl->Free(m, (void *)id);
                m->lpVtbl->Release(m);
            }
        }
    } else {
        /* NT 3.51 exports SHBrowseForFolder without making it work: a
         * file dialog, whose folder is taken. */
        OPENFILENAMEA ofn;
        char *ca = au_win_to_ansi(current ? current : "");
        memset(&ofn, 0, sizeof ofn);
        snprintf(path, sizeof path, "folder");
        ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
        ofn.hwndOwner = owner;
        ofn.lpstrFile = path;
        ofn.nMaxFile = sizeof path;
        ofn.lpstrInitialDir = *ca ? ca : NULL;
        ofn.lpstrTitle = ta;
        ofn.lpstrFilter = "Folders\0*.\0";
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOTESTFILECREATE;
        ok = GetSaveFileNameA(&ofn);
        au_free(ca);
        if (ok && ofn.nFileOffset > 0 && ofn.nFileOffset < sizeof path) {
            path[ofn.nFileOffset] = 0;
            size_t n = strlen(path);
            if (n > 3 && path[n - 1] == '\\')
                path[n - 1] = 0;
        }
    }
    au_win_modal_end();
    au_free(ta);
    return ok && *path ? au_win_from_ansi(path) : NULL;
}

void au_win_save_text(HWND owner, const char *title, const char *name, const char *text, size_t len)
{
    char path[MAX_PATH];
    if (au_win.modal)
        return;
    char *ta = au_win_to_ansi(title ? title : "Save"), *na = au_win_to_ansi(name ? name : "");
    snprintf(path, sizeof path, "%s", na);
    au_win_short_suggestion(path, sizeof path);
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hwndOwner = owner;
    ofn.lpstrFile = path;
    ofn.nMaxFile = sizeof path;
    ofn.lpstrTitle = ta;
    ofn.lpstrFilter = "Text Files\0*.txt\0All Files\0*.*\0";
    ofn.lpstrDefExt = "txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    au_win_modal_begin();
    BOOL ok = GetSaveFileNameA(&ofn);
    au_win_modal_end();
    au_free(ta);
    au_free(na);
    if (ok && !au_win_write_file(path, text, len))
        au_win_notice(owner, "The file could not be saved.", NULL);
}

/* ---- Opening ---- */

void au_win_open_url(const char *url, bool new_tab)
{
    if (!au_win.started || au_win.quitting || au_win.modal)
        return;
    AuCommandState st;
    au_win_command_state(&st);
    au_command_open_url(&st, au_win_command_host(), url, new_tab);
    AuWin *w = au_win_front();
    if (w)
        SetForegroundWindow(w->hwnd);
    au_win_kick();
}

bool au_win_show_window(AuWindowKind kind)
{
    switch (kind) {
    case AU_WINDOW_ABOUT: au_win_about_show(); return true;
    case AU_WINDOW_PREFERENCES: au_win_prefs_show(); return true;
    case AU_WINDOW_HISTORY: au_win_list_show(AU_LIST_HISTORY); return true;
    case AU_WINDOW_BOOKMARKS: au_win_list_show(AU_LIST_BOOKMARKS); return true;
    case AU_WINDOW_DOWNLOADS: au_win_list_show(AU_LIST_DOWNLOADS); return true;
    case AU_WINDOW_COOKIES: au_win_list_show(AU_LIST_COOKIES); return true;
    case AU_WINDOW_PAGE_SOURCE: au_win_devwin_show(AU_DEVWIN_SOURCE); return true;
    case AU_WINDOW_CONSOLE: au_win_devwin_show(AU_DEVWIN_CONSOLE); return true;
    case AU_WINDOW_NETWORK: au_win_devwin_show(AU_DEVWIN_NETWORK); return true;
    case AU_WINDOW_PERFORMANCE: au_win_devwin_show(AU_DEVWIN_PERF); return true;
    case AU_WINDOW_SYSTEM_STATUS: au_win_devwin_show(AU_DEVWIN_STATUS); return true;
    case AU_WINDOW_REPORT: au_win_devwin_show(AU_DEVWIN_REPORT); return true;
    case AU_WINDOW_TIMING_TEST:
    case AU_WINDOW_PAINT_BENCHMARK:
        /* Mac shell instrumentation, not yet in shared code, as in the
         * GTK4 port. */
        MessageBeep(MB_OK);
        return true;
    default: return false;
    }
}
