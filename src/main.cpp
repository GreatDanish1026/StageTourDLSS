// StageTourDLSS: NVIDIA DLSS for Stage Tour (Unity 6000.3, URP, IL2CPP, Direct3D 11).
//
// Loaded as version.dll next to StageTour.exe (UnityPlayer.dll imports version.dll); every
// version.dll export is forwarded to the system copy. No ReShade.
//
// The game ships a DLSS renderer feature for its Switch 2 build (DLSS.DLSSFeature on the main URP
// renderer): when switched on it lowers URP's render scale, jitters nothing on PC, and its pass
// (DLSS.DLSSRenderPass) only stretches the low-resolution colour to full size with a plain copy.
// This mod
//   1. switches that feature on with the chosen scale ratio (main thread, through IL2CPP);
//   2. calls the feature's own (unused on PC) UpdateJitterMatrix each frame from the pass's
//      RecordRenderGraph, so the camera is jittered with a Halton sequence;
//   3. replaces the pass's copy (ExecutePass) with a render-thread plugin event that runs DLSS on
//      the pass's own inputs: colour, depth, motion vectors (render size) and output (full size).
// If anything is missing the game's copy runs as before.
//
// Everything IL2CPP runs on the game's main thread: setup from the message loop (PeekMessageW on
// the Unity window's thread), the rest inside the hooked pass methods. A scan from a worker thread
// crashed the game while it was starting (probe 0.1.0).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "../third_party/minhook/include/MinHook.h"
#include "common.hpp"
#include "version.h"

#include "proxy.inc"

// ---------------------------------------------------------------------------------------------
// Log, paths, config
// ---------------------------------------------------------------------------------------------
static wchar_t g_dir[MAX_PATH];
static CRITICAL_SECTION g_logLock;
static FILE* g_log;

void rd::Log(const char* fmt, ...)
{
    char line[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = _snprintf_s(line, sizeof(line), _TRUNCATE, "[%02u:%02u:%02u.%03u] ", t.wHour, t.wMinute, t.wSecond,
                        t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(line + n, sizeof(line) - n, _TRUNCATE, fmt, ap);
    va_end(ap);
    EnterCriticalSection(&g_logLock);
    if (!g_log) {
        wchar_t p[MAX_PATH];
        swprintf_s(p, L"%s\\StageTourDLSS.log", g_dir);
        g_log = _wfopen(p, L"w");
    }
    if (g_log) { fputs(line, g_log); fputc('\n', g_log); fflush(g_log); }
    LeaveCriticalSection(&g_logLock);
}

const std::wstring& rd::ExeDir()
{
    static std::wstring dir = std::wstring(g_dir) + L"\\";
    return dir;
}

using rd::Log;

#include "il2cpp.inc"

Config g_cfg;

void Overlay_Init(HWND game);
void Overlay_Show(const wchar_t* text);

// DLSS modes: output / render size, and the share of the output resolution rendered.
static const struct { const wchar_t* name; const wchar_t* label; float ratio; int percent; } kModes[] = {
    { L"DLAA", L"DLAA", 1.0f, 100 },
    { L"Quality", L"Quality", 1.5f, 67 },
    { L"Balanced", L"Balanced", 1.724f, 58 },
    { L"Performance", L"Performance", 2.0f, 50 },
    { L"UltraPerformance", L"Ultra Performance", 3.0f, 33 },
};
static int g_mode = 1;
static int g_toggleKey = VK_F6, g_modeKey = VK_F7;
static wchar_t g_ini[MAX_PATH];

static int KeyFromName(const wchar_t* s, int fallback)
{
    if ((s[0] == L'F' || s[0] == L'f') && s[1]) {
        const int n = _wtoi(s + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (!_wcsicmp(s, L"None")) return 0;
    return fallback;
}

static const char kDefaultIni[] =
    "; StageTourDLSS settings. Restart the game after changing them.\r\n"
    "[DLSS]\r\n"
    "; 1 = DLSS on, 0 = the game as it ships\r\n"
    "Enabled=1\r\n"
    "; DLAA, Quality, Balanced, Performance or UltraPerformance\r\n"
    "Mode=Quality\r\n"
    "; DLSS model: Auto (K for DLAA to Balanced, M for Performance, L for Ultra Performance), J, K, L or M\r\n"
    "Preset=Auto\r\n"
    "\r\n"
    "[Keys]\r\n"
    "; F1-F12 or None. Toggle = DLSS on/off, Mode = cycle DLAA / Quality / Balanced / Performance / Ultra Performance\r\n"
    "Toggle=F6\r\n"
    "Mode=F7\r\n"
    "\r\n"
    "[Debug]\r\n"
    "; 1: F8 = cycle jitter signs, F9 = cycle motion vector signs (for testing)\r\n"
    "Keys=0\r\n"
    "JitterSignX=-1\r\n"
    "JitterSignY=-1\r\n"
    "MotionSignX=-1\r\n"
    "MotionSignY=-1\r\n";

static void LoadConfig()
{
    wchar_t* ini = g_ini;
    swprintf_s(g_ini, L"%s\\StageTourDLSS.ini", g_dir);
    if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES) {
        if (HANDLE h = CreateFileW(ini, GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr); h != INVALID_HANDLE_VALUE) {
            DWORD w;
            WriteFile(h, kDefaultIni, sizeof(kDefaultIni) - 1, &w, nullptr);
            CloseHandle(h);
        }
    }
    wchar_t buf[64];
    g_cfg.enabled = GetPrivateProfileIntW(L"DLSS", L"Enabled", 1, ini) != 0;
    GetPrivateProfileStringW(L"DLSS", L"Mode", L"Quality", buf, 64, ini);
    g_mode = 1;
    for (int i = 0; i < (int)(sizeof(kModes) / sizeof(kModes[0])); ++i) if (!_wcsicmp(buf, kModes[i].name)) g_mode = i;
    g_cfg.scaleRatio = kModes[g_mode].ratio;
    GetPrivateProfileStringW(L"Keys", L"Toggle", L"F6", buf, 64, ini);
    g_toggleKey = KeyFromName(buf, VK_F6);
    GetPrivateProfileStringW(L"Keys", L"Mode", L"F7", buf, 64, ini);
    g_modeKey = KeyFromName(buf, VK_F7);
    GetPrivateProfileStringW(L"DLSS", L"Preset", L"Auto", buf, 64, ini);
    g_cfg.preset = -1;
    if (buf[0] && !buf[1] && towupper(buf[0]) >= L'A' && towupper(buf[0]) <= L'O') g_cfg.preset = towupper(buf[0]) - L'A' + 1;
    g_cfg.debugKeys = GetPrivateProfileIntW(L"Debug", L"Keys", 0, ini) != 0;
    // GetPrivateProfileInt returns 0 for negative values: read the text.
    auto sign = [&](const wchar_t* key) {
        wchar_t v[16];
        GetPrivateProfileStringW(L"Debug", key, L"-1", v, 16, ini);
        return _wtoi(v) < 0 ? -1.0f : 1.0f;
    };
    g_cfg.jitterSignX = sign(L"JitterSignX");
    g_cfg.jitterSignY = sign(L"JitterSignY");
    g_cfg.motionSignX = sign(L"MotionSignX");
    g_cfg.motionSignY = sign(L"MotionSignY");
    Log("Config: %s, scale ratio %.3f, preset %d, jitter signs %+.0f %+.0f, motion signs %+.0f %+.0f, debug keys %s",
        g_cfg.enabled ? "DLSS on" : "DLSS off", g_cfg.scaleRatio, g_cfg.preset, g_cfg.jitterSignX, g_cfg.jitterSignY,
        g_cfg.motionSignX, g_cfg.motionSignY, g_cfg.debugKeys ? "on" : "off");
}

// ---------------------------------------------------------------------------------------------
// IL2CPP lookups
// ---------------------------------------------------------------------------------------------
static Il2CppClass* FindClass(const char* ns, const char* name)
{
    size_t na = 0;
    const Il2CppAssembly** as = il2cpp_domain_get_assemblies(il2cpp_domain_get(), &na);
    for (size_t i = 0; i < na; ++i)
        if (Il2CppClass* k = il2cpp_class_from_name(il2cpp_assembly_get_image(as[i]), ns, name)) return k;
    return nullptr;
}

static int FieldOffset(Il2CppClass* k, const char* name)
{
    FieldInfo* f = k ? il2cpp_class_get_field_from_name(k, name) : nullptr;
    if (!f) { Log("Field %s not found", name); return -1; }
    return (int)il2cpp_field_get_offset(f);
}

static const MethodInfo* FindMethod(Il2CppClass* k, const char* name, int params, const char* returnType = nullptr)
{
    if (!k) return nullptr;
    void* it = nullptr;
    while (const MethodInfo* m = il2cpp_class_get_methods(k, &it)) {
        if (strcmp(il2cpp_method_get_name(m), name) || (int)il2cpp_method_get_param_count(m) != params) continue;
        if (returnType) {
            char* rn = il2cpp_type_get_name(il2cpp_method_get_return_type(m));
            bool match = rn && !strcmp(rn, returnType);
            if (rn) il2cpp_free(rn);
            if (!match) continue;
        }
        if (!Code(m)) { Log("Method %s is stripped", name); return nullptr; }
        return m;
    }
    Log("Method %s not found", name);
    return nullptr;
}

static bool LogException(const char* what, Il2CppObject* exc)
{
    if (!exc) return false;
    char msg[1024];
    il2cpp_format_exception(exc, msg, sizeof(msg));
    Log("%s threw: %s", what, msg);
    return true;
}

static Il2CppObject* ArrayAt(void* arr, uint32_t i) { return ((Il2CppObject**)((char*)arr + 0x20))[i]; }

// Everything the hooks need, resolved once on the main thread.
static struct {
    Il2CppClass* feature;          // DLSS.DLSSFeature
    Il2CppClass* camData;          // UniversalCameraData
    const MethodInfo* findAll;     // Resources.FindObjectsOfTypeAll(Type)
    const MethodInfo* setActive;   // ScriptableRendererFeature.SetActive(bool)
    const MethodInfo* toRTHandle;  // TextureHandle -> RTHandle (implicit)
    const MethodInfo* nativePtr;   // Texture.GetNativeTexturePtr()
    const MethodInfo* issueEvent;  // CommandBuffer.IssuePluginEventAndData(IntPtr, int, IntPtr)
    const MethodInfo* jitter;      // DLSSRenderPass.UpdateJitterMatrix(ref UniversalCameraData, int, ref Vector2)
    const MethodInfo* record;      // DLSSRenderPass.RecordRenderGraph
    const MethodInfo* execute;     // DLSSRenderPass.ExecutePass
    int offCurrentSettings, offUpdatedSettings, offScaleRatio, offOptimal;
    int offIn, offDepth, offMotion, offOut;          // PassData texture handles
    int offRT, offExternal, offCachedPtr;            // RTHandle.m_RT / m_ExternalTexture, Object.m_CachedPtr
    int offCtxCmd, offWrapped;                       // UnsafeGraphContext.cmd, BaseCommandBuffer.m_WrappedCommandBuffer
    int offItems;                                    // ContextContainer.m_Items
    Il2CppClass* urpAsset;                           // UniversalRenderPipelineAsset
    int offRenderScale;                              // UniversalRenderPipelineAsset.m_RenderScale
} R;

static bool Resolve()
{
    R.feature = FindClass("DLSS", "DLSSFeature");
    Il2CppClass* pass = FindClass("DLSS", "DLSSRenderPass");
    Il2CppClass* passData = FindClass("DLSS", "DLSSRenderPass/PassData");
    if (!passData && pass) {  // nested type
        void* it = nullptr;
        // il2cpp_class_from_name does not find nested types; walk the pass's methods' param types.
        const MethodInfo* ex = FindMethod(pass, "ExecutePass", 2);
        if (ex) passData = il2cpp_class_from_type(il2cpp_method_get_param(ex, 0));
        (void)it;
    }
    Il2CppClass* settings = FindClass("DLSS", "Settings");
    Il2CppClass* rendererFeature = FindClass("UnityEngine.Rendering.Universal", "ScriptableRendererFeature");
    R.camData = FindClass("UnityEngine.Rendering.Universal", "UniversalCameraData");
    Il2CppClass* resources = FindClass("UnityEngine", "Resources");
    Il2CppClass* texHandle = FindClass("UnityEngine.Rendering.RenderGraphModule", "TextureHandle");
    Il2CppClass* rtHandle = FindClass("UnityEngine.Rendering", "RTHandle");
    Il2CppClass* texture = FindClass("UnityEngine", "Texture");
    Il2CppClass* object = FindClass("UnityEngine", "Object");
    Il2CppClass* cmdBuf = FindClass("UnityEngine.Rendering", "CommandBuffer");
    Il2CppClass* unsafeCtx = FindClass("UnityEngine.Rendering.RenderGraphModule", "UnsafeGraphContext");
    // UnsafeCommandBuffer (a BaseCommandBuffer): taken from the context's field, whatever its namespace.
    FieldInfo* cmdField = unsafeCtx ? il2cpp_class_get_field_from_name(unsafeCtx, "cmd") : nullptr;
    Il2CppClass* baseCmd = cmdField ? il2cpp_class_from_type(il2cpp_field_get_type(cmdField)) : nullptr;
    Il2CppClass* ctxContainer = FindClass("UnityEngine.Rendering", "ContextContainer");
    if (!R.feature || !pass || !passData || !settings || !rendererFeature || !R.camData || !resources || !texHandle ||
        !rtHandle || !texture || !object || !cmdBuf || !baseCmd || !unsafeCtx || !ctxContainer) {
        Log("A class is missing (feature %p pass %p passData %p settings %p camData %p texHandle %p rtHandle %p "
            "baseCmd %p unsafeCtx %p ctxContainer %p)", R.feature, pass, passData, settings, R.camData, texHandle,
            rtHandle, baseCmd, unsafeCtx, ctxContainer);
        return false;
    }
    R.findAll = FindMethod(resources, "FindObjectsOfTypeAll", 1);
    R.setActive = FindMethod(rendererFeature, "SetActive", 1);
    R.toRTHandle = FindMethod(texHandle, "op_Implicit", 1, "UnityEngine.Rendering.RTHandle");
    R.nativePtr = FindMethod(texture, "GetNativeTexturePtr", 0);
    R.issueEvent = FindMethod(cmdBuf, "IssuePluginEventAndData", 3);
    R.jitter = FindMethod(pass, "UpdateJitterMatrix", 3);
    R.record = FindMethod(pass, "RecordRenderGraph", 2);
    R.execute = FindMethod(pass, "ExecutePass", 2);
    R.offCurrentSettings = FieldOffset(R.feature, "currentSettings");
    R.offUpdatedSettings = FieldOffset(R.feature, "updatedSettings");
    R.offScaleRatio = FieldOffset(settings, "scaleRatio");
    R.offOptimal = FieldOffset(settings, "optimalScaling");
    R.offIn = FieldOffset(passData, "input");
    R.offDepth = FieldOffset(passData, "depth");
    R.offMotion = FieldOffset(passData, "motion");
    R.offOut = FieldOffset(passData, "output");
    R.offRT = FieldOffset(rtHandle, "m_RT");
    R.offExternal = FieldOffset(rtHandle, "m_ExternalTexture");
    R.offCachedPtr = FieldOffset(object, "m_CachedPtr");
    R.offCtxCmd = FieldOffset(unsafeCtx, "cmd");
    R.offWrapped = FieldOffset(baseCmd, "m_WrappedCommandBuffer");
    R.offItems = FieldOffset(ctxContainer, "m_Items");
    R.urpAsset = FindClass("UnityEngine.Rendering.Universal", "UniversalRenderPipelineAsset");
    R.offRenderScale = FieldOffset(R.urpAsset, "m_RenderScale");
    const bool ok = R.findAll && R.setActive && R.toRTHandle && R.nativePtr && R.issueEvent && R.jitter && R.record &&
                    R.execute && R.offCurrentSettings >= 0 && R.offUpdatedSettings >= 0 && R.offScaleRatio >= 0 &&
                    R.offOptimal >= 0 && R.offIn >= 0 && R.offDepth >= 0 && R.offMotion >= 0 && R.offOut >= 0 &&
                    R.offRT >= 0 && R.offExternal >= 0 && R.offCachedPtr >= 0 && R.offCtxCmd >= 0 &&
                    R.offWrapped >= 0 && R.offItems >= 0 && R.urpAsset && R.offRenderScale >= 0;
    Log("IL2CPP lookups %s (ExecutePass RVA 0x%llx, RecordRenderGraph RVA 0x%llx, UpdateJitterMatrix RVA 0x%llx)",
        ok ? "complete" : "INCOMPLETE", (unsigned long long)Rva(Code(R.execute)),
        (unsigned long long)Rva(Code(R.record)), (unsigned long long)Rva(Code(R.jitter)));
    return ok;
}

// ---------------------------------------------------------------------------------------------
// Native texture cache. Texture.GetNativeTexturePtr syncs with Unity's render thread, so each
// texture is asked once and kept (with a reference) by its native Unity object; the cache is
// refreshed every few seconds in case Unity recreated a texture behind the same object.
// ---------------------------------------------------------------------------------------------
struct CacheEntry { void* key; ID3D11Resource* res; };
static CacheEntry g_cache[32];
static int g_cacheCount;
struct Retired { ID3D11Resource* res; int frame; };
static Retired g_retired[128];
static int g_retiredCount;
static int g_frameNo;  // ExecutePass calls

static void FlushCache()
{
    for (int i = 0; i < g_cacheCount; ++i) {
        if (g_retiredCount < 128) g_retired[g_retiredCount++] = { g_cache[i].res, g_frameNo };
        else g_cache[i].res->Release();  // full: release now (rare)
    }
    g_cacheCount = 0;
}

static void ReleaseRetired()
{
    int w = 0;
    for (int i = 0; i < g_retiredCount; ++i) {
        // 32 frames after it left the cache no queued plugin event can still use it.
        if (g_frameNo - g_retired[i].frame > 32) g_retired[i].res->Release();
        else g_retired[w++] = g_retired[i];
    }
    g_retiredCount = w;
}

using ToRTHandleFn = Il2CppObject* (*)(void* textureHandle, const MethodInfo*);
using NativePtrFn = void* (*)(Il2CppObject* texture, const MethodInfo*);

static ID3D11Resource* Native(char* textureHandle)
{
    alignas(16) char copy[16];
    memcpy(copy, textureHandle, 16);
    Il2CppObject* rth = ((ToRTHandleFn)Code(R.toRTHandle))(copy, R.toRTHandle);
    if (!rth) return nullptr;
    Il2CppObject* tex = *(Il2CppObject**)((char*)rth + R.offRT);
    if (!tex) tex = *(Il2CppObject**)((char*)rth + R.offExternal);
    if (!tex) return nullptr;
    void* key = *(void**)((char*)tex + R.offCachedPtr);
    if (!key) return nullptr;
    for (int i = 0; i < g_cacheCount; ++i)
        if (g_cache[i].key == key) return g_cache[i].res;
    ID3D11Resource* res = (ID3D11Resource*)((NativePtrFn)Code(R.nativePtr))(tex, R.nativePtr);
    if (!res) return nullptr;
    res->AddRef();
    if (g_cacheCount == 32) FlushCache();
    g_cache[g_cacheCount++] = { key, res };
    return res;
}

// ---------------------------------------------------------------------------------------------
// Pass hooks (main thread, inside URP's render graph)
// ---------------------------------------------------------------------------------------------
static volatile bool g_active;   // feature switched on and hooks in place
static bool g_bypass;            // F6: the game's copy instead of DLSS
static bool g_resetNext = true;
static float g_jitterX, g_jitterY;
static bool g_haveJitter;
static DlssFrame g_frames[16];
static int g_executed, g_issued;
static Il2CppObject* g_lastCamera;

using RecordFn = void (*)(Il2CppObject*, Il2CppObject*, Il2CppObject*, const MethodInfo*);
using ExecuteFn = void (*)(Il2CppObject*, Il2CppObject*, const MethodInfo*);
using JitterFn = void (*)(Il2CppObject** camData, int phases, float* offset, const MethodInfo*);
using IssueFn = void (*)(Il2CppObject* cmd, void* callback, int eventId, void* data, const MethodInfo*);
static RecordFn g_origRecord;
static ExecuteFn g_origExecute;

static Il2CppObject* FindCameraData(Il2CppObject* frameData)
{
    void* items = frameData ? *(void**)((char*)frameData + R.offItems) : nullptr;
    if (!items) return nullptr;
    const int stride = il2cpp_class_array_element_size(il2cpp_object_get_class((Il2CppObject*)items));
    const uint32_t n = il2cpp_array_length(items);
    static uint32_t hint = UINT32_MAX;
    if (hint < n) {
        Il2CppObject* o = *(Il2CppObject**)((char*)items + 0x20 + (size_t)hint * stride);
        if (o && il2cpp_object_get_class(o) == R.camData) return o;
    }
    for (uint32_t i = 0; i < n; ++i) {
        Il2CppObject* o = *(Il2CppObject**)((char*)items + 0x20 + (size_t)i * stride);
        if (o && il2cpp_object_get_class(o) == R.camData) { hint = i; return o; }
    }
    return nullptr;
}

static int JitterPhases()
{
    // NVIDIA: 8 * (output / render)^2 phases.
    return (int)ceilf(8.0f * g_cfg.scaleRatio * g_cfg.scaleRatio);
}

static void RecordDetour(Il2CppObject* self, Il2CppObject* graph, Il2CppObject* frameData, const MethodInfo* mi)
{
    g_haveJitter = false;
    if (g_active && !g_bypass) {
        if (Il2CppObject* cd = FindCameraData(frameData)) {
            float off[2] = {};
            Il2CppObject* ref = cd;
            ((JitterFn)Code(R.jitter))(&ref, JitterPhases(), off, R.jitter);
            g_jitterX = off[0], g_jitterY = off[1];
            g_haveJitter = true;
            // The camera behind this frame (UniversalCameraData.camera): log changes.
            static int offCam = FieldOffset(R.camData, "camera");
            Il2CppObject* cam = offCam >= 0 ? *(Il2CppObject**)((char*)cd + offCam) : nullptr;
            if (cam != g_lastCamera) {
                Log("DLSS pass camera: %p (was %p)", cam, g_lastCamera);
                if (g_lastCamera) g_resetNext = true;
                g_lastCamera = cam;
            }
        }
    }
    g_origRecord(self, graph, frameData, mi);
}

static void ExecuteDetour(Il2CppObject* passData, Il2CppObject* ctx, const MethodInfo* mi)
{
    ++g_executed;
    ++g_frameNo;
    if (!g_active || g_bypass || !g_haveJitter || RenderFailed() || !passData || !ctx) {
        g_origExecute(passData, ctx, mi);
        return;
    }
    if (g_frameNo % 300 == 0 || InterlockedExchange(&g_flushTextures, 0)) FlushCache();
    ReleaseRetired();
    char* pd = (char*)passData;
    DlssFrame& f = g_frames[g_issued % 16];
    f.color = Native(pd + R.offIn);
    f.depth = Native(pd + R.offDepth);
    f.motion = Native(pd + R.offMotion);
    f.output = Native(pd + R.offOut);
    Il2CppObject* unsafeCmd = *(Il2CppObject**)((char*)ctx + R.offCtxCmd);
    Il2CppObject* cmd = unsafeCmd ? *(Il2CppObject**)((char*)unsafeCmd + R.offWrapped) : nullptr;
    if (!f.color || !f.depth || !f.motion || !f.output || !cmd) {
        static int warned;
        if (warned++ < 5)
            Log("ExecutePass: input missing (color %p depth %p motion %p output %p cmd %p); game copy used",
                f.color, f.depth, f.motion, f.output, cmd);
        g_origExecute(passData, ctx, mi);
        return;
    }
    f.jitterX = g_cfg.jitterSignX * g_jitterX;
    f.jitterY = g_cfg.jitterSignY * g_jitterY;
    f.motionSignX = g_cfg.motionSignX;
    f.motionSignY = g_cfg.motionSignY;
    f.reset = g_resetNext;
    f.preset = g_cfg.preset;
    g_resetNext = false;
    ((IssueFn)Code(R.issueEvent))(cmd, (void*)&RenderEvent, 0, &f, R.issueEvent);
    if (g_issued++ == 0) Log("First DLSS frame queued (jitter %.3f %.3f)", g_jitterX, g_jitterY);
}

// ---------------------------------------------------------------------------------------------
// Switching the feature on (main thread)
// ---------------------------------------------------------------------------------------------
static bool Activate(bool enable = true)
{
    void* args[1] = { il2cpp_type_get_object(il2cpp_class_get_type(R.feature)) };
    Il2CppObject* exc = nullptr;
    Il2CppObject* arr = il2cpp_runtime_invoke(R.findAll, nullptr, args, &exc);
    if (LogException("FindObjectsOfTypeAll", exc) || !arr || !il2cpp_array_length(arr)) return false;
    const uint32_t n = il2cpp_array_length(arr);
    for (uint32_t i = 0; i < n; ++i) {
        Il2CppObject* o = ArrayAt(arr, i);
        Il2CppObject* s = *(Il2CppObject**)((char*)o + R.offCurrentSettings);
        if (s) {
            *(float*)((char*)s + R.offScaleRatio) = g_cfg.scaleRatio;
            *(bool*)((char*)s + R.offOptimal) = false;
        }
        *(bool*)((char*)o + R.offUpdatedSettings) = true;
        bool on = enable;
        void* a[1] = { &on };
        exc = nullptr;
        il2cpp_runtime_invoke(R.setActive, o, a, &exc);
        if (LogException("SetActive", exc)) return false;
    }
    Log("DLSS feature switched %s (%u object(s)), scale ratio %.3f", enable ? "on" : "off", n, g_cfg.scaleRatio);
    return true;
}

// The game sets URP's render scale from its own setting when a scene loads, which undoes the
// feature's. Put ours back whenever it differs (checked twice a second, main thread).
static float g_gameScale = 1.0f;  // the render scale the game itself sets (restored when DLSS is off)

static void EnforceRenderScale(float want)
{
    // The pipeline asset lives for the whole session: found once (FindObjectsOfTypeAll scans
    // every object, too slow to run twice a second).
    static Il2CppObject* assets[4];
    static uint32_t count;
    if (!count) {
        void* args[1] = { il2cpp_type_get_object(il2cpp_class_get_type(R.urpAsset)) };
        Il2CppObject* exc = nullptr;
        Il2CppObject* arr = il2cpp_runtime_invoke(R.findAll, nullptr, args, &exc);
        if (exc || !arr) return;
        for (uint32_t i = 0, n = il2cpp_array_length(arr); i < n && count < 4; ++i) assets[count++] = ArrayAt(arr, i);
        Log("URP pipeline asset(s): %u", count);
        if (!count) return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        float* p = (float*)((char*)assets[i] + R.offRenderScale);
        if (fabsf(*p - want) < 0.001f) continue;
        static int logged;
        if (logged++ < 20) Log("Render scale was %.3f; set to %.3f", *p, want);
        if (!g_bypass && fabsf(*p - 1.0f / g_cfg.scaleRatio) > 0.001f) g_gameScale = *p;  // the game's own value
        *p = want;
    }
}

static bool InstallPassHooks()
{
    void* rec = Code(R.record);
    void* exe = Code(R.execute);
    if (MH_CreateHook(rec, (void*)RecordDetour, (void**)&g_origRecord) != MH_OK ||
        MH_CreateHook(exe, (void*)ExecuteDetour, (void**)&g_origExecute) != MH_OK ||
        MH_EnableHook(rec) != MH_OK || MH_EnableHook(exe) != MH_OK) {
        Log("Pass hooks failed");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Main thread (message loop)
// ---------------------------------------------------------------------------------------------
static DWORD g_mainTid;
static ULONGLONG g_readyAt, g_nextTry, g_nextStatus;
static int g_stage;  // 0 waiting, 1 resolved, 2 running, -1 gave up
static bool g_keys[4];

static void ShowState()
{
    wchar_t text[128];
    if (g_bypass)
        swprintf_s(text, L"DLSS: Off   (%s when on)", kModes[g_mode].label);
    else
        swprintf_s(text, L"DLSS: On   %s (%d%%)", kModes[g_mode].label, kModes[g_mode].percent);
    Overlay_Show(text);
}

static bool Pressed(int vk, bool& prev)
{
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !prev;
    prev = down;
    if (!edge) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static void OnMainThread()
{
    if (!g_readyAt || g_stage < 0) return;
    const ULONGLONG now = GetTickCount64();
    if (g_stage == 0) {
        if (now - g_readyAt < 5000) return;
        if (!Resolve()) { g_stage = -1; Log("Unsupported game version: DLSS stays off."); return; }
        g_stage = 1;
    }
    if (g_stage == 1) {
        if (now < g_nextTry) return;
        g_nextTry = now + 2000;
        if (!Activate()) return;  // feature not loaded yet: retry
        if (!InstallPassHooks()) { g_stage = -1; return; }
        g_active = true;
        g_stage = 2;
        ShowState();
        g_nextStatus = now + 10000;
        return;
    }
    static ULONGLONG nextScale;
    if (now >= nextScale) {
        nextScale = now + 500;
        if (!g_bypass) EnforceRenderScale(1.0f / g_cfg.scaleRatio);
    }
    if (now >= g_nextStatus) {
        g_nextStatus = now + 30000;
        Log("Status: %s (%d passes, %d DLSS frames queued)", g_bypass ? "off (toggle key)" : RenderStatus().c_str(),
            g_executed, g_issued);
    }
    if (g_toggleKey && Pressed(g_toggleKey, g_keys[0])) {
        g_bypass = !g_bypass;
        g_resetNext = true;
        Activate(!g_bypass);
        EnforceRenderScale(g_bypass ? g_gameScale : 1.0f / g_cfg.scaleRatio);
        FlushCache();  // Unity reallocates its render textures at the new size
        Log("Toggle: DLSS %s", g_bypass ? "off (the game as it ships)" : "on");
        ShowState();
    }
    if (g_modeKey && Pressed(g_modeKey, g_keys[3])) {
        g_mode = (g_mode + 1) % (int)(sizeof(kModes) / sizeof(kModes[0]));
        g_cfg.scaleRatio = kModes[g_mode].ratio;
        WritePrivateProfileStringW(L"DLSS", L"Mode", kModes[g_mode].name, g_ini);
        if (!g_bypass) {
            g_resetNext = true;
            Activate(true);
            EnforceRenderScale(1.0f / g_cfg.scaleRatio);
            FlushCache();
        }
        Log("Mode: %ls (scale ratio %.3f)%s", kModes[g_mode].name, g_cfg.scaleRatio, g_bypass ? ", DLSS is off" : "");
        ShowState();
    }
    if (!g_cfg.debugKeys) return;
    if (Pressed(VK_F8, g_keys[1])) {
        static int i = 0;
        i = (i + 1) & 3;
        g_cfg.jitterSignX = (i & 1) ? 1.0f : -1.0f;
        g_cfg.jitterSignY = (i & 2) ? 1.0f : -1.0f;
        g_resetNext = true;
        Log("F8: jitter signs X %+.0f Y %+.0f", g_cfg.jitterSignX, g_cfg.jitterSignY);
    }
    if (Pressed(VK_F9, g_keys[2])) {
        static int i = 0;
        i = (i + 1) & 3;
        g_cfg.motionSignX = (i & 1) ? 1.0f : -1.0f;
        g_cfg.motionSignY = (i & 2) ? 1.0f : -1.0f;
        g_resetNext = true;
        Log("F9: motion signs X %+.0f Y %+.0f", g_cfg.motionSignX, g_cfg.motionSignY);
    }
}

static int SehMainThread()
{
    __try { OnMainThread(); return 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("Main-thread step crashed (0x%08lx); DLSS stays as it is.", GetExceptionCode());
        g_stage = -1;
        return 1;
    }
}

using PeekFn = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);
static PeekFn g_origPeek;
static bool g_inPeek;
static BOOL WINAPI PeekDetour(LPMSG m, HWND h, UINT a, UINT b, UINT r)
{
    if (g_mainTid && GetCurrentThreadId() == g_mainTid && !g_inPeek) {
        g_inPeek = true;  // runtime_invoke may pump messages itself
        SehMainThread();
        g_inPeek = false;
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
    ((DWORD*)out)[0] = tid;
    *(HWND*)((char*)out + 8) = w;
    return FALSE;
}

static DWORD WINAPI Worker(LPVOID)
{
    Log("StageTourDLSS %s starting.", STD_VERSION);
    LoadConfig();
    if (!g_cfg.enabled) { Log("Disabled in StageTourDLSS.ini; the game runs as it ships."); return 0; }
    wchar_t dlss[MAX_PATH];
    swprintf_s(dlss, L"%s\\nvngx_dlss.dll", g_dir);
    if (GetFileAttributesW(dlss) == INVALID_FILE_ATTRIBUTES) {
        Log("nvngx_dlss.dll is not next to StageTour.exe; DLSS stays off.");
        return 0;
    }
    for (int i = 0; i < 600 && !(g_ga = GetModuleHandleW(L"GameAssembly.dll")); ++i) Sleep(100);
    if (!g_ga) { Log("GameAssembly.dll never loaded."); return 0; }
    if (!LoadApi()) return 0;
    struct { DWORD tid; DWORD pad; HWND wnd; } found = {};
    for (int i = 0; i < 1200 && !found.tid; ++i) { EnumWindows(FindUnityWindow, (LPARAM)&found); if (!found.tid) Sleep(100); }
    const DWORD tid = found.tid;
    if (!tid) { Log("Unity window never appeared."); return 0; }
    Overlay_Init(found.wnd);
    for (int i = 0; i < 1200 && !il2cpp_domain_get(); ++i) Sleep(100);
    if (MH_Initialize() != MH_OK) { Log("MinHook init failed."); return 0; }
    void* peek = (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PeekMessageW");
    if (MH_CreateHook(peek, (void*)PeekDetour, (void**)&g_origPeek) != MH_OK || MH_EnableHook(peek) != MH_OK) {
        Log("PeekMessageW hook failed."); return 0;
    }
    g_mainTid = tid;
    g_readyAt = GetTickCount64();
    Log("Waiting for the game's main thread (window thread %lu).", tid);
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
