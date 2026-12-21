/* 8.3 names for Win32s (src/platform/win32/dosnames_win.c): the profile's
 * names, the names files of its folders, and downloads. */
#include "dosnames_win.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "browser/app.h"
#include "browser/script_cache.h"

static int failures;
#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);  \
            failures++;                                                   \
        }                                                                 \
    } while (0)

static bool is_83(const char *s)
{
    const char *dot = strchr(s, '.');
    size_t b = dot ? (size_t)(dot - s) : strlen(s);
    size_t e = dot ? strlen(dot + 1) : 0;
    if (b < 1 || b > 8 || e > 3 || (dot && strchr(dot + 1, '.')))
        return false;
    for (const char *p = s; *p; p++)
        if (*p == '.' ? p != dot : !strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!#$%&'()-@^_`{}~", *p))
            return false;
    return true;
}

static const char *dos(const char *name)
{
    static char out[AU_DOS_NAME_MAX];
    au_dos_name(name, out);
    return out;
}

static void test_profile_names(void)
{
    /* Plain names keep their letters. */
    CHECK(!strcmp(dos("History"), "HISTORY"));
    CHECK(!strcmp(dos(AU_APP_FILE_HSTS), "HSTS"));
    CHECK(!strcmp(dos(AU_SCRIPT_CACHE_INDEX), "INDEX"));
    CHECK(!strcmp(dos("a1b2c3d4"), "A1B2C3D4"));
    /* The others: 8 characters, a tilde, no extension. */
    static const char *const names[] = {
        AU_APP_FILE_PREFS, AU_APP_FILE_BOOKMARKS, AU_APP_FILE_HISTORY, AU_APP_FILE_SESSION,
        AU_APP_FILE_DOWNLOADS, AU_APP_FILE_FAVICONS, AU_APP_FILE_RUNNING, AU_APP_FILE_COOKIES,
        AU_APP_FILE_HSTS, AU_APP_FILE_INTERMEDIATES, AU_APP_FILE_SCRIPT_HINTS, AU_APP_FILE_RANDOM_SEED,
        AU_APP_FOLDER_CACHE, AU_APP_FOLDER_LOCAL_STORAGE, AU_APP_FOLDER_BLOCKLISTS,
        AU_APP_FOLDER_SCRIPT_CACHE, "History (damaged)", "System Fonts.idx", "c0123456789abcdef",
        "c0123456789abcdee", "0123456789abcdef0123456789abcd", "con", "LPT1", "x.y", "~", "a~b",
        "\xc3\xa9t\xc3\xa9", AU_DOS_NAMES_FILE};
    size_t n = sizeof names / sizeof names[0];
    char out[sizeof names / sizeof names[0]][AU_DOS_NAME_MAX];
    for (size_t i = 0; i < n; i++) {
        au_dos_name(names[i], out[i]);
        CHECK(is_83(out[i]));
        CHECK(!strchr(out[i], '.'));
        CHECK(strcmp(out[i], AU_DOS_NAMES_FILE));
        for (size_t j = 0; j < i; j++)
            CHECK(strcmp(out[i], out[j]) || !strcmp(names[i], names[j]));
    }
    CHECK(!strcmp(dos("con"), dos("con"))); /* the same each time */
    CHECK(strchr(dos("con"), '~'));
    CHECK(strchr(dos(AU_APP_FOLDER_LOCAL_STORAGE), '~'));
    CHECK(!strncmp(dos(AU_APP_FOLDER_LOCAL_STORAGE), "LO~", 3));
    CHECK(au_dos_name_made(dos("c0123456789abcdef")) && au_dos_name_made(dos("con")) && au_dos_name_made(dos("~")));
    CHECK(au_dos_name_made("lo~s9zdq"));
    CHECK(!au_dos_name_made("HISTORY") && !au_dos_name_made("ANNUAL~1") && !au_dos_name_made("") &&
          !au_dos_name_made(AU_DOS_NAMES_FILE) && !au_dos_name_made("AB~1234.") && !au_dos_name_made("AB~12345.TXT"));
    /* ".tmp" and ".old" after any of them are still 8.3. */
    char tmp[AU_DOS_NAME_MAX + 4];
    snprintf(tmp, sizeof tmp, "%s.TMP", dos(AU_APP_FILE_BOOKMARKS));
    CHECK(is_83(tmp));
}

static void test_names_file(void)
{
    AuDosNames t = {0};
    static const char file[] = "Index\r\nc0123456789abcdef\n\nIndex\nbad\x01name\n"
                               "0123456789abcdef0123456789abcd";
    au_dos_names_load(&t, file, sizeof file - 1);
    CHECK(t.n == 3);
    CHECK(au_dos_names_has(&t, "Index"));
    CHECK(!au_dos_names_has(&t, "INDEX"));
    CHECK(au_dos_names_find(&t, "INDEX") && !strcmp(au_dos_names_find(&t, "INDEX"), "Index"));
    CHECK(au_dos_names_find(&t, "index") && !strcmp(au_dos_names_find(&t, "index"), "Index"));
    const char *c = dos("c0123456789abcdef");
    char lower[AU_DOS_NAME_MAX];
    for (size_t i = 0; i <= strlen(c); i++)
        lower[i] = (char)(c[i] >= 'A' && c[i] <= 'Z' ? c[i] - 'A' + 'a' : c[i]);
    CHECK(au_dos_names_find(&t, lower) && !strcmp(au_dos_names_find(&t, lower), "c0123456789abcdef"));
    CHECK(au_dos_names_find(&t, "NOSUCH") == NULL);
    /* Add: new names only; the search sees them. */
    CHECK(au_dos_names_add(&t, "c00000000000000ff"));
    CHECK(!au_dos_names_add(&t, "c00000000000000ff"));
    CHECK(!au_dos_names_add(&t, "Index"));
    CHECK(!au_dos_names_add(&t, ""));
    CHECK(!au_dos_names_add(&t, "a\nb"));
    char big[AU_DOS_NAMES_LONG_MAX + 2];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    CHECK(!au_dos_names_add(&t, big));
    big[AU_DOS_NAMES_LONG_MAX] = 0;
    CHECK(au_dos_names_add(&t, big));
    const char *f = au_dos_names_find(&t, dos("c00000000000000ff"));
    CHECK(f && !strcmp(f, "c00000000000000ff"));
    /* Many names, each found again. */
    char name[32];
    for (int i = 0; i < 2000; i++) {
        snprintf(name, sizeof name, "c%016x", (unsigned)i * 2654435761u);
        au_dos_names_add(&t, name);
    }
    int found = 0;
    for (int i = 0; i < 2000; i++) {
        snprintf(name, sizeof name, "c%016x", (unsigned)i * 2654435761u);
        const char *g = au_dos_names_find(&t, dos(name));
        found += g && !strcmp(g, name);
    }
    CHECK(found == 2000);
    au_dos_names_free(&t);
    CHECK(t.n == 0 && t.e == NULL);
    /* A file of nothing but newlines, and one without any. */
    au_dos_names_load(&t, "\n\n\r\n", 4);
    CHECK(t.n == 0);
    au_dos_names_load(&t, "abc", 3);
    CHECK(t.n == 1 && au_dos_names_has(&t, "abc"));
    au_dos_names_free(&t);
}

static const char *taken_list[8];

static bool taken(void *ctx, const char *name)
{
    (void)ctx;
    for (int i = 0; i < 8 && taken_list[i]; i++)
        if (!strcmp(taken_list[i], name))
            return true;
    return false;
}

static const char *dl(const char *name)
{
    static char out[AU_DOS_NAME_MAX];
    CHECK(au_dos_download_name(name, taken, NULL, out));
    CHECK(is_83(out));
    return out;
}

static void test_downloads(void)
{
    CHECK(!strcmp(dl("report.pdf"), "REPORT.PDF"));
    CHECK(!strcmp(dl("Annual Report 2026.pdf"), "ANNUAL~1.PDF"));
    CHECK(!strcmp(dl("archive.tar.gz"), "ARCHIV~1.GZ"));
    CHECK(!strcmp(dl("page.html"), "PAGE~1.HTM"));
    CHECK(!strcmp(dl("README"), "README"));
    CHECK(!strcmp(dl(".profile"), "PROFIL~1"));
    CHECK(!strcmp(dl(""), "DOWNLO~1"));
    CHECK(!strcmp(dl("\xc3\xa9t\xc3\xa9.txt"), "T~1.TXT"));
    CHECK(!strcmp(dl("\xe6\x97\xa5\xe6\x9c\xac.zip"), "DOWNLO~1.ZIP"));
    CHECK(!strcmp(dl("con.txt"), "_CON~1.TXT"));
    CHECK(!strcmp(dl("a.b.c.d"), "ABC~1.D"));
    taken_list[0] = "REPORT.PDF";
    taken_list[1] = "REPORT~1.PDF";
    CHECK(!strcmp(dl("report.pdf"), "REPORT~2.PDF"));
    taken_list[0] = "ANNUAL~1.PDF";
    taken_list[1] = NULL;
    CHECK(!strcmp(dl("Annual Report 2026.pdf"), "ANNUAL~2.PDF"));
    taken_list[0] = NULL;
    char out[AU_DOS_NAME_MAX];
    CHECK(au_dos_download_name(NULL, NULL, NULL, out) && !strcmp(out, "DOWNLO~1"));
}

int main(void)
{
    test_profile_names();
    test_names_file();
    test_downloads();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("dosnames: all passed\n");
    return 0;
}
