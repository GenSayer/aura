/* The start of a console program on NT for RISC (docs/win32.md, "The C
 * runtime on RISC"). In a file of its own, so that only a program with a
 * main links it. */
#include <math.h>
#include <stdlib.h>

#ifdef AU_NT_MSVCRT
/* msvcrt.dll's form (the ARM build): a last argument for the new mode. */
__declspec(dllimport) int __getmainargs(int *argc, char ***argv, char ***envp, int wildcards, int *startinfo);
#define __GetMainArgs(c, v, e, w) __getmainargs(c, v, e, w, &(int){0})
#else
__declspec(dllimport) int __GetMainArgs(int *argc, char ***argv, char ***envp, int wildcards);
#endif

int main(int argc, char **argv);

void mainCRTStartup(void) {
    int argc = 0;
    char **argv = NULL, **envp;
    nt_fp_init();
    __GetMainArgs(&argc, &argv, &envp, 0);
    exit(main(argc, argv));
}
