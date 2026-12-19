/* A browser window (win32.h): the tabs and the toolbar painted by the
 * shared chrome (chrome.h) in the system's colours or dark, with an EDIT control
 * for the address field placed in its frame, the page (a child window
 * drawn from Aura's surface with its own scroll bars), and a status bar
 * (docs/win32.md).
 *
 * The model's window is made with au_browser_window_new_native: its
 * surface holds only the page. The chrome shows what the au_bw_*
 * accessors report; AuBrowserHost.changed only records what to refresh
 * (AuWin.pending), and au_win_flush refreshes it and paints, so no control
 * is changed from inside a model call or a control's own notification. */
#include "windows_win.h"

#include <commctrl.h>
#include <stdio.h>
#include <string.h>

#define FRAME_CLASS "AuraBrowserWindow"
#define PAGE_CLASS "AuraPage"
#define LINE_STEP 40

static LRESULT CALLBACK frame_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
static LRESULT CALLBACK page_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

AuWin *au_win_of(AuBrowserWindow *bw)
{
    AuWin *w = bw ? bw->platform : NULL;
    return w && !w->freed ? w : NULL;
}

AuWin *au_win_from_hwnd(HWND hwnd)
{
    for (AuWin *w = au_win.wins; w; w = w->next)
        if (!w->freed && (w->hwnd == hwnd || IsChild(w->hwnd, hwnd)))
            return w;
    return NULL;
}

AuWin *au_win_front(void)
{
    for (AuWin *w = au_win.wins; w; w = w->next)
        if (w == au_win.front && !w->closing)
            return w;
    for (AuWin *w = au_win.wins; w; w = w->next)
        if (!w->closing)
            return w;
    return NULL;
}

bool au_win_register_classes(void)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = frame_proc;
    wc.hInstance = au_win.inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = FRAME_CLASS;
    if (!au_win_register_class(&wc))
        return false;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = page_proc;
    wc.hInstance = au_win.inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = PAGE_CLASS;
    return RegisterClassA(&wc) != 0;
}

/* ---- Text in controls ---- */

static void set_text(HWND hwnd, const char *utf8)
{
    char *a = au_win_to_ansi(utf8 ? utf8 : "");
    char old[1024];
    GetWindowTextA(hwnd, old, sizeof old);
    if (strcmp(old, a))
        SetWindowTextA(hwnd, a);
    au_free(a);
}

static char *get_text(HWND hwnd)
{
    int n = GetWindowTextLengthA(hwnd);
    char *a = au_alloc((size_t)n + 1);
    GetWindowTextA(hwnd, a, n + 1);
    char *u = au_win_from_ansi(a);
    au_free(a);
    return u;
}

/* ---- The page surface ---- */

static void free_surface(AuWin *w)
{
    if (w->surf)
        au_surface_free(w->surf);
    au_free(w->bits);
    w->surf = NULL;
    w->bits = NULL;
}

static void page_resized(AuWin *w, int width, int height)
{
    if (width < 1 || height < 1 || w->freed || (width == w->pw && height == w->ph && w->surf))
        return;
    free_surface(w);
    size_t bytes = (size_t)width * (size_t)height * 4;
    w->bits = au_alloc(bytes);
    memset(w->bits, 0xFF, bytes);
    w->surf = au_surface_wrap(w->bits, width, height, width * 4);
    w->pw = width;
    w->ph = height;
    au_present_init(&w->present);
    au_bw_resize(w->bw, width, height);
    au_present_invalidate(&w->present, (AuIRect){0, 0, width, height});
    w->pending |= AU_CHANGED_SCROLL;
    au_win_kick();
}

static void paint_page(AuWin *w, HDC dc, const RECT *r)
{
    if (!w->bits) {
        FillRect(dc, r, (HBRUSH)GetStockObject(WHITE_BRUSH));
        return;
    }
    au_win_blit(dc, w->bits, w->pw, w->ph, r);
    /* Outside the surface (a resize not yet applied): white. */
    if (r->right > w->pw) {
        RECT e = {w->pw > r->left ? w->pw : r->left, r->top, r->right, r->bottom};
        FillRect(dc, &e, (HBRUSH)GetStockObject(WHITE_BRUSH));
    }
    if (r->bottom > w->ph) {
        RECT e = {r->left, w->ph > r->top ? w->ph : r->top, r->right, r->bottom};
        FillRect(dc, &e, (HBRUSH)GetStockObject(WHITE_BRUSH));
    }
}

/* ---- Scroll bars ---- */

static void sync_scroll(AuWin *w)
{
    int x, y, mx, my;
    au_bw_scroll_pos(w->bw, &x, &y);
    au_bw_scroll_max(w->bw, &mx, &my);
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    si.nMax = my + (w->ph > 0 ? w->ph : 1) - 1;
    si.nPage = (UINT)(w->ph > 0 ? w->ph : 1);
    si.nPos = y;
    SetScrollInfo(w->page, SB_VERT, &si, TRUE);
    /* The horizontal bar only when the page is wider. */
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMax = mx > 0 ? mx + w->pw - 1 : 0;
    si.nPage = mx > 0 ? (UINT)w->pw : 0;
    si.nPos = mx > 0 ? x : 0;
    SetScrollInfo(w->page, SB_HORZ, &si, TRUE);
}

static void on_scroll(AuWin *w, int bar, int code)
{
    if (au_win.modal)
        return;
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_ALL;
    GetScrollInfo(w->page, bar, &si);
    int pos = si.nPos;
    int page = (int)si.nPage;
    switch (code) {
    case SB_LINEUP: pos -= LINE_STEP; break;
    case SB_LINEDOWN: pos += LINE_STEP; break;
    case SB_PAGEUP: pos -= page > 80 ? page - 40 : page; break;
    case SB_PAGEDOWN: pos += page > 80 ? page - 40 : page; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: pos = si.nTrackPos; break;
    case SB_TOP: pos = 0; break;
    case SB_BOTTOM: pos = si.nMax; break;
    default: return;
    }
    int x, y;
    au_bw_scroll_pos(w->bw, &x, &y);
    if (bar == SB_VERT)
        au_bw_scroll_to(w->bw, x, pos);
    else
        au_bw_scroll_to(w->bw, pos, y);
    w->pending |= AU_CHANGED_SCROLL;
    au_win_kick();
}

/* ---- The painted chrome ----
 * The frame's client area, top to bottom: the tab strip and the toolbar
 * (or, with the tabs on the left, the toolbar and a tab column beside the
 * page), the page, the status bar. au_chrome_layout gives every
 * rectangle but the status bar's, which is the native one. */

#define HOVER_TIMER 1
#define HOVER_MS 120
#define CHROME_LABEL_FAMILIES "Segoe UI, Tahoma, Inter, system-ui"

static bool tabs_left(void)
{
    return au_win.browser->prefs.tab_position == AU_TABS_LEFT;
}

static int mix8(int a, int b, int pct)
{
    return a + (b - a) * pct / 100;
}

/* pct percent of the way from colour a to colour b. */
static AuColor mix(COLORREF a, COLORREF b, int pct)
{
    return AU_RGB(mix8(GetRValue(a), GetRValue(b), pct), mix8(GetGValue(a), GetGValue(b), pct),
                  mix8(GetBValue(a), GetBValue(b), pct));
}

static AuColor sys(int index)
{
    return mix(GetSysColor(index), 0, 0);
}

void au_win_chrome_colours(void)
{
    if (au_win.dark) {
        au_win_dark_palette(&au_win.palette);
        return;
    }
    COLORREF face = GetSysColor(COLOR_BTNFACE), light = GetSysColor(COLOR_BTNHIGHLIGHT);
    COLORREF shadow = GetSysColor(COLOR_BTNSHADOW), ink = GetSysColor(COLOR_BTNTEXT);
    /* NT 3.51 has no COLOR_3DDKSHADOW. */
    COLORREF dark = au_win.explorer ? GetSysColor(COLOR_3DDKSHADOW) : RGB(0, 0, 0);
    AuChromePalette *p = &au_win.palette;
    p->face = mix(face, 0, 0);
    p->light = mix(light, 0, 0);
    p->shadow = mix(shadow, 0, 0);
    p->frame = mix(shadow, dark, 35);
    p->dark = mix(dark, 0, 0);
    p->ink = mix(ink, 0, 0);
    p->icon = mix(ink, face, 12);
    p->icon_off = sys(COLOR_GRAYTEXT);
    p->field = sys(COLOR_WINDOW);
    p->focus = sys(COLOR_HIGHLIGHT);
    p->button_hover = mix(face, light, 55);
    p->button_pressed = mix(face, shadow, 30);
    p->pressed_hi = mix(shadow, 0, 0);
    p->pressed_lo = mix(face, light, 30);
    p->strip = mix(face, shadow, 22);
    p->strip_line = mix(face, shadow, 45);
    p->column = mix(face, shadow, 10);
    p->column_line = mix(face, shadow, 35);
    p->tab_off = mix(face, shadow, 12);
    p->tab_hover = mix(face, light, 25);
    p->tab_off_edge = mix(face, shadow, 45);
    p->row_active = mix(face, light, 65);
    p->ink_inactive = mix(ink, face, 45);
    p->ink_unloaded = mix(ink, face, 55);
    p->glyph = mix(ink, face, 40);
    p->close_hover = mix(shadow, 0, 0);
    p->close_pressed = mix(shadow, dark, 50);
    p->close_ink = mix(ink, face, 30);
    p->divider = mix(GetSysColor(COLOR_WINDOW), shadow, 40);
    p->splitter_hot = mix(face, shadow, 25);
    p->flat_buttons = true;
}

/* The address field's font. The field is an EDIT control, which can use
 * only the system's fonts, not the ones Aura draws the chrome with, so it
 * takes the first face of CHROME_LABEL_FAMILIES Windows has, at the
 * labels' 12 pixels, else Arial, which every Windows here has, else the
 * controls' font. */
static HFONT field_font(void)
{
    if (au_win.field_font)
        return au_win.field_font;
    static const char *const faces[] = {"Segoe UI", "Tahoma", "Arial"};
    HDC dc = GetDC(NULL);
    for (size_t i = 0; dc && i < sizeof faces / sizeof faces[0] && !au_win.field_font; i++) {
        HFONT f = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH | FF_SWISS, faces[i]);
        if (!f)
            continue;
        /* Windows gives another face when it lacks this one. */
        char got[LF_FACESIZE] = "";
        HGDIOBJ old = SelectObject(dc, f);
        GetTextFaceA(dc, sizeof got, got);
        SelectObject(dc, old);
        if (!lstrcmpiA(got, faces[i]))
            au_win.field_font = f;
        else
            DeleteObject(f);
    }
    HFONT f = au_win.field_font ? au_win.field_font : au_win.ui_font;
    au_win.field_height = 0;
    if (dc && f) {
        TEXTMETRICA tm;
        HGDIOBJ old = SelectObject(dc, f);
        if (GetTextMetricsA(dc, &tm))
            au_win.field_height = tm.tmHeight;
        SelectObject(dc, old);
    }
    if (dc)
        ReleaseDC(NULL, dc);
    if (au_win.field_height <= 0)
        au_win.field_height = 16;
    return f;
}

void au_win_chrome_fonts_free(void)
{
    if (au_win.field_font)
        DeleteObject(au_win.field_font);
    au_win.field_font = NULL;
    if (au_win.label_list)
        au_fontlist_free(au_win.label_list);
    if (au_win.small_list)
        au_fontlist_free(au_win.small_list);
    au_win.label_list = au_win.small_list = NULL;
}

static void free_chrome_surface(AuWin *w)
{
    if (w->csurf)
        au_surface_free(w->csurf);
    au_free(w->cbits);
    w->csurf = NULL;
    w->cbits = NULL;
    w->cw = w->ch = 0;
}

/* The part of the client area the chrome paints: the top band, or with
 * the tabs on the left everything above the status bar (the page and the
 * address field cover their own parts of it). */
static RECT chrome_band(AuWin *w)
{
    RECT r = {0, 0, w->cl.width, w->cl.toolbar.y1};
    if (w->cl.position == AU_TABS_LEFT)
        r.bottom = w->cl.tabstrip.y1;
    return r;
}

/* Lays out what the chrome draws, for the tabs there are now, and gives
 * the status bar's height. */
static int layout_chrome(AuWin *w, int width, int height)
{
    RECT sr;
    GetWindowRect(w->status, &sr);
    int sh = sr.bottom - sr.top;
    /* Laid out as if the chrome's own status bar were there; the native
     * one is taller, so the height is adjusted to put the page's bottom on
     * its top. */
    int lh = height - sh + AU_CHROME_STATUS_H;
    au_chrome_layout(&w->cl, width, lh > 1 ? lh : 1, tabs_left() ? AU_TABS_LEFT : AU_TABS_TOP,
                     au_win.browser->prefs.tab_column_width, au_bw_tab_count(w->bw), w->tab_scroll);
    w->tab_scroll = w->cl.tab_scroll;
    return sh;
}

static void layout(AuWin *w)
{
    RECT rc;
    GetClientRect(w->hwnd, &rc);
    int width = rc.right, height = rc.bottom;
    SendMessageA(w->status, WM_SIZE, 0, 0);
    int sh = layout_chrome(w, width, height);

    int parts[2];
    parts[0] = width - 280 > 160 ? width - 280 : 160;
    parts[1] = -1;
    SendMessageA(w->status, SB_SETPARTS, 2, (LPARAM)parts);

    /* The address field: exactly one line of its font, so that the text,
     * which an EDIT draws from its top, is centred in the painted frame,
     * as the tab labels are in theirs. */
    AuIRect at = w->cl.address_text;
    int fh = au_win.field_height > 0 ? au_win.field_height : au_win_line_height(w->address);
    int ay = (w->cl.address.y0 + w->cl.address.y1 - fh + 1) / 2;
    int ax = at.x0 + 2;
    MoveWindow(w->address, ax, ay, at.x1 - ax > 10 ? at.x1 - ax : 10, fh, TRUE);
    /* The page: its scroll bars take the column the chrome keeps for them. */
    AuIRect pg = w->cl.page;
    int ph = height - sh - pg.y0;
    MoveWindow(w->page, pg.x0, pg.y0, width - pg.x0 > 1 ? width - pg.x0 : 1, ph > 1 ? ph : 1, TRUE);

    RECT band = chrome_band(w);
    if (band.right != w->cw || band.bottom != w->ch) {
        free_chrome_surface(w);
        if (band.right > 0 && band.bottom > 0) {
            size_t bytes = (size_t)band.right * (size_t)band.bottom * 4;
            w->cbits = au_alloc(bytes);
            memset(w->cbits, 0, bytes);
            w->csurf = au_surface_wrap(w->cbits, band.right, band.bottom, band.right * 4);
            w->cw = band.right;
            w->ch = band.bottom;
        }
    }
    InvalidateRect(w->hwnd, &band, FALSE);
}

/* Repaints r grown by grow pixels on every side. */
static void chrome_invalidate(AuWin *w, AuIRect r, int grow)
{
    if (au_irect_empty(r) || !w->hwnd)
        return;
    RECT a = {r.x0 - grow, r.y0 - grow, r.x1 + grow, r.y1 + grow};
    InvalidateRect(w->hwnd, &a, FALSE);
}

static void chrome_invalidate_all(AuWin *w)
{
    RECT band = chrome_band(w);
    InvalidateRect(w->hwnd, &band, FALSE);
}

/* Lays out the chrome again when tabs were opened or closed since the last
 * layout. The model changes at once, but apply_changes lays out only after
 * the messages already waiting, and a WM_PAINT or a click among those must
 * not use a tab that is gone. The controls do not depend on the tabs, so
 * they are left for that layout. */
static void layout_if_stale(AuWin *w)
{
    if (w->cl.ntabs == au_bw_tab_count(w->bw))
        return;
    RECT rc;
    GetClientRect(w->hwnd, &rc);
    layout_chrome(w, rc.right, rc.bottom);
    chrome_invalidate_all(w);
}

static void chrome_paint(AuWin *w, HDC dc, const RECT *area)
{
    if (!w->csurf) {
        FillRect(dc, area, au_win_face_brush());
        return;
    }
    if (!au_win.label_list && au_win.fonts) {
        au_win.label_list = au_fontlist_parse(au_win.fonts, CHROME_LABEL_FAMILIES, 400, false);
        au_win.small_list = au_fontlist_parse(au_win.fonts, CHROME_LABEL_FAMILIES, 400, false);
    }
    int n = au_bw_tab_count(w->bw);
    AuChromeTab stack_tabs[16];
    AuChromeTab *tabs = n <= 16 ? stack_tabs : au_alloc((size_t)n * sizeof *tabs);
    for (int i = 0; i < n; i++)
        if (!au_bw_tab_info(w->bw, i, &tabs[i]))
            memset(&tabs[i], 0, sizeof tabs[i]);
    AuChromeState s;
    memset(&s, 0, sizeof s);
    s.tabs = tabs;
    s.active = au_bw_active_index(w->bw);
    s.hover = w->hover;
    s.pressed = w->press;
    s.dragging = w->press.part == AU_HIT_TAB && w->drag_moved ? w->press.index : -1;
    s.can_back = au_bw_can_go(w->bw, -1);
    s.can_forward = au_bw_can_go(w->bw, 1);
    s.loading = au_bw_loading(w->bw);
    s.bookmarked = au_bw_is_bookmarked(w->bw);
    s.security = au_bw_security(w->bw);
    s.field_focused = w->field_focus;
    s.draw_field_text = false; /* the EDIT control shows it */
    s.throbber_frame = w->bw->throbber_frame;
    s.active_window = w->active;
    s.label_list = au_win.label_list;
    s.small_list = au_win.small_list;
    s.palette = &au_win.palette;
    w->throbber_shown = s.loading ? s.throbber_frame : -1;
    AuIRect clip = {area->left, area->top, area->right, area->bottom};
    clip = au_irect_intersect(clip, (AuIRect){0, 0, w->cw, w->ch});
    if (!au_irect_empty(clip)) {
        AuCanvas *c = au_canvas_new(w->csurf);
        au_chrome_paint(c, au_win.fonts, &w->cl, &s, clip);
        au_canvas_free(c);
        RECT r = {clip.x0, clip.y0, clip.x1, clip.y1};
        au_win_blit(dc, w->cbits, w->cw, w->ch, &r);
    }
    if (tabs != stack_tabs)
        au_free(tabs);
    /* Below the band (only while a resize is on its way): the face. */
    if (area->bottom > w->ch) {
        RECT e = {area->left, w->ch > area->top ? w->ch : area->top, area->right, area->bottom};
        FillRect(dc, &e, au_win_face_brush());
    }
}

/* While a page loads the model turns the throbber (au_bw_idle); repaint
 * it, and the spinners of loading tabs, when its frame moved on. */
static void chrome_throbber(AuWin *w)
{
    int frame = au_bw_loading(w->bw) ? w->bw->throbber_frame : -1;
    int n = au_bw_tab_count(w->bw);
    bool any = frame >= 0;
    for (int i = 0; i < n && !any; i++) {
        AuChromeTab t;
        any = au_bw_tab_info(w->bw, i, &t) && t.loading;
    }
    if (!any && w->throbber_shown < 0)
        return;
    if (any && w->bw->throbber_frame == w->throbber_shown)
        return;
    chrome_invalidate(w, w->cl.throbber, 0);
    for (int i = 0; i < n; i++) {
        AuChromeTab t;
        if (!au_bw_tab_info(w->bw, i, &t) || !t.loading)
            continue;
        AuIRect r = au_chrome_tab_rect(&w->cl, i);
        if (w->cl.position == AU_TABS_TOP)
            r = (AuIRect){r.x0, r.y0, r.x0 + 24, r.y1};
        else
            r = (AuIRect){r.x0, r.y0, r.x0 + 26, r.y1};
        chrome_invalidate(w, au_irect_intersect(r, w->cl.tabs_area), 0);
    }
    if (!any)
        w->throbber_shown = -1;
}

/* The rectangle to repaint when part h changes its look. */
static AuIRect hit_rect(const AuChromeLayout *l, AuHit h)
{
    switch (h.part) {
    case AU_HIT_TAB:
    case AU_HIT_TAB_CLOSE: return au_irect_intersect(au_chrome_tab_rect(l, h.index), l->tabs_area);
    case AU_HIT_NEW_TAB: return l->new_tab;
    case AU_HIT_TAB_SCROLL_BACK: return l->scroll_back;
    case AU_HIT_TAB_SCROLL_FWD: return l->scroll_fwd;
    case AU_HIT_BACK: return l->back;
    case AU_HIT_FORWARD: return l->forward;
    case AU_HIT_RELOAD: return l->reload;
    case AU_HIT_HOME: return l->home;
    case AU_HIT_SECURITY: return l->security;
    case AU_HIT_BOOKMARK: return l->bookmark;
    case AU_HIT_SPLITTER: return l->splitter;
    default: return (AuIRect){0, 0, 0, 0};
    }
}

static void set_hover(AuWin *w, AuHit h)
{
    if (h.part == w->hover.part && h.index == w->hover.index)
        return;
    chrome_invalidate(w, hit_rect(&w->cl, w->hover), 2);
    w->hover = h;
    chrome_invalidate(w, hit_rect(&w->cl, h), 2);
    bool want = h.part != AU_HIT_NONE;
    if (want && !w->hover_timer)
        w->hover_timer = SetTimer(w->hwnd, HOVER_TIMER, HOVER_MS, NULL) != 0;
}

/* Windows 95 and NT 3.51 have no TrackMouseEvent: a timer notices the
 * pointer leaving the chrome. */
static void chrome_hover_check(AuWin *w)
{
    POINT pt;
    GetCursorPos(&pt);
    if (WindowFromPoint(pt) != w->hwnd && w->press.part == AU_HIT_NONE) {
        set_hover(w, (AuHit){AU_HIT_NONE, -1});
        KillTimer(w->hwnd, HOVER_TIMER);
        w->hover_timer = false;
    }
}

static bool same_hit(AuHit a, AuHit b)
{
    return a.part == b.part && a.index == b.index;
}

static void scroll_tabs(AuWin *w, int dir)
{
    w->tab_scroll += dir * w->cl.tab_size;
    layout(w);
}

static void chrome_mouse(AuWin *w, UINT msg, int x, int y)
{
    if (au_win.modal)
        return;
    layout_if_stale(w);
    AuHit h = au_chrome_hit(&w->cl, x, y);
    switch (msg) {
    case WM_MOUSEMOVE:
        if (w->press.part == AU_HIT_SPLITTER) {
            int nw = w->split_w + x - w->split_x;
            if (nw < AU_TAB_COLUMN_MIN)
                nw = AU_TAB_COLUMN_MIN;
            if (nw > AU_TAB_COLUMN_MAX)
                nw = AU_TAB_COLUMN_MAX;
            if (nw != au_win.browser->prefs.tab_column_width) {
                au_win.browser->prefs.tab_column_width = nw;
                layout(w);
            }
            return;
        }
        if (w->press.part == AU_HIT_TAB) {
            int dx = x - w->drag_x, dy = y - w->drag_y;
            if (!w->drag_moved && dx * dx + dy * dy >= 16)
                w->drag_moved = true;
            if (w->drag_moved) {
                int to = au_chrome_drop_index(&w->cl, x, y);
                if (to != w->press.index && to >= 0 && to < au_bw_tab_count(w->bw)) {
                    au_bw_move_tab(w->bw, w->press.index, to);
                    w->press.index = to;
                    chrome_invalidate(w, w->cl.tabstrip, 0);
                    au_win_kick();
                }
            }
            return;
        }
        set_hover(w, h.part == AU_HIT_PAGE ? (AuHit){AU_HIT_NONE, -1} : h);
        return;
    case WM_LBUTTONDOWN:
        SetCapture(w->hwnd);
        w->press = h;
        w->drag_moved = false;
        switch (h.part) {
        case AU_HIT_TAB:
            /* Selected when pressed, and dragged to move it. */
            w->drag_x = x;
            w->drag_y = y;
            if (h.index != au_bw_active_index(w->bw))
                au_bw_select_tab(w->bw, h.index);
            break;
        case AU_HIT_SPLITTER:
            w->split_x = x;
            w->split_w = w->cl.tabstrip.x1;
            break;
        case AU_HIT_TAB_SCROLL_BACK: scroll_tabs(w, -1); break;
        case AU_HIT_TAB_SCROLL_FWD: scroll_tabs(w, 1); break;
        case AU_HIT_ADDRESS: au_win_focus_address(w); break;
        default: break;
        }
        set_hover(w, h);
        chrome_invalidate_all(w);
        au_win_kick();
        return;
    case WM_LBUTTONUP: {
        AuHit p = w->press;
        w->press = (AuHit){AU_HIT_NONE, -1};
        if (GetCapture() == w->hwnd)
            ReleaseCapture();
        chrome_invalidate_all(w);
        if (!same_hit(h, p))
            return;
        switch (p.part) {
        case AU_HIT_BACK:
        case AU_HIT_FORWARD:
        case AU_HIT_RELOAD:
        case AU_HIT_HOME:
        case AU_HIT_BOOKMARK:
        case AU_HIT_SECURITY:
        case AU_HIT_TAB_CLOSE:
            au_bw_press(w->bw, p, au_win_mods());
            if (!w->freed && p.part != AU_HIT_SECURITY)
                SetFocus(w->page);
            break;
        case AU_HIT_NEW_TAB: au_bw_open_new_tab(w->bw); break;
        case AU_HIT_TAB:
            if (!w->drag_moved)
                SetFocus(w->page);
            break;
        default: break;
        }
        au_win_kick();
        return;
    }
    case WM_LBUTTONDBLCLK:
        /* A double click in the strip's empty space opens a tab. */
        if (h.part == AU_HIT_TAB_AREA && h.index < 0) {
            au_bw_open_new_tab(w->bw);
            au_win_kick();
        } else {
            chrome_mouse(w, WM_LBUTTONDOWN, x, y);
        }
        return;
    case WM_MBUTTONUP:
        if (h.part == AU_HIT_TAB || h.part == AU_HIT_TAB_CLOSE) {
            au_bw_close_tab(w->bw, h.index);
            au_win_kick();
        }
        return;
    case WM_RBUTTONUP:
        if (h.part == AU_HIT_TAB || h.part == AU_HIT_TAB_CLOSE) {
            POINT pt = {x, y};
            ClientToScreen(w->hwnd, &pt);
            au_win_tab_menu(w, h.index, pt.x, pt.y);
        }
        return;
    default: return;
    }
}

/* ---- Status ---- */

static void sync_status(AuWin *w)
{
    char s[512];
    au_bw_status_text(w->bw, s, sizeof s);
    char *a = au_win_to_ansi(s);
    SendMessageA(w->status, SB_SETTEXTA, 0, (LPARAM)a);
    au_free(a);
}

static void sync_progress(AuWin *w)
{
    char s[160], m[128];
    au_bw_progress_text(w->bw, s, sizeof s);
    int blocked = *s ? 0 : au_bw_blocked_count(w->bw);
    if (blocked)
        snprintf(s, sizeof s, "%d blocked", blocked);
    au_bw_memory_text(w->bw, m, sizeof m);
    if (*m) {
        size_t n = strlen(s);
        snprintf(s + n, sizeof s - n, "%s%s", n ? "  " : "", m);
    }
    char *a = au_win_to_ansi(s);
    SendMessageA(w->status, SB_SETTEXTA, 1, (LPARAM)a);
    au_free(a);
}

/* ---- The address field ----
 * Typing sets the model's field text. When the text grows at its end,
 * the completion from history and bookmarks fills the rest, selected, so
 * the next key replaces it. */

static void complete_field(AuWin *w)
{
    if (!w->typed || !*w->typed)
        return;
    AuBuf out;
    au_buf_init(&out);
    size_t tl = strlen(w->typed);
    if (au_bw_complete_field(w->bw, w->typed, &out) && out.len > tl && !strncmp(out.data, w->typed, tl)) {
        char *full = au_buf_cstr(&out);
        char *typed_a = au_win_to_ansi(w->typed);
        w->syncing = true;
        set_text(w->address, full);
        int start = (int)strlen(typed_a);
        SendMessageA(w->address, EM_SETSEL, (WPARAM)start, (LPARAM)-1);
        w->syncing = false;
        au_free(typed_a);
        au_bw_set_field_text(w->bw, full);
    }
    au_buf_free(&out);
}

static void on_address_changed(AuWin *w)
{
    if (w->syncing || w->freed)
        return;
    char *text = get_text(w->address);
    bool grew = w->typed ? strlen(text) > strlen(w->typed) && !strncmp(text, w->typed, strlen(w->typed))
                         : *text != 0;
    DWORD start = 0, end = 0;
    SendMessageA(w->address, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
    bool at_end = (int)end >= GetWindowTextLengthA(w->address);
    au_free(w->typed);
    w->typed = text;
    au_bw_set_field_text(w->bw, text);
    if (grew && at_end)
        complete_field(w);
}

static void address_go(AuWin *w)
{
    if (au_win.modal)
        return;
    char *text = get_text(w->address);
    au_free(w->typed);
    w->typed = NULL;
    SetFocus(w->page);
    au_bw_navigate_input(w->bw, text);
    au_free(text);
    au_win_kick();
}

static LRESULT CALLBACK address_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    AuWin *w = au_win_from_hwnd(hwnd);
    if (w && msg == WM_KEYDOWN && wp == VK_RETURN) {
        address_go(w);
        return 0;
    }
    if (w && msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        /* Escape puts back the page's address. */
        au_free(w->typed);
        w->typed = NULL;
        au_bw_set_field_text(w->bw, NULL);
        w->pending |= AU_CHANGED_FIELD;
        au_win_kick();
        return 0;
    }
    /* No beep for the Enter and Escape characters. */
    if (msg == WM_CHAR && (wp == '\r' || wp == 27))
        return 0;
    WNDPROC old = w ? w->address_proc : NULL;
    if (!old) {
        /* Torn down: find the procedure the class gives EDIT controls. */
        WNDCLASSA wc;
        GetClassInfoA(NULL, "EDIT", &wc);
        old = wc.lpfnWndProc;
    }
    return CallWindowProcA(old, hwnd, msg, wp, lp);
}

static void sync_field(AuWin *w)
{
    /* Leave the text alone while the user edits it. */
    if (w->field_focus && w->typed && au_bw_typing(w->bw))
        return;
    w->syncing = true;
    set_text(w->address, au_bw_field_text(w->bw));
    w->syncing = false;
    au_free(w->typed);
    w->typed = NULL;
}

void au_win_focus_address(AuWin *w)
{
    SetFocus(w->address);
    SendMessageA(w->address, EM_SETSEL, 0, (LPARAM)-1);
}

/* ---- Find: the system's Find dialog (comdlg32 FindTextA) ---- */

static FINDREPLACEA find_fr;

void au_win_find(AuWin *w)
{
    if (au_win.find_dlg) {
        SetFocus(au_win.find_dlg);
        return;
    }
    memset(&find_fr, 0, sizeof find_fr);
    find_fr.lStructSize = sizeof find_fr;
    find_fr.hwndOwner = w->hwnd;
    find_fr.lpstrFindWhat = w->find_text;
    find_fr.wFindWhatLen = sizeof w->find_text;
    find_fr.Flags = FR_DOWN | FR_HIDEWHOLEWORD;
    au_win.find_dlg = FindTextA(&find_fr);
    au_win_dark_dialog(au_win.find_dlg);
}

static void on_find_message(AuWin *w, FINDREPLACEA *fr)
{
    if (fr->Flags & FR_DIALOGTERM) {
        au_win.find_dlg = NULL;
        return;
    }
    if (!(fr->Flags & FR_FINDNEXT) || au_win.modal)
        return;
    char *text = au_win_from_ansi(fr->lpstrFindWhat);
    static char last[256];
    bool forward = (fr->Flags & FR_DOWN) != 0;
    bool ok;
    if (!strcmp(last, text))
        ok = au_bw_find_again(w->bw, forward);
    else
        ok = au_bw_find(w->bw, text, (fr->Flags & FR_MATCHCASE) != 0);
    snprintf(last, sizeof last, "%s", text);
    au_free(text);
    if (!ok)
        MessageBeep(MB_OK);
    au_win_kick();
}

/* ---- The frame ---- */

static void win_close(AuWin *w)
{
    int open = 0;
    for (AuWin *o = au_win.wins; o; o = o->next)
        if (!o->closing)
            open++;
    if (open <= 1)
        au_win_quit();
    else
        au_win_destroy(w);
}

static void on_command(AuWin *w, int id, int code, HWND ctl)
{
    if (ctl == w->address) {
        if (code == EN_CHANGE)
            on_address_changed(w);
        else if (code == EN_SETFOCUS) {
            w->field_focus = true;
            au_bw_set_field_focus(w->bw, true);
            chrome_invalidate(w, w->cl.address, 3);
        } else if (code == EN_KILLFOCUS) {
            w->field_focus = false;
            if (!w->freed) {
                au_bw_set_field_focus(w->bw, false);
                chrome_invalidate(w, w->cl.address, 3);
            }
        }
        return;
    }
    if (!ctl)
        au_win_command(w, id);
}

static LRESULT CALLBACK frame_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    AuWin *w = au_win_from_hwnd(hwnd);
    if (msg == au_win.find_msg && au_win.find_msg && w) {
        on_find_message(w, (FINDREPLACEA *)lp);
        return 0;
    }
    if (!w || w->freed)
        return DefWindowProcA(hwnd, msg, wp, lp);
    au_win_palette_message(hwnd, msg, wp);
    LRESULT menu_result;
    if (au_win_dark_menu(hwnd, msg, wp, lp, &menu_result))
        return menu_result;
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            layout(w);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = 320;
        mm->ptMinTrackSize.y = 200;
        return 0;
    }
    case WM_COMMAND:
        on_command(w, LOWORD(wp), HIWORD(wp), (HWND)lp);
        return 0;
    case WM_CTLCOLOREDIT: {
        HBRUSH b = (HWND)lp == w->address ? au_win_field_colours((HDC)wp) : NULL;
        if (b)
            return (LRESULT)b;
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        layout_if_stale(w);
        HDC dc = BeginPaint(hwnd, &ps);
        chrome_paint(w, dc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1; /* the chrome and the controls cover the whole client area */
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_MBUTTONUP:
    case WM_RBUTTONUP:
        chrome_mouse(w, msg, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd && w->press.part != AU_HIT_NONE) {
            w->press = (AuHit){AU_HIT_NONE, -1};
            chrome_invalidate_all(w);
        }
        return 0;
    case WM_TIMER:
        if (wp == HOVER_TIMER)
            chrome_hover_check(w);
        return 0;
    case WM_SETCURSOR:
        if ((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            AuHit h = au_chrome_hit(&w->cl, pt.x, pt.y);
            SetCursor(LoadCursorA(NULL, h.part == AU_HIT_SPLITTER ? IDC_SIZEWE : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_QUERYNEWPALETTE: return TRUE;
    case WM_SYSCOLORCHANGE:
        au_win_chrome_colours();
        for (AuWin *o = au_win.wins; o; o = o->next)
            if (!o->freed)
                chrome_invalidate_all(o);
        break;
    case WM_INITMENU:
    case WM_INITMENUPOPUP:
        /* WM_INITMENU also comes before an accelerator is translated. */
        au_win_menu_popup((HMENU)wp);
        return 0;
    case WM_ACTIVATE:
        w->active = LOWORD(wp) != WA_INACTIVE;
        if (w->active) {
            au_win.front = w;
            au_bw_set_active(w->bw, true);
            SetFocus(w->field_focus ? w->address : w->page);
        } else {
            au_bw_set_active(w->bw, false);
        }
        chrome_invalidate_all(w);
        return 0;
    case WM_SETFOCUS:
        SetFocus(w->page);
        return 0;
    case WM_CLOSE:
        if (!au_win.modal)
            win_close(w);
        return 0;
    default: break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK page_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    AuWin *w = au_win_from_hwnd(hwnd);
    if (!w || w->freed)
        return DefWindowProcA(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paint_page(w, dc, &ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        page_resized(w, LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_VSCROLL:
        on_scroll(w, SB_VERT, LOWORD(wp));
        return 0;
    case WM_HSCROLL:
        on_scroll(w, SB_HORZ, LOWORD(wp));
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
    default: break;
    }
    bool handled = false;
    LRESULT r = au_win_page_input(w, msg, wp, lp, &handled);
    if (handled)
        return r;
    return DefWindowProcA(hwnd, msg, wp, lp);
}

AuWin *au_win_create(int width, int height)
{
    AuWin *w = au_calloc(sizeof *w);
    w->bw = au_browser_window_new_native(au_win.browser, width, height);
    if (!w->bw) {
        au_free(w);
        return NULL;
    }
    w->bw->platform = w;
    w->bw->native_field = true;
    au_present_init(&w->present);
    /* Listed before the windows exist: their procedures look w up. */
    w->next = au_win.wins;
    au_win.wins = w;
    au_win.front = w;

    /* The page size, plus the chrome above and below it. */
    RECT r = {0, 0, width, height + AU_CHROME_TAB_H + AU_CHROME_TOOLBAR_H + 22};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, TRUE);
    w->hwnd = CreateWindowA(FRAME_CLASS, "Aura", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, au_win_menu_copy(), au_win.inst, NULL);
    if (!w->hwnd) {
        au_win.wins = w->next;
        au_browser_window_free(w->bw);
        au_free(w);
        return NULL;
    }
    /* CW_USEDEFAULT cascades; keep the frame on the screen (640 by 480
     * is common on the old systems). */
    RECT wr;
    GetWindowRect(w->hwnd, &wr);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    int fx = wr.left, fy = wr.top, fw = wr.right - wr.left, fh = wr.bottom - wr.top;
    if (fw > sw)
        fw = sw;
    if (fh > sh)
        fh = sh;
    if (fx + fw > sw)
        fx = sw - fw;
    if (fy + fh > sh)
        fy = sh - fh;
    if (fx != wr.left || fy != wr.top || fw != wr.right - wr.left || fh != wr.bottom - wr.top)
        MoveWindow(w->hwnd, fx < 0 ? 0 : fx, fy < 0 ? 0 : fy, fw, fh, FALSE);
    w->hover = w->press = (AuHit){AU_HIT_NONE, -1};
    w->throbber_shown = -1;
    w->active = true;
    /* The address field has no border of its own: the chrome paints the
     * field's sunken frame, the security icon and the focus ring. */
    w->address = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10,
                                 w->hwnd, (HMENU)(INT_PTR)AU_ID_ADDRESS, au_win.inst, NULL);
    HFONT ff = field_font();
    if (ff)
        SendMessageA(w->address, WM_SETFONT, (WPARAM)ff, FALSE);
    /* No margins: the field is placed 2 pixels after the icon's divider
     * instead (layout), as NT 3.51 knows no margins. */
    SendMessageA(w->address, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    SendMessageA(w->address, EM_LIMITTEXT, 8000, 0);
    w->address_proc = (WNDPROC)SetWindowLongPtrA(w->address, GWLP_WNDPROC, (LONG_PTR)address_proc);
    w->status = CreateWindowA(STATUSCLASSNAMEA, "", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 10, 10, w->hwnd,
                              (HMENU)(INT_PTR)AU_ID_STATUS, au_win.inst, NULL);
    w->page = CreateWindowA(PAGE_CLASS, "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP, 0, 0,
                            width, height, w->hwnd, NULL, au_win.inst, NULL);
    au_win_appearance_window(w);
    layout(w);
    w->pending = ~0u & ~(unsigned)(AU_CHANGED_FOCUS_FIELD | AU_CHANGED_FOCUS_PAGE);
    SetFocus(w->page);
    return w;
}

void au_win_destroy(AuWin *w)
{
    AuWin **pp = &au_win.wins;
    while (*pp && *pp != w)
        pp = &(*pp)->next;
    if (*pp)
        *pp = w->next;
    if (au_win.front == w)
        au_win.front = NULL;
    if (w->have_menu)
        au_context_menu_free(&w->menu);
    w->have_menu = false;
    AuBrowserWindow *bw = w->bw;
    w->freed = true;
    w->bw = NULL;
    bw->platform = NULL;
    au_browser_window_free(bw);
    if (au_win.find_dlg && GetParent(au_win.find_dlg) == w->hwnd) {
        DestroyWindow(au_win.find_dlg);
        au_win.find_dlg = NULL;
    }
    HMENU menu = GetMenu(w->hwnd);
    if (w->hover_timer)
        KillTimer(w->hwnd, HOVER_TIMER);
    DestroyWindow(w->hwnd);
    if (menu)
        DestroyMenu(menu);
    free_surface(w);
    free_chrome_surface(w);
    au_free(w->typed);
    au_free(w);
}

void au_win_changed(AuWin *w, unsigned what)
{
    if (what & (AU_CHANGED_FOCUS_FIELD | AU_CHANGED_FOCUS_PAGE))
        w->pending &= ~(unsigned)(AU_CHANGED_FOCUS_FIELD | AU_CHANGED_FOCUS_PAGE);
    w->pending |= what;
    au_win_kick();
}

static void apply_changes(AuWin *w)
{
    unsigned what = w->pending;
    w->pending = 0;
    if (!what)
        return;
    if (what & AU_CHANGED_TITLE) {
        char title[256], full[300];
        au_bw_window_title(w->bw, title, sizeof title);
        snprintf(full, sizeof full, "%s%s", title, *title ? " - Aura" : "Aura");
        set_text(w->hwnd, full);
    }
    if (what & (AU_CHANGED_LAYOUT | AU_CHANGED_TABS | AU_CHANGED_ACTIVE_TAB)) {
        /* The tab count, the tab position or the column's width may have
         * changed; keep the active tab in view. */
        layout(w);
        int active = au_bw_active_index(w->bw);
        if (active >= 0 && (what & (AU_CHANGED_TABS | AU_CHANGED_ACTIVE_TAB))) {
            int ts = au_chrome_scroll_to_tab(&w->cl, active);
            if (ts != w->tab_scroll) {
                w->tab_scroll = ts;
                layout(w);
            }
        }
    }
    if (what & (AU_CHANGED_TABS | AU_CHANGED_TAB_INFO | AU_CHANGED_ACTIVE_TAB | AU_CHANGED_LAYOUT))
        chrome_invalidate(w, w->cl.tabstrip, 0);
    if (what & (AU_CHANGED_NAV | AU_CHANGED_ACTIVE_TAB | AU_CHANGED_TABS | AU_CHANGED_SECURITY |
                AU_CHANGED_BOOKMARK | AU_CHANGED_LAYOUT | AU_CHANGED_FIELD))
        chrome_invalidate(w, w->cl.toolbar, 0);
    if (what & (AU_CHANGED_FIELD | AU_CHANGED_ACTIVE_TAB))
        sync_field(w);
    if (what & (AU_CHANGED_SCROLL | AU_CHANGED_LAYOUT | AU_CHANGED_ACTIVE_TAB))
        sync_scroll(w);
    if (what & (AU_CHANGED_STATUS | AU_CHANGED_ACTIVE_TAB))
        sync_status(w);
    if (what & (AU_CHANGED_PROGRESS | AU_CHANGED_NAV | AU_CHANGED_ACTIVE_TAB | AU_CHANGED_MEMORY))
        sync_progress(w);
    if (what & AU_CHANGED_FOCUS_FIELD)
        au_win_focus_address(w);
    else if (what & AU_CHANGED_FOCUS_PAGE)
        SetFocus(w->page);
}

void au_win_flush(AuWin *w)
{
    if (w->freed)
        return;
    apply_changes(w);
    chrome_throbber(w);
    if (!au_present_pending(&w->present) || !w->surf)
        return;
    AuPresentRound r;
    au_present_begin(&w->present, w->surf, &r);
    AuCanvas *c = au_canvas_new(w->surf);
    for (int i = 0; i < r.n; i++)
        au_bw_paint(w->bw, c, r.rects[i]);
    au_canvas_free(c);
    if (r.shifted) {
        RECT a = {r.area.x0, r.area.y0, r.area.x1, r.area.y1};
        InvalidateRect(w->page, &a, FALSE);
    }
    for (int i = 0; i < r.n; i++) {
        RECT a = {r.rects[i].x0, r.rects[i].y0, r.rects[i].x1, r.rects[i].y1};
        InvalidateRect(w->page, &a, FALSE);
    }
    UpdateWindow(w->page);
}
