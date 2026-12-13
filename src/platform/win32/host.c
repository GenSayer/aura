/* AuBrowserHost for the Windows port, and the dialogs the model waits
 * for (win32.h).
 *
 * The model asks some questions synchronously (a select's pop-up menu, a
 * confirmation, files for an input type=file, a download warning).
 * Win32's MessageBox, TrackPopupMenu and GetOpenFileName are modal and
 * return the answer, so the port calls them directly; while one is up,
 * au_win.modal is set, and the tick, the network pump and input to
 * browser windows do nothing, so the model is never entered again from
 * inside its own call. */
#include "windows_win.h"

#include "browser/url.h"

#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

/* ---- Waiting ---- */

void au_win_modal_begin(void)
{
    au_win.modal++;
}

void au_win_modal_end(void)
{
    if (--au_win.modal == 0) {
        au_win_net_pump();
        au_win_kick();
    }
}

static HWND parent_of(AuBrowserWindow *bw)
{
    AuWin *w = bw ? au_win_of(bw) : au_win_front();
    return w ? w->hwnd : NULL;
}

static int message_box(HWND parent, const char *message, const char *detail, UINT type)
{
    AuBuf b;
    au_buf_init(&b);
    au_buf_append(&b, message, strlen(message));
    if (detail && *detail) {
        au_buf_append(&b, "\n\n", 2);
        au_buf_append(&b, detail, strlen(detail));
    }
    char *text = au_win_to_ansi(au_buf_cstr(&b));
    au_buf_free(&b);
    au_win_modal_begin();
    int r = MessageBoxA(parent, text, "Aura", type);
    au_win_modal_end();
    au_free(text);
    return r;
}

bool au_win_ask(HWND parent, const char *message, const char *detail)
{
    return message_box(parent, message, detail, MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
}

void au_win_notice(HWND parent, const char *message, const char *detail)
{
    message_box(parent, message, detail, MB_OK | MB_ICONINFORMATION);
}

/* ---- The clipboard ----
 * CF_TEXT in the ANSI code page everywhere, and CF_UNICODETEXT as well on
 * NT, which reads it first. */

static HGLOBAL global_copy(const void *data, size_t len)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, len);
    if (!g)
        return NULL;
    void *p = GlobalLock(g);
    memcpy(p, data, len);
    GlobalUnlock(g);
    return g;
}

/* "\n" becomes "\r\n", as other programs expect. */
static char *crlf(const char *utf8, size_t len)
{
    AuBuf b;
    au_buf_init(&b);
    for (size_t i = 0; i < len; i++) {
        if (utf8[i] == '\n' && (i == 0 || utf8[i - 1] != '\r'))
            au_buf_append(&b, "\r", 1);
        au_buf_append(&b, utf8 + i, 1);
    }
    size_t n;
    char *s = au_buf_take(&b, &n);
    return s ? s : au_strndup("", 0);
}

void au_win_copy_text(const char *utf8, size_t len)
{
    AuWin *w = au_win_front();
    if (!OpenClipboard(w ? w->hwnd : au_win.msg_hwnd))
        return;
    EmptyClipboard();
    char *text = crlf(utf8, len);
    char *ansi = au_win_to_ansi(text);
    HGLOBAL g = global_copy(ansi, strlen(ansi) + 1);
    if (g)
        SetClipboardData(CF_TEXT, g);
    au_free(ansi);
    if (au_win.nt) {
        WCHAR *wide = au_win_utf8_to_wide(text);
        size_t units = 0;
        while (wide[units])
            units++;
        g = global_copy(wide, sizeof *wide * (units + 1));
        if (g)
            SetClipboardData(CF_UNICODETEXT, g);
        au_free(wide);
    }
    au_free(text);
    CloseClipboard();
}

char *au_win_paste_text(void)
{
    AuWin *w = au_win_front();
    if (!OpenClipboard(w ? w->hwnd : au_win.msg_hwnd))
        return NULL;
    char *out = NULL;
    HANDLE h;
    if (au_win.nt && (h = GetClipboardData(CF_UNICODETEXT)) != NULL) {
        const WCHAR *wide = GlobalLock(h);
        if (wide) {
            out = au_win_wide_to_utf8(wide);
            GlobalUnlock(h);
        }
    } else if ((h = GetClipboardData(CF_TEXT)) != NULL) {
        const char *ansi = GlobalLock(h);
        if (ansi) {
            out = au_win_from_ansi(ansi);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    if (out) {
        /* "\r\n" back to "\n". */
        char *d = out;
        for (const char *s = out; *s; s++)
            if (!(*s == '\r' && s[1] == '\n'))
                *d++ = *s;
        *d = 0;
    }
    return out;
}

/* ---- AuBrowserHost ---- */

static uint32_t h_time_ms(void *ctx)
{
    (void)ctx;
    return au_win_ms();
}

static AuTime h_now(void *ctx)
{
    (void)ctx;
    return (AuTime)au_win_wall_time();
}

static bool h_read_file_url(void *ctx, const char *url, char **data, size_t *len)
{
    (void)ctx;
    char *path = au_win_url_path(url);
    if (!path)
        return false;
    bool ok = au_platform_read_file(path, data, len);
    au_free(path);
    return ok;
}

static void h_invalidate(void *ctx, AuBrowserWindow *bw, AuIRect r)
{
    AuWin *w = au_win_of(bw);
    (void)ctx;
    if (w) {
        au_present_invalidate(&w->present, r);
        au_win_kick();
    }
}

static void h_scroll_area(void *ctx, AuBrowserWindow *bw, AuIRect area, int dx, int dy)
{
    AuWin *w = au_win_of(bw);
    (void)ctx;
    if (w)
        au_present_scroll(&w->present, area, dx, dy);
}

static void h_changed(void *ctx, AuBrowserWindow *bw, unsigned what)
{
    AuWin *w = au_win_of(bw);
    (void)ctx;
    if (w)
        au_win_changed(w, what);
    if (what & (AU_CHANGED_MENUS | AU_CHANGED_BOOKMARK)) {
        au_win_list_touch(AU_LIST_HISTORY);
        au_win_list_touch(AU_LIST_BOOKMARKS);
    }
}

static void h_close_window(void *ctx, AuBrowserWindow *bw)
{
    AuWin *w = au_win_of(bw);
    (void)ctx;
    if (w) {
        w->closing = true; /* freed at the next flush, outside the model's call */
        au_win_kick();
    }
}

static void h_copy_text(void *ctx, const char *utf8, size_t len)
{
    (void)ctx;
    au_win_copy_text(utf8, len);
}

static bool h_open_external(void *ctx, const char *url)
{
    (void)ctx;
    return au_win_open_external(parent_of(NULL), url);
}

static void h_download_added(void *ctx, AuDownload *d)
{
    (void)ctx;
    (void)d;
    au_win.show_downloads = true; /* at the next flush, outside the model's call */
    au_win_kick();
}

static bool h_confirm_download(void *ctx, const char *url, const char *name, const char *mime)
{
    (void)ctx;
    (void)url;
    if (!au_win.browser->prefs.warn_app_downloads || !au_win_download_is_app(name, mime))
        return true;
    char msg[512];
    snprintf(msg, sizeof msg, "\"%s\" is a program.", name);
    return au_win_ask(parent_of(NULL), msg, "Programs from the web can harm your computer. Download it anyway?");
}

/* A select's pop-up menu: TrackPopupMenu below the control. Without
 * TPM_RETURNCMD (newer than NT 3.51), the choice arrives as a WM_COMMAND,
 * taken from the queue at once. */
static int h_popup(void *ctx, AuBrowserWindow *bw, const AuPopupItem *items, int n, int selected, AuIRect at)
{
    (void)ctx;
    AuWin *w = au_win_of(bw);
    if (!w || n <= 0 || au_win.modal)
        return -1;
    HMENU menu = CreatePopupMenu();
    int shown = n < AU_ID_LIST_MAX ? n : AU_ID_LIST_MAX;
    for (int i = 0; i < shown; i++) {
        char label[300];
        snprintf(label, sizeof label, "%s%s", items[i].indent ? "    " : "", items[i].label ? items[i].label : "");
        char *a = au_win_to_ansi(label);
        for (char *p = a; *p; p++)
            if (*p == '&')
                *p = '+'; /* no mnemonics */
        UINT flags = MF_STRING;
        if (items[i].disabled || items[i].group)
            flags |= MF_GRAYED;
        if (i == selected)
            flags |= MF_CHECKED;
        AppendMenuA(menu, flags, (UINT_PTR)(AU_ID_POPUP + i), a);
        au_free(a);
    }
    POINT pt = {at.x0, at.y1}, top = {at.x0, at.y0};
    ClientToScreen(w->page, &pt);
    ClientToScreen(w->page, &top);
    /* The control's own rectangle, where letting go of the button does not
     * dismiss the menu: without it NT 3.51 closes the menu at the end of
     * the click that opened it. */
    RECT keep = {top.x, top.y, top.x + (at.x1 - at.x0), pt.y};
    au_win_modal_begin();
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON, pt.x, pt.y, 0, w->hwnd, &keep);
    int choice = -1;
    MSG m;
    if (PeekMessageA(&m, w->hwnd, WM_COMMAND, WM_COMMAND, PM_REMOVE)) {
        int id = LOWORD(m.wParam);
        if (id >= AU_ID_POPUP && id < AU_ID_POPUP + shown)
            choice = id - AU_ID_POPUP;
    }
    au_win_modal_end();
    DestroyMenu(menu);
    return choice;
}

static const char *mime_of(const char *name, const char *data, size_t len)
{
    static const struct {
        const char *ext, *mime;
    } table[] = {{".txt", "text/plain"},      {".html", "text/html"},       {".htm", "text/html"},
                 {".css", "text/css"},        {".js", "text/javascript"},   {".json", "application/json"},
                 {".png", "image/png"},       {".gif", "image/gif"},        {".jpg", "image/jpeg"},
                 {".jpeg", "image/jpeg"},     {".webp", "image/webp"},      {".svg", "image/svg+xml"},
                 {".pdf", "application/pdf"}, {".zip", "application/zip"}, {".xml", "application/xml"}};
    const char *dot = strrchr(name, '.');
    if (dot)
        for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
            if (!_stricmp(dot, table[i].ext))
                return table[i].mime;
    (void)data;
    (void)len;
    return "application/octet-stream";
}

static bool add_chosen(const char *path, AuControlFile *out)
{
    char *data;
    size_t len;
    if (!au_platform_read_file(path, &data, &len))
        return false;
    const char *slash = strrchr(path, '\\');
    char *name = au_win_from_ansi(slash ? slash + 1 : path);
    const char *m = mime_of(name, data, len);
    out->name = name;
    out->type = au_strndup(m, strlen(m));
    out->data = data;
    out->len = len;
    return true;
}

static bool h_choose_file(void *ctx, bool multiple, AuControlFile **files, uint32_t *n)
{
    (void)ctx;
    if (au_win.modal)
        return false;
    char buf[8192] = "";
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    /* The structure as Windows 95 and NT 3.51 know it. */
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hwndOwner = parent_of(NULL);
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof buf;
    ofn.lpstrFilter = "All Files\0*.*\0";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER |
                (multiple ? OFN_ALLOWMULTISELECT : 0);
    au_win_modal_begin();
    BOOL ok = GetOpenFileNameA(&ofn);
    au_win_modal_end();
    if (!ok)
        return false;
    /* One file: its path. Several (Explorer style): the folder, then each
     * name, each ending in NUL, then an empty name. */
    const char *second = buf + strlen(buf) + 1;
    uint32_t count = 0, cap = 1;
    if (multiple && *second) {
        cap = 0;
        for (const char *p = second; *p; p += strlen(p) + 1)
            cap++;
    }
    AuControlFile *out = au_calloc(sizeof *out * cap);
    if (multiple && *second) {
        for (const char *p = second; *p && count < cap; p += strlen(p) + 1) {
            char path[MAX_PATH * 2];
            if (snprintf(path, sizeof path, "%s\\%s", buf, p) < (int)sizeof path && add_chosen(path, &out[count]))
                count++;
        }
    } else if (add_chosen(buf, &out[0])) {
        count = 1;
    }
    if (!count) {
        au_free(out);
        return false;
    }
    *files = out;
    *n = count;
    return true;
}

static bool h_confirm(void *ctx, AuBrowserWindow *bw, const char *message)
{
    (void)ctx;
    if (au_win.modal)
        return false;
    return au_win_ask(parent_of(bw), message, NULL);
}

static void h_notice(void *ctx, AuBrowserWindow *bw, const char *message, const char *detail)
{
    (void)ctx;
    if (!au_win.modal)
        au_win_notice(parent_of(bw), message, detail);
}

static bool h_random(void *ctx, void *buf, size_t len)
{
    (void)ctx;
    return au_win_entropy(buf, len);
}

static uint32_t h_memory_free_kb(void *ctx)
{
    (void)ctx;
    return au_win_memory_free_kb();
}

static int h_screen_bits(void *ctx)
{
    (void)ctx;
    HDC dc = GetDC(NULL);
    int bits = dc ? GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES) : 32;
    if (dc)
        ReleaseDC(NULL, dc);
    return bits;
}

/* MONITORINFO, which the 1996 headers lack. */
typedef struct MonitorInfo {
    DWORD size;
    RECT screen, work;
    DWORD flags;
} MonitorInfo;
typedef HANDLE(WINAPI *MonitorFromWindowFn)(HWND, DWORD);
typedef BOOL(WINAPI *GetMonitorInfoFn)(HANDLE, MonitorInfo *);

/* The monitor hwnd is on, and the part of it free for windows. Windows
 * 95 and NT know one screen; NT 3.51 has no taskbar, and no work area to
 * ask for. */
static void monitor_of(HWND hwnd, RECT *screen, RECT *work)
{
    static MonitorFromWindowFn from;
    static GetMonitorInfoFn info;
    static bool looked;
    if (!looked) {
        HMODULE user = GetModuleHandleA("user32.dll");
        from = (MonitorFromWindowFn)(void (*)(void))GetProcAddress(user, "MonitorFromWindow");
        info = (GetMonitorInfoFn)(void (*)(void))GetProcAddress(user, "GetMonitorInfoA");
        looked = true;
    }
    MonitorInfo m;
    memset(&m, 0, sizeof m);
    m.size = sizeof m;
    if (from && info && info(from(hwnd, 2 /* MONITOR_DEFAULTTONEAREST */), &m)) {
        *screen = m.screen;
        *work = m.work;
        return;
    }
    SetRect(screen, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    if (!SystemParametersInfoA(0x0030 /* SPI_GETWORKAREA */, 0, work, 0) || IsRectEmpty(work))
        *work = *screen;
}

/* Where the window is on its monitor (AuBrowserHost.window_geometry).
 * The model's surface is the page's child window. */
static bool h_window_geometry(void *ctx, AuBrowserWindow *bw, AuScreenGeom *g)
{
    (void)ctx;
    AuWin *w = au_win_of(bw);
    if (!w || w->freed || !w->hwnd || !w->page)
        return false;
    if (IsIconic(w->hwnd)) { /* Windows puts it off the screen */
        *g = w->geom;
        return g->screen_w > 0;
    }
    RECT scr, work, win;
    POINT page = {0, 0};
    monitor_of(w->hwnd, &scr, &work);
    if (!GetWindowRect(w->hwnd, &win) || !ClientToScreen(w->page, &page))
        return false;
    if (IsZoomed(w->hwnd)) /* a maximised window's frame hangs over the edges */
        IntersectRect(&win, &win, &work);
    g->screen_w = scr.right - scr.left;
    g->screen_h = scr.bottom - scr.top;
    g->avail_x = work.left - scr.left;
    g->avail_y = work.top - scr.top;
    g->avail_w = work.right - work.left;
    g->avail_h = work.bottom - work.top;
    g->win_x = win.left - scr.left;
    g->win_y = win.top - scr.top;
    g->win_w = win.right - win.left;
    g->win_h = win.bottom - win.top;
    g->page_x = page.x - scr.left;
    g->page_y = page.y - scr.top;
    w->geom = *g;
    return true;
}

void au_win_browser_host(AuBrowserHost *h)
{
    memset(h, 0, sizeof *h);
    h->time_ms = h_time_ms;
    h->now = h_now;
    h->read_file_url = h_read_file_url;
    h->invalidate = h_invalidate;
    h->changed = h_changed;
    h->close_window = h_close_window;
    h->open_external = h_open_external;
    h->copy_text = h_copy_text;
    h->download_added = h_download_added;
    h->confirm_download = h_confirm_download;
    h->popup = h_popup;
    h->choose_file = h_choose_file;
    h->confirm = h_confirm;
    h->notice = h_notice;
    h->scroll_area = h_scroll_area;
    h->random = h_random;
    h->coro = au_win_coro_ops();
    /* Fibers on the UI thread where the system has them: a long task
     * parks and the window scrolls meanwhile. */
    h->script_coro = au_win_fiber_ops();
    h->memory_free_kb = h_memory_free_kb;
    h->screen_bits = h_screen_bits;
    h->window_geometry = h_window_geometry;
}
