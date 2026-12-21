/* AuSysInfo on Windows: GetVersionExA, GetSystemInfo, GlobalMemoryStatus
 * and the screen, all in Windows 95 and NT 3.51; GlobalMemoryStatusEx and
 * IsWow64Process where GetProcAddress finds them. */
#include "win32.h"

#include <stdio.h>
#include <string.h>

/* Left for documents, layout and images when script is refused more. */
#define SCRIPT_RESERVE (4u << 20)

uint32_t au_win_memory_free_kb(void)
{
    MEMORYSTATUS m;
    memset(&m, 0, sizeof m);
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    /* Not 0, which the model reads as unknown: Windows 3.1 gives 0 once
     * it swaps, and a page would then get the largest limits. */
    return m.dwAvailPhys >= 1024 ? (uint32_t)(m.dwAvailPhys / 1024) : 1;
}

/* Memory and the swap file together (Win32s counts both in
 * dwAvailPageFile), asked for again after every 16 calls or 1 MB. */
bool au_win_memory_low(size_t n)
{
    static DWORD left;
    static size_t used;
    static int calls;
    if (calls == 0 || used >= (size_t)1 << 20) {
        MEMORYSTATUS m;
        memset(&m, 0, sizeof m);
        m.dwLength = sizeof m;
        GlobalMemoryStatus(&m);
        left = (DWORD)m.dwAvailPageFile;
        used = 0;
    }
    calls = (calls + 1) % 16;
    used += n;
    return left < SCRIPT_RESERVE || left - SCRIPT_RESERVE < used;
}

/* MEMORYSTATUSEX, which the 1996 SDK of the RISC builds lacks. */
typedef struct AuMemoryStatusEx {
    DWORD dwLength, dwMemoryLoad;
    unsigned long long ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual,
        ullAvailVirtual, ullAvailExtendedVirtual;
} AuMemoryStatusEx;

/* The machine's memory. GlobalMemoryStatus stops at 2 GB (2047 MB), so
 * GlobalMemoryStatusEx (2000 and later) is asked first. */
uint32_t au_win_memory_total_mb(void)
{
    typedef BOOL(WINAPI * ExFn)(AuMemoryStatusEx *);
    ExFn ex = (ExFn)(void (*)(void))GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "GlobalMemoryStatusEx");
    if (ex) {
        AuMemoryStatusEx m;
        memset(&m, 0, sizeof m);
        m.dwLength = sizeof m;
        if (ex(&m)) {
            unsigned long long mb = m.ullTotalPhys / (1024 * 1024);
            return mb > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)mb;
        }
    }
    MEMORYSTATUS m;
    memset(&m, 0, sizeof m);
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    return (uint32_t)(m.dwTotalPhys / (1024 * 1024));
}

/* Whether this x86 program runs on 64-bit Windows (IsWow64Process, XP SP2
 * and later). */
static bool on_wow64(void)
{
    typedef BOOL(WINAPI * WowFn)(HANDLE, BOOL *);
    WowFn wow = (WowFn)(void (*)(void))GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "IsWow64Process");
    BOOL is64 = FALSE;
    return wow && wow(GetCurrentProcess(), &is64) && is64;
}

/* "a Pentium PC", "an x64 PC", "an Alpha machine": what the machine is,
 * for the About box. An x86 program on 64-bit Windows sees an x86
 * processor, so IsWow64Process (XP SP2 and later) is asked; NT gives the
 * x86 family in wProcessorLevel, Windows 95 only the 586 type. */
const char *au_win_machine_name(void)
{
    SYSTEM_INFO si;
    memset(&si, 0, sizeof si);
    GetSystemInfo(&si);
    switch (si.wProcessorArchitecture) {
    case 0: /* PROCESSOR_ARCHITECTURE_INTEL; also 95's, which leaves it 0 */
        if (on_wow64())
            return "an x64 PC";
        if (si.wProcessorLevel >= 6)
            return "an x86 PC";
        if (si.wProcessorLevel == 5 || (si.wProcessorLevel == 0 && si.dwProcessorType == 586))
            return "a Pentium PC";
        if (si.wProcessorLevel == 4 || si.dwProcessorType == 486)
            return "an Intel 486 PC";
        if (si.wProcessorLevel == 3 || si.dwProcessorType == 386)
            return "an Intel 386 PC";
        return "an x86 PC";
    case 1: return "a MIPS machine";
    case 2: return "an Alpha machine";
    case 3: return "a PowerPC machine";
    case 5: return "an ARM machine";
    case 6: return "an Itanium machine";
    case 7: return "a 64-bit Alpha machine";
    case 9: return "an x64 PC";
    case 12: return "an ARM64 machine";
    default: return "a PC";
    }
}

static void os_name(char *out, size_t cap)
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v)) {
        snprintf(out, cap, "Windows");
        return;
    }
    unsigned long maj = v.dwMajorVersion, min = v.dwMinorVersion, build = v.dwBuildNumber & 0xFFFF;
    if (v.dwPlatformId == VER_PLATFORM_WIN32_NT) {
        /* AuSysInfo.os holds 40 bytes: "Windows NT 4.0.1381 Service Pack 6". */
        snprintf(out, cap, "Windows NT %lu.%lu.%lu%s%.14s", maj % 100, min % 100, build % 100000,
                 v.szCSDVersion[0] ? " " : "", v.szCSDVersion);
    } else if (v.dwPlatformId == VER_PLATFORM_WIN32s) {
        snprintf(out, cap, "Windows %lu.%lu, Win32s %lu", maj % 100, min % 100, build);
    } else {
        const char *name = min >= 90 ? "Windows Me" : min >= 10 ? "Windows 98" : "Windows 95";
        snprintf(out, cap, "%s (%lu.%lu.%lu)", name, maj, min, build);
    }
}

/* A Windows version and processor as a user agent's platform part, in the
 * form Windows browsers sent: "Windows 95", "Windows NT 3.51", "Windows NT
 * 10.0; Win64; x64". A 32-bit x86 system names no processor, nor does
 * 64-bit Alpha (7): Internet Explorer 5.5 there sends "Windows NT 5.0". */
static void ua_platform(char *out, size_t cap, const OSVERSIONINFOA *v, unsigned arch, bool wow64)
{
    unsigned long maj = v->dwMajorVersion, min = v->dwMinorVersion;
    const char *cpu = "";
    switch (arch) {
    case 0: cpu = wow64 ? "; WOW64" : ""; break;
    case 1: cpu = "; MIPS"; break;
    case 2: cpu = "; Alpha"; break;
    case 3: cpu = "; PPC"; break;
    case 5: cpu = "; ARM"; break;
    case 6: cpu = "; Win64; IA64"; break;
    case 9: cpu = "; Win64; x64"; break;
    case 12: cpu = "; ARM64"; break;
    default: break;
    }
    if (v->dwPlatformId == VER_PLATFORM_WIN32_NT)
        snprintf(out, cap, "Windows NT %lu.%lu%s", maj % 100, min % 100, cpu);
    else if (v->dwPlatformId == VER_PLATFORM_WIN32s)
        snprintf(out, cap, "Windows 3.1");
    else
        snprintf(out, cap, "%s", min >= 90 ? "Windows 98; Win 9x 4.90" : min >= 10 ? "Windows 98" : "Windows 95");
}

/* Gives the engine this computer's platform part; before the preferences
 * are read. When Windows does not tell, the build's own part stays. */
void au_win_set_ua_platform(void)
{
    OSVERSIONINFOA v;
    SYSTEM_INFO si;
    char part[64];
    memset(&v, 0, sizeof v);
    memset(&si, 0, sizeof si);
    v.dwOSVersionInfoSize = sizeof v;
    if (!GetVersionExA(&v))
        return;
    GetSystemInfo(&si);
    ua_platform(part, sizeof part, &v, si.wProcessorArchitecture, on_wow64());
    au_set_ua_platform(part);
}

static void fmt_time(const SYSTEMTIME *t, char *out, size_t cap)
{
    snprintf(out, cap, "%04u-%02u-%02u %02u:%02u:%02u", t->wYear % 10000u, t->wMonth % 100u, t->wDay % 100u,
             t->wHour % 100u, t->wMinute % 100u, t->wSecond % 100u);
}

void au_win_sysinfo(AuSysInfo *s)
{
    memset(s, 0, sizeof *s);
    s->virtual_memory = 1;
    s->enforcer = -1;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const char *cpu = "x86";
    switch (si.wProcessorArchitecture) {
    case 0: /* x86; Windows 95 too, which leaves it 0 */
        switch (si.dwProcessorType) {
        case 386: cpu = "Intel 386"; break;
        case 486: cpu = "Intel 486"; break;
        case 586: cpu = "Pentium"; break;
        default: break;
        }
        break;
    case 1: cpu = "MIPS"; break;
    case 2: cpu = "Alpha"; break;
    case 3: cpu = "PowerPC"; break;
    case 5: cpu = "ARM"; break;
    case 6: cpu = "Itanium"; break;
    case 7: cpu = "Alpha, 64-bit"; break;
    case 9: cpu = "x64"; break;
    case 12: cpu = "ARM64"; break;
    default: cpu = "unknown"; break;
    }
    snprintf(s->cpu, sizeof s->cpu, "%s (%lu processor%s)", cpu, (unsigned long)si.dwNumberOfProcessors,
             si.dwNumberOfProcessors == 1 ? "" : "s");
    os_name(s->os, sizeof s->os);
    s->ram_mb = au_win_memory_total_mb();
    s->screen_w = GetSystemMetrics(SM_CXSCREEN);
    s->screen_h = GetSystemMetrics(SM_CYSCREEN);
    HDC dc = GetDC(NULL);
    if (dc) {
        s->screen_depth = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
        ReleaseDC(NULL, dc);
    }
    s->have_memory = true;
    s->heap_free_kb = au_win_memory_free_kb();
    s->have_clock = true;
    SYSTEMTIME utc, local;
    GetSystemTime(&utc);
    GetLocalTime(&local);
    fmt_time(&utc, s->utc, sizeof s->utc);
    fmt_time(&utc, s->script_utc, sizeof s->script_utc);
    fmt_time(&local, s->local, sizeof s->local);
    s->zone_seconds = au_win_utc_offset();
    TIME_ZONE_INFORMATION tz;
    s->daylight_saving = GetTimeZoneInformation(&tz) == TIME_ZONE_ID_DAYLIGHT;
}
