/* Names the Win32 port uses that are newer than the August 1996 SDK of the
 * RISC builds. The functions are looked up at run time, so only their
 * types and constants are needed here. */
#ifndef AU_NT_SDK_FILL_H
#define AU_NT_SDK_FILL_H
#ifndef _BASETSD_H_ /* the 64-bit Alpha build's SDK has these */
typedef int INT_PTR;
typedef unsigned UINT_PTR;
typedef long LONG_PTR;
typedef unsigned long ULONG_PTR;
typedef unsigned long DWORD_PTR;
typedef unsigned long SIZE_T;
#endif

static __inline void *SecureZeroMemory(void *p, SIZE_T n) {
    volatile char *c = p;
    while (n--) {
        *c++ = 0;
    }
    return p;
}

#ifndef GWLP_WNDPROC
#define GWLP_WNDPROC GWL_WNDPROC
#define GWLP_USERDATA GWL_USERDATA
#define GetWindowLongPtrA GetWindowLongA
#define SetWindowLongPtrA SetWindowLongA
#endif

#ifndef SM_XVIRTUALSCREEN
#define SM_XVIRTUALSCREEN 76
#define SM_YVIRTUALSCREEN 77
#define SM_CXVIRTUALSCREEN 78
#define SM_CYVIRTUALSCREEN 79
#endif
#ifndef KEY_WOW64_64KEY
#define KEY_WOW64_64KEY 0x0100
#endif

/* commdlg.h: the structure still has the size that name stands for. */
#ifndef OPENFILENAME_SIZE_VERSION_400A
#define OPENFILENAME_SIZE_VERSION_400A (sizeof(OPENFILENAMEA))
#endif

/* commctrl.h: the same structures under their later names. */
#ifndef LVITEMA
#ifndef _WIN64
#define LVITEMA LV_ITEMA
#define LVCOLUMNA LV_COLUMNA
#define NMLVDISPINFOA LV_DISPINFOA
#define NMLISTVIEW NM_LISTVIEW
#define NMLVKEYDOWN LV_KEYDOWN
#define TCITEMA TC_ITEMA
#endif
#endif
#endif
