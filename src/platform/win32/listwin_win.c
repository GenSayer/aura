/* The Bookmarks, History, Downloads and Cookies windows.
 *
 * The rows, the selection, the buttons, what each action does and when
 * the list is stale are the model in src/browser/lists.c. This file holds
 * only what is about Windows:
 *   - a list view control in report mode whose rows hold no text of their
 *     own: the control asks for it (LVN_GETDISPINFO) and has its rows
 *     drawn here (LVS_OWNERDRAWFIXED), from the model's row of the same
 *     index. The list view of Windows 95 and NT 3.51 has no indents, no
 *     full row selection and no tree; drawing the rows gives all three,
 *     the box that opens a folder and the Downloads window's progress
 *     bars;
 *   - the AuListHost callbacks: the dialogs of winutil_win.c, and the
 *     Explorer for Reveal. */
#include "windows_win.h"

#include "browser/favicon.h"

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

enum { ID_LIST = 50, ID_BUTTON = 100 };

#define INDENT 16 /* pixels a level of depth */
#define BOX 9     /* the folder's +/- box */
#define ICON 16   /* a row's icon */

typedef struct ListWin {
    AuTool t; /* first */
    AuListModel m;
    HWND view;
    HWND buttons[AU_LIST_ACTIONS];
    AuListAction actions[AU_LIST_ACTIONS];
    int nbuttons;
    int ncols;
    uint32_t shown_gen; /* the generation the view shows */
    bool shown;         /* the view was filled once */
    bool syncing;       /* the selection is being set from the model */
    char text[512];     /* the last LVN_GETDISPINFO answer */
} ListWin;

static ListWin *g_lists[AU_LIST_KINDS];

static AuTime now(void)
{
    return (AuTime)au_win_wall_time();
}

/* ---- Keeping the view in step with the model ---- */

static void sync_view(ListWin *lw)
{
    lw->syncing = true;
    if (!lw->shown || lw->shown_gen != lw->m.generation) {
        int have = (int)SendMessageA(lw->view, LVM_GETITEMCOUNT, 0, 0);
        if (have != lw->m.n) {
            SendMessageA(lw->view, WM_SETREDRAW, FALSE, 0);
            SendMessageA(lw->view, LVM_SETITEMCOUNT, (WPARAM)lw->m.n, 0);
            if (!lw->m.n)
                SendMessageA(lw->view, LVM_DELETEALLITEMS, 0, 0);
            else
                while (have > lw->m.n)
                    SendMessageA(lw->view, LVM_DELETEITEM, (WPARAM)--have, 0);
            for (; have < lw->m.n; have++) {
                LVITEMA it;
                memset(&it, 0, sizeof it);
                it.mask = LVIF_TEXT;
                it.iItem = have;
                it.pszText = LPSTR_TEXTCALLBACKA;
                SendMessageA(lw->view, LVM_INSERTITEMA, 0, (LPARAM)&it);
            }
            SendMessageA(lw->view, WM_SETREDRAW, TRUE, 0);
        }
        InvalidateRect(lw->view, NULL, TRUE);
        lw->shown_gen = lw->m.generation;
        lw->shown = true;
    }
    int sel = (int)SendMessageA(lw->view, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (sel != lw->m.selected) {
        LVITEMA st;
        memset(&st, 0, sizeof st);
        st.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        if (sel >= 0)
            SendMessageA(lw->view, LVM_SETITEMSTATE, (WPARAM)sel, (LPARAM)&st);
        if (lw->m.selected >= 0) {
            st.state = st.stateMask;
            SendMessageA(lw->view, LVM_SETITEMSTATE, (WPARAM)lw->m.selected, (LPARAM)&st);
            SendMessageA(lw->view, LVM_ENSUREVISIBLE, (WPARAM)lw->m.selected, FALSE);
        }
    }
    lw->syncing = false;
    for (int i = 0; i < lw->nbuttons; i++) {
        BOOL on = au_list_can(&lw->m, lw->actions[i]);
        if (!on && GetFocus() == lw->buttons[i])
            SetFocus(lw->view); /* a disabled button would keep the keyboard */
        EnableWindow(lw->buttons[i], on);
    }
}

static void tick(AuTool *t)
{
    ListWin *lw = (ListWin *)t;
    if (au_list_stale(&lw->m)) {
        au_list_refresh(&lw->m, now());
        sync_view(lw);
    }
}

static void result(ListWin *lw, AuListResult r)
{
    if (r == AU_LIST_FAILED)
        MessageBeep(MB_ICONEXCLAMATION);
    sync_view(lw);
    au_win_kick();
}

/* ---- The model's callbacks ---- */

static void h_open_url(void *ctx, const char *url, bool new_tab)
{
    (void)ctx;
    au_win_open_url(url, new_tab);
}

static char *h_ask_text(void *ctx, const char *prompt, const char *initial)
{
    ListWin *lw = ctx;
    return au_win_ask_text(lw->t.hwnd, au_list_title(lw->m.kind), prompt, initial);
}

static void h_show_text(void *ctx, const char *title, const char *text)
{
    ListWin *lw = ctx;
    au_win_show_text(lw->t.hwnd, title, text);
}

static int h_choose(void *ctx, AuListAction action, const char *const *items, int n, int current)
{
    ListWin *lw = ctx;
    const char *title = au_list_title(lw->m.kind);
    const AuListButton *b;
    int nb = au_list_buttons(lw->m.kind, &b);
    for (int i = 0; i < nb; i++)
        if (b[i].action == action)
            title = b[i].label;
    return au_win_choose(lw->t.hwnd, title, items, n, current);
}

/* The Explorer with the file selected. NT 3.51 has only File Manager,
 * which cannot be told what to show (it runs its argument as a program,
 * and opens its own last folder wherever it is started), so a message
 * says where the file is. */
static bool h_reveal(void *ctx, const AuDownload *d)
{
    ListWin *lw = ctx;
    if (!d->filename || !*d->filename)
        return false;
    char dir[MAX_PATH], path[MAX_PATH * 2], args[MAX_PATH * 2 + 16];
    au_win_download_folder(dir, sizeof dir);
    if (!dir[0])
        return false;
    char *name = au_win_to_ansi(d->filename);
    snprintf(path, sizeof path, "%s\\%s", dir, name);
    au_free(name);
    if (GetFileAttributesA(path) == 0xFFFFFFFF)
        return false;
    if (au_win.explorer) {
        snprintf(args, sizeof args, "/select,\"%s\"", path);
        return (INT_PTR)ShellExecuteA(lw->t.hwnd, NULL, "explorer.exe", args, NULL, SW_SHOWNORMAL) > 32;
    }
    char *where = au_win_from_ansi(path);
    au_win_notice(lw->t.hwnd, "The file is here:", where);
    au_free(where);
    return true;
}

static void h_rules_changed(void *ctx)
{
    (void)ctx;
    au_app_cookie_rules_changed(au_win.a);
}

/* ---- Drawing a row ---- */

static bool show_bar(const ListWin *lw, const AuListItem *it, int col)
{
    return lw->m.kind == AU_LIST_DOWNLOADS && col == 3 && it->progress >= 0 &&
           (it->state == AU_DL_ACTIVE || it->state == AU_DL_PAUSED || it->state == AU_DL_QUEUED);
}

/* The folder's box in a row whose first column starts at left. */
static RECT box_rect(const AuListItem *it, int left, int top, int bottom)
{
    RECT r;
    r.left = left + 4 + it->depth * INDENT;
    r.right = r.left + BOX;
    r.top = (top + bottom - BOX) / 2;
    r.bottom = r.top + BOX;
    return r;
}

static void fill(HDC dc, int x0, int y0, int x1, int y1, int color)
{
    RECT r = {x0, y0, x1, y1};
    FillRect(dc, &r, GetSysColorBrush(color));
}

/* A 16 x 16 site icon over the row's background bg, drawn as a 32-bit
 * DIB with its alpha blended here (AlphaBlend came after Windows 98 and
 * NT 4). */
static void draw_site_icon(HDC dc, const AuSurface *icon, int x, int y, COLORREF bg)
{
    uint32_t px[ICON * ICON];
    for (int j = 0; j < ICON; j++)
        for (int i = 0; i < ICON; i++) {
            int si = icon->width > 0 ? i * icon->width / ICON : 0, sj = icon->height > 0 ? j * icon->height / ICON : 0;
            AuColor c = au_surface_get(icon, si, sj);
            int a = (int)(c >> 24);
            int r = ((int)((c >> 16) & 255) * a + GetRValue(bg) * (255 - a)) / 255;
            int g = ((int)((c >> 8) & 255) * a + GetGValue(bg) * (255 - a)) / 255;
            int b = ((int)(c & 255) * a + GetBValue(bg) * (255 - a)) / 255;
            px[j * ICON + i] = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
        }
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof bmi.bmiHeader;
    bmi.bmiHeader.biWidth = ICON;
    bmi.bmiHeader.biHeight = -ICON;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(dc, x, y, ICON, ICON, 0, 0, 0, ICON, px, &bmi, DIB_RGB_COLORS);
}

static void poly_glyph(HDC dc, const POINT *pts, int n, int x, int y, COLORREF fill, COLORREF edge)
{
    POINT p[8];
    for (int i = 0; i < n && i < 8; i++) {
        p[i].x = x + pts[i].x;
        p[i].y = y + pts[i].y;
    }
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, edge);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    Polygon(dc, p, n);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

/* The row's icon in the 16 x 16 square at (x, y): the site's icon when
 * the store has it, else a glyph for the kind of row. */
static void draw_row_icon(HDC dc, const AuListItem *it, int x, int y, COLORREF bg)
{
    static const POINT page[] = {{3, 1}, {10, 1}, {13, 4}, {13, 14}, {3, 14}};
    static const POINT folder[] = {{1, 3}, {6, 3}, {8, 5}, {14, 5}, {14, 13}, {1, 13}};
    COLORREF edge = GetSysColor(COLOR_BTNSHADOW);
    switch (it->icon) {
    case AU_LIST_ICON_PAGE: {
        const AuSurface *s = it->icon_host && au_win.browser && au_win.browser->favicons
                                 ? au_favicons_for_host(au_win.browser->favicons, it->icon_host)
                                 : NULL;
        if (s) {
            draw_site_icon(dc, s, x, y, bg);
            break;
        }
        poly_glyph(dc, page, 5, x, y, RGB(255, 255, 255), edge);
        break;
    }
    case AU_LIST_ICON_FILE: poly_glyph(dc, page, 5, x, y, RGB(255, 255, 255), edge); break;
    case AU_LIST_ICON_FOLDER: poly_glyph(dc, folder, 6, x, y, RGB(255, 214, 102), RGB(160, 120, 32)); break;
    case AU_LIST_ICON_COOKIE: {
        HBRUSH br = CreateSolidBrush(RGB(214, 160, 90));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(140, 90, 40));
        HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
        Ellipse(dc, x + 2, y + 2, x + 14, y + 14);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
        break;
    }
    case AU_LIST_ICON_STORAGE: {
        RECT r = {x + 2, y + 3, x + 14, y + 13};
        HBRUSH br = CreateSolidBrush(RGB(200, 210, 230));
        FillRect(dc, &r, br);
        DeleteObject(br);
        FrameRect(dc, &r, GetSysColorBrush(COLOR_BTNSHADOW));
        break;
    }
    default: break;
    }
}

static void draw_row(ListWin *lw, const DRAWITEMSTRUCT *di)
{
    int row = (int)di->itemID;
    if (row < 0 || row >= lw->m.n)
        return;
    const AuListItem *it = &lw->m.items[row];
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    bool sel = (di->itemState & ODS_SELECTED) != 0, active = GetFocus() == lw->view;
    int bg = sel ? (active ? COLOR_HIGHLIGHT : COLOR_BTNFACE) : COLOR_WINDOW;
    int fg = sel ? (active ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT) : COLOR_WINDOWTEXT;
    FillRect(dc, &r, GetSysColorBrush(bg));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(fg));
    int x = r.left;
    for (int c = 0; c < lw->ncols; c++) {
        int w = (int)SendMessageA(lw->view, LVM_GETCOLUMNWIDTH, (WPARAM)c, 0);
        RECT cell = {x + 4, r.top, x + w - 4, r.bottom};
        x += w;
        if (c == 0) {
            cell.left += it->depth * INDENT;
            if (it->type == AU_LIST_ITEM_FOLDER) {
                RECT b = box_rect(it, r.left, r.top, r.bottom);
                int mx = (b.left + b.right) / 2, my = (b.top + b.bottom) / 2;
                if (b.right < x) {
                    FillRect(dc, &b, GetSysColorBrush(COLOR_WINDOW));
                    FrameRect(dc, &b, GetSysColorBrush(COLOR_BTNSHADOW));
                    fill(dc, b.left + 2, my, b.right - 2, my + 1, COLOR_WINDOWTEXT);
                    if (!it->expanded)
                        fill(dc, mx, b.top + 2, mx + 1, b.bottom - 2, COLOR_WINDOWTEXT);
                }
                cell.left = b.right + 5;
            }
            if (it->icon != AU_LIST_ICON_NONE && cell.right - cell.left > ICON + 8) {
                draw_row_icon(dc, it, cell.left, (r.top + r.bottom - ICON) / 2, GetSysColor(bg));
                cell.left += ICON + 5;
            }
            /* A day's heading runs across the row: its other columns are
             * empty. */
            if (it->type == AU_LIST_ITEM_GROUP)
                cell.right = r.right;
        }
        if (show_bar(lw, it, c) && cell.right - cell.left > 70) {
            RECT b = {cell.left, r.top + 3, cell.left + 60, r.bottom - 3};
            FrameRect(dc, &b, GetSysColorBrush(COLOR_BTNSHADOW));
            fill(dc, b.left + 1, b.top + 1, b.right - 1, b.bottom - 1, COLOR_WINDOW);
            int p = it->progress > 1000 ? 1000 : it->progress;
            fill(dc, b.left + 1, b.top + 1, b.left + 1 + (b.right - b.left - 2) * p / 1000, b.bottom - 1,
                 sel && active ? COLOR_BTNSHADOW : COLOR_HIGHLIGHT);
            cell.left = b.right + 6;
        }
        if (cell.right <= cell.left || !it->cols[c][0])
            continue;
        char *a = au_win_to_ansi(it->cols[c]);
        size_t len = strlen(a);
        /* DrawText's own "..." (DT_END_ELLIPSIS) came after NT 3.51. */
        SIZE sz;
        GetTextExtentPoint32A(dc, a, (int)len, &sz);
        if (sz.cx > cell.right - cell.left) {
            SIZE dots;
            GetTextExtentPoint32A(dc, "...", 3, &dots);
            while (len && sz.cx + dots.cx > cell.right - cell.left) {
                len = (size_t)(CharPrevA(a, a + len) - a); /* whole DBCS characters */
                a[len] = 0;
                GetTextExtentPoint32A(dc, a, (int)len, &sz);
            }
            char *s = au_alloc(len + 4);
            snprintf(s, len + 4, "%s...", a);
            au_free(a);
            a = s;
            len += 3;
        }
        DrawTextA(dc, a, (int)len, &cell, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (it->type == AU_LIST_ITEM_GROUP) { /* bold, in the same font */
            OffsetRect(&cell, 1, 0);
            DrawTextA(dc, a, (int)len, &cell, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        au_free(a);
    }
    if ((di->itemState & ODS_FOCUS) && active)
        DrawFocusRect(dc, &r);
}

/* The control's question for a cell's text (screen readers, typing to
 * find a row). */
static void answer_text(ListWin *lw, LVITEMA *it)
{
    if (!(it->mask & LVIF_TEXT))
        return;
    const char *s = "";
    if (it->iItem >= 0 && it->iItem < lw->m.n && it->iSubItem >= 0 && it->iSubItem < lw->ncols)
        s = lw->m.items[it->iItem].cols[it->iSubItem];
    char *a = au_win_to_ansi(s);
    snprintf(lw->text, sizeof lw->text, "%s", a);
    au_free(a);
    it->pszText = lw->text;
}

/* ---- Events ---- */

/* The row at the pointer when the message being handled was posted, and
 * the point in the view; -1 for none. Read from the rows' rectangles: the
 * first list views answer LVM_HITTEST only for the first column. */
static int row_at_pointer(ListWin *lw, POINT *pt)
{
    DWORD pos = GetMessagePos();
    pt->x = (short)LOWORD(pos);
    pt->y = (short)HIWORD(pos);
    ScreenToClient(lw->view, pt);
    int top = (int)SendMessageA(lw->view, LVM_GETTOPINDEX, 0, 0);
    int shown = (int)SendMessageA(lw->view, LVM_GETCOUNTPERPAGE, 0, 0) + 1;
    for (int i = top; i < lw->m.n && i <= top + shown; i++) {
        RECT r;
        memset(&r, 0, sizeof r);
        r.left = LVIR_BOUNDS;
        if (SendMessageA(lw->view, LVM_GETITEMRECT, (WPARAM)i, (LPARAM)&r) && pt->y >= r.top && pt->y < r.bottom)
            return i;
    }
    return -1;
}

static void clicked(ListWin *lw, bool twice)
{
    POINT pt;
    int row = row_at_pointer(lw, &pt);
    if (row < 0) {
        sync_view(lw);
        return;
    }
    const AuListItem *it = &lw->m.items[row];
    RECT r;
    memset(&r, 0, sizeof r);
    r.left = LVIR_BOUNDS;
    SendMessageA(lw->view, LVM_GETITEMRECT, (WPARAM)row, (LPARAM)&r);
    if (it->type == AU_LIST_ITEM_FOLDER) {
        RECT b = box_rect(it, r.left, r.top, r.bottom);
        if (pt.x >= b.left - 3 && pt.x < b.right + 3) {
            /* The second click of a pair counts too, so quick clicks open
             * and close it. */
            au_list_toggle(&lw->m, row, now());
            sync_view(lw);
            return;
        }
    }
    if (twice) {
        result(lw, au_list_activate(&lw->m, row, now()));
        return;
    }
    if (lw->m.selected != row)
        au_list_select(&lw->m, row);
    sync_view(lw);
}

static void key(ListWin *lw, WORD vk)
{
    int row = lw->m.selected;
    switch (vk) {
    case VK_DELETE:
    case VK_BACK:
        if (au_list_can(&lw->m, AU_LIST_DELETE))
            result(lw, au_list_run(&lw->m, AU_LIST_DELETE, now()));
        else
            MessageBeep(MB_OK);
        break;
    case VK_LEFT:
    case VK_RIGHT:
        if (row >= 0 && lw->m.items[row].type == AU_LIST_ITEM_FOLDER &&
            lw->m.items[row].expanded == (vk == VK_LEFT)) {
            au_list_toggle(&lw->m, row, now());
            sync_view(lw);
        }
        break;
    default: break;
    }
}

static bool filter(AuTool *t, MSG *m)
{
    ListWin *lw = (ListWin *)t;
    if (m->message == WM_KEYDOWN && m->wParam == VK_RETURN && GetFocus() == lw->view) {
        if (lw->m.selected >= 0)
            result(lw, au_list_activate(&lw->m, lw->m.selected, now()));
        return true;
    }
    return m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST && IsDialogMessageA(t->hwnd, m);
}

static void layout(ListWin *lw)
{
    RECT c;
    GetClientRect(lw->t.hwnd, &c);
    int lh = au_win_line_height(lw->t.hwnd), bh = lh + 10, x = 8, y = c.bottom - bh - 8;
    for (int i = 0; i < lw->nbuttons; i++) {
        char *u = au_win_get_text(lw->buttons[i]), *a = au_win_to_ansi(u);
        int w = au_win_text_width(lw->t.hwnd, a) + 24;
        au_free(a);
        au_free(u);
        MoveWindow(lw->buttons[i], x, y, w, bh, TRUE);
        x += w + 6;
    }
    MoveWindow(lw->view, 0, 0, c.right, y - 8 > 1 ? y - 8 : 1, TRUE);
}

static LRESULT proc(AuTool *t, UINT msg, WPARAM wp, LPARAM lp, bool *done)
{
    ListWin *lw = (ListWin *)t;
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED && lw->view)
            layout(lw);
        return 0;
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = 320;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = 160;
        *done = true;
        return 0;
    case WM_MEASUREITEM:
        if (wp == ID_LIST) {
            int h = au_win_line_height(t->hwnd) + 4;
            ((MEASUREITEMSTRUCT *)lp)->itemHeight = (UINT)(h > ICON + 2 ? h : ICON + 2);
            *done = true;
            return TRUE;
        }
        return 0;
    case WM_DRAWITEM:
        if (wp == ID_LIST) {
            draw_row(lw, (const DRAWITEMSTRUCT *)lp);
            *done = true;
            return TRUE;
        }
        return 0;
    case WM_COMMAND: {
        int i = LOWORD(wp) - ID_BUTTON;
        *done = true;
        if (HIWORD(wp) == BN_CLICKED && i >= 0 && i < lw->nbuttons && !au_win.modal)
            result(lw, au_list_run(&lw->m, lw->actions[i], now()));
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)lp;
        if (!lw->view || nm->hwndFrom != lw->view)
            return 0;
        *done = true;
        if (nm->code == LVN_GETDISPINFOA) {
            answer_text(lw, &((NMLVDISPINFOA *)lp)->item);
            return 0;
        }
        if (lw->syncing || au_win.modal)
            return 0;
        switch (nm->code) {
        case LVN_ITEMCHANGED: {
            const NMLISTVIEW *lv = (const NMLISTVIEW *)lp;
            if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                au_list_select(&lw->m, lv->iItem);
                sync_view(lw); /* a day heading is not selected */
            }
            break;
        }
        case LVN_KEYDOWN: key(lw, ((const NMLVKEYDOWN *)lp)->wVKey); break;
        case NM_CLICK: clicked(lw, false); break;
        case NM_DBLCLK: clicked(lw, true); break;
        case NM_SETFOCUS:
        case NM_KILLFOCUS: InvalidateRect(lw->view, NULL, FALSE); break;
        default: break;
        }
        return 0;
    }
    default: return 0;
    }
}

static void destroyed(AuTool *t)
{
    ListWin *lw = (ListWin *)t;
    g_lists[lw->m.kind] = NULL;
    au_list_free(&lw->m);
    au_free(lw);
}

/* The columns' widths: the first takes what the others leave. */
static void add_columns(ListWin *lw, int width)
{
    static const int wide[AU_LIST_KINDS][AU_LIST_MAX_COLS] = {
        [AU_LIST_BOOKMARKS] = {0, 230, 125},
        [AU_LIST_HISTORY] = {0, 70, 230, 50},
        [AU_LIST_DOWNLOADS] = {0, 170, 130, 115, 65},
        [AU_LIST_COOKIES] = {0, 130, 60, 120, 170},
    };
    const char *const *headings;
    lw->ncols = au_list_columns(lw->m.kind, &headings);
    int rest = width - GetSystemMetrics(SM_CXVSCROLL) - 4;
    for (int i = 1; i < lw->ncols; i++)
        rest -= wide[lw->m.kind][i];
    for (int i = 0; i < lw->ncols; i++) {
        char *a = au_win_to_ansi(headings[i]);
        LVCOLUMNA col;
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
        col.fmt = LVCFMT_LEFT;
        col.cx = i ? wide[lw->m.kind][i] : rest > 160 ? rest : 160;
        col.pszText = a;
        col.iSubItem = i;
        SendMessageA(lw->view, LVM_INSERTCOLUMNA, (WPARAM)i, (LPARAM)&col);
        au_free(a);
    }
}

void au_win_list_show(AuListKind kind)
{
    if ((int)kind < 0 || kind >= AU_LIST_KINDS || !au_win.browser || !au_win.a)
        return;
    if (g_lists[kind]) {
        au_win_tool_show(&g_lists[kind]->t);
        return;
    }
    ListWin *lw = au_calloc(sizeof *lw);
    AuListSources src;
    au_list_sources(&src, au_win.browser, au_app_cookie_jar(au_win.a), au_app_storage(au_win.a));
    AuListHost host = {lw, h_open_url, h_ask_text, h_show_text, h_choose, h_reveal, h_rules_changed};
    au_list_init(&lw->m, kind, &src, &host, now());
    lw->t.proc = proc;
    lw->t.filter = filter;
    lw->t.tick = tick;
    lw->t.destroyed = destroyed;
    int width = kind == AU_LIST_DOWNLOADS || kind == AU_LIST_COOKIES ? 700 : 620;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (width > sw - 20)
        width = sw - 20;
    if (!au_win_tool_create(&lw->t, au_list_title(kind), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, width,
                            sh < 600 ? 300 : 400)) {
        au_list_free(&lw->m);
        au_free(lw);
        return;
    }
    g_lists[kind] = lw;
    lw->view = au_win_control(lw->t.hwnd, WC_LISTVIEWA, NULL,
                              LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_OWNERDRAWFIXED | WS_TABSTOP,
                              WS_EX_CLIENTEDGE, ID_LIST);
    add_columns(lw, width);
    const AuListButton *b;
    int nb = au_list_buttons(kind, &b);
    for (int i = 0; i < nb && i < AU_LIST_ACTIONS; i++) {
        lw->buttons[i] = au_win_control(lw->t.hwnd, "BUTTON", b[i].label, BS_PUSHBUTTON | WS_TABSTOP, 0, ID_BUTTON + i);
        lw->actions[i] = b[i].action;
        lw->nbuttons++;
    }
    layout(lw);
    sync_view(lw);
    lw->t.focus = lw->view;
    au_win_tool_show(&lw->t);
}

void au_win_list_touch(AuListKind kind)
{
    if ((int)kind >= 0 && kind < AU_LIST_KINDS && g_lists[kind])
        au_list_touch(&g_lists[kind]->m);
}
