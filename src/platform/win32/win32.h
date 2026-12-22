/* The Windows port (docs/win32.md): Aura.exe on the Win32 API, for
 * Windows 95 and NT 3.51 and every later Windows. Its windows show the
 * browser model (src/browser) in native chrome mode: the tabs and the
 * toolbar painted by the shared chrome (chrome.h), an EDIT address field,
 * the page in a child window drawn from a 32-bit DIB, and a status bar.
 *
 * The port holds no browser state of its own: what a command does and
 * whether it is enabled come from commands.h, what a control shows from
 * the au_bw_* accessors, and every user action calls an au_bw_* action.
 *
 * It also runs on Win32s, on Windows 3.1 (docs/win32.md, "Win32s"), which
 * exports most calls but leaves many of them failing: au_win.win32s says
 * so, and is set before anything else runs.
 *
 * Only calls that NT 3.51 SP5 and Windows 95 retail export are imported
 * (refs/imports); newer ones are looked up with GetProcAddress. ANSI
 * calls throughout: text crosses as UTF-8 inside Aura and in the ANSI
 * code page at the controls.
 *
 * Files:
 *     main.c          start, the message loop and tick, quit, session restore
 *     window.c        a browser window: buttons, address field, tabs, page, status
 *     appearance_win.c  the Appearance preference: the system's setting, the dark look
 *     dither_win.c    the palette and the dither of a 256-colour display
 *     input.c         keys, the mouse and the wheel on the page
 *     menus.c         the menu bar and accelerators from the command table,
 *                     the command host, editing, contextual menus
 *     host.c          AuBrowserHost, message boxes, the clipboard, file dialogs
 *     windows_win.h   the secondary windows: winutil_win.c, prefswin_win.c,
 *                     listwin_win.c, devwin_win.c, about_win.c
 *     net_win.c       AuNetOps over Winsock 1.1, and the network pump
 *     blocking_win.c  content blocking: the lists' files and updates
 *     instance_win.c  one Aura for a profile: links from other programs
 *     defbrowser_win.c  the default browser's registry entries
 *     external_win.c  addresses for other programs (mailto:)
 *     clock_win.c     clocks and the time zone
 *     entropy_win.c   entropy: the system's generator, else a pool
 *     files_win.c     files, the profile folder, assets, UTF-8 and ANSI paths
 *     coro_win.c      coroutines: threads for workers, fibers or own stacks for page script
 *     fonts_win.c     bundled fonts and the system's TrueType fonts, platform.h
 *     downloads_win.c download files
 *     sysinfo_win.c   AuSysInfo from GetVersionEx, GetSystemInfo and the like */
#ifndef AURA_WIN32_H
#define AURA_WIN32_H

#include <windows.h>

#include "browser/app.h"
#include "browser/browser.h"
#include "browser/commands.h"
#include "browser/context.h"
#include "browser/prefs_ui.h"
#include "browser/present.h"
#include "browser/sysinfo.h"
#include "core/coro.h"
#include "net/blocklist_store.h"
#include "net/loader.h"
#include "net/transfer.h"
#include "platform/platform.h"

/* Window messages of the port. */
enum {
    AU_WM_SOCKET = WM_USER + 1, /* WSAAsyncSelect: a socket is ready */
    AU_WM_DNS = WM_USER + 2,    /* WSAAsyncGetHostByName finished */
    AU_WM_KICK = WM_USER + 3,   /* run a flush soon */
    AU_WM_MOUSEWHEEL = 0x020A   /* WM_MOUSEWHEEL, which the oldest headers lack */
};

/* Menu and control identifiers. Menu bar commands are AU_ID_CMD + their
 * AuCommand; the dynamic lists and contextual menus have their own
 * ranges. */
enum {
    AU_ID_CMD = 1000,
    AU_ID_HISTORY = 3000,
    AU_ID_BOOKMARK = 4000,
    AU_ID_WINDOW = 5000,
    AU_ID_CONTEXT = 6000,
    AU_ID_POPUP = 7000,
    AU_ID_LIST_MAX = 999, /* entries per range */
    AU_ID_BACK = 100,
    AU_ID_FORWARD,
    AU_ID_RELOAD,
    AU_ID_ADDRESS,
    AU_ID_TABS,
    AU_ID_STATUS,
    AU_ID_NEW_TAB,
    AU_ID_TAB_LIST
};

/* One browser window. */
typedef struct AuWin {
    struct AuWin *next;
    AuBrowserWindow *bw;
    HWND hwnd;
    HWND address, status, page;
    WNDPROC address_proc; /* the address field's own procedure (it is subclassed) */
    /* The painted chrome (tabs, toolbar, the address field's frame):
     * laid out by au_chrome_layout, painted by au_chrome_paint into csurf
     * in the system's colours, and shown in the frame's own client area
     * around the native controls. */
    AuChromeLayout cl;
    void *cbits;
    AuSurface *csurf;
    int cw, ch;          /* csurf's size */
    int tab_scroll;
    AuHit hover, press;  /* the chrome part under the pointer, and the one pressed */
    bool hover_timer;    /* the timer that notices the pointer leaving */
    int drag_x, drag_y;  /* where a tab was pressed */
    bool drag_moved;
    int split_x, split_w; /* the splitter drag's start */
    int throbber_shown;  /* the throbber frame last painted */
    bool active;
    /* The page's pixels: memory the model paints into through an
     * AuSurface, shown as a 32-bit DIB (au_win_blit). */
    void *bits;
    AuSurface *surf;
    AuPresent present;
    int pw, ph;   /* the page size in pixels */
    char *typed;  /* what the user typed in the address field (UTF-8), before completion */
    bool syncing; /* controls are being set from the model: ignore their notifications */
    bool closing; /* the model closed the last tab: freed at the next flush */
    bool freed;
    bool field_focus;
    unsigned pending; /* AU_CHANGED_* bits not yet shown */
    /* Mouse: button held, click counting. */
    bool pressed;
    int press_button; /* 0 left, 1 middle */
    uint32_t click_mods;
    uint32_t press_ms;
    int press_x, press_y, clicks;
    bool tracking; /* the pointer is over the page (WM_MOUSEMOVE seen) */
    int last_x, last_y;
    char dbcs_lead; /* a DBCS lead byte waiting for its trail byte (WM_CHAR) */
    /* The contextual menu shown last. */
    AuContextMenu menu;
    bool have_menu;
    char find_text[256];
} AuWin;

typedef struct AuWin32 {
    HINSTANCE inst;
    AuBrowser *browser;
    AuApp *a;
    AuFontSet *fonts;
    AuWin *wins;
    AuWin *front;
    HWND msg_hwnd; /* hidden: socket, DNS and kick messages */
    HMENU menubar; /* shared template; each window has its own copy */
    HACCEL accel;
    HFONT ui_font; /* the controls' font */
    AuChromePalette palette;          /* the chrome's colours, the system's or dark (au_win_chrome_colours) */
    AuFontList *label_list, *small_list; /* the chrome's fonts */
    HFONT field_font; /* the address field's: the labels' face where Windows has it */
    int field_height; /* its text's height, tmHeight */
    HWND find_dlg; /* the modeless Find dialog, or NULL */
    UINT find_msg; /* FINDMSGSTRING */
    UINT wheel_msg; /* MSH_MOUSEWHEEL, for Windows 95 with IntelliPoint */
    int modal;     /* message boxes and dialogs the model waits for */
    bool quitting, started, kicked, in_tick;
    bool dark;     /* the windows have the dark look (appearance_win.c) */
    bool dark_ui;  /* menus, dialogs and secondary windows too (darkui_win.c) */
    bool settings_changed; /* WM_SETTINGCHANGE came: the next tick reads them */
    bool show_downloads; /* a download started: show its window at the next flush */
    bool explorer; /* Windows 95 or NT 4 and later: the Explorer and its folder dialog */
    bool nt;       /* Windows NT (Unicode clipboard, its font folder) */
    bool win32s;   /* Win32s on Windows 3.1: no threads, events, long file names or 32-bit images */
    char exe_dir[MAX_PATH];
    char assets[MAX_PATH]; /* "" when none was found */
} AuWin32;

extern AuWin32 au_win;

/* main.c */
AuWin *au_win_new_window(const char *url, const AuSessionWindow *sw);
void au_win_quit(void);
void au_win_kick(void);

/* window.c */
bool au_win_register_classes(void);
AuWin *au_win_create(int width, int height);
void au_win_destroy(AuWin *w);
void au_win_changed(AuWin *w, unsigned what);
void au_win_flush(AuWin *w);
void au_win_focus_address(AuWin *w);
void au_win_find(AuWin *w);
void au_win_chrome_colours(void); /* at start, on WM_SYSCOLORCHANGE and when au_win.dark changes */
void au_win_chrome_fonts_free(void);
AuWin *au_win_of(AuBrowserWindow *bw);
AuWin *au_win_from_hwnd(HWND hwnd);
AuWin *au_win_front(void);

/* appearance_win.c: sync makes the windows follow the Appearance
 * preference, at start and from each tick; system_changed has it read the
 * system's setting first. window prepares a new window. */
void au_win_appearance_sync(bool system_changed);
void au_win_appearance_window(AuWin *w);
void au_win_dark_palette(AuChromePalette *p);
HBRUSH au_win_face_brush(void); /* for what the chrome does not cover */
/* The frame's messages that draw its menu bar. False: not handled. */
bool au_win_dark_menu(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);
HBRUSH au_win_field_colours(HDC dc); /* WM_CTLCOLOREDIT; NULL: the system's */

/* darkui_win.c: the dark look of menus, dialogs and secondary windows, on
 * Windows 10 1809 and later. Elsewhere au_win.dark_ui stays false, the
 * colours are GetSysColor's and the rest does nothing. */
void au_win_dark_ui_set(bool dark); /* from au_win_appearance_sync */
COLORREF au_win_sys_colour(int index); /* for GetSysColor, outside pages and the chrome */
HBRUSH au_win_sys_brush(int index); /* not to be deleted */
void au_win_dark_control(HWND h);   /* a control just made, or after a change */
void au_win_dark_window(HWND top);  /* a top-level window and all in it */
void au_win_dark_dialog(HWND dialog); /* one of the system's, just opened */
/* For a window that holds controls. False: not handled. */
bool au_win_dark_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result);
bool au_win_dark_erase(HWND hwnd, HDC dc); /* WM_ERASEBKGND */

/* winutil_win.c (the rest of it is in windows_win.h) */
void au_win_fit(HWND hwnd); /* moves and shrinks a window into the screen less the taskbar */
int au_win_text_width(HWND hwnd, const char *ansi); /* in the controls' font */
/* GetTextExtentPoint32, which Win32s lacks. */
void au_win_text_extent(HDC dc, const char *ansi, int len, SIZE *out);
int au_win_line_height(HWND hwnd);
int au_win_text_height(HWND hwnd, const char *ansi, int width); /* wrapped to width */
/* Draws area of a width by height image of 32-bit pixels, rows from the
 * top, at its own place in dc. */
void au_win_blit(HDC dc, const void *bits, int width, int height, const RECT *area);
/* For every message of a top-level window that draws with au_win_blit: on
 * a 256-colour display it keeps the palette when the display, the colours
 * or the window in front change. */
void au_win_palette_message(HWND hwnd, UINT msg, WPARAM wp);

/* input.c */
LRESULT au_win_page_input(AuWin *w, UINT msg, WPARAM wp, LPARAM lp, bool *handled);
uint32_t au_win_mods(void);
int au_win_special_key(WPARAM vk); /* AU_KEY_*, AU_KEY_NONE for a character */
/* The character of a WM_CHAR in the ANSI code page; 0 for a control or
 * the first half of a DBCS pair, which *lead keeps. */
uint32_t au_win_char(char *lead, WPARAM wp);

/* menus.c */
void au_win_menus_init(void);
/* The shortcuts for a key message to hwnd: true when one took it. */
bool au_win_translate_accel(HWND hwnd, MSG *m);
HMENU au_win_menu_copy(void);
void au_win_menu_popup(HMENU menu); /* WM_INITMENUPOPUP */
void au_win_command(AuWin *w, int id); /* WM_COMMAND from a menu or accelerator */
void au_win_command_state(AuCommandState *st);
const AuCommandHost *au_win_command_host(void);
void au_win_run(AuCommand cmd);
void au_win_context_menu(AuWin *w, int x, int y);
void au_win_tab_menu(AuWin *w, int index, int sx, int sy); /* at a screen point */
void au_win_edit(AuEditAction a);

/* host.c */
void au_win_browser_host(AuBrowserHost *out);
void au_win_modal_begin(void);
void au_win_modal_end(void);
void au_win_drop_windows(void); /* destroys every window, just before the program ends */
bool au_win_ask(HWND parent, const char *message, const char *detail);
void au_win_notice(HWND parent, const char *message, const char *detail);
void au_win_copy_text(const char *utf8, size_t len);
char *au_win_paste_text(void); /* UTF-8, au_free; NULL when the clipboard has no text */

/* net_win.c */
bool au_win_net_start(void);
void au_win_net_pump(void);
void au_win_net_stop(void);
LRESULT au_win_net_message(UINT msg, WPARAM wp, LPARAM lp);
void au_win_net_status(AuBuf *out);
/* The AuNetOps alone, without the application's network (the host tool
 * and the tests, src/platform/win32/posix_win.c): starts Winsock; socket
 * and DNS messages go to au_win.msg_hwnd, whose procedure passes them to
 * au_win_net_event. au_win_net_ops_stop closes every socket. */
const AuNetOps *au_win_net_ops_start(void);
void au_win_net_ops_stop(void);
void au_win_net_event(UINT msg, WPARAM wp, LPARAM lp);
int au_win_net_open_sockets(void);

/* blocking_win.c: content blocking. start and stop are called by
 * net_win.c, around the life of the loader. */
void au_win_blocking_start(AuNet *net, struct AuNetLoader *loader);
void au_win_blocking_stop(void);
/* Each tick. loading: a page loads, so no list download starts. */
void au_win_blocking_idle(bool loading);
bool au_win_blocking_busy(void); /* downloading or compiling a list */
void au_win_blocking_prefs_changed(void);
AuBlockManager *au_win_blocking_manager(void); /* NULL without a network */
void au_win_blocking_status(AuBuf *out); /* the System Status section */
void au_win_block_store(AuBlockStore *out); /* the lists' files */

/* instance_win.c: one Aura for a profile */
#define AU_WIN_MSG_CLASS "AuraMessages" /* the message window; its title is the profile folder */
typedef enum {
    AU_WIN_INSTANCE_FIRST, /* this is the profile's Aura */
    AU_WIN_INSTANCE_SENT,  /* another one runs and opens the address */
    AU_WIN_INSTANCE_STUCK  /* another one runs and does not answer */
} AuWinInstance;
/* Once the profile is known. url may be NULL: a new window. */
AuWinInstance au_win_instance_claim(const char *url);
void au_win_instance_release(void); /* after the last file is written */
bool au_win_instance_receive(const COPYDATASTRUCT *c); /* WM_COPYDATA */
char *au_win_instance_next(void); /* the oldest address received (au_free; "" for a new window), or NULL */
/* The address in a command line's first argument, a URL or a file path
 * (au_free), or NULL. */
char *au_win_command_url(const char *cmd);

/* external_win.c: addresses for other programs */
/* Starts the program of url's scheme; false when it has none, or the
 * address is not safe for Windows' shell. */
bool au_win_open_external(HWND owner, const char *url);
/* url as the shell may have it (au_free), in at most max characters, or
 * NULL: too long, a drive letter, or a scheme that is refused. */
char *au_win_external_arg(const char *url, size_t max);
bool au_win_scheme_registered(const char *url);

/* defbrowser_win.c: the default browser (Preferences > General) */
AuDefaultBrowser au_win_default_browser(void);
/* False when Windows did not let Aura; true also when the user refused
 * the administrator's approval (Windows Vista and 7). On Windows 8 and
 * later it only shows the Settings page where the user chooses. */
bool au_win_make_default_browser(HWND owner);
/* The whole command line of the Aura that registers the program for all
 * users as an administrator, shows nothing and ends. */
#define AU_WIN_REGISTER_SWITCH "/register-browser"
bool au_win_is_register_switch(const char *cmd);
bool au_win_register_browser(void); /* does nothing but on Windows Vista and 7 */

/* clock_win.c */
void au_win_file_time(FILETIME *ft); /* now, in UTC */
uint32_t au_win_ms(void);
uint32_t au_win_us(void);
int64_t au_win_wall_time(void);
int32_t au_win_utc_offset(void);

/* entropy_win.c: the system's generator where GetProcAddress finds one
 * (RtlGenRandom, CryptGenRandom), else a pool fed from timing jitter,
 * input and a seed file in the profile. */
void au_win_entropy_start(void); /* after the profile is known */
void au_win_entropy_event(UINT msg, WPARAM wp, LPARAM lp);
bool au_win_entropy(void *buf, size_t len);
unsigned au_win_entropy_bits(void);
const char *au_win_entropy_source(void);
void au_win_entropy_stop(void);

/* files_win.c */
bool au_win_files_init(AuAppPort *out);
/* The same port over the profile folder root (made with its parents),
 * for the host tool and the tests. False when it cannot be made. */
bool au_win_files_port(const char *root, AuAppPort *out);
const char *au_win_profile_dir(void);
/* The path of name in folder of the profile (either NULL), each by its
 * 8.3 name on Win32s (dosnames_win.h). */
bool au_win_profile_path(const char *folder, const char *name, char *out, size_t cap);
/* Win32s: saves the long names of files written lately, when the oldest
 * has waited a while or at once. */
void au_win_names_flush(bool now);
/* SetScrollInfo, and GetScrollInfo for the WM_HSCROLL or WM_VSCROLL
 * message whose wParam is wp. Windows 3.1's bars know no page and keep
 * 16-bit positions, so on Win32s these scale and remember. */
void au_win_set_scroll(HWND hwnd, int bar, const SCROLLINFO *si);
void au_win_get_scroll(HWND hwnd, int bar, WPARAM wp, SCROLLINFO *si);
/* On Win32s, name (ANSI, for a save dialog) made a readable 8.3 name. */
void au_win_short_suggestion(char *name, size_t cap);
void au_win_find_assets(void);
bool au_win_asset_path(const char *rel, char *out, size_t cap);
/* UTF-8 to and from the ANSI code page (au_free the result). */
/* UTF-8 and UTF-16 (au_alloc'd), by Aura's code: CP_UTF8 is not in
 * Windows 95 or NT 3.51. */
WCHAR *au_win_utf8_to_wide(const char *utf8);
char *au_win_wide_to_utf8(const WCHAR *w);
char *au_win_to_ansi(const char *utf8);
char *au_win_from_ansi(const char *ansi);
/* A file: URL for a Windows path, and the path of a file: URL. */
char *au_win_path_url(const char *path);
char *au_win_url_path(const char *url);
bool au_win_write_file(const char *path, const void *data, size_t len);
bool au_win_make_dirs(const char *path);

/* coro_win.c */
const AuCoroOps *au_win_coro_ops(void);  /* threads: workers */
const AuCoroOps *au_win_fiber_ops(void); /* fibers on the UI thread, or NULL (Windows 95) */
const AuCoroOps *au_win_stack_ops(void); /* stacks switched here, for Win32s (x86), else NULL */

/* fonts_win.c */
void au_win_fonts_free(void);

/* downloads_win.c */
void au_win_download_files(AuDownloadFiles *out);
bool au_win_download_is_app(const char *name, const char *mime);
void au_win_download_folder(char *out, size_t cap);

/* sysinfo_win.c */
void au_win_sysinfo(AuSysInfo *s);
void au_win_set_ua_platform(void); /* the user agent names this Windows; before the preferences are read */
uint32_t au_win_memory_total_mb(void); /* beyond 2 GB where the system tells */
const char *au_win_machine_name(void); /* "a Pentium PC", "an x64 PC", for the About box */
uint32_t au_win_memory_free_kb(void);
bool au_win_memory_low(size_t n); /* for au_set_low_memory_check, on Win32s */

#endif
