/* Files (win32.h): whole-file reads, safe writes, the application
 * services' files (browser/app.h) over the profile folder, the assets
 * folder, and text and paths between UTF-8 and the ANSI code page.
 *
 * The profile is %APPDATA%\Aura where the shell can say where that is
 * (SHGetSpecialFolderPathA, shell32 4.71 and later), else a Profile folder
 * beside Aura.exe; $AURA_PROFILE overrides both. A safe write goes to
 * NAME.tmp, then replaces NAME: with MoveFileExA where it works (NT),
 * else by moving the old file to NAME.old, the new one into place, and
 * deleting the old (Windows 95 has neither MoveFileEx nor ReplaceFile). */
#include "win32.h"

#include "browser/url.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

AuWin32 au_win;

static char profile[MAX_PATH];

/* ---- Text ---- */

/* UTF-8 to UTF-16 and back by Aura's own code: MultiByteToWideChar
 * and WideCharToMultiByte know CP_UTF8 only from NT 4.0 and Windows 98,
 * so on Windows 95 and NT 3.51 they convert nothing. Malformed UTF-8
 * becomes U+FFFD; a lone surrogate becomes U+FFFD. */
WCHAR *au_win_utf8_to_wide(const char *utf8)
{
    size_t len = strlen(utf8), n = 0;
    WCHAR *w = au_alloc(sizeof *w * (len + 1)); /* never more units than bytes */
    for (size_t i = 0; i < len;) {
        size_t adv;
        uint32_t cp = au_utf8_decode(utf8 + i, len - i, &adv);
        i += adv;
        if (cp >= 0x10000 && cp <= 0x10FFFF) {
            cp -= 0x10000;
            w[n++] = (WCHAR)(0xD800 + (cp >> 10));
            w[n++] = (WCHAR)(0xDC00 + (cp & 0x3FF));
        } else {
            w[n++] = (WCHAR)(cp >= 0xD800 && cp <= 0xDFFF ? 0xFFFD : cp);
        }
    }
    w[n] = 0;
    return w;
}

char *au_win_wide_to_utf8(const WCHAR *w)
{
    AuBuf b;
    au_buf_init(&b);
    for (size_t i = 0; w[i]; i++) {
        uint32_t cp = w[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (w[i + 1] - 0xDC00u);
            i++;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        char out[4];
        au_buf_append(&b, out, (size_t)au_utf8_encode(cp, out));
    }
    size_t n;
    char *s = au_buf_take(&b, &n);
    return s ? s : au_strndup("", 0);
}

/* To and from the ANSI code page, through UTF-16. Characters the code
 * page lacks become its default character ("?"). */
char *au_win_to_ansi(const char *utf8)
{
    if (!utf8)
        return NULL;
    WCHAR *w = au_win_utf8_to_wide(utf8);
    int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    char *out = au_alloc(n > 0 ? (size_t)n : 1);
    if (n <= 0 || !WideCharToMultiByte(CP_ACP, 0, w, -1, out, n, NULL, NULL))
        out[0] = 0;
    au_free(w);
    return out;
}

char *au_win_from_ansi(const char *ansi)
{
    if (!ansi)
        return NULL;
    int wn = MultiByteToWideChar(CP_ACP, 0, ansi, -1, NULL, 0);
    if (wn <= 0)
        return au_strndup("", 0);
    WCHAR *w = au_alloc(sizeof *w * (size_t)wn);
    if (!MultiByteToWideChar(CP_ACP, 0, ansi, -1, w, wn))
        w[0] = 0;
    char *out = au_win_wide_to_utf8(w);
    au_free(w);
    return out;
}

/* "C:\a b\c.html" is file:///C:/a%20b/c.html. */
char *au_win_path_url(const char *path)
{
    AuBuf b;
    au_buf_init(&b);
    if (path[0] && path[1] == ':')
        au_buf_append(&b, "/", 1);
    for (const char *p = path; *p; p++)
        au_buf_append(&b, *p == '\\' ? "/" : p, 1);
    char *u8 = au_win_from_ansi(au_buf_cstr(&b));
    au_buf_free(&b);
    char *url = au_url_from_path(u8, '/');
    au_free(u8);
    /* A drive keeps its colon, which au_url_from_path writes as %3A. */
    if (url && path[0] && path[1] == ':' && strlen(url) >= 12 && !strncmp(url, "file:///", 8) && !strncmp(url + 9, "%3A", 3)) {
        url[9] = ':';
        memmove(url + 10, url + 12, strlen(url + 12) + 1);
    }
    return url;
}

char *au_win_url_path(const char *url)
{
    char *p = au_url_to_path(url, '\\');
    if (!p)
        return NULL;
    /* "\C:\a" is "C:\a". */
    if (p[0] == '\\' && p[1] && p[2] == ':')
        memmove(p, p + 1, strlen(p));
    char *ansi = au_win_to_ansi(p);
    au_free(p);
    return ansi;
}

/* ---- Files ---- */

bool au_platform_read_file(const char *path, char **data, size_t *len)
{
    /* The path of a file: URL, "/C:/a", names "C:/a". */
    if (path[0] == '/' && path[1] && path[2] == ':')
        path++;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    if (fseek(f, 0, SEEK_END) == 0) {
        long size = ftell(f);
        rewind(f);
        if (size > 0) {
            char *d = au_alloc((size_t)size + 1);
            size_t got = fread(d, 1, (size_t)size, f);
            int extra = fgetc(f);
            if (got == (size_t)size && extra == EOF && !ferror(f)) {
                fclose(f);
                d[got] = 0;
                *data = d;
                *len = got;
                return true;
            }
            au_free(d);
            rewind(f);
        }
    }
    AuBuf b;
    au_buf_init(&b);
    char chunk[16384];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0)
        au_buf_append(&b, chunk, n);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) {
        au_buf_free(&b);
        return false;
    }
    *data = au_buf_take(&b, len);
    return true;
}

static bool is_dir(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    return a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool is_file(const char *path)
{
    DWORD a = GetFileAttributesA(path);
    return a != 0xFFFFFFFF && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

typedef BOOL(WINAPI *MoveFileExFn)(LPCSTR, LPCSTR, DWORD);

/* Moves from over to, replacing a file to. */
static bool replace_file(const char *from, const char *to)
{
    static MoveFileExFn move_ex;
    static bool looked;
    if (!looked) {
        looked = true;
        move_ex = (MoveFileExFn)(void (*)(void))GetProcAddress(GetModuleHandleA("kernel32.dll"), "MoveFileExA");
    }
    /* Windows 95 exports MoveFileExA, but it fails there. */
    if (move_ex && move_ex(from, to, MOVEFILE_REPLACE_EXISTING))
        return true;
    if (!is_file(to))
        return MoveFileA(from, to) != 0;
    char old[MAX_PATH + 8];
    if (snprintf(old, sizeof old, "%s.old", to) >= (int)sizeof old)
        return false;
    DeleteFileA(old);
    if (!MoveFileA(to, old))
        return false;
    if (!MoveFileA(from, to)) {
        MoveFileA(old, to); /* put the old one back */
        return false;
    }
    DeleteFileA(old);
    return true;
}

bool au_win_write_file(const char *path, const void *data, size_t len)
{
    char tmp[MAX_PATH + 8];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return false;
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    if (!ok || !replace_file(tmp, path)) {
        DeleteFileA(tmp);
        return false;
    }
    return true;
}

bool au_win_make_dirs(const char *path)
{
    char p[MAX_PATH];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof p)
        return false;
    memcpy(p, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (p[i] != '\\' && p[i] != '/' && p[i] != 0)
            continue;
        if (i == 2 && p[1] == ':')
            continue; /* "C:" */
        char c = p[i];
        p[i] = 0;
        if (!is_dir(p))
            CreateDirectoryA(p, NULL);
        p[i] = c;
    }
    return is_dir(path);
}

/* ---- The application's files ---- */

static bool path_of(const char *folder, const char *name, char *out, size_t cap)
{
    if (!profile[0])
        return false;
    int n;
    if (!folder && !name)
        n = snprintf(out, cap, "%s", profile);
    else if (!folder)
        n = snprintf(out, cap, "%s\\%s", profile, name);
    else if (!name)
        n = snprintf(out, cap, "%s\\%s", profile, folder);
    else
        n = snprintf(out, cap, "%s\\%s\\%s", profile, folder, name);
    return n > 0 && (size_t)n < cap;
}

static bool h_read(void *ctx, const char *folder, const char *name, AuBuf *out, size_t max)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (!path_of(folder, name, path, sizeof path) || !is_file(path))
        return false;
    char *data;
    size_t len;
    if (!au_platform_read_file(path, &data, &len))
        return false;
    bool ok = len < max;
    if (ok)
        au_buf_append(out, data, len);
    au_free(data);
    return ok;
}

static bool h_write(void *ctx, const char *folder, const char *name, const void *data, size_t len)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    return path_of(folder, name, path, sizeof path) && au_win_write_file(path, data, len);
}

static bool h_rename(void *ctx, const char *folder, const char *name, const char *new_name)
{
    char from[MAX_PATH * 2], to[MAX_PATH * 2];
    (void)ctx;
    if (!path_of(folder, name, from, sizeof from) || !path_of(folder, new_name, to, sizeof to))
        return false;
    return replace_file(from, to);
}

static void h_remove(void *ctx, const char *folder, const char *name)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (path_of(folder, name, path, sizeof path))
        DeleteFileA(path);
}

static bool h_exists(void *ctx, const char *folder, const char *name)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    return path_of(folder, name, path, sizeof path) && GetFileAttributesA(path) != 0xFFFFFFFF;
}

static bool h_make_folder(void *ctx, const char *folder)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (!path_of(folder, NULL, path, sizeof path))
        return false;
    if (!is_dir(path))
        CreateDirectoryA(path, NULL);
    return is_dir(path);
}

static bool has_suffix(const char *s, const char *suf)
{
    size_t n = strlen(s), m = strlen(suf);
    return n >= m && !_stricmp(s + n - m, suf);
}

static void h_list(void *ctx, const char *folder, void (*each)(void *, const char *, size_t, uint32_t), void *ec)
{
    char dir[MAX_PATH * 2], pattern[MAX_PATH * 2 + 4];
    (void)ctx;
    if (!path_of(folder, NULL, dir, sizeof dir) || snprintf(pattern, sizeof pattern, "%s\\*", dir) >= (int)sizeof pattern)
        return;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')
            continue;
        if (has_suffix(fd.cFileName, ".tmp") || has_suffix(fd.cFileName, ".old")) {
            char path[MAX_PATH * 3];
            if (snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName) < (int)sizeof path)
                DeleteFileA(path); /* an interrupted write */
            continue;
        }
        uint64_t t = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        uint32_t mtime = (uint32_t)(t / 10000000u - 11644473600u);
        each(ec, fd.cFileName, (size_t)fd.nFileSizeLow, mtime);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static uint32_t c_ms(void *ctx)
{
    (void)ctx;
    return au_win_ms();
}

static uint32_t c_us(void *ctx)
{
    (void)ctx;
    return au_win_us();
}

static int64_t c_wall(void *ctx)
{
    (void)ctx;
    return au_win_wall_time();
}

static int32_t c_offset(void *ctx)
{
    (void)ctx;
    return au_win_utc_offset();
}

static int32_t c_offset_at(void *ctx, int64_t utc_ms)
{
    (void)ctx;
    return au_win_utc_offset_at(utc_ms);
}

static int64_t c_wall_ms(void *ctx)
{
    FILETIME ft;
    (void)ctx;
    GetSystemTimeAsFileTime(&ft);
    uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)(t / 10000u) - (int64_t)11644473600000;
}

typedef BOOL(WINAPI *SHGetSpecialFolderPathFn)(HWND, LPSTR, int, BOOL);

static bool choose_profile(void)
{
    const char *env = getenv("AURA_PROFILE");
    if (env && *env && strlen(env) < sizeof profile) {
        snprintf(profile, sizeof profile, "%s", env);
        return au_win_make_dirs(profile);
    }
    HMODULE shell = LoadLibraryA("shell32.dll");
    SHGetSpecialFolderPathFn get =
        shell ? (SHGetSpecialFolderPathFn)(void (*)(void))GetProcAddress(shell, "SHGetSpecialFolderPathA") : NULL;
    char appdata[MAX_PATH];
    if (get && get(NULL, appdata, 0x001a /* CSIDL_APPDATA */, TRUE) && strlen(appdata) + 6 < sizeof profile) {
        snprintf(profile, sizeof profile, "%s\\Aura", appdata);
        if (au_win_make_dirs(profile))
            return true;
    }
    if (snprintf(profile, sizeof profile, "%s\\Profile", au_win.exe_dir) >= (int)sizeof profile) {
        profile[0] = 0;
        return false;
    }
    return au_win_make_dirs(profile);
}

const char *au_win_profile_dir(void)
{
    return profile;
}

static void fill_port(AuAppPort *out)
{
    memset(out, 0, sizeof *out);
    out->files.read = h_read;
    out->files.write = h_write;
    out->files.rename = h_rename;
    out->files.remove = h_remove;
    out->files.exists = h_exists;
    out->files.make_folder = h_make_folder;
    out->files.list = h_list;
    out->ms = c_ms;
    out->us = c_us;
    out->wall_time = c_wall;
    out->utc_offset = c_offset;
    /* Script's Date from the Windows clock and zone: crtdll's localtime
     * knows only the TZ variable. */
    out->wall_ms = c_wall_ms;
    out->utc_offset_at = c_offset_at;
}

bool au_win_files_port(const char *root, AuAppPort *out)
{
    fill_port(out);
    if (strlen(root) >= sizeof profile)
        return false;
    snprintf(profile, sizeof profile, "%s", root);
    return au_win_make_dirs(profile);
}

bool au_win_files_init(AuAppPort *out)
{
    fill_port(out);
    if (!choose_profile()) {
        profile[0] = 0;
        return false;
    }
    return true;
}

/* ---- Assets ----
 * The first folder holding fonts\fonts.idx: $AURA_ASSETS, assets beside
 * Aura.exe, then the source tree the build came from. */

static bool try_assets(const char *dir)
{
    char idx[MAX_PATH + 32];
    size_t n = dir ? strlen(dir) : 0;
    if (!n || n >= sizeof au_win.assets)
        return false;
    snprintf(idx, sizeof idx, "%s\\fonts\\fonts.idx", dir);
    if (!is_file(idx))
        return false;
    memcpy(au_win.assets, dir, n + 1);
    return true;
}

void au_win_find_assets(void)
{
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (n > 0 && n < sizeof exe) {
        char *slash = strrchr(exe, '\\');
        if (slash)
            *slash = 0;
        snprintf(au_win.exe_dir, sizeof au_win.exe_dir, "%s", exe);
    } else {
        snprintf(au_win.exe_dir, sizeof au_win.exe_dir, ".");
    }
    au_win.assets[0] = 0;
    if (try_assets(getenv("AURA_ASSETS")))
        return;
    char dir[MAX_PATH + 8];
    snprintf(dir, sizeof dir, "%s\\assets", au_win.exe_dir);
    if (try_assets(dir))
        return;
#ifdef AURA_SOURCE_ASSETS
    if (try_assets(AURA_SOURCE_ASSETS))
        return;
#endif
}

bool au_win_asset_path(const char *rel, char *out, size_t cap)
{
    if (!au_win.assets[0])
        return false;
    int n = snprintf(out, cap, "%s\\%s", au_win.assets, rel);
    if (n <= 0 || (size_t)n >= cap)
        return false;
    for (char *p = out; *p; p++)
        if (*p == '/')
            *p = '\\';
    return true;
}
