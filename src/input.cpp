#ifdef _MSC_VER
#include <intrin.h>
#endif
#include "srhook/input.h"
#include "srhook/hooks.h"
#include "srhook/addresses.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"

// Port of SR1Patch.dll's input module. Function and variable names follow what the code does;
// the comments give the SR1Patch routine each part was ported from (RVAs in SR1Patch.dll).

namespace srhook {
namespace {

template <typename T> inline T& G(uintptr_t a) { return *reinterpret_cast<T*>(a); }

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef signed char    s8;
typedef short          s16;
typedef int            s32;

// --- game globals (kain2.exe) ----------------------------------------------------------------
constexpr uintptr_t kKbdPresent   = 0xC52FA0;
constexpr uintptr_t kJoyPresent   = 0xC52FA4;
constexpr uintptr_t kDInput       = 0xC52FA8;
constexpr uintptr_t kKbdDevice    = 0xC52FAC;
constexpr uintptr_t kJoyDevice    = 0xC52FB0;
constexpr uintptr_t kKeyState     = 0xC66900;   // 256 bytes, current keyboard state
constexpr uintptr_t kKeyStatePrev = 0xC667E0;
constexpr uintptr_t kKeyBindings  = 0xC653C0;   // 15 actions x 2 scancodes (0x100 = unbound)
constexpr uintptr_t kPadWords     = 0xC66D90;   // [0]=held [1]=pressed [2]=released ... (10 dwords)
constexpr uintptr_t kNoJoystick   = 0xC652E0;
constexpr uintptr_t kFrameTime    = 0xC66F60;
constexpr uintptr_t kGameMode     = 0xC66AE0;
constexpr uintptr_t kMenuFlag     = 0xC542B4;
constexpr uintptr_t kMenuWord     = 0xC66E92;
constexpr uintptr_t kWindowActive = 0xC65188;
constexpr uintptr_t kWindowHandle = 0xC65184;
constexpr uintptr_t kCamPitch     = 0xC64712;   // word
constexpr uintptr_t kCamZoom      = 0xC64708;   // word
constexpr uintptr_t kPlayerMode   = 0xC64650;   // byte
constexpr uintptr_t kPlayerFlags  = 0xC649FE;   // byte
constexpr uintptr_t kConfirmFlag  = 0xC542F4;
constexpr uintptr_t kStateWord    = 0xB08778;
constexpr uintptr_t kRunFlags     = 0xC409D0;   // command line flags (-nodu 1, -t2p 2, -fps 4)
constexpr uintptr_t kPadBindings  = 0x4F5662;   // game's configurable pad bindings (dword stride)

constexpr uintptr_t kFmtKeyboard  = 0x4DB5D0;   // game's c_dfDIKeyboard-like format
constexpr uintptr_t kFmtJoystick  = 0x4DB8B0;   // game's c_dfDIJoystick-like format

constexpr uintptr_t kOrigInit     = 0x478070;
constexpr uintptr_t kOrigShutdown = 0x478110;
constexpr uintptr_t kOrigPoll     = 0x478170;

// --- tables from SR1Patch -------------------------------------------------------------------
const u16 kPsxMask[18]   = { 0x1, 0x2, 0x4, 0x8, 0x80, 0x40, 0x10, 0x20, 0x100, 0x200, 0xC00, 0x400, 0x800, 0x8000, 0x4000, 0x1000, 0x2000, 0x0 };
const s8  kMapMenu[12]   = { 7, 4, 5, 6, 8, 9, 11, 12, 13, 14, 15, 16 };      // 0x10007B84
const s8  kMapPlay[12]   = { 7, 6, 8, 5, 9, 11, 10, 12, 15, 4, 13, 14 };      // 0x10007B90
const u16 kMouseMask[5]  = { 0x20, 0x10, 0x8000, 0x800, 0x400 };              // 0x1000B3A0

// GUIDs
const u8 kIID_IDirectInput8A[16] = { 0x30,0x80,0x79,0xBF, 0x3A,0x48, 0xA2,0x4D, 0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00 };
const u8 kGUID_SysMouse[16]      = { 0x60,0x2B,0x1D,0x6F, 0xA0,0xD5, 0xCF,0x11, 0xBF,0xC7,0x44,0x45,0x53,0x54,0x00,0x00 };

// c_dfDIMouse2 (the game ships the axis GUIDs at 0x4ECE70/80/90)
struct DIObjDataFormat { const void* guid; u32 ofs; u32 type; u32 flags; };
struct DIDataFormat    { u32 size, objSize, flags, dataSize, numObjs; const DIObjDataFormat* objs; };
DIObjDataFormat g_mouseObjs[11] = {
    { reinterpret_cast<const void*>(0x4ECE70), 0x00, 0x00FFFF03, 0 },
    { reinterpret_cast<const void*>(0x4ECE80), 0x04, 0x00FFFF03, 0 },
    { reinterpret_cast<const void*>(0x4ECE90), 0x08, 0x80FFFF03, 0 },
    { nullptr, 0x0C, 0x00FFFF0C, 0 }, { nullptr, 0x0D, 0x00FFFF0C, 0 },
    { nullptr, 0x0E, 0x80FFFF0C, 0 }, { nullptr, 0x0F, 0x80FFFF0C, 0 }, { nullptr, 0x10, 0x80FFFF0C, 0 },
    { nullptr, 0x11, 0x80FFFF0C, 0 }, { nullptr, 0x12, 0x80FFFF0C, 0 }, { nullptr, 0x13, 0x80FFFF0C, 0 },
};
DIDataFormat g_mouseFormat = { 24, 16, 2, 20, 11, g_mouseObjs };

// --- state (SR1Patch .data 0x10245F00 ..) ---------------------------------------------------
struct XState { u32 packet; u16 buttons; u8 lt, rt; s16 lx, ly, rx, ry; };

typedef u32 (__stdcall *XInputSetStateFn)(u32, void*);
typedef u32 (__stdcall *XInputGetStateFn)(u32, void*);
typedef u32 (__stdcall *XInputGetCapsFn)(u32, u32, void*);

struct State {
    XInputSetStateFn xSet;      // f00
    XInputGetStateFn xGet;      // f04
    XInputGetCapsFn  xCaps;     // f08
    XState           xs;        // f0c
    u32              joyPid;    // f1c  guidProduct.Data1 of the DI joystick
    void*            mouse;     // f20  IDirectInputDevice (mouse)
    u8               t2p;       // f24  -t2p debug hotkeys
    u8               st25, st26, st27;
    u32              lastRumble;// f28
    u32              xOk;       // f2c
    u32              padIndex;  // f30
    s32              rumbleT1;  // f34
    s32              rumbleT2;  // f38
    s32              camA;      // f3c  pitch counter
    s32              camB;      // f40  zoom counter
    s32              holdPos;   // f44
    s32              holdNeg;   // f48
    u32              prevMask;  // f4c
    u16              motorL;    // f50
    u8               vibro;     // f52
    u16              motorR;    // f54
    s32              camSpeed;  // f58
    void*            di;        // f5c  IDirectInput8
    u32              enumKeyboard; // 0x1000B2D0: 1 while the enumeration creates the keyboard
} S;

struct Cfg { int pad = 1; int kbm = 1; int vibration = 1; bool installed = false; } g_cfg;

// --- COM / DirectInput helpers ---------------------------------------------------------------
template <typename... A>
inline long Com(void* obj, unsigned byteOfs, A... a)
{
    void** vt = *reinterpret_cast<void***>(obj);
    return reinterpret_cast<long(__stdcall*)(void*, A...)>(vt[byteOfs / 4])(obj, a...);
}
constexpr unsigned kRelease = 0x08, kCreateDevice = 0x0C, kEnumDevices = 0x10, kSetProperty = 0x18,
                   kAcquire = 0x1C, kUnacquire = 0x20, kGetDeviceState = 0x24, kSetDataFormat = 0x2C,
                   kSetCoopLevel = 0x34, kPoll = 0x64;


inline int Abs(int v) { return v < 0 ? -v : v; }
inline int Sign(int v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

void Zero(void* p, unsigned n) { volatile u8* d = static_cast<volatile u8*>(p); while (n--) *d++ = 0; }

// --- XInput (SR1Patch 0x100069CB, 0x1000698F, 0x10006A52, 0x10006A76) --------------------------
bool XProbe(u32 index)                         // 0x10006A52
{
    Zero(&S.xs, sizeof(S.xs));
    return S.xGet(index, &S.xs) == 0;
}

bool XScan()                                   // 0x1000698F
{
    for (u32 i = 0; i < 4; ++i) {
        u8 caps[0x14];
        if (S.xCaps(i, 1, caps) == 0 && XProbe(i)) { S.padIndex = i; return true; }
    }
    return false;
}

bool XPoll()                                   // 0x10006A76
{
    if (XProbe(S.padIndex)) return true;
    return XScan();
}

void XInit()                                   // 0x100069CB
{
    for (int v = 4; v >= 0; --v) {
        char name[0x14];
        wsprintfA(name, "XInput%s1_%d.dll", v == 0 ? "9_" : "", v);
        HMODULE mod = LoadLibraryA(name);
        if (!mod) continue;
        S.xSet  = reinterpret_cast<XInputSetStateFn>(reinterpret_cast<void*>(GetProcAddress(mod, "XInputSetState")));
        S.xGet  = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(mod, "XInputGetState")));
        S.xCaps = reinterpret_cast<XInputGetCapsFn>(reinterpret_cast<void*>(GetProcAddress(mod, "XInputGetCapabilities")));
        S.xOk   = (S.xSet && S.xGet && S.xCaps && XScan()) ? 1 : 0;
        return;
    }
}

// --- camera (SR1Patch 0x10006325 / 0x100063B7) ------------------------------------------------
void CamPitchStep(int v)                       // 0x10006325
{
    if (v == 0)      { S.holdPos = 0; S.holdNeg = 0; }
    else if (v > 0)  { S.holdPos++; }
    else             { S.holdNeg++; }

    int step = S.camSpeed >> 7;
    int d = 0;
    if (S.holdNeg > 2) d = step;
    if (S.holdPos > 2) d = -step;
    if (d == 0) return;

    u16 ax = u16(G<u16>(kCamPitch) + d) & 0xFFF;
    u32 out = ax;
    if (ax < 0x800) { if (ax > 0x180) out = 0x180; }
    else            { if (ax < 0xE00) out = 0xE00; }
    G<u16>(kCamPitch) = u16(out);
}

void CamZoomStep(int v)                        // 0x100063B7
{
    if (v == 0) return;
    int delta = v > 0 ? -0x80 : 0x80;
    s16 ax = s16(u16(delta + G<u16>(kCamZoom)));
    s32 eax = u16(ax);
    if (ax < 0x600) eax = 0x600;
    if (s16(eax) > 0x1600) eax = 0x1600;
    G<u16>(kCamZoom) = u16(eax);
}

// --- pad -> PSX mask (SR1Patch 0x100063F4) -----------------------------------------------------
u32 ReadGamepad(const u8* js, u8 playing)
{
    const s32 negOne = -1;
    u8 b24[12];                                          // [ebp-0x24]: 12 button bytes
    for (int i = 0; i < 12; ++i) b24[i] = js[0x30 + i];
    u32 edi = 0;
    s32 ebx, esi, rz /*[ebp-8]*/, ry /*[ebp-0xc]*/, limit /*[ebp-0x14]*/;

    if (S.xOk) {
        // rumble timers (SR1Patch counts them down by the frame time)
        u16 dx, ax;
        if (S.rumbleT1) {
            s32 t = S.rumbleT1 - G<s32>(kFrameTime); S.rumbleT1 = t;
            if (t <= 0) { S.rumbleT1 = 0; S.motorL = 0; dx = 0; } else dx = S.motorL;
        } else dx = S.motorL;
        if (S.rumbleT2) {
            s32 t = S.rumbleT2 - G<s32>(kFrameTime); S.rumbleT2 = t;
            if (t <= 0) { S.rumbleT2 = 0; S.motorR = 0; ax = 0; } else ax = S.motorR;
        } else ax = S.motorR;
        u32 vib = (u32(ax) << 16) + dx;
        if (S.lastRumble != vib) { u32 v = vib; S.xSet(S.padIndex, &v); S.lastRumble = vib; }

        // XInput buttons -> 17 virtual buttons (only some are used)
        u32 b = S.xs.buttons;
        u8 arr[0x11];
        for (int i = 0; i < 0x11; ++i) arr[i] = 0;
        u8 up    = b & 1;
        u8 down  = (b >> 1) & 1;
        u8 left  = (b >> 2) & 1;
        u8 right = (b >> 3) & 1;
        arr[0] = up; arr[1] = down; arr[2] = left; arr[3] = right;
        arr[8] = u8(((b >> 1) & 0x80));
        arr[9] = u8(((b >> 2) & 0x80));
        arr[4] = u8((b >> 5) & 0x80);
        arr[5] = u8((b >> 6) & 0x80);
        arr[7] = u8((b >> 7) & 0x80);
        arr[6] = u8((b >> 8) & 0x80);
        arr[0xF]  = u8(u8(b & 0xC0) + u8(b & 0xC0));
        arr[0x10] = u8(b & 0x80);
        arr[0xB]  = (S.xs.lt < 0x80) ? 0 : 0x80;
        arr[0xC]  = (S.xs.rt < 0x80) ? 0 : 0x80;
        arr[0xD]  = u8(u8(b & 0xE0) << 2);
        arr[0xE]  = u8(u8(b & 0xF0) << 3);
        for (int i = 0; i < 12; ++i) b24[i] = arr[u8(kMapMenu[i])];

        s32 lx = S.xs.lx, ly = S.xs.ly, rx = S.xs.rx, rry = S.xs.ry;
        limit = 0x6000;
        ebx = lx;           if (Abs(lx) <= 0x1EA9) ebx = 0;
        esi = -ly;          if (Abs(-ly) <= 0x1EA9) esi = 0;
        rz  = rx;           if (Abs(rx) <= 0x21F1) rz = 0;
        ry  = -rry;         if (Abs(-rry) <= 0x21F1) ry = 0;
        if (ebx == 0) ebx = right - left;
        if (esi == 0) esi = down - up;
    } else {
        u32 pid = S.joyPid;
        u8 eaxOne = 1;
        if (pid == 0x268054C || pid == 0x60079 || pid == 0x3088888) {
            u32 d0 = u32(js[0x30]) | (u32(js[0x31]) << 8) | (u32(js[0x32]) << 16) | (u32(js[0x33]) << 24);
            // SR1Patch stores the first four button bytes reversed ([ebp-0x24..-0x21] = b3,b2,b1,b0)
            b24[0] = u8(d0 >> 24); b24[1] = u8(d0 >> 16); b24[2] = u8(d0 >> 8); b24[3] = u8(d0);
            if (pid == 0x268054C) {
                u32 d1 = u32(js[0x34]) | (u32(js[0x35]) << 8) | (u32(js[0x36]) << 16) | (u32(js[0x37]) << 24);
                b24[4] = u8(d1 >> 16);  // [ebp-0x20]
                b24[5] = u8(d1 >> 24);  // [ebp-0x1f]
                b24[6] = u8(d1);        // [ebp-0x1e]
                b24[7] = u8(d1 >> 8);   // [ebp-0x1d]
            }
        }
        const u32 pov = *reinterpret_cast<const u32*>(js + 0x20);
        limit = 0x2BC;
        ebx = *reinterpret_cast<const s32*>(js + 0);
        esi = *reinterpret_cast<const s32*>(js + 4);
        rz  = *reinterpret_cast<const s32*>(js + 8);
        ry  = *reinterpret_cast<const s32*>(js + 0x14);
        if (pov == 0x57E4 || pov == 0x6978 || pov == 0x7B0C)       ebx = -1;
        else if (pov == 0x1194 || pov == 0x2328 || pov == 0x34BC)  ebx = eaxOne;
        else if (Abs(ebx) < 0x1F4)                                 ebx = 0;
        if (Abs(rz) < 0x1F4) rz = 0;
        if (pov == 0 || pov == 0x1194 || pov == 0x7B0C)            esi = -1;
        else if (pov == 0x34BC || pov == 0x4650 || pov == 0x57E4)  esi = 1;
        else if (Abs(esi) < 0x1F4)                                 esi = 0;
        if (Abs(ry) < 0x1F4) ry = 0;
    }

    // ---- common part (0x1000675C) ----
    s32 lmag2 = esi * esi + ebx * ebx;                   // [ebp-0x10]
    u32 rmag2 = u32(ry * ry) + u32(rz * rz);             // [ebp+8]
    for (int i = 0; i < 12; ++i) {
        if (s8(b24[i]) < 0) {
            u32 eax;
            if (playing) eax = G<u16>(kPadBindings + u32(s32(kMapPlay[i])) * 4);
            else         eax = kPsxMask[u32(s32(kMapMenu[i]))];
            edi |= (eax & 0xFFFF);
        }
    }

    u32 ecx;
    if (!playing) {
        // eax = 2 (unused) -> straight to the d-pad from the stick
    } else if (G<u8>(kPlayerMode) == 6) {
        if (rmag2 != 0 || lmag2 > 2) { ebx = rz; esi = ry; }
        esi = -esi;
    } else if (G<u8>(kPlayerFlags) & 4) {
        if (lmag2 > 2) esi = -esi;
    } else {
        s32 c = ((edi >> 12) & 1) - ((edi >> 13) & 1);
        S.camA += Sign(ry);
        S.camB += Sign(c);
        ecx = (rz > 0) ? 0x400 : (rz < 0 ? 0x800 : 0);
        edi |= ecx;
        if (lmag2 > 2 && lmag2 < limit * limit) edi |= 0x200;
    }

    u32 eax = 0;
    if (ebx < 0) eax = 4; else if (ebx > 0) eax = 8;
    edi |= eax;
    u32 edx = 1;
    if (esi >= 0) edx = (esi > 0) ? 2 : 0;
    (void)negOne;
    return edx | edi;
}

// --- init / enumeration (SR1Patch 0x100061A4, 0x10005C29) -------------------------------------
long __stdcall EnumCallback(const u8* inst, void*)     // 0x10005C29: inst = DIDEVICEINSTANCE
{
    void* dev = nullptr;
    if (Com(S.di, kCreateDevice, inst + 4, &dev, (void*)0) != 0) return 1;

    uintptr_t fmt = S.enumKeyboard ? kFmtKeyboard : kFmtJoystick;
    if (Com(dev, kSetDataFormat, reinterpret_cast<void*>(fmt)) != 0 ||
        Com(dev, kSetCoopLevel, G<void*>(kWindowHandle), 6) != 0) {
        Com(dev, kRelease);
        return 1;
    }
    if (S.enumKeyboard) {
        S.enumKeyboard = 0;
        Com(dev, kAcquire);
        G<u32>(kKbdPresent) = 1;
        G<void*>(kKbdDevice) = dev;
        return 0;
    }
    // joystick: axis range -1000..1000 on lX, lY, lZ, lRz
    struct { u32 size, hdr, obj, how; s32 lo, hi; } r = { 0x18, 0x10, 0, 1, -1000, 1000 };
    static const u32 objs[4] = { 0, 4, 8, 0x14 };
    for (int i = 0; i < 4; ++i) { r.obj = objs[i]; Com(dev, kSetProperty, reinterpret_cast<const void*>(4), &r); }
    G<u32>(kJoyPresent) = 1;
    G<void*>(kJoyDevice) = dev;
    S.joyPid = *reinterpret_cast<const u32*>(inst + 0x14);
    return 0;
}

typedef long (__stdcall *DirectInput8CreateFn)(void*, u32, const void*, void**, void*);

int __cdecl InputInit(void** pInst)                      // 0x100061A4 (replaces 0x478070)
{
    Zero(reinterpret_cast<void*>(kKbdPresent), 0x14);
    S.t2p = (G<u32>(kRunFlags) >> 1) & 1;

    HMODULE lib = LoadLibraryA("dinput8.dll");
    if (!lib) return 0;
    DirectInput8CreateFn create = reinterpret_cast<DirectInput8CreateFn>(reinterpret_cast<void*>(GetProcAddress(lib, "DirectInput8Create")));
    if (!create) return 0;
    if (create(*pInst, 0x800, kIID_IDirectInput8A, &S.di, nullptr) != 0) return 0;

    S.enumKeyboard = 1;
    Com(S.di, kEnumDevices, 0x13u, reinterpret_cast<void*>(&EnumCallback), (void*)0, 1u);   // DI8DEVTYPE_KEYBOARD
    if (G<u32>(kKbdPresent) == 0) return 0;

    if (g_cfg.kbm && Com(S.di, kCreateDevice, kGUID_SysMouse, &S.mouse, (void*)0) == 0) {
        if (Com(S.mouse, kSetDataFormat, &g_mouseFormat) == 0 &&
            Com(S.mouse, kSetCoopLevel, G<void*>(kWindowHandle), 6) == 0) {
            Com(S.mouse, kAcquire);
        } else {
            Com(S.mouse, kRelease);
            S.mouse = nullptr;
        }
    }

    if (g_cfg.pad) {                                     // ControllerFix=0: no gamepad is set up at all
        XInit();
        if (S.xOk) G<u32>(kJoyPresent) = 1;
        else       Com(S.di, kEnumDevices, 4u, reinterpret_cast<void*>(&EnumCallback), (void*)0, 1u);   // DI8DEVCLASS_GAMECTRL
    }

    Zero(reinterpret_cast<void*>(kKeyState), 0x100);
    Zero(reinterpret_cast<void*>(kKeyStatePrev), 0x100);
    G<u32>(kNoJoystick) = (G<u32>(kJoyPresent) == 0) ? 1 : 0;
    G<void*>(kDInput) = S.di;
    return 1;
}

void __cdecl InputShutdown()                             // 0x100062FC
{
    if (S.mouse) {
        Com(S.mouse, kUnacquire);
        Com(S.mouse, kRelease);
        S.mouse = nullptr;
    }
    reinterpret_cast<void(__cdecl*)()>(kOrigShutdown)();
}

// --- debug hotkey '3' (SR1Patch 0x100068F8) ----------------------------------------------------
void Hotkey3()
{
    u8* esi = G<u8*>(0x507A58);
    if (!esi) return;
    u8* edi = G<u8*>(0xC66D4C);
    if (esi == edi) return;
    G<u8*>(0x507A58) = edi;
    *reinterpret_cast<u32*>(edi + 0x5C) = *reinterpret_cast<u32*>(esi + 0x5C);
    *reinterpret_cast<u16*>(edi + 0x60) = *reinterpret_cast<u16*>(esi + 0x60);
    *reinterpret_cast<u32*>(edi + 0x64) = *reinterpret_cast<u32*>(esi + 0x5C);
    *reinterpret_cast<u16*>(edi + 0x68) = *reinterpret_cast<u16*>(esi + 0x60);
    *reinterpret_cast<u32*>(edi + 0x74) = *reinterpret_cast<u32*>(esi + 0x74);
    *reinterpret_cast<u32*>(edi + 0x78) = *reinterpret_cast<u32*>(esi + 0x78);
    *reinterpret_cast<u16*>(edi + 0x78) = u16(*reinterpret_cast<u16*>(edi + 0x78) + 0x800);
    reinterpret_cast<void(__cdecl*)(void*, void*)>(0x482FA0)(reinterpret_cast<void*>(0xC64560), edi);
    u32 id = *reinterpret_cast<u32*>(esi + 0x38);
    if (id == *reinterpret_cast<u32*>(edi + 0x38)) return;
    G<u16>(0xC66E9C) = 1;
    G<u32>(0xC66EC0) = id;
    const u8* p = reinterpret_cast<const u8*>(reinterpret_cast<u8*(__cdecl*)(u32)>(0x4D0FE0)(id)) + 0xC;
    u8* dst = reinterpret_cast<u8*>(0xC66EA0);
    u8 c;
    do { c = *p++; *dst++ = c; } while (c);
}

// --- per-frame poll (SR1Patch 0x10005D65, replaces the call at 0x47A407) -----------------------
void __cdecl InputPoll()
{
    // Log the first call: who called us, and what the game's poll call site points at now.
    static bool logged = false;
    if (!logged) {
        logged = true;
#ifdef _MSC_VER
        const void* caller = _ReturnAddress();
#else
        const void* caller = __builtin_return_address(0);
#endif
        g_log.Printf("InputPoll: first call, caller=%08X, call at 0047A407 targets %08X (hook %08X)",
                     unsigned(reinterpret_cast<uintptr_t>(caller)),
                     unsigned(0x47A40C + G<u32>(0x47A408)),
                     unsigned(reinterpret_cast<uintptr_t>(&InputPoll)));
    }

    void* kbd = G<void*>(kKbdDevice);
    void* joy = G<void*>(kJoyDevice);
    S.camA = 0; S.camB = 0;
    for (int i = 0; i < 0x100; ++i) G<u8>(kKeyStatePrev + i) = G<u8>(kKeyState + i);
    {
        s32 ft = G<s32>(kFrameTime);
        S.camSpeed = ((ft >> 1) + ft) >> 1;
    }

    bool notPlaying = !(G<s32>(kGameMode) == 1 && G<s32>(kMenuFlag) == 0 && G<u16>(kMenuWord) == 0);
    u32 oldF27 = S.st27;
    S.st27 = 0;
    if (G<s32>(kGameMode) == 8) { S.st25 = 0; S.st26 = 0; }
    u32 mask = 0;                                         // ebx

    // ---- keyboard ----
    if (G<s32>(kKbdPresent) != 0) {
        long hr = Com(kbd, kGetDeviceState, 0x100u, reinterpret_cast<void*>(kKeyState));
        if (hr == 0) {
            u32 flag9 = 0;
            for (int a = 0; a < 15; ++a) {
                for (int k = 0; k < 2; ++k) {
                    u32 sc = G<u32>(kKeyBindings + a * 8 + k * 4);
                    if (sc != 0x100 && s8(G<u8>(kKeyState + sc)) < 0) {
                        if (a == 9) flag9 |= 4; else mask |= kPsxMask[a];
                    }
                }
            }
            u32 m2 = notPlaying ? (mask & 0xFFFFFFEFu) : mask;
            mask = m2;
            if (!notPlaying) {
                u8 cl = u8(~oldF27) & u8(flag9);
                S.st27 |= u8(flag9);
                u8 al = S.st25 ^ cl;
                S.st25 = al;
                mask = ((u32(al) & 4u) << 7) | m2;
            }
        } else if (hr == long(0x8007001E) || hr == long(0x8007000C)) {
            Com(kbd, kAcquire);
        }
    }

    // ---- joystick / XInput ----
    if (G<s32>(kJoyPresent) != 0) {
        u8 js[0x50];
        bool ok;
        if (S.xOk) {
            ok = XPoll();
        } else {
            ok = false;
            if (Com(joy, kAcquire) == 0) {
                Com(joy, kPoll);
                ok = Com(joy, kGetDeviceState, 0x50u, js) == 0;
                Com(joy, kUnacquire);
            }
        }
        if (ok && (notPlaying || G<s32>(kNoJoystick) == 0))
            mask |= ReadGamepad(js, u8(!notPlaying));
    }

    // ---- mouse ----
    if (S.mouse) {
        s32 ms[5];
        long hr = Com(S.mouse, kGetDeviceState, 0x14u, ms);
        if (hr == 0) {
            const u8* btn = reinterpret_cast<const u8*>(ms) + 12;
            for (int i = 0; i < 5; ++i) {
                if (s8(btn[i]) < 0) {
                    u32 e = (notPlaying && i == 0) ? 0x80u : u32(kMouseMask[i]);
                    mask |= e;
                }
            }
            if (notPlaying) {
                s32 z = ms[2];
                u32 c = z < 0 ? 2u : (z > 0 ? 1u : 0u);
                mask |= (~S.prevMask) & c;
            } else if (G<u8>(kPlayerMode) == 6 || (G<u8>(kPlayerFlags) & 4)) {
                u32 e = ms[1] < -1 ? 2u : (ms[1] > 1 ? 1u : 0u);
                if (ms[0] < -1) e += 4; else e += (ms[0] > 1) ? 8u : 0u;
                mask |= e;
            } else {
                mask |= ms[0] < -1 ? 0x800u : (ms[0] > 1 ? 0x400u : 0u);
                S.camA += Sign(ms[1]);
                S.camB += Sign(ms[2]);
            }
        } else if (hr == long(0x8007001E) || hr == long(0x8007000C)) {
            Com(S.mouse, kAcquire);
        }
    }

    // ---- camera, activity ----
    if (G<s32>(kWindowActive) != 0) {
        CamPitchStep(S.camA);
        CamZoomStep(S.camB);
    } else {
        mask = 0;
        notPlaying = true;
    }

    // ---- latches ----
    if (G<u16>(kStateWord) == 0x2000 && !(mask & 0x100)) {
        if (mask & 0x20) S.st26 = 1;
        else { u8 al = S.st26; if (mask & 0x10) al = 2; S.st26 = al; }
    } else S.st26 = 0;

    S.st27 |= u8((mask >> 4) & 0x10);
    u8 al;
    if (mask & 0x90) al = 2;
    else al = (GetAsyncKeyState(0x0D) & 1) ? 2 : 0;
    u8 cl = u8(((mask >> 14) & 1) + al);
    S.st27 = u8(S.st27 | cl);
    if (S.st27 & 1) { mask = 0x4000; S.st26 = 0; }
    G<u32>(kConfirmFlag) = S.st27 & 1u;

    // ---- debug hotkeys (-t2p) ----
    if (S.t2p && !notPlaying && DebugKeysEnabled()) {
        if (GetAsyncKeyState('2') & 1) reinterpret_cast<void(*)()>(0x40C470)();
        if (GetAsyncKeyState('3') & 1) Hotkey3();
        if (GetAsyncKeyState('5') & 1) reinterpret_cast<void(__cdecl*)(int, int, int, int)>(0x4B1CF0)(0, 2, 0x4000E, 1);
    }

    // ---- publish the pad ----
    Zero(reinterpret_cast<void*>(kPadWords), 40);
    G<u32>(kPadWords + 0) = mask;
    G<u32>(kPadWords + 4) = ~S.prevMask & mask;
    G<u32>(kPadWords + 8) = ~mask & S.prevMask;
    S.prevMask = mask;
}

// --- rumble (SR1Patch 0x100068B2, 0x1000520F, 0x10005226) --------------------------------------
void __cdecl Rumble(int a1, int a2, int a3, int a4)
{
    if (!S.vibro) return;
    S.rumbleT1 = a2;
    S.rumbleT2 = a4;
    S.motorL = a2 ? u16(a1 << 8) : 0;
    S.motorR = a4 ? u16(a3 << 8) : 0;
}
void __cdecl RumbleLeft(int a, int b)  { Rumble(a, b, 0, 0); }
void __cdecl RumbleRight(int a, int b) { Rumble(0, 0, a, b); }

} // namespace

void SetControllerFix(int enabled, int vibration) { g_cfg.pad = enabled != 0; g_cfg.vibration = vibration; }
void SetMouseControl(int enabled) { g_cfg.kbm = enabled != 0; }
bool ControllerFixEnabled() { return g_cfg.pad != 0; }
bool MouseControlEnabled() { return g_cfg.kbm != 0; }

bool InstallControllerFix()
{
    if ((!g_cfg.pad && !g_cfg.kbm) || g_cfg.installed) return false;

    struct Rel { uintptr_t operand; uintptr_t orig; const void* hook; };
    const Rel rels[] = {
        { 0x45EB99, kOrigInit,     reinterpret_cast<const void*>(&InputInit) },
        { 0x45EC02, kOrigShutdown, reinterpret_cast<const void*>(&InputShutdown) },
        { 0x47A408, kOrigPoll,     reinterpret_cast<const void*>(&InputPoll) },
    };
    // Rumble entry points (single 'ret' stubs in the original) and the FF-effects function.
    struct Entry { uintptr_t addr; u8 expect; const void* hook; };
    const Entry entries[] = {
        { 0x4AD2A0, 0xC3, reinterpret_cast<const void*>(&Rumble) },
        { 0x4AD2B0, 0xC3, reinterpret_cast<const void*>(&RumbleLeft) },
        { 0x4AD2C0, 0xC3, reinterpret_cast<const void*>(&RumbleRight) },
    };
    // Verify everything first.
    for (const Rel& r : rels) {
        if (G<u8>(r.operand - 1) != 0xE8 || G<u32>(r.operand) != u32(r.orig - r.operand - 4)) {
            g_log.Printf("ControllerFix: unexpected bytes at %08X - input patches skipped", unsigned(r.operand - 1));
            return false;
        }
    }
    for (const Entry& e : entries)
        if (g_cfg.pad && G<u8>(e.addr) != e.expect) {
            g_log.Printf("ControllerFix: unexpected bytes at %08X - input patches skipped", unsigned(e.addr));
            return false;
        }
    if (G<u8>(0x4AD440) != 0x53) {
        g_log.Printf("ControllerFix: unexpected bytes at 004AD440 - input patches skipped");
        return false;
    }

    if (G<u8>(kOrigPoll) != 0xA1 || G<u32>(kOrigPoll + 1) != 0xC52FA0) {
        g_log.Printf("ControllerFix: unexpected bytes at %08X - input patches skipped", unsigned(kOrigPoll));
        return false;
    }

    S.vibro = (g_cfg.pad && g_cfg.vibration) ? 1 : 0;
    for (const Rel& r : rels) {
        const u32 rel = u32(reinterpret_cast<uintptr_t>(r.hook) - r.operand - 4);
        WriteMemory(r.operand, &rel, 4);
    }
    for (const Entry& e : entries) {
        if (!g_cfg.pad) break;                // rumble belongs to the gamepad half
        u8 d[5]; d[0] = 0xE9;
        const u32 rel = u32(reinterpret_cast<uintptr_t>(e.hook) - e.addr - 5);
        d[1] = u8(rel); d[2] = u8(rel >> 8); d[3] = u8(rel >> 16); d[4] = u8(rel >> 24);
        WriteMemory(e.addr, d, 5);
    }
    // Also jump from the original poll to ours, so it cannot run with our state (it crashes on the
    // missing joystick device when an XInput pad is in use), however it is reached.
    {
        u8 d[5]; d[0] = 0xE9;
        const u32 rel = u32(reinterpret_cast<uintptr_t>(&InputPoll) - kOrigPoll - 5);
        d[1] = u8(rel); d[2] = u8(rel >> 8); d[3] = u8(rel >> 16); d[4] = u8(rel >> 24);
        if (!WriteMemory(kOrigPoll, d, 5))
            g_log.Printf("ControllerFix: could not patch %08X", unsigned(kOrigPoll));
    }
    const u8 ret = 0xC3;
    WriteMemory(0x4AD440, &ret, 1);       // original force-feedback update: not used with XInput rumble
    g_cfg.installed = true;
    g_log.Printf("Input: installed (ControllerFix=%d KeyboardMouse=%d vibration=%d)", g_cfg.pad, g_cfg.kbm, g_cfg.vibration);
    return true;
}

#ifdef SRHOOK_TEST
extern "C" __declspec(dllexport) void* SRHook_Test(int what)
{
    switch (what) {
    case 0: return &S;
    case 1: return reinterpret_cast<void*>(&InputInit);
    case 2: return reinterpret_cast<void*>(&InputPoll);
    case 3: return reinterpret_cast<void*>(&ReadGamepad);
    case 4: return reinterpret_cast<void*>(&CamPitchStep);
    case 5: return reinterpret_cast<void*>(&CamZoomStep);
    case 6: return reinterpret_cast<void*>(&Rumble);
    case 7: return reinterpret_cast<void*>(&InputShutdown);
    case 8: return reinterpret_cast<void*>(&XPoll);
    case 9: return reinterpret_cast<void*>(&Hotkey3);
    }
    return nullptr;
}
#endif

} // namespace srhook
