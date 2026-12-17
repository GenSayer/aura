/* The 64-bit arithmetic Clang calls functions for on PowerPC, under the
 * names it expects (its own library of them, compiler-rt, is not built for
 * these systems). Alpha and MIPS call crtdll's own under Microsoft's names
 * (crtdll-alpha.def, crtdll-mips.def). Clang release 20261217.1 calls
 * Microsoft's names on PowerPC too, which PowerPC's crtdll does not
 * export, so they are defined here as well, at the end.
 *
 * Nothing here may use / or % on 64-bit values, or convert between them
 * and floating point: that would call these functions again. */
#include <stdint.h>
#include <string.h>

typedef union {
    uint64_t v;
    struct {
        uint32_t lo, hi; /* all three are little-endian */
    } w;
} U64;

/* 64 by 32 bits, the quotient known to fit 32 bits (hi < d): Knuth's
 * algorithm D with 16-bit digits (Hacker's Delight, "divlu"). */
static uint32_t div64_32(uint32_t hi, uint32_t lo, uint32_t d, uint32_t *rem) {
    int s = __builtin_clz(d);
    d <<= s;
    uint32_t dh = d >> 16, dl = d & 0xffff;
    uint32_t un = s ? (hi << s) | (lo >> (32 - s)) : hi;
    lo <<= s;
    uint32_t l1 = lo >> 16, l0 = lo & 0xffff;
    uint32_t q1 = un / dh, r = un - q1 * dh;
    while (q1 >> 16 || q1 * dl > ((r << 16) | l1)) {
        q1--;
        r += dh;
        if (r >> 16) {
            break;
        }
    }
    uint32_t m = (un << 16) + l1 - q1 * d;
    uint32_t q0 = m / dh;
    r = m - q0 * dh;
    while (q0 >> 16 || q0 * dl > ((r << 16) | l0)) {
        q0--;
        r += dh;
        if (r >> 16) {
            break;
        }
    }
    *rem = ((m << 16) + l0 - q0 * d) >> s;
    return (q1 << 16) + q0;
}

uint64_t __udivmoddi4(uint64_t a, uint64_t b, uint64_t *rem) {
    U64 n = {a}, d = {b}, q, r;
    if (d.w.hi == 0) {
        uint32_t t = 0;
        q.w.hi = 0;
        if (n.w.hi >= d.w.lo) { /* also a division by zero, which traps here */
            q.w.hi = n.w.hi / d.w.lo;
            t = n.w.hi % d.w.lo;
        } else {
            t = n.w.hi;
        }
        q.w.lo = div64_32(t, n.w.lo, d.w.lo, &r.w.lo);
        r.w.hi = 0;
    } else if (a < b) {
        q.v = 0;
        r.v = a;
    } else {
        /* The quotient has at most 32 bits: one bit at a time from the
         * first that can be set. */
        int s = __builtin_clz(d.w.hi) - __builtin_clz(n.w.hi);
        uint64_t t = b << s;
        uint32_t bits = 0;
        r.v = a;
        for (; s >= 0; s--) {
            bits <<= 1;
            if (r.v >= t) {
                r.v -= t;
                bits |= 1;
            }
            t >>= 1;
        }
        q.v = bits;
    }
    if (rem) {
        *rem = r.v;
    }
    return q.v;
}

uint64_t __udivdi3(uint64_t a, uint64_t b) { return __udivmoddi4(a, b, 0); }

uint64_t __umoddi3(uint64_t a, uint64_t b) {
    uint64_t r;
    __udivmoddi4(a, b, &r);
    return r;
}

static uint64_t mag(int64_t x) { return x < 0 ? 0 - (uint64_t)x : (uint64_t)x; }

int64_t __divdi3(int64_t a, int64_t b) {
    uint64_t q = __udivmoddi4(mag(a), mag(b), 0);
    return (int64_t)((a ^ b) < 0 ? 0 - q : q);
}

int64_t __moddi3(int64_t a, int64_t b) {
    uint64_t r;
    __udivmoddi4(mag(a), mag(b), &r);
    return (int64_t)(a < 0 ? 0 - r : r);
}

int64_t __divmoddi4(int64_t a, int64_t b, int64_t *rem) {
    uint64_t r;
    uint64_t q = __udivmoddi4(mag(a), mag(b), &r);
    *rem = (int64_t)(a < 0 ? 0 - r : r);
    return (int64_t)((a ^ b) < 0 ? 0 - q : q);
}

int64_t __muldi3(int64_t a, int64_t b) {
    U64 x = {(uint64_t)a}, y = {(uint64_t)b}, r;
    uint32_t a0 = x.w.lo & 0xffff, a1 = x.w.lo >> 16, b0 = y.w.lo & 0xffff, b1 = y.w.lo >> 16;
    uint32_t p0 = a0 * b0, p1 = a1 * b0 + (p0 >> 16), p2 = a0 * b1 + (p1 & 0xffff);
    r.w.lo = (p2 << 16) | (p0 & 0xffff);
    r.w.hi = a1 * b1 + (p1 >> 16) + (p2 >> 16) + x.w.hi * y.w.lo + x.w.lo * y.w.hi;
    return (int64_t)r.v;
}

/* Two 32-bit halves with one rounding, the last addition. */
double __floatundidf(uint64_t a) {
    U64 x = {a};
    return (double)x.w.hi * 4294967296.0 + (double)x.w.lo;
}

double __floatdidf(int64_t a) {
    U64 x = {(uint64_t)a};
    return (double)(int32_t)x.w.hi * 4294967296.0 + (double)x.w.lo;
}

/* To float by way of double would round twice: gather the bits the double
 * cannot hold into its lowest one first. */
float __floatundisf(uint64_t a) {
    if (a >> 53) {
        a = (a & ~(uint64_t)0x7ff) | ((a & 0x7ff) ? 0x800 : 0);
    }
    return (float)__floatundidf(a);
}

float __floatdisf(int64_t a) {
    float f = __floatundisf(mag(a));
    return a < 0 ? -f : f;
}

/* Toward zero; out of range gives the nearest value, no number gives 0. */
uint64_t __fixunsdfdi(double d) {
    U64 x;
    if (!(d >= 1)) {
        return 0;
    }
    if (d >= 18446744073709551616.0) {
        return ~(uint64_t)0;
    }
    memcpy(&x.v, &d, sizeof d);
    int e = (int)(x.w.hi >> 20) - 1075;
    uint64_t m = (x.v & (((uint64_t)1 << 52) - 1)) | (uint64_t)1 << 52;
    return e >= 0 ? m << e : m >> -e;
}

int64_t __fixdfdi(double d) {
    if (d >= 9223372036854775808.0) {
        return INT64_MAX;
    }
    if (d <= -9223372036854775808.0) {
        return INT64_MIN;
    }
    return d < 0 ? -(int64_t)__fixunsdfdi(-d) : (int64_t)__fixunsdfdi(d);
}

int64_t __fixsfdi(float f) { return __fixdfdi(f); }
uint64_t __fixunssfdi(float f) { return __fixunsdfdi(f); }

int __clzsi2(uint32_t x) {
    int n = 0;
    while (!(x & 0x80000000u)) {
        x <<= 1;
        n++;
    }
    return n;
}

#if defined(__powerpc__) || defined(__PPC__)
/* Microsoft's names, which Clang release 20261217.1 calls on PowerPC. */
int64_t __i64div(int64_t a, int64_t b) { return __divdi3(a, b); }
int64_t __i64rem(int64_t a, int64_t b) { return __moddi3(a, b); }
uint64_t __u64div(uint64_t a, uint64_t b) { return __udivdi3(a, b); }
uint64_t __u64rem(uint64_t a, uint64_t b) { return __umoddi3(a, b); }
double __i64tod(int64_t a) { return __floatdidf(a); }
double __u64tod(uint64_t a) { return __floatundidf(a); }
int64_t __dtoi64(double d) { return __fixdfdi(d); }
uint64_t __dtou64(double d) { return __fixunsdfdi(d); }
#endif
