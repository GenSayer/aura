/* <excpt.h>: the types the SDK's headers name; Aura uses no structured
 * exceptions here. See _nt_crt.h. */
#ifndef _INC_EXCPT
#define _INC_EXCPT
typedef enum _EXCEPTION_DISPOSITION {
    ExceptionContinueExecution,
    ExceptionContinueSearch,
    ExceptionNestedException,
    ExceptionCollidedUnwind
} EXCEPTION_DISPOSITION;
#endif
