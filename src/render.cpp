// Render-thread side: Unity calls RenderEvent from its render thread at the point in the frame
// where the game's DLSS pass would have drawn (CommandBuffer.IssuePluginEventAndData, queued by
// the ExecutePass hook in main.cpp). Here:
//   1. depth (a depth-stencil format NGX can't read) is copied to an r32f texture by a tiny
//      compute shader;
//   2. DLSS writes into our own UAV texture of the output's size and format (the game's output
//      render texture has no unordered access), which is then copied into the game's output.
// The compute stage's bindings are saved and put back around all of it (CsState), as in
// VisageDLSS; Unity's own state cache is invalidated by Unity after a plugin event.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11_1.h>
#include <d3dcompiler.h>

#include <mutex>
#include <string>

#include "common.hpp"
#include "dlss11.hpp"

namespace {

template <class T> void SafeRelease(T*& p) { if (p) p->Release(); p = nullptr; }

std::mutex g_mutex;
}  // namespace
volatile long g_flushTextures;
namespace {
std::string g_status = "waiting for the first frame";
ID3D11Device* g_device = nullptr;
bool g_failed = false;  // device-level failure: stop trying (the game's own copy runs instead)
ID3D11ComputeShader* g_depthCs = nullptr;
ID3D11ComputeShader* g_motionCs = nullptr;

struct Targets {
    UINT depthW = 0, depthH = 0;
    ID3D11Texture2D* depth = nullptr;  // r32f copy of the depth
    ID3D11UnorderedAccessView* depthUav = nullptr;
    UINT motionW = 0, motionH = 0;
    ID3D11Texture2D* motion = nullptr;  // rg16f copy of the motion vectors (the game's are typeless)
    ID3D11UnorderedAccessView* motionUav = nullptr;
    UINT outW = 0, outH = 0;
    DXGI_FORMAT outFormat = DXGI_FORMAT_UNKNOWN;
    ID3D11Texture2D* out = nullptr;  // DLSS output, then copied into the game's
} g_t;

struct CsState {
    ID3D11ComputeShader* cs = nullptr;
    ID3D11ClassInstance* inst[256] = {};
    UINT numInst = 256;
    ID3D11Buffer* cb[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
    UINT cbFirst[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
    UINT cbCount[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
    ID3D11ShaderResourceView* srv[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
    ID3D11UnorderedAccessView* uav[D3D11_1_UAV_SLOT_COUNT] = {};
    ID3D11SamplerState* smp[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT] = {};

    void Save(ID3D11DeviceContext1* c) {
        numInst = 256;
        c->CSGetShader(&cs, inst, &numInst);
        c->CSGetConstantBuffers1(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, cb, cbFirst, cbCount);
        c->CSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, srv);
        c->CSGetUnorderedAccessViews(0, D3D11_1_UAV_SLOT_COUNT, uav);
        c->CSGetSamplers(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT, smp);
    }
    void Restore(ID3D11DeviceContext1* c) {
        c->CSSetShader(cs, numInst ? inst : nullptr, numInst);
        c->CSSetConstantBuffers1(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, cb, cbFirst, cbCount);
        static const UINT keep[D3D11_1_UAV_SLOT_COUNT] = {
#define K8 UINT(-1), UINT(-1), UINT(-1), UINT(-1), UINT(-1), UINT(-1), UINT(-1), UINT(-1)
            K8, K8, K8, K8, K8, K8, K8, K8
#undef K8
        };
        c->CSSetUnorderedAccessViews(0, D3D11_1_UAV_SLOT_COUNT, uav, keep);
        c->CSSetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, srv);
        c->CSSetSamplers(0, D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT, smp);
        SafeRelease(cs);
        for (UINT i = 0; i < numInst && i < 256; ++i) SafeRelease(inst[i]);
        for (auto*& p : cb) SafeRelease(p);
        for (auto*& p : srv) SafeRelease(p);
        for (auto*& p : uav) SafeRelease(p);
        for (auto*& p : smp) SafeRelease(p);
    }
};

const char kMotionCs[] =
    "Texture2D<float2> src : register(t0);\n"
    "RWTexture2D<float2> dst : register(u0);\n"
    "[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) { dst[id] = src[id]; }\n";

const char kDepthCs[] =
    "Texture2D<float> src : register(t0);\n"
    "RWTexture2D<float> dst : register(u0);\n"
    "[numthreads(8, 8, 1)] void main(uint2 id : SV_DispatchThreadID) { dst[id] = src[id]; }\n";

bool CreateShader(ID3D11Device* d, const char* src, size_t len, ID3D11ComputeShader** out)
{
    HMODULE comp = LoadLibraryW(L"d3dcompiler_47.dll");
    auto compile = comp ? (decltype(&D3DCompile))GetProcAddress(comp, "D3DCompile") : nullptr;
    if (!compile) { rd::Log("d3dcompiler_47.dll not found"); return false; }
    ID3DBlob* code = nullptr;
    ID3DBlob* errors = nullptr;
    HRESULT hr = compile(src, len, "copy", nullptr, nullptr, "main", "cs_5_0",
                         D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr)) {
        rd::Log("Copy shader failed to compile: %s", errors ? (const char*)errors->GetBufferPointer() : "?");
        SafeRelease(errors);
        return false;
    }
    hr = d->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, out);
    SafeRelease(code);
    SafeRelease(errors);
    return SUCCEEDED(hr);
}

// The SRV format that reads a depth(-stencil) texture's depth as a float.
DXGI_FORMAT DepthReadFormat(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: case DXGI_FORMAT_R16_UNORM: return DXGI_FORMAT_R16_UNORM;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

// A typed format with the same layout (for our UAV copy of a typeless output).
DXGI_FORMAT Typed(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    default: return f;
    }
}

bool EnsureTargets(ID3D11Device* d, const D3D11_TEXTURE2D_DESC& dd, const D3D11_TEXTURE2D_DESC& md,
                   const D3D11_TEXTURE2D_DESC& od, std::string& err)
{
    if (!g_t.motion || g_t.motionW != md.Width || g_t.motionH != md.Height) {
        SafeRelease(g_t.motionUav), SafeRelease(g_t.motion);
        D3D11_TEXTURE2D_DESC t = {};
        t.Width = md.Width, t.Height = md.Height, t.MipLevels = 1, t.ArraySize = 1;
        t.Format = DXGI_FORMAT_R16G16_FLOAT, t.SampleDesc.Count = 1, t.Usage = D3D11_USAGE_DEFAULT;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(d->CreateTexture2D(&t, nullptr, &g_t.motion)) ||
            FAILED(d->CreateUnorderedAccessView(g_t.motion, nullptr, &g_t.motionUav))) {
            err = "could not create the motion vector copy";
            return false;
        }
        g_t.motionW = md.Width, g_t.motionH = md.Height;
        rd::Log("Created %ux%u rg16f motion vector copy", md.Width, md.Height);
    }
    if (!g_t.depth || g_t.depthW != dd.Width || g_t.depthH != dd.Height) {
        SafeRelease(g_t.depthUav), SafeRelease(g_t.depth);
        D3D11_TEXTURE2D_DESC t = {};
        t.Width = dd.Width, t.Height = dd.Height, t.MipLevels = 1, t.ArraySize = 1;
        t.Format = DXGI_FORMAT_R32_FLOAT, t.SampleDesc.Count = 1, t.Usage = D3D11_USAGE_DEFAULT;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(d->CreateTexture2D(&t, nullptr, &g_t.depth)) ||
            FAILED(d->CreateUnorderedAccessView(g_t.depth, nullptr, &g_t.depthUav))) {
            err = "could not create the depth copy";
            return false;
        }
        g_t.depthW = dd.Width, g_t.depthH = dd.Height;
        rd::Log("Created %ux%u r32f depth copy", dd.Width, dd.Height);
    }
    const DXGI_FORMAT of = Typed(od.Format);
    if (!g_t.out || g_t.outW != od.Width || g_t.outH != od.Height || g_t.outFormat != of) {
        SafeRelease(g_t.out);
        D3D11_TEXTURE2D_DESC t = {};
        t.Width = od.Width, t.Height = od.Height, t.MipLevels = 1, t.ArraySize = 1;
        t.Format = of, t.SampleDesc.Count = 1, t.Usage = D3D11_USAGE_DEFAULT;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(d->CreateTexture2D(&t, nullptr, &g_t.out))) {
            err = "could not create the DLSS output (format " + std::to_string((int)of) + ")";
            return false;
        }
        g_t.outW = od.Width, g_t.outH = od.Height, g_t.outFormat = of;
        rd::Log("Created %ux%u DLSS output, format %d", od.Width, od.Height, (int)of);
    }
    return true;
}

bool Run(const DlssFrame& f, std::string& err)
{
    if (!f.color || !f.depth || !f.motion || !f.output) { err = "an input is missing"; return false; }
    ID3D11Device* d = nullptr;
    f.output->GetDevice(&d);
    if (!d) { err = "no device"; return false; }
    d->Release();  // the device outlives the frame; keep a plain pointer
    if (d != g_device) {
        g_device = d;
        rd::Log("Render thread: D3D11 device %p", (void*)d);
        if (!CreateShader(d, kDepthCs, sizeof(kDepthCs) - 1, &g_depthCs) ||
            !CreateShader(d, kMotionCs, sizeof(kMotionCs) - 1, &g_motionCs)) {
            g_failed = true;
            err = "copy shaders unavailable";
            return false;
        }
        if (!dlss11::Init(d, err)) { g_failed = true; return false; }
    }

    D3D11_TEXTURE2D_DESC cd, dd, md, od;
    ((ID3D11Texture2D*)f.color)->GetDesc(&cd);
    ((ID3D11Texture2D*)f.depth)->GetDesc(&dd);
    ((ID3D11Texture2D*)f.motion)->GetDesc(&md);
    ((ID3D11Texture2D*)f.output)->GetDesc(&od);
    static bool logged = false;
    if (!logged) {
        logged = true;
        rd::Log("Inputs: color %ux%u fmt %d, depth %ux%u fmt %d, motion %ux%u fmt %d, output %ux%u fmt %d bind 0x%x",
                cd.Width, cd.Height, cd.Format, dd.Width, dd.Height, dd.Format, md.Width, md.Height, md.Format, od.Width,
                od.Height, od.Format, od.BindFlags);
    }
    // Frames around a toggle or mode change, or a texture the cache kept after Unity replaced it:
    // inputs of different sizes, or an output that isn't a colour target. Skip and re-fetch.
    if (cd.Width != dd.Width || cd.Height != dd.Height || cd.Width != md.Width || cd.Height != md.Height ||
        od.Width < cd.Width || od.Height < cd.Height || DepthReadFormat(od.Format) != DXGI_FORMAT_UNKNOWN ||
        DepthReadFormat(cd.Format) != DXGI_FORMAT_UNKNOWN) {
        InterlockedExchange(&g_flushTextures, 1);
        err = "inputs don't match (skipped a frame)";
        return false;
    }
    const DXGI_FORMAT depthRead = DepthReadFormat(dd.Format);
    if (depthRead == DXGI_FORMAT_UNKNOWN) { err = "unexpected depth format " + std::to_string((int)dd.Format); return false; }
    if (md.Format != DXGI_FORMAT_R16G16_TYPELESS && md.Format != DXGI_FORMAT_R16G16_FLOAT) {
        err = "unexpected motion vector format " + std::to_string((int)md.Format);
        return false;
    }
    if (!EnsureTargets(d, dd, md, od, err)) return false;

    ID3D11DeviceContext* ctx = nullptr;
    d->GetImmediateContext(&ctx);
    ID3D11DeviceContext1* ctx1 = nullptr;
    ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&ctx1);
    ctx->Release();
    if (!ctx1) { err = "no ID3D11DeviceContext1"; return false; }

    static CsState saved;  // large: not on the stack
    saved.Save(ctx1);
    // Depth -> r32f.
    D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
    sv.Format = depthRead;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* depthSrv = nullptr;
    bool ok = SUCCEEDED(d->CreateShaderResourceView(f.depth, &sv, &depthSrv));
    if (ok) {
        ID3D11UnorderedAccessView* nullUav[D3D11_1_UAV_SLOT_COUNT] = {};
        ID3D11ShaderResourceView* nullSrv[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
        ctx1->CSSetUnorderedAccessViews(0, D3D11_1_UAV_SLOT_COUNT, nullUav, nullptr);
        ctx1->CSSetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, nullSrv);
        ctx1->CSSetShader(g_depthCs, nullptr, 0);
        ctx1->CSSetShaderResources(0, 1, &depthSrv);
        ctx1->CSSetUnorderedAccessViews(0, 1, &g_t.depthUav, nullptr);
        ctx1->Dispatch((dd.Width + 7) / 8, (dd.Height + 7) / 8, 1);
        ctx1->CSSetUnorderedAccessViews(0, 1, nullUav, nullptr);
        ctx1->CSSetShaderResources(0, 1, nullSrv);
        SafeRelease(depthSrv);
        // Motion vectors -> rg16f.
        sv.Format = DXGI_FORMAT_R16G16_FLOAT;
        ID3D11ShaderResourceView* motionSrv = nullptr;
        if (SUCCEEDED(d->CreateShaderResourceView(f.motion, &sv, &motionSrv))) {
            ctx1->CSSetShader(g_motionCs, nullptr, 0);
            ctx1->CSSetShaderResources(0, 1, &motionSrv);
            ctx1->CSSetUnorderedAccessViews(0, 1, &g_t.motionUav, nullptr);
            ctx1->Dispatch((md.Width + 7) / 8, (md.Height + 7) / 8, 1);
            ctx1->CSSetUnorderedAccessViews(0, 1, nullUav, nullptr);
            ctx1->CSSetShaderResources(0, 1, nullSrv);
            SafeRelease(motionSrv);
        } else {
            ok = false;
            err = "could not view the motion vectors";
        }
    } else {
        err = "could not view the depth";
    }

    if (ok) {
        dlss11::Inputs in;
        in.color = f.color;
        in.depth = g_t.depth;
        in.motion = g_t.motion;
        in.output = g_t.out;
        in.renderWidth = cd.Width < dd.Width ? cd.Width : dd.Width;
        in.renderHeight = cd.Height < dd.Height ? cd.Height : dd.Height;
        in.outputWidth = od.Width, in.outputHeight = od.Height;
        in.jitterX = f.jitterX, in.jitterY = f.jitterY;
        // URP motion vectors: UV-space (current - previous); DLSS wants pixels towards previous.
        in.motionScaleX = f.motionSignX * (float)md.Width;
        in.motionScaleY = f.motionSignY * (float)md.Height;
        in.reset = f.reset;
        in.preset = f.preset;
        ok = dlss11::Evaluate(ctx1, in, err);
        if (ok) ctx1->CopyResource(f.output, g_t.out);
    }
    saved.Restore(ctx1);
    ctx1->Release();
    return ok;
}

// Run behind an exception guard: a fault here disables DLSS (the game's own copy runs again)
// instead of taking the game down.
bool SehRun(const DlssFrame& f, std::string* err)
{
    __try {
        return Run(f, *err);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_failed = true;
        return false;
    }
}

}  // namespace

bool RenderFailed()
{
    return g_failed;
}

extern "C" void __stdcall RenderEvent(int, void* data)
{
    if (!data) return;
    DlssFrame& f = *(DlssFrame*)data;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_failed) return;
    std::string err;
    const bool ok = SehRun(f, &err);
    if (!ok && err.empty()) err = "crashed in the render thread";
    if (ok) {
        g_status = dlss11::Status();
    } else if (err != g_status) {
        g_status = err;
        rd::Log("DLSS frame failed: %s", err.c_str());
    }
}

std::string RenderStatus()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_status;
}
