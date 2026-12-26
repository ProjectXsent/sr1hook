#pragma once

namespace srhook {

// Movie player that keeps the game's DirectDraw display up (no subtitles). Plays <name>.bik through
// binkw32.dll (ported from SR1Patch.dll), or else <name>.rpl through the game's Winplay.dll.
// Checks the original bytes first; returns true if installed.
bool InstallVideoPlayer();

// [Hook] SkipIntro: don't play the publisher and developer logo movies at startup. Needs the
// movie player above; call before or after installing it.
void SetSkipIntro(int enabled);

} // namespace srhook
