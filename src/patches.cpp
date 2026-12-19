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
    const size_t nPtr = legacy ? std::size(g_pointerPatches) : 2;
    ApplyPointerPatches(g_pointerPatches, nPtr);
    if (legacy) ApplyBytePatches(g_bytePatches, std::size(g_bytePatches));
    else        ApplyBytePatches(g_bytePatches + 1, 1);          // jump patch only
    SRHOOK_LOG("applied %u pointer patches (legacy widescreen=%d)", unsigned(nPtr), int(legacy));
}

} // namespace srhook
