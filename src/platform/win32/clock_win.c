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

/* ---- The offset at any date ----
 * SystemTimeToTzSpecificLocalTime is not in Windows 95, so the daylight
 * saving rule GetTimeZoneInformation gives is worked out here. It is the
 * rule of this year, applied to every year. */

/* Days from 1970-01-01 to a date of the Gregorian calendar (m 1 to 12). */
static int64_t days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static int64_t year_of_days(int64_t days)
{
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    return yoe + era * 400 + (doy >= 306); /* from January */
}

/* When the change t happens in year y, in local seconds since 1970. With
 * wYear 0, wDay is which wDayOfWeek of the month, 5 being the last. */
static int64_t change_in_year(const SYSTEMTIME *t, int64_t y)
{
    int64_t day;
    int m = t->wMonth;
    if (t->wYear) {
        day = days_from_civil(y, m, t->wDay);
    } else {
        int64_t first = days_from_civil(y, m, 1);
        int64_t next = m == 12 ? days_from_civil(y + 1, 1, 1) : days_from_civil(y, m + 1, 1);
        int wday = (int)(((first + 4) % 7 + 7) % 7); /* 1970-01-01 was a Thursday */
        day = first + (t->wDayOfWeek - wday + 7) % 7 + (t->wDay > 0 ? t->wDay - 1 : 0) * 7;
        while (day >= next)
            day -= 7;
    }
    return day * 86400 + t->wHour * 3600L + t->wMinute * 60L + t->wSecond;
}

/* The offset at utc seconds in zone tz, seconds east. */
static int32_t zone_offset_at(const TIME_ZONE_INFORMATION *tz, int64_t utc)
{
    const SYSTEMTIME *ds = &tz->DaylightDate, *ss = &tz->StandardDate;
    if (ds->wMonth < 1 || ds->wMonth > 12 || ss->wMonth < 1 || ss->wMonth > 12)
        return (int32_t)(-tz->Bias * 60); /* no daylight time */
    int32_t std = (int32_t)(-(tz->Bias + tz->StandardBias) * 60);
    int32_t dst = (int32_t)(-(tz->Bias + tz->DaylightBias) * 60);
    int64_t local = utc + std;
    int64_t y = year_of_days((local >= 0 ? local : local - 86399) / 86400);
    /* Each change is given in the local time it ends. */
    int64_t on = change_in_year(ds, y) - std, off = change_in_year(ss, y) - dst;
    bool daylight = on < off ? utc >= on && utc < off : utc >= on || utc < off; /* the south: over New Year */
    return daylight ? dst : std;
}

int32_t au_win_utc_offset_at(int64_t utc_ms)
{
    static TIME_ZONE_INFORMATION tz;
    static DWORD read_ms;
    static bool have;
    DWORD now = GetTickCount();
    if (!have || now - read_ms >= 60000u) {
        DWORD r = GetTimeZoneInformation(&tz);
        if (r == TIME_ZONE_ID_INVALID)
            memset(&tz, 0, sizeof tz);
        else if (r != TIME_ZONE_ID_STANDARD && r != TIME_ZONE_ID_DAYLIGHT)
            tz.DaylightDate.wMonth = 0; /* none, or turned off in the Date/Time control panel */
        read_ms = now;
        have = true;
    }
    return zone_offset_at(&tz, (utc_ms >= 0 ? utc_ms : utc_ms - 999) / 1000);
}
