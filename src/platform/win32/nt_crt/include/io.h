/* The low-level file calls of crtdll; see _nt_crt.h. */
#ifndef _INC_IO
#define _INC_IO
#include <_nt_crt.h>
int _access(const char *path, int mode);
int _chmod(const char *path, int mode);
int _close(int fd);
int _commit(int fd);
int _open(const char *path, int flags, ...);
int _read(int fd, void *buf, unsigned n);
int _unlink(const char *path);
int _write(int fd, const void *buf, unsigned n);
#include <stdint.h>
intptr_t _get_osfhandle(int fd);
#endif
