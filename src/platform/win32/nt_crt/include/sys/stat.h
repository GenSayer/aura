/* <sys/stat.h>: stat over FindFirstFileA (nt_crt.c), as the structure of
 * crtdll's own differs between its versions; see _nt_crt.h. */
#ifndef _INC_STAT
#define _INC_STAT
#include <sys/types.h>
#define S_IFMT 0xF000
#define S_IFDIR 0x4000
#define S_IFREG 0x8000
#define S_ISDIR(m) (((m)&S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m)&S_IFMT) == S_IFREG)
struct stat {
    unsigned st_mode;
    long st_size;
    time_t st_mtime;
};
int stat(const char *path, struct stat *st);
#endif
