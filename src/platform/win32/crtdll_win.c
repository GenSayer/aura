/* atan and asin for the x86 builds over crtdll.dll (AURA_WIN32_CRT=crtdll,
 * docs/win32.md "Win32s"). MinGW-w64's libcrtdll.a has only their import
 * pointers, not the usual jump stubs, so the linker reaches them through
 * runtime pseudo-relocations: the C runtime then patches Aura's code at
 * start, through VirtualProtect, which Win32s refuses on an image's code,
 * and Aura quits before WinMain without a word. These call through the
 * import pointers, so nothing needs patching. */
extern double (__cdecl *_imp__atan)(double);
extern double (__cdecl *_imp__asin)(double);

double atan(double x)
{
    return _imp__atan(x);
}

double asin(double x)
{
    return _imp__asin(x);
}
