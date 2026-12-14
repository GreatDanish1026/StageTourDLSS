// Stage Tour DLSS probe: finds out whether the game's own (dormant) DLSS renderer feature can be
// switched on. Loaded as version.dll next to StageTour.exe (UnityPlayer.dll imports version.dll);
// every version.dll export is forwarded to the system copy. No ReShade involved.
//
// What it does:
//   1. Worker thread: waits for the IL2CPP runtime in GameAssembly.dll, then logs (reflection only)
//      the DLSS.* classes, Unity's NVIDIA module classes and the game's anti-aliasing settings
//      classes: fields, enum values, methods and whether their code survived the build (RVA or
//      "stripped"). It also lists every field anywhere in the game whose type is a DLSS.* class.
//   2. Main thread: inline-hooks URP's UniversalRenderPipeline.Render and, on frame 300 (and
//      whenever F9 is pressed), dumps the live objects: DLSSFeature instances, every URP renderer's
//      feature list, the URP assets and the camera data, plus whether Unity's NVIDIA plugin loaded.
//   3. F10 (main thread): tries to switch the feature on (enableDLSS = true, SetActive(true)) and
//      dumps again. Nothing is changed unless F10 is pressed.
// Output: StageTourProbe.log next to this DLL.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../third_party/minhook/include/MinHook.h"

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

// ---------------------------------------------------------------------------------------------
// Log
// ---------------------------------------------------------------------------------------------
static wchar_t g_dir[MAX_PATH];
static CRITICAL_SECTION g_logLock;
static FILE* g_log;

static void Log(const char* fmt, ...)
{
    char line[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = _snprintf_s(line, sizeof(line), _TRUNCATE, "[%02u:%02u:%02u.%03u] ", t.wHour, t.wMinute,
                        t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(line + n, sizeof(line) - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_logLock);
    if (!g_log) {
        wchar_t p[MAX_PATH];
        swprintf_s(p, L"%s\\StageTourProbe.log", g_dir);
        g_log = _wfopen(p, L"w");
    }
    if (g_log) { fputs(line, g_log); fputc('\n', g_log); fflush(g_log); }
    LeaveCriticalSection(&g_logLock);
}

// ---------------------------------------------------------------------------------------------
// IL2CPP API (exported by GameAssembly.dll)
// ---------------------------------------------------------------------------------------------
struct Il2CppDomain; struct Il2CppAssembly; struct Il2CppImage; struct Il2CppClass;
struct Il2CppType; struct FieldInfo; struct MethodInfo; struct Il2CppObject; struct Il2CppString;
struct Il2CppThread;

#define IL2CPP_API(ret, name, params) using name##_t = ret(*) params; static name##_t name;
IL2CPP_API(Il2CppDomain*, il2cpp_domain_get, ())
IL2CPP_API(const Il2CppAssembly**, il2cpp_domain_get_assemblies, (const Il2CppDomain*, size_t*))
IL2CPP_API(const Il2CppImage*, il2cpp_assembly_get_image, (const Il2CppAssembly*))
IL2CPP_API(const char*, il2cpp_image_get_name, (const Il2CppImage*))
IL2CPP_API(size_t, il2cpp_image_get_class_count, (const Il2CppImage*))
IL2CPP_API(const Il2CppClass*, il2cpp_image_get_class, (const Il2CppImage*, size_t))
IL2CPP_API(Il2CppClass*, il2cpp_class_from_name, (const Il2CppImage*, const char*, const char*))
IL2CPP_API(const char*, il2cpp_class_get_name, (Il2CppClass*))
IL2CPP_API(const char*, il2cpp_class_get_namespace, (Il2CppClass*))
IL2CPP_API(Il2CppClass*, il2cpp_class_get_parent, (Il2CppClass*))
IL2CPP_API(Il2CppClass*, il2cpp_class_get_declaring_type, (Il2CppClass*))
IL2CPP_API(FieldInfo*, il2cpp_class_get_fields, (Il2CppClass*, void**))
IL2CPP_API(const MethodInfo*, il2cpp_class_get_methods, (Il2CppClass*, void**))
IL2CPP_API(FieldInfo*, il2cpp_class_get_field_from_name, (Il2CppClass*, const char*))
IL2CPP_API(const MethodInfo*, il2cpp_class_get_method_from_name, (Il2CppClass*, const char*, int))
IL2CPP_API(const Il2CppType*, il2cpp_class_get_type, (Il2CppClass*))
IL2CPP_API(bool, il2cpp_class_is_enum, (const Il2CppClass*))
IL2CPP_API(bool, il2cpp_class_is_subclass_of, (Il2CppClass*, Il2CppClass*, bool))
IL2CPP_API(Il2CppClass*, il2cpp_class_from_type, (const Il2CppType*))
IL2CPP_API(const char*, il2cpp_field_get_name, (FieldInfo*))
IL2CPP_API(int, il2cpp_field_get_flags, (FieldInfo*))
IL2CPP_API(size_t, il2cpp_field_get_offset, (FieldInfo*))
IL2CPP_API(const Il2CppType*, il2cpp_field_get_type, (FieldInfo*))
IL2CPP_API(void, il2cpp_field_static_get_value, (FieldInfo*, void*))
IL2CPP_API(const char*, il2cpp_method_get_name, (const MethodInfo*))
IL2CPP_API(uint32_t, il2cpp_method_get_param_count, (const MethodInfo*))
IL2CPP_API(const Il2CppType*, il2cpp_method_get_param, (const MethodInfo*, uint32_t))
IL2CPP_API(const Il2CppType*, il2cpp_method_get_return_type, (const MethodInfo*))
IL2CPP_API(uint32_t, il2cpp_method_get_flags, (const MethodInfo*, uint32_t*))
IL2CPP_API(char*, il2cpp_type_get_name, (const Il2CppType*))
IL2CPP_API(int, il2cpp_type_get_type, (const Il2CppType*))
IL2CPP_API(Il2CppObject*, il2cpp_type_get_object, (const Il2CppType*))
IL2CPP_API(void, il2cpp_free, (void*))
IL2CPP_API(Il2CppThread*, il2cpp_thread_attach, (Il2CppDomain*))
IL2CPP_API(Il2CppObject*, il2cpp_runtime_invoke, (const MethodInfo*, void*, void**, Il2CppObject**))
IL2CPP_API(Il2CppClass*, il2cpp_object_get_class, (Il2CppObject*))
IL2CPP_API(void*, il2cpp_object_unbox, (Il2CppObject*))
IL2CPP_API(uint32_t, il2cpp_array_length, (void*))
IL2CPP_API(const uint16_t*, il2cpp_string_chars, (Il2CppString*))
IL2CPP_API(int32_t, il2cpp_string_length, (Il2CppString*))
IL2CPP_API(void, il2cpp_format_exception, (const Il2CppObject*, char*, int))

static HMODULE g_ga;  // GameAssembly.dll

static bool LoadApi()
{
#define GET(name) if (!(name = (name##_t)GetProcAddress(g_ga, #name))) { Log("Missing export %s", #name); return false; }
    GET(il2cpp_domain_get) GET(il2cpp_domain_get_assemblies) GET(il2cpp_assembly_get_image)
    GET(il2cpp_image_get_name) GET(il2cpp_image_get_class_count) GET(il2cpp_image_get_class)
    GET(il2cpp_class_from_name) GET(il2cpp_class_get_name) GET(il2cpp_class_get_namespace)
    GET(il2cpp_class_get_parent) GET(il2cpp_class_get_declaring_type) GET(il2cpp_class_get_fields)
    GET(il2cpp_class_get_methods) GET(il2cpp_class_get_field_from_name)
    GET(il2cpp_class_get_method_from_name) GET(il2cpp_class_get_type) GET(il2cpp_class_is_enum)
    GET(il2cpp_class_is_subclass_of) GET(il2cpp_class_from_type) GET(il2cpp_field_get_name)
    GET(il2cpp_field_get_flags) GET(il2cpp_field_get_offset) GET(il2cpp_field_get_type)
    GET(il2cpp_field_static_get_value) GET(il2cpp_method_get_name) GET(il2cpp_method_get_param_count)
    GET(il2cpp_method_get_param) GET(il2cpp_method_get_return_type) GET(il2cpp_method_get_flags)
    GET(il2cpp_type_get_name) GET(il2cpp_type_get_type) GET(il2cpp_type_get_object) GET(il2cpp_free)
    GET(il2cpp_thread_attach) GET(il2cpp_runtime_invoke) GET(il2cpp_object_get_class)
    GET(il2cpp_object_unbox) GET(il2cpp_array_length) GET(il2cpp_string_chars)
    GET(il2cpp_string_length) GET(il2cpp_format_exception)
#undef GET
    return true;
}

enum : int {
    T_BOOLEAN = 0x02, T_CHAR = 0x03, T_I1 = 0x04, T_U1 = 0x05, T_I2 = 0x06, T_U2 = 0x07, T_I4 = 0x08,
    T_U4 = 0x09, T_I8 = 0x0a, T_U8 = 0x0b, T_R4 = 0x0c, T_R8 = 0x0d, T_STRING = 0x0e,
    T_VALUETYPE = 0x11, T_CLASS = 0x12, T_GENERICINST = 0x15, T_OBJECT = 0x1c, T_SZARRAY = 0x1d
};
static const int FIELD_STATIC = 0x10, FIELD_LITERAL = 0x40;

// Method code pointer: first member of MethodInfo in every IL2CPP version.
static void* Code(const MethodInfo* m) { return m ? *(void* const*)m : nullptr; }
static uintptr_t Rva(void* p) { return p ? (uintptr_t)p - (uintptr_t)g_ga : 0; }

static void TypeName(const Il2CppType* t, char* out, size_t n)
{
    char* s = t ? il2cpp_type_get_name(t) : nullptr;
    strncpy_s(out, n, s ? s : "?", _TRUNCATE);
    if (s) il2cpp_free(s);
}

static void Utf8(Il2CppString* s, char* out, size_t n)
{
    out[0] = 0;
    if (!s) { strncpy_s(out, n, "(null)", _TRUNCATE); return; }
    int len = il2cpp_string_length(s);
    const uint16_t* c = il2cpp_string_chars(s);
    WideCharToMultiByte(CP_UTF8, 0, (const wchar_t*)c, len, out, (int)n - 1, nullptr, nullptr);
    out[(len < (int)n - 1) ? len : n - 1] = 0;
}

static void FullName(Il2CppClass* k, char* out, size_t n)
{
    Il2CppClass* d = il2cpp_class_get_declaring_type(k);
    if (d) {
        char outer[256];
        FullName(d, outer, sizeof(outer));
        _snprintf_s(out, n, _TRUNCATE, "%s/%s", outer, il2cpp_class_get_name(k));
    } else {
        const char* ns = il2cpp_class_get_namespace(k);
        _snprintf_s(out, n, _TRUNCATE, "%s%s%s", ns, *ns ? "." : "", il2cpp_class_get_name(k));
    }
}

// Every class in every image, filtered by a callback.
template <class F> static void ForEachClass(F f)
{
    size_t na = 0;
    const Il2CppAssembly** as = il2cpp_domain_get_assemblies(il2cpp_domain_get(), &na);
    for (size_t i = 0; i < na; ++i) {
        const Il2CppImage* img = il2cpp_assembly_get_image(as[i]);
        size_t nc = il2cpp_image_get_class_count(img);
        for (size_t c = 0; c < nc; ++c) f(img, (Il2CppClass*)il2cpp_image_get_class(img, c));
    }
}

static Il2CppClass* FindClass(const char* ns, const char* name)
{
    size_t na = 0;
    const Il2CppAssembly** as = il2cpp_domain_get_assemblies(il2cpp_domain_get(), &na);
    for (size_t i = 0; i < na; ++i)
        if (Il2CppClass* k = il2cpp_class_from_name(il2cpp_assembly_get_image(as[i]), ns, name)) return k;
    return nullptr;
}

static bool LogException(const char* what, Il2CppObject* exc)
{
    if (!exc) return false;
    char msg[1024];
    il2cpp_format_exception(exc, msg, sizeof(msg));
    Log("  %s threw: %s", what, msg);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Static (reflection) dump
// ---------------------------------------------------------------------------------------------
static void DumpEnum(Il2CppClass* k, const char* indent)
{
    void* it = nullptr;
    char line[1024];
    int pos = 0;
    while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
        if (!(il2cpp_field_get_flags(f) & FIELD_LITERAL)) continue;
        int64_t v = 0;
        il2cpp_field_static_get_value(f, &v);
        pos += _snprintf_s(line + pos, sizeof(line) - pos, _TRUNCATE, "%s=%lld ", il2cpp_field_get_name(f),
                           (long long)(int32_t)v);
        if (pos < 0 || pos > (int)sizeof(line) - 64) break;
    }
    Log("%senum values: %s", indent, pos > 0 ? line : "(none)");
}

static void DumpClass(Il2CppClass* k)
{
    char name[512], tn[512];
    FullName(k, name, sizeof(name));
    Il2CppClass* parent = il2cpp_class_get_parent(k);
    char pn[512] = "-";
    if (parent) FullName(parent, pn, sizeof(pn));
    Log("class %s : %s", name, pn);
    if (il2cpp_class_is_enum(k)) { DumpEnum(k, "  "); return; }
    void* it = nullptr;
    while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
        TypeName(il2cpp_field_get_type(f), tn, sizeof(tn));
        int fl = il2cpp_field_get_flags(f);
        Log("  field %-40s %-60s %s+0x%zx", il2cpp_field_get_name(f), tn, (fl & FIELD_STATIC) ? "static " : "",
            (fl & FIELD_STATIC) ? 0 : il2cpp_field_get_offset(f));
    }
    it = nullptr;
    while (const MethodInfo* m = il2cpp_class_get_methods(k, &it)) {
        char params[512] = "";
        int pos = 0;
        uint32_t pc = il2cpp_method_get_param_count(m);
        for (uint32_t p = 0; p < pc; ++p) {
            TypeName(il2cpp_method_get_param(m, p), tn, sizeof(tn));
            pos += _snprintf_s(params + pos, sizeof(params) - pos, _TRUNCATE, "%s%s", p ? ", " : "", tn);
            if (pos < 0) break;
        }
        void* code = Code(m);
        if (code) Log("  method %s(%s)  RVA 0x%llx", il2cpp_method_get_name(m), params, (unsigned long long)Rva(code));
        else      Log("  method %s(%s)  STRIPPED (no code)", il2cpp_method_get_name(m), params);
    }
}

static void StaticDump()
{
    Log("==== Static dump: DLSS.*, UnityEngine.NVIDIA.*, *AntiAliasing* ====");
    int n = 0;
    ForEachClass([&](const Il2CppImage* img, Il2CppClass* k) {
        const char* ns = il2cpp_class_get_namespace(k);
        const char* nm = il2cpp_class_get_name(k);
        Il2CppClass* top = k;
        while (Il2CppClass* d = il2cpp_class_get_declaring_type(top)) top = d;
        const char* tns = il2cpp_class_get_namespace(top);
        bool want = !strcmp(tns, "DLSS") || !strcmp(tns, "UnityEngine.NVIDIA") ||
                    (strstr(nm, "AntiAliasing") && !strstr(tns, "UnityEngine")) ||
                    !strcmp(nm, "AntialiasingMode") || !strcmp(nm, "AntialiasingQuality") ||
                    !strcmp(nm, "UpscalingFilterSelection");
        (void)ns;
        if (!want) return;
        Log("-- image %s", il2cpp_image_get_name(img));
        DumpClass(k);
        ++n;
    });
    Log("%d classes dumped.", n);

    Log("==== Fields anywhere whose type mentions DLSS / NVIDIA ====");
    char tn[512], cn[512];
    ForEachClass([&](const Il2CppImage*, Il2CppClass* k) {
        void* it = nullptr;
        while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
            TypeName(il2cpp_field_get_type(f), tn, sizeof(tn));
            if (!strstr(tn, "DLSS") && !strstr(tn, "NVIDIA")) continue;
            FullName(k, cn, sizeof(cn));
            if (!strncmp(cn, "DLSS.", 5) || !strncmp(cn, "UnityEngine.NVIDIA", 18)) continue;
            Log("  %s.%s : %s", cn, il2cpp_field_get_name(f), tn);
        }
    });
    Log("==== Methods anywhere with DLSS in the name (outside DLSS.*) ====");
    ForEachClass([&](const Il2CppImage*, Il2CppClass* k) {
        void* it = nullptr;
        while (const MethodInfo* m = il2cpp_class_get_methods(k, &it)) {
            const char* mn = il2cpp_method_get_name(m);
            if (!strstr(mn, "DLSS") && !strstr(mn, "Dlss")) continue;
            FullName(k, cn, sizeof(cn));
            if (!strncmp(cn, "DLSS.", 5)) continue;
            Log("  %s.%s  %s", cn, mn, Code(m) ? "" : "STRIPPED");
        }
    });
}

// ---------------------------------------------------------------------------------------------
// Live (main-thread) dump
// ---------------------------------------------------------------------------------------------
static Il2CppClass* g_object;      // UnityEngine.Object
static Il2CppClass* g_feature;     // DLSS.DLSSFeature
static Il2CppClass* g_rendererFeature;  // UnityEngine.Rendering.Universal.ScriptableRendererFeature
static const MethodInfo* g_findAll;     // Resources.FindObjectsOfTypeAll(Type)
static const MethodInfo* g_getName;     // Object.get_name

static void ObjName(Il2CppObject* o, char* out, size_t n)
{
    out[0] = 0;
    if (!g_getName || !o) return;
    Il2CppObject* exc = nullptr;
    Il2CppObject* s = il2cpp_runtime_invoke(g_getName, o, nullptr, &exc);
    if (exc) { strncpy_s(out, n, "<name threw>", _TRUNCATE); return; }
    Utf8((Il2CppString*)s, out, n);
}

static void* FindAll(Il2CppClass* k, uint32_t* count)
{
    *count = 0;
    if (!g_findAll || !k) return nullptr;
    void* args[1] = { il2cpp_type_get_object(il2cpp_class_get_type(k)) };
    Il2CppObject* exc = nullptr;
    Il2CppObject* arr = il2cpp_runtime_invoke(g_findAll, nullptr, args, &exc);
    if (LogException("FindObjectsOfTypeAll", exc) || !arr) return nullptr;
    *count = il2cpp_array_length(arr);
    return arr;
}
static Il2CppObject* ArrayAt(void* arr, uint32_t i) { return ((Il2CppObject**)((char*)arr + 0x20))[i]; }

static void DumpObject(Il2CppObject* o, int depth);

static void DumpValue(const char* indent, const char* fname, const Il2CppType* t, char* p, int depth)
{
    char tn[512], buf[512];
    TypeName(t, tn, sizeof(tn));
    int tt = il2cpp_type_get_type(t);
    switch (tt) {
    case T_BOOLEAN: Log("%s%s = %s", indent, fname, *(bool*)p ? "true" : "false"); return;
    case T_I1: case T_U1: Log("%s%s = %d", indent, fname, (int)*(int8_t*)p); return;
    case T_I2: case T_U2: case T_CHAR: Log("%s%s = %d", indent, fname, (int)*(int16_t*)p); return;
    case T_I4: Log("%s%s = %d", indent, fname, *(int32_t*)p); return;
    case T_U4: Log("%s%s = %u", indent, fname, *(uint32_t*)p); return;
    case T_I8: case T_U8: Log("%s%s = %lld", indent, fname, *(long long*)p); return;
    case T_R4: Log("%s%s = %g", indent, fname, *(float*)p); return;
    case T_R8: Log("%s%s = %g", indent, fname, *(double*)p); return;
    case T_STRING: Utf8(*(Il2CppString**)p, buf, sizeof(buf)); Log("%s%s = \"%s\"", indent, fname, buf); return;
    case T_VALUETYPE: {
        Il2CppClass* k = il2cpp_class_from_type(t);
        if (k && il2cpp_class_is_enum(k)) {
            int32_t v = *(int32_t*)p;
            const char* label = "?";
            void* it = nullptr;
            while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
                if (!(il2cpp_field_get_flags(f) & FIELD_LITERAL)) continue;
                int64_t ev = 0;
                il2cpp_field_static_get_value(f, &ev);
                if ((int32_t)ev == v) { label = il2cpp_field_get_name(f); break; }
            }
            Log("%s%s = %d (%s) [%s]", indent, fname, v, label, tn);
        } else {
            if (!strcmp(tn, "UnityEngine.Vector2Int")) Log("%s%s = (%d, %d)", indent, fname, ((int*)p)[0], ((int*)p)[1]);
            else if (!strcmp(tn, "UnityEngine.Vector2")) Log("%s%s = (%g, %g)", indent, fname, ((float*)p)[0], ((float*)p)[1]);
            else Log("%s%s = <struct %s>", indent, fname, tn);
        }
        return;
    }
    case T_CLASS: case T_GENERICINST: case T_OBJECT: case T_SZARRAY: {
        Il2CppObject* v = *(Il2CppObject**)p;
        if (!v) { Log("%s%s = null [%s]", indent, fname, tn); return; }
        Il2CppClass* k = il2cpp_object_get_class(v);
        char cn[512];
        FullName(k, cn, sizeof(cn));
        if (!strcmp(il2cpp_class_get_name(k), "List`1")) {
            FieldInfo* fi = il2cpp_class_get_field_from_name(k, "_items");
            FieldInfo* fs = il2cpp_class_get_field_from_name(k, "_size");
            int size = fs ? *(int32_t*)((char*)v + il2cpp_field_get_offset(fs)) : -1;
            Log("%s%s = List (%d) [%s]", indent, fname, size, tn);
            // Lists of numbers/structs hold values, not object pointers.
            if (strstr(tn, "<System.") && !strstr(tn, "<System.Object") && !strstr(tn, "<System.String")) return;
            if (strstr(tn, "<UnityEngine.Vector") || strstr(tn, "<UnityEngine.Color")) return;
            void* items = fi ? *(void**)((char*)v + il2cpp_field_get_offset(fi)) : nullptr;
            for (int i = 0; items && i < size && i < 24; ++i) {
                Il2CppObject* e = ArrayAt(items, i);
                if (!e) { Log("%s  [%d] null", indent, i); continue; }
                char en[512], on[256] = "";
                FullName(il2cpp_object_get_class(e), en, sizeof(en));
                if (il2cpp_class_is_subclass_of(il2cpp_object_get_class(e), g_object, false)) ObjName(e, on, sizeof(on));
                bool isFeature = g_rendererFeature &&
                    il2cpp_class_is_subclass_of(il2cpp_object_get_class(e), g_rendererFeature, false);
                if (isFeature) {
                    FieldInfo* fa = il2cpp_class_get_field_from_name(g_rendererFeature, "m_Active");
                    bool active = fa && *(bool*)((char*)e + il2cpp_field_get_offset(fa));
                    Log("%s  [%d] %s \"%s\" active=%s", indent, i, en, on, active ? "true" : "false");
                    if (depth > 0 && !strncmp(en, "DLSS.", 5)) DumpObject(e, depth - 1);
                } else {
                    Log("%s  [%d] %s \"%s\"", indent, i, en, on);
                }
            }
            return;
        }
        char on[256] = "";
        if (il2cpp_class_is_subclass_of(k, g_object, false)) ObjName(v, on, sizeof(on));
        Log("%s%s = %s \"%s\" [%s]", indent, fname, cn, on, tn);
        // Recurse into DLSS-owned helper objects (settings blocks etc.).
        if (depth > 0 && (!strncmp(cn, "DLSS", 4) || strstr(fname, "dlss") || strstr(fname, "DLSS")) &&
            !il2cpp_class_is_subclass_of(k, g_object, false))
            DumpObject(v, depth - 1);
        return;
    }
    default: Log("%s%s = <type 0x%x %s>", indent, fname, tt, tn); return;
    }
}

static void DumpObject(Il2CppObject* o, int depth)
{
    static const char* indents[] = { "      ", "    ", "  " };
    const char* indent = indents[depth < 0 ? 0 : depth > 2 ? 2 : depth];
    for (Il2CppClass* k = il2cpp_object_get_class(o); k && k != g_object; k = il2cpp_class_get_parent(k)) {
        if (!strcmp(il2cpp_class_get_name(k), "ScriptableObject") || !strcmp(il2cpp_class_get_name(k), "Object") ||
            !strcmp(il2cpp_class_get_name(k), "MonoBehaviour") || !strcmp(il2cpp_class_get_name(k), "Behaviour") ||
            !strcmp(il2cpp_class_get_name(k), "Component"))
            break;
        void* it = nullptr;
        while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
            if (il2cpp_field_get_flags(f) & FIELD_STATIC) continue;
            DumpValue(indent, il2cpp_field_get_name(f), il2cpp_field_get_type(f),
                      (char*)o + il2cpp_field_get_offset(f), depth);
        }
    }
}

static void DumpInstances(const char* ns, const char* name, int max, int depth)
{
    Il2CppClass* k = FindClass(ns, name);
    if (!k) { Log("-- %s.%s: class not found", ns, name); return; }
    uint32_t n = 0;
    void* arr = FindAll(k, &n);
    Log("-- %s.%s: %u live object(s)", ns, name, n);
    for (uint32_t i = 0; arr && i < n && i < (uint32_t)max; ++i) {
        Il2CppObject* o = ArrayAt(arr, i);
        char on[256], cn[512];
        ObjName(o, on, sizeof(on));
        FullName(il2cpp_object_get_class(o), cn, sizeof(cn));
        Log("  [%u] %s \"%s\"", i, cn, on);
        DumpObject(o, depth);
    }
}

static void CallStatic(const char* ns, const char* cls, const char* method, int argc, void** args)
{
    Il2CppClass* k = FindClass(ns, cls);
    const MethodInfo* m = k ? il2cpp_class_get_method_from_name(k, method, argc) : nullptr;
    if (!m) { Log("  %s.%s.%s: not found", ns, cls, method); return; }
    if (!Code(m)) { Log("  %s.%s.%s: STRIPPED", ns, cls, method); return; }
    Il2CppObject* exc = nullptr;
    Il2CppObject* r = il2cpp_runtime_invoke(m, nullptr, args, &exc);
    char what[256];
    _snprintf_s(what, sizeof(what), _TRUNCATE, "%s.%s", cls, method);
    if (LogException(what, exc)) return;
    int rt = il2cpp_type_get_type(il2cpp_method_get_return_type(m));
    if (rt == T_BOOLEAN && r) Log("  %s() = %s", what, *(bool*)il2cpp_object_unbox(r) ? "true" : "false");
    else if (rt == 0x01) Log("  %s() returned", what);
    else {
        char cn[512] = "null";
        if (r) FullName(il2cpp_object_get_class(r), cn, sizeof(cn));
        Log("  %s() = %s", what, cn);
    }
}

static void LiveDump(int frame)
{
    Log("==== Live dump at frame %d ====", frame);
    Log("-- NVIDIA module (Unity's DLSS bridge, needs NVUnityPlugin.dll):");
    Log("  NVUnityPlugin.dll loaded in process: %s, nvngx_dlss.dll loaded: %s",
        GetModuleHandleW(L"NVUnityPlugin.dll") ? "yes" : "no", GetModuleHandleW(L"nvngx_dlss.dll") ? "yes" : "no");
    CallStatic("UnityEngine.NVIDIA", "NVUnityPlugin", "IsLoaded", 0, nullptr);
    CallStatic("UnityEngine.NVIDIA", "GraphicsDevice", "get_device", 0, nullptr);
    DumpInstances("DLSS", "DLSSFeature", 8, 2);
    DumpInstances("UnityEngine.Rendering.Universal", "ScriptableRendererData", 12, 1);
    DumpInstances("UnityEngine.Rendering.Universal", "UniversalRenderPipelineAsset", 6, 0);
    DumpInstances("UnityEngine.Rendering.Universal", "UniversalAdditionalCameraData", 6, 0);
    Log("==== End of live dump ====");
}

// F10: try to switch the game's DLSS feature on.
static void TryEnable()
{
    Log("==== F10: trying to switch DLSS on ====");
    uint32_t n = 0;
    void* arr = FindAll(g_feature, &n);
    if (!n) { Log("  no DLSSFeature objects loaded"); return; }
    const MethodInfo* setActive = g_rendererFeature ? il2cpp_class_get_method_from_name(g_rendererFeature, "SetActive", 1) : nullptr;
    for (uint32_t i = 0; i < n; ++i) {
        Il2CppObject* o = ArrayAt(arr, i);
        // enableDLSS may sit on the feature or inside its settings object.
        for (Il2CppClass* k = il2cpp_object_get_class(o); k && k != g_rendererFeature; k = il2cpp_class_get_parent(k)) {
            void* it = nullptr;
            while (FieldInfo* f = il2cpp_class_get_fields(k, &it)) {
                if (il2cpp_field_get_flags(f) & FIELD_STATIC) continue;
                const char* fn = il2cpp_field_get_name(f);
                char* p = (char*)o + il2cpp_field_get_offset(f);
                int tt = il2cpp_type_get_type(il2cpp_field_get_type(f));
                if (tt == T_BOOLEAN && strstr(fn, "enableDLSS")) { *(bool*)p = true; Log("  [%u] %s = true", i, fn); }
                if ((tt == T_CLASS) && *(Il2CppObject**)p) {
                    Il2CppObject* s = *(Il2CppObject**)p;
                    if (FieldInfo* e = il2cpp_class_get_field_from_name(il2cpp_object_get_class(s), "enableDLSS")) {
                        *(bool*)((char*)s + il2cpp_field_get_offset(e)) = true;
                        Log("  [%u] %s.enableDLSS = true", i, fn);
                    }
                }
            }
        }
        if (setActive && Code(setActive)) {
            bool on = true;
            void* args[1] = { &on };
            Il2CppObject* exc = nullptr;
            il2cpp_runtime_invoke(setActive, o, args, &exc);
            if (!LogException("SetActive", exc)) Log("  [%u] SetActive(true) done", i);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Main thread: everything IL2CPP runs inside the game's own message loop (PeekMessageW on the
// thread that owns the Unity window), so nothing races the runtime's own class setup.
// ---------------------------------------------------------------------------------------------
static DWORD g_mainTid;
static ULONGLONG g_readyAt;   // tick when IL2CPP looked ready (worker sets it)
static int g_stage;           // 0 waiting, 1 static dump done, 2 first live dump done
static bool g_f9, g_f10, g_f11, g_pendingDump;
static ULONGLONG g_pendingAt;

static int SehStaticDump()
{
    __try { StaticDump(); return 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("Static dump crashed (0x%08lx), skipped.", GetExceptionCode()); return 1; }
}
static int SehLiveDump()
{
    __try { LiveDump(0); return 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("Live dump crashed (0x%08lx), skipped.", GetExceptionCode()); return 1; }
}
static int SehTryEnable()
{
    __try { TryEnable(); return 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("F10 crashed (0x%08lx), skipped.", GetExceptionCode()); return 1; }
}

// Call counters on the DLSS feature's own methods (pass-through detours, up to 4 integer args).
using Pass4 = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static const char* const kCountNames[] = { "DLSSFeature.AddRenderPasses", "DLSSRenderPass.RecordRenderGraph",
                                           "DLSSRenderPass.ExecutePass", "DLSSRenderPass.UpdateJitterMatrix" };
static Pass4 g_countOrig[4];
static volatile LONG g_count[4];
static uintptr_t C0(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) { InterlockedIncrement(&g_count[0]); return g_countOrig[0](a, b, c, d); }
static uintptr_t C1(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) { InterlockedIncrement(&g_count[1]); return g_countOrig[1](a, b, c, d); }
static uintptr_t C2(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
    LONG n = InterlockedIncrement(&g_count[2]);
    if ((n == 1 || n % 600 == 0) && a)  // a = PassData: pixelOffset (jitter) at +0x50
        Log("  ExecutePass #%ld: pixelOffset (%g, %g)", n, ((float*)(a + 0x50))[0], ((float*)(a + 0x50))[1]);
    return g_countOrig[2](a, b, c, d);
}
static uintptr_t C3(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d) { InterlockedIncrement(&g_count[3]); return g_countOrig[3](a, b, c, d); }

static void HookCounters()
{
    struct { const char* ns; const char* cls; const char* m; void* detour; } t[] = {
        { "DLSS", "DLSSFeature", "AddRenderPasses", (void*)C0 },
        { "DLSS", "DLSSRenderPass", "RecordRenderGraph", (void*)C1 },
        { "DLSS", "DLSSRenderPass", "ExecutePass", (void*)C2 },
        { "DLSS", "DLSSRenderPass", "UpdateJitterMatrix", (void*)C3 },
    };
    for (int i = 0; i < 4; ++i) {
        Il2CppClass* k = FindClass(t[i].ns, t[i].cls);
        const MethodInfo* m = k ? il2cpp_class_get_method_from_name(k, t[i].m, -1) : nullptr;
        void* code = Code(m);
        if (!code) { Log("Counter %s: not found", kCountNames[i]); continue; }
        bool ok = MH_CreateHook(code, t[i].detour, (void**)&g_countOrig[i]) == MH_OK && MH_EnableHook(code) == MH_OK;
        Log("Counter %s at RVA 0x%llx: %s", kCountNames[i], (unsigned long long)Rva(code), ok ? "hooked" : "FAILED");
    }
}

static void LogCounters()
{
    Log("-- DLSS call counts so far:");
    for (int i = 0; i < 4; ++i) Log("  %-36s %ld", kCountNames[i], g_count[i]);
}

// F11: toggle the URP asset's render scale between 1 and 0.5.
static void ToggleRenderScale()
{
    Il2CppClass* k = FindClass("UnityEngine.Rendering.Universal", "UniversalRenderPipelineAsset");
    uint32_t n = 0;
    void* arr = FindAll(k, &n);
    FieldInfo* f = k ? il2cpp_class_get_field_from_name(k, "m_RenderScale") : nullptr;
    for (uint32_t i = 0; arr && f && i < n; ++i) {
        float* p = (float*)((char*)ArrayAt(arr, i) + il2cpp_field_get_offset(f));
        *p = (*p > 0.75f) ? 0.5f : 1.0f;
        Log("==== F11: URP asset [%u] m_RenderScale = %g ====", i, *p);
    }
}

static void SetupClasses()
{
    Log("Main thread: looking up classes.");
    g_object = FindClass("UnityEngine", "Object");
    g_feature = FindClass("DLSS", "DLSSFeature");
    g_rendererFeature = FindClass("UnityEngine.Rendering.Universal", "ScriptableRendererFeature");
    Il2CppClass* res = FindClass("UnityEngine", "Resources");
    g_findAll = res ? il2cpp_class_get_method_from_name(res, "FindObjectsOfTypeAll", 1) : nullptr;
    g_getName = g_object ? il2cpp_class_get_method_from_name(g_object, "get_name", 0) : nullptr;
    Log("DLSS.DLSSFeature %s, Resources.FindObjectsOfTypeAll %s, Object.get_name %s",
        g_feature ? "found" : "NOT FOUND", g_findAll ? "found" : "missing", g_getName ? "found" : "missing");
}

static void OnMainThread()
{
    if (!g_readyAt) return;
    ULONGLONG now = GetTickCount64();
    if (g_stage == 0 && now - g_readyAt > 15000) {
        g_stage = 1;
        SetupClasses();
        SehStaticDump();
        HookCounters();
        Log("Static dump done. Live dump in 20 s; F9 = dump again, F10 = try switching DLSS on, "
            "F11 = toggle render scale 1 / 0.5.");
        return;
    }
    if (g_stage == 1 && now - g_readyAt > 35000) { g_stage = 2; SehLiveDump(); }
    if (g_stage < 2) return;
    bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    bool f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    if (f9 && !g_f9) { LogCounters(); SehLiveDump(); }
    if (f11 && !g_f11) ToggleRenderScale();
    if (f10 && !g_f10) { LogCounters(); SehTryEnable(); g_pendingDump = true; g_pendingAt = now; }
    else if (g_pendingDump && now - g_pendingAt > 2000) { g_pendingDump = false; LogCounters(); SehLiveDump(); }
    g_f9 = f9; g_f10 = f10; g_f11 = f11;
}

using PeekFn = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);
static PeekFn g_origPeek;
static volatile LONG g_inPeek;
static BOOL WINAPI PeekDetour(LPMSG m, HWND h, UINT a, UINT b, UINT r)
{
    if (g_mainTid && GetCurrentThreadId() == g_mainTid && !g_inPeek) {
        g_inPeek = 1;  // runtime_invoke may pump messages itself
        OnMainThread();
        g_inPeek = 0;
    }
    return g_origPeek(m, h, a, b, r);
}

static BOOL CALLBACK FindUnityWindow(HWND w, LPARAM out)
{
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    wchar_t cls[64];
    GetClassNameW(w, cls, 64);
    if (wcscmp(cls, L"UnityWndClass")) return TRUE;
    *(DWORD*)out = tid;
    return FALSE;
}

// ---------------------------------------------------------------------------------------------
static DWORD WINAPI Worker(LPVOID)
{
    Log("Stage Tour DLSS probe 0.2.0 starting.");
    for (int i = 0; i < 600 && !(g_ga = GetModuleHandleW(L"GameAssembly.dll")); ++i) Sleep(100);
    if (!g_ga) { Log("GameAssembly.dll never loaded."); return 0; }
    Log("GameAssembly.dll at %p", (void*)g_ga);
    if (!LoadApi()) return 0;
    DWORD tid = 0;
    for (int i = 0; i < 1200 && !tid; ++i) { EnumWindows(FindUnityWindow, (LPARAM)&tid); if (!tid) Sleep(100); }
    if (!tid) { Log("Unity window never appeared."); return 0; }
    Log("Unity window owned by thread %lu", tid);
    for (int i = 0; i < 1200 && !il2cpp_domain_get(); ++i) Sleep(100);
    Log("IL2CPP domain %p", (void*)il2cpp_domain_get());
    if (MH_Initialize() != MH_OK) { Log("MinHook init failed."); return 0; }
    void* peek = (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PeekMessageW");
    if (MH_CreateHook(peek, (void*)PeekDetour, (void**)&g_origPeek) != MH_OK || MH_EnableHook(peek) != MH_OK) {
        Log("PeekMessageW hook failed."); return 0;
    }
    g_mainTid = tid;
    g_readyAt = GetTickCount64();
    Log("Hooked PeekMessageW. Static dump in 15 s (from the main thread).");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        // Unity's crash handler loads this DLL too: stay a plain version.dll there (no log).
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const wchar_t* name = wcsrchr(exe, L'\\');
        if (_wcsicmp(name ? name + 1 : exe, L"StageTour.exe") != 0) return TRUE;
        InitializeCriticalSection(&g_logLock);
        GetModuleFileNameW(inst, g_dir, MAX_PATH);
        if (wchar_t* s = wcsrchr(g_dir, L'\\')) *s = 0;
        if (HANDLE h = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) CloseHandle(h);
    }
    return TRUE;
}
