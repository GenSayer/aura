/* C99 <locale.h>; see _nt_crt.h. */
#ifndef _INC_LOCALE
#define _INC_LOCALE
#include <_nt_crt.h>
#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MONETARY 3
#define LC_NUMERIC 4
#define LC_TIME 5
char *setlocale(int category, const char *locale);
#endif
