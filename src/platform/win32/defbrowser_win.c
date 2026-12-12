/* Aura as the default browser: whether it is, and making it so, for the
 * button in Preferences > General. Nothing here is written unless the
 * user clicks it.
 *
 * Where the choice is kept depends on the Windows:
 *   - Windows 95 to Me and NT 3.51 and 4: HKEY_CLASSES_ROOT, for every
 *     user. The keys http and https name the program, .htm and .html a
 *     type (AuraHTML) that does. NT lets only administrators write it.
 *   - Windows 2000 and XP: the same keys in the user's own classes.
 *   - Windows Vista and 7: a choice of each user's, which Windows makes
 *     for a program that is registered for the whole computer. Only an
 *     administrator can register it, so a second Aura asks for that
 *     (AU_WIN_REGISTER_SWITCH), once for each place Aura is in.
 *   - Windows 8 and later: only the user can choose, in Settings. Aura
 *     registers what it can open and shows that page. */
#include "win32.h"

#include <objbase.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

#define URL_TYPE "AuraURL"
#define HTML_TYPE "AuraHTML"
#define USER_CLASSES "Software\\Classes"
#define CLIENT "Software\\Clients\\StartMenuInternet\\Aura"

typedef enum { BY_CLASSES_ROOT, BY_USER_CLASSES, BY_PROGRAMS, BY_SETTINGS } Way;

static Way way(void)
{
    OSVERSIONINFOA v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    if (v.dwPlatformId != VER_PLATFORM_WIN32_NT || v.dwMajorVersion < 5)
        return BY_CLASSES_ROOT;
    if (v.dwMajorVersion == 5)
        return BY_USER_CLASSES;
    /* Windows 8.1 and later call themselves 6.2 to a program without a
     * manifest that names them. */
    return v.dwMajorVersion == 6 && v.dwMinorVersion < 2 ? BY_PROGRAMS : BY_SETTINGS;
}

/* ---- The registry ---- */

/* KEY_WOW64_64KEY while the whole computer's keys are used: a 64-bit
 * Windows may keep others for 32-bit programs, which it does not look at
 * for the default browser. A 32-bit Windows ignores it, but only since
 * XP, so it is 0 otherwise. */
static REGSAM view;

static bool set(HKEY root, const char *path, const char *name, const char *value)
{
    HKEY k;
    if (RegCreateKeyExA(root, path, 0, NULL, 0, KEY_READ | KEY_WRITE | view, NULL, &k, NULL) != ERROR_SUCCESS)
        return false;
    bool ok = RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)strlen(value) + 1) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

static bool get(HKEY root, const char *path, const char *name, char *out, size_t cap)
{
    HKEY k;
    out[0] = 0;
    if (RegOpenKeyExA(root, path, 0, KEY_READ | view, &k) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, size = (DWORD)cap - 1;
    bool ok = RegQueryValueExA(k, name, NULL, &type, (BYTE *)out, &size) == ERROR_SUCCESS &&
              (type == REG_SZ || type == REG_EXPAND_SZ);
    RegCloseKey(k);
    out[ok && size < cap ? size : 0] = 0;
    return ok;
}

/* "C:\Aura\Aura.exe" "%1" */
static bool command(char *out, size_t cap)
{
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (!n || n >= sizeof exe)
        return false;
    int k = snprintf(out, cap, "\"%s\" \"%%1\"", exe);
    return k > 0 && (size_t)k < cap;
}

static bool opens_aura(HKEY root, const char *type)
{
    char path[64], now[MAX_PATH * 2], want[MAX_PATH * 2];
    snprintf(path, sizeof path, "%s\\shell\\open\\command", type);
    return command(want, sizeof want) && get(root, path, NULL, now, sizeof now) && !_stricmp(now, want);
}

/* Makes type in classes open with Aura. Another browser may have left a
 * DDE conversation there, which Windows would try before the command: it
 * goes, or, in the user's classes (over the ones of all users), is made
 * empty. */
static bool open_with_aura(HKEY classes, const char *type, const char *title, bool url, bool overlay)
{
    static const char *const dde[] = {"\\application", "\\topic", "\\ifexec", ""};
    char path[96], cmd[MAX_PATH * 2];
    if (!command(cmd, sizeof cmd) || !set(classes, type, NULL, title) || (url && !set(classes, type, "URL Protocol", "")))
        return false;
    snprintf(path, sizeof path, "%s\\shell", type);
    if (!set(classes, path, NULL, "open"))
        return false;
    snprintf(path, sizeof path, "%s\\shell\\open\\command", type);
    if (!set(classes, path, NULL, cmd))
        return false;
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s\\shell\\open\\ddeexec%s", type, dde[i]);
        RegDeleteKeyA(classes, path);
    }
    if (overlay) {
        snprintf(path, sizeof path, "%s\\shell\\open\\ddeexec", type);
        return set(classes, path, NULL, "");
    }
    return true;
}

static bool is_default_in(HKEY classes)
{
    return opens_aura(classes, "http") && opens_aura(classes, "https");
}

static bool make_default_in(HKEY classes, bool overlay)
{
    return open_with_aura(classes, "http", "URL:HyperText Transfer Protocol", true, overlay) &&
           open_with_aura(classes, "https", "URL:HyperText Transfer Protocol with Privacy", true, overlay) &&
           open_with_aura(classes, HTML_TYPE, "HTML Document", false, overlay) &&
           set(classes, ".htm", NULL, HTML_TYPE) && set(classes, ".html", NULL, HTML_TYPE);
}

/* What Windows needs to offer Aura as a browser: in HKEY_CURRENT_USER for
 * Settings, in HKEY_LOCAL_MACHINE for Windows Vista and 7. */
static bool register_app(HKEY root)
{
    char cmd[MAX_PATH * 2];
    HKEY classes;
    if (!command(cmd, sizeof cmd) || RegCreateKeyExA(root, USER_CLASSES, 0, NULL, 0, KEY_READ | KEY_WRITE | view, NULL, &classes, NULL) != ERROR_SUCCESS)
        return false;
    bool ok = open_with_aura(classes, URL_TYPE, "Web Address", true, false) &&
              open_with_aura(classes, HTML_TYPE, "HTML Document", false, false);
    RegCloseKey(classes);
    cmd[strlen(cmd) - strlen(" \"%1\"")] = 0; /* the program alone */
    return ok && set(root, CLIENT, NULL, "Aura") && set(root, CLIENT "\\shell\\open\\command", NULL, cmd) &&
           set(root, CLIENT "\\Capabilities", "ApplicationName", "Aura") &&
           set(root, CLIENT "\\Capabilities", "ApplicationDescription", "A lightweight web browser") &&
           set(root, CLIENT "\\Capabilities\\URLAssociations", "http", URL_TYPE) &&
           set(root, CLIENT "\\Capabilities\\URLAssociations", "https", URL_TYPE) &&
           set(root, CLIENT "\\Capabilities\\FileAssociations", ".htm", HTML_TYPE) &&
           set(root, CLIENT "\\Capabilities\\FileAssociations", ".html", HTML_TYPE) &&
           set(root, "Software\\RegisteredApplications", "Aura", CLIENT "\\Capabilities");
}

static bool is_registered(HKEY root)
{
    char v[128];
    return opens_aura(root, USER_CLASSES "\\" URL_TYPE) && opens_aura(root, USER_CLASSES "\\" HTML_TYPE) &&
           get(root, CLIENT "\\Capabilities\\URLAssociations", "https", v, sizeof v) && !strcmp(v, URL_TYPE) &&
           get(root, "Software\\RegisteredApplications", "Aura", v, sizeof v) && !strcmp(v, CLIENT "\\Capabilities");
}

/* ---- Windows Vista and 7 ---- */

/* IApplicationAssociationRegistration, which the headers declare only for
 * a program that needs Windows Vista. The order is the interface. */
typedef struct Assoc Assoc;
typedef struct {
    HRESULT(WINAPI *QueryInterface)(Assoc *, REFIID, void **);
    ULONG(WINAPI *AddRef)(Assoc *);
    ULONG(WINAPI *Release)(Assoc *);
    HRESULT(WINAPI *QueryCurrentDefault)(Assoc *, LPCWSTR what, int type, int level, LPWSTR *progid);
    HRESULT(WINAPI *QueryAppIsDefault)(Assoc *, LPCWSTR what, int type, int level, LPCWSTR app, BOOL *is);
    HRESULT(WINAPI *QueryAppIsDefaultAll)(Assoc *, int level, LPCWSTR app, BOOL *is);
    HRESULT(WINAPI *SetAppAsDefault)(Assoc *, LPCWSTR app, LPCWSTR what, int type);
    HRESULT(WINAPI *SetAppAsDefaultAll)(Assoc *, LPCWSTR app);
    HRESULT(WINAPI *ClearUserAssociations)(Assoc *);
} AssocVtbl;
struct Assoc {
    const AssocVtbl *lpVtbl;
};
enum { FOR_EXTENSION = 0, FOR_SCHEME = 1 }; /* ASSOCIATIONTYPE */
enum { EFFECTIVE = 1 };                     /* ASSOCIATIONLEVEL */

static HMODULE ole;

/* The interface, or NULL; assoc_close afterwards. ole32 is loaded only
 * here, as no older Windows has the interface. */
static Assoc *assoc_open(void)
{
    static const GUID clsid = {0x591209c7, 0x767b, 0x42b2, {0x9f, 0xba, 0x44, 0xee, 0x46, 0x15, 0xf2, 0xc7}};
    static const GUID iid = {0x4e530b0a, 0xe611, 0x4c77, {0xa3, 0xac, 0x90, 0x31, 0xd0, 0x22, 0x28, 0x1b}};
    typedef HRESULT(WINAPI * InitFn)(LPVOID);
    typedef HRESULT(WINAPI * CreateFn)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
    typedef void(WINAPI * UninitFn)(void);
    if (!ole)
        ole = LoadLibraryA("ole32.dll");
    if (!ole)
        return NULL;
    InitFn init = (InitFn)(void (*)(void))GetProcAddress(ole, "CoInitialize");
    CreateFn create = (CreateFn)(void (*)(void))GetProcAddress(ole, "CoCreateInstance");
    UninitFn uninit = (UninitFn)(void (*)(void))GetProcAddress(ole, "CoUninitialize");
    if (!init || !create || !uninit || FAILED(init(NULL)))
        return NULL;
    void *a = NULL;
    if (SUCCEEDED(create(&clsid, NULL, CLSCTX_INPROC_SERVER, &iid, &a)) && a)
        return a;
    uninit();
    return NULL;
}

static void assoc_close(Assoc *a)
{
    typedef void(WINAPI * UninitFn)(void);
    UninitFn uninit = (UninitFn)(void (*)(void))GetProcAddress(ole, "CoUninitialize");
    a->lpVtbl->Release(a);
    uninit();
}

static bool is_default_program(void)
{
    Assoc *a = assoc_open();
    if (!a)
        return false;
    BOOL http = FALSE, https = FALSE;
    bool ok = SUCCEEDED(a->lpVtbl->QueryAppIsDefault(a, L"http", FOR_SCHEME, EFFECTIVE, L"Aura", &http)) &&
              SUCCEEDED(a->lpVtbl->QueryAppIsDefault(a, L"https", FOR_SCHEME, EFFECTIVE, L"Aura", &https));
    assoc_close(a);
    return ok && http && https && opens_aura(HKEY_CLASSES_ROOT, URL_TYPE);
}

static bool set_default_program(void)
{
    Assoc *a = assoc_open();
    if (!a)
        return false;
    bool ok = SUCCEEDED(a->lpVtbl->SetAppAsDefault(a, L"Aura", L"http", FOR_SCHEME)) &&
              SUCCEEDED(a->lpVtbl->SetAppAsDefault(a, L"Aura", L"https", FOR_SCHEME)) &&
              SUCCEEDED(a->lpVtbl->SetAppAsDefault(a, L"Aura", L".htm", FOR_EXTENSION)) &&
              SUCCEEDED(a->lpVtbl->SetAppAsDefault(a, L"Aura", L".html", FOR_EXTENSION));
    assoc_close(a);
    return ok;
}

static bool registered_for_all(void)
{
    view = KEY_WOW64_64KEY;
    bool ok = is_registered(HKEY_LOCAL_MACHINE);
    view = 0;
    return ok;
}

/* Runs Aura as an administrator to register itself. Windows asks the user. */
static bool ask_to_register(HWND owner, bool *cancelled)
{
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe), code = 1;
    if (!n || n >= sizeof exe)
        return false;
    SHELLEXECUTEINFOA s;
    memset(&s, 0, sizeof s);
    s.cbSize = sizeof s;
    s.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    s.hwnd = owner;
    s.lpVerb = "runas";
    s.lpFile = exe;
    s.lpParameters = AU_WIN_REGISTER_SWITCH;
    s.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExA(&s)) {
        *cancelled = GetLastError() == ERROR_CANCELLED;
        return false;
    }
    if (!s.hProcess)
        return false;
    bool ok = WaitForSingleObject(s.hProcess, 30000) == WAIT_OBJECT_0 && GetExitCodeProcess(s.hProcess, &code) && code == 0;
    CloseHandle(s.hProcess);
    return ok && registered_for_all();
}

static bool make_default_program(HWND owner, bool *cancelled)
{
    /* An entry that looks right but does not work is written again. */
    if (registered_for_all() && set_default_program())
        return true;
    bool ok = ask_to_register(owner, cancelled) && set_default_program();
    /* Windows' question took the front; a window must be enabled to get it back. */
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return ok;
}

/* ShellExecuteEx puts a space of its own around the arguments. */
bool au_win_is_register_switch(const char *cmd)
{
    size_t n = strlen(AU_WIN_REGISTER_SWITCH);
    cmd += strspn(cmd, " \t");
    return !strncmp(cmd, AU_WIN_REGISTER_SWITCH, n) && !cmd[n + strspn(cmd + n, " \t")];
}

bool au_win_register_browser(void)
{
    if (way() != BY_PROGRAMS)
        return false;
    view = KEY_WOW64_64KEY;
    bool ok = register_app(HKEY_LOCAL_MACHINE);
    view = 0;
    return ok;
}

/* ---- Windows 8 and later ---- */

/* The type the user chose for a scheme. */
static bool chosen_type(const char *scheme, char *out, DWORD cap)
{
    typedef HRESULT(WINAPI * QueryFn)(DWORD, int, LPCSTR, LPCSTR, LPSTR, DWORD *);
    static QueryFn query;
    static bool looked;
    if (!looked) {
        looked = true;
        HMODULE m = LoadLibraryA("shlwapi.dll");
        if (m)
            query = (QueryFn)(void (*)(void))GetProcAddress(m, "AssocQueryStringA");
    }
    out[0] = 0;
    return query && query(0x1000 /* ASSOCF_IS_PROTOCOL */, 20 /* ASSOCSTR_PROGID */, scheme, NULL, out, &cap) == S_OK;
}

static bool is_chosen(void)
{
    char a[128], b[128];
    return chosen_type("http", a, sizeof a) && !strcmp(a, URL_TYPE) && chosen_type("https", b, sizeof b) &&
           !strcmp(b, URL_TYPE) && opens_aura(HKEY_CLASSES_ROOT, URL_TYPE);
}

static bool show_settings(HWND owner)
{
    char s[8];
    if (get(HKEY_CLASSES_ROOT, "ms-settings", "URL Protocol", s, sizeof s) &&
        (INT_PTR)ShellExecuteA(owner, "open", "ms-settings:defaultapps?registeredAppUser=Aura", NULL, NULL,
                               SW_SHOWNORMAL) > 32)
        return true;
    return (INT_PTR)ShellExecuteA(owner, "open", "control.exe",
                                  "/name Microsoft.DefaultPrograms /page pageDefaultProgram", NULL,
                                  SW_SHOWNORMAL) > 32;
}

/* ---- For Preferences ---- */

AuDefaultBrowser au_win_default_browser(void)
{
    switch (way()) {
    case BY_PROGRAMS: return is_default_program() ? AU_DEFAULT_BROWSER_YES : AU_DEFAULT_BROWSER_NO;
    case BY_SETTINGS: return is_chosen() ? AU_DEFAULT_BROWSER_YES : AU_DEFAULT_BROWSER_NO;
    default: return is_default_in(HKEY_CLASSES_ROOT) ? AU_DEFAULT_BROWSER_YES : AU_DEFAULT_BROWSER_NO;
    }
}

bool au_win_make_default_browser(HWND owner)
{
    typedef void(WINAPI * NotifyFn)(LONG, UINT, LPCVOID, LPCVOID);
    Way w = way();
    bool ok = false, cancelled = false;
    if (w == BY_CLASSES_ROOT) {
        ok = make_default_in(HKEY_CLASSES_ROOT, false);
    } else if (w == BY_USER_CLASSES) {
        HKEY k;
        if (RegCreateKeyExA(HKEY_CURRENT_USER, USER_CLASSES, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
            ok = make_default_in(k, true);
            RegCloseKey(k);
        }
    } else if (w == BY_PROGRAMS) {
        ok = make_default_program(owner, &cancelled);
    } else if (w == BY_SETTINGS) {
        ok = register_app(HKEY_CURRENT_USER);
    }
    if (!ok)
        return cancelled;
    NotifyFn notify = (NotifyFn)(void (*)(void))GetProcAddress(GetModuleHandleA("shell32.dll"), "SHChangeNotify");
    if (notify)
        notify(0x08000000 /* SHCNE_ASSOCCHANGED */, 0, NULL, NULL);
    return w != BY_SETTINGS || show_settings(owner);
}
