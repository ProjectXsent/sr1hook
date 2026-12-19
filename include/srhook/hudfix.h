#pragma once
#include "srhook/ini.h"

namespace srhook {

// HUD / 2D overlay fix for widescreen.
//
// The game lays out its 2D layer (HUD, menus, text) in a 4:3 virtual space and then stretches
// it over the whole window. SRHook's widescreen patch only fixes the 3D projection, so at
// 16:9 the HUD ends up ~1.33x too wide. This hook wraps the triangle-submit function
// (0x4768F0) at the call sites of the 2D renderers and remaps the X coordinate of every vertex.
//
// Only used with Widescreen=0 (legacy method). Settings ([Hook] in SRHook.ini):
//   HudFix=1            1 = on, 0 = off (also toggled live with F9)
//   HudFixMode=1        1 = anchored: left items stay at the left edge, right items at the right
//                           edge, centered items (pause menu) stay centered
//                       2 = everything centered in a 4:3 area (pillarboxed HUD)
//   HudFixEdgePct=30    anchored mode: left/right zone width, in percent of the screen
//   HudFixCenterPct=40  anchored mode: the centered band is [CenterPct, 100-CenterPct]
//   HudFixGroups=...    bit mask of 2D renderers to patch (see hudfix.cpp, default 0xFD0)
//   HudFixLog=0         1 = write the first triangles (caller, flags, x/y bounds) to SRHook.log
void InstallHudFix(const Ini* ini);

// Live on/off (bound to F9 in WndProcHook).
void ToggleHudFix();

} // namespace srhook
