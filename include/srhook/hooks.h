#pragma once
#include <windows.h>

namespace srhook {

// Installed in the game's WndProc slot. NOTE: __cdecl on purpose - the original build was
// compiled that way (plain `ret`), and every path ends with a plain `ret` or a tail jump.
LRESULT __cdecl WndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Replaces the call at kAspectCallSite: runs the original callee, then stores width/height as a float.
void __cdecl AspectHook();

// Called through kViewportFnSlot in place of the game's viewport setup: builds a D3DVIEWPORT2
// matching the current resolution and calls IDirect3DViewport2::SetViewport2.
void __cdecl ViewportHook();

// Writes seconds * 1000 as a 16-bit immediate at kToggleImm16 and clears kToggleClearVar.
void SetToggleImmediate(int seconds);

} // namespace srhook
