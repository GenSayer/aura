/* The helpers Clang calls on Windows on 32-bit ARM (the ARM build,
 * docs/win32.md "To build for ARM"), under Microsoft's names: its own
 * library of them, compiler-rt, is not built for this system here.
 *
 *   __rt_sdiv, __rt_udiv, __rt_sdiv64, __rt_udiv64: the quotient and the
 *   remainder, with the divisor first (Clang checks for a zero divisor
 *   before the call). The quotient is in r0 (64-bit: r0 and r1) and the
 *   remainder in r1 (r2 and r3), where Clang takes the result of a % b;
 *   __i64tod, __u64tod, __i64tos, __u64tos: 64-bit integers to floating
 *   point, rounded once to nearest;
 *   __dtoi64, __dtou64, __stoi64, __stou64: floating point to 64-bit
 *   integers, cut toward zero;
 *   __chkstk: the stack probe, r4 the frame's size in words.
 *
 * Windows RT's first processors (Cortex-A9) have no divide instruction,
 * so nothing here may divide integers, or convert between 64-bit
 * integers and floating point: that would call these functions again.
 * 32-bit conversions are the floating-point unit's own instructions. */
#include <stdint.h>

static uint32_t udiv32(uint32_t n, uint32_t d, uint32_t *rem)
{
    uint32_t q = 0, r = 0;
    for (int i = 31; i >= 0; i--) {
        r = r << 1 | (n >> i & 1);
        if (r >= d) {
            r -= d;
            q |= 1u << i;
        }
    }
    *rem = r;
    return q;
}

static uint64_t udiv64(uint64_t n, uint64_t d, uint64_t *rem)
{
    if (!(n >> 32) && !(d >> 32)) {
        uint32_t r32, q32 = udiv32((uint32_t)n, (uint32_t)d, &r32);
        *rem = r32;
        return q32;
    }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = r << 1 | (n >> i & 1);
        if (r >= d) {
            r -= d;
            q |= (uint64_t)1 << i;
        }
    }
    *rem = r;
    return q;
}

/* A 64-bit result is returned in r0 (its low half) and r1. */
static uint64_t pair(uint32_t q, uint32_t r)
{
    return (uint64_t)r << 32 | q;
}

uint64_t __rt_udiv(uint32_t divisor, uint32_t dividend)
{
    uint32_t r, q = udiv32(dividend, divisor, &r);
    return pair(q, r);
}

/* The remainder has the dividend's sign. */
uint64_t __rt_sdiv(int32_t divisor, int32_t dividend)
{
    uint32_t n = dividend < 0 ? 0u - (uint32_t)dividend : (uint32_t)dividend;
    uint32_t d = divisor < 0 ? 0u - (uint32_t)divisor : (uint32_t)divisor;
    uint32_t r, q = udiv32(n, d, &r);
    return pair((dividend < 0) != (divisor < 0) ? 0u - q : q, dividend < 0 ? 0u - r : r);
}

/* out: the quotient, then the remainder. Called by DIV64 below. */
__attribute__((used)) void au_rt_udiv64(uint64_t divisor, uint64_t dividend, uint64_t out[2])
{
    out[0] = udiv64(dividend, divisor, &out[1]);
}

__attribute__((used)) void au_rt_sdiv64(int64_t divisor, int64_t dividend, uint64_t out[2])
{
    uint64_t n = dividend < 0 ? 0u - (uint64_t)dividend : (uint64_t)dividend;
    uint64_t d = divisor < 0 ? 0u - (uint64_t)divisor : (uint64_t)divisor;
    uint64_t r, q = udiv64(n, d, &r);
    out[0] = (dividend < 0) != (divisor < 0) ? 0u - q : q;
    out[1] = dividend < 0 ? 0u - r : r;
}

/* No C function returns four registers: call FN with a place for both
 * results as its fifth argument (on the stack), and load them. */
#define DIV64(name, fn)                          \
    __attribute__((naked)) void name(void)       \
    {                                            \
        __asm__ volatile("push {r4, lr}\n\t"     \
                         "sub sp, sp, #24\n\t"   \
                         "add r4, sp, #8\n\t"    \
                         "str r4, [sp]\n\t"      \
                         "bl " fn "\n\t"         \
                         "ldrd r0, r1, [sp, #8]\n\t"  \
                         "ldrd r2, r3, [sp, #16]\n\t" \
                         "add sp, sp, #24\n\t"   \
                         "pop {r4, pc}\n");      \
    }

DIV64(__rt_udiv64, "au_rt_udiv64")
DIV64(__rt_sdiv64, "au_rt_sdiv64")

#define TWO32 4294967296.0

/* v cut to keep significant bits, the bits cut off folded into the
 * lowest one (a sticky bit), as a double, and how many bits were cut.
 * With keep the result's precision plus two (the rounding bit and the
 * sticky bit), one rounding of the value kept gives v rounded once. */
static double cut(uint64_t v, int keep, int *shift)
{
    int top = 0; /* the highest set bit, plus one */
    while (top < 64 && (v >> top))
        top++;
    int sh = top > keep ? top - keep : 0;
    if (sh) {
        uint64_t lost = v & (((uint64_t)1 << sh) - 1);
        v = v >> sh | (lost != 0);
    }
    *shift = sh;
    /* Each half is exact; their sum is rounded once (exact below 2^53). */
    return (double)(uint32_t)(v >> 32) * TWO32 + (double)(uint32_t)v;
}

static double scale(double d, int shift)
{
    while (shift--)
        d *= 2.0;
    return d;
}

double __u64tod(uint64_t v)
{
    int sh;
    double d = cut(v, 55, &sh);
    return scale(d, sh);
}

double __i64tod(int64_t v)
{
    return v < 0 ? -__u64tod(0u - (uint64_t)v) : __u64tod((uint64_t)v);
}

float __u64tos(uint64_t v)
{
    int sh;
    double d = cut(v, 26, &sh); /* exact: 26 bits */
    return (float)scale(d, sh);
}

float __i64tos(int64_t v)
{
    return v < 0 ? -__u64tos(0u - (uint64_t)v) : __u64tos((uint64_t)v);
}

static uint64_t d_to_u64(double a)
{
    if (!(a >= 1.0)) /* also NaN */
        return 0;
    if (a >= 18446744073709551616.0)
        return UINT64_MAX;
    uint32_t hi = (uint32_t)(a * (1.0 / TWO32)); /* cut toward zero */
    double rest = a - (double)hi * TWO32;        /* exact */
    if (rest < 0) {
        hi--;
        rest += TWO32;
    }
    uint32_t lo = rest >= TWO32 ? 0xFFFFFFFFu : (uint32_t)rest;
    return (uint64_t)hi << 32 | lo;
}

uint64_t __dtou64(double a)
{
    return d_to_u64(a);
}

int64_t __dtoi64(double a)
{
    if (a != a)
        return 0;
    if (a >= 9223372036854775808.0 || a < -9223372036854775808.0)
        return INT64_MIN; /* as Microsoft's */
    return a < 0 ? (int64_t)(0u - d_to_u64(-a)) : (int64_t)d_to_u64(a);
}

uint64_t __stou64(float a)
{
    return __dtou64((double)a);
}

int64_t __stoi64(float a)
{
    return __dtoi64((double)a);
}

/* Touches each page of a new frame, from the top down, so that the guard
 * page grows the stack in order. In: r4, the frame's size in words. Out:
 * r4, its size in bytes. Clobbers r12 and the flags only (compiler-rt's
 * arm/chkstk.S does the same). */
__attribute__((naked)) void __chkstk(void)
{
    __asm__ volatile("lsl r4, r4, #2\n\t"
                     "mov r12, sp\n\t"
                     "push {r5, r6}\n\t"
                     "mov r5, r4\n"
                     "1:\n\t"
                     "sub r12, r12, #4096\n\t"
                     "subs r5, r5, #4096\n\t"
                     "ldr r6, [r12]\n\t"
                     "bgt 1b\n\t"
                     "pop {r5, r6}\n\t"
                     "bx lr\n");
}
