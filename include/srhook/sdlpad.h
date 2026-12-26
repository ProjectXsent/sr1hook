// sdlpad -- shared SDL3 gamepad worker thread for the dinput / dinput8 / winmm proxies.
//
// WHY A WORKER THREAD
//   The proxies are called from whatever threads the game uses (render thread, input
//   thread, helper DLLs...). Calling SDL from all of them needs locks everywhere and
//   risks closing the pad under another thread's feet. Instead ONE worker thread owns
//   every SDL call, in the order SDL3 expects:
//
//     1. hints            SDL_SetHint            (before SDL_Init)
//     2. init             SDL_Init(GAMEPAD), events off, extra mapping files
//     3. enumerate/open   SDL_GetGamepads, SDL_OpenGamepad
//     4. loop (~4 ms)     SDL_UpdateGamepads once -> connection check -> (re)open
//                         -> apply queued rumble -> publish a snapshot
//
//   Game threads never call SDL. They call Read() for the newest published snapshot
//   and Rumble() to queue a rumble command, which the worker executes on its next tick.
//
// USAGE (same in all three proxies)
//   sdlpad::Options o; o.dbFiles = {...}; o.padIndex = n; o.log = ...;
//   sdlpad::Start(o);            // first call spawns the worker; later calls are no-ops
//   sdlpad::WaitReady(500);      // optional: wait for init + first device detection
//   sdlpad::Snapshot s = sdlpad::Read();
//
//   Call Start() lazily from an API entry point, NOT from DllMain (loader lock).
//   SDL_Quit is never called; the worker simply runs until the process exits.
//
// SNAPSHOT LAYOUT
//   buttons: bit N = SDL_GamepadButton N      (use (s.buttons >> SDL_GAMEPAD_BUTTON_x) & 1)
//   axes[i]: i = SDL_GamepadAxis i            (LEFTX, LEFTY, RIGHTX, RIGHTY,
//                                              LEFT_TRIGGER, RIGHT_TRIGGER), raw Sint16
//   This header does not include SDL, so proxies can keep their own SDL includes.

#pragma once

#include <windows.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace sdlpad {

struct Options {
    // gamecontrollerdb.txt files. The first is handed to SDL as a hint before init so
    // already-connected pads are mapped during SDL's first scan; the rest are layered on
    // top after init.
    std::vector<std::string> dbFiles;
    int padIndex = 0;                          // which gamepad to open (clamped to 0 if too high)
    void (*log)(const char* msg) = nullptr;    // called from the worker thread; may be null
};

struct Snapshot {
    bool connected = false;
    bool hasRumble = false;
    uint32_t buttons = 0;
    int16_t axes[6] = {};
    uint32_t epoch = 0;        // changes every time the pad is opened or lost
};

void Start(const Options& opt);                // idempotent
bool WaitReady(DWORD timeoutMs);               // true once init + first detection finished
Snapshot Read();                               // newest published state; any thread
void Rumble(uint16_t low, uint16_t high, uint32_t ms);   // queued; low = high = 0 stops
bool IsWorkerThread();                         // true on the worker (SDL's own calls into a proxy)

}  // namespace sdlpad
