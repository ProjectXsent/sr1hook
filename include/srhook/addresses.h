// Fixed addresses inside kain2.exe (Soul Reaver 1, GOG build, image base 0x400000).
// Everything here was recovered from SRHook.dll. Where the *purpose* of an address is
// inferred rather than proven, the comment says "inferred".
#pragma once
#include <cstdint>

namespace srhook::addr {

// ---- Window procedure hook -------------------------------------------------------------
constexpr uintptr_t kWndProcSlot     = 0x0047B804; // DWORD holding the game's WndProc pointer (inferred: WNDCLASS.lpfnWndProc)
constexpr uintptr_t kOrigWndProc     = 0x0047B8B0; // game's original WndProc, called for non-WM_KEYDOWN messages

// Game functions the hotkeys jump into
constexpr uintptr_t kFnHotkeyM       = 0x004D86F0; // run after 'M' enables the toggle
constexpr uintptr_t kFnHotkeyMinus   = 0x0040C470; // run on numpad '-'

// ---- 'M' toggle ------------------------------------------------------------------------
constexpr uintptr_t kToggleJmp1      = 0x00497AF0; // byte: 0x74 (jz) <-> 0xEB (jmp short)
constexpr uintptr_t kToggleJmp2      = 0x00497B21; // byte: 0x74 (jz) <-> 0xEB (jmp short)
constexpr uintptr_t kToggleImm16     = 0x004D7312; // WORD immediate: 1000 (off) / 5000 (on)
constexpr uintptr_t kToggleClearVar  = 0x00B08380; // DWORD cleared to 0 after the immediate is written

// ---- '`' (VK_OEM_3) hotkey -------------------------------------------------------------
constexpr uintptr_t kStateBase       = 0x00C66D20; // address of a game object; byte at +0x172 is set to 4
constexpr uintptr_t kStateByteOffset = 0x172;

// ---- Frame limiter (FPSLimit) ----------------------------------------------------------
constexpr uintptr_t kFrameTimeImm1   = 0x004390F7; // imm8 frame time in ms (stock value 33 ~= 30 fps, inferred)
constexpr uintptr_t kFrameTimeImm2   = 0x00439109; // second copy of the same immediate

// ---- Aspect ratio / viewport (widescreen) ----------------------------------------------
constexpr uintptr_t kScreenWidthVar  = 0x00C409D4; // int, current width
constexpr uintptr_t kScreenHeightVar = 0x00C40B5C; // int, current height
constexpr uintptr_t kAspectFloat     = 0x004EC358; // float aspect ratio the renderer reads
constexpr uintptr_t kViewportPtrVar  = 0x00C40B74; // IDirect3DViewport2* (inferred from vtable slot 17 = SetViewport2)

constexpr uintptr_t kInitAspectCall  = 0x004760E3; // same callee, first display init
constexpr uintptr_t kAspectCallSite  = 0x0047619E; // E8/E9 rel32 redirected to AspectHook
constexpr uintptr_t kAspectOrigFn    = 0x004754E0; // original callee of that call
constexpr uintptr_t kRedirectSite    = 0x004ACE81; // E8/E9 rel32 redirected to kRedirectTarget
constexpr uintptr_t kRedirectTarget  = 0x004AB3F0;
constexpr uintptr_t kViewportFnSlot  = 0x004EBC00; // DWORD function-pointer slot -> ViewportHook
constexpr uintptr_t kViewportCode    = 0x00475A1B; // 8 bytes replaced by: call [kViewportFnSlot]; jmp +0x58
constexpr uintptr_t kJumpPatchCode   = 0x0047A204; // 2 bytes replaced by: jmp +0x13

// ---- Alt-Tab fix / skip config dialog ---------------------------------------------------
// Given as file offsets in kain2.exe; converted with VA = 0x400000 + 0xC00 + file offset
// (.text: RVA 0x1000 <-> raw 0x400). The bytes are verified before patching, so a wrong
// mapping or a different exe simply skips the patch (see patches.cpp).
constexpr uintptr_t kDeactivateCode  = 0x0047B907; // WM_ACTIVATE, focus lost: clears the active flags -> NOPs
constexpr uintptr_t kWindowExStyle   = 0x0047B86D; // push 8 (WS_EX_TOPMOST) before CreateWindowExA -> push 0
constexpr uintptr_t kAltTabCall      = 0x0047B946; // file 0x7AD46: E8 65 96 FF FF (call rel32) -> 5x NOP
constexpr uintptr_t kSkipConfigRet   = 0x0047B7C8; // file 0x7ABC8: 5F 5E 5D B8 01 -> E9 FE F8 FF FF (jmp 0x47B0CB)

} // namespace srhook::addr
