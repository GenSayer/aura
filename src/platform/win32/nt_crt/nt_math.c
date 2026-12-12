/* The C99 mathematics that crtdll.dll lacks, over the C89 functions it has
 * (docs/win32.md, "The C runtime on RISC"). Built with -fno-builtin, so
 * that no function here becomes a call to itself. */
#include <math.h>
#include <stdint.h>
#include <string.h>

double fabs(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    u &= ~(1ull << 63);
    memcpy(&x, &u, sizeof u);
    return x;
}

double copysign(double x, double y) {
    uint64_t a, b;
    memcpy(&a, &x, sizeof a);
    memcpy(&b, &y, sizeof b);
    a = (a & ~(1ull << 63)) | (b & (1ull << 63));
    memcpy(&x, &a, sizeof a);
    return x;
}

double nan(const char *tag) {
    (void)tag;
    return (double)NAN;
}

double trunc(double x) {
    return copysign(x < 0 ? ceil(x) : floor(x), x);
}

double round(double x) {
    if (!(fabs(x) < 4503599627370496.0)) {
        return x; /* whole already, or infinite, or no number */
    }
    double f = floor(fabs(x));
    if (fabs(x) - f >= 0.5) {
        f += 1;
    }
    return copysign(f, x);
}

/* To the nearest whole number, halves to the even one: the rounding mode
 * every NT thread starts with, done in the open so that no compiler and no
 * register width changes it. */
double rint(double x) {
    double a = fabs(x);
    if (!(a < 4503599627370496.0)) {
        return x;
    }
    double f = floor(a), d = a - f;
    if (d > 0.5 || (d == 0.5 && fmod(f, 2) != 0)) {
        f += 1;
    }
    return copysign(f, x);
}

double nearbyint(double x) { return rint(x); }
long lrint(double x) { return (long)rint(x); }
long long llrint(double x) { return (long long)rint(x); }
long lround(double x) { return (long)round(x); }
double scalbn(double x, int n) { return ldexp(x, n); }

double fmax(double x, double y) { return x != x ? y : y != y ? x : x > y ? x : y > x ? y : signbit(x) ? y : x; }
double fmin(double x, double y) { return x != x ? y : y != y ? x : x < y ? x : y < x ? y : signbit(x) ? x : y; }

/* Kahan's forms: the error of the rounded 1 + x (or exp(x)) cancels. */
double log1p(double x) {
    double u = 1 + x;
    if (u == 1) {
        return x;
    }
    if (u - u != 0) {
        return u != u || x < 0 ? (double)NAN : x;
    }
    if (u < 0) {
        return (double)NAN;
    }
    return u == 0 ? -HUGE_VAL : log(u) * (x / (u - 1));
}

double expm1(double x) {
    if (x != x || x > 709.8) {
        return x != x ? x : HUGE_VAL;
    }
    if (x < -40) {
        return -1;
    }
    double u = exp(x);
    if (u == 1) {
        return x;
    }
    double um1 = u - 1;
    return um1 == -1 ? -1 : fabs(x) > 1 ? um1 : um1 * (x / log(u));
}

double exp2(double x) { return pow(2, x); }

double log2(double x) {
    if (!(x > 0) || x - x != 0) {
        return log(x);
    }
    int e;
    double m = frexp(x, &e); /* exact for powers of two */
    return m == 0.5 ? e - 1 : log(m) * M_LOG2E + e;
}

double cbrt(double x) {
    if (x == 0 || x - x != 0) {
        return x;
    }
    double a = fabs(x), r = pow(a, 1.0 / 3);
    r -= (r - a / (r * r)) / 3; /* one step of Newton's method */
    return copysign(r, x);
}

double hypot(double x, double y) {
    x = fabs(x);
    y = fabs(y);
    if (x == HUGE_VAL || y == HUGE_VAL) {
        return HUGE_VAL;
    }
    if (x < y) {
        double t = x;
        x = y;
        y = t;
    }
    if (x == 0 || x != x || y != y) {
        return x + y;
    }
    double r = y / x;
    return x * sqrt(1 + r * r);
}

double asinh(double x) {
    double a = fabs(x);
    if (a == 0 || a - a != 0) {
        return x;
    }
    double r = a > 1e8 ? log(a) + M_LN2 : log1p(a + a * a / (1 + sqrt(a * a + 1)));
    return copysign(r, x);
}

double acosh(double x) {
    if (!(x >= 1)) {
        return (double)NAN;
    }
    double t = x - 1;
    return x > 1e8 ? log(x) + M_LN2 : log1p(t + sqrt(2 * t + t * t));
}

double atanh(double x) {
    double a = fabs(x);
    if (!(a <= 1)) {
        return (double)NAN;
    }
    if (a == 1) {
        return copysign(HUGE_VAL, x);
    }
    return a == 0 ? x : copysign(0.5 * log1p(2 * a / (1 - a)), x);
}

float acosf(float x) { return (float)acos(x); }
float asinf(float x) { return (float)asin(x); }
float atanf(float x) { return (float)atan(x); }
float atan2f(float y, float x) { return (float)atan2(y, x); }
float cbrtf(float x) { return (float)cbrt(x); }
float ceilf(float x) { return (float)ceil(x); }
float copysignf(float x, float y) { return (float)copysign(x, y); }
float cosf(float x) { return (float)cos(x); }
float expf(float x) { return (float)exp(x); }
float fabsf(float x) { return (float)fabs(x); }
float floorf(float x) { return (float)floor(x); }
float fmaxf(float x, float y) { return (float)fmax(x, y); }
float fminf(float x, float y) { return (float)fmin(x, y); }
float fmodf(float x, float y) { return (float)fmod(x, y); }
float hypotf(float x, float y) { return (float)hypot(x, y); }
float log2f(float x) { return (float)log2(x); }
float logf(float x) { return (float)log(x); }
long lrintf(float x) { return lrint(x); }
long lroundf(float x) { return lround(x); }
float powf(float x, float y) { return (float)pow(x, y); }
float roundf(float x) { return (float)round(x); }
float sinf(float x) { return (float)sin(x); }
float sqrtf(float x) { return (float)sqrt(x); }
float tanf(float x) { return (float)tan(x); }
float truncf(float x) { return (float)trunc(x); }
