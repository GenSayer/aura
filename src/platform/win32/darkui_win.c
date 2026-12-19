/* The dark look of menus, dialogs and secondary windows, on Windows 10
 * 1809 and later (docs/win32.md, "Appearance").
 *
 * Everything here waits for au_win.dark_ui, which au_win_dark_ui_set sets
 * only there: an older Windows, and every Windows in the light look, gets
 * the system's colours and controls, untouched. The calls are looked up
 * at run time, as Windows 95 and NT 3.51 have none of them.
 *
 * Windows has dark styles for push buttons, fields, drop-down lists and
 * scroll bars, and dark menus and file dialogs for a program that asks
 * (by calls it exports without names). The rest is done here: the colours
 * of labels and fields (WM_CTLCOLOR), the words of check boxes and radio
 * buttons, which the dark style leaves black, tabs, group boxes and list
 * headings. */
#include "win32.h"

#include <commctrl.h>
#include <string.h>

#define GREY(v) RGB(v, v, v)
#define OLD_PROC "AuraDarkProc" /* a window property: the procedure before ours */

/* Newer than the oldest headers. */
#define CUSTOM_DRAW ((UINT)-12) /* NM_CUSTOMDRAW */
enum {
    STAGE_PREPAINT = 1, STAGE_ITEM_PREPAINT = 0x10001,       /* CDDS_* */
    DRAW_DEFAULT = 0, DRAW_SKIP = 4, DRAW_NOTIFY_ITEMS = 0x20, /* CDRF_* */
    IS_PRESSED = 1, IS_DISABLED = 4, IS_FOCUSED = 0x10, IS_HOT = 0x40, /* CDIS_* */
    QUERY_UI_STATE = 0x129, HIDE_FOCUS = 1, HIDE_ACCEL = 2,
    HIDE_PREFIX = 0x00100000 /* DT_HIDEPREFIX */
};
typedef struct CustomDraw { /* NMCUSTOMDRAW */
    NMHDR hdr;
    DWORD stage;
    HDC dc;
    RECT rc;
    DWORD_PTR item;
    UINT state;
    LPARAM param;
} CustomDraw;

typedef HANDLE Theme;
typedef HRESULT(WINAPI *SetWindowThemeFn)(HWND, const WCHAR *, const WCHAR *);
typedef Theme(WINAPI *OpenThemeDataFn)(HWND, const WCHAR *);
typedef HRESULT(WINAPI *CloseThemeDataFn)(Theme);
typedef HRESULT(WINAPI *DrawThemeBackgroundFn)(Theme, HDC, int, int, const RECT *, const RECT *);
typedef HRESULT(WINAPI *GetThemePartSizeFn)(Theme, HDC, int, int, const RECT *, int, SIZE *);
typedef HRESULT(WINAPI *SetWindowAttributeFn)(HWND, DWORD, const void *, DWORD);
/* uxtheme.dll's nameless calls. 135 takes a BOOL in 1809 and one of
 * AppMode from 1903 (build 18362). */
typedef int(WINAPI *AppModeFn)(int);
typedef void(WINAPI *FlushMenusFn)(void);
typedef BYTE(WINAPI *AllowDarkFn)(HWND, BOOL);
enum { MODE_FORCE_DARK = 2, MODE_FORCE_LIGHT = 3 };

static struct {
    bool looked;
    DWORD build;
    SetWindowThemeFn set_theme;
    OpenThemeDataFn open;
    CloseThemeDataFn close;
    DrawThemeBackgroundFn draw;
    GetThemePartSizeFn part_size;
    SetWindowAttributeFn set_attribute;
    AppModeFn app_mode;
    FlushMenusFn flush_menus;
    AllowDarkFn allow;
} ux;

/* Windows 10 1809 is build 17763. False: an older one, or a call that
 * everything needs is missing. */
static bool look_up(void)
{
    if (!ux.looked) {
        ux.looked = true;
        OSVERSIONINFOA v;
        memset(&v, 0, sizeof v);
        v.dwOSVersionInfoSize = sizeof v;
        if (!GetVersionExA(&v) || v.dwPlatformId != VER_PLATFORM_WIN32_NT || v.dwMajorVersion < 10 ||
            v.dwBuildNumber < 17763)
            return false;
        HMODULE t = LoadLibraryA("uxtheme.dll"), dwm = LoadLibraryA("dwmapi.dll");
        if (!t)
            return false;
#define FIND(type, lib, name) ((type)(void (*)(void))GetProcAddress(lib, name))
#define NAMELESS(n) ((LPCSTR)(ULONG_PTR)(n))
        ux.build = v.dwBuildNumber;
        ux.open = FIND(OpenThemeDataFn, t, "OpenThemeData");
        ux.close = FIND(CloseThemeDataFn, t, "CloseThemeData");
        ux.draw = FIND(DrawThemeBackgroundFn, t, "DrawThemeBackground");
        ux.part_size = FIND(GetThemePartSizeFn, t, "GetThemePartSize");
        ux.allow = FIND(AllowDarkFn, t, NAMELESS(133));
        ux.app_mode = FIND(AppModeFn, t, NAMELESS(135));
        ux.flush_menus = FIND(FlushMenusFn, t, NAMELESS(136));
        if (dwm)
            ux.set_attribute = FIND(SetWindowAttributeFn, dwm, "DwmSetWindowAttribute");
        if (ux.open && ux.close && ux.draw && ux.part_size)
            ux.set_theme = FIND(SetWindowThemeFn, t, "SetWindowTheme");
    }
    return ux.set_theme != NULL;
}

/* ---- Colours ---- */

COLORREF au_win_sys_colour(int index)
{
    if (au_win.dark_ui)
        switch (index) {
        case COLOR_WINDOW: return GREY(30);
        case COLOR_BTNFACE: return GREY(43); /* the painted chrome's (appearance_win.c) */
        case COLOR_WINDOWTEXT:
        case COLOR_BTNTEXT: return GREY(232);
        case COLOR_GRAYTEXT: return GREY(140);
        case COLOR_BTNSHADOW: return GREY(96);
        case COLOR_BTNHIGHLIGHT: return GREY(50);
        case COLOR_HIGHLIGHT: return RGB(38, 79, 120);
        case COLOR_HIGHLIGHTTEXT: return GREY(255);
        default: break;
        }
    return GetSysColor(index);
}

HBRUSH au_win_sys_brush(int index)
{
    static HBRUSH made[32];
    if (!au_win.dark_ui || index < 0 || index >= 32)
        return GetSysColorBrush(index);
    if (!made[index])
        made[index] = CreateSolidBrush(au_win_sys_colour(index));
    return made[index] ? made[index] : GetSysColorBrush(index);
}

static LRESULT colours(HDC dc, int text, int back)
{
    SetTextColor(dc, au_win_sys_colour(text));
    SetBkColor(dc, au_win_sys_colour(back));
    return (LRESULT)au_win_sys_brush(back);
}

/* ---- Drawing what has no dark style ---- */

static bool is_class(HWND h, const char *name)
{
    char c[40] = "";
    GetClassNameA(h, c, sizeof c);
    return !lstrcmpiA(c, name);
}

static int button_type(HWND h)
{
    return (int)(GetWindowLongPtrA(h, GWL_STYLE) & 0xF);
}

/* A check box or radio button: Windows' own dark mark, and the words. */
static bool draw_check(const CustomDraw *cd)
{
    HWND h = cd->hdr.hwndFrom;
    int type = button_type(h);
    bool radio = type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON;
    if (!radio && type != BS_CHECKBOX && type != BS_AUTOCHECKBOX)
        return false;
    Theme t = ux.open(h, L"Button");
    if (!t)
        return false;
    int part = radio ? 2 : 3; /* BP_RADIOBUTTON, BP_CHECKBOX */
    int state = cd->state & IS_DISABLED ? 4 : cd->state & IS_PRESSED ? 3 : cd->state & IS_HOT ? 2 : 1;
    if (SendMessageA(h, BM_GETCHECK, 0, 0) == BST_CHECKED)
        state += 4;
    RECT all, mark;
    GetClientRect(h, &all);
    FillRect(cd->dc, &all, au_win_sys_brush(COLOR_BTNFACE));
    SIZE sz = {13, 13};
    ux.part_size(t, cd->dc, part, state, NULL, 1 /* TS_TRUE */, &sz);
    mark.left = all.left;
    mark.top = (all.top + all.bottom - sz.cy) / 2;
    mark.right = mark.left + sz.cx;
    mark.bottom = mark.top + sz.cy;
    ux.draw(t, cd->dc, part, state, &mark, NULL);
    ux.close(t);

    char s[256] = "";
    GetWindowTextA(h, s, sizeof s);
    HFONT font = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(cd->dc, font) : NULL;
    LRESULT ui = SendMessageA(h, QUERY_UI_STATE, 0, 0);
    UINT how = DT_LEFT | DT_SINGLELINE | DT_VCENTER | (ui & HIDE_ACCEL ? HIDE_PREFIX : 0);
    RECT r = {mark.right + 4, all.top, all.right, all.bottom}, ink = {0, 0, 0, 0};
    SetBkMode(cd->dc, TRANSPARENT);
    SetTextColor(cd->dc, au_win_sys_colour(cd->state & IS_DISABLED ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
    DrawTextA(cd->dc, s, -1, &r, how);
    if ((cd->state & IS_FOCUSED) && !(ui & HIDE_FOCUS) && *s) {
        DrawTextA(cd->dc, s, -1, &ink, DT_SINGLELINE | DT_CALCRECT);
        int top = (all.top + all.bottom - ink.bottom) / 2;
        RECT f = {r.left - 1, top, r.left + ink.right + 1, top + ink.bottom};
        SetTextColor(cd->dc, GREY(255)); /* what DrawFocusRect takes */
        SetBkColor(cd->dc, GREY(0));
        DrawFocusRect(cd->dc, &f);
    }
    if (old)
        SelectObject(cd->dc, old);
    return true;
}

static void paint_tabs(HWND h, HDC dc)
{
    RECT all, page;
    GetClientRect(h, &all);
    FillRect(dc, &all, au_win_sys_brush(COLOR_BTNFACE));
    page = all;
    SendMessageA(h, TCM_ADJUSTRECT, FALSE, (LPARAM)&page);
    RECT edge = {all.left, page.top - 3, all.right, all.bottom};
    FrameRect(dc, &edge, au_win_sys_brush(COLOR_BTNSHADOW));
    HFONT font = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, au_win_sys_colour(COLOR_BTNTEXT));
    int n = (int)SendMessageA(h, TCM_GETITEMCOUNT, 0, 0), sel = (int)SendMessageA(h, TCM_GETCURSEL, 0, 0);
    for (int k = 0; k <= n; k++) {
        int i = k < n ? k : sel; /* the chosen tab last, over its neighbours */
        if (i < 0 || (k < n && i == sel))
            continue;
        char s[80] = "";
        RECT r;
        TCITEMA it;
        memset(&it, 0, sizeof it);
        it.mask = TCIF_TEXT;
        it.pszText = s;
        it.cchTextMax = sizeof s;
        if (!SendMessageA(h, TCM_GETITEMRECT, (WPARAM)i, (LPARAM)&r) ||
            !SendMessageA(h, TCM_GETITEMA, (WPARAM)i, (LPARAM)&it))
            continue;
        bool joins = i == sel && r.bottom + 4 > edge.top; /* not in the row above */
        if (i == sel)
            InflateRect(&r, 1, 1);
        if (joins)
            r.bottom = edge.top + 1;
        FillRect(dc, &r, au_win_sys_brush(i == sel ? COLOR_BTNFACE : COLOR_WINDOW));
        FrameRect(dc, &r, au_win_sys_brush(COLOR_BTNSHADOW));
        if (joins) { /* open to the page below it */
            RECT gap = {r.left + 1, r.bottom - 1, r.right - 1, r.bottom};
            FillRect(dc, &gap, au_win_sys_brush(COLOR_BTNFACE));
        }
        DrawTextA(dc, s, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (i == sel && GetFocus() == h && !(SendMessageA(h, QUERY_UI_STATE, 0, 0) & HIDE_FOCUS)) {
            InflateRect(&r, -3, -3);
            SetBkColor(dc, GREY(0));
            DrawFocusRect(dc, &r);
        }
    }
    if (old)
        SelectObject(dc, old);
}

static void paint_group(HWND h, HDC dc)
{
    char s[80] = "";
    RECT r;
    SIZE sz = {0, 0};
    GetClientRect(h, &r);
    GetWindowTextA(h, s, sizeof s);
    HFONT font = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    HGDIOBJ old = font ? SelectObject(dc, font) : NULL;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    r.top += sz.cy / 2;
    FrameRect(dc, &r, au_win_sys_brush(COLOR_BTNSHADOW));
    RECT t = {r.left + 7, 0, r.left + 11 + sz.cx, sz.cy};
    FillRect(dc, &t, au_win_sys_brush(COLOR_BTNFACE));
    t.left += 2;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, au_win_sys_colour(COLOR_BTNTEXT));
    DrawTextA(dc, s, -1, &t, DT_LEFT | DT_SINGLELINE);
    if (old)
        SelectObject(dc, old);
}

/* ---- Messages ---- */

bool au_win_dark_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    (void)hwnd;
    if (!au_win.dark_ui)
        return false;
    switch (msg) {
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: *result = colours((HDC)wp, COLOR_WINDOWTEXT, COLOR_WINDOW); return true;
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: *result = colours((HDC)wp, COLOR_BTNTEXT, COLOR_BTNFACE); return true;
    case WM_NOTIFY: {
        const CustomDraw *cd = (const CustomDraw *)lp;
        if (cd->hdr.code != CUSTOM_DRAW || cd->stage != STAGE_PREPAINT || !is_class(cd->hdr.hwndFrom, "BUTTON") ||
            !draw_check(cd))
            return false;
        *result = DRAW_SKIP;
        return true;
    }
    default: return false;
    }
}

bool au_win_dark_erase(HWND hwnd, HDC dc)
{
    RECT r;
    if (!au_win.dark_ui)
        return false;
    GetClientRect(hwnd, &r);
    FillRect(dc, &r, au_win_sys_brush(COLOR_BTNFACE));
    return true;
}

/* Before the own procedure of a tab control, group box, list view or one
 * of the system's dialogs. In the light look it only passes messages on. */
static LRESULT CALLBACK before_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC old = (WNDPROC)GetPropA(hwnd, OLD_PROC);
    if (!old)
        return DefWindowProcA(hwnd, msg, wp, lp);
    LRESULT r;
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)old);
        RemovePropA(hwnd, OLD_PROC);
    } else if (au_win.dark_ui && (msg == WM_PAINT || msg == WM_ERASEBKGND)) {
        bool tabs = is_class(hwnd, WC_TABCONTROLA);
        if (tabs || is_class(hwnd, "BUTTON")) {
            if (msg == WM_ERASEBKGND)
                return 1;
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (tabs)
                paint_tabs(hwnd, dc);
            else
                paint_group(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
    } else if (au_win.dark_ui && msg == WM_NOTIFY && is_class(hwnd, WC_LISTVIEWA)) {
        /* The headings: Windows' dark style, whose words are black. */
        const CustomDraw *cd = (const CustomDraw *)lp;
        if (cd->hdr.code == CUSTOM_DRAW && cd->stage == STAGE_PREPAINT)
            return DRAW_NOTIFY_ITEMS;
        if (cd->hdr.code == CUSTOM_DRAW && cd->stage == STAGE_ITEM_PREPAINT) {
            SetTextColor(cd->dc, au_win_sys_colour(COLOR_BTNTEXT));
            return DRAW_DEFAULT;
        }
    } else if (au_win_dark_message(hwnd, msg, wp, lp, &r)) {
        return r;
    }
    return CallWindowProcA(old, hwnd, msg, wp, lp);
}

static void put_before(HWND h)
{
    if (GetPropA(h, OLD_PROC))
        return;
    LONG_PTR old = GetWindowLongPtrA(h, GWLP_WNDPROC);
    if (old && SetPropA(h, OLD_PROC, (HANDLE)old))
        SetWindowLongPtrA(h, GWLP_WNDPROC, (LONG_PTR)before_proc);
}

/* ---- Giving windows the look ---- */

void au_win_dark_control(HWND h)
{
    /* Nothing to do, and nothing to undo, until the dark look was on. */
    if (!h || !ux.set_theme)
        return;
    bool on = au_win.dark_ui;
    const WCHAR *style = L"DarkMode_Explorer";
    if (is_class(h, "EDIT")) {
        if (!(GetWindowLongPtrA(h, GWL_STYLE) & WS_VSCROLL))
            style = L"DarkMode_CFD";
    } else if (is_class(h, "COMBOBOX")) {
        style = L"DarkMode_CFD";
    } else if (is_class(h, WC_HEADERA)) {
        style = L"DarkMode_ItemsView";
    } else if (is_class(h, "STATIC")) {
        return;
    } else if (is_class(h, WC_TABCONTROLA) || (is_class(h, "BUTTON") && button_type(h) == BS_GROUPBOX)) {
        if (on)
            put_before(h);
        return;
    } else if (is_class(h, WC_LISTVIEWA)) {
        if (on)
            put_before(h);
        SendMessageA(h, LVM_SETBKCOLOR, 0, (LPARAM)au_win_sys_colour(COLOR_WINDOW));
        au_win_dark_control(GetWindow(h, GW_CHILD)); /* the headings */
    } else if (is_class(h, WC_TREEVIEWA)) {
        SendMessageA(h, 0x111D /* TVM_SETBKCOLOR */, 0, (LPARAM)au_win_sys_colour(COLOR_WINDOW));
        SendMessageA(h, 0x111E /* TVM_SETTEXTCOLOR */, 0, (LPARAM)au_win_sys_colour(COLOR_WINDOWTEXT));
    }
    if (ux.allow)
        ux.allow(h, on);
    ux.set_theme(h, on ? style : NULL, NULL);
}

static BOOL CALLBACK each_child(HWND h, LPARAM unused)
{
    (void)unused;
    au_win_dark_control(h);
    return TRUE;
}

void au_win_dark_window(HWND top)
{
    if (!top || !ux.set_theme)
        return;
    BOOL on = au_win.dark_ui;
    if (ux.allow)
        ux.allow(top, on);
    if (ux.set_attribute) /* DWMWA_USE_IMMERSIVE_DARK_MODE, 19 before build 18985 */
        ux.set_attribute(top, ux.build >= 18985 ? 20 : 19, &on, sizeof on);
    EnumChildWindows(top, each_child, 0);
    if (IsWindowVisible(top)) {
        SetWindowPos(top, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        RedrawWindow(top, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    }
}

void au_win_dark_dialog(HWND dialog)
{
    if (!dialog || !au_win.dark_ui)
        return;
    put_before(dialog);
    au_win_dark_window(dialog);
}

void au_win_dark_ui_set(bool dark)
{
    dark = dark && look_up();
    if (dark == au_win.dark_ui)
        return;
    au_win.dark_ui = dark;
    if (ux.app_mode)
        ux.app_mode(ux.build < 18362 ? dark : dark ? MODE_FORCE_DARK : MODE_FORCE_LIGHT);
    if (ux.flush_menus)
        ux.flush_menus();
}
