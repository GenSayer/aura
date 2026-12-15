/* Included before everything in the IA-64 build
 * (cmake/win32-ia64.toolchain.cmake). MinGW-w64's headers still know IA-64
 * but for its cache line and the types of its unwind calls, which Aura
 * does not make; winnt.h wants them, whichever header brings it in. */
#ifndef AU_NT_IA64_H
#define AU_NT_IA64_H
#ifndef SYSTEM_CACHE_ALIGNMENT_SIZE
#define SYSTEM_CACHE_ALIGNMENT_SIZE 128
#endif
typedef struct _FRAME_POINTERS {
    unsigned long long MemoryStackFp;
    unsigned long long BackingStoreFp;
} FRAME_POINTERS, *PFRAME_POINTERS;
typedef struct _KNONVOLATILE_CONTEXT_POINTERS *PKNONVOLATILE_CONTEXT_POINTERS;
#endif
