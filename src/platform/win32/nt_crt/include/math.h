/* C99 <math.h>; see _nt_crt.h. The double functions of C89 come from
 * crtdll, the others from nt_math.c. */
#ifndef _INC_MATH
#define _INC_MATH
#include <_nt_crt.h>
typedef float float_t;
typedef double double_t;
#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
#define isfinite(x) __builtin_isfinite(x)
#define isinf(x) __builtin_isinf(x)
#define isnan(x) __builtin_isnan(x)
#define isnormal(x) __builtin_isnormal(x)
#define signbit(x) __builtin_signbit(x)
#define isgreater(x, y) __builtin_isgreater(x, y)
#define isless(x, y) __builtin_isless(x, y)
#define isunordered(x, y) __builtin_isunordered(x, y)
#define M_E 2.7182818284590452354
#define M_LOG2E 1.4426950408889634074
#define M_LOG10E 0.43429448190325182765
#define M_LN2 0.69314718055994530942
#define M_LN10 2.30258509299404568402
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_1_PI 0.31830988618379067154
#define M_2_PI 0.63661977236758134308
#define M_SQRT2 1.41421356237309504880
#define M_SQRT1_2 0.70710678118654752440
/* crtdll */
double acos(double x);
double asin(double x);
double atan(double x);
double atan2(double y, double x);
double ceil(double x);
double cos(double x);
double cosh(double x);
double exp(double x);
double floor(double x);
double fmod(double x, double y);
double frexp(double x, int *e);
double ldexp(double x, int e);
double log(double x);
double log10(double x);
double modf(double x, double *ip);
double pow(double x, double y);
double sin(double x);
double sinh(double x);
double sqrt(double x);
double tan(double x);
double tanh(double x);
/* nt_math.c */
double acosh(double x);
double asinh(double x);
double atanh(double x);
double cbrt(double x);
double copysign(double x, double y);
double exp2(double x);
double expm1(double x);
double fabs(double x);
double fmax(double x, double y);
double fmin(double x, double y);
double hypot(double x, double y);
double log1p(double x);
double log2(double x);
long lrint(double x);
long long llrint(double x);
long lround(double x);
double nan(const char *tag);
double nearbyint(double x);
double rint(double x);
double round(double x);
double scalbn(double x, int n);
double trunc(double x);
float acosf(float x);
float asinf(float x);
float atanf(float x);
float atan2f(float y, float x);
float cbrtf(float x);
float ceilf(float x);
float copysignf(float x, float y);
float cosf(float x);
float expf(float x);
float fabsf(float x);
float floorf(float x);
float fmaxf(float x, float y);
float fminf(float x, float y);
float fmodf(float x, float y);
float hypotf(float x, float y);
float log2f(float x);
float logf(float x);
long lrintf(float x);
long lroundf(float x);
float powf(float x, float y);
float roundf(float x);
float sinf(float x);
float sqrtf(float x);
float tanf(float x);
float truncf(float x);
/* Every thread and fiber calls this before it computes. On Alpha, Windows
 * finishes operations with infinities, NaNs and denormals in software and
 * raises each floating-point exception the thread has not masked. */
#if defined(__alpha__)
__declspec(dllimport) unsigned _controlfp(unsigned value, unsigned mask);
#define nt_fp_init() ((void)_controlfp(0x0008001f, 0x0008001f))
#else
#define nt_fp_init() ((void)0)
#endif

#endif
