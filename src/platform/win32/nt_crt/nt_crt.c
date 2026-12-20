/* What Aura needs of C99 that crtdll.dll lacks, for Windows NT on Alpha, MIPS and PowerPC (docs/win32.md, "The C runtime
 * on RISC"). The x86 build has MinGW-w64's libmingwex for this. */
#include <windows.h>

#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>

#ifdef _M_ALPHA64
/* The system's structures are packed: include/commdlg.h and shellapi.h. */
typedef char AuNtPacked[sizeof(OPENFILENAMEA) == 140 && sizeof(FINDREPLACEA) == 68 &&
                                sizeof(SHELLEXECUTEINFOA) == 104
                            ? 1
                            : -1];
#endif

/* The compiler names it in every object that uses floating point. */
int _fltused = 0x9875;

/* ---- printf --------------------------------------------------------- */

/* crtdll's own, for floating point only: it rounds correctly to the 17
 * digits a double holds. */
__declspec(dllimport) int _snprintf(char *buf, size_t size, const char *fmt, ...);

typedef struct Out {
    char *buf;
    size_t size; /* of buf, with the ending zero */
    size_t len;  /* what the whole text needs */
    FILE *f;     /* or the file it goes to */
} Out;

static void put(Out *o, const char *s, size_t n) {
    if (o->f) {
        fwrite(s, 1, n, o->f);
    } else if (o->len < o->size) {
        size_t room = o->size - o->len;
        memcpy(o->buf + o->len, s, n < room ? n : room);
    }
    o->len += n;
}

static void pad(Out *o, char c, int n) {
    while (n-- > 0) {
        put(o, &c, 1);
    }
}

enum { F_LEFT = 1, F_PLUS = 2, F_SPACE = 4, F_ALT = 8, F_ZERO = 16 };

/* prefix (sign or 0x), then zeros, then the digits, padded to width. */
static void put_number(Out *o, int flags, int width, const char *prefix, int zeros, const char *s, int n) {
    int np = (int)strlen(prefix);
    int fill = width - np - zeros - n;
    if (fill < 0) {
        fill = 0;
    }
    if (!(flags & (F_LEFT | F_ZERO))) {
        pad(o, ' ', fill);
    }
    put(o, prefix, (size_t)np);
    if ((flags & F_ZERO) && !(flags & F_LEFT)) {
        pad(o, '0', fill);
    }
    pad(o, '0', zeros);
    put(o, s, (size_t)n);
    if (flags & F_LEFT) {
        pad(o, ' ', fill);
    }
}

static const char *sign_text(int flags, int neg) {
    return neg ? "-" : (flags & F_PLUS) ? "+" : (flags & F_SPACE) ? " " : "";
}

static void put_double(Out *o, int flags, int width, int prec, char conv, double v) {
    int neg = __builtin_signbit(v) != 0;
    const char *sign = sign_text(flags, neg);
    int upper = conv >= 'A' && conv <= 'Z';
    if (v != v || v - v != 0) {
        const char *t = v != v ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        put_number(o, flags & ~F_ZERO, width, sign, 0, t, 3);
        return;
    }
    if (neg) {
        v = -v;
    }
    if (prec < 0) {
        prec = 6;
    }
    /* %f of the largest double has 309 digits before the point. */
    char tmp[480], fmt[8];
    int extra = 0;
    if (prec > 120) {
        if (conv == 'f' || conv == 'F') {
            extra = prec - 120;
        }
        prec = 120;
    }
    char c = conv == 'F' ? 'f' : conv;
    char *f = fmt;
    *f++ = '%';
    if (flags & F_ALT) {
        *f++ = '#';
    }
    memcpy(f, ".*", 2);
    f[2] = c;
    f[3] = 0;
    _snprintf(tmp, sizeof tmp, fmt, prec, v);
    size_t n = strlen(tmp);
    /* Two digits of exponent where they are enough, as C99 asks;
     * crtdll always writes three. */
    for (size_t i = 0; i + 5 <= n; i++) {
        if ((tmp[i] == 'e' || tmp[i] == 'E') && tmp[i + 2] == '0' && i + 5 == n) {
            tmp[i + 2] = tmp[i + 3];
            tmp[i + 3] = tmp[i + 4];
            tmp[--n] = 0;
            break;
        }
    }
    if (extra && !(flags & F_LEFT)) {
        width -= extra;
    }
    put_number(o, flags, width, sign, 0, tmp, (int)n);
    pad(o, '0', extra);
}

static void put_integer(Out *o, int flags, int width, int prec, char conv, unsigned long long v, int neg) {
    char tmp[24];
    int n = 0;
    unsigned base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 : 10;
    const char *digits = conv == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    const char *prefix = (conv == 'd' || conv == 'i') ? sign_text(flags, neg) : "";
    if (base == 16 && (flags & F_ALT) && v) {
        prefix = conv == 'X' ? "0X" : "0x";
    }
    char *end = tmp + sizeof tmp;
    char *p = end;
    /* 32-bit division where it is enough: these processors have no 64-bit one. */
    while (v > 0xffffffffu) {
        *--p = digits[v % base];
        v /= base;
    }
    uint32_t w = (uint32_t)v;
    while (w) {
        *--p = digits[w % base];
        w /= base;
    }
    n = (int)(end - p);
    if (prec >= 0) {
        flags &= ~F_ZERO;
    }
    int zeros = prec < 0 ? (n ? 0 : 1) : (prec > n ? prec - n : 0);
    if (conv == 'o' && (flags & F_ALT) && !zeros) {
        zeros = 1;
    }
    put_number(o, flags, width, prefix, zeros, p, n);
}

static void format(Out *o, const char *fmt, va_list ap) {
    for (;;) {
        const char *s = fmt;
        while (*fmt && *fmt != '%') {
            fmt++;
        }
        put(o, s, (size_t)(fmt - s));
        if (!*fmt) {
            return;
        }
        s = fmt++;
        int flags = 0, width = 0, prec = -1;
        for (;; fmt++) {
            if (*fmt == '-') {
                flags |= F_LEFT;
            } else if (*fmt == '+') {
                flags |= F_PLUS;
            } else if (*fmt == ' ') {
                flags |= F_SPACE;
            } else if (*fmt == '#') {
                flags |= F_ALT;
            } else if (*fmt == '0') {
                flags |= F_ZERO;
            } else {
                break;
            }
        }
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                flags |= F_LEFT;
                width = -width;
            }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt++ - '0');
            }
        }
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') {
                prec = va_arg(ap, int);
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9') {
                    prec = prec * 10 + (*fmt++ - '0');
                }
            }
        }
        /* size: -2 hh, -1 h, 0 int and everything 32 bits wide, 2 ll and j */
        int size = 0;
        for (;; fmt++) {
            if (*fmt == 'h') {
                size--;
            } else if (*fmt == 'l') {
                size++;
            } else if (*fmt == 'j') {
                size = 2;
            } else if (*fmt != 'z' && *fmt != 't' && *fmt != 'L') {
                break;
            }
        }
        char conv = *fmt;
        if (!conv) {
            put(o, s, (size_t)(fmt - s));
            return;
        }
        fmt++;
        switch (conv) {
        case 'd':
        case 'i': {
            long long v = size >= 2 ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            if (size == -1) {
                v = (short)v;
            } else if (size <= -2) {
                v = (signed char)v;
            }
            put_integer(o, flags, width, prec, conv, v < 0 ? 0 - (unsigned long long)v : (unsigned long long)v, v < 0);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            unsigned long long v = size >= 2 ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned);
            if (size == -1) {
                v = (unsigned short)v;
            } else if (size <= -2) {
                v = (unsigned char)v;
            }
            put_integer(o, flags, width, prec, conv, v, 0);
            break;
        }
        case 'p':
            put_integer(o, flags | F_ALT, width, prec, conv, (uintptr_t)va_arg(ap, void *), 0);
            break;
        case 'c': {
            char c = (char)va_arg(ap, int);
            put_number(o, flags & ~F_ZERO, width, "", 0, &c, 1);
            break;
        }
        case 's': {
            const char *t = va_arg(ap, const char *);
            if (!t) {
                t = "(null)";
            }
            size_t n = 0;
            while ((prec < 0 || n < (size_t)prec) && t[n]) {
                n++;
            }
            put_number(o, flags & ~F_ZERO, width, "", 0, t, (int)n);
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'F':
        case 'g':
        case 'G':
            put_double(o, flags, width, prec, conv, va_arg(ap, double));
            break;
        case '%':
            put(o, "%", 1);
            break;
        default: /* unknown: show it as it stands */
            put(o, s, (size_t)(fmt - s));
            break;
        }
    }
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    Out o = {buf, size, 0, NULL};
    format(&o, fmt, ap);
    if (size) {
        buf[o.len < size ? o.len : size - 1] = 0;
    }
    return (int)o.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, 0x7fffffff, fmt, ap);
    va_end(ap);
    return n;
}

int vfprintf(FILE *f, const char *fmt, va_list ap) {
    Out o = {NULL, 0, 0, f};
    format(&o, fmt, ap);
    return ferror(f) ? -1 : (int)o.len;
}

int fprintf(FILE *f, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

int vprintf(const char *fmt, va_list ap) {
    return vfprintf(stdout, fmt, ap);
}

int printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

/* ---- numbers from text ---------------------------------------------- */

float strtof(const char *s, char **end) {
    return (float)strtod(s, end);
}

long long llabs(long long x) {
    return x < 0 ? -x : x;
}

static unsigned long long parse_u64(const char *s, char **end, int base, int *neg, int *over) {
    const char *p = s;
    const char *last = s;
    unsigned long long v = 0;
    *neg = 0;
    *over = 0;
    while (isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '+' || *p == '-') {
        *neg = *p++ == '-';
    }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((unsigned char)p[2])) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = *p == '0' ? 8 : 10;
    }
    for (;; p++) {
        int d;
        unsigned char c = (unsigned char)*p;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'z') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'Z') {
            d = c - 'A' + 10;
        } else {
            break;
        }
        if (d >= base) {
            break;
        }
        unsigned long long hi = (v >> 32) * (unsigned)base + (((v & 0xffffffffu) * (unsigned)base) >> 32);
        if (hi >> 32) {
            *over = 1;
        }
        unsigned long long next = v * (unsigned)base + (unsigned)d;
        if (next < (unsigned)d) {
            *over = 1;
        }
        v = next;
        last = p + 1;
    }
    if (end) {
        *end = (char *)last;
    }
    return v;
}

unsigned long long strtoull(const char *s, char **end, int base) {
    int neg, over;
    unsigned long long v = parse_u64(s, end, base, &neg, &over);
    if (over) {
        return ~0ull;
    }
    return neg ? 0 - v : v;
}

long long strtoll(const char *s, char **end, int base) {
    int neg, over;
    unsigned long long v = parse_u64(s, end, base, &neg, &over);
    unsigned long long max = 0x7fffffffffffffffull;
    if (over || v > max + (unsigned)neg) {
        return neg ? -(long long)max - 1 : (long long)max;
    }
    return (long long)(neg ? 0 - v : v);
}

/* ---- files ---------------------------------------------------------- */

struct AuNtDir {
    HANDLE h;
    int first;
    WIN32_FIND_DATAA fd;
    struct dirent e;
};

DIR *opendir(const char *path) {
    char pat[MAX_PATH + 4];
    size_t n = strlen(path);
    if (n == 0 || n > MAX_PATH - 3) {
        return NULL;
    }
    memcpy(pat, path, n);
    if (pat[n - 1] != '\\' && pat[n - 1] != '/' && pat[n - 1] != ':') {
        pat[n++] = '\\';
    }
    memcpy(pat + n, "*", 2);
    DIR *d = malloc(sizeof *d);
    if (!d) {
        return NULL;
    }
    d->h = FindFirstFileA(pat, &d->fd);
    d->first = 1;
    if (d->h == INVALID_HANDLE_VALUE) {
        free(d);
        return NULL;
    }
    return d;
}

struct dirent *readdir(DIR *d) {
    if (!d->first && !FindNextFileA(d->h, &d->fd)) {
        return NULL;
    }
    d->first = 0;
    memcpy(d->e.d_name, d->fd.cFileName, sizeof d->e.d_name);
    d->e.d_name[sizeof d->e.d_name - 1] = 0;
    return &d->e;
}

int closedir(DIR *d) {
    FindClose(d->h);
    free(d);
    return 0;
}

int stat(const char *path, struct stat *st) {
    memset(st, 0, sizeof *st);
    DWORD a = GetFileAttributesA(path);
    if (a == 0xFFFFFFFF) {
        return -1;
    }
    st->st_mode = (a & FILE_ATTRIBUTE_DIRECTORY) ? S_IFDIR : S_IFREG;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return (a & FILE_ATTRIBUTE_DIRECTORY) ? 0 : -1; /* a drive's root has no entry */
    }
    FindClose(h);
    st->st_size = fd.nFileSizeHigh || fd.nFileSizeLow > 0x7fffffff ? 0x7fffffff : (long)fd.nFileSizeLow;
    unsigned long long t = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
    st->st_mtime = t > 116444736000000000ull ? (time_t)((t - 116444736000000000ull) / 10000000u) : 0;
    return 0;
}

int gettimeofday(struct timeval *tv, void *zone) {
    (void)zone;
    SYSTEMTIME s;
    FILETIME ft;
    GetSystemTime(&s);
    SystemTimeToFileTime(&s, &ft);
    unsigned long long t = (((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000ull;
    tv->tv_sec = (long)(t / 10000000u);
    tv->tv_usec = (long)(t % 10000000u / 10);
    return 0;
}

#if defined(AU_NT_MSVCRT) && defined(_WIN64)
/* IA-64: difftime for nt_crt's 64-bit time_t (tools/win-implibs.py). */
double difftime(time_t a, time_t b)
{
    return (double)(a - b);
}
#endif

#if defined(AU_NT_MSVCRT) && defined(__arm__)
/* msvcrt.dll on ARM exports neither atexit nor _assert (the ARM build,
 * docs/win32.md "To build for ARM"). */
typedef int(__cdecl *AuNtOnexit)(void);
__declspec(dllimport) AuNtOnexit __cdecl _onexit(AuNtOnexit f);
__declspec(dllimport) void __cdecl _wassert(const unsigned short *expr, const unsigned short *file, unsigned line);

int atexit(void (*f)(void))
{
    return _onexit((AuNtOnexit)(void *)f) ? 0 : -1;
}

void _assert(const char *expr, const char *file, unsigned line)
{
    unsigned short e[256], fn[260];
    size_t i;
    for (i = 0; expr[i] && i < 255; i++)
        e[i] = (unsigned char)expr[i];
    e[i] = 0;
    for (i = 0; file[i] && i < 259; i++)
        fn[i] = (unsigned char)file[i];
    fn[i] = 0;
    _wassert(e, fn, line);
}
#endif
