/* Clocks and the time zone (win32.h). GetTickCount wraps after 49 days,
 * as AuNetOps.now_ms expects; microseconds come from the performance
 * counter where the machine has one. All of these are in Windows 95 and
 * NT 3.51. */
#include "win32.h"

uint32_t au_win_ms(void)
{
    return (uint32_t)GetTickCount();
}

uint32_t au_win_us(void)
{
    static LARGE_INTEGER freq;
    static int have = -1;
    if (have < 0)
        have = QueryPerformanceFrequency(&freq) && freq.QuadPart > 0;
    if (!have)
        return (uint32_t)GetTickCount() * 1000u;
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    /* Split to keep the product in range for any counter frequency. */
    uint64_t q = (uint64_t)c.QuadPart / (uint64_t)freq.QuadPart;
    uint64_t r = (uint64_t)c.QuadPart % (uint64_t)freq.QuadPart;
    return (uint32_t)(q * 1000000u + r * 1000000u / (uint64_t)freq.QuadPart);
}

uint32_t au_platform_time_ms(void)
{
    return au_win_ms();
}

int64_t au_win_wall_time(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    /* 100-nanosecond units since 1601-01-01 UTC. */
    uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)(t / 10000000u) - (int64_t)11644473600;
}

int32_t au_win_utc_offset(void)
{
    TIME_ZONE_INFORMATION tz;
    DWORD r = GetTimeZoneInformation(&tz);
    if (r == TIME_ZONE_ID_INVALID)
        return 0;
    long bias = tz.Bias; /* minutes west of UTC */
    if (r == TIME_ZONE_ID_DAYLIGHT)
        bias += tz.DaylightBias;
    else if (r == TIME_ZONE_ID_STANDARD)
        bias += tz.StandardBias;
    return (int32_t)(-bias * 60);
}
