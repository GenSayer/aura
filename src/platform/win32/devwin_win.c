/* The developer windows: Page Source, Console, Network, Performance,
 * System Status and Report a Problem.
 *
 * The model (src/browser/devwin_model.h) holds the text, the parts of the
 * window and their rectangles, the buttons and toggles, the filter field
 * and the Console's input line. This file paints the model with the
 * engine's canvas into a 32-bit image, shown with au_win_blit, and places
 * real controls over it at the model's rectangles: the push buttons, the
 * tool band's check boxes and radio buttons, and a scroll bar for each
 * text pane. The bands are drawn in the system's colours, as the controls
 * are. The window itself keeps the keyboard; a control gives it back when
 * it is clicked. */
#include "windows_win.h"

#include "browser/chrome.h"

#include <string.h>

enum { ID_BUTTON = 100, ID_TOGGLE = 120, DRAG_TIMER = 1 };

typedef struct DevWin {
    AuTool t; /* first */
    AuDevWin m;
    HWND vscroll, dscroll;
    HWND buttons[AU_DEVWIN_MAX_BUTTONS], toggles[AU_DEVWIN_MAX_TOGGLES];
    int nbuttons, ntoggles;
    int footer_x; /* after the last button */
    void *bits;   /* the painted window, m.width by m.height */
    int bits_w, bits_h;
    bool dirty; /* paint the model again before showing bits */
    char dbcs_lead;
    /* The mouse. */
    int clicks;
    uint32_t click_ms;
    int click_x, click_y, mouse_x, mouse_y;
    AuDevWinPane drag_pane;
    bool dragging;
} DevWin;

static DevWin *g_dev[AU_DEVWIN_KINDS];

static void bell(void)
{
    MessageBeep(MB_OK);
}

/* ---- The controls from the model ---- */

static void set_bar(HWND bar, const AuTextView *tv)
{
    if (!bar)
        return;
    int page = tv->visible_rows > 0 ? tv->visible_rows : 1;
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMax = (int)au_textview_max_top(tv) + page - 1;
    si.nPage = (UINT)page;
    si.nPos = (int)tv->top;
    SetScrollInfo(bar, SB_CTL, &si, TRUE);
}

/* After the model changed: the scroll bars, the toggles and the pixels. */
static void update(DevWin *dw)
{
    set_bar(dw->vscroll, &dw->m.tv);
    set_bar(dw->dscroll, &dw->m.dv);
    for (int i = 0; i < dw->ntoggles; i++) {
        WPARAM on = dw->m.toggle_on[i] ? BST_CHECKED : BST_UNCHECKED;
        if ((WPARAM)SendMessageA(dw->toggles[i], BM_GETCHECK, 0, 0) != on)
            SendMessageA(dw->toggles[i], BM_SETCHECK, on, 0);
    }
    dw->dirty = true;
    InvalidateRect(dw->t.hwnd, NULL, FALSE);
}

static int label_width(DevWin *dw, HWND h)
{
    char *u = au_win_get_text(h), *a = au_win_to_ansi(u);
    int w = au_win_text_width(dw->t.hwnd, a);
    au_free(a);
    au_free(u);
    return w;
}

/* The controls at the model's rectangles, wider where the system's font
 * needs it. */
static void place(DevWin *dw)
{
    AuDevWinAreas a;
    AuDevRect r;
    au_devwin_areas(&dw->m, &a);
    int W = a.all.right, sb = GetSystemMetrics(SM_CXVSCROLL);
    int h = a.main.bottom - a.main.top;
    MoveWindow(dw->vscroll, W - sb, a.main.top, sb, h > 1 ? h : 1, TRUE);
    if (dw->dscroll) {
        h = a.detail.bottom - a.detail.top;
        ShowWindow(dw->dscroll, a.has_detail ? SW_SHOWNA : SW_HIDE);
        MoveWindow(dw->dscroll, W - sb, a.detail.top, sb, h > 1 ? h : 1, TRUE);
    }
    int x = 0;
    for (int i = 0; i < dw->nbuttons; i++) {
        au_devwin_button_rect(&dw->m, i, &r);
        int w = label_width(dw, dw->buttons[i]) + 16;
        if (w < r.right - r.left)
            w = r.right - r.left;
        if (r.left > x)
            x = r.left;
        MoveWindow(dw->buttons[i], x, r.top - 1, w, r.bottom - r.top + 2, TRUE);
        x += w + 8;
    }
    dw->footer_x = x + 4;
    x = 0;
    for (int i = 0; i < dw->ntoggles; i++) {
        au_devwin_toggle_rect(&dw->m, i, &r);
        int w = label_width(dw, dw->toggles[i]) + 22;
        if (r.left > x)
            x = r.left;
        MoveWindow(dw->toggles[i], x, r.top, w, r.bottom - r.top, TRUE);
        x += w + 4;
    }
}

/* ---- Painting ---- */

static AuColor sys_color(int index)
{
    COLORREF c = au_win_sys_colour(index);
    return AU_RGB(GetRValue(c), GetGValue(c), GetBValue(c));
}

static void rect(AuCanvas *c, int x, int y, int w, int h, AuColor color)
{
    if (w > 0 && h > 0)
        au_fill_rect(c, (AuRect){(float)x, (float)y, (float)w, (float)h}, color);
}

/* Text in the monospace face, its end kept in view when it is wider than
 * room; returns the x after it. */
static float draw_tail(AuCanvas *c, DevWin *dw, float x, float base, float room, const char *text, size_t len,
                       AuColor ink)
{
    AuTextView *tv = &dw->m.tv;
    while (len && au_text_width_list(tv->font, tv->size, text, len) > room) {
        size_t adv = 1;
        au_utf8_decode(text, len, &adv);
        if (adv < 1 || adv > len)
            adv = 1;
        text += adv;
        len -= adv;
    }
    return x + au_draw_text_list(c, tv->font, tv->size, x, base, text, len, ink);
}

static void paint_band(DevWin *dw, AuCanvas *c, const AuDevWinAreas *a, AuFontFace *small, bool active)
{
    AuDevWin *m = &dw->m;
    int W = a->all.right, th = a->band.bottom;
    AuColor ink = sys_color(COLOR_BTNTEXT), field_ink = au_win.dark_ui ? ink : AU_RGB(0, 0, 0);
    rect(c, 0, 0, W, th, sys_color(COLOR_BTNFACE));
    rect(c, 0, th - 1, W, 1, sys_color(COLOR_BTNSHADOW));
    if (a->has_filter) {
        if (small)
            au_draw_text(c, small, 10, 8, 16, "Filter:", 7, ink);
        const AuDevRect *f = &a->filter;
        int fw = f->right - f->left, fh = f->bottom - f->top;
        bool focus = m->filter_focus && active;
        rect(c, f->left, f->top, fw, fh, focus ? field_ink : sys_color(COLOR_BTNSHADOW));
        rect(c, f->left + 1, f->top + 1, fw - 2, fh - 2,
             au_win.dark_ui ? sys_color(COLOR_WINDOW) : AU_RGB(255, 255, 255));
        if (m->tv.font) {
            float x = draw_tail(c, dw, (float)f->left + 4, (float)f->top + 12, (float)(fw - 10),
                                au_buf_cstr(&m->filter), m->filter.len, field_ink);
            if (focus)
                rect(c, (int)x + 1, f->top + 3, 1, fh - 6, field_ink);
        }
    } else if (small) {
        /* Report a Problem: what the text is, and what to do with it. */
        const AuDevWinKindInfo *info = au_devwin_kind(m->kind);
        char buf[200];
        if (info->band_text[0]) {
            au_chrome_ellipsize(small, 10, info->band_text[0], (float)(W - 16), buf, sizeof buf);
            au_draw_text(c, small, 10, 8, 14, buf, strlen(buf), ink);
        }
        if (info->band_text[1])
            au_draw_text(c, small, 10, 8, 30, info->band_text[1], strlen(info->band_text[1]), ink);
    }
}

static void paint_model(DevWin *dw, AuCanvas *c)
{
    AuDevWin *m = &dw->m;
    AuDevWinAreas a;
    au_devwin_areas(m, &a);
    bool active = GetActiveWindow() == dw->t.hwnd;
    m->tv.active = m->dv.active = active;
    m->tv.highlight = m->dv.highlight = au_win.browser->highlight;
    int W = a.all.right, H = a.all.bottom;
    rect(c, 0, 0, W, H, AU_RGB(255, 255, 255));
    AuFontFace *small = au_fontset_match(au_win.fonts, AU_CHROME_SMALL_FAMILIES, 400, false);
    if (a.has_band)
        paint_band(dw, c, &a, small, active);
    if (a.has_head) {
        rect(c, 0, a.head.top, W, AU_DEVWIN_HEAD_H, AU_RGB(238, 238, 238));
        rect(c, 0, a.head.bottom - 1, W, 1, AU_RGB(153, 153, 153));
        if (m->tv.font)
            au_draw_text_list(c, m->tv.font, m->tv.size, (float)m->tv.gutter, (float)(a.head.top + 11), m->header,
                              strlen(m->header), AU_RGB(0, 0, 0));
    }
    au_textview_paint(&m->tv, c, 0, a.main.top);
    if (a.has_detail) {
        rect(c, 0, a.detail.top - 1, W, 1, AU_RGB(102, 102, 102));
        au_textview_paint(&m->dv, c, 0, a.detail.top);
    }
    if (a.has_input) {
        rect(c, 0, a.input.top, W, AU_DEVWIN_INPUT_H, AU_RGB(255, 255, 255));
        rect(c, 0, a.input.top, W, 1, AU_RGB(153, 153, 153));
        if (m->tv.font) {
            float base = (float)a.input.top + 13;
            float x = au_draw_text_list(c, m->tv.font, m->tv.size, 5, base, "> ", 2, AU_RGB(0, 51, 170));
            x = draw_tail(c, dw, 5 + x, base, (float)(W - 40), au_buf_cstr(&m->input), m->input.len,
                          AU_RGB(0, 0, 0));
            if (active && !m->filter_focus)
                rect(c, (int)x + 1, a.input.top + 3, 1, AU_DEVWIN_INPUT_H - 6, AU_RGB(0, 0, 0));
        }
    }
    int by = H - AU_DEVWIN_BAR_H;
    rect(c, 0, by, W, AU_DEVWIN_BAR_H, sys_color(COLOR_BTNFACE));
    rect(c, 0, by, W, 1, sys_color(COLOR_BTNSHADOW));
    rect(c, 0, by + 1, W, 1, sys_color(COLOR_BTNHIGHLIGHT));
    if (small && m->footer[0] && W - dw->footer_x > 20) {
        char buf[320];
        au_chrome_ellipsize(small, 10, m->footer, (float)(W - dw->footer_x - 8), buf, sizeof buf);
        au_draw_text(c, small, 10, (float)dw->footer_x, (float)(by + 20), buf, strlen(buf), sys_color(COLOR_BTNTEXT));
    }
}

static void paint(DevWin *dw, HDC dc, const RECT *area)
{
    int w = dw->m.width, h = dw->m.height;
    if (w <= 0 || h <= 0)
        return;
    if (!dw->bits || dw->bits_w != w || dw->bits_h != h) {
        au_free(dw->bits);
        dw->bits = au_alloc((size_t)w * (size_t)h * 4);
        dw->bits_w = w;
        dw->bits_h = h;
        dw->dirty = true;
    }
    if (dw->dirty) {
        AuSurface *s = au_surface_wrap(dw->bits, w, h, w * 4);
        AuCanvas *c = au_canvas_new(s);
        paint_model(dw, c);
        au_canvas_free(c);
        au_surface_free(s);
        dw->dirty = false;
    }
    au_win_blit(dc, dw->bits, w, h, area);
}

/* ---- Size ---- */

static void resized(DevWin *dw, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    au_devwin_resize(&dw->m, w, h);
    place(dw);
    update(dw);
}

/* The window's place and size into the develop.windows preference. */
static void save_place(DevWin *dw)
{
    AuBrowser *b = au_win.browser;
    RECT r;
    if (!b || !dw->t.hwnd || IsIconic(dw->t.hwnd) || IsZoomed(dw->t.hwnd) || dw->m.width <= 0 || dw->m.height <= 0)
        return;
    GetWindowRect(dw->t.hwnd, &r);
    int at[4] = {r.left, r.top, dw->m.width, dw->m.height};
    AuBuf out;
    au_buf_init(&out);
    au_dev_window_set(b->prefs.dev_windows, au_devwin_kind(dw->m.kind)->name, at, &out);
    if (strcmp(au_buf_cstr(&out), b->prefs.dev_windows ? b->prefs.dev_windows : "") != 0) {
        au_prefs_set_str(&b->prefs.dev_windows, au_buf_cstr(&out));
        b->prefs_gen++; /* the tick saves the preferences */
    }
    au_buf_free(&out);
}

/* ---- What the model asks of the system ---- */

static AuPage *h_page(void *ctx)
{
    (void)ctx;
    AuWin *w = au_win_front();
    AuTab *t = w ? au_bw_active_tab(w->bw) : NULL;
    return t ? t->page : NULL;
}

static AuBrowserWindow *h_window(void *ctx)
{
    (void)ctx;
    AuWin *w = au_win_front();
    return w ? w->bw : NULL;
}

static uint32_t h_now(void *ctx)
{
    (void)ctx;
    return au_win_ms();
}

static AuNet *app_net(void)
{
    return au_win.a ? au_app_net(au_win.a) : NULL;
}

static void h_host_info(void *ctx, AuSysInfo *sys, AuDevHostInfo *h, AuBuf *conn)
{
    (void)ctx;
    au_win_sysinfo(sys);
    if (app_net())
        au_net_dev_info(app_net(), h, conn);
}

static void h_connections(void *ctx, AuBuf *out)
{
    int total, busy;
    (void)ctx;
    if (app_net())
        au_net_connections_text(app_net(), out, &total, &busy);
}

static void h_status_sections(void *ctx, AuBuf *out)
{
    (void)ctx;
    if (!au_win.a)
        return;
    au_app_net_status(au_win.a, out);
    au_win_blocking_status(out);
}

static bool h_copy(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    au_win_copy_text(text, len);
    return true;
}

static void h_save_text(void *ctx, const char *prompt, const char *name, const char *text, size_t len)
{
    DevWin *dw = ctx;
    au_win_save_text(dw->t.hwnd, prompt, name, text, len);
}

static void h_open_url(void *ctx, const char *url)
{
    (void)ctx;
    au_win_open_url(url, true);
}

static char *h_ask_text(void *ctx, const char *prompt, const char *initial)
{
    DevWin *dw = ctx;
    return au_win_ask_text(dw->t.hwnd, "Find", prompt, initial);
}

static void h_run_timing(void *ctx)
{
    (void)ctx;
    au_win_show_window(AU_WINDOW_TIMING_TEST);
}

static void h_busy(void *ctx, bool on)
{
    (void)ctx;
    SetCursor(LoadCursorA(NULL, on ? IDC_WAIT : IDC_ARROW));
}

static void h_title_changed(void *ctx, const char *title)
{
    DevWin *dw = ctx;
    if (dw->t.hwnd)
        au_win_set_text(dw->t.hwnd, title);
}

static void h_record_headers(void *ctx)
{
    (void)ctx;
    if (app_net())
        au_net_set_trace_headers(app_net(), true);
}

/* ---- Events ---- */

static void after(DevWin *dw, AuDevWinResult r)
{
    if (r == AU_DEVWIN_FAILED)
        bell();
    update(dw);
    au_win_kick();
}

static void on_command(DevWin *dw, int id, int code)
{
    if (code != BN_CLICKED || au_win.modal)
        return;
    const AuDevWinButton *b;
    const AuDevWinToggle *t;
    int nb = au_devwin_buttons(dw->m.kind, &b), nt = au_devwin_toggles(dw->m.kind, &t);
    if (id >= ID_BUTTON && id < ID_BUTTON + nb) {
        SetFocus(dw->t.hwnd);
        after(dw, au_devwin_run(&dw->m, b[id - ID_BUTTON].action));
    } else if (id >= ID_TOGGLE && id < ID_TOGGLE + nt) {
        int i = id - ID_TOGGLE;
        SetFocus(dw->t.hwnd);
        if (!t[i].radio || !dw->m.toggle_on[i])
            au_devwin_toggle(&dw->m, i);
        update(dw);
    }
}

static void on_scroll(DevWin *dw, HWND bar, int code)
{
    AuDevWinPane pane = bar && bar == dw->dscroll ? AU_DEVWIN_PANE_DETAIL : AU_DEVWIN_PANE_MAIN;
    AuTextView *tv = au_devwin_view(&dw->m, pane);
    if (!tv)
        return;
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_ALL;
    GetScrollInfo(bar, SB_CTL, &si);
    long to = (long)tv->top, page = tv->visible_rows > 1 ? tv->visible_rows - 1 : 1;
    switch (code) {
    case SB_LINEUP: to -= 1; break;
    case SB_LINEDOWN: to += 1; break;
    case SB_PAGEUP: to -= page; break;
    case SB_PAGEDOWN: to += page; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: to = si.nTrackPos; break;
    case SB_TOP: to = 0; break;
    case SB_BOTTOM: to = (long)au_textview_max_top(tv); break;
    default: return;
    }
    au_devwin_scroll_to(&dw->m, pane, to > 0 ? (uint32_t)to : 0);
    update(dw);
}

static void wheel(DevWin *dw, int delta)
{
    AuDevWinPane pane = au_devwin_pane_at(&dw->m, dw->mouse_x, dw->mouse_y);
    if (pane != AU_DEVWIN_PANE_DETAIL)
        pane = AU_DEVWIN_PANE_MAIN;
    AuTextView *tv = au_devwin_view(&dw->m, pane);
    if (!tv)
        return;
    long to = (long)tv->top - delta * 3 / 120;
    au_devwin_scroll_to(&dw->m, pane, to > 0 ? (uint32_t)to : 0);
    update(dw);
}

static void mouse_down(DevWin *dw, int x, int y, bool shift)
{
    SetFocus(dw->t.hwnd);
    uint32_t t = (uint32_t)GetMessageTime();
    int dx = x - dw->click_x, dy = y - dw->click_y;
    if (dw->clicks && t - dw->click_ms <= (uint32_t)GetDoubleClickTime() && dx > -4 && dx < 4 && dy > -4 && dy < 4 &&
        dw->clicks < 3)
        dw->clicks++;
    else
        dw->clicks = 1;
    dw->click_ms = t;
    dw->click_x = dw->mouse_x = x;
    dw->click_y = dw->mouse_y = y;
    AuDevWinPane pane = au_devwin_mouse_down(&dw->m, x, y, dw->clicks, shift);
    AuTextView *tv = au_devwin_view(&dw->m, pane);
    dw->dragging = tv && !tv->select_rows;
    dw->drag_pane = pane;
    if (dw->dragging) {
        SetCapture(dw->t.hwnd);
        /* Past a pane's top or bottom the selection scrolls a row a
         * call, while the pointer stays there. */
        SetTimer(dw->t.hwnd, DRAG_TIMER, 50, NULL);
    }
    update(dw);
}

static void mouse_up(DevWin *dw)
{
    if (!dw->dragging)
        return;
    dw->dragging = false;
    KillTimer(dw->t.hwnd, DRAG_TIMER);
    au_devwin_mouse_up(&dw->m, dw->drag_pane);
    if (GetCapture() == dw->t.hwnd)
        ReleaseCapture();
    update(dw);
}

static void drag(DevWin *dw)
{
    if (dw->dragging && au_devwin_mouse_drag(&dw->m, dw->drag_pane, dw->mouse_x, dw->mouse_y))
        update(dw);
}

static LRESULT proc(AuTool *t, UINT msg, WPARAM wp, LPARAM lp, bool *done)
{
    DevWin *dw = (DevWin *)t;
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    switch (msg) {
    case WM_ERASEBKGND: *done = true; return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(t->hwnd, &ps);
        paint(dw, dc, &ps.rcPaint);
        EndPaint(t->hwnd, &ps);
        *done = true;
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED && dw->vscroll)
            resized(dw, LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = 320;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = 180;
        *done = true;
        return 0;
    case WM_ACTIVATE:
    case WM_SYSCOLORCHANGE:
        dw->dirty = true;
        InvalidateRect(t->hwnd, NULL, FALSE);
        return 0;
    case WM_COMMAND:
        *done = true;
        on_command(dw, LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_VSCROLL:
        *done = true;
        on_scroll(dw, (HWND)lp, LOWORD(wp));
        return 0;
    case AU_WM_MOUSEWHEEL:
        *done = true;
        wheel(dw, (short)HIWORD(wp));
        return 0;
    case WM_LBUTTONDOWN:
        *done = true;
        if (!au_win.modal)
            mouse_down(dw, x, y, (wp & MK_SHIFT) != 0);
        return 0;
    case WM_MOUSEMOVE:
        dw->mouse_x = x;
        dw->mouse_y = y;
        drag(dw);
        return 0;
    case WM_TIMER:
        if (wp == DRAG_TIMER) {
            AuDevWinAreas a;
            au_devwin_areas(&dw->m, &a);
            const AuDevRect *r = dw->drag_pane == AU_DEVWIN_PANE_DETAIL ? &a.detail : &a.main;
            if (dw->mouse_y < r->top || dw->mouse_y >= r->bottom)
                drag(dw);
        }
        return 0;
    case WM_LBUTTONUP: mouse_up(dw); return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != t->hwnd)
            mouse_up(dw);
        return 0;
    case WM_KEYDOWN: {
        int key = au_win_special_key(wp);
        if (key == AU_KEY_NONE || au_win.modal)
            return 0;
        *done = true;
        AuDevWinResult r = au_devwin_key(&dw->m, key, NULL);
        if (r != AU_DEVWIN_NOTHING)
            after(dw, r);
        return 0;
    }
    case WM_CHAR: {
        uint32_t ch = au_win.modal ? 0 : au_win_char(&dw->dbcs_lead, wp);
        char text[8];
        *done = true;
        if (!ch)
            return 0;
        text[au_utf8_encode(ch, text)] = 0;
        AuDevWinResult r = au_devwin_key(&dw->m, AU_KEY_NONE, text);
        if (r != AU_DEVWIN_NOTHING)
            after(dw, r);
        return 0;
    }
    case WM_DESTROY: save_place(dw); return 0;
    default: return 0;
    }
}

static void tick(AuTool *t)
{
    DevWin *dw = (DevWin *)t;
    if (au_devwin_refresh(&dw->m, false))
        update(dw);
}

static void destroyed(AuTool *t)
{
    DevWin *dw = (DevWin *)t;
    g_dev[dw->m.kind] = NULL;
    au_devwin_free(&dw->m);
    au_free(dw->bits);
    au_free(dw);
}

/* ---- Showing ---- */

static HWND scroll_bar(DevWin *dw)
{
    return au_win_control(dw->t.hwnd, "SCROLLBAR", NULL, SBS_VERT, 0, -1);
}

void au_win_devwin_show(AuDevWinKind kind)
{
    if ((int)kind < 0 || kind >= AU_DEVWIN_KINDS || !au_win.browser || !au_win.fonts)
        return;
    DevWin *dw = g_dev[kind];
    if (dw) {
        if (au_devwin_refresh(&dw->m, true))
            update(dw);
        au_win_tool_show(&dw->t);
        return;
    }
    dw = au_calloc(sizeof *dw);
    AuDevWinHost host;
    memset(&host, 0, sizeof host);
    host.ctx = dw;
    host.page = h_page;
    host.window = h_window;
    host.now_ms = h_now;
    host.host_info = h_host_info;
    host.connections = h_connections;
    host.status_sections = h_status_sections;
    host.copy = h_copy;
    host.save_text = h_save_text;
    host.open_url = h_open_url;
    host.ask_text = h_ask_text;
    host.run_timing = h_run_timing;
    host.busy = h_busy;
    host.title_changed = h_title_changed;
    host.record_headers = h_record_headers;
    au_devwin_init(&dw->m, kind, au_win.browser, au_win.fonts, GetSystemMetrics(SM_CXVSCROLL), &host);
    dw->t.proc = proc;
    dw->t.tick = tick;
    dw->t.destroyed = destroyed;
    const AuDevWinKindInfo *info = au_devwin_kind(kind);
    int at[4], x = CW_USEDEFAULT, y = CW_USEDEFAULT, width = 620, height = info->default_h;
    if (au_dev_window_get(au_win.browser->prefs.dev_windows, info->name, at) && at[2] >= 200 && at[3] >= 160) {
        x = at[0];
        y = at[1];
        width = at[2];
        height = at[3];
    }
    if (height < 160)
        height = 160;
    if (!au_win_tool_create(&dw->t, au_devwin_title(&dw->m), WS_OVERLAPPEDWINDOW, x, y, width, height)) {
        au_devwin_free(&dw->m);
        au_free(dw);
        return;
    }
    g_dev[kind] = dw;
    HWND w = dw->t.hwnd;
    const AuDevWinButton *b;
    dw->nbuttons = au_devwin_buttons(kind, &b);
    for (int i = 0; i < dw->nbuttons; i++)
        dw->buttons[i] = au_win_control(w, "BUTTON", b[i].label, BS_PUSHBUTTON, 0, ID_BUTTON + i);
    const AuDevWinToggle *tg;
    dw->ntoggles = au_devwin_toggles(kind, &tg);
    for (int i = 0; i < dw->ntoggles; i++)
        dw->toggles[i] = au_win_control(w, "BUTTON", tg[i].label, tg[i].radio ? BS_RADIOBUTTON : BS_CHECKBOX, 0,
                                        ID_TOGGLE + i); /* not AUTO: the model says which are on */
    if (info->detail)
        dw->dscroll = scroll_bar(dw);
    dw->vscroll = scroll_bar(dw);
    RECT c;
    GetClientRect(w, &c);
    resized(dw, c.right, c.bottom);
    au_devwin_refresh(&dw->m, true);
    update(dw);
    au_win_tool_show(&dw->t);
}

/* ---- The menu bar's commands ---- */

static DevWin *dev_of(const AuTool *t)
{
    for (int i = 0; t && i < AU_DEVWIN_KINDS; i++)
        if (g_dev[i] && &g_dev[i]->t == t)
            return g_dev[i];
    return NULL;
}

bool au_win_devwin_owns(const AuTool *t)
{
    return dev_of(t) != NULL;
}

void au_win_devwin_edit(AuTool *t, AuEditAction a)
{
    DevWin *dw = dev_of(t);
    bool ok = false;
    if (!dw)
        return;
    if (a == AU_EDIT_COPY) {
        AuBuf b;
        au_buf_init(&b);
        ok = au_devwin_copy_text(&dw->m, &b);
        if (ok)
            au_win_copy_text(au_buf_cstr(&b), b.len);
        au_buf_free(&b);
    } else if (a == AU_EDIT_PASTE) {
        char *text = au_win_paste_text();
        ok = text && au_devwin_paste(&dw->m, text);
        au_free(text);
    } else if (a == AU_EDIT_SELECT_ALL) {
        ok = au_devwin_select_all(&dw->m);
    }
    after(dw, ok ? AU_DEVWIN_DONE : AU_DEVWIN_FAILED);
}

void au_win_devwin_find(AuTool *t)
{
    DevWin *dw = dev_of(t);
    if (dw)
        after(dw, au_devwin_ask_find(&dw->m));
}

void au_win_devwin_find_again(AuTool *t, bool forward)
{
    DevWin *dw = dev_of(t);
    if (dw)
        after(dw, au_devwin_find_next(&dw->m, forward) ? AU_DEVWIN_DONE : AU_DEVWIN_FAILED);
}

bool au_win_devwin_can_find_again(AuTool *t)
{
    DevWin *dw = dev_of(t);
    return dw && au_devwin_can_find_again(&dw->m);
}
