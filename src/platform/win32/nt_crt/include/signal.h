/* C99 <signal.h>; see _nt_crt.h. */
#ifndef _INC_SIGNAL
#define _INC_SIGNAL
typedef int sig_atomic_t;
#define SIGINT 2
#define SIGILL 4
#define SIGFPE 8
#define SIGSEGV 11
#define SIGTERM 15
#define SIGABRT 22
#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
void (*signal(int sig, void (*handler)(int)))(int);
#endif
