/* Entropy (win32.h). Where the system has a generator, it is used:
 * RtlGenRandom (advapi32's SystemFunction036, Windows XP and later), else
 * CryptGenRandom (NT 4, and Windows 95 with Internet Explorer 3 or OSR2),
 * both found with GetProcAddress. Windows 95 retail and NT 3.51 have
 * neither, so the port keeps a pool as the Mac OS 9 port does
 * (src/platform/macos9/entropy.c, the same design and credits): timing
 * jitter of the message loop, the time and content of input messages, a
 * start-up jitter run and a seed file ("Random Seed" in the profile), all
 * mixed into SHA-256; nothing comes out until it has been credited with
 * 128 bits. The pool is still mixed when a generator exists, and its
 * output is XORed into the generator's.
 *
 * Gap (docs/win32.md, "Known gaps"): the pool is a copy of the Mac one; both
 * are to share one implementation in portable code. */
#include "win32.h"

#include "core/hash.h"

#include <stdio.h>
#include <string.h>

enum {
    kBit = 64,
    kThreshold = 128 * kBit,
    kMaxCredit = 256 * kBit,
    kSeedCredit = 64 * kBit,
    kStartupMax = 32 * kBit,
    kStartupSample = kBit / 16,
    kJitterSample = kBit / 8,
    kMouseCredit = kBit,
    kInputCredit = 2 * kBit,
    kStartupSamples = 4096,
    kSeedLen = 32
};

static const char kSeedMagic[8] = {'A', 'U', 'R', 'A', 'S', 'E', 'E', 'D'};

typedef BOOLEAN(WINAPI *RtlGenRandomFn)(PVOID, ULONG);
typedef BOOL(WINAPI *CryptAcquireFn)(ULONG_PTR *, LPCSTR, LPCSTR, DWORD, DWORD);
typedef BOOL(WINAPI *CryptGenFn)(ULONG_PTR, DWORD, BYTE *);

static struct {
    uint8_t state[32];
    uint32_t counter;
    unsigned credit;
    bool saved_full, started;
    uint32_t t_last, d_last, d2_last, last_tick;
    POINT mouse;
    bool have_mouse;
    RtlGenRandomFn rtl;
    CryptGenFn crypt_gen;
    ULONG_PTR crypt_prov;
} E;

static void mix(const void *data, size_t len)
{
    AuSha256 c;
    au_sha256_init(&c);
    au_sha256_update(&c, "mix", 3);
    au_sha256_update(&c, E.state, sizeof E.state);
    uint8_t n[4] = {(uint8_t)(E.counter >> 24), (uint8_t)(E.counter >> 16), (uint8_t)(E.counter >> 8),
                    (uint8_t)E.counter};
    E.counter++;
    au_sha256_update(&c, n, sizeof n);
    au_sha256_update(&c, data, len);
    au_sha256_out(&c, E.state);
}

static void credit(unsigned amount)
{
    unsigned room = kMaxCredit - E.credit;
    E.credit += amount > room ? room : amount;
}

static void mix_clocks(void)
{
    struct {
        LARGE_INTEGER pc;
        DWORD tick;
        FILETIME ft;
        DWORD pid, tid;
        MEMORYSTATUS mem;
    } c;
    memset(&c, 0, sizeof c);
    QueryPerformanceCounter(&c.pc);
    c.tick = GetTickCount();
    GetSystemTimeAsFileTime(&c.ft);
    c.pid = GetCurrentProcessId();
    c.tid = GetCurrentThreadId();
    c.mem.dwLength = sizeof c.mem;
    GlobalMemoryStatus(&c.mem);
    mix(&c, sizeof c);
}

static bool jitter_sample(uint32_t t)
{
    uint32_t d = t - E.t_last, d2 = d - E.d_last, d3 = d2 - E.d2_last;
    E.t_last = t;
    E.d_last = d;
    E.d2_last = d2;
    return d3 != 0;
}

static bool seed_path(char *out, size_t cap)
{
    const char *dir = au_win_profile_dir();
    return dir && *dir && snprintf(out, cap, "%s\\%s", dir, AU_APP_FILE_RANDOM_SEED) < (int)cap;
}

static void read_seed(void)
{
    char path[MAX_PATH + 32];
    if (!seed_path(path, sizeof path))
        return;
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    uint8_t buf[sizeof kSeedMagic + kSeedLen + 1];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != sizeof buf || memcmp(buf, kSeedMagic, sizeof kSeedMagic))
        return;
    mix(buf + sizeof kSeedMagic, kSeedLen);
    if (buf[sizeof kSeedMagic + kSeedLen] == 1) {
        E.saved_full = true;
        credit(kSeedCredit);
    }
    memset(buf, 0, sizeof buf);
}

/* A seed derived from the pool (it cannot recompute any output); the pool
 * moves on. */
static void write_seed(void)
{
    char path[MAX_PATH + 32];
    if (!seed_path(path, sizeof path))
        return;
    uint8_t buf[sizeof kSeedMagic + kSeedLen + 1];
    memcpy(buf, kSeedMagic, sizeof kSeedMagic);
    AuSha256 c;
    au_sha256_init(&c);
    au_sha256_update(&c, "seed", 4);
    au_sha256_update(&c, E.state, sizeof E.state);
    au_sha256_out(&c, buf + sizeof kSeedMagic);
    au_sha256_init(&c);
    au_sha256_update(&c, "next", 4);
    au_sha256_update(&c, E.state, sizeof E.state);
    au_sha256_out(&c, E.state);
    buf[sizeof kSeedMagic + kSeedLen] = E.credit >= kThreshold ? 1 : 0;
    if (buf[sizeof kSeedMagic + kSeedLen])
        E.saved_full = true;
    au_win_write_file(path, buf, sizeof buf);
    memset(buf, 0, sizeof buf);
}

static void find_generators(void)
{
    HMODULE adv = LoadLibraryA("advapi32.dll");
    if (!adv)
        return;
    E.rtl = (RtlGenRandomFn)(void (*)(void))GetProcAddress(adv, "SystemFunction036");
    if (E.rtl)
        return;
    CryptAcquireFn acquire = (CryptAcquireFn)(void (*)(void))GetProcAddress(adv, "CryptAcquireContextA");
    CryptGenFn gen = (CryptGenFn)(void (*)(void))GetProcAddress(adv, "CryptGenRandom");
    /* PROV_RSA_FULL, CRYPT_VERIFYCONTEXT */
    if (acquire && gen && acquire(&E.crypt_prov, NULL, NULL, 1, 0xF0000000u))
        E.crypt_gen = gen;
}

void au_win_entropy_start(void)
{
    if (E.started)
        return;
    E.started = true;
    find_generators();
    mix_clocks();
    read_seed();
    /* A start-up jitter run: the performance counter read in a loop. */
    unsigned startup = 0;
    for (int i = 0; i < kStartupSamples && startup < kStartupMax; i++) {
        LARGE_INTEGER pc;
        QueryPerformanceCounter(&pc);
        uint32_t t = (uint32_t)pc.QuadPart ^ GetTickCount();
        mix(&t, sizeof t);
        if (jitter_sample(t)) {
            credit(kStartupSample);
            startup += kStartupSample;
        }
    }
    mix_clocks();
    write_seed(); /* at once, so a crash never reuses this seed */
}

void au_win_entropy_event(UINT msg, WPARAM wp, LPARAM lp)
{
    if (!E.started)
        return;
    bool below = E.credit < kThreshold;
    struct {
        UINT msg;
        WPARAM wp;
        LPARAM lp;
        LARGE_INTEGER pc;
        DWORD time;
    } m;
    m.msg = msg;
    m.wp = wp;
    m.lp = lp;
    QueryPerformanceCounter(&m.pc);
    m.time = (DWORD)GetMessageTime();
    mix(&m, sizeof m);
    switch (msg) {
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_CHAR:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        credit(kInputCredit);
        break;
    case WM_MOUSEMOVE: {
        POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
        if (E.have_mouse && (p.x != E.mouse.x || p.y != E.mouse.y))
            credit(kMouseCredit);
        E.mouse = p;
        E.have_mouse = true;
        break;
    }
    case WM_TIMER: {
        uint32_t t = (uint32_t)m.pc.QuadPart;
        uint32_t tick = GetTickCount() / 16;
        if (jitter_sample(t) && tick != E.last_tick) {
            E.last_tick = tick;
            credit(kJitterSample);
        }
        break;
    }
    default:
        break;
    }
    if (below && E.credit >= kThreshold && !E.saved_full)
        write_seed();
}

static bool pool_read(uint8_t *o, size_t len)
{
    if (E.credit < kThreshold)
        return false;
    mix_clocks();
    while (len) {
        uint8_t block[32];
        AuSha256 c;
        au_sha256_init(&c);
        au_sha256_update(&c, "out", 3);
        au_sha256_update(&c, E.state, sizeof E.state);
        uint8_t n[4] = {(uint8_t)(E.counter >> 24), (uint8_t)(E.counter >> 16), (uint8_t)(E.counter >> 8),
                        (uint8_t)E.counter};
        E.counter++;
        au_sha256_update(&c, n, sizeof n);
        au_sha256_out(&c, block);
        size_t k = len < sizeof block ? len : sizeof block;
        for (size_t i = 0; i < k; i++)
            o[i] ^= block[i];
        o += k;
        len -= k;
        memset(block, 0, sizeof block);
    }
    AuSha256 c;
    au_sha256_init(&c);
    au_sha256_update(&c, "next", 4);
    au_sha256_update(&c, E.state, sizeof E.state);
    au_sha256_out(&c, E.state);
    return true;
}

bool au_win_entropy(void *buf, size_t len)
{
    if (!E.started)
        au_win_entropy_start();
    uint8_t *o = buf;
    memset(o, 0, len);
    bool sys = false;
    if (E.rtl)
        sys = len <= 0xFFFFFFFFu && E.rtl(o, (ULONG)len);
    else if (E.crypt_gen)
        sys = len <= 0xFFFFFFFFu && E.crypt_gen(E.crypt_prov, (DWORD)len, o);
    bool pool = pool_read(o, len);
    return sys || pool;
}

unsigned au_win_entropy_bits(void)
{
    return E.rtl || E.crypt_gen ? 256 : E.credit / kBit;
}

const char *au_win_entropy_source(void)
{
    return E.rtl ? "RtlGenRandom and the pool"
                 : E.crypt_gen ? "CryptGenRandom and the pool" : "the pool (timing jitter, input, seed file)";
}

void au_win_entropy_stop(void)
{
    if (!E.started)
        return;
    mix_clocks();
    write_seed();
}
