// Movie player that leaves the game's display up.
// .bik: port of SR1Patch.dll's Bink player (SR1Patch 0x1000111C, 0x10004BA0, 0x100014B2, 0x10002598).
// .rpl: the game's own Winplay.dll player, drawing into stand-in surfaces (rpl_surface.h).
#include "srhook/sdlpad.h"
#include <SDL3/SDL_gamepad.h>
#include "srhook/video.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"

namespace srhook {
namespace {

template <typename T> inline T& G(uintptr_t a) { return *reinterpret_cast<T*>(a); }

// --- game addresses (kain2.exe) ----------------------------------------------------------------
constexpr uintptr_t kWindowActive  = 0xC65188;
constexpr uintptr_t kQuit          = 0xC651D0;
constexpr uintptr_t kScreenWidth   = 0xC409D4;
constexpr uintptr_t kScreenHeight  = 0xC40B5C;
constexpr uintptr_t kDirectDraw    = 0xC40B64;   // IDirectDraw4*
constexpr uintptr_t kBackBuffer    = 0xC40B84;   // IDirectDrawSurface4*
constexpr uintptr_t kMovieFlag     = 0xC542B4;   // non-zero while a movie plays
constexpr uintptr_t kLanguage      = 0xC542B8;
constexpr uintptr_t kChainIndex    = 0xC66AE8;   // position in the title movie list
constexpr uintptr_t kDataPath      = 0xC64A40;   // folder the game loads its movies from
constexpr uintptr_t kSoundVolume   = 0xC66ED4;   // 0..127
constexpr uintptr_t kPadState      = 0xC66D20;
constexpr uintptr_t kSoundConfig   = 0xC65180;   // window + sound device settings
constexpr uintptr_t kMovieTable    = 0x4F44A8;   // 0x38 bytes per entry: name, +0x34 screen flag, +0x36 next
// Legal screen (entry 5): frames before a key can skip it. Stock equals its full length of 165.
constexpr uintptr_t kLegalSkipFrame = kMovieTable + 5 * 0x38 + 0x32;

constexpr uintptr_t kGameWindow    = 0xC65184;   // HWND
constexpr uintptr_t kMovieWindow   = 0xC54280;   // HWND the stock movie player uses
constexpr uintptr_t kMovieRect     = 0xC54284;   // RECT the stock movie player uses
constexpr uintptr_t kPlayingFlag   = 0xC542B0;

// Winplay.dll, through the game's import thunks (cdecl)
constexpr uintptr_t kRplInitVideoSystem     = 0x4DB91C;
constexpr uintptr_t kRplInitSoundSystem     = 0x4DB916;
constexpr uintptr_t kRplShutDownVideoSystem = 0x4DB910;
constexpr uintptr_t kRplShutDownSoundSystem = 0x4DB90A;
constexpr uintptr_t kBeforeMovie            = 0x4723F0;   // the stock player calls this first

constexpr uintptr_t kPumpFn         = 0x47A400;  // window messages + input poll
constexpr uintptr_t kPadFn          = 0x4AD670;
constexpr uintptr_t kAnyInputFn     = 0x478C90;  // the game's own "skip the movie" test
constexpr uintptr_t kStockSkipCall  = 0x47DB78;  // its call in the game's own .rpl movie loop
constexpr uintptr_t kKeyState       = 0xC66900;  // 256 bytes, indexed by DirectInput scan code
constexpr uintptr_t kPresentFn      = 0x476510;
constexpr uintptr_t kStockCutscene  = 0x47D760;
constexpr uintptr_t kStockStream    = 0x47D860;
constexpr uintptr_t kStockPlaying   = 0x47D910;
constexpr uintptr_t kStockPlayFile  = 0x47D920;
constexpr uintptr_t kStockStreamEnd = 0x47DC30;
constexpr uintptr_t kSoundShutdown  = 0x47C390;
constexpr uintptr_t kSoundRestore   = 0x47C190;

constexpr uintptr_t kCutsceneCall   = 0x497CFE;
constexpr uintptr_t kChainStartCall = 0x439A60;
constexpr uintptr_t kChainPlayingCall = 0x439A6D;
constexpr uintptr_t kChainPlayCall  = 0x439A8A;
constexpr uintptr_t kChainEndCall   = 0x439ACC;
constexpr uintptr_t kIntroStartCall = 0x43A027;
constexpr uintptr_t kIntroPlayCall  = 0x43A035;
constexpr uintptr_t kIntroEndCall   = 0x43A03D;
constexpr uintptr_t kPresentLoad    = 0x4765D1;  // mov eax,[kBackBuffer] inside the present function

// --- binkw32 -------------------------------------------------------------------------------------
struct Bink { DWORD width, height, frames, frameNum; };

struct BinkApi {
    Bink* (__stdcall* open)(const char*, DWORD);
    void  (__stdcall* close)(Bink*);
    int   (__stdcall* wait)(Bink*);
    void* openDirectSound;
    void  (__stdcall* setSoundSystem)(void*, DWORD);
    void  (__stdcall* setVolume)(Bink*, DWORD, int);
    int   (__stdcall* doFrame)(Bink*);
    void  (__stdcall* nextFrame)(Bink*);
    int   (__stdcall* copyToBuffer)(Bink*, void*, int, DWORD, DWORD, DWORD, DWORD);
} g_bink;

template <typename T> bool Proc(HMODULE m, const char* name, T& out)
{
    out = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    if (!out) g_log.Printf("Video: binkw32.dll has no %s", name);
    return out != nullptr;
}

bool LoadBink()
{
    static int state = 0; // 0 = not tried, 1 = ok, -1 = unavailable
    if (state == 0) {
        state = -1;
        HMODULE m = LoadLibraryA("binkw32.dll");
        if (!m) g_log.Printf("Video: binkw32.dll not found, using the game's movie player");
        else if (Proc(m, "_BinkOpen@8", g_bink.open) && Proc(m, "_BinkClose@4", g_bink.close) &&
                 Proc(m, "_BinkWait@4", g_bink.wait) &&
                 Proc(m, "_BinkOpenDirectSound@4", g_bink.openDirectSound) &&
                 Proc(m, "_BinkSetSoundSystem@8", g_bink.setSoundSystem) &&
                 Proc(m, "_BinkSetVolume@12", g_bink.setVolume) && Proc(m, "_BinkDoFrame@4", g_bink.doFrame) &&
                 Proc(m, "_BinkNextFrame@4", g_bink.nextFrame) &&
                 Proc(m, "_BinkCopyToBuffer@28", g_bink.copyToBuffer))
            state = 1;
    }
    return state == 1;
}

// --- DirectDraw (declared locally so no DirectX headers are needed) -------------------------------
template <typename... A> inline long Com(void* obj, unsigned byteOfs, A... a)
{
    void** vt = *reinterpret_cast<void***>(obj);
    return reinterpret_cast<long(__stdcall*)(void*, A...)>(vt[byteOfs / 4])(obj, a...);
}
constexpr unsigned kRelease = 0x08, kBlt = 0x14, kCreateSurface = 0x18, kLock = 0x64, kUnlock = 0x80;

void* g_surface = nullptr; // decoded frame; drawn by PresentHook while non-null

void Zero(void* p, unsigned n)
{
    volatile BYTE* d = static_cast<volatile BYTE*>(p);
    while (n--) *d++ = 0;
}

// DDSURFACEDESC2 as dwords: [1] flags, [2] height, [3] width, [4] pitch, [9] pointer,
// [21] bits per pixel, [23] green mask, [26] caps.
struct SurfaceDesc { DWORD d[31]; };

bool CreateFrameSurface(DWORD width, DWORD height)
{
    SurfaceDesc sd;
    Zero(&sd, sizeof(sd));
    sd.d[0] = sizeof(sd);
    sd.d[1] = 0x7;          // DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH
    sd.d[2] = height;
    sd.d[3] = width;
    sd.d[26] = 0x40;        // DDSCAPS_OFFSCREENPLAIN
    if (Com(G<void*>(kDirectDraw), kCreateSurface, &sd, &g_surface, static_cast<void*>(nullptr)) < 0)
        g_surface = nullptr;
    return g_surface != nullptr;
}

void ReleaseFrameSurface()
{
    void* surface = g_surface;
    g_surface = nullptr;
    if (surface) Com(surface, kRelease);
}

bool CopyFrame(Bink* b)
{
    SurfaceDesc sd;
    Zero(&sd, sizeof(sd));
    sd.d[0] = sizeof(sd);
    if (Com(g_surface, kLock, static_cast<void*>(nullptr), &sd, DWORD(1) /* DDLOCK_WAIT */,
            static_cast<void*>(nullptr)) != 0)
        return false;
    // SR1Patch always passes 32-bit because it forces that depth; here the surface is asked instead.
    const DWORD bpp = sd.d[21];
    DWORD format = 3;                                   // BINKSURFACE32
    if (bpp == 24) format = 1;                          // BINKSURFACE24
    else if (bpp == 16) format = sd.d[23] == 0x7E0 ? 10 : 9; // 565 : 555
    g_bink.copyToBuffer(b, reinterpret_cast<void*>(sd.d[9]), static_cast<int>(sd.d[4]), sd.d[2], 0, 0, format);
    Com(g_surface, kUnlock, static_cast<void*>(nullptr));
    return true;
}

// Replaces 'mov eax,[back buffer]' in the present function: draw the movie frame just before the flip.
void* __cdecl PresentHook()
{
    void* back = G<void*>(kBackBuffer);
    if (back && g_surface) {
        DWORD fx[25];                                    // DDBLTFX, fill colour 0 = black
        Zero(fx, sizeof(fx));
        fx[0] = sizeof(fx);
        Com(back, kBlt, static_cast<void*>(nullptr), static_cast<void*>(nullptr), static_cast<void*>(nullptr),
            DWORD(0x1000400) /* DDBLT_COLORFILL | DDBLT_WAIT */, static_cast<void*>(fx));

        const int w = G<int>(kScreenWidth), h = G<int>(kScreenHeight);
        int x = (w - h * 4 / 3) / 2;                     // 4:3 picture, pillarboxed on wider screens
        if (x < 0) x = 0;
        RECT dst = { x, 0, w - x, h };
        Com(back, kBlt, &dst, g_surface, static_cast<void*>(nullptr), DWORD(0x1000000) /* DDBLT_WAIT */,
            static_cast<void*>(nullptr));
    }
    return back;
}

// --- game sound -----------------------------------------------------------------------------------
// The game's DirectSound driver takes the primary buffer for itself, which mutes Bink. Like the
// stock movie player, release the game's sound before a movie and restore it afterwards.
void SoundOff()
{
    reinterpret_cast<void(__cdecl*)(void*)>(kSoundShutdown)(reinterpret_cast<void*>(kSoundConfig));
}
void SoundOn()
{
    reinterpret_cast<int(__cdecl*)(void*)>(kSoundRestore)(reinterpret_cast<void*>(kSoundConfig));
}

// Skip test for movies: Esc / Enter on the keyboard, or a controller button. The game's own "any
// input" test is not used, so other keys and mouse clicks cannot skip.
int __cdecl MovieSkipPressed(void*)
{
    const BYTE* keys = reinterpret_cast<const BYTE*>(kKeyState);
    if ((keys[0x01] | keys[0x1C] | keys[0x9C]) & 0x80) return 1;     // Esc, Enter, keypad Enter
    // Read the SDL snapshot directly; the game's pad state also carries keyboard and mouse input.
    const sdlpad::Snapshot pad = sdlpad::Read();
    const unsigned buttons = pad.buttons & ~(1u << SDL_GAMEPAD_BUTTON_GUIDE);
    return pad.connected && buttons ? 1 : 0;
}

// --- .rpl through Winplay.dll -------------------------------------------------------------------
#include "rpl_surface.h"

int g_frameWidth = 0, g_frameHeight = 0;

void ShowFrame565(const BYTE* pixels, int pitch, int width, int height, int canvasWidth, int canvasHeight,
                  int left, int top)
{
    if (G<int>(kWindowActive) == 0) return;              // don't draw on a minimised display
    if (g_surface && (canvasWidth != g_frameWidth || canvasHeight != g_frameHeight)) ReleaseFrameSurface();
    if (!g_surface) {
        if (!CreateFrameSurface(canvasWidth, canvasHeight)) return;
        g_frameWidth = canvasWidth;
        g_frameHeight = canvasHeight;
    }
    SurfaceDesc sd;
    Zero(&sd, sizeof(sd));
    sd.d[0] = sizeof(sd);
    if (Com(g_surface, kLock, static_cast<void*>(nullptr), &sd, DWORD(1) /* DDLOCK_WAIT */,
            static_cast<void*>(nullptr)) != 0)
        return;
    const DWORD bpp = sd.d[21];
    const bool rgb555 = bpp == 16 && sd.d[23] != 0x7E0;
    BYTE* row = reinterpret_cast<BYTE*>(sd.d[9]);
    for (int y = 0; y < canvasHeight; ++y, row += static_cast<int>(sd.d[4])) {
        const int sy = y - top;
        const WORD* in = sy >= 0 && sy < height ? reinterpret_cast<const WORD*>(pixels + sy * pitch) : nullptr;
        for (int x = 0; x < canvasWidth; ++x) {
            const int sx = x - left;
            const unsigned c = in && sx >= 0 && sx < width ? in[sx] : 0;
            if (bpp == 16) {
                reinterpret_cast<WORD*>(row)[x] = static_cast<WORD>(rgb555 ? ((c >> 1) & 0x7FE0) | (c & 0x1F) : c);
                continue;
            }
            const unsigned r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
            const BYTE bytes[3] = { static_cast<BYTE>((b << 3) | (b >> 2)), static_cast<BYTE>((g << 2) | (g >> 4)),
                                    static_cast<BYTE>((r << 3) | (r >> 2)) };
            BYTE* out = row + x * (bpp == 24 ? 3 : 4);
            out[0] = bytes[0]; out[1] = bytes[1]; out[2] = bytes[2];
        }
    }
    Com(g_surface, kUnlock, static_cast<void*>(nullptr));
    reinterpret_cast<void(__cdecl*)()>(kPresentFn)();
}

using PassInDDrawFn = int(__cdecl*)(void*);

PassInDDrawFn FindPassInDDraw()
{
    if (!G<void*>(kDirectDraw) || !G<void*>(kBackBuffer)) return nullptr;
    HMODULE m = GetModuleHandleA("winplay.dll");
    if (!m) return nullptr;
    return reinterpret_cast<PassInDDrawFn>(
        reinterpret_cast<void*>(GetProcAddress(m, "Player_PassInDirectDrawObject")));
}

// The game's movie loop (0x47D920) with the stock player's setup, minus the display teardown.
void PlayRpl(const char* name)
{
    const PassInDDrawFn passIn = FindPassInDDraw();
    if (!passIn) return;
    const HWND window = G<HWND>(kGameWindow);
    G<HWND>(kMovieWindow) = window;
    RECT& rect = G<RECT>(kMovieRect);
    rect.left = 0; rect.top = 0; rect.right = 640; rect.bottom = 480;

    g_log.Printf("Video: playing %s", name);
    passIn(&g_ddraw);
    if (reinterpret_cast<int(__cdecl*)(HWND, int)>(kRplInitVideoSystem)(window, 1) == 0) {
        if (reinterpret_cast<int(__cdecl*)(HWND)>(kRplInitSoundSystem)(window) == 0) {
            reinterpret_cast<void(__cdecl*)()>(kBeforeMovie)();
            G<int>(kPlayingFlag) = 1;
            reinterpret_cast<void(__cdecl*)(const char*)>(kStockPlayFile)(name);
            G<int>(kPlayingFlag) = 0;
            reinterpret_cast<void(__cdecl*)()>(kRplShutDownSoundSystem)();
        }
        reinterpret_cast<void(__cdecl*)()>(kRplShutDownVideoSystem)();
    }
    ReleaseFrameSurface();
}

// --- playback (SR1Patch 0x1000111C) ---------------------------------------------------------------
constexpr int kPathMax = 0x200;

bool Exists(const char* path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

// Looks for the .bik in the game folder, then next to the game's own movies.
bool Locate(const char* name, char* path)
{
    lstrcpynA(path, name, kPathMax);
    if (Exists(path)) return true;
    lstrcpynA(path, reinterpret_cast<const char*>(kDataPath), kPathMax);
    const int n = lstrlenA(path);
    lstrcpynA(path + n, name, kPathMax - n);
    return Exists(path);
}

// "name.rpl" -> path of name.bik. False if there is none, or binkw32 / DirectDraw is not available.
bool FindBik(const char* rpl, char* path)
{
    char name[0x40];
    lstrcpynA(name, rpl, sizeof(name));
    const int n = lstrlenA(name);
    if (n < 5 || !G<void*>(kDirectDraw) || !G<void*>(kBackBuffer)) return false;
    name[n - 3] = 'b'; name[n - 2] = 'i'; name[n - 1] = 'k';

    // As SR1Patch: with language 0, intr0.bik is preferred over intro.bik.
    if (G<int>(kLanguage) == 0 && lstrcmpiA(name, "intro.bik") == 0) {
        name[4] = '0';
        if (Locate(name, path)) return LoadBink();
        name[4] = 'o';
    }
    return Locate(name, path) && LoadBink();
}

bool PlayBik(const char* path)
{
    g_bink.setSoundSystem(g_bink.openDirectSound, 0);
    Bink* b = g_bink.open(path, 0x08000000);
    if (!b) {
        g_log.Printf("Video: BinkOpen(%s) failed", path);
        return false;
    }
    if (!CreateFrameSurface(b->width, b->height)) {
        g_log.Printf("Video: no surface for %s", path);
        g_bink.close(b);
        return false;
    }
    const unsigned volume = unsigned(G<int>(kSoundVolume) << 15) / 127u;
    if (volume <= 0x7FFF) g_bink.setVolume(b, 0, static_cast<int>(volume));

    g_log.Printf("Video: playing %s", path);
    G<int>(kMovieFlag) = 1;

    bool released = false; // a key still held from before must be let go before it can skip
    // As in SR1Patch, losing focus or closing the window ends the movie.
    while (G<int>(kWindowActive) != 0 && G<int>(kQuit) == 0) {
        reinterpret_cast<void(__cdecl*)()>(kPumpFn)();
        reinterpret_cast<void(__cdecl*)(void*)>(kPadFn)(reinterpret_cast<void*>(kPadState));
        if (G<int>(kWindowActive) == 0 || G<int>(kQuit) != 0) break;
        if (MovieSkipPressed(reinterpret_cast<void*>(kPadState)) == 0)
            released = true;
        else if (released)
            break;                                       // skipped
        if (g_bink.wait(b)) {
            Sleep(1);
            continue;
        }
        g_bink.doFrame(b);
        if (CopyFrame(b))
            reinterpret_cast<void(__cdecl*)()>(kPresentFn)();
        if (b->frameNum == b->frames && b->frames > 1) break;
        g_bink.nextFrame(b);
    }

    g_bink.close(b);
    ReleaseFrameSurface();
    G<int>(kMovieFlag) = 0;
    return true;
}

// --- hooks ----------------------------------------------------------------------------------------
bool g_ownStream = false; // the current title/attract sequence is played here
bool g_skipIntro = false; // [Hook] SkipIntro

// Plays name.bik if there is one, otherwise name.rpl. The game's sound must already be off.
void PlayMovie(const char* rpl)
{
    char path[kPathMax];
    if (FindBik(rpl, path) && PlayBik(path)) return;
    PlayRpl(rpl);
}

bool CanPlay(const char* rpl)
{
    char path[kPathMax];
    return FindPassInDDraw() != nullptr || FindBik(rpl, path);
}

void __cdecl CutsceneHook(int id)
{
    char name[0x40];
    wsprintfA(name, "CHRONO%d.rpl", id);
    if (!CanPlay(name)) {
        reinterpret_cast<void(__cdecl*)(int)>(kStockCutscene)(id);
        return;
    }
    SoundOff();
    PlayMovie(name);
    SoundOn();
}

// Without Winplay's hand-over (not expected), a title list is taken over only if all of it has .bik.
bool ChainHasBiks()
{
    char path[kPathMax];
    int index = G<int>(kChainIndex);
    if (index < 0) return false;
    for (int count = 0; count < 8 && index >= 0; ++count) {
        const uintptr_t entry = kMovieTable + index * 0x38;
        if (G<short>(entry + 0x34) != 0) break;          // a still screen (legal text), not a movie
        if (!FindBik(reinterpret_cast<const char*>(entry), path)) return false;
        index = G<short>(entry + 0x36);
    }
    return true;
}

// Title list (publogo, crylogo, verse, credits): the game's own loop walks it; only playback is replaced.
int __cdecl ChainStartHook()
{
    g_ownStream = FindPassInDDraw() != nullptr || ChainHasBiks();
    if (!g_ownStream) return reinterpret_cast<int(__cdecl*)()>(kStockStream)();
    SoundOff();                                          // restored by StreamEndHook
    return 0;
}

int __cdecl ChainPlayingHook()
{
    return g_ownStream ? 1 : reinterpret_cast<int(__cdecl*)()>(kStockPlaying)();
}

int __cdecl IntroStartHook()
{
    g_ownStream = CanPlay("intro.rpl");
    if (!g_ownStream) return reinterpret_cast<int(__cdecl*)()>(kStockStream)();
    SoundOff();
    return 1;
}

void __cdecl PlayFileHook(const char* rpl)
{
    // The Eidos and Crystal Dynamics logos. The "New Game" intro and the cutscenes still play.
    if (g_skipIntro && (lstrcmpiA(rpl, "publogo.rpl") == 0 || lstrcmpiA(rpl, "crylogo.rpl") == 0)) return;
    if (g_ownStream) PlayMovie(rpl);
    else reinterpret_cast<void(__cdecl*)(const char*)>(kStockPlayFile)(rpl);
}

void __cdecl StreamEndHook()
{
    if (g_ownStream) SoundOn();
    else reinterpret_cast<void(__cdecl*)()>(kStockStreamEnd)();
    g_ownStream = false;
}

bool CallsTo(uintptr_t at, uintptr_t target)
{
    return G<BYTE>(at) == 0xE8 && G<DWORD>(at + 1) == DWORD(target - at - 5);
}

} // namespace

void SetSkipIntro(int enabled) { g_skipIntro = enabled != 0; }

bool InstallVideoPlayer()
{
    // Also in the game's own movie loop, used if the player below cannot be installed.
    if (CallsTo(kStockSkipCall, kAnyInputFn)) {
        PointerPatch skip = { kStockSkipCall, reinterpret_cast<uintptr_t>(&MovieSkipPressed), PatchKind::Rel32, 0 };
        ApplyPointerPatches(&skip, 1);
    } else {
        g_log.Printf("Video: unexpected bytes at %08X - movie skip keys not changed", unsigned(kStockSkipCall));
    }

    struct Site { uintptr_t at, stock; uintptr_t hook; };
    const Site sites[] = {
        { kCutsceneCall,     kStockCutscene,  reinterpret_cast<uintptr_t>(&CutsceneHook) },
        { kChainStartCall,   kStockStream,    reinterpret_cast<uintptr_t>(&ChainStartHook) },
        { kChainPlayingCall, kStockPlaying,   reinterpret_cast<uintptr_t>(&ChainPlayingHook) },
        { kChainPlayCall,    kStockPlayFile,  reinterpret_cast<uintptr_t>(&PlayFileHook) },
        { kChainEndCall,     kStockStreamEnd, reinterpret_cast<uintptr_t>(&StreamEndHook) },
        { kIntroStartCall,   kStockStream,    reinterpret_cast<uintptr_t>(&IntroStartHook) },
        { kIntroPlayCall,    kStockPlayFile,  reinterpret_cast<uintptr_t>(&PlayFileHook) },
        { kIntroEndCall,     kStockStreamEnd, reinterpret_cast<uintptr_t>(&StreamEndHook) },
    };
    bool ok = G<BYTE>(kPresentLoad) == 0xA1 && G<DWORD>(kPresentLoad + 1) == kBackBuffer;
    for (const Site& site : sites) ok = ok && CallsTo(site.at, site.stock);
    if (!ok) {
        g_log.Printf("Video: unexpected bytes - movie player not installed");
        return false;
    }
    BuildVtables();
    for (const Site& site : sites) {
        PointerPatch p = { site.at, site.hook, PatchKind::Rel32, 0 };
        ApplyPointerPatches(&p, 1);
    }

    const BYTE call = 0xE8;                              // A1 imm32 (5 bytes) -> call PresentHook
    WriteMemory(kPresentLoad, &call, 1);
    PointerPatch present = { kPresentLoad, reinterpret_cast<uintptr_t>(&PresentHook), PatchKind::Rel32, 0 };
    ApplyPointerPatches(&present, 1);
    if (G<WORD>(kLegalSkipFrame) == 165) {
        const WORD frames = 15;                          // about half a second
        WriteMemory(kLegalSkipFrame, &frames, 2);
    }
    g_log.Printf("Video: movie player installed");
    return true;
}

} // namespace srhook
