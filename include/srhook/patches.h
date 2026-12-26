#pragma once
namespace srhook {
// Applies the static pointer/byte patch tables (aspect ratio, viewport, jumps).
void ApplyAllPatches();

// Optional exe patches ([Hook] AltTabFix, SkipConfig in SRHook.ini). Each one checks the original
// bytes first and logs + skips if they differ.
void ApplyOptionalPatches(int altTabFix, int skipConfig);

// [Hook] RunInBackground and AlwaysOnTop. Meant for a DirectDraw wrapper set to windowed mode.
// Call before the game creates its window.
void ApplyWindowPatches(int runInBackground, int alwaysOnTop);
}
