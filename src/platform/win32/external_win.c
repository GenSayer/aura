/* Addresses for other programs (mailto: and the like), which a page can
 * make any text of. ShellExecute is given them, and it is not safe with
 * any text:
 *
 * - NT 3.51's and 4.0's shells copy the address into a short buffer
 *   without a check: a long one overwrites the return address. Windows
 *   95's cuts it (docs/win32.md, "Addresses for other programs").
 * - What is not a registered scheme is a path to it, so "c:\x.exe" would
 *   start a program.
 * - The program's command line has the address between quotes, at best.
 *
 * So only schemes registered as such go out, short enough, and escaped. */
#include "win32.h"

#include "browser/url.h"

#include <shellapi.h>

#include <stdio.h>
#include <string.h>

#define EXTERNAL_MAX_OLD 255  /* characters, before Windows 2000 */
#define EXTERNAL_MAX_NEW 2047 /* INTERNET_MAX_URL_LENGTH less its end */

/* Schemes Windows or Internet Explorer registers that run script, open
 * local files or help, or start parts of the system. */
static const char *const refused[] = {
    "data",  "file",      "hcp",    "help",    "ie.http", "iehistory", "ierss",  "its",  "javascript", "local", "mhtml",
    "mk",    "ms-cxh",    "ms-its", "ms-help", "ms-msdt", "res",       "search", "search-ms", "shell", "vbscript",
    "view-source", "ms-cxh-full", "ms-officecmd"};

char *au_win_external_arg(const char *url, size_t max)
{
    size_t n = au_url_scheme_len(url, strlen(url));
    if (n < 2 || n > 64) /* a single letter is a drive */
        return NULL;
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++)
        if (au_url_scheme_is(url, refused[i]))
            return NULL;
    AuBuf b;
    au_buf_init(&b);
    for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
        if (*p <= ' ' || *p >= 0x7F || strchr("\"\\<>^`|", *p))
            au_buf_printf(&b, "%%%02X", *p);
        else
            au_buf_append(&b, p, 1);
        if (b.len > max) {
            au_buf_free(&b);
            return NULL;
        }
    }
    char *s = au_strndup(au_buf_cstr(&b), b.len);
    au_buf_free(&b);
    return s;
}

/* A scheme has the value "URL Protocol" in its key, whatever is in it. */
bool au_win_scheme_registered(const char *url)
{
    char name[65];
    size_t n = au_url_scheme_len(url, strlen(url));
    if (!n || n >= sizeof name)
        return false;
    memcpy(name, url, n);
    name[n] = 0;
    HKEY k;
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, name, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS)
        return false;
    char v[8];
    DWORD type = 0, size = sizeof v;
    LONG r = RegQueryValueExA(k, "URL Protocol", NULL, &type, (BYTE *)v, &size);
    bool is = r == ERROR_SUCCESS || r == ERROR_MORE_DATA;
    RegCloseKey(k);
    return is;
}

bool au_win_open_external(HWND owner, const char *url)
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    bool modern = GetVersionExA(&v) && v.dwMajorVersion >= 5;
    char *a = au_win_external_arg(url, modern ? EXTERNAL_MAX_NEW : EXTERNAL_MAX_OLD);
    if (!a)
        return false;
    bool ok = au_win_scheme_registered(a) &&
              (INT_PTR)ShellExecuteA(owner, "open", a, NULL, NULL, SW_SHOWNORMAL) > 32;
    au_free(a);
    return ok;
}
