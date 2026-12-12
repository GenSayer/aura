/* Fonts and the rest of platform.h (win32.h).
 *
 * The system's TrueType faces come from the Windows font folder
 * (%WINDIR%\Fonts; SYSTEM32 on NT 3.51, which keeps them there),
 * registered lazily from an index: the first start reads each .ttf and
 * .ttc once to describe it (au_posix_font_index) and keeps the result as
 * "System Fonts.idx" in the profile, written again when the folder's
 * fonts change (their count or total size). The bundled faces in the
 * assets' fonts folder come after them, so a system face of the same
 * family wins, as on Linux. The generic families map to the faces
 * Windows itself uses for them, where present. */
#include "win32.h"

#include "platform/posix/posix.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INDEX_NAME "System Fonts.idx"
/* Change this when sfnt.c describes a face differently, so that an index
 * kept by an older Aura is made again. 2: condensed faces keep their own
 * family name. */
#define INDEX_RULES "2"

static AuPosixFontDir *system_dir, *bundled_dir;

static bool font_folder(char *out, size_t cap)
{
    char dir[MAX_PATH];
    UINT n = GetWindowsDirectoryA(dir, sizeof dir);
    if (n > 0 && n < sizeof dir && snprintf(out, cap, "%s\\Fonts", dir) < (int)cap) {
        DWORD a = GetFileAttributesA(out);
        if (a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY))
            return true;
    }
    n = GetSystemDirectoryA(dir, sizeof dir);
    return n > 0 && n < sizeof dir && snprintf(out, cap, "%s", dir) < (int)cap;
}

/* The folder's TrueType files, as one line, to tell when they change. */
static void signature(const char *dir, char *out, size_t cap)
{
    unsigned long count = 0, total = 0;
    static const char *const pats[] = {"*.ttf", "*.ttc"};
    for (int i = 0; i < 2; i++) {
        char pat[MAX_PATH + 8];
        snprintf(pat, sizeof pat, "%s\\%s", dir, pats[i]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do {
            count++;
            total += fd.nFileSizeLow;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    snprintf(out, cap, "# folder " INDEX_RULES " %s %lu %lu\n", dir, count, total);
}

static void add_system_fonts(AuFontSet *set)
{
    char dir[MAX_PATH], sig[MAX_PATH + 64], idx[MAX_PATH + 32];
    if (!font_folder(dir, sizeof dir))
        return;
    signature(dir, sig, sizeof sig);
    const char *profile = au_win_profile_dir();
    bool cache = profile && *profile && snprintf(idx, sizeof idx, "%s\\%s", profile, INDEX_NAME) < (int)sizeof idx;
    char *text = NULL;
    size_t len = 0;
    if (cache && au_platform_read_file(idx, &text, &len) && (len < strlen(sig) || memcmp(text, sig, strlen(sig)))) {
        au_free(text);
        text = NULL;
    }
    if (!text) {
        AuBuf b;
        au_buf_init(&b);
        au_buf_append(&b, sig, strlen(sig));
        au_posix_font_index(dir, &b);
        if (cache)
            au_win_write_file(idx, b.data, b.len);
        text = au_buf_take(&b, &len);
    }
    system_dir = au_posix_add_font_index(set, dir, text, len, 0);
    au_free(text);
}

static void map_generic(AuFontSet *set, AuGenericFamily g, const char *const *names)
{
    for (; *names; names++)
        if (au_fontset_has_family(set, *names, strlen(*names))) {
            au_fontset_set_generic(set, g, *names);
            return;
        }
}

void au_platform_load_fonts(AuFontSet *set)
{
    if (!getenv("AURA_NO_SYSTEM_FONTS"))
        add_system_fonts(set);
    char dir[MAX_PATH + 16];
    if (au_win_asset_path("fonts", dir, sizeof dir))
        bundled_dir = au_posix_add_font_dir(set, dir, AU_FONT_BUNDLED);
    if (system_dir && au_posix_font_dir_count(system_dir)) {
        static const char *const serif[] = {"Times New Roman", NULL};
        static const char *const sans[] = {"Arial", NULL};
        static const char *const mono[] = {"Consolas", "Courier New", NULL};
        static const char *const ui[] = {"Segoe UI", "Tahoma", "Arial", NULL};
        map_generic(set, AU_GENERIC_SERIF, serif);
        map_generic(set, AU_GENERIC_SANS_SERIF, sans);
        map_generic(set, AU_GENERIC_MONOSPACE, mono);
        map_generic(set, AU_GENERIC_SYSTEM_UI, ui);
    }
}

void au_win_fonts_free(void)
{
    au_posix_font_dir_free(system_dir);
    au_posix_font_dir_free(bundled_dir);
    system_dir = bundled_dir = NULL;
}

/* The engine does not call these; the port paints through AuPresent. */
AuSurface *au_platform_window_surface(void)
{
    AuWin *w = au_win_front();
    return w ? w->surf : NULL;
}

void au_platform_present(int x, int y, int w, int h)
{
    AuWin *win = au_win_front();
    if (win && win->page) {
        RECT r = {x, y, x + w, y + h};
        InvalidateRect(win->page, &r, FALSE);
    }
}
