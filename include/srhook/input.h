#pragma once

namespace srhook {

// Controller / mouse / camera support, ported from SR1Patch.dll.
//
// Replaces the game's DirectInput 3-era input code (init 0x478070, poll 0x478170, shutdown
// 0x478110) with the SR1Patch implementation:
//   * keyboard and mouse through DirectInput8 (dinput8.dll),
//   * Xbox-style pads through XInput (XInput1_4 ... 9_1_0), with rumble,
//   * DirectInput joysticks as a fallback (incl. the PS3 / generic-pad quirks),
//   * camera control: right stick / mouse look move the camera pitch and zoom, mouse X and the
//     right stick X rotate the camera (L2/R2), the left stick walks/runs by tilt.
//
// Settings ([Hook] in SRHook.ini):
//   ControllerFix=1   1 = use this input code (default), 0 = the game's original input
//   Vibration=1       rumble on XInput pads (0 = off)
void SetControllerFix(int enabled, int vibration);
bool ControllerFixEnabled();

// Installs the hooks (checks the original bytes first). Returns true if installed.
bool InstallControllerFix();

} // namespace srhook
