// sdlpad.cpp -- see sdlpad.h for the design. Every SDL call in this file runs on the
// worker thread; nothing here is called from DllMain.

#include "srhook/sdlpad.h"

#include <SDL3/SDL.h>

#include <cstdarg>
#include <cstdio>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace sdlpad {
namespace {

Options g_opt;                           // written once before the worker starts
INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
HANDLE g_ready = nullptr;                // manual-reset event: init + first detection done
volatile DWORD g_workerTid = 0;

SRWLOCK g_lock = SRWLOCK_INIT;           // guards g_snap and g_rumble
Snapshot g_snap;
struct RumbleCmd { bool pending; uint16_t lo, hi; uint32_t ms; };
RumbleCmd g_rumble = { false, 0, 0, 0 };

void Logf(const char* fmt, ...) {
    if (!g_opt.log) return;
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    g_opt.log(buf);
}

class Worker {
    SDL_Gamepad* gp_ = nullptr;
    bool hasRumble_ = false;
    uint32_t epoch_ = 0;
    DWORD lastScan_ = 0;
    int lastJoyCount_ = -1;
    HANDLE timer_ = nullptr;

    // ------------------------------------------------------------------
    // 1. Hints -- before SDL_Init
    // ------------------------------------------------------------------
    void setHints() {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (!g_opt.dbFiles.empty()) {
            SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE, g_opt.dbFiles[0].c_str());
            Logf("gamecontrollerdb: using %s", g_opt.dbFiles[0].c_str());
        } else {
            Logf("gamecontrollerdb: no gamecontrollerdb.txt found (optional)");
        }
    }

    // ------------------------------------------------------------------
    // 2. Init, then post-init setup
    // ------------------------------------------------------------------
    bool init() {
        setHints();
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            Logf("SDL_Init failed: %s", SDL_GetError());
            return false;
        }
        int v = SDL_GetVersion();
        Logf("SDL %d.%d.%d initialised (worker thread %lu)", SDL_VERSIONNUM_MAJOR(v),
             SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v), (unsigned long)g_workerTid);

        // We poll state ourselves; don't let events pile up in the queue.
        SDL_SetGamepadEventsEnabled(false);
        SDL_SetJoystickEventsEnabled(false);

        // Any further databases are layered on top.
        for (size_t i = 1; i < g_opt.dbFiles.size(); i++) {
            int c = SDL_AddGamepadMappingsFromFile(g_opt.dbFiles[i].c_str());
            if (c < 0) Logf("gamecontrollerdb: failed to load %s: %s", g_opt.dbFiles[i].c_str(), SDL_GetError());
            else       Logf("gamecontrollerdb: added %d mappings from %s", c, g_opt.dbFiles[i].c_str());
        }
        return true;
    }

    // ------------------------------------------------------------------
    // 3. Enumerate and open / close
    // ------------------------------------------------------------------

    // Joysticks SDL sees but has no gamepad mapping for: log the GUID so the user can
    // add a line to gamecontrollerdb.txt.
    void logUnmapped() {
        int jn = 0;
        SDL_JoystickID* js = SDL_GetJoysticks(&jn);
        if (!js) jn = 0;
        if (jn != lastJoyCount_) {
            lastJoyCount_ = jn;
            for (int i = 0; i < jn; i++) {
                char guid[64];
                SDL_GUIDToString(SDL_GetJoystickGUIDForID(js[i]), guid, sizeof guid);
                Logf("joystick present but not a mapped gamepad: \"%s\" GUID=%s\n"
                     "  -> add a mapping for this GUID to gamecontrollerdb.txt",
                     SDL_GetJoystickNameForID(js[i]), guid);
            }
        }
        SDL_free(js);
    }

    void openPad() {
        int n = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&n);
        if (ids && n > 0) {
            int idx = g_opt.padIndex < n ? g_opt.padIndex : 0;
            gp_ = SDL_OpenGamepad(ids[idx]);
            if (gp_) {
                hasRumble_ = SDL_GetBooleanProperty(SDL_GetGamepadProperties(gp_),
                                                    SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
                epoch_++;
                char* mapping = SDL_GetGamepadMapping(gp_);
                Logf("gamepad opened: %s (rumble=%d)\n  mapping: %s", SDL_GetGamepadName(gp_),
                     hasRumble_ ? 1 : 0, mapping ? mapping : "(none)");
                SDL_free(mapping);
            } else {
                Logf("SDL_OpenGamepad failed: %s", SDL_GetError());
            }
        }
        SDL_free(ids);
        if (!gp_) logUnmapped();
    }

    void closePad() {
        if (!gp_) return;
        Logf("gamepad disconnected");
        SDL_CloseGamepad(gp_);
        gp_ = nullptr;
        hasRumble_ = false;
        epoch_++;
    }

    // ------------------------------------------------------------------
    // 4. One tick: update -> connection check -> (re)open -> rumble -> publish
    // ------------------------------------------------------------------
    void applyRumble() {
        AcquireSRWLockExclusive(&g_lock);
        RumbleCmd cmd = g_rumble;
        g_rumble.pending = false;
        ReleaseSRWLockExclusive(&g_lock);
        if (cmd.pending && gp_) SDL_RumbleGamepad(gp_, cmd.lo, cmd.hi, cmd.ms);
    }

    void publish() {
        Snapshot s;
        s.epoch = epoch_;
        if (gp_) {
            s.connected = true;
            s.hasRumble = hasRumble_;
            for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)
                if (SDL_GetGamepadButton(gp_, (SDL_GamepadButton)b)) s.buttons |= 1u << b;
            for (int a = 0; a < 6; a++)
                s.axes[a] = SDL_GetGamepadAxis(gp_, (SDL_GamepadAxis)a);
        }
        AcquireSRWLockExclusive(&g_lock);
        g_snap = s;
        ReleaseSRWLockExclusive(&g_lock);
    }

    void step(bool forceScan) {
        SDL_UpdateGamepads();                                   // exactly once per tick
        if (gp_ && !SDL_GamepadConnected(gp_)) closePad();      // unplugged?
        if (!gp_) {                                             // rescan at most twice a second
            DWORD now = GetTickCount();
            if (forceScan || now - lastScan_ >= 500) { lastScan_ = now; openPad(); }
        }
        applyRumble();
        publish();
    }

    void wait() {
        if (timer_) {
            LARGE_INTEGER due; due.QuadPart = -40000LL;         // 4 ms, relative
            if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer_, INFINITE);
                return;
            }
        }
        Sleep(4);
    }

public:
    void run() {
        if (!init()) {                                          // 1 + 2
            SetEvent(g_ready);
            return;
        }
        // 3: first detection. It can complete asynchronously, so give it a moment.
        step(true);
        for (int i = 0; i < 15 && !gp_; i++) { Sleep(20); step(true); }
        SetEvent(g_ready);

        // 4: steady state. High-resolution timer where available (Win10 1803+).
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_ALL_ACCESS);
        for (;;) { wait(); step(false); }
    }
};

DWORD WINAPI WorkerMain(LPVOID) {
    g_workerTid = GetCurrentThreadId();
    Worker w;
    w.run();
    return 0;
}

BOOL CALLBACK StartOnce(PINIT_ONCE, PVOID param, PVOID*) {
    g_opt = *static_cast<const Options*>(param);
    g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    // The worker outlives any FreeLibrary of this proxy, so pin the module in memory.
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       reinterpret_cast<LPCSTR>(&WorkerMain), &self);

    HANDLE h = CreateThread(nullptr, 0, WorkerMain, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else   SetEvent(g_ready);                                   // don't make callers wait
    return TRUE;
}

}  // namespace

void Start(const Options& opt) {
    InitOnceExecuteOnce(&g_once, StartOnce, const_cast<Options*>(&opt), nullptr);
}

bool WaitReady(DWORD timeoutMs) {
    return g_ready && WaitForSingleObject(g_ready, timeoutMs) == WAIT_OBJECT_0;
}

Snapshot Read() {
    AcquireSRWLockShared(&g_lock);
    Snapshot s = g_snap;
    ReleaseSRWLockShared(&g_lock);
    return s;
}

void Rumble(uint16_t low, uint16_t high, uint32_t ms) {
    if (!g_ready) return;                                       // worker not started
    AcquireSRWLockExclusive(&g_lock);
    g_rumble.pending = true;
    g_rumble.lo = low; g_rumble.hi = high; g_rumble.ms = ms;
    ReleaseSRWLockExclusive(&g_lock);
}

bool IsWorkerThread() {
    return g_workerTid != 0 && g_workerTid == GetCurrentThreadId();
}

}  // namespace sdlpad
