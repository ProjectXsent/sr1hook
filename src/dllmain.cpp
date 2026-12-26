// SRHook - reconstructed from SRHook.dll (Soul Reaver 1, GOG build of kain2.exe).
//
// The DLL has no exports. Once loaded into the game process (injection, import patch or an
// ASI-style loader) DllMain applies all patches immediately.
#include "srhook/addresses.h"
#include "srhook/hooks.h"
#include "srhook/hudfix.h"
#include "srhook/ini.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"
#include "srhook/patches.h"
#include "srhook/widescreen.h"
#include "srhook/input.h"
#include "srhook/video.h"

namespace {

using namespace srhook;

bool   g_initialized = false;
double g_qpcFrequency = 0.0; // initialised by the original but never used afterwards

void InitTimer()
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcFrequency = static_cast<double>(f.QuadPart);
}

// [Hook] FPSLimit in SRHook.ini. 30 = stock behaviour (nothing patched). Otherwise both
// frame-time immediates in kain2.exe become round(1000 / fps) milliseconds.
void LoadConfigAndPatchFps()
{
    static const char kIniPath[] = ".\\SRHook.ini";
    constexpr int kDefaultFps = 30;

    Ini ini;
    if (!ini.Open(kIniPath))
        return;

    const int fps = ini.ReadInt("Hook", "FPSLimit", kDefaultFps, true);
    if (fps == kDefaultFps)
        return;
    if (fps <= 0) // the original had no guard (division by zero); skip instead
        return;

    long ms = static_cast<long>(1000.0f / fps + 0.5); // round half up (fps > 0)
    if (ms < 1)   ms = 1;     // the immediates are one byte wide
    if (ms > 255) ms = 255;
    const BYTE b = static_cast<BYTE>(ms);
    WriteMemory(addr::kFrameTimeImm1, &b, 1);
    WriteMemory(addr::kFrameTimeImm2, &b, 1);
    SRHOOK_LOG("FPSLimit=%d -> frame time %ld ms", fps, ms);
}

} // namespace

extern "C" BOOL APIENTRY DllMain(HINSTANCE, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH && !g_initialized) {
        // Route the game's WndProc slot through our hook.
        const uintptr_t hook = reinterpret_cast<uintptr_t>(&WndProcHook);
        WriteMemory(addr::kWndProcSlot, &hook, sizeof(hook));

        InitTimer();
        static const char kIniPath[] = ".\\SRHook.ini";
        Ini ini;
        const bool haveIni = ini.Open(kIniPath);

        // Log=1 in [Hook] writes SRHook.log; the default (0) creates no log file at all.
        if (haveIni && ini.ReadInt("Hook", "Log", 0, true) != 0) {
            g_log.Open("SRHook.log");
            g_log.SetEnabled(true);
        }

        SetDebugKeys(haveIni ? ini.ReadInt("Hook", "DebugKeys", 1, true) : 1);

        SetAltF4Fix(haveIni ? ini.ReadInt("Hook", "AltF4Fix", 1, true) : 1);

        LoadConfigAndPatchFps();
        SetWidescreenMode(haveIni ? ini.ReadInt("Hook", "Widescreen", 1, true) : 1);

        ApplyAllPatches();
        ApplyOptionalPatches(haveIni ? ini.ReadInt("Hook", "AltTabFix", 1, true) : 1,
                             haveIni ? ini.ReadInt("Hook", "SkipConfig", 0, true) : 0);
        ApplyWindowPatches(haveIni ? ini.ReadInt("Hook", "RunInBackground", 0, true) : 0,
                           haveIni ? ini.ReadInt("Hook", "AlwaysOnTop", 1, true) : 1);

        // SR1Patch-style input (SDL3 gamepad, DirectInput8 keyboard/mouse, camera control, rumble).
        SetControllerFix(haveIni ? ini.ReadInt("Hook", "ControllerFix", 1, true) : 1,
                         haveIni ? ini.ReadInt("Hook", "Vibration", 1, true) : 1);
        SetMouseControl(haveIni ? ini.ReadInt("Hook", "MouseControl", 1, true) : 1);
        InstallControllerFix();

        // SR1Patch-style Bink movie player.
        SetSkipIntro(haveIni ? ini.ReadInt("Hook", "SkipIntro", 0, true) : 0);
        InstallVideoPlayer();

        // The HUD remap belongs to the legacy (stretched 4:3) method only: the SR1Patch-style
        // widescreen lays out the 2D layer itself.
        if (WidescreenMode() != 1)
            InstallHudFix(haveIni ? &ini : nullptr);

        g_initialized = true;
    }
    return TRUE;
}
