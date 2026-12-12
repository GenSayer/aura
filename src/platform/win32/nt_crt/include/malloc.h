/* The heap calls of crtdll; see _nt_crt.h. */
#ifndef _INC_MALLOC
#define _INC_MALLOC
#include <_nt_crt.h>
void *calloc(size_t n, size_t size);
void free(void *p);
void *malloc(size_t n);
void *realloc(void *p, size_t n);
size_t _msize(void *p);
#define alloca(n) __builtin_alloca(n) /* QuickJS-ng */
#endif
