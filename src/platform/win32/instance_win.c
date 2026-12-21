/* One Aura for a profile: a second start hands its address to the Aura
 * that runs and ends, so that a link from another program opens there
 * and two programs never write the same profile.
 *
 * The first Aura holds a mutex named after its profile folder, and the
 * title of its message window (main.c) is that folder, so a start with
 * another AURA_PROFILE is an Aura of its own. The address crosses in a
 * WM_COPYDATA message, which every Windows from 95 and NT 3.51 up has. It
 * may come from any program, and at any time (a menu or a dialog may be
 * open), so it is checked, copied and kept here until main.c takes it. */
#include "win32.h"

#include <stdio.h>
#include <string.h>

#define COPY_TAG 0x41755552u /* what our WM_COPYDATA carries */
#define LINK_MAX 65536       /* bytes of an address */
#define QUEUE_MAX 32
#define FIND_MS 10000   /* for the window of an Aura that starts or quits */
#define ANSWER_MS 60000 /* for its answer: the first start indexes the fonts */

static HANDLE mutex;
static char *queue[QUEUE_MAX];
static int nqueue;

/* ---- The command line ---- */

char *au_win_command_url(const char *cmd)
{
    while (*cmd == ' ' || *cmd == '\t')
        cmd++;
    char end = ' ';
    if (*cmd == '"') {
        end = '"';
        cmd++;
    }
    const char *e = strchr(cmd, end);
    size_t n = e ? (size_t)(e - cmd) : strlen(cmd);
    if (!n || n >= LINK_MAX)
        return NULL;
    char *arg = au_strndup(cmd, n), *url, full[MAX_PATH], *name;
    if ((n > 2 && arg[1] == ':' && (arg[2] == '\\' || arg[2] == '/')) || GetFileAttributesA(arg) != 0xFFFFFFFF) {
        /* Whole: the Aura that opens it may be in another folder. */
        DWORD k = GetFullPathNameA(arg, sizeof full, full, &name);
        url = au_win_path_url(k > 0 && k < sizeof full ? full : arg);
    } else {
        url = au_win_from_ansi(arg);
    }
    au_free(arg);
    return url;
}

/* ---- Receiving ---- */

bool au_win_instance_receive(const COPYDATASTRUCT *c)
{
    if (!c || c->dwData != COPY_TAG || c->cbData >= LINK_MAX || (c->cbData && !c->lpData) || nqueue == QUEUE_MAX)
        return false;
    const char *s = c->cbData ? c->lpData : "";
    size_t n = 0;
    while (n < c->cbData && s[n])
        n++;
    while (n && (unsigned char)*s <= ' ')
        s++, n--;
    while (n && (unsigned char)s[n - 1] <= ' ')
        n--;
    queue[nqueue++] = au_strndup(s, n);
    return true;
}

char *au_win_instance_next(void)
{
    if (!nqueue)
        return NULL;
    char *s = queue[0];
    memmove(queue, queue + 1, sizeof queue[0] * (size_t)--nqueue);
    return s;
}

/* ---- Starting ---- */

/* Aura that runs may come to the front: Windows 98 and 2000 and later let
 * a program do that only when the one in front allows it. */
static void allow_front(HWND h)
{
    typedef BOOL(WINAPI * AllowFn)(DWORD);
    AllowFn allow =
        (AllowFn)(void (*)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "AllowSetForegroundWindow");
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (allow && pid)
        allow(pid);
}

AuWinInstance au_win_instance_claim(const char *url)
{
    /* The folder's own spelling may differ in case; a mutex's name holds
     * no backslashes. */
    char key[MAX_PATH], name[48];
    snprintf(key, sizeof key, "%s", au_win_profile_dir());
    CharLowerA(key);
    uint32_t h1 = 2166136261u, h2 = 5381;
    for (const char *p = key; *p; p++) {
        h1 = (h1 ^ (unsigned char)*p) * 16777619u;
        h2 = h2 * 33 + (unsigned char)*p;
    }
    snprintf(name, sizeof name, "AuraProfile-%08lx%08lx", (unsigned long)h1, (unsigned long)h2);

    uint32_t t0 = au_win_ms();
    /* Win32s makes no mutexes, though it says it does. Programs there run
     * one at a time and give way only when they wait, so the window is
     * enough. SendMessageTimeout is missing too. */
    if (au_win.win32s) {
        HWND w = FindWindowA(AU_WIN_MSG_CLASS, au_win_profile_dir());
        if (!w)
            return AU_WIN_INSTANCE_FIRST;
        COPYDATASTRUCT c;
        c.dwData = COPY_TAG;
        c.cbData = url ? (DWORD)strlen(url) : 0;
        c.lpData = c.cbData ? (void *)(uintptr_t)url : NULL;
        return SendMessageA(w, WM_COPYDATA, 0, (LPARAM)&c) ? AU_WIN_INSTANCE_SENT : AU_WIN_INSTANCE_STUCK;
    }
    for (;;) {
        SetLastError(0);
        HANDLE m = CreateMutexA(NULL, FALSE, name);
        DWORD err = GetLastError();
        if (m && err != ERROR_ALREADY_EXISTS) {
            mutex = m;
            return AU_WIN_INSTANCE_FIRST;
        }
        if (m)
            CloseHandle(m);
        else if (err != ERROR_ACCESS_DENIED)
            return AU_WIN_INSTANCE_FIRST; /* no mutexes: start as before */
        HWND w = FindWindowA(AU_WIN_MSG_CLASS, au_win_profile_dir());
        if (w) {
            COPYDATASTRUCT c;
            c.dwData = COPY_TAG;
            c.cbData = url ? (DWORD)strlen(url) : 0;
            c.lpData = c.cbData ? (void *)(uintptr_t)url : NULL;
            DWORD_PTR took = 0;
            allow_front(w);
            bool answered = SendMessageTimeoutA(w, WM_COPYDATA, 0, (LPARAM)&c, SMTO_NORMAL, ANSWER_MS, &took) != 0;
            if (answered && took)
                return AU_WIN_INSTANCE_SENT;
            if (!answered && IsWindow(w))
                return AU_WIN_INSTANCE_STUCK;
            /* It said no, as it is quitting: wait for that. */
        }
        /* It starts and has no window yet, or it quits and will be gone. */
        if (au_win_ms() - t0 >= FIND_MS)
            return AU_WIN_INSTANCE_STUCK;
        Sleep(100);
    }
}

void au_win_instance_release(void)
{
    char *s;
    while ((s = au_win_instance_next()) != NULL)
        au_free(s);
    if (mutex)
        CloseHandle(mutex);
    mutex = NULL;
}
