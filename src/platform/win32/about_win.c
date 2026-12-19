/* The About box, laid out as on Mac OS 9 (src/platform/macos9/aboutbox.c):
 * the kookaburra, the name and version, what Aura is (AU_TAGLINE, as every
 * port says it), a link to the home page, who made it, the libraries it is
 * built on, the machine it runs on, and a quip. A click on the kookaburra
 * shows the next quip; a click on the link opens the home page in a new
 * tab. Credits & Licences opens about:licences, which lists every bundled
 * font, library and data set (src/browser/credits.c).
 *
 * Everything but the two buttons is drawn on WM_PAINT, in fonts made from
 * the controls' font, so it looks right in each system's scheme. */
#include "windows_win.h"

#include "browser/credits.h"
#include "browser/sysinfo.h"

#include <stdio.h>
#include <string.h>

enum { ID_LICENCES = 101 };
enum { MARGIN = 16, ICON = 64, GAP = 16, WIDTH = 460 };

static const char *const quips[] = {
    "The kookaburra laughs at 100 MHz.",
    "Bringing the modern web to PCs older than some of the people who write it.",
    "Kookaburras eat snakes. Aura eats JavaScript.",
    "Best viewed on a PC with a turbo button.",
    "Rendering the web one pixel at a time, which is how it was always done.",
    "No megabytes were wasted in the making of this browser. Well, a few.",
    "Classic grey, modern web.",
    "Something broke? Develop > Report a Problem writes it up for you.",
};
enum { QUIPS = (int)(sizeof quips / sizeof quips[0]) };

typedef struct About {
    AuTool t; /* first */
    HWND licences, ok;
    HFONT title, body, small, italic, link;
    int quip;
    char version[96], libs[200], machine[200];
    /* Where things are, in client coordinates. */
    RECT icon, name, ver, tagline, url, rule, written, libs_r, machine_r, quip_r;
} About;

static About *g_about;

static const char *const k_written = "Originally Written by " AU_AUTHOR ", with help from Claude.\n"
                                     "Windows Port by GenSayer.";
static const char *const k_url = AU_REPOSITORY;
static const char *const k_name = "Aura Win32"; /* not upstream's Aura */

static bool is_button(HWND h)
{
    return h && (h == g_about->licences || h == g_about->ok);
}

/* A font like the controls' one: size times its height, bold, italic or
 * underlined. MS Sans Serif and its kin are bitmap faces that grow
 * coarsely, so large text takes Arial, which every system here has. */
static HFONT make_font(double size, bool bold, bool italic, bool underline)
{
    LOGFONTA lf;
    memset(&lf, 0, sizeof lf);
    if (!au_win.ui_font || !GetObjectA(au_win.ui_font, sizeof lf, &lf)) {
        lf.lfHeight = -11;
        strcpy(lf.lfFaceName, "MS Sans Serif");
    }
    int h = lf.lfHeight < 0 ? -lf.lfHeight : lf.lfHeight ? lf.lfHeight : 11;
    lf.lfHeight = -(int)(h * size + 0.5);
    lf.lfWidth = 0;
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfItalic = (BYTE)italic;
    lf.lfUnderline = (BYTE)underline;
    if (size > 1.2 && (!lstrcmpiA(lf.lfFaceName, "MS Sans Serif") || !lstrcmpiA(lf.lfFaceName, "System") ||
                       !lstrcmpiA(lf.lfFaceName, "Helv"))) {
        strcpy(lf.lfFaceName, "Arial");
        lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
    }
    return CreateFontIndirectA(&lf);
}

/* The height text takes when wrapped to width w. */
static int text_height(HDC dc, HFONT f, const char *s, int w)
{
    HGDIOBJ old = SelectObject(dc, f);
    RECT r = {0, 0, w, 0};
    DrawTextA(dc, s, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.bottom;
}

static void set_rect(RECT *r, int x, int y, int w, int h)
{
    r->left = x;
    r->top = y;
    r->right = x + w;
    r->bottom = y + h;
}

/* Places everything; returns the height of the client area. */
static int layout(About *a, HDC dc)
{
    int x = MARGIN + ICON + GAP, w = WIDTH - x - MARGIN, y = MARGIN;
    set_rect(&a->icon, MARGIN, MARGIN, ICON, ICON);
    set_rect(&a->name, x, y, w, text_height(dc, a->title, k_name, w));
    y = a->name.bottom;
    set_rect(&a->ver, x, y, w, text_height(dc, a->small, a->version, w));
    y = a->ver.bottom + 4;
    set_rect(&a->tagline, x, y, w, text_height(dc, a->body, AU_TAGLINE, w));
    y = a->tagline.bottom + 8;
    HGDIOBJ old = SelectObject(dc, a->link);
    SIZE sz;
    GetTextExtentPoint32A(dc, k_url, (int)strlen(k_url), &sz);
    SelectObject(dc, old);
    set_rect(&a->url, x, y, sz.cx, sz.cy);
    y = a->url.bottom;
    if (y < a->icon.bottom)
        y = a->icon.bottom;
    y += 12;
    int full = WIDTH - 2 * MARGIN;
    set_rect(&a->rule, MARGIN, y, full, 1);
    y += 10;
    set_rect(&a->written, MARGIN, y, full, text_height(dc, a->body, k_written, full));
    y = a->written.bottom + 6;
    set_rect(&a->libs_r, MARGIN, y, full, text_height(dc, a->small, a->libs, full));
    y = a->libs_r.bottom + 2;
    set_rect(&a->machine_r, MARGIN, y, full, text_height(dc, a->small, a->machine, full));
    y = a->machine_r.bottom + 10;
    /* Room for the longest quip, so the box keeps its size. */
    int qh = 0;
    for (int i = 0; i < QUIPS; i++) {
        int h = text_height(dc, a->italic, quips[i], full);
        if (h > qh)
            qh = h;
    }
    set_rect(&a->quip_r, MARGIN, y, full, qh);
    return a->quip_r.bottom + 12;
}

static void draw_text(HDC dc, HFONT f, COLORREF c, const char *s, RECT *r)
{
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextA(dc, s, -1, r, DT_WORDBREAK | DT_NOPREFIX);
}

/* The 32-pixel icon at twice its size, by whole pixels, as the Mac draws
 * it: drawn on the background in a memory DC, then stretched. */
static void draw_icon(HDC dc, const RECT *r, COLORREF bg)
{
    HICON icon = (HICON)LoadImageA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(1), IMAGE_ICON, 32, 32, 0);
    if (!icon)
        return;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, 32, 32);
    if (mem && bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        HBRUSH b = CreateSolidBrush(bg);
        RECT z = {0, 0, 32, 32};
        FillRect(mem, &z, b);
        DeleteObject(b);
        DrawIconEx(mem, 0, 0, icon, 32, 32, 0, NULL, DI_NORMAL);
        StretchBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, mem, 0, 0, 32, 32, SRCCOPY);
        SelectObject(mem, old);
    }
    if (bmp)
        DeleteObject(bmp);
    if (mem)
        DeleteDC(mem);
    DestroyIcon(icon);
}

static COLORREF grey_text(int level)
{
    /* level 0 to 255 of the way from the text colour to the face colour. */
    COLORREF t = au_win_sys_colour(COLOR_BTNTEXT), f = au_win_sys_colour(COLOR_BTNFACE);
    int r = GetRValue(t) + (GetRValue(f) - GetRValue(t)) * level / 255;
    int g = GetGValue(t) + (GetGValue(f) - GetGValue(t)) * level / 255;
    int b = GetBValue(t) + (GetBValue(f) - GetBValue(t)) * level / 255;
    return RGB(r, g, b);
}

static void paint(About *a, HDC dc)
{
    COLORREF bg = au_win_sys_colour(COLOR_BTNFACE);
    RECT all;
    GetClientRect(a->t.hwnd, &all);
    HBRUSH b = CreateSolidBrush(bg);
    FillRect(dc, &all, b);
    DeleteObject(b);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, a->body);
    draw_icon(dc, &a->icon, bg);
    COLORREF ink = au_win_sys_colour(COLOR_BTNTEXT);
    draw_text(dc, a->title, ink, k_name, &a->name);
    draw_text(dc, a->small, grey_text(100), a->version, &a->ver);
    draw_text(dc, a->body, ink, AU_TAGLINE, &a->tagline);
    draw_text(dc, a->link, (au_win.dark_ui ? RGB(110, 168, 254) : RGB(0x00, 0x33, 0xCC)), k_url, &a->url);
    b = CreateSolidBrush(au_win_sys_colour(COLOR_BTNSHADOW));
    FillRect(dc, &a->rule, b);
    DeleteObject(b);
    b = CreateSolidBrush(au_win_sys_colour(COLOR_BTNHIGHLIGHT));
    RECT hi = a->rule;
    OffsetRect(&hi, 0, 1);
    FillRect(dc, &hi, b);
    DeleteObject(b);
    draw_text(dc, a->body, ink, k_written, &a->written);
    draw_text(dc, a->small, grey_text(50), a->libs, &a->libs_r);
    draw_text(dc, a->small, grey_text(50), a->machine, &a->machine_r);
    draw_text(dc, a->italic, grey_text(70), quips[a->quip], &a->quip_r);
    SelectObject(dc, old);
}

static bool in(const RECT *r, LPARAM lp)
{
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    return PtInRect(r, p) != 0;
}

static LRESULT proc(AuTool *t, UINT msg, WPARAM wp, LPARAM lp, bool *done)
{
    About *a = (About *)t;
    switch (msg) {
    case WM_ERASEBKGND:
        *done = true;
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(t->hwnd, &ps);
        paint(a, dc);
        EndPaint(t->hwnd, &ps);
        *done = true;
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(t->hwnd, &p);
            if (PtInRect(&a->url, p)) {
                /* The hand is 98 and 2000 on; the arrow before. */
                HCURSOR hand = LoadCursorA(NULL, MAKEINTRESOURCEA(32649));
                SetCursor(hand ? hand : LoadCursorA(NULL, (LPCSTR)IDC_ARROW));
                *done = true;
                return TRUE;
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (au_win.modal)
            return 0;
        if (in(&a->icon, lp)) {
            a->quip = (a->quip + 1) % QUIPS;
            InvalidateRect(t->hwnd, &a->quip_r, TRUE);
            *done = true;
        } else if (in(&a->url, lp)) {
            *done = true;
            DestroyWindow(t->hwnd);
            au_win_open_url(AU_HOMEPAGE, true);
        }
        return 0;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(t->hwnd, NULL, TRUE);
        return 0;
    case WM_COMMAND:
        break;
    default:
        return 0;
    }
    if (HIWORD(wp) != BN_CLICKED || au_win.modal)
        return 0;
    int id = LOWORD(wp);
    if (id != IDOK && id != IDCANCEL && id != ID_LICENCES)
        return 0;
    *done = true;
    DestroyWindow(t->hwnd);
    if (id == ID_LICENCES)
        au_win_open_url("about:licences", true);
    return 0;
}

/* Return and Escape close the box (IsDialogMessage sends them as IDOK and
 * IDCANCEL), but Return on a button clicks it. */
static bool filter(AuTool *t, MSG *m)
{
    if (m->message == WM_KEYDOWN && m->wParam == VK_RETURN) {
        HWND f = GetFocus();
        int id = is_button(f) ? GetDlgCtrlID(f) : IDOK;
        SendMessageA(t->hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
        return true;
    }
    return m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST && IsDialogMessageA(t->hwnd, m);
}

static void destroyed(AuTool *t)
{
    About *a = (About *)t;
    HFONT fonts[] = {a->title, a->body, a->small, a->italic, a->link};
    for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++)
        if (fonts[i])
            DeleteObject(fonts[i]);
    au_free(a);
    g_about = NULL;
}

/* "QuickJS-ng 0.18.0 and Mbed TLS 4.1.1 with TF-PSA-Crypto 1.1.1": the
 * names of the libraries in the credits table. */
static void library_names(char *out, size_t cap)
{
    size_t n = 0, count = 0, total = 0;
    out[0] = 0;
    for (size_t i = 0; i < au_ncredits; i++)
        total += au_credits[i].kind == AU_CREDIT_LIBRARY;
    for (size_t i = 0; i < au_ncredits && n + 1 < cap; i++) {
        const AuCredit *c = &au_credits[i];
        if (c->kind != AU_CREDIT_LIBRARY)
            continue;
        const char *sep = count == 0 ? "" : count + 1 == total ? " and " : ", ";
        int k = snprintf(out + n, cap - n, "%s%s", sep, c->name);
        if (k < 0 || (size_t)k >= cap - n)
            break;
        n += (size_t)k;
        count++;
    }
}

/* "Running on a Pentium PC with 64 MB, Windows 95 4.00.950." */
static void describe_machine(char *out, size_t cap)
{
    AuSysInfo s;
    au_win_sysinfo(&s);
    SYSTEM_INFO si;
    memset(&si, 0, sizeof si);
    GetSystemInfo(&si);
    const char *what = au_win_machine_name();
    char cpus[32] = "", ram[24] = "";
    if (si.dwNumberOfProcessors > 1)
        snprintf(cpus, sizeof cpus, " with %lu processors", (unsigned long)si.dwNumberOfProcessors);
    if (s.ram_mb)
        snprintf(ram, sizeof ram, "%s %lu MB", cpus[0] ? " and" : " with", (unsigned long)s.ram_mb);
    snprintf(out, cap, "Running on %s%s%s, %s.", what, cpus, ram, s.os[0] ? s.os : "Windows");
}

void au_win_about_show(void)
{
    if (g_about) {
        au_win_tool_show(&g_about->t);
        return;
    }
    About *a = au_calloc(sizeof *a);
    a->t.proc = proc;
    a->t.filter = filter;
    a->t.destroyed = destroyed;
    a->title = make_font(2.2, true, false, false);
    a->body = make_font(1.0, false, false, false);
    a->small = make_font(0.92, false, false, false);
    a->italic = make_font(1.0, false, true, false);
    a->link = make_font(1.0, false, false, true);
    snprintf(a->version, sizeof a->version, "Version %s", au_build_identity());
    char names[160];
    library_names(names, sizeof names);
    if (names[0])
        snprintf(a->libs, sizeof a->libs, "Built with %s. Fonts and data are listed under Credits & Licences.", names);
    else
        snprintf(a->libs, sizeof a->libs, "%s", "Fonts, libraries and data are listed under Credits & Licences.");
    describe_machine(a->machine, sizeof a->machine);
    a->quip = (int)(GetTickCount() % (DWORD)QUIPS);

    HDC dc = GetDC(au_win.msg_hwnd);
    int content = layout(a, dc);
    ReleaseDC(au_win.msg_hwnd, dc);
    int lh = au_win_line_height(au_win.msg_hwnd), bh = lh + 10;
    int height = content + bh + MARGIN;
    if (!au_win_tool_create(&a->t, "About Aura", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT,
                            CW_USEDEFAULT, WIDTH, height)) {
        destroyed(&a->t);
        return;
    }
    g_about = a;
    HWND w = a->t.hwnd;
    a->licences = au_win_control(w, "BUTTON", "Credits & Licences...", BS_PUSHBUTTON | WS_TABSTOP, 0, ID_LICENCES);
    a->ok = au_win_control(w, "BUTTON", "OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, IDOK);
    int ow = au_win_text_width(w, "OK") + 60, lw = au_win_text_width(w, "Credits & Licences...") + 24;
    int y = content;
    MoveWindow(a->ok, WIDTH - MARGIN - ow, y, ow, bh, FALSE);
    MoveWindow(a->licences, WIDTH - MARGIN - ow - 10 - lw, y, lw, bh, FALSE);
    a->t.focus = a->ok;
    au_win_tool_show(&a->t);
}
