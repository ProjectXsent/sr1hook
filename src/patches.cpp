#include "srhook/patches.h"
#include "srhook/addresses.h"
#include "srhook/hooks.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"
#include "srhook/widescreen.h"
#include <iterator>

namespace srhook {
using namespace addr;

namespace {

// Table 1 of the original (.data 0x1000C050)
PointerPatch g_pointerPatches[] = {
    // The aspect call is redirected so we can publish width/height as a float after it runs.
    { kAspectCallSite, reinterpret_cast<uintptr_t>(&AspectHook), PatchKind::Rel32, 0 },
    // First display init at startup: without this, widescreen only appears after a re-init.
    { kInitAspectCall, reinterpret_cast<uintptr_t>(&AspectHook), PatchKind::Rel32, 0 },
    // The original pointed this at a 'jmp [0x4AB3F0]' stub inside the DLL; retargeting
    // directly to the game function is behaviour-identical.
    { kRedirectSite,   kRedirectTarget,                          PatchKind::Rel32, 0 },
    // Function-pointer slot used by the patched viewport code below.
    { kViewportFnSlot, reinterpret_cast<uintptr_t>(&ViewportHook), PatchKind::Dword, 0 },
};

// Table 2 of the original (.data 0x1000C090)
BytePatch g_bytePatches[] = {
    // call dword ptr [0x4EBC00]; jmp short +0x58
    { kViewportCode,  { 0xFF, 0x15, 0x00, 0xBC, 0x4E, 0x00, 0xEB, 0x58 }, 8, {} },
    // jmp short +0x13
    { kJumpPatchCode, { 0xEB, 0x13 },                                     2, {} },
};

} // namespace

void ApplyAllPatches()
{
    // Widescreen=1 (default): only the display-init hook and the unrelated patches are installed;
    // the SR1Patch-style widescreen patches are applied from AspectHook once the resolution is known.
    // Widescreen=0: also the original SRHook viewport patches (pointer index 2, byte index 0).
    const bool legacy = WidescreenMode() != 1;
    const size_t nPtr = legacy ? std::size(g_pointerPatches) : 3;
    ApplyPointerPatches(g_pointerPatches, nPtr);
    if (legacy) ApplyBytePatches(g_bytePatches, std::size(g_bytePatches));
    else        ApplyBytePatches(g_bytePatches + 1, 1);          // jump patch only
    SRHOOK_LOG("applied %u pointer patches (legacy widescreen=%d)", unsigned(nPtr), int(legacy));
}

namespace {

bool PatchIfMatches(const char* name, uintptr_t address, const uint8_t* expect, const uint8_t* data, size_t len)
{
    const uint8_t* mem = reinterpret_cast<const uint8_t*>(address);
    for (size_t i = 0; i < len; ++i) {
        if (mem[i] != expect[i]) {
            g_log.Printf("%s: unexpected bytes at %08X - patch skipped", name, unsigned(address));
            return false;
        }
    }
    const bool ok = WriteMemory(address, data, len);
    g_log.Printf("%s: %s at %08X", name, ok ? "applied" : "write failed", unsigned(address));
    return ok;
}

} // namespace

void ApplyOptionalPatches(int altTabFix, int skipConfig)
{
    if (altTabFix) {
        // Remove a call (E8 65 96 FF FF) in the window procedure path that breaks Alt-Tab.
        static const uint8_t expect[5] = { 0xE8, 0x65, 0x96, 0xFF, 0xFF };
        static const uint8_t data[5]   = { 0x90, 0x90, 0x90, 0x90, 0x90 };
        PatchIfMatches("AltTabFix", kAltTabCall, expect, data, 5);
    }
    if (skipConfig) {
        // Config dialog result: instead of returning (pop edi/esi/ebp; mov eax,1) jump back to the code
        // that carries on with the saved settings.
        static const uint8_t expect[5] = { 0x5F, 0x5E, 0x5D, 0xB8, 0x01 };
        static const uint8_t data[5]   = { 0xE9, 0xFE, 0xF8, 0xFF, 0xFF };
        PatchIfMatches("SkipConfig", kSkipConfigRet, expect, data, 5);
    }
}

void ApplyWindowPatches(int runInBackground, int alwaysOnTop)
{
    if (runInBackground) {
        // mov dword ptr [eax+8], 0 ; mov dword ptr [0xC64FE4], 0. With the window still marked active
        // the main loop keeps running instead of sleeping in WaitMessage.
        static const uint8_t expect[17] = { 0xC7, 0x40, 0x08, 0x00, 0x00, 0x00, 0x00,
                                            0xC7, 0x05, 0xE4, 0x4F, 0xC6, 0x00, 0x00, 0x00, 0x00, 0x00 };
        static const uint8_t data[17]   = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
                                            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
        PatchIfMatches("RunInBackground", kDeactivateCode, expect, data, 17);
    }
    if (!alwaysOnTop) {
        static const uint8_t expect[2] = { 0x6A, 0x08 };
        static const uint8_t data[2]   = { 0x6A, 0x00 };
        PatchIfMatches("AlwaysOnTop", kWindowExStyle, expect, data, 2);
    }
}

} // namespace srhook

