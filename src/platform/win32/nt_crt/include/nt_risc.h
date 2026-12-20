/* Included before everything in the builds for NT on Alpha, MIPS and
 * PowerPC and for 64-bit Alpha that use no SDK (AURA_NT_NO_SDK,
 * cmake/winnt-risc.cmake). MinGW-w64's winnt.h never knew these
 * processors: this supplies the cache line and the types that its other
 * headers take pointers to. Aura uses none of them, so they are not the
 * system's layouts. */
#ifndef AU_NT_RISC_H
#define AU_NT_RISC_H
#ifndef SYSTEM_CACHE_ALIGNMENT_SIZE
#define SYSTEM_CACHE_ALIGNMENT_SIZE 64
#endif
typedef struct _CONTEXT CONTEXT, *PCONTEXT;
typedef struct _RUNTIME_FUNCTION RUNTIME_FUNCTION, *PRUNTIME_FUNCTION;
#endif
