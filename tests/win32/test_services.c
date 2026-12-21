/* The Win32 services (src/platform/win32). With --old, every call that
 * the services look up with GetProcAddress is missing, as on Windows 95
 * retail: files are replaced without MoveFileEx, entropy comes from the
 * pool alone, there are no fibers and the profile is beside the program.
 *
 * The files with such lookups are included here, so that GetProcAddress
 * can be replaced and their static state looked at; the rest (sockets,
 * downloads) comes from the aura_posix library. Each run works in a new
 * folder under %TEMP%, which it removes. */
#include "win32.h"

#include <winsock.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "platform/posix/posix.h"

static bool old_windows;

static FARPROC test_proc(HMODULE m, LPCSTR name)
{
    return old_windows ? NULL : GetProcAddress(m, name);
}
#define GetProcAddress test_proc
#include "coro_win.c"
#include "clock_win.c"
#include "entropy_win.c"
#include "files_win.c"
#include "instance_win.c"
#include "defbrowser_win.c"
#include "external_win.c"
#include "fonts_win.c"
#undef GetProcAddress

/* window.c is not linked: there is no window to present to. */
AuWin *au_win_front(void)
{
    return NULL;
}

static int failures;
#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);  \
            failures++;                                                   \
        }                                                                 \
    } while (0)

static char root[MAX_PATH]; /* this run's folder */

/* Removes dir and what it holds: folders at most 4 deep, all made here. */
static void remove_tree(const char *dir, int depth)
{
    char path[MAX_PATH * 2];
    WIN32_FIND_DATAA fd;
    snprintf(path, sizeof path, "%s\\*", dir);
    HANDLE h = FindFirstFileA(path, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
                continue;
            snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                DeleteFileA(path);
            else if (depth < 4)
                remove_tree(path, depth + 1);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

static bool make_root(void)
{
    DWORD n = GetTempPathA(sizeof root, root);
    if (n == 0 || n >= sizeof root - 100)
        return false; /* the paths below must fit in MAX_PATH too */
    snprintf(root + n, sizeof root - n, "aura-win32-test-%lu", (unsigned long)GetCurrentProcessId());
    return CreateDirectoryA(root, NULL) != 0;
}

/* ---- Clocks ---- */

static void test_clocks(void)
{
    uint32_t ms = au_win_ms(), us = au_win_us();
    Sleep(60);
    uint32_t dms = au_win_ms() - ms, dus = au_win_us() - us;
    /* GetTickCount steps by up to 16 ms; a busy machine may sleep long. */
    CHECK(dms >= 30 && dms < 30000);
    CHECK(dus >= 50000 && dus < 30000000);
    uint32_t last = au_win_us();
    for (int i = 0; i < 1000; i++) {
        uint32_t t = au_win_us();
        CHECK((int32_t)(t - last) >= 0);
        last = t;
    }
    int64_t wall = au_win_wall_time(), lib = (int64_t)time(NULL);
    CHECK(wall - lib >= -2 && wall - lib <= 2);
    int64_t wms = c_wall_ms(NULL);
    CHECK(wms / 1000 - wall >= -1 && wms / 1000 - wall <= 2);

    /* The zone, against the C library's (from Windows, not from $TZ). */
    _putenv("TZ=");
    _tzset();
    time_t now = time(NULL);
    struct tm lt = *localtime(&now), ut = *gmtime(&now);
    long day = lt.tm_year != ut.tm_year ? (lt.tm_year > ut.tm_year ? 1 : -1) : lt.tm_yday - ut.tm_yday;
    long want = day * 86400 + (lt.tm_hour - ut.tm_hour) * 3600L + (lt.tm_min - ut.tm_min) * 60L;
    CHECK(au_win_utc_offset() == want);
}

/* ---- Text and paths ---- */

static void test_text(void)
{
    static const char *const same[] = {"", "plain", "caf\xC3\xA9", "\xE2\x8C\x98 \xF0\x9F\x98\x80 z"};
    for (size_t i = 0; i < sizeof same / sizeof same[0]; i++) {
        WCHAR *w = au_win_utf8_to_wide(same[i]);
        char *u = au_win_wide_to_utf8(w);
        CHECK(!strcmp(u, same[i]));
        au_free(w);
        au_free(u);
    }
    WCHAR *w = au_win_utf8_to_wide("\xF0\x9F\x98\x80");
    CHECK(w[0] == 0xD83D && w[1] == 0xDE00 && w[2] == 0);
    au_free(w);
    /* Malformed and cut-off UTF-8, and lone surrogates, become U+FFFD. */
    static const char *const bad[] = {"\xFF", "\xC3", "\xE2\x8C", "\xF0\x9F\x98"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        w = au_win_utf8_to_wide(bad[i]);
        CHECK(w[0] == 0xFFFD);
        CHECK(wcslen(w) <= strlen(bad[i]));
        au_free(w);
    }
    static const WCHAR lone[] = {0xD800, 'a', 0xDC00, 0xDBFF, 0};
    char *u = au_win_wide_to_utf8(lone);
    CHECK(!strcmp(u, "\xEF\xBF\xBD" "a" "\xEF\xBF\xBD" "\xEF\xBF\xBD"));
    au_free(u);
    CHECK(au_win_to_ansi(NULL) == NULL && au_win_from_ansi(NULL) == NULL);
    char *a = au_win_to_ansi("C:\\dir\\a b.txt");
    u = au_win_from_ansi(a);
    CHECK(!strcmp(u, "C:\\dir\\a b.txt"));
    au_free(a);
    au_free(u);

    char *url = au_win_path_url("C:\\a b\\c#1.html");
    CHECK(!strncmp(url, "file:///C", 9) && strstr(url, "/a%20b/c%231.html"));
    char *path = au_win_url_path(url);
    CHECK(path && !strcmp(path, "C:\\a b\\c#1.html"));
    au_free(path);
    au_free(url);
    path = au_win_url_path("file:///D:/x/y.txt?q#f");
    CHECK(path && !strcmp(path, "D:\\x\\y.txt"));
    au_free(path);
    CHECK(au_win_url_path("http://example.com/") == NULL);
}

/* ---- Files ---- */

static bool file_is(const char *path, const void *want, size_t want_len)
{
    char *data;
    size_t len;
    if (!au_platform_read_file(path, &data, &len))
        return false;
    bool ok = len == want_len && !memcmp(data, want, len) && data[len] == 0;
    au_free(data);
    return ok;
}

typedef struct Listing {
    int n;
    bool one, other;
    uint32_t mtime;
} Listing;

static void list_one(void *ctx, const char *name, size_t size, uint32_t mtime)
{
    Listing *l = ctx;
    l->n++;
    l->one = l->one || (!strcmp(name, "one") && size == 3);
    l->other = l->other || (strcmp(name, "one") != 0 && strcmp(name, "two") != 0);
    l->mtime = mtime;
}

typedef struct LongList {
    int n;
    bool c, s, other;
} LongList;

static void list_long(void *ctx, const char *name, size_t size, uint32_t mtime)
{
    LongList *l = ctx;
    (void)mtime;
    l->n++;
    if (!strcmp(name, "c0123456789abcdef") && size == 4)
        l->c = true;
    else if (!strcmp(name, "0123456789abcdef0123456789abcd") && size == 1)
        l->s = true;
    else
        l->other = true;
}

static void test_files(void)
{
    char path[MAX_PATH * 2], tmp[MAX_PATH * 2 + 8];
    char *data;
    size_t len;

    snprintf(path, sizeof path, "%s\\deep\\er/est", root);
    CHECK(au_win_make_dirs(path) && is_dir(path));
    CHECK(au_win_make_dirs(path)); /* again */
    CHECK(!au_win_make_dirs(""));

    snprintf(path, sizeof path, "%s\\f.bin", root);
    CHECK(!au_platform_read_file(path, &data, &len));
    CHECK(!au_platform_read_file(root, &data, &len)); /* a folder */
    CHECK(!au_win_make_dirs("C:\\aura<>|\\x"));
    /* Bytes a text-mode file would change. */
    static const char bytes[] = "a\r\nb\nc\x1a" "d\0e";
    CHECK(au_win_write_file(path, bytes, sizeof bytes));
    CHECK(file_is(path, bytes, sizeof bytes));
    CHECK(au_win_write_file(path, "new", 3)); /* replaces */
    CHECK(file_is(path, "new", 3));
    CHECK(au_win_write_file(path, "", 0));
    CHECK(file_is(path, "", 0));
    size_t big = 300000;
    char *b = au_alloc(big);
    for (size_t i = 0; i < big; i++)
        b[i] = (char)(i * 7 >> 3);
    CHECK(au_win_write_file(path, b, big) && file_is(path, b, big));
    /* No temporary file stays, and a file in use is not lost. */
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK(!is_file(tmp));
    snprintf(tmp, sizeof tmp, "%s.old", path);
    CHECK(!is_file(tmp));
    HANDLE held = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(!au_win_write_file(path, "x", 1));
    CloseHandle(held);
    CHECK(file_is(path, b, big));
    au_free(b);
    /* The path of a file: URL. */
    CHECK(au_win_write_file(path, "url", 3));
    snprintf(tmp, sizeof tmp, "/%s", path);
    CHECK(file_is(tmp, "url", 3));

    /* The application's files, over a profile folder. */
    AuAppPort port;
    snprintf(path, sizeof path, "%s\\profile", root);
    _putenv_s("AURA_PROFILE", path);
    CHECK(au_win_files_init(&port) && !strcmp(au_win_profile_dir(), path) && is_dir(path));
    AuAppFiles *f = &port.files;
    AuBuf out;
    au_buf_init(&out);
    CHECK(!f->exists(f->ctx, NULL, "prefs") && !f->read(f->ctx, NULL, "prefs", &out, 100));
    CHECK(f->write(f->ctx, NULL, "prefs", "12345", 5) && f->exists(f->ctx, NULL, "prefs"));
    au_buf_append(&out, ">", 1);
    CHECK(!f->read(f->ctx, NULL, "prefs", &out, 5) && out.len == 1); /* max bytes or larger */
    CHECK(f->read(f->ctx, NULL, "prefs", &out, 6) && out.len == 6 && !memcmp(out.data, ">12345", 6));
    au_buf_free(&out);
    CHECK(!f->write(f->ctx, "Cache", "one", "abc", 3)); /* no folder yet */
    CHECK(f->make_folder(f->ctx, "Cache") && f->make_folder(f->ctx, "Cache"));
    CHECK(f->write(f->ctx, "Cache", "one", "abc", 3) && f->write(f->ctx, "Cache", "two", "", 0));
    CHECK(!f->read(f->ctx, NULL, "Cache", &out, 100)); /* a folder is not a file */
    snprintf(path, sizeof path, "%s\\profile\\Cache\\three.tmp", root);
    FILE *left = fopen(path, "wb"); /* an interrupted write */
    CHECK(left);
    if (left)
        fclose(left);
    Listing l = {0, false, false, 0};
    f->list(f->ctx, "Cache", list_one, &l);
    CHECK(l.n == 2 && l.one && !l.other && !is_file(path));
    CHECK((int64_t)l.mtime - au_win_wall_time() > -120 && (int64_t)l.mtime - au_win_wall_time() < 120);
    CHECK(f->rename(f->ctx, "Cache", "one", "two")); /* over an old file */
    CHECK(!f->exists(f->ctx, "Cache", "one"));
    snprintf(path, sizeof path, "%s\\profile\\Cache\\two", root);
    CHECK(file_is(path, "abc", 3));
    CHECK(!f->rename(f->ctx, "Cache", "none", "two") && file_is(path, "abc", 3));
    f->remove(f->ctx, "Cache", "two");
    CHECK(!f->exists(f->ctx, "Cache", "two"));
    CHECK(port.wall_time(port.ctx) - au_win_wall_time() <= 1 && port.utc_offset(port.ctx) == au_win_utc_offset());

    /* Win32s: 8.3 names on disk, the long ones in a listing. */
    au_win.win32s = true;
    snprintf(path, sizeof path, "%s\\profile32s", root);
    CHECK(au_win_files_port(path, &port));
    static const char cname[] = "c0123456789abcdef", sname[] = "0123456789abcdef0123456789abcd";
    CHECK(f->make_folder(f->ctx, "Script Cache") && f->write(f->ctx, "Script Cache", cname, "abc", 3));
    CHECK(f->write(f->ctx, "Script Cache", "Index", "i", 1) && f->write(f->ctx, "Script Cache", cname, "abcd", 4));
    CHECK(f->rename(f->ctx, "Script Cache", "Index", sname));
    CHECK(f->write(f->ctx, NULL, "Aura Preferences", "p", 1) && f->exists(f->ctx, NULL, "Aura Preferences"));
    char dos_folder[AU_DOS_NAME_MAX], dos_file[AU_DOS_NAME_MAX];
    au_dos_name("Script Cache", dos_folder);
    au_dos_name(cname, dos_file);
    snprintf(tmp, sizeof tmp, "%s\\%s\\%s", path, dos_folder, dos_file);
    CHECK(file_is(tmp, "abcd", 4));
    snprintf(tmp, sizeof tmp, "%s\\%s\\~AURA.TMP", path, dos_folder);
    CHECK(!is_file(tmp));
    LongList ll = {0};
    f->list(f->ctx, "Script Cache", list_long, &ll);
    CHECK(ll.n == 2 && ll.c && ll.s && !ll.other);
    /* A made name nobody knows is of no use and goes; another stays. */
    snprintf(tmp, sizeof tmp, "%s\\%s\\ZZ~12345", path, dos_folder);
    CHECK(au_win_write_file(tmp, "x", 1));
    memset(&ll, 0, sizeof ll);
    f->list(f->ctx, "Script Cache", list_long, &ll);
    CHECK(ll.n == 2 && !ll.other && !is_file(tmp));
    /* The names file is read again by a new run. */
    snprintf(tmp, sizeof tmp, "%s\\%s\\%s", path, dos_folder, AU_DOS_NAMES_FILE);
    CHECK(!is_file(tmp)); /* saved together, later */
    au_win_names_flush(false);
    CHECK(!is_file(tmp));
    au_win_names_flush(true);
    CHECK(is_file(tmp));
    for (int i = 0; i < n_names; i++)
        au_dos_names_free(&names[i].t);
    n_names = 0;
    memset(&ll, 0, sizeof ll);
    f->list(f->ctx, "Script Cache", list_long, &ll);
    CHECK(ll.n == 2 && ll.c && ll.s && !ll.other);
    char saved[32] = "Annual Report 2026.pdf";
    au_win_short_suggestion(saved, sizeof saved);
    CHECK(!strcmp(saved, "ANNUAL~1.PDF"));
    au_win.win32s = false;

    if (old_windows) {
        /* No SHGetSpecialFolderPath: the profile is beside the program. */
        _putenv("AURA_PROFILE=");
        snprintf(au_win.exe_dir, sizeof au_win.exe_dir, "%s", root);
        snprintf(path, sizeof path, "%s\\Profile", root);
        CHECK(au_win_files_init(&port) && !strcmp(au_win_profile_dir(), path));
    }

    _putenv_s("AURA_ASSETS", TEST_ASSETS);
    au_win_find_assets();
    CHECK(au_win.exe_dir[0]);
    CHECK(au_win_asset_path("fonts/fonts.idx", path, sizeof path) && is_file(path));
    CHECK(!au_win_asset_path("fonts/fonts.idx", path, 8));
}

/* ---- Entropy ---- */

static bool seed_file(uint8_t out[41])
{
    char path[MAX_PATH * 2], *data;
    size_t len;
    snprintf(path, sizeof path, "%s\\%s", au_win_profile_dir(), AU_APP_FILE_RANDOM_SEED);
    if (!au_platform_read_file(path, &data, &len))
        return false;
    bool ok = len == 41 && !memcmp(data, kSeedMagic, 8);
    if (ok)
        memcpy(out, data, 41);
    au_free(data);
    return ok;
}

static void test_entropy(void)
{
    static const uint8_t zero[64];
    uint8_t a[64], b[64], s1[41], s2[41];
    au_win_entropy_start();
    CHECK(seed_file(s1)); /* written at once */
    if (old_windows) {
        /* The pool alone: nothing before it holds 128 bits, then input
         * fills it. The start-up run gives at most 32. */
        CHECK(au_win_entropy_bits() <= 32 && s1[40] == 0);
        memset(a, 1, sizeof a);
        CHECK(!au_win_entropy(a, sizeof a) && !memcmp(a, zero, sizeof a));
        au_win_entropy_event(WM_MOUSEMOVE, 0, MAKELPARAM(5, 5));
        unsigned bits = au_win_entropy_bits();
        for (int i = 0; i < 300; i++) /* the mouse at rest is worth nothing */
            au_win_entropy_event(WM_MOUSEMOVE, 0, MAKELPARAM(5, 5));
        CHECK(au_win_entropy_bits() == bits && !au_win_entropy(a, sizeof a));
        for (int i = 0; i < 300; i++)
            au_win_entropy_event(WM_MOUSEMOVE, 0, MAKELPARAM(i, i * 3));
        CHECK(au_win_entropy_bits() >= 128 && au_win_entropy_bits() <= 256);
        CHECK(seed_file(s2) && s2[40] == 1); /* saved when it filled */
        CHECK(strstr(au_win_entropy_source(), "the pool") == au_win_entropy_source());
    } else {
        CHECK(au_win_entropy_bits() == 256 && E.rtl);
    }
    CHECK(au_win_entropy(a, sizeof a) && au_win_entropy(b, sizeof b));
    CHECK(memcmp(a, b, sizeof a) && memcmp(a, zero, sizeof a) && memcmp(a, a + 32, 32));
    size_t n = 100001;
    uint8_t *big = au_alloc(n + 1);
    big[n] = 0x5A;
    CHECK(au_win_entropy(big, n) && big[n] == 0x5A);
    unsigned count[256] = {0};
    for (size_t i = 0; i < n; i++)
        count[big[i]]++;
    for (int i = 0; i < 256; i++) /* 391 expected, deviation 20 */
        CHECK(count[i] > 191 && count[i] < 591);
    au_free(big);
    CHECK(seed_file(s1));
    au_win_entropy_stop();
    CHECK(seed_file(s2) && memcmp(s1 + 8, s2 + 8, 32)); /* a seed is never used twice */
}

/* ---- Coroutines ---- */

static const AuCoroOps *co_ops;
static char co_trace[64];
static int co_len;

static void co_note(char c)
{
    if (co_len < (int)sizeof co_trace - 1)
        co_trace[co_len++] = c;
}

typedef struct CoTask {
    void *co;
    char name;
    int turns;
    size_t stack;
    unsigned sum;
} CoTask;

static void co_entry(void *arg)
{
    CoTask *t = arg;
    unsigned local = 0;
    for (int i = 0; i < t->turns; i++) {
        co_note(t->name);
        local += (unsigned)i + 1;
        co_ops->yield(co_ops->ctx, t->co);
    }
    t->sum = local;
}

/* Touches most of the stack it was promised, page by page. */
static void co_deep(void *arg)
{
    CoTask *t = arg;
    volatile char block[4000];
    block[0] = (char)t->stack;
    block[sizeof block - 1] = 1;
    if (t->stack > 5000) {
        t->stack -= 5000;
        co_deep(t);
    } else {
        co_ops->yield(co_ops->ctx, t->co);
    }
    t->sum += (unsigned)block[sizeof block - 1];
}

static void co_outer(void *arg)
{
    CoTask *t = arg, in = {NULL, 'i', 2, 0, 0};
    in.co = co_ops->create(co_ops->ctx, 0, co_entry, &in);
    CHECK(in.co);
    co_note('o');
    CHECK(co_ops->resume(co_ops->ctx, in.co));
    co_ops->yield(co_ops->ctx, t->co);
    co_note('o');
    CHECK(co_ops->resume(co_ops->ctx, in.co));
    CHECK(!co_ops->resume(co_ops->ctx, in.co));
    co_ops->destroy(co_ops->ctx, in.co);
    t->sum = in.sum;
}

static void test_coro(const AuCoroOps *ops)
{
    co_ops = ops;
    co_len = 0;
    memset(co_trace, 0, sizeof co_trace);
    CoTask a = {NULL, 'a', 3, 0, 0}, b = {NULL, 'b', 2, 0, 0};
    a.co = ops->create(ops->ctx, 100000, co_entry, &a);
    b.co = ops->create(ops->ctx, 100000, co_entry, &b);
    CHECK(a.co && b.co);
    if (!a.co || !b.co)
        return;
    CHECK(co_len == 0); /* runs only when resumed */
    bool more_a = true, more_b = true;
    while (more_a || more_b) {
        more_a = more_a && ops->resume(ops->ctx, a.co);
        co_note('.');
        more_b = more_b && ops->resume(ops->ctx, b.co);
    }
    CHECK(!strcmp(co_trace, "a.ba.ba.."));
    CHECK(a.sum == 6 && b.sum == 3);
    CHECK(!ops->resume(ops->ctx, a.co)); /* ended: still false */
    ops->destroy(ops->ctx, a.co);
    ops->destroy(ops->ctx, b.co);

    CoTask d = {NULL, 'd', 0, 900000, 0};
    d.co = ops->create(ops->ctx, (size_t)1 << 20, co_deep, &d);
    CHECK(d.co && ops->resume(ops->ctx, d.co) && !ops->resume(ops->ctx, d.co));
    CHECK(d.sum == 180);
    ops->destroy(ops->ctx, d.co);

    /* One coroutine resumes another. */
    co_len = 0;
    memset(co_trace, 0, sizeof co_trace);
    CoTask o = {NULL, 'o', 0, 0, 0};
    o.co = ops->create(ops->ctx, 100000, co_outer, &o);
    CHECK(o.co && ops->resume(ops->ctx, o.co));
    CHECK(!strcmp(co_trace, "oi"));
    CHECK(!ops->resume(ops->ctx, o.co) && o.sum == 3 && !strcmp(co_trace, "oioi"));
    ops->destroy(ops->ctx, o.co);

    for (int i = 0; i < 200; i++) {
        CoTask t = {NULL, 'x', 1, 0, 0};
        t.co = ops->create(ops->ctx, 65536, co_entry, &t);
        CHECK(t.co && ops->resume(ops->ctx, t.co) && !ops->resume(ops->ctx, t.co) && t.sum == 1);
        ops->destroy(ops->ctx, t.co);
    }
}

/* ---- Sockets and DNS ---- */

static int wait_resolve(AuPosixNet *n, const AuNetOps *o, const char *host, AuNetAddr *addr)
{
    uint32_t r = o->resolve_start(o->ctx, host);
    if (!r)
        return -1;
    int st;
    uint32_t t0 = au_win_ms();
    while ((st = o->resolve_poll(o->ctx, r, addr)) == 0 && au_win_ms() - t0 < 20000)
        au_posix_net_wait(n, 50);
    o->resolve_cancel(o->ctx, r);
    return st;
}

static int wait_connect(AuPosixNet *n, const AuNetOps *o, uint32_t s)
{
    int st;
    uint32_t t0 = au_win_ms();
    while ((st = o->connect_poll(o->ctx, s)) == 0 && au_win_ms() - t0 < 20000)
        au_posix_net_wait(n, 50);
    return st;
}

static long wait_recv(AuPosixNet *n, const AuNetOps *o, uint32_t s, void *buf, size_t cap)
{
    long got;
    uint32_t t0 = au_win_ms();
    while ((got = o->recv(o->ctx, s, buf, cap)) == AU_NETIO_WOULD_BLOCK && au_win_ms() - t0 < 20000)
        au_posix_net_wait(n, 50);
    return got;
}

/* A listening socket on a free loopback port. */
static SOCKET listener(uint16_t *port)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    int len = sizeof sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s == INVALID_SOCKET || bind(s, (struct sockaddr *)&sa, sizeof sa) || listen(s, 5) ||
        getsockname(s, (struct sockaddr *)&sa, &len)) {
        CHECK(!"a loopback listener");
        return INVALID_SOCKET;
    }
    *port = ntohs(sa.sin_port);
    return s;
}

static void test_net(void)
{
    static const uint8_t loop[4] = {127, 0, 0, 1};
    AuPosixNet *n = au_posix_net_new();
    CHECK(n);
    if (!n)
        return;
    const AuNetOps *o = au_posix_net_ops(n);

    AuNetAddr addr;
    memset(&addr, 0, sizeof addr);
    CHECK(wait_resolve(n, o, "127.0.0.1", &addr) == 1 && addr.family == 4 && !memcmp(addr.addr, loop, 4));
    memset(&addr, 0, sizeof addr);
    CHECK(wait_resolve(n, o, "localhost", &addr) == 1 && addr.family == 4 && addr.addr[0] == 127);
    char longname[300];
    memset(longname, 'a', sizeof longname);
    longname[sizeof longname - 1] = 0;
    CHECK(o->resolve_start(o->ctx, longname) == 0);
    CHECK(wait_resolve(n, o, "bad..name", &addr) == -1);
    CHECK(o->resolve_poll(o->ctx, 0, &addr) == -1 && o->resolve_poll(o->ctx, 9999, &addr) == -1);
    /* Lookups cancelled while pending: the late answers reach nobody, and
     * the slots are free again. */
    for (int i = 0; i < 200; i++) {
        uint32_t r = o->resolve_start(o->ctx, "localhost");
        CHECK(r);
        o->resolve_cancel(o->ctx, r);
    }
    au_posix_net_wait(n, 50);
    CHECK(wait_resolve(n, o, "localhost", &addr) == 1);

    addr.family = 4;
    memcpy(addr.addr, loop, 4);
    uint16_t port = 0;
    SOCKET ls = listener(&port);
    uint32_t s = o->connect(o->ctx, &addr, port);
    CHECK(s && wait_connect(n, o, s) == 1 && au_win_net_open_sockets() == 1);
    SOCKET peer = accept(ls, NULL, NULL);
    CHECK(peer != INVALID_SOCKET);
    char buf[256];
    CHECK(o->recv(o->ctx, s, buf, sizeof buf) == AU_NETIO_WOULD_BLOCK);
    CHECK(o->send(o->ctx, s, "ping", 4) == 4);
    CHECK(recv(peer, buf, sizeof buf, 0) == 4 && !memcmp(buf, "ping", 4));
    CHECK(send(peer, "pong!", 5, 0) == 5);
    CHECK(wait_recv(n, o, s, buf, sizeof buf) == 5 && !memcmp(buf, "pong!", 5));

    /* A peer that does not read: send comes to "would block", and what
     * was accepted arrives whole and in order. */
    size_t sent = 0, got = 0;
    bool blocked = false, order = true;
    char *block = au_alloc(32768), *in = au_alloc(32768);
    while (sent < ((size_t)64 << 20)) {
        for (size_t i = 0; i < 32768; i++)
            block[i] = (char)((sent + i) % 251);
        long k = o->send(o->ctx, s, block, 32768);
        if (k <= 0) {
            blocked = k == 0;
            break;
        }
        sent += (size_t)k;
    }
    CHECK(blocked && sent > 0);
    while (got < sent) {
        int k = recv(peer, in, 32768, 0);
        if (k <= 0)
            break;
        for (int i = 0; i < k; i++)
            order = order && in[i] == (char)((got + (size_t)i) % 251);
        got += (size_t)k;
    }
    CHECK(got == sent && order);
    CHECK(o->send(o->ctx, s, "x", 1) == 1); /* room again */
    CHECK(recv(peer, buf, sizeof buf, 0) == 1);
    au_free(block);
    au_free(in);

    /* Data, then an orderly close: both are seen, in that order. */
    CHECK(send(peer, "bye", 3, 0) == 3);
    closesocket(peer);
    CHECK(wait_recv(n, o, s, buf, sizeof buf) == 3);
    CHECK(wait_recv(n, o, s, buf, sizeof buf) == AU_NETIO_CLOSED);
    o->close(o->ctx, s);
    CHECK(au_win_net_open_sockets() == 0);
    CHECK(o->recv(o->ctx, s, buf, sizeof buf) == AU_NETIO_ERROR && o->send(o->ctx, s, "x", 1) == AU_NETIO_ERROR);
    o->close(o->ctx, s); /* twice is harmless */
    CHECK(au_win_net_open_sockets() == 0);

    /* A reset. */
    s = o->connect(o->ctx, &addr, port);
    CHECK(s && wait_connect(n, o, s) == 1);
    peer = accept(ls, NULL, NULL);
    struct linger hard = {1, 0};
    setsockopt(peer, SOL_SOCKET, SO_LINGER, (const char *)&hard, sizeof hard);
    closesocket(peer);
    CHECK(wait_recv(n, o, s, buf, sizeof buf) == AU_NETIO_ERROR);
    o->close(o->ctx, s);

    /* Nobody listening (Windows tries for about two seconds), and IPv6. */
    closesocket(ls);
    s = o->connect(o->ctx, &addr, port);
    CHECK(!s || wait_connect(n, o, s) == -1);
    if (s)
        o->close(o->ctx, s);
    addr.family = 6;
    CHECK(o->connect(o->ctx, &addr, port) == 0);

    uint8_t r[16];
    CHECK(o->entropy(o->ctx, r, sizeof r));
    _putenv("AURA_FAKE_TIME=86400");
    CHECK(o->wall_time(o->ctx) == 86400);
    _putenv("AURA_FAKE_TIME=");
    CHECK(o->wall_time(o->ctx) > 1600000000);

    /* A wait with nothing to wait for ends on time. */
    uint32_t t0 = au_win_ms();
    au_posix_net_wait(n, 60);
    CHECK(au_win_ms() - t0 < 10000);
    au_posix_net_free(n);
    n = au_posix_net_new(); /* and again */
    CHECK(n && wait_resolve(n, au_posix_net_ops(n), "localhost", &addr) == 1);
    au_posix_net_free(n);
}

/* ---- Font files ---- */

static void test_fonts(void)
{
    char dir[MAX_PATH], sig[MAX_PATH + 64], idx[MAX_PATH * 2], *text, *again;
    size_t len, again_len;
    unsigned long count = 0, total = 0;

    CHECK(font_folder(dir, sizeof dir) && is_dir(dir));
    signature(dir, sig, sizeof sig);
    const char *tail = strstr(sig, dir);
    CHECK(tail && sscanf(tail + strlen(dir), "%lu %lu", &count, &total) == 2 && count > 0 && total > 0);

    /* The first load writes the index to the profile. */
    snprintf(idx, sizeof idx, "%s\\%s", au_win_profile_dir(), INDEX_NAME);
    CHECK(!is_file(idx));
    AuFontSet *set = au_fontset_new();
    au_platform_load_fonts(set);
    int faces = au_posix_font_dir_count(system_dir);
    CHECK(faces > 0 && au_posix_font_dir_count(bundled_dir) > 0);
    CHECK(au_fontset_has_family(set, "Arial", 5));
    CHECK(au_fontset_has_family(set, "Inter", 5));
    au_fontset_free(set);
    au_win_fonts_free();
    CHECK(au_platform_read_file(idx, &text, &len));
    CHECK(len > strlen(sig) && !memcmp(text, sig, strlen(sig)));

    /* The second reads it; one made for another state of the folder is
     * made again. */
    set = au_fontset_new();
    au_platform_load_fonts(set);
    CHECK(au_posix_font_dir_count(system_dir) == faces);
    au_fontset_free(set);
    au_win_fonts_free();
    static const char stale[] = "# folder C:\\Elsewhere 1 1\n";
    CHECK(au_win_write_file(idx, stale, sizeof stale - 1));
    set = au_fontset_new();
    au_platform_load_fonts(set);
    CHECK(au_posix_font_dir_count(system_dir) == faces);
    au_fontset_free(set);
    au_win_fonts_free();
    CHECK(au_platform_read_file(idx, &again, &again_len));
    CHECK(again_len == len && !memcmp(again, text, len));
    au_free(again);
    au_free(text);
}

/* ---- Download files ---- */

static void test_downloads(void)
{
    char path[MAX_PATH * 2], *err = NULL;
    AuDownloadFiles f;
    int64_t have = -1;
    _putenv_s("USERPROFILE", root);
    au_win_download_files(&f);
    AuDownload d;
    for (int i = 0; i < 2; i++) { /* the second gets another name */
        memset(&d, 0, sizeof d);
        d.id = 7;
        d.filename = au_strndup("a.txt", 5);
        void *h = f.open(f.ctx, &d, true, &have, &err);
        CHECK(h && have == 0);
        if (!h)
            return;
        CHECK(f.write(f.ctx, h, "abc", 3, &err) && f.close(f.ctx, h, &d, false, &err));
        h = f.open(f.ctx, &d, false, &have, &err); /* goes on where it stopped */
        CHECK(h && have == 3);
        CHECK(f.has_space(f.ctx, h, 1000) && !f.has_space(f.ctx, h, (int64_t)1 << 60));
        CHECK(f.write(f.ctx, h, "def", 3, &err) && f.close(f.ctx, h, &d, true, &err));
        CHECK(!strcmp(d.filename, "a.txt") == (i == 0));
        snprintf(path, sizeof path, "%s\\Downloads\\%s", root, d.filename);
        CHECK(file_is(path, "abcdef", 6));
        au_free(d.filename);
    }
    memset(&d, 0, sizeof d);
    d.id = 8;
    d.filename = au_strndup("gone", 4);
    void *h = f.open(f.ctx, &d, true, &have, &err);
    CHECK(h && f.close(f.ctx, h, &d, false, &err));
    snprintf(path, sizeof path, "%s\\Downloads\\8 gone.part", root);
    CHECK(is_file(path));
    f.remove(f.ctx, &d);
    CHECK(!is_file(path));
    au_free(d.filename);
    /* A folder whose path Windows cannot take is refused, not cut off. */
    char home[MAX_PATH + 1];
    snprintf(home, sizeof home, "%s\\", root);
    size_t hl = strlen(home);
    memset(home + hl, 'x', sizeof home - hl);
    home[MAX_PATH - 5] = 0;
    _putenv_s("USERPROFILE", home);
    memset(&d, 0, sizeof d);
    d.id = 9;
    d.filename = au_strndup("long", 4);
    err = NULL;
    CHECK(!f.open(f.ctx, &d, true, &have, &err) && err);
    f.remove(f.ctx, &d);
    au_free(err);
    au_free(d.filename);
    _putenv_s("USERPROFILE", root);
    CHECK(au_win_download_is_app("Setup.EXE", NULL) && !au_win_download_is_app("a.txt", "text/plain"));
}

/* The compiled blocklists' files, in the profile folder test_files set. */
static int mem_blocks;
static bool mem_full;

static void *t_alloc(void *ctx, size_t n)
{
    (void)ctx;
    if (mem_full)
        return NULL;
    mem_blocks++;
    return au_alloc(n);
}

static void t_release(void *ctx, void *p)
{
    (void)ctx;
    mem_blocks--;
    au_free(p);
}

static void test_block_store(void)
{
    char path[MAX_PATH * 2];
    uint8_t *d = NULL;
    size_t len = 0;
    AuBlockStore s;
    AuBlockMem mem = {NULL, t_alloc, t_release};
    au_win_block_store(&s);
    CHECK(!s.read(s.ctx, "light", NULL, &d, &len)); /* no folder yet */
    static const char one[] = "AB\r\n\x1a\0C";
    CHECK(s.write(s.ctx, "light", one, sizeof one));
    snprintf(path, sizeof path, "%s\\Blocklists\\light", au_win_profile_dir());
    CHECK(file_is(path, one, sizeof one));
    CHECK(s.read(s.ctx, "light", NULL, &d, &len) && len == sizeof one && !memcmp(d, one, len));
    au_free(d);
    CHECK(s.write(s.ctx, "light", "two", 3)); /* replaces */
    CHECK(s.read(s.ctx, "light", &mem, &d, &len) && len == 3 && !memcmp(d, "two", 3) && mem_blocks == 1);
    t_release(NULL, d);
    mem_full = true; /* no memory: not read, and the file stays */
    CHECK(!s.read(s.ctx, "light", &mem, &d, &len) && mem_blocks == 0);
    mem_full = false;
    CHECK(file_is(path, "two", 3));
    CHECK(s.write(s.ctx, "light", "", 0));
    CHECK(!s.read(s.ctx, "light", &mem, &d, &len) && mem_blocks == 0); /* an empty file */
    s.remove(s.ctx, "light");
    CHECK(!is_file(path));
    s.remove(s.ctx, "light"); /* again */
    char name[MAX_PATH + 1];
    memset(name, 'n', MAX_PATH);
    name[MAX_PATH] = 0;
    CHECK(!s.write(s.ctx, name, "x", 1) && !s.read(s.ctx, name, NULL, &d, &len)); /* too long a path */
}

/* ---- One Aura for a profile ---- */

static bool quitting;

static LRESULT CALLBACK msg_window(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_COPYDATA)
        return !quitting && au_win_instance_receive((const COPYDATASTRUCT *)lp);
    return DefWindowProcA(h, msg, wp, lp);
}

static void check_url(const char *cmd, const char *want)
{
    char *u = au_win_command_url(cmd);
    bool ok = want ? u && !strcmp(u, want) : !u;
    CHECK(ok);
    if (!ok)
        printf("  %.80s gave %.200s, not %s\n", cmd, u ? u : "nothing", want ? want : "nothing");
    au_free(u);
}

static void check_next(const char *want)
{
    char *u = au_win_instance_next();
    CHECK(want ? u && !strcmp(u, want) : !u);
    au_free(u);
}

static void test_instance(void)
{
    check_url("", NULL);
    check_url("  \t ", NULL);
    check_url("\"\"", NULL);
    check_url("http://a.example/ second", "http://a.example/");
    check_url("\"http://a.example/?q=a b\" x", "http://a.example/?q=a b");
    check_url("\"http://a.example/", "http://a.example/");
    check_url("\"C:\\no such\\a b.htm\"", "file:///C:/no%20such/a%20b.htm");
    /* A file beside the current folder gets its whole path. */
    char was[MAX_PATH], path[MAX_PATH * 2];
    GetCurrentDirectoryA(sizeof was, was);
    snprintf(path, sizeof path, "%s\\here.htm", root);
    CHECK(au_win_write_file(path, "x", 1) && SetCurrentDirectoryA(root));
    char *want = au_win_path_url(path);
    check_url("here.htm", want);
    au_free(want);
    SetCurrentDirectoryA(was);
    char *big = au_alloc(LINK_MAX + 8);
    memset(big, 'a', LINK_MAX + 7);
    big[LINK_MAX + 7] = 0;
    check_url(big, NULL);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = msg_window;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = AU_WIN_MSG_CLASS;
    CHECK(RegisterClassA(&wc) != 0);
    CHECK(au_win_instance_claim("http://first/") == AU_WIN_INSTANCE_FIRST);
    check_next(NULL);
    HWND h = CreateWindowA(AU_WIN_MSG_CLASS, au_win_profile_dir(), WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    CHECK(h != NULL);
    CHECK(au_win_instance_claim("http://b.example/\xC3\xA9") == AU_WIN_INSTANCE_SENT);
    CHECK(au_win_instance_claim(NULL) == AU_WIN_INSTANCE_SENT);
    check_next("http://b.example/\xC3\xA9");
    check_next("");
    check_next(NULL);

    /* Messages from other programs. */
    COPYDATASTRUCT c = {COPY_TAG + 1, 3, "abc"};
    CHECK(!au_win_instance_receive(&c) && !au_win_instance_receive(NULL));
    c.dwData = COPY_TAG;
    c.lpData = NULL;
    CHECK(!au_win_instance_receive(&c));
    c.lpData = big;
    c.cbData = LINK_MAX;
    CHECK(!au_win_instance_receive(&c));
    c.lpData = (void *)(uintptr_t)" \r\n x y\t\n\0zzz";
    c.cbData = 12;
    CHECK(au_win_instance_receive(&c));
    c.lpData = (void *)(uintptr_t)"abcdef"; /* ends at the count, not at a NUL */
    c.cbData = 3;
    CHECK(au_win_instance_receive(&c));
    check_next("x y");
    check_next("abc");
    for (int i = 0; i < QUEUE_MAX; i++)
        CHECK(au_win_instance_receive(&c));
    CHECK(!au_win_instance_receive(&c));
    au_free(big);

    /* Another profile is another Aura; a gone one leaves its place. */
    quitting = true;
    uint32_t t0 = au_win_ms();
    CHECK(au_win_instance_claim("http://late/") == AU_WIN_INSTANCE_STUCK); /* it says no and never goes */
    CHECK(au_win_ms() - t0 >= FIND_MS - 100);
    au_win_instance_release();
    check_next(NULL);
    CHECK(au_win_instance_claim("http://late/") == AU_WIN_INSTANCE_FIRST);
    au_win_instance_release();
    DestroyWindow(h);
    UnregisterClassA(AU_WIN_MSG_CLASS, wc.hInstance);
}

/* ---- The default browser ----
 * In a key of the test's own, removed afterwards: never in the user's
 * classes. */
static void remove_key(HKEY parent, const char *name, int depth)
{
    HKEY k;
    char sub[256];
    if (RegOpenKeyExA(parent, name, 0, KEY_ALL_ACCESS, &k) != ERROR_SUCCESS)
        return;
    while (depth < 10 && RegEnumKeyA(k, 0, sub, sizeof sub) == ERROR_SUCCESS)
        remove_key(k, sub, depth + 1);
    RegCloseKey(k);
    RegDeleteKeyA(parent, name);
}

static void test_default_browser(void)
{
    char name[64], v[MAX_PATH * 2], cmd[MAX_PATH * 2];
    HKEY k;
    snprintf(name, sizeof name, "Software\\AuraServicesTest%lu", (unsigned long)GetCurrentProcessId());
    CHECK(RegCreateKeyA(HKEY_CURRENT_USER, name, &k) == ERROR_SUCCESS);
    CHECK(command(cmd, sizeof cmd) && cmd[0] == '"' && strstr(cmd, "\" \"%1\""));
    CHECK(!is_default_in(k));
    /* Another browser has it, through DDE. */
    CHECK(set(k, "http\\shell\\open\\command", NULL, "other.exe"));
    CHECK(set(k, "http\\shell\\open\\ddeexec", NULL, "\"%1\""));
    CHECK(set(k, "http\\shell\\open\\ddeexec\\Application", NULL, "OTHER"));
    CHECK(set(k, "http\\shell\\open\\ddeexec\\Topic", NULL, "WWW"));
    CHECK(set(k, ".htm", "Content Type", "text/html") && set(k, ".htm", NULL, "OtherHTML"));
    CHECK(!is_default_in(k));
    CHECK(make_default_in(k, false) && is_default_in(k));
    CHECK(get(k, "http\\shell\\open\\command", NULL, v, sizeof v) && !strcmp(v, cmd));
    CHECK(get(k, "https", "URL Protocol", v, sizeof v) && !*v);
    CHECK(!get(k, "http\\shell\\open\\ddeexec", NULL, v, sizeof v));
    CHECK(get(k, ".htm", NULL, v, sizeof v) && !strcmp(v, "AuraHTML"));
    CHECK(get(k, ".htm", "Content Type", v, sizeof v) && !strcmp(v, "text/html"));
    CHECK(get(k, "AuraHTML\\shell\\open\\command", NULL, v, sizeof v) && !strcmp(v, cmd));
    CHECK(make_default_in(k, true) && is_default_in(k)); /* again, over all users' classes */
    CHECK(get(k, "http\\shell\\open\\ddeexec", NULL, v, sizeof v) && !*v);
    CHECK(set(k, "https\\shell\\open\\command", NULL, "other.exe") && !is_default_in(k));
    /* A value longer than the buffer is no value. */
    char small[4];
    CHECK(!get(k, "http\\shell\\open\\command", NULL, small, sizeof small) && !small[0]);
    /* What Settings reads. */
    CHECK(!is_registered(k));
    CHECK(register_app(k) && is_registered(k));
    view = KEY_WOW64_64KEY; /* as for the whole computer */
    CHECK(register_app(k) && is_registered(k));
    view = 0;
    CHECK(set(k, "Software\\Classes\\AuraURL\\shell\\open\\command", NULL, "moved.exe") && !is_registered(k));
    CHECK(register_app(k) && is_registered(k));
    CHECK(get(k, "Software\\RegisteredApplications", "Aura", v, sizeof v) &&
          !strcmp(v, "Software\\Clients\\StartMenuInternet\\Aura\\Capabilities"));
    CHECK(get(k, CLIENT "\\Capabilities\\URLAssociations", "https", v, sizeof v) && !strcmp(v, "AuraURL"));
    CHECK(opens_aura(k, "Software\\Classes\\AuraURL") && opens_aura(k, "Software\\Classes\\AuraHTML"));
    CHECK(get(k, CLIENT "\\shell\\open\\command", NULL, v, sizeof v) && v[strlen(v) - 1] == '"' && !strstr(v, "%1"));
    RegCloseKey(k);
    remove_key(HKEY_CURRENT_USER, name, 0);
    CHECK(RegOpenKeyExA(HKEY_CURRENT_USER, name, 0, KEY_READ, &k) != ERROR_SUCCESS);
    /* The interface of Windows Vista and 7, which later ones still have,
     * only read: it must name the type that shlwapi names. */
    Assoc *a = assoc_open();
    if (a) {
        WCHAR *type = NULL;
        char want[128], got[128] = "";
        HRESULT r = a->lpVtbl->QueryCurrentDefault(a, L"http", FOR_SCHEME, EFFECTIVE, &type);
        if (SUCCEEDED(r) && type && chosen_type("http", want, sizeof want)) {
            WideCharToMultiByte(CP_ACP, 0, type, -1, got, sizeof got, NULL, NULL);
            CHECK(!strcmp(got, want));
            printf("association interface: agrees\n");
        }
        assoc_close(a); /* the string is left to the process's end */
        CHECK(!is_default_program());
    }
    CHECK(au_win_is_register_switch("/register-browser") && au_win_is_register_switch(" /register-browser "));
    CHECK(!au_win_is_register_switch("") && !au_win_is_register_switch("/register-browserx") &&
          !au_win_is_register_switch("/register-browser http://a.example/") &&
          !au_win_is_register_switch("http://a.example/ /register-browser"));
    if (way() != BY_PROGRAMS)
        CHECK(!au_win_register_browser());
    printf("default browser: %s\n", au_win_default_browser() == AU_DEFAULT_BROWSER_NO ? "no" : "yes or unknown");
}

static void check_external(const char *url, size_t max, const char *want)
{
    char *a = au_win_external_arg(url, max);
    CHECK(!a == !want && (!a || !strcmp(a, want)));
    au_free(a);
}

static void test_external(void)
{
    check_external("mailto:a@b.example", 255, "mailto:a@b.example");
    check_external("mailto:a@b.example?subject=50%25&body=x", 255, "mailto:a@b.example?subject=50%25&body=x");
    check_external("mailto:\" /x \\\x01\xC3\xA9", 255, "mailto:%22%20/x%20%5C%01%C3%A9");
    /* What the shell would take for a path, or runs itself. */
    static const char *const bad[] = {"", "x", ":x", "c:\\winnt\\x.exe", "C:/x.exe", "x:y", "data:text/html,x", "JavaScript:x",
                                      "shell:x", "file:///c:/x.exe", "\\\\host\\x.exe", "x.exe", "1a:b"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        check_external(bad[i], 255, NULL);
    /* Each length around the limit, also where an escape crosses it. */
    char s[300];
    for (size_t n = 200; n < sizeof s; n++) {
        memcpy(s, "tel:", 4);
        memset(s + 4, 'x', n - 4);
        s[n] = 0;
        check_external(s, 255, n <= 255 ? s : NULL);
        s[n - 1] = ' ';
        char *a = au_win_external_arg(s, 255);
        CHECK(!a == (n + 2 > 255) && (!a || strlen(a) == n + 2));
        au_free(a);
    }
    char *big = au_alloc(100001);
    memset(big, 'x', 100000);
    memcpy(big, "tel:", 4);
    big[100000] = 0;
    CHECK(!au_win_open_external(NULL, big)); /* on every Windows */
    au_free(big);
    /* No such scheme, so nothing starts. */
    CHECK(!au_win_scheme_registered("aura-test-none:x") && !au_win_open_external(NULL, "aura-test-none:x"));
    CHECK(au_win_scheme_registered("http://a.example/"));
    CHECK(!au_win_scheme_registered("x") && !au_win_open_external(NULL, "c:\\windows\\win.ini"));
}

int main(int argc, char **argv)
{
    old_windows = argc > 1 && !strcmp(argv[1], "--old");
    if (!make_root()) {
        printf("cannot make a folder in %%TEMP%%\n");
        return 1;
    }
    test_clocks();
    test_text();
    test_files();
    test_entropy();
    test_coro(au_win_coro_ops());
    const AuCoroOps *fibers = au_win_fiber_ops();
    CHECK(!fibers == old_windows);
    if (fibers)
        test_coro(fibers);
    if (au_win_stack_ops()) /* x86 */
        test_coro(au_win_stack_ops());
    test_net();
    test_fonts();
    test_downloads();
    test_block_store();
    test_instance();
    test_default_browser();
    test_external();
    remove_tree(root, 0);
    CHECK(!is_dir(root));
    printf("win32 services%s: %s\n", old_windows ? " (old Windows)" : "", failures ? "FAILED" : "passed");
    return failures ? 1 : 0;
}
