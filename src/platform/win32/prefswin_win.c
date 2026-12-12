/* The Preferences window.
 *
 * Every item, its kind, caption, choices, enabling rule, status line and
 * what a change does is the edit session in src/browser/prefs_ui.c. This
 * file builds the window from the descriptions alone and holds only what
 * is about Windows:
 *   - a tab control with a tab per section, each with a pane (a child
 *     window) that holds a caption and control per item by its kind, and
 *     scrolls when the window is too small for it, as on a 640 by 480
 *     screen;
 *   - turning a change into the session's setter: check boxes, radio
 *     buttons and drop-down lists at once (live items applied to the
 *     browser), text and number fields when OK is clicked;
 *   - OK (commit), Cancel and closing the window (cancel), Restore
 *     Defaults (the section shown), and the buttons' actions;
 *   - the keyboard: Tab through the tabs, the pane and the buttons,
 *     Ctrl+Tab to the next section, Return for OK and Escape for Cancel.
 *     The window does this itself rather than rely on
 *     WS_EX_CONTROLPARENT, which came with Windows 95. */
#include "windows_win.h"

#include "browser/prefs_ui.h"

#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    ID_TABS = 50,
    ID_DEFAULTS = 51,
    ID_ITEM = 100,  /* + AuPrefId: the control, or a radio item's first button */
    ID_ITEM2 = 300, /* + AuPrefId: a radio item's second button, a folder's Choose */
    ID_BLOCK = 500  /* + row: a blocking list's check box */
};

#define GAP 8     /* between a caption and its control, and around a pane */
#define ROW_GAP 6 /* between items */
#define MAX_BLOCK 64

typedef struct PrefsWin {
    AuTool t; /* first */
    AuPrefsEdit *edit;
    HWND tabs, ok, cancel, defaults;
    HWND pane[AU_PREF_SECTION_COUNT];
    int scroll[AU_PREF_SECTION_COUNT]; /* how far each pane is scrolled */
    int caption_w[AU_PREF_SECTION_COUNT];
    int section;
    HWND caption[AU_PREF_COUNT];
    HWND ctl[AU_PREF_COUNT];  /* the control; a radio item's first button */
    HWND ctl2[AU_PREF_COUNT]; /* a radio item's second button; a folder's Choose button */
    HWND unit[AU_PREF_COUNT];
    HWND status[AU_PREF_COUNT]; /* the status line or note */
    int choice_w[AU_PREF_COUNT]; /* a drop-down list's width, for its widest choice */
    HWND block_check[MAX_BLOCK], block_status[MAX_BLOCK];
    size_t nblock;
    HWND block_none;
    bool default_asked;  /* the default browser button was used: */
    uint32_t default_ms; /* the state is read again now and then */
    uint32_t block_gen, block_ms; /* when the status lines were last shown */
    bool loading; /* controls are being set from the session */
} PrefsWin;

static PrefsWin *g_prefs;

static const AuPrefDesc *desc(AuPrefId id) { return au_pref_desc(id); }

/* ---- Layout ---- */

static int text_w(PrefsWin *p, HWND h)
{
    char *u = au_win_get_text(h), *a = au_win_to_ansi(u);
    int w = au_win_text_width(p->t.hwnd, a);
    au_free(a);
    au_free(u);
    return w;
}

static int wrapped_h(PrefsWin *p, HWND h, int width)
{
    char *u = au_win_get_text(h), *a = au_win_to_ansi(u);
    int n = *a ? au_win_text_height(p->t.hwnd, a, width) : 0;
    au_free(a);
    au_free(u);
    return n;
}

static void put(HWND h, int x, int y, int w, int ht)
{
    if (h)
        MoveWindow(h, x, y, w > 1 ? w : 1, ht > 1 ? ht : 1, TRUE);
}

/* Places section s's controls from the top of its pane less the scroll;
 * returns the height they take. */
static int place_items(PrefsWin *p, int s, int width)
{
    int lh = au_win_line_height(p->t.hwnd), fh = lh + 8, bh = lh + 10;
    int x = GAP + p->caption_w[s] + (p->caption_w[s] ? GAP : 0), right = width - GAP;
    int top = -p->scroll[s], y = top + GAP;
    for (int i = 0; i < AU_PREF_COUNT; i++) {
        const AuPrefDesc *d = desc((AuPrefId)i);
        if (!d || (int)d->section != s)
            continue;
        HWND c = p->ctl[i];
        int h = 0, cap_dy = 0; /* the item's height; its caption's offset */
        switch (d->kind) {
        case AU_PREF_CHECK:
            h = lh + 4;
            put(c, x, y, right - x, h);
            break;
        case AU_PREF_RADIO: {
            int w = text_w(p, c) + 28;
            h = lh + 4;
            put(c, x, y, w, h);
            put(p->ctl2[i], x + w + 10, y, text_w(p, p->ctl2[i]) + 28, h);
            cap_dy = 2;
            break;
        }
        case AU_PREF_NUMBER: {
            int w = au_win_text_width(p->t.hwnd, "0000000") + 12;
            h = fh;
            put(c, x, y, w, fh);
            put(p->unit[i], x + w + 6, y + 4, right - x - w - 6, lh);
            cap_dy = 4;
            break;
        }
        case AU_PREF_TEXT:
            h = fh;
            put(c, x, y, right - x, fh);
            cap_dy = 4;
            break;
        case AU_PREF_FOLDER: {
            int w = text_w(p, p->ctl2[i]) + 20;
            h = bh;
            put(c, x, y + 1, right - x - w - 6, fh);
            put(p->ctl2[i], right - w, y, w, bh);
            cap_dy = 5;
            break;
        }
        case AU_PREF_CHOICE:
        case AU_PREF_FONT:
            /* The height is the open list's; closed, the control sizes
             * itself to its font, a field's height. */
            put(c, x, y, p->choice_w[i] < right - x ? p->choice_w[i] : right - x, fh + lh * 12);
            h = fh;
            cap_dy = 4;
            break;
        case AU_PREF_ACTION:
            h = bh;
            put(c, x, y, text_w(p, c) + 24, bh);
            break;
        case AU_PREF_LIST:
            if (p->block_none) {
                h = lh;
                put(p->block_none, x, y, right - x, lh);
            }
            for (size_t k = 0; k < p->nblock; k++) {
                put(p->block_check[k], x, y + h, right - x, lh + 4);
                h += lh + 4;
                put(p->block_status[k], x + 18, y + h, right - x - 18, lh);
                h += lh + 4;
            }
            break;
        case AU_PREF_NOTE: break;
        }
        put(p->caption[i], GAP, y + cap_dy, p->caption_w[s], lh);
        if (p->status[i]) {
            int nh = wrapped_h(p, p->status[i], right - x);
            ShowWindow(p->status[i], nh ? SW_SHOWNA : SW_HIDE);
            if (nh) {
                if (h)
                    h += 2;
                put(p->status[i], x, y + h, right - x, nh);
                h += nh;
            }
        }
        if (h)
            y += h + ROW_GAP;
    }
    return y - top + GAP;
}

static void layout_pane(PrefsWin *p, int s)
{
    /* The scroll bar's room is always left, so the width does not depend
     * on whether it shows. */
    RECT r;
    GetWindowRect(p->pane[s], &r);
    int width = r.right - r.left - GetSystemMetrics(SM_CXVSCROLL), height = r.bottom - r.top;
    int total = place_items(p, s, width);
    int max = total > height ? total - height : 0;
    if (p->scroll[s] > max) {
        p->scroll[s] = max;
        place_items(p, s, width);
    }
    SCROLLINFO si;
    memset(&si, 0, sizeof si);
    si.cbSize = sizeof si;
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMax = max ? total - 1 : 0;
    si.nPage = max ? (UINT)height : 0;
    si.nPos = p->scroll[s];
    SetScrollInfo(p->pane[s], SB_VERT, &si, TRUE);
}

static void scroll_pane(PrefsWin *p, int to)
{
    int s = p->section, old = p->scroll[s];
    p->scroll[s] = to < 0 ? 0 : to;
    layout_pane(p, s);
    if (p->scroll[s] != old)
        InvalidateRect(p->pane[s], NULL, TRUE);
}

/* Scrolls the pane so a control that took the keyboard shows. */
static void reveal(PrefsWin *p, HWND h)
{
    HWND pane = p->pane[p->section];
    if (!IsChild(pane, h))
        return;
    RECT r, c;
    GetClientRect(pane, &c);
    GetWindowRect(h, &r);
    MapWindowPoints(NULL, pane, (POINT *)&r, 2);
    if (r.top < GAP)
        scroll_pane(p, p->scroll[p->section] + r.top - GAP);
    else if (r.bottom > c.bottom - GAP)
        scroll_pane(p, p->scroll[p->section] + r.bottom - c.bottom + GAP);
}

static void layout(PrefsWin *p)
{
    RECT c;
    GetClientRect(p->t.hwnd, &c);
    int lh = au_win_line_height(p->t.hwnd), bh = lh + 10;
    int bw = au_win_text_width(p->t.hwnd, "Cancel") + 36;
    int by = c.bottom - bh - GAP;
    put(p->defaults, GAP, by, au_win_text_width(p->t.hwnd, "Restore Defaults") + 24, bh);
    put(p->cancel, c.right - GAP - bw, by, bw, bh);
    put(p->ok, c.right - GAP - 2 * bw - 8, by, bw, bh);
    put(p->tabs, GAP, GAP, c.right - 2 * GAP, by - 2 * GAP);
    RECT r = {GAP, GAP, c.right - GAP, by - GAP};
    SendMessageA(p->tabs, TCM_ADJUSTRECT, FALSE, (LPARAM)&r);
    for (int s = 0; s < AU_PREF_SECTION_COUNT; s++)
        put(p->pane[s], r.left, r.top, r.right - r.left, r.bottom - r.top);
    layout_pane(p, p->section);
}

static void show_section(PrefsWin *p, int s)
{
    if (s < 0 || s >= AU_PREF_SECTION_COUNT)
        return;
    int old = p->section;
    p->section = s;
    layout_pane(p, s);
    ShowWindow(p->pane[s], SW_SHOW);
    if (old != s)
        ShowWindow(p->pane[old], SW_HIDE);
    if (SendMessageA(p->tabs, TCM_GETCURSEL, 0, 0) != s)
        SendMessageA(p->tabs, TCM_SETCURSEL, (WPARAM)s, 0);
}

/* ---- Values ---- */

static void load_item(PrefsWin *p, AuPrefId id)
{
    HWND c = p->ctl[id];
    if (!c)
        return;
    p->loading = true;
    switch (desc(id)->kind) {
    case AU_PREF_CHECK:
        SendMessageA(c, BM_SETCHECK, au_prefs_edit_get_bool(p->edit, id) ? BST_CHECKED : BST_UNCHECKED, 0);
        break;
    case AU_PREF_RADIO: {
        int v = au_prefs_edit_get_choice(p->edit, id);
        SendMessageA(c, BM_SETCHECK, v == 1 ? BST_UNCHECKED : BST_CHECKED, 0);
        SendMessageA(p->ctl2[id], BM_SETCHECK, v == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
        break;
    }
    case AU_PREF_NUMBER:
    case AU_PREF_TEXT:
    case AU_PREF_FOLDER: {
        AuBuf b;
        au_buf_init(&b);
        au_prefs_edit_get_text(p->edit, id, &b);
        au_win_set_text(c, au_buf_cstr(&b));
        au_buf_free(&b);
        break;
    }
    case AU_PREF_CHOICE:
    case AU_PREF_FONT: {
        int v = au_prefs_edit_get_choice(p->edit, id);
        if (v < 0 && desc(id)->kind == AU_PREF_FONT) {
            /* A family that is not installed: shown after the installed
             * ones, so the list does not claim the first of them. */
            int n = (int)au_prefs_edit_choice_count(p->edit, id);
            while (SendMessageA(c, CB_GETCOUNT, 0, 0) > n)
                SendMessageA(c, CB_DELETESTRING, (WPARAM)n, 0);
            AuBuf b;
            au_buf_init(&b);
            au_prefs_edit_get_text(p->edit, id, &b);
            au_buf_puts(&b, " (not installed)");
            char *a = au_win_to_ansi(au_buf_cstr(&b));
            SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)a);
            int w = au_win_text_width(p->t.hwnd, a) + GetSystemMetrics(SM_CXVSCROLL) + 16;
            if (w > p->choice_w[id])
                p->choice_w[id] = w;
            au_free(a);
            au_buf_free(&b);
            v = n;
        }
        SendMessageA(c, CB_SETCURSEL, (WPARAM)(INT_PTR)v, 0);
        break;
    }
    default: break;
    }
    p->loading = false;
}

static void load_blocking(PrefsWin *p)
{
    AuPrefBlockRow row;
    p->loading = true;
    for (size_t i = 0; i < p->nblock; i++) {
        if (!au_prefs_edit_block_list(p->edit, i, &row))
            continue;
        SendMessageA(p->block_check[i], BM_SETCHECK, row.on ? BST_CHECKED : BST_UNCHECKED, 0);
        au_win_set_text(p->block_status[i], row.status);
    }
    p->block_gen = au_prefs_edit_block_generation(p->edit);
    p->block_ms = au_win_ms();
    p->loading = false;
}

/* Status lines and enabled states, after a change. */
static void refresh_states(PrefsWin *p)
{
    AuBuf b;
    au_buf_init(&b);
    bool moved = false;
    for (int i = 0; i < AU_PREF_COUNT; i++) {
        AuPrefId id = (AuPrefId)i;
        if (p->status[id]) {
            au_buf_clear(&b);
            au_prefs_edit_text(p->edit, id, &b);
            char *old = au_win_get_text(p->status[id]);
            if (strcmp(old, au_buf_cstr(&b))) {
                au_win_set_text(p->status[id], au_buf_cstr(&b));
                moved = true;
            }
            au_free(old);
        }
        if (!p->ctl[id])
            continue;
        BOOL on = au_prefs_edit_enabled(p->edit, id);
        EnableWindow(p->ctl[id], on);
        if (p->ctl2[id])
            EnableWindow(p->ctl2[id], on);
        if (p->caption[id])
            EnableWindow(p->caption[id], on);
        if (p->unit[id])
            EnableWindow(p->unit[id], on);
    }
    au_buf_free(&b);
    if (moved)
        layout_pane(p, p->section);
}

static void load_all(PrefsWin *p)
{
    for (int i = 0; i < AU_PREF_COUNT; i++)
        load_item(p, (AuPrefId)i);
    load_blocking(p);
    refresh_states(p);
}

/* OK: the fields' text into the session (the other kinds are set as they
 * change). */
static void store(PrefsWin *p)
{
    for (int i = 0; i < AU_PREF_COUNT; i++) {
        AuPrefId id = (AuPrefId)i;
        if (!p->ctl[id])
            continue;
        AuPrefKind k = desc(id)->kind;
        if (k != AU_PREF_NUMBER && k != AU_PREF_TEXT && k != AU_PREF_FOLDER)
            continue;
        /* A field shows "?" for what the code page cannot hold: when the
         * user did not change it, its value stays as it is. */
        AuBuf b;
        au_buf_init(&b);
        au_prefs_edit_get_text(p->edit, id, &b);
        char *was = au_win_to_ansi(au_buf_cstr(&b)), *text = au_win_get_text(p->ctl[id]);
        char *now = au_win_to_ansi(text);
        if (strcmp(was, now))
            au_prefs_edit_set_text(p->edit, id, text);
        au_free(was);
        au_free(now);
        au_free(text);
        au_buf_free(&b);
    }
}

/* A live item changed in the session: apply it to the browser now. The
 * tick saves the file, and the model says what to redraw. */
static void apply_live(PrefsWin *p)
{
    if (au_prefs_edit_apply_live(p->edit, au_win.browser) & AU_PREF_CHANGED_BLOCKING)
        au_win_blocking_prefs_changed();
    au_win_kick();
}

/* After a check box, radio button or drop-down changed id. */
static void changed(PrefsWin *p, AuPrefId id)
{
    if (desc(id)->flags & AU_PREF_LIVE)
        apply_live(p);
    /* Automatic script memory follows the memory free now. */
    au_prefs_edit_set_memory_free(p->edit, au_win_memory_free_kb());
    refresh_states(p);
}

/* ---- Actions ---- */

static void run_action(PrefsWin *p, AuPrefId id)
{
    AuWin *w = au_win_front();
    AuPrefId what = AU_PREF_NONE;
    unsigned todo = au_prefs_edit_action(p->edit, id, au_win.browser, w ? w->bw : NULL, &what);
    if (todo & AU_PREF_DO_RELOAD)
        load_item(p, what);
    if (todo & AU_PREF_DO_MAKE_DEFAULT) {
        /* Windows Vista and 7 may ask for an administrator meanwhile. */
        au_win_modal_begin();
        HWND focus = GetFocus();
        au_win_enable_windows(false);
        bool done = au_win_make_default_browser(p->t.hwnd);
        au_win_enable_windows(true);
        if (focus && GetFocus() != focus)
            SetFocus(focus);
        au_win_modal_end();
        if (!done)
            au_win_notice(p->t.hwnd, "Aura could not be made the default browser.",
                          "Windows did not let Aura change the setting. An administrator may be able to.");
        au_prefs_edit_set_default_browser(p->edit, au_win_default_browser());
        p->default_asked = true;
    }
    if (todo & AU_PREF_DO_CLEAR_COOKIES) {
        au_app_clear_cookies(au_win.a);
        au_win_list_touch(AU_LIST_COOKIES);
    }
    if (todo & AU_PREF_DO_CLEAR_CACHE)
        au_app_clear_cache(au_win.a);
    if (todo & AU_PREF_DO_SHOW_COOKIES)
        au_win_list_show(AU_LIST_COOKIES);
    if (todo & AU_PREF_DO_REFRESH_LISTS)
        load_blocking(p);
    refresh_states(p);
    au_win_kick();
}

static void choose_folder(PrefsWin *p, AuPrefId id)
{
    char *cur = au_win_get_text(p->ctl[id]);
    char *dir = au_win_choose_folder(p->t.hwnd, "Choose a Download Folder", cur);
    au_free(cur);
    if (dir)
        au_win_set_text(p->ctl[id], dir);
    au_free(dir);
}

static void restore_defaults(PrefsWin *p)
{
    au_prefs_edit_reset_section(p->edit, (AuPrefSection)p->section);
    apply_live(p);
    /* Only this section: the fields of the others hold text that is not
     * in the session yet. */
    for (int i = 0; i < AU_PREF_COUNT; i++)
        if ((int)desc((AuPrefId)i)->section == p->section)
            load_item(p, (AuPrefId)i);
    load_blocking(p);
    refresh_states(p);
}

static void finish(PrefsWin *p, bool ok)
{
    if (ok) {
        store(p);
        au_prefs_edit_commit(p->edit, au_win.browser);
        au_app_prefs_changed(au_win.a);
        au_win_blocking_prefs_changed();
        au_prefs_edit_free(p->edit); /* committed: destroyed has nothing to cancel */
        p->edit = NULL;
        au_win_kick();
    }
    DestroyWindow(p->t.hwnd);
}

static void on_command(PrefsWin *p, int id, int code)
{
    if (p->loading || !p->edit || au_win.modal)
        return;
    if (id == IDOK || id == IDCANCEL) {
        if (code == BN_CLICKED)
            finish(p, id == IDOK);
        return;
    }
    if (id == ID_DEFAULTS) {
        if (code == BN_CLICKED)
            restore_defaults(p);
        return;
    }
    if (id >= ID_BLOCK && id < ID_BLOCK + (int)p->nblock) {
        if (code != BN_CLICKED)
            return;
        size_t i = (size_t)(id - ID_BLOCK);
        au_prefs_edit_set_block_list(p->edit, i, SendMessageA(p->block_check[i], BM_GETCHECK, 0, 0) == BST_CHECKED);
        apply_live(p);
        load_blocking(p);
        refresh_states(p);
        return;
    }
    bool second = id >= ID_ITEM2 && id < ID_ITEM2 + AU_PREF_COUNT;
    if (!second && (id < ID_ITEM || id >= ID_ITEM + AU_PREF_COUNT))
        return;
    AuPrefId item = (AuPrefId)(id - (second ? ID_ITEM2 : ID_ITEM));
    switch (desc(item)->kind) {
    case AU_PREF_CHECK:
        if (code != BN_CLICKED)
            return;
        au_prefs_edit_set_bool(p->edit, item, SendMessageA(p->ctl[item], BM_GETCHECK, 0, 0) == BST_CHECKED);
        changed(p, item);
        break;
    case AU_PREF_RADIO:
        /* A radio button also sends BN_CLICKED when it only takes the
         * keyboard: act on a change. */
        if (code != BN_CLICKED || au_prefs_edit_get_choice(p->edit, item) == (second ? 1 : 0))
            return;
        au_prefs_edit_set_choice(p->edit, item, second ? 1 : 0);
        changed(p, item);
        break;
    case AU_PREF_CHOICE:
    case AU_PREF_FONT: {
        if (code != CBN_SELCHANGE)
            return;
        int v = (int)SendMessageA(p->ctl[item], CB_GETCURSEL, 0, 0);
        if (v < 0 || (size_t)v >= au_prefs_edit_choice_count(p->edit, item))
            return; /* none, or the family that is not installed */
        if (!au_prefs_edit_set_choice(p->edit, item, v))
            load_item(p, item);
        changed(p, item);
        break;
    }
    case AU_PREF_FOLDER:
        if (second && code == BN_CLICKED)
            choose_folder(p, item);
        break;
    case AU_PREF_ACTION:
        if (code == BN_CLICKED)
            run_action(p, item);
        break;
    default: break;
    }
}

/* ---- The keyboard ---- */

static bool is_class(HWND h, const char *name)
{
    char cls[32];
    return h && GetClassNameA(h, cls, sizeof cls) && !_stricmp(cls, name);
}

static void focus_next(PrefsWin *p, bool back)
{
    HWND list[AU_PREF_COUNT * 2 + MAX_BLOCK + 8];
    int n = 0, cap = (int)(sizeof list / sizeof list[0]);
    list[n++] = p->tabs;
    /* A pane's children in the order they were made. */
    for (HWND h = GetWindow(p->pane[p->section], GW_CHILD); h && n < cap - 3; h = GetWindow(h, GW_HWNDNEXT)) {
        LONG_PTR style = GetWindowLongPtrA(h, GWL_STYLE);
        if (!(style & WS_TABSTOP) || !(style & WS_VISIBLE) || (style & WS_DISABLED))
            continue;
        /* Of a pair of radio buttons, the one chosen. */
        if (is_class(h, "BUTTON") && (style & 0xF) == BS_AUTORADIOBUTTON &&
            SendMessageA(h, BM_GETCHECK, 0, 0) != BST_CHECKED)
            continue;
        list[n++] = h;
    }
    list[n++] = p->defaults;
    list[n++] = p->ok;
    list[n++] = p->cancel;
    HWND now = GetFocus();
    int at = -1;
    for (int i = 0; i < n; i++)
        if (list[i] == now)
            at = i;
    at = at < 0 ? 0 : (at + (back ? n - 1 : 1)) % n;
    SetFocus(list[at]);
    if (is_class(list[at], "EDIT"))
        SendMessageA(list[at], EM_SETSEL, 0, (LPARAM)-1);
    reveal(p, list[at]);
}

static bool filter(AuTool *t, MSG *m)
{
    PrefsWin *p = (PrefsWin *)t;
    if (m->message == WM_KEYDOWN) {
        HWND f = GetFocus();
        bool open = is_class(f, "COMBOBOX") && SendMessageA(f, CB_GETDROPPEDSTATE, 0, 0);
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        switch (m->wParam) {
        case VK_TAB:
            if (ctrl) {
                show_section(p, (p->section + (shift ? AU_PREF_SECTION_COUNT - 1 : 1)) % AU_PREF_SECTION_COUNT);
                SetFocus(p->tabs); /* what had the keyboard may be hidden now */
            } else {
                focus_next(p, shift);
            }
            return true;
        case VK_RETURN:
            if (open)
                return false;
            if (is_class(f, "BUTTON") && (GetWindowLongPtrA(f, GWL_STYLE) & 0xF) <= BS_DEFPUSHBUTTON)
                SendMessageA(GetParent(f), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(f), BN_CLICKED), (LPARAM)f);
            else
                on_command(p, IDOK, BN_CLICKED);
            return true;
        case VK_ESCAPE:
            if (open)
                return false;
            on_command(p, IDCANCEL, BN_CLICKED);
            return true;
        default: break;
        }
    }
    /* The arrows between radio buttons. */
    HWND pane = p->pane[p->section];
    return m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST && IsChild(pane, m->hwnd) && IsDialogMessageA(pane, m);
}

/* ---- The window ---- */

static LRESULT proc(AuTool *t, UINT msg, WPARAM wp, LPARAM lp, bool *done)
{
    PrefsWin *p = (PrefsWin *)t;
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED && p->ok)
            layout(p);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = 400;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = 240;
        *done = true;
        return 0;
    case WM_COMMAND:
        *done = true;
        on_command(p, LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lp;
        if (nm->hwndFrom == p->tabs && nm->code == TCN_SELCHANGE)
            show_section(p, (int)SendMessageA(p->tabs, TCM_GETCURSEL, 0, 0));
        return 0;
    }
    case WM_VSCROLL: {
        HWND pane = p->pane[p->section];
        if ((HWND)lp != pane)
            return 0;
        *done = true;
        SCROLLINFO si;
        memset(&si, 0, sizeof si);
        si.cbSize = sizeof si;
        si.fMask = SIF_ALL;
        GetScrollInfo(pane, SB_VERT, &si);
        int to = p->scroll[p->section];
        switch (LOWORD(wp)) {
        case SB_LINEUP: to -= 20; break;
        case SB_LINEDOWN: to += 20; break;
        case SB_PAGEUP: to -= (int)si.nPage; break;
        case SB_PAGEDOWN: to += (int)si.nPage; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: to = si.nTrackPos; break;
        case SB_TOP: to = 0; break;
        case SB_BOTTOM: to = si.nMax; break;
        default: return 0;
        }
        scroll_pane(p, to);
        return 0;
    }
    case AU_WM_MOUSEWHEEL:
        scroll_pane(p, p->scroll[p->section] - (short)HIWORD(wp) * 48 / 120);
        *done = true;
        return 0;
    default: return 0;
    }
}

static void tick(AuTool *t)
{
    PrefsWin *p = (PrefsWin *)t;
    if (!p->edit)
        return;
    /* The user may be choosing in Settings (Windows 8 and later). */
    if (p->default_asked && au_win_ms() - p->default_ms >= 2000) {
        p->default_ms = au_win_ms();
        au_prefs_edit_set_default_browser(p->edit, au_win_default_browser());
        refresh_states(p);
    }
    /* A list's state changed, or its download goes on: its status line
     * says how far it is, once a second. */
    if (au_prefs_edit_block_generation(p->edit) != p->block_gen ||
        (au_win_blocking_busy() && au_win_ms() - p->block_ms >= 1000)) {
        load_blocking(p);
        refresh_states(p);
    }
}

/* Cancel, the close box, and quitting with the window open; after OK the
 * session is already gone. */
static void destroyed(AuTool *t)
{
    PrefsWin *p = (PrefsWin *)t;
    if (p->edit) {
        if (au_prefs_edit_cancel(p->edit, au_win.browser) & AU_PREF_CHANGED_BLOCKING)
            au_win_blocking_prefs_changed();
        au_prefs_edit_free(p->edit);
        au_win_kick();
    }
    au_free(p);
    g_prefs = NULL;
}

/* ---- Building ---- */

static void fill_choices(PrefsWin *p, AuPrefId id)
{
    HWND c = p->ctl[id];
    size_t n = au_prefs_edit_choice_count(p->edit, id);
    int widest = 60;
    for (size_t i = 0; i < n || i == 0; i++) {
        const char *s = n ? au_prefs_edit_choice(p->edit, id, i) : desc(id)->empty;
        if (!s)
            break;
        char *a = au_win_to_ansi(s);
        SendMessageA(c, CB_ADDSTRING, 0, (LPARAM)a);
        int w = au_win_text_width(p->t.hwnd, a);
        widest = w > widest ? w : widest;
        au_free(a);
    }
    p->choice_w[id] = widest + GetSystemMetrics(SM_CXVSCROLL) + 16;
}

static void build_item(PrefsWin *p, AuPrefId id)
{
    const AuPrefDesc *d = desc(id);
    HWND pane = p->pane[d->section];
    int cid = ID_ITEM + id;
    /* Every item is a group of its own, so the arrows stay in a pair of
     * radio buttons. */
    DWORD stop = WS_TABSTOP | WS_GROUP;
    if (d->caption)
        p->caption[id] = au_win_control(pane, "STATIC", d->caption, SS_RIGHT | WS_GROUP, 0, -1);
    switch (d->kind) {
    case AU_PREF_CHECK:
        p->ctl[id] = au_win_control(pane, "BUTTON", d->title, BS_AUTOCHECKBOX | stop, 0, cid);
        break;
    case AU_PREF_RADIO: {
        const char *a = d->choices && d->choices[0] ? d->choices[0] : "";
        const char *b = *a && d->choices[1] ? d->choices[1] : "";
        p->ctl[id] = au_win_control(pane, "BUTTON", a, BS_AUTORADIOBUTTON | stop, 0, cid);
        p->ctl2[id] = au_win_control(pane, "BUTTON", b, BS_AUTORADIOBUTTON | WS_TABSTOP, 0, ID_ITEM2 + id);
        break;
    }
    case AU_PREF_NUMBER:
        p->ctl[id] = au_win_control(pane, "EDIT", NULL, ES_AUTOHSCROLL | stop, WS_EX_CLIENTEDGE, cid);
        if (d->unit)
            p->unit[id] = au_win_control(pane, "STATIC", d->unit, SS_LEFT | WS_GROUP, 0, -1);
        break;
    case AU_PREF_TEXT:
    case AU_PREF_FOLDER:
        p->ctl[id] = au_win_control(pane, "EDIT", NULL, ES_AUTOHSCROLL | stop, WS_EX_CLIENTEDGE, cid);
        if (d->kind == AU_PREF_FOLDER)
            p->ctl2[id] = au_win_control(pane, "BUTTON", "Choose...", BS_PUSHBUTTON | stop, 0, ID_ITEM2 + id);
        break;
    case AU_PREF_CHOICE:
    case AU_PREF_FONT:
        p->ctl[id] = au_win_control(pane, "COMBOBOX", NULL, CBS_DROPDOWNLIST | WS_VSCROLL | stop, 0, cid);
        fill_choices(p, id);
        break;
    case AU_PREF_ACTION:
        p->ctl[id] = au_win_control(pane, "BUTTON", d->title, BS_PUSHBUTTON | stop, 0, cid);
        break;
    case AU_PREF_NOTE:
        p->status[id] = au_win_control(pane, "STATIC", d->help, SS_LEFT | WS_GROUP, 0, -1);
        break;
    case AU_PREF_LIST:
        p->nblock = au_prefs_edit_block_list_count(p->edit);
        if (p->nblock > MAX_BLOCK)
            p->nblock = MAX_BLOCK;
        for (size_t i = 0; i < p->nblock; i++) {
            AuPrefBlockRow row;
            if (!au_prefs_edit_block_list(p->edit, i, &row))
                memset(&row, 0, sizeof row);
            p->block_check[i] = au_win_control(pane, "BUTTON", row.title, BS_AUTOCHECKBOX | stop, 0, ID_BLOCK + (int)i);
            p->block_status[i] = au_win_control(pane, "STATIC", row.status, SS_LEFT | WS_GROUP, 0, -1);
        }
        if (!p->nblock)
            p->block_none =
                au_win_control(pane, "STATIC", "The blocking lists are not available yet.", SS_LEFT | WS_GROUP, 0, -1);
        break;
    }
    if (d->kind != AU_PREF_NOTE && (d->flags & AU_PREF_STATUS))
        p->status[id] = au_win_control(pane, "STATIC", NULL, SS_LEFT | WS_GROUP, 0, -1);
    if (p->caption[id]) {
        int w = text_w(p, p->caption[id]) + 2;
        if (w > p->caption_w[d->section])
            p->caption_w[d->section] = w;
    }
}

static AuPrefsEdit *new_session(void)
{
    AuPrefsHost h;
    memset(&h, 0, sizeof h);
    h.fonts = au_win.fonts;
    h.memory_free_kb = au_win_memory_free_kb();
    h.blocking = au_win_blocking_manager();
    h.default_browser = au_win_default_browser();
    h.machine = "this computer";
    h.folder_example = "C:\\Downloads";
    /* As au_win_download_folder chooses. */
    const char *home = getenv("USERPROFILE");
    h.system_downloads = home && *home ? "Downloads" : "Downloads, beside Aura";
    return au_prefs_edit_new(&au_win.browser->prefs, &h);
}

void au_win_prefs_show(void)
{
    if (g_prefs) {
        au_win_tool_show(&g_prefs->t);
        return;
    }
    if (!au_win.browser || !au_win.a)
        return;
    PrefsWin *p = au_calloc(sizeof *p);
    p->edit = new_session();
    p->t.proc = proc;
    p->t.filter = filter;
    p->t.tick = tick;
    p->t.destroyed = destroyed;
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (!au_win_tool_create(&p->t, "Preferences", WS_OVERLAPPEDWINDOW & ~(DWORD)WS_MAXIMIZEBOX, CW_USEDEFAULT,
                            CW_USEDEFAULT, 580, sh < 600 ? sh - 80 : 500)) {
        au_prefs_edit_free(p->edit);
        au_free(p);
        return;
    }
    g_prefs = p;
    HWND w = p->t.hwnd;
    p->tabs = au_win_control(w, WC_TABCONTROLA, NULL, WS_CLIPSIBLINGS | WS_TABSTOP | TCS_MULTILINE, 0, ID_TABS);
    for (int s = 0; s < AU_PREF_SECTION_COUNT; s++) {
        TCITEMA item;
        char *a = au_win_to_ansi(au_pref_section_title((AuPrefSection)s));
        memset(&item, 0, sizeof item);
        item.mask = TCIF_TEXT;
        item.pszText = a;
        SendMessageA(p->tabs, TCM_INSERTITEMA, (WPARAM)s, (LPARAM)&item);
        au_free(a);
        p->pane[s] = au_win_pane(w, WS_VSCROLL | WS_CLIPSIBLINGS);
        /* Over the tab control, which fills its own area. */
        SetWindowPos(p->pane[s], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    for (int i = 0; i < AU_PREF_COUNT; i++)
        build_item(p, (AuPrefId)i);
    p->defaults = au_win_control(w, "BUTTON", "Restore Defaults", BS_PUSHBUTTON | WS_TABSTOP, 0, ID_DEFAULTS);
    p->cancel = au_win_control(w, "BUTTON", "Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0, IDCANCEL);
    p->ok = au_win_control(w, "BUTTON", "OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, IDOK);
    load_all(p);
    layout(p);
    show_section(p, 0);
    p->t.focus = p->tabs;
    au_win_tool_show(&p->t);
}
