/* The Appearance preference on Windows (docs/win32.md, "Appearance").
 *
 * Pages follow the preference through the model (au_browser_dark). Here
 * the system's light or dark setting is read for Same as system, and the
 * browser windows follow the same choice: the painted chrome, the address
 * field and the status bar on every Windows, the title bar, the menu bar
 * and the page's scroll bars where Windows can draw them dark (Windows 10
 * 1809 and later). darkui_win.c does open menus, dialogs and secondary
 * windows there. With high contrast on, the windows keep the user's scheme.
 *
 * The tick compares what is shown with what is wanted, so a change in
 * Preferences, its Cancel and a change in Windows all take the same way
 * and no control is touched from a notification. */
#include "windows_win.h"

#include <commctrl.h>
#include <string.h>

#ifndef SPI_GETHIGHCONTRAST
#define SPI_GETHIGHCONTRAST 66
#endif
#define HIGH_CONTRAST_ON 1 /* HCF_HIGHCONTRASTON */

/* winuser.h's HIGHCONTRASTA, which the oldest headers lack. */
typedef struct HighContrast {
    UINT size;
    DWORD flags;
    LPSTR scheme;
} HighContrast;

typedef HRESULT(WINAPI *SetWindowAttributeFn)(HWND, DWORD, const void *, DWORD);
typedef HRESULT(WINAPI *SetWindowThemeFn)(HWND, const WCHAR *, const WCHAR *);

/* winuser.h's MENUBARINFO, which the oldest headers lack. */
typedef struct MenuBarInfo {
    DWORD size;
    RECT bar;
    HMENU menu;
    HWND window;
    DWORD focused;
} MenuBarInfo;
typedef BOOL(WINAPI *GetMenuBarInfoFn)(HWND, LONG, LONG, MenuBarInfo *);

/* The messages with which the visual styles draw a menu bar. They are not
 * documented; a Windows that does not send them shows a light bar. */
#define MSG_DRAW_MENU 0x0091
#define MSG_DRAW_MENU_ITEM 0x0092
typedef struct DrawMenu {
    HMENU menu;
    HDC dc;
    DWORD flags;
} DrawMenu;
typedef struct DrawMenuItem {
    DRAWITEMSTRUCT dis;
    DrawMenu um;
    int position; /* more follows */
} DrawMenuItem;
enum { ITEM_HOT = 0x40, ITEM_INACTIVE = 0x80, ITEM_NO_ACCEL = 0x100 }; /* ODS_* newer than NT 4 */
#define HIDE_PREFIX 0x00100000 /* DT_HIDEPREFIX */

static struct {
    bool high_contrast;
    bool looked; /* for the calls below */
    DWORD title_attribute;
    SetWindowAttributeFn set_attribute;
    SetWindowThemeFn set_theme;
    GetMenuBarInfoFn menu_bar_info;
    HBRUSH face, field; /* made when first dark */
    WNDPROC status_proc; /* the status bar's own procedure */
} ap;

/* The greys the controls share with the painted chrome. */
#define DARK_FACE 43
#define DARK_FIELD 30
#define DARK_INK 232
#define DARK_LINE 70
#define DARK_HOT 62
#define DARK_DIM 160
#define GREY(v) AU_RGB(v, v, v)
#define SYS_GREY(v) RGB(v, v, v)

/* ---- The system's setting ---- */

/* Windows 10 and later say in the registry whether programs should be
 * dark. Older ones are light. */
static void read_system(void)
{
    HKEY k;
    DWORD light = 1, size = sizeof light, type = 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, "AppsUseLightTheme", NULL, &type, (BYTE *)&light, &size) != ERROR_SUCCESS ||
            type != REG_DWORD)
            light = 1;
        RegCloseKey(k);
    }
    if (au_win.browser->system_dark != !light)
        au_browser_set_system_dark(au_win.browser, !light);

    HighContrast hc;
    memset(&hc, 0, sizeof hc);
    hc.size = sizeof hc;
    ap.high_contrast = SystemParametersInfoA(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.flags & HIGH_CONTRAST_ON);
}

/* ---- The dark look ---- */

void au_win_dark_palette(AuChromePalette *p)
{
    p->face = GREY(DARK_FACE);
    p->light = GREY(74);
    p->shadow = GREY(28);
    p->frame = GREY(88);
    p->dark = GREY(20);
    p->ink = GREY(DARK_INK);
    p->icon = GREY(220);
    p->icon_off = GREY(112);
    p->field = GREY(DARK_FIELD);
    p->focus = AU_RGB(96, 150, 220);
    p->button_hover = GREY(DARK_HOT);
    p->button_pressed = GREY(34);
    p->pressed_hi = GREY(24);
    p->pressed_lo = GREY(62);
    p->strip = GREY(30);
    p->strip_line = GREY(22);
    p->column = GREY(36);
    p->column_line = GREY(24);
    p->tab_off = GREY(37);
    p->tab_hover = GREY(52);
    p->tab_off_edge = GREY(26);
    p->row_active = GREY(60);
    p->ink_inactive = GREY(DARK_DIM);
    p->ink_unloaded = GREY(136);
    p->glyph = GREY(170);
    p->close_hover = GREY(190); /* the cross on it is in light */
    p->close_pressed = GREY(220);
    p->close_ink = GREY(190);
    p->divider = GREY(DARK_LINE);
    p->splitter_hot = GREY(DARK_LINE);
    p->flat_buttons = true;
}

HBRUSH au_win_face_brush(void)
{
    return au_win.dark && ap.face ? ap.face : (HBRUSH)(COLOR_BTNFACE + 1);
}

/* WM_CTLCOLOREDIT of the address field: its brush, or NULL for the
 * system's colours. */
HBRUSH au_win_field_colours(HDC dc)
{
    if (!au_win.dark || !ap.field)
        return NULL;
    SetTextColor(dc, SYS_GREY(DARK_INK));
    SetBkColor(dc, SYS_GREY(DARK_FIELD));
    return ap.field;
}

/* Finds the calls that make the title, menu and scroll bars dark. The
 * theme and the attribute exist from Windows 10 1809 (build 17763); the
 * attribute got its present number in build 18985. */
static void look_up(void)
{
    if (ap.looked)
        return;
    ap.looked = true;
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v) || v.dwPlatformId != VER_PLATFORM_WIN32_NT || v.dwMajorVersion < 10 ||
        v.dwBuildNumber < 17763)
        return;
    ap.title_attribute = v.dwBuildNumber >= 18985 ? 20 : 19; /* DWMWA_USE_IMMERSIVE_DARK_MODE */
    ap.menu_bar_info =
        (GetMenuBarInfoFn)(void (*)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "GetMenuBarInfo");
    HMODULE dwm = LoadLibraryA("dwmapi.dll"), theme = LoadLibraryA("uxtheme.dll");
    if (dwm)
        ap.set_attribute = (SetWindowAttributeFn)(void (*)(void))GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (theme)
        ap.set_theme = (SetWindowThemeFn)(void (*)(void))GetProcAddress(theme, "SetWindowTheme");
}

/* ---- The menu bar ---- */

static bool menu_bar_rect(HWND hwnd, RECT *r) /* in the window's coordinates */
{
    MenuBarInfo m;
    RECT wr;
    memset(&m, 0, sizeof m);
    m.size = sizeof m;
    if (!ap.menu_bar_info || !ap.menu_bar_info(hwnd, (LONG)0xFFFFFFFD /* OBJID_MENU */, 0, &m))
        return false;
    GetWindowRect(hwnd, &wr);
    *r = m.bar;
    OffsetRect(r, -wr.left, -wr.top);
    return true;
}

static void draw_menu_item(const DrawMenuItem *d)
{
    char s[64] = "";
    GetMenuStringA(d->um.menu, (UINT)d->position, s, sizeof s, MF_BYPOSITION);
    UINT state = d->dis.itemState;
    RECT r = d->dis.rcItem;
    SetBkColor(d->um.dc, state & (ITEM_HOT | ODS_SELECTED) ? SYS_GREY(DARK_HOT) : SYS_GREY(DARK_FACE));
    ExtTextOutA(d->um.dc, 0, 0, ETO_OPAQUE, &r, "", 0, NULL);
    SetBkMode(d->um.dc, TRANSPARENT);
    SetTextColor(d->um.dc, state & (ITEM_INACTIVE | ODS_GRAYED | ODS_DISABLED) ? SYS_GREY(DARK_DIM) : SYS_GREY(DARK_INK));
    DrawTextA(d->um.dc, s, -1, &r,
              DT_CENTER | DT_SINGLELINE | DT_VCENTER | (state & ITEM_NO_ACCEL ? HIDE_PREFIX : 0));
}

bool au_win_dark_menu(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    RECT r;
    if (!au_win.dark || !ap.menu_bar_info)
        return false;
    switch (msg) {
    case MSG_DRAW_MENU:
        if (!menu_bar_rect(hwnd, &r))
            return false;
        FillRect(((const DrawMenu *)lp)->dc, &r, ap.face);
        *result = 0;
        return true;
    case MSG_DRAW_MENU_ITEM:
        draw_menu_item((const DrawMenuItem *)lp);
        *result = 0;
        return true;
    case WM_NCPAINT:
    case WM_NCACTIVATE: {
        /* Windows draws a light line between the bar and the client area. */
        *result = DefWindowProcA(hwnd, msg, wp, lp);
        HDC dc = menu_bar_rect(hwnd, &r) ? GetWindowDC(hwnd) : NULL;
        if (dc) {
            r.top = r.bottom;
            r.bottom++;
            FillRect(dc, &r, ap.face);
            ReleaseDC(hwnd, dc);
        }
        return true;
    }
    default: return false;
    }
}

/* ---- The status bar ----
 * The common control takes no text colour, and with visual styles no
 * background either, so in the dark look its parts are painted here. */

static void status_paint(HWND hwnd, HDC dc)
{
    RECT all;
    GetClientRect(hwnd, &all);
    FillRect(dc, &all, ap.face);
    RECT top = {all.left, all.top, all.right, all.top + 1};
    SetBkColor(dc, SYS_GREY(DARK_LINE));
    ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &top, "", 0, NULL);
    HFONT font = (HFONT)SendMessageA(hwnd, WM_GETFONT, 0, 0);
    HGDIOBJ old = SelectObject(dc, font ? font : au_win.ui_font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, SYS_GREY(DARK_INK));
    int parts = (int)SendMessageA(hwnd, SB_GETPARTS, 0, 0);
    for (int i = 0; i < parts; i++) {
        RECT r;
        if (!SendMessageA(hwnd, SB_GETRECT, (WPARAM)i, (LPARAM)&r))
            continue;
        size_t n = LOWORD(SendMessageA(hwnd, SB_GETTEXTLENGTHA, (WPARAM)i, 0));
        char *s = au_calloc(n + 1);
        SendMessageA(hwnd, SB_GETTEXTA, (WPARAM)i, (LPARAM)s);
        r.left += 4;
        DrawTextA(dc, s, -1, &r, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        au_free(s);
    }
    SelectObject(dc, old);
}

static LRESULT CALLBACK status_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (au_win.dark && ap.face) {
        if (msg == WM_ERASEBKGND)
            return 1;
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            status_paint(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return CallWindowProcA(ap.status_proc, hwnd, msg, wp, lp);
}

/* ---- Following the preference ---- */

static void show(AuWin *w)
{
    if (ap.set_attribute) {
        BOOL on = au_win.dark;
        ap.set_attribute(w->hwnd, ap.title_attribute, &on, sizeof on);
    }
    if (ap.set_theme)
        ap.set_theme(w->page, au_win.dark ? L"DarkMode_Explorer" : NULL, NULL);
    /* Windows 10 redraws a title bar only when the frame changes. */
    SetWindowPos(w->hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RedrawWindow(w->hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void au_win_appearance_window(AuWin *w)
{
    ap.status_proc = (WNDPROC)SetWindowLongPtrA(w->status, GWLP_WNDPROC, (LONG_PTR)status_proc);
    if (au_win.dark)
        show(w);
}

void au_win_appearance_sync(bool system_changed)
{
    if (system_changed)
        read_system();
    bool dark = au_browser_dark(au_win.browser) && !ap.high_contrast;
    if (dark == au_win.dark)
        return;
    if (dark) {
        look_up();
        if (!ap.face)
            ap.face = CreateSolidBrush(SYS_GREY(DARK_FACE));
        if (!ap.field)
            ap.field = CreateSolidBrush(SYS_GREY(DARK_FIELD));
        if (!ap.face || !ap.field)
            return;
    }
    au_win.dark = dark;
    bool had_ui = au_win.dark_ui;
    au_win_dark_ui_set(dark);
    au_win_chrome_colours();
    for (AuWin *w = au_win.wins; w; w = w->next)
        if (!w->freed)
            show(w);
    if (au_win.dark_ui == had_ui)
        return;
    for (AuTool *t = au_win_tools(); t; t = t->next) {
        au_win_dark_window(t->hwnd);
        SendMessageA(t->hwnd, WM_SYSCOLORCHANGE, 0, 0); /* what it has painted is stale */
    }
    if (au_win.dark_ui)
        au_win_dark_dialog(au_win.find_dlg);
    else
        au_win_dark_window(au_win.find_dlg);
}
