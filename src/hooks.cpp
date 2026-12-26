#include "srhook/hooks.h"
#include "srhook/hudfix.h"
#include "srhook/widescreen.h"
#include "srhook/addresses.h"
#include "srhook/patch_engine.h"

namespace srhook {
using namespace addr;

namespace {

template <typename T> inline T& At(uintptr_t a) { return *reinterpret_cast<T*>(a); }

// Layout of D3DVIEWPORT2 (ddraw/d3d 6 era), declared locally so no DirectX headers are needed.
struct D3DViewport2 {
    DWORD dwSize, dwX, dwY, dwWidth, dwHeight;
    float dvClipX, dvClipY, dvClipWidth, dvClipHeight, dvMinZ, dvMaxZ;
};
static_assert(sizeof(D3DViewport2) == 0x2C, "D3DVIEWPORT2 must be 44 bytes");

constexpr int kVtblSetViewport2 = 17; // IDirect3DViewport2::SetViewport2 (vtable offset 0x44)

constexpr WPARAM kVkM        = 0x4D;
constexpr WPARAM kVkMultiply = 0x6A;
constexpr WPARAM kVkSubtract = 0x6D;
constexpr WPARAM kVkOem3     = 0xC0;
constexpr WPARAM kVkF9       = 0x78;

bool g_toggle = false; // original: byte at 0x1000CE0D
bool g_debugKeys = true;
bool g_altF4Fix = true;

using GameFn = void(__cdecl*)();

} // namespace

void SetAltF4Fix(int enabled) { g_altF4Fix = enabled != 0; }
void SetDebugKeys(int enabled) { g_debugKeys = enabled != 0; }
bool DebugKeysEnabled() { return g_debugKeys; }

void SetToggleImmediate(int seconds)
{
    const int ms = seconds * 1000;
    WriteMemory(kToggleImm16, &ms, 2); // low 16 bits
    At<DWORD>(kToggleClearVar) = 0;
}

LRESULT __cdecl WndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    using WndProcFn = LRESULT(CALLBACK*)(HWND, UINT, WPARAM, LPARAM);

    // Same effect as the kain2_alt_f4.exe patch (code cave at 0x4EBB40): Alt+F4 runs the game's
    // WM_CLOSE handler. Bit 29 of lParam is set while Alt is held.
    if (g_altF4Fix && msg == WM_SYSKEYDOWN && wParam == VK_F4 && (lParam & (1 << 29)))
        return reinterpret_cast<WndProcFn>(kOrigWndProc)(hwnd, WM_CLOSE, 0, 0);

    if (msg != WM_KEYDOWN)
        return reinterpret_cast<WndProcFn>(kOrigWndProc)(hwnd, msg, wParam, lParam);

    // Only keys 0x4D..0xC0 are looked at. Every WM_KEYDOWN (handled or not) is swallowed:
    // the original never forwards key-down messages to the game's WndProc.
    if (!g_debugKeys && wParam != kVkF9)
        return 0;   // debug hotkeys disabled; the key press is swallowed like any other

    switch (wParam) {
    case kVkM:
        if (!g_toggle) {
            const BYTE jmp = 0xEB;
            WriteMemory(kToggleJmp1, &jmp, 1);
            WriteMemory(kToggleJmp2, &jmp, 1);
            SetToggleImmediate(5);
            g_toggle = true;
            reinterpret_cast<GameFn>(kFnHotkeyM)();
        } else {
            const BYTE jz = 0x74;
            WriteMemory(kToggleJmp1, &jz, 1);
            WriteMemory(kToggleJmp2, &jz, 1);
            SetToggleImmediate(1);
            g_toggle = false;
        }
        break;
    case kVkMultiply:
        ExitProcess(0);
        break;
    case kVkSubtract:
        reinterpret_cast<GameFn>(kFnHotkeyMinus)();
        break;
    case kVkF9:
        if (WidescreenMode() == 1) ToggleWidescreen();
        else                       ToggleHudFix();
        break;
    case kVkOem3:
        At<BYTE>(kStateBase + kStateByteOffset) = 4;
        break;
    default:
        break;
    }
    return 0;
}

int __cdecl AspectHook()
{
    // The resolution is already set here. SR1Patch patches before the display is built, so do the same.
    if (WidescreenMode() == 1)
        ApplyWidescreen();
    // Both callers test the result of the display init, so it has to be passed on.
    const int result = reinterpret_cast<int(__cdecl*)()>(kAspectOrigFn)();
    if (WidescreenMode() == 1) {
        ApplyWidescreen();          // SR1Patch-style widescreen (default)
        return result;
    }
    // legacy: publish width / height as the renderer's aspect ratio
    const float aspect = static_cast<float>(
        static_cast<double>(At<int>(kScreenWidthVar)) / static_cast<double>(At<int>(kScreenHeightVar)));
    WriteMemory(kAspectFloat, &aspect, sizeof(aspect));
    return result;
}

void __cdecl ViewportHook()
{
    const int w = At<int>(kScreenWidthVar);
    const int h = At<int>(kScreenHeightVar);
    const float invAspect = static_cast<float>(static_cast<double>(h) / static_cast<double>(w));

    D3DViewport2 vp = {};
    vp.dwSize       = sizeof(vp);
    vp.dwWidth      = static_cast<DWORD>(w);
    vp.dwHeight     = static_cast<DWORD>(h);
    vp.dvClipX      = -1.0f;
    vp.dvClipY      = invAspect;
    vp.dvClipWidth  = 2.0f;
    vp.dvClipHeight = invAspect * 2.0f;
    vp.dvMinZ       = 0.0f;
    vp.dvMaxZ       = 1.0f;

    void* viewport = At<void*>(kViewportPtrVar);
    void** vtbl = *reinterpret_cast<void***>(viewport);
    using SetViewport2Fn = long(__stdcall*)(void*, const D3DViewport2*);
    reinterpret_cast<SetViewport2Fn>(vtbl[kVtblSetViewport2])(viewport, &vp);
}

} // namespace srhook
