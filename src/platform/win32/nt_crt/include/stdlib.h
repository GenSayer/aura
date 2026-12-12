/* C99 <stdlib.h>; see _nt_crt.h. */
#ifndef _INC_STDLIB
#define _INC_STDLIB
#include <_nt_crt.h>
#include <limits.h>
#include <malloc.h>
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 0x7fff
#define _MAX_PATH 260
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256
typedef struct {
    int quot, rem;
} div_t;
void abort(void) __attribute__((noreturn));
int abs(int x);
int atexit(void (*f)(void));
double atof(const char *s);
int atoi(const char *s);
long atol(const char *s);
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
void exit(int code) __attribute__((noreturn));
void _exit(int code) __attribute__((noreturn));
char *getenv(const char *name);
long labs(long x);
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
int rand(void);
void srand(unsigned seed);
long strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
char *_fullpath(char *out, const char *path, size_t size);
int _putenv(const char *s);
/* nt_crt.c */
long long llabs(long long x);
double strtod(const char *s, char **end);
float strtof(const char *s, char **end);
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
#endif
