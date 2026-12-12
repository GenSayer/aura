/* C99 <string.h>; see _nt_crt.h. */
#ifndef _INC_STRING
#define _INC_STRING
#include <_nt_crt.h>
void *memchr(const void *p, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
char *strcat(char *d, const char *s);
char *strchr(const char *s, int c);
int strcmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);
size_t strcspn(const char *s, const char *set);
char *strerror(int e);
size_t strlen(const char *s);
char *strncat(char *d, const char *s, size_t n);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy(char *d, const char *s, size_t n);
char *strpbrk(const char *s, const char *set);
char *strrchr(const char *s, int c);
size_t strspn(const char *s, const char *set);
char *strstr(const char *s, const char *sub);
char *strtok(char *s, const char *sep);
char *_strdup(const char *s);
int _stricmp(const char *a, const char *b);
int _strnicmp(const char *a, const char *b, size_t n);
size_t wcslen(const wchar_t *s);
#define strdup _strdup
#define stricmp _stricmp
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#endif
