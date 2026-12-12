/* The start of a windowed program on NT for RISC (docs/win32.md, "The C
 * runtime on RISC"): WinMain gets the command line without the program's
 * name, as Microsoft's start code gives it. */
#include <windows.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef AU_NT_MSVCRT
/* msvcrt.dll's form (the ARM build): a last argument for the new mode. */
__declspec(dllimport) int __getmainargs(int *argc, char ***argv, char ***envp, int wildcards, int *startinfo);
#define __GetMainArgs(c, v, e, w) __getmainargs(c, v, e, w, &(int){0})
#else
__declspec(dllimport) int __GetMainArgs(int *argc, char ***argv, char ***envp, int wildcards);
#endif

void WinMainCRTStartup(void) {
    int argc = 0;
    char **argv = NULL, **envp;
    nt_fp_init();
    __GetMainArgs(&argc, &argv, &envp, 0); /* crtdll's own start */
    char *p = GetCommandLineA();
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            p++;
        }
        if (*p) {
            p++;
        }
    } else {
        while ((unsigned char)*p > ' ') {
            p++;
        }
    }
    while (*p && (unsigned char)*p <= ' ') {
        p++;
    }
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    GetStartupInfoA(&si);
    int show = (si.dwFlags & STARTF_USESHOWWINDOW) ? si.wShowWindow : SW_SHOWDEFAULT;
    exit(WinMain(GetModuleHandleA(NULL), NULL, p, show));
}
