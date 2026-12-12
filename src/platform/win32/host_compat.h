/* Included before every file of the host tool and the tests when they
 * are built on Windows (comp/x64, docs/win32.md "To test"; the top
 * CMakeLists.txt adds it with -include). It gives MinGW the few POSIX
 * calls they use that it lacks or spells differently. Aura.exe and the
 * engine never see it. */
#ifndef AURA_HOST_COMPAT_H
#define AURA_HOST_COMPAT_H

/* gmtime_r and localtime_r in MinGW's time.h. */
#ifndef _POSIX_THREAD_SAFE_FUNCTIONS
#define _POSIX_THREAD_SAFE_FUNCTIONS 200112L
#endif

#include <direct.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* mkdir takes no mode on Windows. */
#define mkdir(path, mode) _mkdir(path)

static inline int au_compat_setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && getenv(name))
        return 0;
    return _putenv_s(name, value) ? -1 : 0;
}
#define setenv au_compat_setenv

static inline char *au_compat_strndup(const char *s, size_t n)
{
    size_t len = strnlen(s, n);
    char *d = (char *)malloc(len + 1);
    if (d) {
        memcpy(d, s, len);
        d[len] = 0;
    }
    return d;
}
#define strndup au_compat_strndup

#endif
