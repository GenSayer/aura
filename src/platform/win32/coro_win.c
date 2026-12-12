/* Coroutines (core/coro.h, win32.h).
 *
 * au_win_coro_ops: each coroutine is a thread that runs only while the
 * thread that resumed it waits, handed control with two events, as
 * src/platform/posix/coro_posix.c does with a condition variable. Workers
 * use these. CreateThread and events exist on every target.
 *
 * au_win_fiber_ops: fibers on the UI thread, for page script that parks
 * (AuBrowserHost.script_coro) while the window keeps scrolling. NT 3.51
 * SP3 and Windows 98 have fibers; Windows 95 does not, so the calls are
 * found with GetProcAddress and the ops are NULL without them. */
#include "win32.h"

#include <math.h>
#include <stdlib.h>

#ifndef nt_fp_init
#define nt_fp_init() ((void)0) /* nt_crt/include/math.h, for NT on Alpha */
#endif

/* ---- Threads ---- */

typedef struct ThreadCoro {
    HANDLE thread;
    HANDLE run_co, run_main; /* auto-reset: whose turn it is */
    volatile LONG done;
    void (*entry)(void *arg);
    void *arg;
} ThreadCoro;

static DWORD WINAPI coro_thread(LPVOID p)
{
    ThreadCoro *c = p;
    nt_fp_init();
    WaitForSingleObject(c->run_co, INFINITE);
    c->entry(c->arg);
    c->done = 1;
    SetEvent(c->run_main);
    return 0;
}

static void *t_create(void *ctx, size_t stack_size, void (*entry)(void *arg), void *arg)
{
    (void)ctx;
    ThreadCoro *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->entry = entry;
    c->arg = arg;
    c->run_co = CreateEventA(NULL, FALSE, FALSE, NULL);
    c->run_main = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (stack_size < (size_t)64 << 10)
        stack_size = (size_t)64 << 10;
    stack_size = (stack_size + 0xffff) & ~(size_t)0xffff;
    DWORD id;
    if (c->run_co && c->run_main)
        c->thread = CreateThread(NULL, (DWORD)stack_size, coro_thread, c, 0, &id);
    if (!c->thread) {
        if (c->run_co)
            CloseHandle(c->run_co);
        if (c->run_main)
            CloseHandle(c->run_main);
        free(c);
        return NULL;
    }
    return c;
}

static bool t_resume(void *ctx, void *co)
{
    (void)ctx;
    ThreadCoro *c = co;
    if (!c->done) {
        SetEvent(c->run_co);
        WaitForSingleObject(c->run_main, INFINITE);
    }
    return !c->done;
}

static void t_yield(void *ctx, void *co)
{
    (void)ctx;
    ThreadCoro *c = co;
    SetEvent(c->run_main);
    WaitForSingleObject(c->run_co, INFINITE);
}

static void t_destroy(void *ctx, void *co)
{
    (void)ctx;
    ThreadCoro *c = co;
    WaitForSingleObject(c->thread, INFINITE);
    CloseHandle(c->thread);
    CloseHandle(c->run_co);
    CloseHandle(c->run_main);
    free(c);
}

const AuCoroOps *au_win_coro_ops(void)
{
    static const AuCoroOps ops = {NULL, t_create, t_resume, t_yield, t_destroy};
    return &ops;
}

/* ---- Fibers ---- */

typedef LPVOID(WINAPI *ConvertThreadToFiberFn)(LPVOID);
typedef LPVOID(WINAPI *CreateFiberFn)(SIZE_T, LPFIBER_START_ROUTINE, LPVOID);
typedef VOID(WINAPI *SwitchToFiberFn)(LPVOID);
typedef VOID(WINAPI *DeleteFiberFn)(LPVOID);

static struct {
    ConvertThreadToFiberFn convert;
    CreateFiberFn create;
    SwitchToFiberFn sw;
    DeleteFiberFn del;
    LPVOID main_fiber; /* the UI thread as a fiber */
    LPVOID current;    /* the running one: GetCurrentFiber is an intrinsic,
                        * which Clang for Alpha lacks */
} F;

typedef struct FiberCoro {
    LPVOID fiber;
    LPVOID caller;
    bool done;
    void (*entry)(void *arg);
    void *arg;
} FiberCoro;

static VOID CALLBACK fiber_main(LPVOID p)
{
    FiberCoro *c = p;
    nt_fp_init();
    c->entry(c->arg);
    c->done = true;
    /* A fiber's procedure must never return: hand control back for good. */
    for (;;)
        F.sw(c->caller);
}

static void *f_create(void *ctx, size_t stack_size, void (*entry)(void *arg), void *arg)
{
    (void)ctx;
    if (!F.main_fiber) {
        F.main_fiber = F.current = F.convert(NULL);
        if (!F.main_fiber)
            return NULL;
    }
    FiberCoro *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->entry = entry;
    c->arg = arg;
    if (stack_size < (size_t)64 << 10)
        stack_size = (size_t)64 << 10;
    c->fiber = F.create(stack_size, fiber_main, c);
    if (!c->fiber) {
        free(c);
        return NULL;
    }
    return c;
}

static bool f_resume(void *ctx, void *co)
{
    (void)ctx;
    FiberCoro *c = co;
    if (!c->done) {
        c->caller = F.current;
        F.current = c->fiber;
        F.sw(c->fiber);
        F.current = c->caller;
    }
    return !c->done;
}

static void f_yield(void *ctx, void *co)
{
    (void)ctx;
    FiberCoro *c = co;
    F.sw(c->caller);
}

static void f_destroy(void *ctx, void *co)
{
    (void)ctx;
    FiberCoro *c = co;
    F.del(c->fiber);
    free(c);
}

const AuCoroOps *au_win_fiber_ops(void)
{
    static const AuCoroOps ops = {NULL, f_create, f_resume, f_yield, f_destroy};
    static int have = -1;
    if (have < 0) {
        HMODULE k = GetModuleHandleA("kernel32.dll");
        F.convert = (ConvertThreadToFiberFn)(void (*)(void))GetProcAddress(k, "ConvertThreadToFiber");
        F.create = (CreateFiberFn)(void (*)(void))GetProcAddress(k, "CreateFiber");
        F.sw = (SwitchToFiberFn)(void (*)(void))GetProcAddress(k, "SwitchToFiber");
        F.del = (DeleteFiberFn)(void (*)(void))GetProcAddress(k, "DeleteFiber");
        have = F.convert && F.create && F.sw && F.del;
    }
    return have ? &ops : NULL;
}
