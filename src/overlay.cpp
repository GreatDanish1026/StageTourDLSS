// On-screen messages ("DLSS: On (Quality)") without drawing into the game: a small click-through,
// topmost, non-activating layered window centred near the top of the game window, faded out
// after a couple of seconds. It has its own thread and message loop, so the game's thread never
// waits on it. (Not visible over exclusive fullscreen; Stage Tour runs borderless by default.)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>

#include "common.hpp"

namespace {

const wchar_t kClass[] = L"StageTourDLSSMessage";
const UINT kShow = WM_APP + 1;
const DWORD kHoldMs = 1800, kFadeMs = 400;

CRITICAL_SECTION g_lock;
std::wstring g_text;
HWND g_wnd, g_game;
HANDLE g_ready;
ULONGLONG g_shownAt;
HFONT g_font;
int g_fontPx;

void Paint(HDC dc, const RECT& rc, const std::wstring& text)
{
    HBRUSH bg = CreateSolidBrush(RGB(20, 20, 24));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    HBRUSH edge = CreateSolidBrush(RGB(118, 185, 0));  // a green bar on the left
    RECT bar = { rc.left, rc.top, rc.left + g_fontPx / 5 + 2, rc.bottom };
    FillRect(dc, &bar, edge);
    DeleteObject(edge);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(240, 240, 240));
    HGDIOBJ old = SelectObject(dc, g_font);
    RECT t = rc;
    DrawTextW(dc, text.c_str(), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

void ShowNow()
{
    std::wstring text;
    EnterCriticalSection(&g_lock);
    text = g_text;
    LeaveCriticalSection(&g_lock);

    RECT game = {};
    if (!g_game || !GetWindowRect(g_game, &game) || game.right <= game.left) {
        game = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    const int gameH = game.bottom - game.top;
    const int px = gameH / 36 < 16 ? 16 : gameH / 36;
    if (px != g_fontPx) {
        if (g_font) DeleteObject(g_font);
        g_font = CreateFontW(-px, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        g_fontPx = px;
    }
    HDC screen = GetDC(nullptr);
    HGDIOBJ old = SelectObject(screen, g_font);
    SIZE sz = {};
    GetTextExtentPoint32W(screen, text.c_str(), (int)text.size(), &sz);
    SelectObject(screen, old);
    ReleaseDC(nullptr, screen);
    const int w = sz.cx + px * 2, h = sz.cy + px;
    const int x = game.left + ((game.right - game.left) - w) / 2, y = game.top + gameH / 12;
    SetWindowPos(g_wnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetLayeredWindowAttributes(g_wnd, 0, 230, LWA_ALPHA);
    InvalidateRect(g_wnd, nullptr, TRUE);
    UpdateWindow(g_wnd);
    g_shownAt = GetTickCount64();
    SetTimer(g_wnd, 1, 30, nullptr);
}

LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case kShow: ShowNow(); return 0;
    case WM_TIMER: {
        const ULONGLONG t = GetTickCount64() - g_shownAt;
        if (t >= kHoldMs + kFadeMs) {
            KillTimer(w, 1);
            ShowWindow(w, SW_HIDE);
        } else if (t > kHoldMs) {
            SetLayeredWindowAttributes(w, 0, (BYTE)(230 * (kHoldMs + kFadeMs - t) / kFadeMs), LWA_ALPHA);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT rc;
        GetClientRect(w, &rc);
        EnterCriticalSection(&g_lock);
        std::wstring text = g_text;
        LeaveCriticalSection(&g_lock);
        Paint(dc, rc, text);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(w, m, wp, lp);
}

DWORD WINAPI Thread(LPVOID)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                            kClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    SetEvent(g_ready);
    if (!g_wnd) { rd::Log("Message window could not be created (%lu)", GetLastError()); return 0; }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

}  // namespace

void Overlay_Init(HWND game)
{
    InitializeCriticalSection(&g_lock);
    g_game = game;
    g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (HANDLE h = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr)) CloseHandle(h);
    WaitForSingleObject(g_ready, 2000);
}

void Overlay_Show(const wchar_t* text)
{
    if (!g_wnd) return;
    EnterCriticalSection(&g_lock);
    g_text = text;
    LeaveCriticalSection(&g_lock);
    PostMessageW(g_wnd, kShow, 0, 0);
}
