/* C99 <assert.h>; see _nt_crt.h. Included again after NDEBUG changes. */
#include <_nt_crt.h>
#undef assert
void _assert(const char *expr, const char *file, unsigned line);
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((void)((e) || (_assert(#e, __FILE__, __LINE__), 0)))
#endif
