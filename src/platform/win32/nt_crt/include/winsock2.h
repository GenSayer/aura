/* <winsock2.h>: from the SDK's windows.h, so that the changes of
 * windows.h in this folder hold for it too. */
#if defined(AU_NT_IN_SDK) || defined(AU_NT_MINGW_HEADERS)
#include_next <winsock2.h>
#else
#include <windows.h>
#endif
