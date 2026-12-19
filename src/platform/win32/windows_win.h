/* The Windows port's secondary windows: Preferences (prefswin_win.c), the
 * four lists (listwin_win.c), the six developer windows (devwin_win.c)
 * and About (about_win.c), with what they share (winutil_win.c).
 *
 * Each window is a view of a model in src/browser (prefs_ui.h, lists.h,
 * devwin_model.h, credits.h), as in the GTK4 port: these files build
 * controls from the model's descriptions, turn messages into the model's
 * calls and give the model what it asks of the system. At most one window
 * of each kind is open; showing a kind that is open brings it forward.
 *
 * A window here is an AuTool, the first member of its file's own struct.
 * The message loop gives a tool's keyboard messages to AuTool.filter
 * before they are translated, and the tick calls AuTool.tick every
 * 250 ms. Both stop while a dialog the model waits for is up
 * (au_win.modal): the models are never entered from inside their own
 * call, and no tool closes then. */
#ifndef AURA_WINDOWS_WIN_H
#define AURA_WINDOWS_WIN_H

#include "win32.h"

#include "browser/devwin_model.h"
#include "browser/lists.h"

typedef struct AuTool {
    struct AuTool *next;
    HWND hwnd;
    HWND focus; /* the child that had the keyboard when the window was last active */
    /* A message for the window or a child of it, before TranslateMessage:
     * true when it was used. May be NULL. */
    bool (*filter)(struct AuTool *t, MSG *m);
    void (*tick)(struct AuTool *t); /* may be NULL */
    /* The window's messages; *done set when handled. WM_CLOSE destroys
     * the window unless this handles it; WM_NCDESTROY is the last (free
     * the struct in destroyed, not here). */
    LRESULT (*proc)(struct AuTool *t, UINT msg, WPARAM wp, LPARAM lp, bool *done);
    void (*destroyed)(struct AuTool *t); /* the window is gone: free t */
} AuTool;

/* ---- winutil_win.c ---- */

bool au_win_tools_register(void); /* the window classes; false on failure */
bool au_win_register_class(WNDCLASSA *wc); /* with Aura's large and small icons */
/* Makes t->hwnd, hidden, with a client area of width by height pixels
 * (less where the screen is smaller), and lists t. x and y place it, or
 * CW_USEDEFAULT. False when the window could not be made (t is then not
 * listed and destroyed is not called). */
bool au_win_tool_create(AuTool *t, const char *title, DWORD style, int x, int y, int width, int height);
void au_win_tool_show(AuTool *t); /* shows it, or brings it forward */
AuTool *au_win_tool_of(HWND hwnd); /* the tool that is hwnd or holds it, or NULL */
AuTool *au_win_tools(void);
/* From the message loop: true when the message was used. */
bool au_win_tool_filter(MSG *m);
void au_win_tools_tick(void);
/* At quit, before the preferences are saved and the browser is freed. */
void au_win_tools_close(void);

/* A child control with the port's font; text is UTF-8 (NULL for none). */
HWND au_win_control(HWND parent, const char *cls, const char *text, DWORD style, DWORD ex, int id);
void au_win_set_text(HWND hwnd, const char *utf8); /* only when it differs */
char *au_win_get_text(HWND hwnd);                  /* UTF-8, au_free */
/* A child window that only holds controls: it passes their WM_COMMAND
 * and its own scrolling to its parent (WM_VSCROLL with lParam its
 * handle), and scrolls nothing itself. */
HWND au_win_pane(HWND parent, DWORD style);

/* All of Aura's windows, around something modal. */
void au_win_enable_windows(bool on);
/* Asks for a line of text: prompt over a field holding initial, selected.
 * The text (UTF-8, au_free), or NULL when cancelled. */
char *au_win_ask_text(HWND owner, const char *title, const char *prompt, const char *initial);
/* One of n radio buttons (current checked, -1 for none): the index
 * chosen, or -1 when cancelled. */
int au_win_choose(HWND owner, const char *title, const char *const *items, int n, int current);
/* MessageBox with MB_OK or MB_OKCANCEL and an icon, for the dark look,
 * which the system's has not. text is UTF-8. */
int au_win_message(HWND owner, const char *text, UINT type);
/* Shows text (lines of "Label: value") until it is dismissed. */
void au_win_show_text(HWND owner, const char *title, const char *text);
/* Asks for a folder; its path (UTF-8, au_free), or NULL. */
char *au_win_choose_folder(HWND owner, const char *title, const char *current);
/* Asks where to save text and writes it there. */
void au_win_save_text(HWND owner, const char *title, const char *name, const char *text, size_t len);

/* ---- The windows ---- */

/* Opens url in the front browser window, or in a new tab, and brings it
 * forward. */
void au_win_open_url(const char *url, bool new_tab);
/* Shows an AuWindowKind; false for a kind the port does not have. */
bool au_win_show_window(AuWindowKind kind);

void au_win_prefs_show(void);
void au_win_about_show(void);
void au_win_list_show(AuListKind kind);
/* The list's data changed in a way its model cannot see. */
void au_win_list_touch(AuListKind kind);

void au_win_devwin_show(AuDevWinKind kind);
/* Whether t is a developer window, and the Edit and Find commands on it. */
bool au_win_devwin_owns(const AuTool *t);
void au_win_devwin_edit(AuTool *t, AuEditAction a);
void au_win_devwin_find(AuTool *t);
void au_win_devwin_find_again(AuTool *t, bool forward);
bool au_win_devwin_can_find_again(AuTool *t);

#endif
