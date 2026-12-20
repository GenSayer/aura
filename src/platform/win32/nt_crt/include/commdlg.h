/* <commdlg.h>: the 64-bit Alpha system's structures are packed, as its own
 * SDK has them; MinGW-w64 packs them on 32-bit Windows only, as later
 * 64-bit systems want. A test of the sizes is in nt_crt.c. */
#if defined(AU_NT_MINGW_HEADERS) && defined(_M_ALPHA64)
#include <prsht.h> /* which is not packed */
#include <pshpack1.h>
#include_next <commdlg.h>
#include <poppack.h>
#else
#include_next <commdlg.h>
#endif
