/* Input on the page (win32.h): keys, characters, the mouse and the wheel,
 * each turned into an AuEvent for au_bw_key or au_bw_mouse.
 *
 * Modifiers: Ctrl is the primary modifier, AU_MOD_COMMAND, as on Linux
 * (Ctrl-click opens a link in a new tab); Ctrl with an arrow, Backspace
 * or Delete is AU_MOD_OPTION instead, which the text fields read as "by
 * word", the Windows meaning of those keys. Alt is AU_MOD_OPTION.
 *
 * Characters come from WM_CHAR in the ANSI code page (a DBCS character in
 * two messages), converted to Unicode; keys without a character from
 * WM_KEYDOWN. The wheel is WM_MOUSEWHEEL (NT 4, Windows 98) or the
 * registered MSH_MOUSEWHEEL message (Windows 95 with IntelliPoint). */
#include "win32.h"

#include <string.h>

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif
#ifndef WM_XBUTTONDOWN
#define WM_XBUTTONDOWN 0x020B
#define WM_XBUTTONUP 0x020C
#endif
#ifndef WM_MOUSELEAVE
#define WM_MOUSELEAVE 0x02A3
#endif

/* A wheel notch scrolls 48 pixels (three 16-pixel lines). */
#define WHEEL_STEP 48

uint32_t au_win_mods(void)
{
    uint32_t m = 0;
    if (GetKeyState(VK_SHIFT) < 0)
        m |= AU_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) < 0)
        m |= AU_MOD_COMMAND;
    if (GetKeyState(VK_MENU) < 0)
        m |= AU_MOD_OPTION;
    return m;
}

static void send_key(AuWin *w, int key, uint32_t ch, uint32_t mods)
{
    AuEvent e;
    memset(&e, 0, sizeof e);
    e.type = AU_EVENT_KEY_DOWN;
    e.time_ms = au_win_ms();
    e.key = key;
    e.ch = ch;
    e.mods = mods;
    bool h = au_bw_key(w->bw, &e);
    if (!h && key == AU_KEY_ESCAPE)
        au_bw_stop(w->bw); /* Escape the page did not take stops the load */
    au_win_kick();
}

int au_win_special_key(WPARAM vk)
{
    switch (vk) {
    case VK_LEFT: return AU_KEY_LEFT;
    case VK_RIGHT: return AU_KEY_RIGHT;
    case VK_UP: return AU_KEY_UP;
    case VK_DOWN: return AU_KEY_DOWN;
    case VK_PRIOR: return AU_KEY_PAGE_UP;
    case VK_NEXT: return AU_KEY_PAGE_DOWN;
    case VK_HOME: return AU_KEY_HOME;
    case VK_END: return AU_KEY_END;
    case VK_BACK: return AU_KEY_BACKSPACE;
    case VK_DELETE: return AU_KEY_DELETE;
    case VK_RETURN: return AU_KEY_RETURN;
    case VK_TAB: return AU_KEY_TAB;
    case VK_ESCAPE: return AU_KEY_ESCAPE;
    default: return AU_KEY_NONE;
    }
}

static bool on_keydown(AuWin *w, WPARAM vk)
{
    uint32_t mods = au_win_mods();
    /* Ctrl-1 to Ctrl-8 choose a tab, Ctrl-9 the last. */
    if ((mods & AU_MOD_COMMAND) && !(mods & (AU_MOD_SHIFT | AU_MOD_OPTION)) && vk >= '1' && vk <= '9') {
        int n = au_bw_tab_count(w->bw);
        int i = vk == '9' ? n - 1 : (int)(vk - '1');
        if (i >= 0 && i < n)
            au_bw_select_tab(w->bw, i);
        au_win_kick();
        return true;
    }
    if (vk == VK_F5) {
        au_bw_reload_or_stop(w->bw, (mods & AU_MOD_COMMAND) != 0);
        au_win_kick();
        return true;
    }
    int key = au_win_special_key(vk);
    if (key == AU_KEY_NONE)
        return false;
    if (mods & AU_MOD_COMMAND) {
        switch (key) {
        case AU_KEY_LEFT:
        case AU_KEY_RIGHT:
        case AU_KEY_UP:
        case AU_KEY_DOWN:
        case AU_KEY_BACKSPACE:
        case AU_KEY_DELETE: mods = (mods & ~(uint32_t)AU_MOD_COMMAND) | AU_MOD_OPTION; break;
        default: break;
        }
    }
    send_key(w, key, 0, mods);
    return true;
}

uint32_t au_win_char(char *lead, WPARAM wp)
{
    unsigned char c = (unsigned char)wp;
    /* Return, Tab, Escape and Backspace came as keys; controls are
     * accelerators. */
    if (c < 0x20 || c == 0x7F)
        return 0;
    char bytes[3];
    int n;
    if (*lead) {
        bytes[0] = *lead;
        bytes[1] = (char)c;
        n = 2;
        *lead = 0;
    } else if (IsDBCSLeadByte(c)) {
        *lead = (char)c;
        return 0;
    } else {
        bytes[0] = (char)c;
        n = 1;
    }
    WCHAR wc[2];
    int wn = MultiByteToWideChar(CP_ACP, 0, bytes, n, wc, 2);
    return wn < 1 ? 0 : wc[0];
}

static void on_char(AuWin *w, WPARAM wp)
{
    uint32_t ch = au_win_char(&w->dbcs_lead, wp);
    if (ch)
        send_key(w, 0, ch, au_win_mods() & AU_MOD_SHIFT);
}

/* ---- The mouse ---- */

static void send_mouse(AuWin *w, AuEventType type, int x, int y, int button, uint32_t mods)
{
    AuEvent e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.time_ms = au_win_ms();
    e.x = x;
    e.y = y;
    e.button = button;
    e.clicks = w->clicks ? w->clicks : 1;
    e.mods = mods;
    au_bw_mouse(w->bw, &e);
    au_win_kick();
}

static void count_click(AuWin *w, int x, int y, int button)
{
    uint32_t now = (uint32_t)GetMessageTime();
    int dx = x - w->press_x, dy = y - w->press_y;
    int cx = GetSystemMetrics(SM_CXDOUBLECLK) / 2, cy = GetSystemMetrics(SM_CYDOUBLECLK) / 2;
    if (w->clicks && button == w->press_button && now - w->press_ms <= (uint32_t)GetDoubleClickTime() &&
        dx <= cx && dx >= -cx && dy <= cy && dy >= -cy)
        w->clicks = w->clicks < 3 ? w->clicks + 1 : 1;
    else
        w->clicks = 1;
    w->press_ms = now;
    w->press_x = x;
    w->press_y = y;
    w->press_button = button;
}

static uint32_t mods_of(WPARAM wp)
{
    uint32_t m = 0;
    if (wp & MK_SHIFT)
        m |= AU_MOD_SHIFT;
    if (wp & MK_CONTROL)
        m |= AU_MOD_COMMAND;
    if (GetKeyState(VK_MENU) < 0)
        m |= AU_MOD_OPTION;
    return m;
}

typedef BOOL(WINAPI *TrackMouseEventFn)(TRACKMOUSEEVENT *);

static void track_leave(AuWin *w)
{
    static TrackMouseEventFn track;
    static bool looked;
    if (w->tracking)
        return;
    w->tracking = true;
    if (!looked) {
        looked = true;
        track = (TrackMouseEventFn)(void (*)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "TrackMouseEvent");
    }
    if (track) {
        TRACKMOUSEEVENT t;
        memset(&t, 0, sizeof t);
        t.cbSize = sizeof t;
        t.dwFlags = TME_LEAVE;
        t.hwndTrack = w->page;
        track(&t);
    }
}

static void wheel(AuWin *w, int delta, bool horizontal, int sx, int sy)
{
    POINT p = {sx, sy};
    ScreenToClient(w->page, &p);
    AuEvent e;
    memset(&e, 0, sizeof e);
    e.type = AU_EVENT_SCROLL;
    e.time_ms = au_win_ms();
    e.x = p.x >= 0 && p.x < w->pw ? p.x : w->last_x;
    e.y = p.y >= 0 && p.y < w->ph ? p.y : w->last_y;
    uint32_t mods = au_win_mods();
    int d = -delta * WHEEL_STEP / WHEEL_DELTA;
    if (horizontal)
        d = -d; /* positive WM_MOUSEHWHEEL is to the right */
    if (horizontal || (mods & AU_MOD_SHIFT))
        e.dx = d;
    else
        e.dy = d;
    e.mods = mods & ~(uint32_t)AU_MOD_SHIFT;
    if (e.dx || e.dy)
        au_bw_mouse(w->bw, &e);
    au_win_kick();
}

LRESULT au_win_page_input(AuWin *w, UINT msg, WPARAM wp, LPARAM lp, bool *handled)
{
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    if (msg == au_win.wheel_msg && au_win.wheel_msg) {
        *handled = true;
        if (!au_win.modal) {
            POINT p;
            GetCursorPos(&p);
            wheel(w, (int)(short)wp, false, p.x, p.y);
        }
        return 0;
    }
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (au_win.modal) {
            *handled = true;
            return 0;
        }
        if (msg == WM_KEYDOWN && on_keydown(w, wp)) {
            *handled = true;
            return 0;
        }
        return 0;
    case WM_CHAR:
        *handled = true;
        if (!au_win.modal)
            on_char(w, wp);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        *handled = true;
        SetFocus(w->page);
        if (au_win.modal)
            return 0;
        int button = msg == WM_MBUTTONDOWN ? 1 : 0;
        uint32_t mods = mods_of(wp);
        if (button == 1)
            mods |= AU_MOD_COMMAND; /* a link opens in a new tab */
        count_click(w, x, y, button);
        w->pressed = true;
        w->click_mods = mods;
        SetCapture(w->page);
        send_mouse(w, AU_EVENT_MOUSE_DOWN, x, y, 0, mods);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
        *handled = true;
        if (!w->pressed)
            return 0;
        w->pressed = false;
        ReleaseCapture();
        if (!au_win.modal)
            send_mouse(w, AU_EVENT_MOUSE_UP, x, y, 0, w->click_mods | (mods_of(wp) & AU_MOD_SHIFT));
        return 0;
    case WM_MOUSEMOVE:
        *handled = true;
        w->last_x = x;
        w->last_y = y;
        track_leave(w);
        if (!au_win.modal)
            send_mouse(w, AU_EVENT_MOUSE_MOVE, x, y, w->pressed ? 0 : -1, mods_of(wp));
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w->page, &p);
            bool text = !au_win.modal && au_bw_text_field_at(w->bw, p.x, p.y);
            SetCursor(LoadCursorA(NULL, text ? IDC_IBEAM : IDC_ARROW));
            *handled = true;
            return TRUE;
        }
        return 0;
    case WM_MOUSELEAVE:
        *handled = true;
        w->tracking = false;
        if (!au_win.modal && !w->pressed) {
            au_bw_mouse_leave(w->bw);
            au_win_kick();
        }
        return 0;
    case WM_RBUTTONDOWN:
        *handled = true;
        SetFocus(w->page);
        return 0;
    case WM_RBUTTONUP:
        *handled = true;
        if (!au_win.modal)
            au_win_context_menu(w, x, y);
        return 0;
    case WM_XBUTTONDOWN:
        *handled = true;
        return TRUE;
    case WM_XBUTTONUP:
        *handled = true;
        if (!au_win.modal) {
            if (HIWORD(wp) == 1)
                au_bw_back(w->bw);
            else if (HIWORD(wp) == 2)
                au_bw_forward(w->bw);
            au_win_kick();
        }
        return TRUE;
    case AU_WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        *handled = true;
        if (!au_win.modal)
            wheel(w, (short)HIWORD(wp), msg == WM_MOUSEHWHEEL, x, y);
        return 0;
    case WM_CAPTURECHANGED:
        if (w->pressed && (HWND)lp != w->page) {
            w->pressed = false;
            if (!au_win.modal)
                send_mouse(w, AU_EVENT_MOUSE_UP, w->last_x, w->last_y, 0, w->click_mods);
        }
        return 0;
    default: return 0;
    }
}
