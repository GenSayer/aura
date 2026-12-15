/* <stdarg.h> (docs/win32.md, "The C runtime on RISC"): Clang's own, but
 * for Alpha built with the Clang before release 20261215.1
 * (AU_NT_ALPHA_OLD_CLANG). There its front end takes va_list for one
 * 4-byte pointer, while its code generator writes the pair Windows NT
 * uses: va_start would write past the variable, and a va_list passed to a
 * function would lose its offset. So the pair is declared here and the
 * builtins get its address. */
#if !defined(__alpha__) || !defined(AU_NT_ALPHA_OLD_CLANG)
#include_next <stdarg.h>
#elif !defined(AU_NT_STDARG_H)
#define AU_NT_STDARG_H
typedef struct {
    char *a0;   /* the saved integer arguments, the floating ones below */
    int offset; /* of the next argument */
} va_list;
typedef va_list __gnuc_va_list;
#define AU_NT_VA(ap) (*(__builtin_va_list *)(void *)&(ap))
#define va_start(ap, last) __builtin_va_start(AU_NT_VA(ap), last)
#define va_arg(ap, type) __builtin_va_arg(AU_NT_VA(ap), type)
#define va_end(ap) ((void)(ap))
#define va_copy(to, from) ((void)((to) = (from)))
#endif
