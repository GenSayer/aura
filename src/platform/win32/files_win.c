/* Files (win32.h): whole-file reads, safe writes, the application
 * services' files (browser/app.h) over the profile folder, the assets
 * folder, and text and paths between UTF-8 and the ANSI code page.
 *
 * The profile is %APPDATA%\Aura where the shell can say where that is
 * (SHGetSpecialFolderPathA, shell32 4.71 and later), else a Profile folder
 * beside Aura.exe; $AURA_PROFILE overrides both. A safe write goes to
 * NAME.tmp, then replaces NAME: with MoveFileExA where it works (NT),
 * else by moving the old file to NAME.old, the new one into place, and
 * deleting the old (Windows 95 has neither MoveFileEx nor ReplaceFile).
 *
 * On Win32s every name in the profile is its 8.3 name (dosnames_win.h),
 * and each folder keeps the long names written in it, which a listing
 * gives back. */
#include "win32.h"

#include "dosnames_win.h"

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

/* path with suffix (".tmp" or ".old") after it; on Win32s, where a name
 * has one dot at most, ~AURA with it in path's folder, which is safe as
 * a write is over before the next begins. */
static bool side_path(const char *path, const char *suffix, char *out, size_t cap)
{
    int n;
    if (au_win.win32s) {
        const char *slash = strrchr(path, '\\');
        const char *fwd = strrchr(path, '/');
        if (fwd && (!slash || fwd > slash))
            slash = fwd;
        int dir = slash ? (int)(slash - path) + 1 : 0;
        n = snprintf(out, cap, "%.*s~AURA%s", dir, path, suffix);
    } else {
        n = snprintf(out, cap, "%s%s", path, suffix);
    }
    return n > 0 && (size_t)n < cap;
}

void au_win_short_suggestion(char *name, size_t cap)
{
    char dos[AU_DOS_NAME_MAX];
    if (!au_win.win32s || !*name || !au_dos_download_name(name, NULL, NULL, dos) || strlen(dos) >= cap)
        return;
    memcpy(name, dos, strlen(dos) + 1);
}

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
    if (!side_path(to, ".old", old, sizeof old))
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
    if (!side_path(path, ".tmp", tmp, sizeof tmp))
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

/* name, or on Win32s its 8.3 name in buf. */
static const char *disk_name(const char *name, char buf[AU_DOS_NAME_MAX])
{
    if (!au_win.win32s || !name || !*name)
        return name;
    au_dos_name(name, buf);
    return buf;
}

bool au_win_profile_path(const char *folder, const char *name, char *out, size_t cap)
{
    char fb[AU_DOS_NAME_MAX], nb[AU_DOS_NAME_MAX];
    if (!profile[0])
        return false;
    folder = disk_name(folder, fb);
    name = disk_name(name, nb);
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

/* Win32s: the long names of the profile's folders, read from each
 * folder's AU_DOS_NAMES_FILE when first needed. A profile has few
 * folders; past NAME_TABLES, names in another one are not kept. */
#define NAME_TABLES 8
#define NAMES_SAVE_MS 3000
static struct {
    char dir[MAX_PATH * 2];
    AuDosNames t;
    AuBuf unsaved; /* lines the file does not have yet */
} names[NAME_TABLES];
static int n_names;
static uint32_t unsaved_ms; /* when the oldest of them came, or 0 */

static bool names_path(const char *dir, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s\\%s", dir, AU_DOS_NAMES_FILE);
    return n > 0 && (size_t)n < cap;
}

static AuDosNames *names_of(const char *folder, char *dir, size_t cap)
{
    if (!au_win_profile_path(folder, NULL, dir, cap))
        return NULL;
    for (int i = 0; i < n_names; i++)
        if (!strcmp(names[i].dir, dir))
            return &names[i].t;
    char file[MAX_PATH * 2 + 16];
    if (n_names == NAME_TABLES || strlen(dir) >= sizeof names[0].dir || !names_path(dir, file, sizeof file))
        return NULL;
    AuDosNames *t = &names[n_names].t;
    memcpy(names[n_names].dir, dir, strlen(dir) + 1);
    n_names++;
    char *data;
    size_t len;
    if (au_platform_read_file(file, &data, &len)) {
        au_dos_names_load(t, data, len);
        au_free(data);
    }
    return t;
}

void au_win_names_flush(bool now)
{
    if (!unsaved_ms || (!now && au_win_ms() - unsaved_ms < NAMES_SAVE_MS))
        return;
    unsaved_ms = 0;
    for (int i = 0; i < n_names; i++) {
        AuBuf *u = &names[i].unsaved;
        char file[MAX_PATH * 2 + 16];
        FILE *fp = u->len && names_path(names[i].dir, file, sizeof file) ? fopen(file, "ab") : NULL;
        if (fp) {
            fwrite(u->data, 1, u->len, fp);
            fclose(fp);
        }
        au_buf_free(u);
    }
}

/* Keeps name, about to be written in folder, for the listing. Opening a
 * file costs 30 ms and more on Windows 3.1, so the names of a loading
 * page's files are saved together (au_win_names_flush). */
static void remember(const char *folder, const char *name)
{
    char dir[MAX_PATH * 2];
    if (!au_win.win32s || !folder || !name)
        return;
    AuDosNames *t = names_of(folder, dir, sizeof dir);
    if (!t || au_dos_names_has(t, name) || !au_dos_names_add(t, name))
        return;
    for (int i = 0; i < n_names; i++)
        if (t == &names[i].t) {
            au_buf_append(&names[i].unsaved, name, strlen(name));
            au_buf_append(&names[i].unsaved, "\r\n", 2);
        }
    if (!unsaved_ms)
        unsaved_ms = au_win_ms() | 1;
}

static bool h_read(void *ctx, const char *folder, const char *name, AuBuf *out, size_t max)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (!au_win_profile_path(folder, name, path, sizeof path) || !is_file(path))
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
    if (!au_win_profile_path(folder, name, path, sizeof path))
        return false;
    remember(folder, name);
    return au_win_write_file(path, data, len);
}

static bool h_rename(void *ctx, const char *folder, const char *name, const char *new_name)
{
    char from[MAX_PATH * 2], to[MAX_PATH * 2];
    (void)ctx;
    if (!au_win_profile_path(folder, name, from, sizeof from) || !au_win_profile_path(folder, new_name, to, sizeof to))
        return false;
    remember(folder, new_name);
    return replace_file(from, to);
}

static void h_remove(void *ctx, const char *folder, const char *name)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (au_win_profile_path(folder, name, path, sizeof path))
        DeleteFileA(path);
}

static bool h_exists(void *ctx, const char *folder, const char *name)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    return au_win_profile_path(folder, name, path, sizeof path) && GetFileAttributesA(path) != 0xFFFFFFFF;
}

static bool h_make_folder(void *ctx, const char *folder)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (!au_win_profile_path(folder, NULL, path, sizeof path))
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

typedef struct Listed {
    char *name;
    size_t size;
    uint32_t mtime;
} Listed;

/* The folder's files are found first and given to each after, so that
 * each can write and remove files in it. */
static void h_list(void *ctx, const char *folder, void (*each)(void *, const char *, size_t, uint32_t), void *ec)
{
    char dir[MAX_PATH * 2], pattern[MAX_PATH * 2 + 4];
    (void)ctx;
    if (!au_win_profile_path(folder, NULL, dir, sizeof dir) || snprintf(pattern, sizeof pattern, "%s\\*", dir) >= (int)sizeof pattern)
        return;
    char nd[MAX_PATH * 2];
    AuDosNames *tab = au_win.win32s && folder ? names_of(folder, nd, sizeof nd) : NULL;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    Listed *l = NULL;
    size_t n = 0, cap = 0, n_known = 0;
    AuBuf known;
    au_buf_init(&known);
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')
            continue;
        if (tab && !_stricmp(fd.cFileName, AU_DOS_NAMES_FILE))
            continue;
        if (has_suffix(fd.cFileName, ".tmp") || has_suffix(fd.cFileName, ".old")) {
            char path[MAX_PATH * 3];
            if (snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName) < (int)sizeof path)
                DeleteFileA(path); /* an interrupted write */
            continue;
        }
        uint64_t t = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
        const char *name = fd.cFileName;
        const char *full = tab ? au_dos_names_find(tab, name) : NULL;
        if (tab && !full && au_dos_name_made(name)) {
            /* Its long name was lost (a crash before the names were
             * saved), so nothing can ask for it again. */
            char path[MAX_PATH * 3];
            if (snprintf(path, sizeof path, "%s\\%s", dir, name) < (int)sizeof path)
                DeleteFileA(path);
            continue;
        }
        if (full) {
            name = full;
            au_buf_append(&known, full, strlen(full));
            au_buf_append(&known, "\r\n", 2);
            n_known++;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            l = au_realloc(l, cap * sizeof *l);
        }
        l[n].name = au_strndup(name, strlen(name));
        l[n].size = (size_t)fd.nFileSizeLow;
        l[n].mtime = (uint32_t)(t / 10000000u - 11644473600u);
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    /* Win32s: the names file forgets removed files once they are most of
     * it. */
    char file[MAX_PATH * 2 + 16];
    if (tab && tab->n > 64 && tab->n > 2 * n_known && names_path(nd, file, sizeof file) &&
        au_win_write_file(file, known.data ? known.data : "", known.len)) {
        for (int i = 0; i < n_names; i++)
            if (tab == &names[i].t)
                au_buf_free(&names[i].unsaved); /* the new file has them */
        au_dos_names_free(tab);
        au_dos_names_load(tab, known.data ? known.data : "", known.len);
    }
    au_buf_free(&known);
    for (size_t i = 0; i < n; i++) {
        each(ec, l[i].name, l[i].size, l[i].mtime);
        au_free(l[i].name);
    }
    au_free(l);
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

static int64_t c_wall_ms(void *ctx)
{
    FILETIME ft;
    (void)ctx;
    au_win_file_time(&ft);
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

/* rel with each name cut to 8 characters and 3 for the extension, as
 * tools/short-fonts.py names the files for Windows 3.1. */
static bool short_path(const char *rel, char *out, size_t cap)
{
    size_t o = 0;
    while (*rel) {
        size_t n = strcspn(rel, "/"), dot = 0;
        for (size_t i = 0; i < n; i++)
            if (rel[i] == '.')
                dot = i;
        size_t base = dot ? dot : n, ext = dot ? n - dot : 0;
        base = base > 8 ? 8 : base;
        ext = ext > 4 ? 4 : ext;
        if (o + base + ext + 2 > cap)
            return false;
        memcpy(out + o, rel, base);
        memcpy(out + o + base, rel + dot, ext);
        o += base + ext;
        rel += n;
        if (*rel == '/')
            out[o++] = *rel++;
    }
    out[o] = 0;
    return true;
}

bool au_win_asset_path(const char *rel, char *out, size_t cap)
{
    char cut[MAX_PATH];
    if (!au_win.assets[0])
        return false;
    if (au_win.win32s) {
        if (!short_path(rel, cut, sizeof cut))
            return false;
        rel = cut;
    }
    int n = snprintf(out, cap, "%s\\%s", au_win.assets, rel);
    if (n <= 0 || (size_t)n >= cap)
        return false;
    for (char *p = out; *p; p++)
        if (*p == '/')
            *p = '\\';
    return true;
}
