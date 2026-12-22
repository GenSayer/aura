/* Aura for Windows: start, the message loop and tick, quit and session
 * restore (docs/win32.md). The order follows src/browser/app.h and the
 * GTK4 port: the profile, fonts, the browser, the files, the network,
 * then the windows; at quit the reverse.
 *
 * The loop takes every waiting message, then runs the tick when it is
 * due: every 20 ms, every 10 ms while a page, a download or the network
 * is busy, and at once while a page has work ready. Between ticks it
 * sleeps in MsgWaitForMultipleObjects, so input wakes it at once. A
 * timer also runs the tick while Windows runs a loop of its own (a menu
 * being tracked, the window being moved or sized). */
#include "windows_win.h"

#include <commctrl.h>
#include <stdio.h>
#include <string.h>

#define TICK_IDLE_MS 20
#define TICK_BUSY_MS 10
#define TIMER_ID 1

static uint32_t next_tick;

static void to_front(AuWin *w)
{
    if (IsIconic(w->hwnd))
        ShowWindow(w->hwnd, SW_RESTORE);
    SetForegroundWindow(w->hwnd);
}

/* Addresses that other programs, through a second Aura, asked for: in a
 * new tab of the front window, or a new window when the preference says
 * so. None is a plain start of Aura: a new window. */
static void open_links(void)
{
    char *url;
    while (au_win.started && !au_win.quitting && !au_win.modal && (url = au_win_instance_next()) != NULL) {
        AuWin *w = au_win_front();
        if (!*url)
            w = au_win_new_window(au_app_start_url(au_win.a), NULL);
        else if (!w || au_win.browser->prefs.external_new_window)
            w = au_win_new_window(url, NULL);
        else
            au_bw_new_tab(w->bw, url, true, -1);
        au_free(url);
        if (w)
            to_front(w);
        au_win_kick();
    }
}

static void flush_all(void)
{
    AuWin *w = au_win.wins;
    while (w) {
        AuWin *next = w->next;
        if (w->closing)
            au_win_destroy(w);
        else
            au_win_flush(w);
        w = next;
    }
    /* The Downloads window comes forward when a download starts: here,
     * outside the model's call. */
    if (au_win.show_downloads && !au_win.quitting) {
        au_win.show_downloads = false;
        au_win_list_show(AU_LIST_DOWNLOADS);
    }
    open_links();
    /* The model closed the last window's last tab. */
    if (!au_win.wins && au_win.started && !au_win.quitting)
        au_win_quit();
}

static bool busy(void)
{
    return au_browser_busy(au_win.browser) || au_downloads_busy(&au_win.browser->downloads) ||
           au_app_net_busy(au_win.a) || au_win_blocking_busy();
}

static void tick(void)
{
    if (au_win.quitting || au_win.modal || au_win.in_tick || !au_win.started)
        return;
    au_win.in_tick = true;
    bool settings = au_win.settings_changed;
    au_win.settings_changed = false;
    au_win_appearance_sync(settings);
    au_win_net_pump();
    au_win_blocking_idle(au_app_loads_active(au_win.a) > 0);
    au_downloads_idle(&au_win.browser->downloads, au_win_ms());
    for (AuWin *w = au_win.wins; w; w = w->next)
        if (!w->closing)
            au_bw_idle(w->bw);
    flush_all();
    if (!au_win.quitting) {
        au_win_tools_tick();
        au_app_save(au_win.a, false);
        au_win_names_flush(false);
    }
    au_win.in_tick = false;
    if (au_win.quitting)
        return;
    uint32_t now = au_win_ms();
    next_tick = now + (au_browser_ready(au_win.browser) ? 0 : busy() ? TICK_BUSY_MS : TICK_IDLE_MS);
}

void au_win_kick(void)
{
    au_win.kicked = true;
}

AuWin *au_win_new_window(const char *url, const AuSessionWindow *sw)
{
    AuPrefs *p = &au_win.browser->prefs;
    int width = p->window_width >= 300 ? p->window_width : 1000;
    int height = p->window_height >= 200 ? p->window_height : 640;
    if (sw && sw->width >= 300 && sw->height >= 200) {
        width = sw->width;
        height = sw->height;
    }
    /* Not larger than the screen's work area. */
    int sw_px = GetSystemMetrics(SM_CXSCREEN), sh_px = GetSystemMetrics(SM_CYSCREEN);
    if (width > sw_px - 40)
        width = sw_px - 40;
    if (height > sh_px - 160)
        height = sh_px - 160;
    AuWin *w = au_win_create(width, height);
    if (!w)
        return NULL;
    au_win_fit(w->hwnd);
    if (sw && sw->ntabs)
        au_bw_restore(w->bw, sw);
    else
        au_bw_new_tab(w->bw, url ? url : p->home_page, true, -1);
    ShowWindow(w->hwnd, SW_SHOWNORMAL);
    UpdateWindow(w->hwnd);
    return w;
}

void au_win_quit(void)
{
    if (au_win.quitting || !au_win.started)
        return;
    au_win.quitting = true;
    /* Preferences and the developer windows put their last changes in the
     * preferences, so they close before those are saved. */
    au_win_tools_close();
    /* Privacy options, the last save (the session while the windows are
     * open) and the Running file; then the windows; then the network. */
    au_app_quit(au_win.a);
    while (au_win.wins)
        au_win_destroy(au_win.wins);
    au_win_net_stop();
    au_app_free(au_win.a);
    au_win.a = NULL;
    au_browser_free(au_win.browser);
    au_win.browser = NULL;
    au_win_names_flush(true);
    au_win_chrome_fonts_free();
    au_fontset_free(au_win.fonts);
    au_win.fonts = NULL;
    au_win_fonts_free();
    au_win_entropy_stop();
    au_win_instance_release();
    PostQuitMessage(0);
}

/* The controls' font. NT 3.51 has no DEFAULT_GUI_FONT: the face its own
 * programs use. */
static HFONT control_font(void)
{
    HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (f)
        return f;
    HDC dc = GetDC(NULL);
    int px = MulDiv(8, dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96, 72);
    if (dc)
        ReleaseDC(NULL, dc);
    return CreateFontA(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "MS Sans Serif");
}

static LRESULT CALLBACK msg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case AU_WM_SOCKET:
    case AU_WM_DNS:
        return au_win_net_message(msg, wp, lp);
    case WM_TIMER:
        au_win_entropy_event(msg, wp, lp);
        if ((int32_t)(au_win_ms() - next_tick) >= 0 || au_win.kicked) {
            au_win.kicked = false;
            tick();
        }
        return 0;
    case WM_WININICHANGE: /* WM_SETTINGCHANGE: the user switched light and dark */
        au_win.settings_changed = true; /* read by the next tick */
        if (au_win.started)
            au_win_kick();
        return 0;
    case WM_COPYDATA: /* a second Aura's address, opened by the next flush */
        if (au_win.quitting || !au_win_instance_receive((const COPYDATASTRUCT *)lp))
            return 0;
        /* A dialog holds it up: show the dialog. */
        if (au_win.modal && au_win_front())
            SetForegroundWindow(GetLastActivePopup(au_win_front()->hwnd));
        au_win_kick();
        return 1;
    case WM_CLOSE: /* File > Quit, after the command returned */
        au_win_quit();
        return 0;
    case WM_ENDSESSION:
        if (wp)
            au_win_quit();
        return 0;
    default: return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static void find_system(void)
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v))
        return;
    au_win.nt = v.dwPlatformId == VER_PLATFORM_WIN32_NT;
    au_win.explorer = v.dwMajorVersion >= 4;
    au_win.win32s = v.dwPlatformId == VER_PLATFORM_WIN32s;
#ifdef AURA_FAKE_WIN32S /* to try its code on another Windows (docs/win32.md) */
    au_win.nt = au_win.explorer = false;
    au_win.win32s = true;
#endif
}

/* Before au_alloc gives up, the documents kept for Back and Forward go,
 * then the background tabs that can be unloaded, and the web storage
 * that is saved. None of them is in use by code on the stack. */
static bool release_caches(size_t wanted)
{
    (void)wanted;
    bool freed = au_win.browser && au_browser_release_memory(au_win.browser) > 0;
    return (au_win.a && au_app_release_storage(au_win.a) > 0) || freed;
}

/* Nothing is left to free. The Running file stays, so the next start
 * offers the session. A system-modal box with this icon needs no memory
 * on Windows 3.1. The box handles this program's messages, so nothing may
 * tick, paint or take keys behind it: that would need memory too. So the
 * windows go first, which Win32s needs in any case: a program that ends
 * with windows like these faults in WIN32S16.DLL. That and the box take a
 * little memory, kept for them from the start. If it runs out as well, the
 * program ends without a word. */
#define OOM_RESERVE_BYTES ((size_t)256 << 10)
static void *oom_reserve;

static void out_of_memory(size_t wanted)
{
    static bool told;
    (void)wanted;
    if (told)
        ExitProcess(3);
    told = true;
    au_free(oom_reserve);
    au_win.modal++;
    au_win_drop_windows();
    MessageBoxA(NULL, "Aura has run out of memory and has to close.", "Aura",
                MB_OK | MB_ICONSTOP | MB_SYSTEMMODAL | (au_win.win32s ? 0 : MB_SETFOREGROUND));
    ExitProcess(3);
}

typedef enum { START_OK, START_FAILED, START_HANDED_OVER } Started;

static Started start(const char *url)
{
    au_win_set_ua_platform();
    InitCommonControls();
    au_win.ui_font = control_font();
    au_win_chrome_colours();
    au_win.find_msg = RegisterWindowMessageA(FINDMSGSTRINGA);
    au_win.wheel_msg = RegisterWindowMessageA("MSWHEEL_ROLLMSG");

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = msg_proc;
    wc.hInstance = au_win.inst;
    wc.lpszClassName = AU_WIN_MSG_CLASS;
    if (!RegisterClassA(&wc) || !au_win_register_classes() || !au_win_tools_register())
        return START_FAILED;
    au_win.msg_hwnd = CreateWindowA(AU_WIN_MSG_CLASS, "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, au_win.inst, NULL);
    if (!au_win.msg_hwnd)
        return START_FAILED;

    au_win_find_assets();
    AuAppPort port;
    bool files = au_win_files_init(&port);
    if (files) {
        AuWinInstance in = au_win_instance_claim(url);
        if (in == AU_WIN_INSTANCE_STUCK)
            MessageBoxA(NULL, "Aura is already running, but it does not answer.\n\nClose it, then try again.", "Aura",
                        MB_OK | MB_ICONINFORMATION);
        if (in != AU_WIN_INSTANCE_FIRST)
            return START_HANDED_OVER;
        SetWindowTextA(au_win.msg_hwnd, au_win_profile_dir());
    }
    au_win_entropy_start();
    au_win.fonts = au_fontset_new();
    au_platform_load_fonts(au_win.fonts);
    AuBrowserHost host;
    au_win_browser_host(&host);
    au_win.browser = au_browser_new(au_win.fonts, &host);
    au_win.browser->site_icons = true;
    au_win.a = au_app_new(au_win.browser, &port);
    bool unclean = files && au_app_load(au_win.a);
    au_win_appearance_sync(true);
    au_win_menus_init();
    if (!au_win_net_start())
        au_win_notice(NULL, "The network could not be started.", NULL);
    au_win.started = true;

    /* The last tabs come back when the preference says so or, after a
     * crash, when the user says so. */
    AuSession session;
    bool restored = false;
    AuAppRestore restore = au_app_session(au_win.a, unclean, &session);
    bool have = restore != AU_APP_RESTORE_NONE;
    if (restore == AU_APP_RESTORE_ASK &&
        !au_win_ask(NULL, "Aura did not quit normally last time.", "Reopen the windows and tabs from then?")) {
        au_session_free(&session);
        have = false;
    }
    if (have) {
        for (int i = 0; i < session.nwindows; i++)
            if (session.windows[i].ntabs && au_win_new_window(NULL, &session.windows[i]))
                restored = true;
        au_session_free(&session);
    }
    if (url) {
        AuWin *w = au_win_front();
        if (w)
            au_bw_new_tab(w->bw, url, true, -1);
        else
            restored = au_win_new_window(url, NULL) != NULL;
        restored = true;
    }
    if (!restored)
        au_win_new_window(au_app_start_url(au_win.a), NULL);
    if (!au_win.wins)
        return START_FAILED;
    SetTimer(au_win.msg_hwnd, TIMER_ID, TICK_BUSY_MS, NULL);
    next_tick = au_win_ms();
    return START_OK;
}

static void dispatch(MSG *m)
{
    au_win_entropy_event(m->message, m->wParam, m->lParam);
    if (au_win.find_dlg && IsDialogMessageA(au_win.find_dlg, m))
        return;
    if (au_win_tool_filter(m))
        return;
    AuWin *w = m->hwnd ? au_win_from_hwnd(m->hwnd) : NULL;
    if (w && !au_win.modal && au_win_translate_accel(w->hwnd, m))
        return;
    TranslateMessage(m);
    DispatchMessageA(m);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev;
    (void)show;
    au_win.inst = inst;
    find_system();
    /* Windows 3.1 keeps 8 messages for a program and drops the rest, a
     * finished DNS lookup's among them. Before any window is made. */
    if (au_win.win32s)
        for (int n = 120; n > 8 && !SetMessageQueue(n); n -= 16)
            ;
    oom_reserve = au_alloc(OOM_RESERVE_BYTES);
    au_set_oom_handler(out_of_memory);
    au_set_release_handler(release_caches);
    if (au_win.win32s)
        au_set_low_memory_check(au_win_memory_low);
    if (au_win_is_register_switch(cmd ? cmd : ""))
        return au_win_register_browser() ? 0 : 1;
    char *url = au_win_command_url(cmd ? cmd : "");
    Started st = start(url);
    au_free(url);
    if (st == START_HANDED_OVER)
        return 0;
    if (st == START_FAILED) {
        MessageBoxA(NULL, "Aura could not start.", "Aura", MB_OK | MB_ICONSTOP);
        return 1;
    }
    MSG m;
    for (;;) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT)
                return (int)m.wParam;
            dispatch(&m);
        }
        if (au_win.quitting)
            continue; /* until WM_QUIT */
        uint32_t now = au_win_ms();
        if (au_win.kicked && !au_win.modal && !au_win.in_tick) {
            au_win.kicked = false;
            flush_all();
        }
        if ((int32_t)(now - next_tick) >= 0)
            tick();
        now = au_win_ms();
        int32_t wait = (int32_t)(next_tick - now);
        if (au_win.kicked || wait <= 0)
            continue;
        /* Win32s has no MsgWaitForMultipleObjects. The timer's message ends
         * the wait, every 55 ms at best; other programs run meanwhile. */
        if (au_win.win32s) {
            WaitMessage();
            continue;
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)wait, QS_ALLINPUT);
    }
}
