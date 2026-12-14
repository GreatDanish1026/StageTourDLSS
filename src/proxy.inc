// ---------------------------------------------------------------------------------------------
// version.dll forwarding
// ---------------------------------------------------------------------------------------------
static HMODULE g_real;
static INIT_ONCE g_realOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK LoadReal(PINIT_ONCE, PVOID, PVOID*)
{
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 16) return TRUE;
    wcscat_s(path, L"\\version.dll");
    g_real = LoadLibraryW(path);
    return TRUE;
}

static FARPROC Real(const char* name)
{
    InitOnceExecuteOnce(&g_realOnce, LoadReal, nullptr, nullptr);
    return g_real ? GetProcAddress(g_real, name) : nullptr;
}

#define FWD(ret, fail, name, params, args)                                         \
    extern "C" ret WINAPI Proxy_##name params                                       \
    {                                                                               \
        using Fn = ret(WINAPI*) params;                                             \
        static Fn fn = (Fn)Real(#name);                                             \
        if (!fn) { SetLastError(ERROR_PROC_NOT_FOUND); return fail; }               \
        return fn args;                                                             \
    }

FWD(BOOL, FALSE, GetFileVersionInfoA, (LPCSTR f, DWORD h, DWORD l, LPVOID d), (f, h, l, d))
FWD(BOOL, FALSE, GetFileVersionInfoW, (LPCWSTR f, DWORD h, DWORD l, LPVOID d), (f, h, l, d))
FWD(BOOL, FALSE, GetFileVersionInfoExA, (DWORD fl, LPCSTR f, DWORD h, DWORD l, LPVOID d), (fl, f, h, l, d))
FWD(BOOL, FALSE, GetFileVersionInfoExW, (DWORD fl, LPCWSTR f, DWORD h, DWORD l, LPVOID d), (fl, f, h, l, d))
FWD(DWORD, 0, GetFileVersionInfoSizeA, (LPCSTR f, LPDWORD h), (f, h))
FWD(DWORD, 0, GetFileVersionInfoSizeW, (LPCWSTR f, LPDWORD h), (f, h))
FWD(DWORD, 0, GetFileVersionInfoSizeExA, (DWORD fl, LPCSTR f, LPDWORD h), (fl, f, h))
FWD(DWORD, 0, GetFileVersionInfoSizeExW, (DWORD fl, LPCWSTR f, LPDWORD h), (fl, f, h))
FWD(BOOL, FALSE, GetFileVersionInfoByHandle, (DWORD fl, HANDLE h, LPVOID* d, LPDWORD l), (fl, h, d, l))
FWD(DWORD, 0, VerFindFileA, (DWORD f, LPCSTR a, LPCSTR b, LPCSTR c, LPSTR d, PUINT e, LPSTR g, PUINT h), (f, a, b, c, d, e, g, h))
FWD(DWORD, 0, VerFindFileW, (DWORD f, LPCWSTR a, LPCWSTR b, LPCWSTR c, LPWSTR d, PUINT e, LPWSTR g, PUINT h), (f, a, b, c, d, e, g, h))
FWD(DWORD, 0, VerInstallFileA, (DWORD f, LPCSTR a, LPCSTR b, LPCSTR c, LPCSTR d, LPCSTR e, LPSTR g, PUINT h), (f, a, b, c, d, e, g, h))
FWD(DWORD, 0, VerInstallFileW, (DWORD f, LPCWSTR a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPCWSTR e, LPWSTR g, PUINT h), (f, a, b, c, d, e, g, h))
FWD(DWORD, 0, VerLanguageNameA, (DWORD w, LPSTR s, DWORD n), (w, s, n))
FWD(DWORD, 0, VerLanguageNameW, (DWORD w, LPWSTR s, DWORD n), (w, s, n))
FWD(BOOL, FALSE, VerQueryValueA, (LPCVOID b, LPCSTR s, LPVOID* p, PUINT l), (b, s, p, l))
FWD(BOOL, FALSE, VerQueryValueW, (LPCVOID b, LPCWSTR s, LPVOID* p, PUINT l), (b, s, p, l))

