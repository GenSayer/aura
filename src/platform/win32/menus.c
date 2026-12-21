/* The menu bar and accelerators, built from the command table
 * (browser/commands.h); the AuCommandHost; editing; contextual menus
 * (win32.h).
 *
 * Every command of the bar is menu item AU_ID_CMD + its AuCommand, with
 * the table's shortcut as an accelerator (Ctrl for AU_SHORTCUT_PRIMARY)
 * and as the item's shortcut text. Each browser window has its own copy
 * of the bar (a menu belongs to one window). WM_INITMENU and
 * WM_INITMENUPOPUP set which items are enabled and checked from
 * au_command_enabled and au_command_checked; TranslateAccelerator does
 * not send a disabled item's command, so WM_INITMENU must keep that
 * current. The Go, Bookmarks and Window menus end with their dynamic
 * lists, rebuilt each time they open. The application menu's items
 * (About) go at the end of Help, where Windows programs keep them. */
#include "windows_win.h"

#include <commdlg.h>
#include <stdio.h>
#include <string.h>

static struct {
    AuMenuList list[3]; /* history, bookmarks, windows: as last shown */
    bool built;
    ACCEL acc[AU_CMD_COUNT + 4]; /* the shortcuts, for au_win_translate_accel */
    int n_acc;
} M;

/* ---- State and running ---- */

/* The developer window in front, or NULL. */
static AuTool *front_devwin(void)
{
    AuTool *t = au_win_tool_of(GetActiveWindow());
    return t && au_win_devwin_owns(t) ? t : NULL;
}

static bool is_edit(HWND h)
{
    char cls[16];
    return h && GetClassNameA(h, cls, sizeof cls) && !_stricmp(cls, "Edit");
}

void au_win_command_state(AuCommandState *st)
{
    memset(st, 0, sizeof *st);
    st->browser = au_win.browser;
    AuWin *w = au_win_front();
    st->window = w ? w->bw : NULL;
    HWND act = GetActiveWindow();
    if (!act)
        st->front = w ? AU_FRONT_BROWSER : AU_FRONT_NONE;
    else if (w && act == w->hwnd)
        st->front = AU_FRONT_BROWSER;
    else if (front_devwin()) {
        st->front = AU_FRONT_TOOL;
        st->tool_can_find_again = au_win_devwin_can_find_again(front_devwin());
    } else
        st->front = AU_FRONT_OTHER;
    st->text_focus = is_edit(GetFocus());
    st->mods = au_win_mods();
}

/* The command a shortcut-bearing item runs: its own, or what its key
 * means now (Close Tab's key closes a window without tabs). */
static AuCommand resolve(const AuCommandState *st, AuCommand cmd)
{
    const AuCommandInfo *ci = au_command_info(cmd);
    if (au_command_enabled(st, cmd) || !ci || !ci->shortcut.key)
        return cmd;
    return au_command_for_key(st, ci->shortcut.key, ci->shortcut.mods);
}

void au_win_run(AuCommand cmd)
{
    if (!au_win.started || au_win.quitting || au_win.modal)
        return;
    AuCommandState st;
    au_win_command_state(&st);
    au_command_run(&st, au_win_command_host(), resolve(&st, cmd));
    au_win_kick();
}

static int list_kind(int id)
{
    if (id >= AU_ID_HISTORY && id < AU_ID_HISTORY + AU_ID_LIST_MAX)
        return 0;
    if (id >= AU_ID_BOOKMARK && id < AU_ID_BOOKMARK + AU_ID_LIST_MAX)
        return 1;
    if (id >= AU_ID_WINDOW && id < AU_ID_WINDOW + AU_ID_LIST_MAX)
        return 2;
    return -1;
}

void au_win_command(AuWin *w, int id)
{
    (void)w;
    if (!au_win.started || au_win.quitting || au_win.modal)
        return;
    if (id >= AU_ID_CMD && id < AU_ID_CMD + AU_CMD_COUNT) {
        au_win_run((AuCommand)(id - AU_ID_CMD));
        return;
    }
    int k = list_kind(id);
    if (k >= 0) {
        static const int base[3] = {AU_ID_HISTORY, AU_ID_BOOKMARK, AU_ID_WINDOW};
        int i = id - base[k];
        if (i < 0 || i >= M.list[k].n)
            return;
        AuCommandState st;
        au_win_command_state(&st);
        au_menu_entry_run(&st, au_win_command_host(), &M.list[k].e[i]);
        au_win_kick();
    }
}

/* ---- Building ---- */

static const char *key_name(char key, char *buf)
{
    switch (key) {
    case '+': return "+";
    case '-': return "-";
    default: buf[0] = key; buf[1] = 0; return buf;
    }
}

/* "Close Tab" with Ctrl+W is "Close Tab\tCtrl+W"; '&' doubled. */
static char *item_label(const char *title, const AuShortcut *s, bool mnemonic)
{
    AuBuf b;
    au_buf_init(&b);
    if (mnemonic)
        au_buf_append(&b, "&", 1);
    for (const char *p = title; *p; p++) {
        if (*p == '&')
            au_buf_append(&b, "&", 1);
        au_buf_append(&b, p, 1);
    }
    if (s && s->key) {
        char buf[2];
        au_buf_printf(&b, "\t%s%s%s%s", (s->mods & AU_SHORTCUT_PRIMARY) ? "Ctrl+" : "",
                      (s->mods & AU_SHORTCUT_SHIFT) ? "Shift+" : "", (s->mods & AU_SHORTCUT_ALT) ? "Alt+" : "",
                      key_name(s->key, buf));
    }
    char *a = au_win_to_ansi(au_buf_cstr(&b));
    au_buf_free(&b);
    return a;
}

static HMENU build_menu(AuMenuId id)
{
    const AuMenuInfo *mi = au_menu_info(id);
    HMENU menu = CreatePopupMenu();
    for (int i = 0; mi && i < mi->nitems; i++) {
        AuCommand cmd = mi->items[i];
        if (cmd == AU_CMD_SEPARATOR) {
            AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
            continue;
        }
        const AuCommandInfo *ci = au_command_info(cmd);
        if (!ci)
            continue;
        if (ci->submenu != AU_MENU_NONE) {
            char *label = item_label(ci->title, NULL, false);
            AppendMenuA(menu, MF_POPUP | MF_STRING, (UINT_PTR)build_menu(ci->submenu), label);
            au_free(label);
        } else {
            char *label = item_label(ci->title, &ci->shortcut, false);
            AppendMenuA(menu, MF_STRING, (UINT_PTR)(AU_ID_CMD + cmd), label);
            au_free(label);
        }
    }
    if (id == AU_MENU_HELP) {
        const AuMenuInfo *app = au_menu_info(AU_MENU_APPLICATION);
        if (app && app->nitems)
            AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        for (int i = 0; app && i < app->nitems; i++) {
            const AuCommandInfo *ci = au_command_info(app->items[i]);
            if (!ci)
                continue;
            char *label = item_label(ci->title, &ci->shortcut, false);
            AppendMenuA(menu, MF_STRING, (UINT_PTR)(AU_ID_CMD + app->items[i]), label);
            au_free(label);
        }
    }
    return menu;
}

HMENU au_win_menu_copy(void)
{
    HMENU bar = CreateMenu();
    int n;
    const AuMenuId *ids = au_menu_bar(&n);
    for (int i = 0; i <= n; i++) {
        AuMenuId id = i < n ? ids[i] : AU_MENU_HELP;
        if (id == AU_MENU_APPLICATION)
            continue;
        const AuMenuInfo *mi = au_menu_info(id);
        if (!mi)
            continue;
        char *label = item_label(mi->title, NULL, true);
        AppendMenuA(bar, MF_POPUP | MF_STRING, (UINT_PTR)build_menu(id), label);
        au_free(label);
    }
    return bar;
}

static WORD virtual_key(char key)
{
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
        return (WORD)key;
    if (key >= 'a' && key <= 'z')
        return (WORD)(key - 'a' + 'A');
    switch (key) {
    case '+':
    case '=': return 0xBB; /* VK_OEM_PLUS: the = and + key */
    case '-': return 0xBD; /* VK_OEM_MINUS */
    case ',': return 0xBC;
    case '.': return 0xBE;
    case '/': return 0xBF;
    case ';': return 0xBA;
    case '[': return 0xDB;
    case ']': return 0xDD;
    case '\\': return 0xDC;
    case '\'': return 0xDE;
    case '`': return 0xC0;
    default: return 0;
    }
}

void au_win_menus_init(void)
{
    if (M.built)
        return;
    M.built = true;
    /* NT on RISC refuses a table that is not 4-byte aligned, without an
     * error code; ACCEL itself asks for 2. */
    union {
        DWORD align;
        ACCEL acc[AU_CMD_COUNT + 4];
    } table;
    ACCEL *acc = table.acc;
    const int cap = (int)(sizeof table.acc / sizeof table.acc[0]);
    int n = 0;
    for (int c = 0; c < AU_CMD_COUNT; c++) {
        const AuCommandInfo *ci = au_command_info((AuCommand)c);
        if (!ci || !ci->shortcut.key || ci->menu == AU_MENU_CONTEXT)
            continue;
        WORD vk = virtual_key(ci->shortcut.key);
        if (!vk)
            continue;
        BYTE f = FVIRTKEY;
        if (ci->shortcut.mods & AU_SHORTCUT_PRIMARY)
            f |= FCONTROL;
        if (ci->shortcut.mods & AU_SHORTCUT_SHIFT)
            f |= FSHIFT;
        if (ci->shortcut.mods & AU_SHORTCUT_ALT)
            f |= FALT;
        acc[n].fVirt = f;
        acc[n].key = vk;
        acc[n].cmd = (WORD)(AU_ID_CMD + c);
        n++;
        if (ci->shortcut.key == '+' && n < cap) {
            acc[n] = acc[n - 1];
            acc[n].key = VK_ADD; /* the keypad's + */
            n++;
        } else if (ci->shortcut.key == '-' && n < cap) {
            acc[n] = acc[n - 1];
            acc[n].key = VK_SUBTRACT;
            n++;
        }
    }
    au_win.accel = n ? CreateAcceleratorTableA(acc, n) : NULL;
#ifdef AURA_FAKE_WIN32S
    if (au_win.accel)
        DestroyAcceleratorTable(au_win.accel); /* as Win32s gives none */
    au_win.accel = NULL;
#endif
    memcpy(M.acc, acc, (size_t)n * sizeof *acc);
    M.n_acc = n;
}

/* TranslateAccelerator, and its work done here where Windows made no
 * table: Win32s exports CreateAcceleratorTable without making it work.
 * As Windows does, the menu is brought up to date first (WM_INITMENU),
 * and a grey item's key is taken without its command. */
bool au_win_translate_accel(HWND hwnd, MSG *m)
{
    if (au_win.accel)
        return TranslateAcceleratorA(hwnd, au_win.accel, m) != 0;
    if (!M.n_acc || (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN))
        return false;
    BYTE mods = FVIRTKEY;
    if (GetKeyState(VK_CONTROL) < 0)
        mods |= FCONTROL;
    if (GetKeyState(VK_SHIFT) < 0)
        mods |= FSHIFT;
    if (GetKeyState(VK_MENU) < 0)
        mods |= FALT;
    for (int i = 0; i < M.n_acc; i++) {
        if (M.acc[i].key != (WORD)m->wParam || M.acc[i].fVirt != mods)
            continue;
        HMENU menu = GetMenu(hwnd);
        if (menu) {
            SendMessageA(hwnd, WM_INITMENU, (WPARAM)menu, 0);
            UINT state = GetMenuState(menu, M.acc[i].cmd, MF_BYCOMMAND);
            if (state != 0xFFFFFFFF && (state & (MF_GRAYED | MF_DISABLED)))
                return true;
        }
        SendMessageA(hwnd, WM_COMMAND, MAKEWPARAM(M.acc[i].cmd, 1), 0);
        return true;
    }
    return false;
}

/* ---- Dynamic lists ---- */

static int list_of_menu(HMENU menu, AuMenuId *id)
{
    int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; i++) {
        UINT item = GetMenuItemID(menu, i);
        if (item == AU_ID_CMD + AU_CMD_GO_BACK) {
            *id = AU_MENU_GO;
            return 0;
        }
        if (item == AU_ID_CMD + AU_CMD_BOOKMARKS_ADD) {
            *id = AU_MENU_BOOKMARKS;
            return 1;
        }
        if (item == AU_ID_CMD + AU_CMD_WINDOW_DOWNLOADS) {
            *id = AU_MENU_WINDOW;
            return 2;
        }
    }
    return -1;
}

/* The browser windows, the front one first, then the secondary windows;
 * each is named by its HWND. Returns the one in front. */
static HWND window_refs(AuWindowRef *refs, int *n, int cap, char titles[][128])
{
    *n = 0;
    AuWin *front = au_win_front();
    for (int pass = 0; pass < 2; pass++)
        for (AuWin *w = au_win.wins; w && *n < cap; w = w->next) {
            if (w->closing || (pass == 0) != (w == front))
                continue;
            au_bw_window_title(w->bw, titles[*n], 128);
            refs[*n].title = titles[*n];
            refs[*n].window = w->hwnd;
            (*n)++;
        }
    for (AuTool *t = au_win_tools(); t && *n < cap; t = t->next) {
        char *title = au_win_get_text(t->hwnd);
        snprintf(titles[*n], 128, "%s", title);
        au_free(title);
        refs[*n].title = titles[*n];
        refs[*n].window = t->hwnd;
        (*n)++;
    }
    AuTool *t = au_win_tool_of(GetActiveWindow());
    return t ? t->hwnd : front ? front->hwnd : NULL;
}

static void fill_list(HMENU menu, AuMenuId id, int kind)
{
    const AuMenuInfo *mi = au_menu_info(id);
    int fixed = mi ? mi->nitems : 0;
    while (GetMenuItemCount(menu) > fixed)
        DeleteMenu(menu, (UINT)fixed, MF_BYPOSITION); /* submenus are destroyed with their items */
    AuMenuList *l = &M.list[kind];
    au_menu_list_free(l);
    if (kind == 0) {
        au_menu_list_history(au_win.browser, l);
    } else if (kind == 1) {
        au_menu_list_bookmarks(au_win.browser, l);
    } else {
        AuWindowRef refs[32];
        static char titles[32][128];
        int n;
        HWND front = window_refs(refs, &n, 32, titles);
        au_menu_list_windows(refs, n, front, l);
    }
    static const int base[3] = {AU_ID_HISTORY, AU_ID_BOOKMARK, AU_ID_WINDOW};
    HMENU *menus = l->n ? au_calloc(sizeof *menus * (size_t)l->n) : NULL;
    for (int i = 0; i < l->n && i < AU_ID_LIST_MAX; i++) {
        const AuMenuEntry *e = &l->e[i];
        HMENU into = e->parent >= 0 && e->parent < i && menus[e->parent] ? menus[e->parent] : menu;
        if (e->kind == AU_ENTRY_SEPARATOR) {
            AppendMenuA(into, MF_SEPARATOR, 0, NULL);
            continue;
        }
        char *label = item_label(e->title && *e->title ? e->title : " ", NULL, false);
        if (e->kind == AU_ENTRY_FOLDER) {
            menus[i] = CreatePopupMenu();
            AppendMenuA(into, MF_POPUP | MF_STRING, (UINT_PTR)menus[i], label);
        } else {
            UINT f = MF_STRING | (e->enabled ? 0 : MF_GRAYED) | (e->checked ? MF_CHECKED : 0);
            AppendMenuA(into, f, (UINT_PTR)(base[kind] + i), label);
        }
        au_free(label);
    }
    au_free(menus);
}

/* Enabled and checked, for this menu and its submenus. */
static void refresh(HMENU menu, const AuCommandState *st)
{
    int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; i++) {
        HMENU sub = GetSubMenu(menu, i);
        if (sub) {
            refresh(sub, st);
            continue;
        }
        UINT id = GetMenuItemID(menu, i);
        if (id < AU_ID_CMD || id >= AU_ID_CMD + AU_CMD_COUNT)
            continue;
        AuCommand cmd = (AuCommand)(id - AU_ID_CMD);
        AuCommand r = resolve(st, cmd);
        bool on = !au_win.modal && r != AU_CMD_NONE && au_command_enabled(st, r);
        EnableMenuItem(menu, (UINT)i, MF_BYPOSITION | (on ? MF_ENABLED : MF_GRAYED));
        if (au_command_checkable(cmd))
            CheckMenuItem(menu, (UINT)i, MF_BYPOSITION | (au_command_checked(st, cmd) ? MF_CHECKED : MF_UNCHECKED));
    }
}

void au_win_menu_popup(HMENU menu)
{
    if (!au_win.browser)
        return;
    AuMenuId id;
    int kind = list_of_menu(menu, &id);
    if (kind >= 0)
        fill_list(menu, id, kind);
    AuCommandState st;
    au_win_command_state(&st);
    refresh(menu, &st);
}

/* ---- AuCommandHost ---- */

static AuBrowserWindow *h_new_window(void *ctx, const char *url)
{
    (void)ctx;
    AuWin *w = au_win_new_window(url, NULL);
    return w ? w->bw : NULL;
}

static void h_raise(void *ctx, AuBrowserWindow *bw)
{
    (void)ctx;
    AuWin *w = au_win_of(bw);
    if (w) {
        if (IsIconic(w->hwnd))
            ShowWindow(w->hwnd, SW_RESTORE);
        SetForegroundWindow(w->hwnd);
    }
}

static void h_focus_address(void *ctx, AuBrowserWindow *bw)
{
    (void)ctx;
    AuWin *w = au_win_of(bw);
    if (w)
        au_win_focus_address(w);
}

static bool h_show_window(void *ctx, AuWindowKind kind)
{
    (void)ctx;
    return au_win_show_window(kind);
}

static char *h_choose_file_url(void *ctx)
{
    (void)ctx;
    if (au_win.modal)
        return NULL;
    AuWin *w = au_win_front();
    char buf[MAX_PATH] = "";
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hwndOwner = w ? w->hwnd : NULL;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof buf;
    ofn.lpstrFilter = "Web Pages\0*.htm;*.html;*.xhtml;*.svg\0Text Files\0*.txt\0All Files\0*.*\0";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    au_win_modal_begin();
    BOOL ok = GetOpenFileNameA(&ofn);
    au_win_modal_end();
    return ok ? au_win_path_url(buf) : NULL;
}

static void h_save_page(void *ctx, AuBrowserWindow *bw)
{
    (void)ctx;
    AuWin *w = au_win_of(bw);
    if (!w || au_win.modal)
        return;
    char name[256];
    au_bw_save_name(bw, name, sizeof name);
    char *a = au_win_to_ansi(name);
    char buf[MAX_PATH];
    snprintf(buf, sizeof buf, "%s", a);
    au_free(a);
    for (char *p = buf; *p; p++)
        if (strchr("\\/:*?\"<>|", *p))
            *p = '_';
    au_win_short_suggestion(buf, sizeof buf);
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
    ofn.hwndOwner = w->hwnd;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof buf;
    ofn.lpstrFilter = "All Files\0*.*\0";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    au_win_modal_begin();
    BOOL ok = GetSaveFileNameA(&ofn);
    au_win_modal_end();
    const char *data;
    size_t len;
    if (!ok || w->freed || !au_bw_page_source(bw, &data, &len))
        return;
    if (!au_win_write_file(buf, data, len))
        au_win_notice(w->hwnd, "The page could not be saved.", NULL);
}

static void h_close_front(void *ctx)
{
    (void)ctx;
    HWND act = GetActiveWindow();
    AuWin *w = au_win_front();
    PostMessageA(act ? act : w ? w->hwnd : NULL, WM_CLOSE, 0, 0);
}

static void h_find(void *ctx, AuBrowserWindow *bw)
{
    (void)ctx;
    AuWin *w = bw ? au_win_of(bw) : NULL;
    if (w)
        au_win_find(w);
    else if (front_devwin())
        au_win_devwin_find(front_devwin());
}

static void h_tool_find_again(void *ctx, bool forward)
{
    (void)ctx;
    if (front_devwin())
        au_win_devwin_find_again(front_devwin(), forward);
}

static void h_edit(void *ctx, AuEditAction a)
{
    (void)ctx;
    au_win_edit(a);
}

static void h_copy_text(void *ctx, const char *utf8, size_t len)
{
    (void)ctx;
    au_win_copy_text(utf8, len);
}

static void h_select_window(void *ctx, void *window)
{
    (void)ctx;
    HWND h = window; /* as window_refs named it; it may have closed since */
    if (!h || !IsWindow(h))
        return;
    if (IsIconic(h))
        ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

static void h_beep(void *ctx)
{
    (void)ctx;
    MessageBeep(MB_OK);
}

static void h_quit(void *ctx)
{
    (void)ctx;
    /* After the command returns: quitting frees the model. */
    PostMessageA(au_win.msg_hwnd, WM_CLOSE, 0, 0);
}

static const AuCommandHost command_host = {
    NULL,          h_new_window,  h_raise,     h_focus_address,  h_show_window,
    h_choose_file_url, h_save_page, h_close_front, h_find,      h_tool_find_again,
    h_edit,        h_copy_text,   h_select_window, h_beep,      h_quit};

const AuCommandHost *au_win_command_host(void)
{
    return &command_host;
}

/* ---- Editing ---- */

void au_win_edit(AuEditAction a)
{
    AuWin *w = au_win_front();
    if (a == AU_EDIT_PASTE_AND_GO) {
        char *text = w ? au_win_paste_text() : NULL;
        if (!text)
            return;
        /* One line, trimmed, opened from the page. */
        for (char *p = text; *p; p++)
            if (*p == '\r' || *p == '\n' || *p == '\t')
                *p = ' ';
        char *s = text;
        while (*s == ' ')
            s++;
        size_t n = strlen(s);
        while (n && s[n - 1] == ' ')
            s[--n] = 0;
        if (*s) {
            au_bw_set_field_text(w->bw, NULL);
            SetFocus(w->page);
            au_bw_navigate_input(w->bw, s);
        }
        au_free(text);
        au_win_kick();
        return;
    }
    HWND focus = GetFocus();
    if (is_edit(focus)) {
        /* The address field, or a dialog's field. */
        switch (a) {
        case AU_EDIT_UNDO: SendMessageA(focus, WM_UNDO, 0, 0); break;
        case AU_EDIT_CUT: SendMessageA(focus, WM_CUT, 0, 0); break;
        case AU_EDIT_COPY: SendMessageA(focus, WM_COPY, 0, 0); break;
        case AU_EDIT_PASTE: SendMessageA(focus, WM_PASTE, 0, 0); break;
        case AU_EDIT_CLEAR: SendMessageA(focus, WM_CLEAR, 0, 0); break;
        case AU_EDIT_SELECT_ALL: SendMessageA(focus, EM_SETSEL, 0, (LPARAM)-1); break;
        default: break;
        }
        return;
    }
    if (front_devwin()) {
        au_win_devwin_edit(front_devwin(), a);
        return;
    }
    if (!w || w->freed)
        return;
    if (au_bw_page_editing(w->bw)) {
        static const int page_cmd[] = {AU_PAGE_EDIT_UNDO,  AU_PAGE_EDIT_CUT,   AU_PAGE_EDIT_COPY,
                                       AU_PAGE_EDIT_PASTE, AU_PAGE_EDIT_CLEAR, AU_PAGE_EDIT_SELECT_ALL};
        if ((size_t)a >= sizeof page_cmd / sizeof page_cmd[0])
            return;
        char *paste = a == AU_EDIT_PASTE ? au_win_paste_text() : NULL;
        if (a == AU_EDIT_PASTE && !paste)
            return;
        AuBuf out;
        au_buf_init(&out);
        if (au_bw_page_edit(w->bw, page_cmd[a], paste, paste ? strlen(paste) : 0, &out) && out.len &&
            (a == AU_EDIT_CUT || a == AU_EDIT_COPY))
            au_win_copy_text(out.data, out.len);
        au_buf_free(&out);
        au_free(paste);
    } else if (a == AU_EDIT_COPY) {
        AuBuf out;
        au_buf_init(&out);
        if (au_bw_selection_text(w->bw, &out) && out.len)
            au_win_copy_text(out.data, out.len);
        au_buf_free(&out);
    } else if (a == AU_EDIT_SELECT_ALL) {
        au_bw_select_all(w->bw);
    }
    au_win_kick();
}

/* ---- Contextual menus ---- */

/* Shows w->menu at a screen point and runs the command chosen. */
static void track_context(AuWin *w, POINT pt)
{
    w->have_menu = true;
    AuCommandState st;
    au_win_command_state(&st);
    st.window = w->bw;
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < w->menu.n; i++) {
        const AuContextItem *it = &w->menu.items[i];
        if (it->cmd == AU_CMD_SEPARATOR) {
            AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
            continue;
        }
        const char *title = it->label ? it->label : au_command_title(&st, it->cmd);
        char *label = item_label(title ? title : "", NULL, false);
        AppendMenuA(menu, MF_STRING | (it->enabled ? 0 : MF_GRAYED), (UINT_PTR)(AU_ID_CONTEXT + it->cmd), label);
        au_free(label);
    }
    au_win_modal_begin();
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, w->hwnd, NULL);
    int cmd = -1;
    MSG m;
    if (PeekMessageA(&m, w->hwnd, WM_COMMAND, WM_COMMAND, PM_REMOVE)) {
        int id = LOWORD(m.wParam);
        if (id >= AU_ID_CONTEXT && id < AU_ID_CONTEXT + AU_CMD_COUNT)
            cmd = id - AU_ID_CONTEXT;
    }
    au_win_modal_end();
    DestroyMenu(menu);
    if (cmd >= 0 && !w->freed && w->have_menu) {
        au_win_command_state(&st);
        st.window = w->bw;
        au_command_run_context(&st, au_win_command_host(), &w->menu, (AuCommand)cmd);
        au_win_kick();
    }
}

static void drop_menu(AuWin *w)
{
    if (w->have_menu)
        au_context_menu_free(&w->menu);
    w->have_menu = false;
    memset(&w->menu, 0, sizeof w->menu);
}

void au_win_tab_menu(AuWin *w, int index, int sx, int sy)
{
    POINT pt = {sx, sy};
    drop_menu(w);
    if (au_bw_tab_context_menu(w->bw, index, &w->menu))
        track_context(w, pt);
}

void au_win_context_menu(AuWin *w, int x, int y)
{
    drop_menu(w);
    unsigned flags = IsClipboardFormatAvailable(CF_TEXT) ? AU_CONTEXT_CLIPBOARD_TEXT : 0;
    if (!au_bw_context_menu(w->bw, x, y, flags, &w->menu) || !w->menu.n) {
        au_context_menu_free(&w->menu);
        return;
    }
    POINT pt = {x, y};
    ClientToScreen(w->page, &pt);
    track_context(w, pt);
}
