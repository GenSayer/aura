/* The period SDK's <windows.h> (comp/*_SDK). Its headers
 * ask for Microsoft's compiler by _MSC_VER, which the build otherwise
 * hides so that the engine and third-party code take their GNU C paths
 * (cmake/winnt-risc.cmake). */
#ifndef AU_NT_WINDOWS_H
#define AU_NT_WINDOWS_H
#include <_nt_crt.h>
#ifdef AU_NT_MINGW_HEADERS
/* The ARM and IA-64 builds (cmake/win32-arm.toolchain.cmake,
 * cmake/win32-ia64.toolchain.cmake) and those without an SDK
 * (AURA_NT_NO_SDK, cmake/winnt-risc.cmake): MinGW-w64's headers,
 * which take GNU C as it is and need none of what follows. */
#ifndef STRICT
#define STRICT
#endif
#include_next <windows.h>
#ifdef AU_NT_RISC_H
/* As the period SDKs have it: without raw input, which came with XP. */
#undef QS_ALLINPUT
#define QS_ALLINPUT (QS_INPUT | QS_POSTMESSAGE | QS_TIMER | QS_PAINT | QS_HOTKEY | QS_SENDMESSAGE)
#undef QS_INPUT
#define QS_INPUT (QS_MOUSE | QS_KEY)
#endif
#else
/* Handles and window procedures with types of their own, as MinGW-w64's
 * headers have by default. */
#ifndef STRICT
#define STRICT
#endif
#pragma push_macro("_MSC_VER")
#undef _MSC_VER
#define _MSC_VER 1100
/* The SDK declares the interlocked calls of these processors as compiler
 * intrinsics, with types Clang refuses: give its declarations other names
 * (Aura uses none of them). */
#define _InterlockedIncrement au_sdk_InterlockedIncrement
#define _InterlockedDecrement au_sdk_InterlockedDecrement
#define _InterlockedExchange au_sdk_InterlockedExchange
#define _InterlockedCompareExchange au_sdk_InterlockedCompareExchange
#define _InterlockedExchangeAdd au_sdk_InterlockedExchangeAdd
#define _InterlockedExchangePointer au_sdk_InterlockedExchangePointer
#define _InterlockedCompareExchangePointer au_sdk_InterlockedCompareExchangePointer
#ifdef AU_NT_TIMEVAL /* sys/time.h came first */
#define timeval au_sdk_timeval
#endif
/* PowerPC: winnt.h reads the thread's block from register 13 with an
 * intrinsic of Microsoft's compiler. */
#if defined(_M_PPC) && !defined(__gregister_get)
static __inline unsigned au_nt_r13(void) {
    unsigned v;
    __asm__("mr %0, 13" : "=r"(v));
    return v;
}
#define __gregister_get(n) au_nt_r13()
#endif
/* Not marked as imports in the SDK, so calls would go through thunks in
 * the import libraries; on PowerPC those reach 32 KB only, less than the
 * size of Aura's constants. Declared again below. */
#define GetOpenFileNameA au_sdk_GetOpenFileNameA
#define GetSaveFileNameA au_sdk_GetSaveFileNameA
#define FindTextA au_sdk_FindTextA
#define __WSAFDIsSet au_sdk_WSAFDIsSet
#define AU_NT_IN_SDK
#include_next <windows.h>
#undef AU_NT_IN_SDK
#undef GetOpenFileNameA
#undef GetSaveFileNameA
#undef FindTextA
#undef __WSAFDIsSet
#include <commdlg.h>
__declspec(dllimport) BOOL WINAPI GetOpenFileNameA(LPOPENFILENAMEA of);
__declspec(dllimport) BOOL WINAPI GetSaveFileNameA(LPOPENFILENAMEA of);
__declspec(dllimport) HWND WINAPI FindTextA(LPFINDREPLACEA fr);
#if defined(_WINSOCKAPI_) || defined(_WINSOCK2API_)
__declspec(dllimport) int WINAPI __WSAFDIsSet(SOCKET s, fd_set *set);
#endif
#undef timeval
#undef _InterlockedIncrement
#undef _InterlockedDecrement
#undef _InterlockedExchange
#undef _InterlockedCompareExchange
#undef _InterlockedExchangeAdd
#undef _InterlockedExchangePointer
#undef _InterlockedCompareExchangePointer
/* rpcndr.h's names for IDL types. */
#undef small
#undef hyper
#pragma pop_macro("_MSC_VER")
#include <nt_sdk_fill.h>
#endif /* AU_NT_MINGW_HEADERS */
#endif
