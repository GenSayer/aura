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
 * found with GetProcAddress and the ops are NULL without them.
 *
 * au_win_stack_ops: stacks switched by a few instructions of our own, on
 * the one thread Win32s has, for workers and page script alike. */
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

/* ---- Stacks (Win32s) ---- */

#if defined(__i386__) && defined(__GNUC__)

/* Win32s has neither threads nor fibers, so its coroutines switch stacks
 * here. A stack's saved state is on it, from the top: the thread block's
 * stack limit, stack base and first exception handler (fs:8, fs:4 and
 * fs:0), edi, esi, ebx, ebp and the address to go on at. */
void au_win_switch_stack(void **save, void *to);
__asm__(".text\n"
        ".globl _au_win_switch_stack\n"
        "_au_win_switch_stack:\n"
        "    movl 4(%esp), %eax\n"
        "    movl 8(%esp), %edx\n"
        "    pushl %ebp\n"
        "    pushl %ebx\n"
        "    pushl %esi\n"
        "    pushl %edi\n"
        "    pushl %fs:0\n"
        "    pushl %fs:4\n"
        "    pushl %fs:8\n"
        "    movl %esp, (%eax)\n"
        "    movl %edx, %esp\n"
        "    popl %fs:8\n"
        "    popl %fs:4\n"
        "    popl %fs:0\n"
        "    popl %edi\n"
        "    popl %esi\n"
        "    popl %ebx\n"
        "    popl %ebp\n"
        "    ret\n");

#define STACK_GUARD ((size_t)64 << 10)

typedef struct StackCoro {
    void *sp;     /* where it goes on */
    void *caller; /* where its resumer goes on */
    char *base;
    bool done;
    void (*entry)(void *arg);
    void *arg;
} StackCoro;

static StackCoro *starting; /* the one resumed last, for stack_main */

static void stack_main(void)
{
    StackCoro *c = starting;
    c->entry(c->arg);
    c->done = true;
    for (;;) /* there is nothing to return to */
        au_win_switch_stack(&c->sp, c->caller);
}

static void *s_create(void *ctx, size_t stack_size, void (*entry)(void *arg), void *arg)
{
    (void)ctx;
    if (stack_size < (size_t)64 << 10)
        stack_size = (size_t)64 << 10;
    if (stack_size > (size_t)64 << 20)
        return NULL;
    stack_size = (stack_size + 0xffff) & ~(size_t)0xffff;
    StackCoro *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    /* The lowest 64 KB stay without memory: running over the end faults
     * and does not write into something else. */
    c->base = VirtualAlloc(NULL, stack_size + STACK_GUARD, MEM_RESERVE, PAGE_READWRITE);
    if (!c->base || !VirtualAlloc(c->base + STACK_GUARD, stack_size, MEM_COMMIT, PAGE_READWRITE)) {
        if (c->base)
            VirtualFree(c->base, 0, MEM_RELEASE);
        free(c);
        return NULL;
    }
    c->entry = entry;
    c->arg = arg;
    char *top = c->base + STACK_GUARD + stack_size;
    DWORD *sp = (DWORD *)(void *)(top - 32); /* 16-byte aligned, as at a call */
    *--sp = 0;                 /* stack_main's return address */
    *--sp = (DWORD)stack_main; /* where the first switch goes */
    for (int i = 0; i < 4; i++)
        *--sp = 0;             /* ebp, ebx, esi, edi */
    *--sp = 0xFFFFFFFF;        /* fs:0: no handler */
    *--sp = (DWORD)top;        /* fs:4 */
    *--sp = (DWORD)(c->base + STACK_GUARD); /* fs:8 */
    c->sp = sp;
    return c;
}

static bool s_resume(void *ctx, void *co)
{
    (void)ctx;
    StackCoro *c = co;
    if (!c->done) {
        starting = c;
        au_win_switch_stack(&c->caller, c->sp);
    }
    return !c->done;
}

static void s_yield(void *ctx, void *co)
{
    (void)ctx;
    StackCoro *c = co;
    au_win_switch_stack(&c->sp, c->caller);
}

static void s_destroy(void *ctx, void *co)
{
    (void)ctx;
    StackCoro *c = co;
    VirtualFree(c->base, 0, MEM_RELEASE);
    free(c);
}

const AuCoroOps *au_win_stack_ops(void)
{
    static const AuCoroOps ops = {NULL, s_create, s_resume, s_yield, s_destroy};
    return &ops;
}

#else

const AuCoroOps *au_win_stack_ops(void)
{
    return NULL;
}

#endif
