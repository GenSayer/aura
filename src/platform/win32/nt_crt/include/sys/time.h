/* <sys/time.h>: gettimeofday (nt_crt.c); see _nt_crt.h. winsock.h has the
 * same structure: whichever comes second leaves it out. */
#ifndef AU_NT_SYS_TIME_H
#define AU_NT_SYS_TIME_H
#include <_nt_crt.h>
#if !defined(_WINSOCKAPI_) && !defined(_TIMEVAL_DEFINED)
#define AU_NT_TIMEVAL
#define _TIMEVAL_DEFINED /* MinGW-w64's winsock2.h (the ARM build) */
struct timeval {
    long tv_sec;
    long tv_usec;
};
#endif
int gettimeofday(struct timeval *tv, void *zone);
#endif
