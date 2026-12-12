/* The directory calls of crtdll; see _nt_crt.h. */
#ifndef _INC_DIRECT
#define _INC_DIRECT
#include <_nt_crt.h>
int _mkdir(const char *path);
int _rmdir(const char *path);
int _chdir(const char *path);
char *_getcwd(char *buf, int size);
#endif
