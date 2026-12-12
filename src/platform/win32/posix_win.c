/* The services of src/platform/posix/posix.h over the Win32 services of
 * this folder, so that aura-host and the tests (src/platform/host,
 * tests/) build and run on Windows unchanged (docs/win32.md, "To test").
 * Only the host build on Windows links this file; Aura.exe uses the
 * au_win_* calls directly.
 *
 * The network's socket and DNS messages go to a hidden window this file
 * makes; au_posix_net_wait waits for messages with
 * MsgWaitForMultipleObjects and dispatches them. The descriptor list of
 * au_posix_net_watch is for a POSIX main loop and is not provided. */
#include "win32.h"

#include "platform/posix/posix.h"

#include <stdio.h>
#include <string.h>

/* main.c is not linked into the host tool: nothing to kick there. */
void au_win_kick(void)
{
}

/* ---- Clocks ---- */

uint32_t au_posix_ms(void)
{
    return au_win_ms();
}

uint32_t au_posix_us(void)
{
    return au_win_us();
}

int64_t au_posix_wall_time(void)
{
    return au_win_wall_time();
}

int32_t au_posix_utc_offset(void)
{
    return au_win_utc_offset();
}

/* ---- Entropy ---- */

bool au_posix_entropy(void *buf, size_t len)
{
    return au_win_entropy(buf, len);
}

/* ---- Files ---- */

char *au_posix_read_file(const char *path, size_t *len)
{
    char *data;
    size_t n;
    if (!au_platform_read_file(path, &data, &n))
        return NULL;
    if (len)
        *len = n;
    return data;
}

bool au_posix_write_file(const char *path, const void *data, size_t len)
{
    return au_win_write_file(path, data, len);
}

bool au_posix_make_dirs(const char *path)
{
    return au_win_make_dirs(path);
}

/* files_win.c keeps one profile folder: the last one set here. */
bool au_posix_files_init(AuPosixFiles *f, const char *root)
{
    AuAppPort port;
    if (strlen(root) >= sizeof f->root)
        return false;
    snprintf(f->root, sizeof f->root, "%s", root);
    return au_win_files_port(f->root, &port);
}

void au_posix_app_port(AuPosixFiles *f, AuAppPort *out)
{
    au_win_files_port(f->root, out);
}

void au_posix_app_files(AuPosixFiles *f, AuAppFiles *out)
{
    AuAppPort port;
    au_win_files_port(f->root, &port);
    *out = port.files;
}

/* ---- Network ---- */

struct AuPosixNet {
    const AuNetOps *ops;
};

static LRESULT CALLBACK net_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == AU_WM_SOCKET || msg == AU_WM_DNS) {
        au_win_net_event(msg, wp, lp);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

AuPosixNet *au_posix_net_new(void)
{
    static bool registered;
    HINSTANCE inst = GetModuleHandleA(NULL);
    if (!registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = net_proc;
        wc.hInstance = inst;
        wc.lpszClassName = "AuraHostNet";
        if (!RegisterClassA(&wc))
            return NULL;
        registered = true;
    }
    if (!au_win.msg_hwnd)
        au_win.msg_hwnd = CreateWindowA("AuraHostNet", "", 0, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!au_win.msg_hwnd)
        return NULL;
    AuPosixNet *n = au_alloc(sizeof *n);
    n->ops = au_win_net_ops_start();
    return n;
}

void au_posix_net_free(AuPosixNet *n)
{
    if (!n)
        return;
    au_win_net_ops_stop();
    au_free(n);
}

const AuNetOps *au_posix_net_ops(AuPosixNet *n)
{
    return n->ops;
}

void au_posix_net_ready(AuPosixNet *n)
{
    MSG m;
    (void)n;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

void au_posix_net_wait(AuPosixNet *n, int ms)
{
    MSG m;
    if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE))
        MsgWaitForMultipleObjects(0, NULL, FALSE, ms < 0 ? INFINITE : (DWORD)ms, QS_ALLINPUT);
    au_posix_net_ready(n);
}

/* ---- Coroutines ---- */

const AuCoroOps *au_posix_coro_ops(void)
{
    return au_win_coro_ops();
}

const AuCoroOps *au_posix_ucoro_ops(void)
{
    return au_win_fiber_ops();
}
