/* C99 <time.h>; see _nt_crt.h. time_t is 32 bits, as crtdll's, and 64 on
 * 64-bit Windows, as msvcrt.dll's there. */
#ifndef _INC_TIME
#define _INC_TIME
#include <_nt_crt.h>
typedef long clock_t;
#define CLOCKS_PER_SEC 1000
struct tm {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
};
clock_t clock(void);
double difftime(time_t a, time_t b);
struct tm *gmtime(const time_t *t);
struct tm *localtime(const time_t *t);
time_t mktime(struct tm *tm);
size_t strftime(char *buf, size_t size, const char *fmt, const struct tm *tm);
time_t time(time_t *t);
#endif
