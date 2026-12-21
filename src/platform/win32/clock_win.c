/* Clocks and the time zone (win32.h). GetTickCount wraps after 49 days,
 * as AuNetOps.now_ms expects; microseconds come from the performance
 * counter where the machine has one. All of these are in Windows 95 and
 * NT 3.51. */
#include "win32.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Win32s knows no time zone: GetSystemTime gives the local time, and
 * GetTimeZoneInformation a zone of zeroes. The zone is taken from the TZ
 * variable (SET TZ=PST8PDT), as DOS programs do, by the C runtime; without
 * one the PC's clock counts as UTC. Seconds east of UTC at local time t. */
static int32_t tz_offset(const SYSTEMTIME *t)
{
    const char *tz = getenv("TZ");
    if (!tz || !*tz)
        return 0;
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = t->wYear - 1900;
    tm.tm_mon = t->wMonth - 1;
    tm.tm_mday = t->wDay;
    tm.tm_hour = t->wHour;
    tm.tm_min = t->wMinute;
    tm.tm_sec = t->wSecond;
    tm.tm_isdst = -1;
    int64_t utc = (int64_t)mktime(&tm);
    FILETIME ft;
    if (utc == -1 || !SystemTimeToFileTime(t, &ft))
        return 0;
    uint64_t v = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    int64_t off = (int64_t)(v / 10000000u) - (int64_t)11644473600 - utc;
    return off > -86400 && off < 86400 ? (int32_t)off : 0;
}

void au_win_file_time(FILETIME *ft)
{
    if (!au_win.win32s) {
        GetSystemTimeAsFileTime(ft); /* does nothing on Win32s */
        return;
    }
    SYSTEMTIME st;
    memset(ft, 0, sizeof *ft);
    GetSystemTime(&st);
    if (!SystemTimeToFileTime(&st, ft))
        return;
    uint64_t v = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    v -= (uint64_t)((int64_t)tz_offset(&st) * 10000000);
    ft->dwHighDateTime = (DWORD)(v >> 32);
    ft->dwLowDateTime = (DWORD)v;
}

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
    if (!QueryPerformanceCounter(&c))
        return (uint32_t)GetTickCount() * 1000u;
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
    au_win_file_time(&ft);
    /* 100-nanosecond units since 1601-01-01 UTC. */
    uint64_t t = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)(t / 10000000u) - (int64_t)11644473600;
}

int32_t au_win_utc_offset(void)
{
    if (au_win.win32s) {
        SYSTEMTIME st;
        GetSystemTime(&st);
        return tz_offset(&st);
    }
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
