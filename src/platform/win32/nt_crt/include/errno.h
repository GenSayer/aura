/* C99 <errno.h>; see _nt_crt.h. The numbers are crtdll's. */
#ifndef _INC_ERRNO
#define _INC_ERRNO
#include <_nt_crt.h>
int *_errno(void);
#define errno (*_errno())
#define EPERM 1
#define ENOENT 2
#define EINTR 4
#define EIO 5
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENOSPC 28
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define ENOTEMPTY 41
#define EILSEQ 42
#endif
