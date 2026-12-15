/* <sys/types.h>; see _nt_crt.h. */
#ifndef _INC_TYPES
#define _INC_TYPES
#include <_nt_crt.h>
typedef long off_t;
typedef long _off_t;
typedef __INTPTR_TYPE__ ssize_t; /* int, and 64 bits on 64-bit Windows */
typedef int pid_t;
#endif
