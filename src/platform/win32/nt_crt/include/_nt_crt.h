/* Shared by the C headers of this folder: the C runtime for Windows NT on
 * Alpha, MIPS and PowerPC (docs/win32.md, "The C runtime on RISC"). The
 * functions come from the system's crtdll.dll (../crtdll.def) and, for what
 * that lacks of C99, from ../nt_crt.c. */
#ifndef AU_NT_CRT_H
#define AU_NT_CRT_H
#define __NT_CRT__ 1
#include <stddef.h>
#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
#ifdef _WIN64
typedef long long time_t; /* msvcrt.dll's on 64-bit Windows (IA-64) */
#else
typedef long time_t;
#endif
#endif
#ifndef _WCTYPE_T_DEFINED
#define _WCTYPE_T_DEFINED
typedef unsigned short wint_t;
typedef unsigned short wctype_t;
#endif
#endif
