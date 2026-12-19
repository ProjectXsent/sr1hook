#pragma once

namespace srhook {

// Widescreen support, ported from SR1Patch.dll.
//
// Instead of stretching a 4:3 layout (legacy SRHook method) the game is told that the screen is
// "4:3 wide" for projection and 2D scaling (w43 = height * 4 / 3) and the extra width is added
// on both sides: clip rectangles, the 3D screen centre, full-screen quads and a handful of
// layout constants are widened, so 3D gets more horizontal view and the HUD keeps its proportions.
//
// Settings ([Hook] in SRHook.ini):
//   Widescreen=1   1 = this method (default), 0 = legacy SRHook aspect/viewport hooks (+ HudFix)
// F9 toggles the patches on and off live (mode 1).
//
// Nothing is changed at 4:3 or narrower.

void SetWidescreenMode(int mode);
int  WidescreenMode();

// Reads the current game resolution and (re)applies the patches. Called after the game has set
// up its display (see AspectHook). Returns true if the widescreen patches are active.
bool ApplyWidescreen();

// F9
void ToggleWidescreen();

} // namespace srhook
