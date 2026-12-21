/* 8.3 names for Win32s (docs/win32.md, "Win32s"). Windows 3.1 keeps the
 * names of MS-DOS: up to 8 characters, a dot and 3 more, in capitals, and
 * cuts a longer one without a word, so "Local Storage" and "Local Stuff"
 * would be one folder. Plain C without windows.h, so that the tests run
 * it anywhere (tests/win32/test_dosnames.c); files_win.c,
 * blocking_win.c, entropy_win.c, fonts_win.c and downloads_win.c use it
 * when au_win.win32s is set.
 *
 * A profile name the engine gives (src/browser/app.h, the caches' names)
 * becomes au_dos_name's: itself in capitals when it is a plain name of up
 * to 8 letters and digits, else up to 2 of its characters, a tilde and a
 * hash. Neither has an extension, so ".tmp" and ".old" can follow. The
 * engine lists the caches' folders and needs their names as it wrote
 * them, so each folder keeps the long names written in it in a file,
 * AU_DOS_NAMES_FILE, one a line; AuDosNames reads and searches it.
 *
 * A download keeps a readable name, as Windows 95 makes them:
 * "report.pdf" becomes REPORT.PDF, and "Annual Report 2026.pdf", which
 * does not fit, ANNUAL~1.PDF, or ANNUAL~2.PDF when that is taken. */
#ifndef AURA_DOSNAMES_WIN_H
#define AURA_DOSNAMES_WIN_H

#include <stdbool.h>
#include <stddef.h>

#define AU_DOS_NAME_MAX 13         /* 8, the dot, 3 and the NUL */
#define AU_DOS_NAMES_FILE "~NAMES" /* 6 characters: never one of au_dos_name's */
#define AU_DOS_NAMES_LONG_MAX 255  /* a longer name is not kept */
#define AU_DOS_NAMES_COUNT_MAX 65536

/* The 8.3 name for name, which is not empty. */
void au_dos_name(const char *name, char out[AU_DOS_NAME_MAX]);
/* Whether dos has the form of a name made with a hash (in any case). */
bool au_dos_name_made(const char *dos);

typedef struct AuDosNamesEntry {
    char *name;
    char dos[AU_DOS_NAME_MAX];
} AuDosNamesEntry;

typedef struct AuDosNames {
    AuDosNamesEntry *e;
    size_t n, cap;
    bool sorted; /* by dos, for au_dos_names_find */
} AuDosNames;

/* Zero AuDosNames is empty. Load adds the lines of a names file; a line
 * that is empty, too long, holds a control character or is there already
 * is skipped. */
void au_dos_names_load(AuDosNames *t, const char *data, size_t len);
/* Adds name: true when it was not known (the caller then appends it and
 * a newline to the file), false when it was or cannot be kept. */
bool au_dos_names_add(AuDosNames *t, const char *name);
bool au_dos_names_has(const AuDosNames *t, const char *name);
/* The long name whose au_dos_name is dos (in any case), or NULL. */
const char *au_dos_names_find(AuDosNames *t, const char *dos);
void au_dos_names_free(AuDosNames *t);

/* A readable 8.3 name for a download called name (UTF-8; anything but
 * ASCII letters, digits and the punctuation MS-DOS allows is dropped),
 * one that taken says is free. False when 9999 tries are all taken. */
bool au_dos_download_name(const char *name, bool (*taken)(void *ctx, const char *dos), void *ctx,
                          char out[AU_DOS_NAME_MAX]);

#endif
