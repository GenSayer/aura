/* A small <dirent.h> over FindFirstFileA; see _nt_crt.h. */
#ifndef AU_NT_DIRENT_H
#define AU_NT_DIRENT_H
#include <_nt_crt.h>
struct dirent {
    char d_name[260];
};
typedef struct AuNtDir DIR;
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);
#endif
