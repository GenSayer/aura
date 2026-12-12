/* Content blocking in the Windows port: the blocklist set the loader
 * checks, the update manager (src/net/blocklist_store.c) and the files
 * of the compiled lists.
 *
 * Files: "Blocklists" in the profile folder holds one compiled file per
 * list (named by the list's id) and "Index". A file is written beside
 * the old one and renamed over it (au_win_write_file).
 *
 * A compiled list is one block of 0.5 to several MB, from the heap
 * through au_try_alloc: when there is no memory the list is not loaded,
 * and Preferences says so.
 *
 * Downloads start from au_win_blocking_idle only, at least
 * START_DELAY_MS after the network started and while no page loads, on
 * the main thread and through the same AuNet as pages. */
#include "win32.h"

#include "browser/app.h"
#include "browser/netlog.h"

#include <stdio.h>
#include <string.h>

#define START_DELAY_MS 4000
#define FILE_MAX (64L * 1024 * 1024)

static struct {
    AuBlocklist *bl;
    AuBlockManager *mgr;
    uint32_t started_ms;
    bool working;
} B;

/* ---- Files ---- */

/* The path of one of the folder's files; name NULL for the folder. */
static bool path_of(const char *name, char *out, size_t cap)
{
    const char *profile = au_win_profile_dir();
    if (!profile || !*profile)
        return false;
    int n = snprintf(out, cap, "%s\\%s%s%s", profile, AU_APP_FOLDER_BLOCKLISTS, name ? "\\" : "", name ? name : "");
    return n > 0 && (size_t)n < cap;
}

static bool bs_read(void *ctx, const char *name, const AuBlockMem *mem, uint8_t **data, size_t *len)
{
    char path[MAX_PATH];
    (void)ctx;
    if (!path_of(name, path, sizeof path))
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
    uint8_t *buf = NULL;
    if (size > 0 && size < FILE_MAX && fseek(f, 0, SEEK_SET) == 0) {
        bool own = mem && mem->alloc;
        buf = own ? mem->alloc(mem->ctx, (size_t)size) : au_try_alloc((size_t)size);
        if (buf && fread(buf, 1, (size_t)size, f) != (size_t)size) {
            if (own)
                mem->release(mem->ctx, buf);
            else
                au_free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    if (!buf)
        return false;
    *data = buf;
    *len = (size_t)size;
    return true;
}

static bool bs_write(void *ctx, const char *name, const void *data, size_t len)
{
    char dir[MAX_PATH], path[MAX_PATH];
    (void)ctx;
    return path_of(NULL, dir, sizeof dir) && path_of(name, path, sizeof path) && au_win_make_dirs(dir) &&
           au_win_write_file(path, data, len);
}

static void bs_remove(void *ctx, const char *name)
{
    char path[MAX_PATH];
    (void)ctx;
    if (path_of(name, path, sizeof path))
        DeleteFileA(path);
}

void au_win_block_store(AuBlockStore *out)
{
    out->ctx = NULL;
    out->read = bs_read;
    out->write = bs_write;
    out->remove = bs_remove;
}

/* ---- Life cycle ---- */

/* The model changed a blocking preference (Turn Off Blocking for This
 * Site). */
static void changed_by_model(void *ctx)
{
    (void)ctx;
    au_win_blocking_prefs_changed();
}

void au_win_blocking_start(AuNet *net, AuNetLoader *loader)
{
    AuBlockStore store;
    au_win_block_store(&store);
    B.bl = au_blocklist_new();
    B.mgr = au_block_manager_new(net, B.bl, &store, NULL);
    B.started_ms = au_win_ms();
    au_block_manager_apply_prefs(B.mgr, &au_win.browser->prefs);
    au_net_loader_set_blocklist(loader, B.bl);
    au_win.browser->blocking_changed = changed_by_model;
    au_win.browser->blocking_ctx = NULL;
}

void au_win_blocking_stop(void)
{
    if (!B.mgr)
        return;
    au_win.browser->blocking_changed = NULL;
    au_block_manager_free(B.mgr);
    au_blocklist_free(B.bl);
    memset(&B, 0, sizeof B);
}

void au_win_blocking_idle(bool loading)
{
    if (!B.mgr)
        return;
    bool early = au_win_ms() - B.started_ms < START_DELAY_MS;
    B.working = au_block_manager_idle(B.mgr, loading || early);
}

bool au_win_blocking_busy(void)
{
    return B.mgr && B.working;
}

void au_win_blocking_prefs_changed(void)
{
    if (B.mgr)
        au_block_manager_apply_prefs(B.mgr, &au_win.browser->prefs);
}

AuBlockManager *au_win_blocking_manager(void)
{
    return B.mgr;
}

void au_win_blocking_status(AuBuf *out)
{
    au_buf_puts(out, "\nContent blocking\n");
    if (!B.mgr) {
        au_report_kv(out, "State", "not started");
        return;
    }
    AuBlockStats s;
    AuBlockCompileStats c;
    au_blocklist_stats(B.bl, &s);
    au_block_manager_compile_stats(B.mgr, &c);
    au_report_kv(out, "State", "%s", au_blocklist_enabled(B.bl) ? "on" : "off");
    AuBuf n;
    au_buf_init(&n);
    au_put_count(&n, (unsigned long)s.entries);
    au_report_kv(out, "Lists", "%lu list%s, %s domains", (unsigned long)s.lists, s.lists == 1 ? "" : "s",
                 au_buf_cstr(&n));
    au_buf_free(&n);
    au_report_kv(out, "Memory", "%lu KB", (unsigned long)(s.bytes / 1024));
    au_report_kv(out, "Requests", "%lu checked, %lu blocked, %lu pages stopped", (unsigned long)s.checked,
                 (unsigned long)s.blocked, (unsigned long)s.navigations);
    if (c.id[0])
        au_report_kv(out, "Last list compiled",
                     "%s: %lu KB of text, fetch and parse %lu ms, merge %lu ms in %lu passes", c.id,
                     (unsigned long)(c.text_bytes / 1024), (unsigned long)c.download_ms, (unsigned long)c.merge_ms,
                     (unsigned long)c.merge_calls);
}
