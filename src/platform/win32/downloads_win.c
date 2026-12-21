/* Download files (AuDownloadFiles for src/net/transfer.c), in the
 * download folder: the preference, else Downloads in the user's profile
 * folder (%USERPROFILE%, NT 4 and later), else Downloads beside the
 * profile. As on Linux, a download is written to "<id> <name>.part" and
 * renamed to its final name, made unique, when it completes. Nothing is
 * ever opened automatically. Names are UTF-8 inside Aura and ANSI on
 * disk. On Win32s the folder is DOWNLOAD, the partial file AU<id>.PRT
 * and the final name a readable 8.3 one (dosnames_win.h). */
#include "win32.h"

#include "dosnames_win.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct DlFile {
    FILE *fp;
} DlFile;

void au_win_download_folder(char *out, size_t cap)
{
    const char *pref = au_win.browser ? au_win.browser->prefs.download_folder : NULL;
    const char *home = getenv("USERPROFILE");
    int n;
    if (pref && *pref) {
        char *a = au_win_to_ansi(pref);
        n = snprintf(out, cap, "%s", a);
        au_free(a);
    } else if (home && *home) {
        n = snprintf(out, cap, "%s\\Downloads", home);
    } else {
        n = snprintf(out, cap, "%s\\%s", au_win.exe_dir, au_win.win32s ? "DOWNLOAD" : "Downloads");
    }
    if (n < 0 || (size_t)n >= cap)
        out[0] = 0; /* cut off, it would name another folder */
}

static void partial_path(const AuDownload *d, char *out, size_t cap)
{
    char dir[MAX_PATH];
    out[0] = 0;
    au_win_download_folder(dir, sizeof dir);
    if (!dir[0])
        return;
    if (au_win.win32s) {
        snprintf(out, cap, "%s\\AU%06lu.PRT", dir, (unsigned long)(d->id % 1000000));
        return;
    }
    char *name = au_win_to_ansi(d->filename ? d->filename : "download");
    snprintf(out, cap, "%s\\%lu %s.part", dir, (unsigned long)d->id, name);
    au_free(name);
}

static char *err_text(const char *what)
{
    char buf[256];
    DWORD e = GetLastError();
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL)
        snprintf(buf, sizeof buf, "The disk is full");
    else if (e == ERROR_ACCESS_DENIED || e == ERROR_WRITE_PROTECT)
        snprintf(buf, sizeof buf, "%s: permission denied", what);
    else
        snprintf(buf, sizeof buf, "%s (error %lu)", what, (unsigned long)e);
    return au_strndup(buf, strlen(buf));
}

static void *f_open(void *ctx, AuDownload *d, bool restart, int64_t *existing, char **error)
{
    char dir[MAX_PATH], path[MAX_PATH * 2];
    (void)ctx;
    au_win_download_folder(dir, sizeof dir);
    if (!dir[0]) {
        *error = au_strndup("The download folder's path is too long", 38);
        return NULL;
    }
    if (!au_win_make_dirs(dir)) {
        *error = err_text("Cannot make the download folder");
        return NULL;
    }
    partial_path(d, path, sizeof path);
    FILE *fp = fopen(path, restart ? "wb" : "ab");
    if (!fp) {
        *error = err_text("Cannot open the file");
        return NULL;
    }
    long pos = 0;
    if (fseek(fp, 0, SEEK_END) == 0)
        pos = ftell(fp);
    DlFile *f = au_calloc(sizeof *f);
    f->fp = fp;
    *existing = pos > 0 ? pos : 0;
    return f;
}

static bool f_write(void *ctx, void *file, const void *bytes, size_t len, char **error)
{
    DlFile *f = file;
    (void)ctx;
    if (fwrite(bytes, 1, len, f->fp) != len) {
        *error = err_text("Cannot write the file");
        return false;
    }
    return true;
}

static bool f_has_space(void *ctx, void *file, int64_t bytes)
{
    char dir[MAX_PATH], root[4];
    DWORD spc, bps, free_clusters, total;
    (void)ctx;
    (void)file;
    au_win_download_folder(dir, sizeof dir);
    if (!dir[0] || dir[1] != ':')
        return true;
    snprintf(root, sizeof root, "%c:\\", dir[0]);
    /* GetDiskFreeSpaceA reports at most 2 GB on Windows 95: enough to say
     * whether a download fits. */
    if (!GetDiskFreeSpaceA(root, &spc, &bps, &free_clusters, &total))
        return true;
    return (int64_t)spc * bps * free_clusters >= bytes + 64 * 1024;
}

static bool name_taken(void *ctx, const char *name)
{
    char path[MAX_PATH * 2];
    char *a = au_win_to_ansi(name);
    snprintf(path, sizeof path, "%s\\%s", (const char *)ctx, a);
    au_free(a);
    return GetFileAttributesA(path) != 0xFFFFFFFF;
}

static bool dos_taken(void *ctx, const char *dos)
{
    char path[MAX_PATH * 2];
    snprintf(path, sizeof path, "%s\\%s", (const char *)ctx, dos);
    return GetFileAttributesA(path) != 0xFFFFFFFF;
}

static bool f_close(void *ctx, void *file, AuDownload *d, bool complete, char **error)
{
    DlFile *f = file;
    (void)ctx;
    bool closed = fclose(f->fp) == 0;
    au_free(f);
    if (!complete)
        return true;
    if (!closed) {
        if (error)
            *error = err_text("Cannot finish the file");
        return false;
    }
    char dir[MAX_PATH], part[MAX_PATH * 2], done[MAX_PATH * 2], unique[128];
    au_win_download_folder(dir, sizeof dir);
    if (!dir[0]) {
        if (error)
            *error = au_strndup("The download folder's path is too long", 38);
        return false;
    }
    partial_path(d, part, sizeof part);
    if (au_win.win32s) {
        if (!au_dos_download_name(d->filename, dos_taken, dir, unique)) {
            if (error)
                *error = au_strndup("Every short name for the file is taken", 38);
            return false;
        }
    } else {
        au_hfs_sanitize(d->filename, name_taken, dir, unique, sizeof unique);
    }
    char *a = au_win_to_ansi(unique);
    snprintf(done, sizeof done, "%s\\%s", dir, a);
    au_free(a);
    if (!MoveFileA(part, done)) {
        if (error)
            *error = err_text("Cannot rename the file");
        return false;
    }
    if (strcmp(unique, d->filename)) {
        au_free(d->filename);
        d->filename = au_strndup(unique, strlen(unique));
    }
    return true;
}

static void f_remove(void *ctx, AuDownload *d)
{
    char path[MAX_PATH * 2];
    (void)ctx;
    if (!d->filename || !*d->filename)
        return;
    partial_path(d, path, sizeof path);
    DeleteFileA(path);
}

void au_win_download_files(AuDownloadFiles *out)
{
    out->ctx = NULL;
    out->open = f_open;
    out->write = f_write;
    out->has_space = f_has_space;
    out->close = f_close;
    out->remove = f_remove;
}

/* Programs and installers, for the warning before such a download. */
bool au_win_download_is_app(const char *name, const char *mime)
{
    static const char *const exts[] = {".exe", ".msi", ".bat", ".com", ".cmd", ".scr", ".pif",
                                       ".vbs", ".js",  ".jar", ".lnk", ".reg", ".hta", ".ps1"};
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (dot)
        for (size_t i = 0; i < sizeof exts / sizeof exts[0]; i++)
            if (!_stricmp(dot, exts[i]))
                return true;
    static const char *const types[] = {"application/x-msdownload", "application/x-ms-installer",
                                        "application/vnd.microsoft.portable-executable", "application/x-msi"};
    if (mime)
        for (size_t i = 0; i < sizeof types / sizeof types[0]; i++)
            if (!strcmp(mime, types[i]))
                return true;
    return false;
}
