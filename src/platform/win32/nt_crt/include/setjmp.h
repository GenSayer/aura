/* setjmp is not provided on RISC (nothing that Aura builds calls it): the
 * compiler would have to treat it as the system's own. See _nt_crt.h. */
#ifndef _INC_SETJMP
#define _INC_SETJMP
#endif
