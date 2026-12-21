/* 8.3 names for Win32s (dosnames_win.h). */
#include "dosnames_win.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"

/* The punctuation MS-DOS allows in a name, besides letters and digits;
 * the tilde is left out, as au_dos_name's hashed names have one. */
static bool dos_char(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr("!#$%&'()-@^_`{}", c));
}

static unsigned char upper(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? (unsigned char)(c - 'a' + 'A') : c;
}

/* MS-DOS opens a device for these, whatever the extension. */
static bool device_name(const char *base, size_t n)
{
    static const char *const dev[] = {"CON", "PRN", "AUX", "NUL", "CLOCK$"};
    char b[8];
    if (n > 6)
        return false;
    for (size_t i = 0; i < n; i++)
        b[i] = (char)upper((unsigned char)base[i]);
    b[n] = 0;
    for (size_t i = 0; i < sizeof dev / sizeof dev[0]; i++)
        if (!strcmp(b, dev[i]))
            return true;
    return n == 4 && (!memcmp(b, "COM", 3) || !memcmp(b, "LPT", 3)) && b[3] >= '1' && b[3] <= '9';
}

void au_dos_name(const char *name, char out[AU_DOS_NAME_MAX])
{
    size_t n = strlen(name);
    bool plain = n > 0 && n <= 8 && !device_name(name, n);
    for (size_t i = 0; plain && i < n; i++)
        plain = dos_char(upper((unsigned char)name[i]));
    if (plain) {
        for (size_t i = 0; i < n; i++)
            out[i] = (char)upper((unsigned char)name[i]);
        out[n] = 0;
        return;
    }
    /* FNV-1a, 64 bits. */
    uint64_t h = 14695981039346656037u;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)name[i];
        h *= 1099511628211u;
    }
    size_t o = 0;
    for (size_t i = 0; i < n && o < 2; i++) {
        unsigned char c = upper((unsigned char)name[i]);
        if (dos_char(c))
            out[o++] = (char)c;
    }
    out[o++] = '~';
    static const char digits[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    while (o < 8) {
        out[o++] = digits[h & 31];
        h >>= 5;
    }
    out[8] = 0;
}

bool au_dos_name_made(const char *dos)
{
    size_t n = strlen(dos), tilde = 0;
    while (tilde < n && dos[tilde] != '~')
        tilde++;
    if (n != 8 || tilde > 2)
        return false;
    for (size_t i = tilde + 1; i < n; i++) {
        unsigned char c = upper((unsigned char)dos[i]);
        if (!(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'Z'))
            return false;
    }
    return true;
}

/* ---- The names of a folder ---- */

static bool keepable(const char *name, size_t n)
{
    if (n == 0 || n > AU_DOS_NAMES_LONG_MAX)
        return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)name[i] < 0x20 || name[i] == 0x7f)
            return false;
    return true;
}

static bool has_n(const AuDosNames *t, const char *name, size_t n)
{
    for (size_t i = 0; i < t->n; i++)
        if (!strncmp(t->e[i].name, name, n) && !t->e[i].name[n])
            return true;
    return false;
}

static bool add_n(AuDosNames *t, const char *name, size_t n)
{
    if (!keepable(name, n) || t->n >= AU_DOS_NAMES_COUNT_MAX || has_n(t, name, n))
        return false;
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 16;
        t->e = au_realloc(t->e, t->cap * sizeof *t->e);
    }
    AuDosNamesEntry *e = &t->e[t->n++];
    e->name = au_strndup(name, n);
    au_dos_name(e->name, e->dos);
    t->sorted = false;
    return true;
}

void au_dos_names_load(AuDosNames *t, const char *data, size_t len)
{
    size_t i = 0;
    while (i < len) {
        size_t j = i;
        while (j < len && data[j] != '\n')
            j++;
        size_t n = j - i;
        if (n && data[i + n - 1] == '\r')
            n--;
        if (memchr(data + i, 0, n) == NULL)
            add_n(t, data + i, n);
        i = j + 1;
    }
}

bool au_dos_names_add(AuDosNames *t, const char *name)
{
    return add_n(t, name, strlen(name));
}

bool au_dos_names_has(const AuDosNames *t, const char *name)
{
    return has_n(t, name, strlen(name));
}

static int dos_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        unsigned char x = upper((unsigned char)*a), y = upper((unsigned char)*b);
        if (x != y || !x)
            return x < y ? -1 : x > y;
    }
}

static int by_dos(const void *a, const void *b)
{
    const AuDosNamesEntry *x = a, *y = b;
    int c = dos_cmp(x->dos, y->dos);
    return c ? c : strcmp(x->name, y->name);
}

const char *au_dos_names_find(AuDosNames *t, const char *dos)
{
    if (!t->sorted) {
        if (t->n > 1)
            qsort(t->e, t->n, sizeof *t->e, by_dos);
        t->sorted = true;
    }
    /* The first entry with that name: two long names that share one keep
     * the first in order, as the file is one file. */
    size_t lo = 0, hi = t->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (dos_cmp(t->e[mid].dos, dos) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < t->n && !dos_cmp(t->e[lo].dos, dos) ? t->e[lo].name : NULL;
}

void au_dos_names_free(AuDosNames *t)
{
    for (size_t i = 0; i < t->n; i++)
        au_free(t->e[i].name);
    au_free(t->e);
    memset(t, 0, sizeof *t);
}

/* ---- Downloads ---- */

/* Up to cap of s's characters that MS-DOS allows, in capitals; *lost is
 * set when any is dropped or cut. */
static size_t clean(const char *s, size_t n, char *out, size_t cap, bool *lost)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = upper((unsigned char)s[i]);
        if (!dos_char(c)) {
            *lost = true;
            continue;
        }
        if (o == cap) {
            *lost = true;
            break;
        }
        out[o++] = (char)c;
    }
    out[o] = 0;
    return o;
}

bool au_dos_download_name(const char *name, bool (*taken)(void *ctx, const char *dos), void *ctx,
                          char out[AU_DOS_NAME_MAX])
{
    if (!name)
        name = "";
    size_t n = strlen(name);
    const char *dot = strrchr(name, '.');
    if (dot == name)
        dot = NULL; /* ".profile": all name */
    size_t bn = dot ? (size_t)(dot - name) : n;
    char base[9], ext[4];
    bool lost = false;
    size_t b = clean(name, bn, base, 8, &lost);
    if (dot)
        clean(dot + 1, n - bn - 1, ext, 3, &lost);
    else
        ext[0] = 0;
    if (!b) {
        memcpy(base, "DOWNLOAD", 9);
        b = 8;
        lost = true;
    }
    if (device_name(base, b)) {
        if (b == 8)
            b = 7;
        memmove(base + 1, base, b);
        base[0] = '_';
        base[++b] = 0;
        lost = true;
    }
    if (!lost) {
        snprintf(out, AU_DOS_NAME_MAX, "%s%s%s", base, ext[0] ? "." : "", ext);
        if (!taken || !taken(ctx, out))
            return true;
    }
    for (int k = 1; k <= 9999; k++) {
        char tail[7];
        int t = snprintf(tail, sizeof tail, "~%d", k);
        size_t keep = b + (size_t)t > 8 ? 8 - (size_t)t : b;
        snprintf(out, AU_DOS_NAME_MAX, "%.*s%s%s%s", (int)keep, base, tail, ext[0] ? "." : "", ext);
        if (!taken || !taken(ctx, out))
            return true;
    }
    out[0] = 0;
    return false;
}
