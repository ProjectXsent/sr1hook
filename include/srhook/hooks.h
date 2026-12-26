#pragma once
#include <windows.h>

namespace srhook {

// Installed in the game's WndProc slot. NOTE: __cdecl on purpose - the original build was
// compiled that way (plain `ret`), and every path ends with a plain `ret` or a tail jump.
LRESULT __cdecl WndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Replaces the call at kAspectCallSite: runs the original callee, then stores width/height as a float.
int __cdecl AspectHook();

// Called through kViewportFnSlot in place of the game's viewport setup: builds a D3DVIEWPORT2
// matching the current resolution and calls IDirect3DViewport2::SetViewport2.
void __cdecl ViewportHook();

// DebugKeys=1 (default): the debug hotkeys work (M, numpad *, numpad -, `, and 2/3/5 with -t2p).
// 0 turns all of them off. F9 (widescreen toggle) is not a debug key and always works.
void SetDebugKeys(int enabled);

// AltF4Fix=1 (default): Alt+F4 closes the game the same way the window's close button does.
void SetAltF4Fix(int enabled);
bool DebugKeysEnabled();

// Writes seconds * 1000 as a 16-bit immediate at kToggleImm16 and clears kToggleClearVar.
void SetToggleImmediate(int seconds);

} // namespace srhook
