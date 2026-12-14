// Shared between the IL2CPP side (main.cpp), the render-thread side (render.cpp) and the NGX
// wrapper (dlss11.cpp).
#pragma once

#include <cstdint>
#include <string>

struct ID3D11Resource;

namespace rd {

// StageTourDLSS.log next to the game exe.
void Log(const char* fmt, ...);

// The folder of the game exe, with a trailing backslash.
const std::wstring& ExeDir();

}  // namespace rd

// Settings from StageTourDLSS.ini (read once at start; the debug keys change some live).
struct Config {
    bool enabled = true;
    float scaleRatio = 1.5f;  // output / render size: 1 = DLAA, 1.5 Quality, 1.72 Balanced, 2 Performance, 3 Ultra Performance
    int preset = -1;          // -1 Automatic, else NVSDK_NGX_DLSS_Hint_Render_Preset_* (10 = J, 11 = K, 12 = L, 13 = M)
    float jitterSignX = -1, jitterSignY = -1;
    float motionSignX = -1, motionSignY = -1;
    bool debugKeys = true;
};
extern Config g_cfg;

// One DLSS dispatch, filled on the main thread (ExecutePass) and consumed on Unity's render
// thread (plugin event). Resources hold a reference taken by the texture cache.
struct DlssFrame {
    ID3D11Resource* color = nullptr;
    ID3D11Resource* depth = nullptr;
    ID3D11Resource* motion = nullptr;
    ID3D11Resource* output = nullptr;
    float jitterX = 0, jitterY = 0;      // pixels, signs already applied
    float motionSignX = -1, motionSignY = -1;
    bool reset = false;
    int preset = -1;
};

// render.cpp: Unity plugin-event callback (render thread). data = DlssFrame*.
extern "C" void __stdcall RenderEvent(int eventId, void* data);
// Status line for the log ("running: 1920x1080 -> 3840x2160 ..." or the last error).
std::string RenderStatus();
// True once the render side gave up (no NGX, a fault): the game's own copy runs again.
bool RenderFailed();
// Set by the render side when the inputs don't fit together (a stale texture from the cache):
// the main thread empties its texture cache and clears this.
extern volatile long g_flushTextures;
