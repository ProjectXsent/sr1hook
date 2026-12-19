#include "srhook/widescreen.h"
#include "srhook/addresses.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"

// Ported from SR1Patch.dll's window-creation routine (the block that runs once the client
// size is known). All values are computed with the same integer arithmetic.

extern "C" {
// Read by the thunks in widescreen_thunks.cpp.
uint32_t sr_half = 256;
uint32_t sr_w43  = 0;
uint32_t sr_a08  = 0;
uint32_t sr_a0c  = 0;

void sr_thunkA();
void sr_thunkB();
void sr_thunkC();
void sr_thunkD();
void sr_thunkE();
void sr_thunkF();
}

// The thunks (module-level asm, local symbols so they are not exported).
#include "widescreen_thunks.inc"

namespace srhook {
using namespace addr;

namespace {

template <typename T> inline T& At(uintptr_t a) { return *reinterpret_cast<T*>(a); }

int  g_mode        = 1;
bool g_userEnabled = true;   // F9
bool g_active      = false;  // patches currently in the game
bool g_verified    = false;  // original bytes were checked once

struct Patch {
    uintptr_t addr;
    uint8_t   len;
    uint8_t   expect[5];   // original bytes (checked before the first patch)
    uint8_t   data[5];     // new bytes
};

struct Saved {
    uintptr_t addr;
    uint8_t   len;
    uint8_t   orig[5];
};

constexpr size_t kMaxPatches = 64;
Patch  g_patches[kMaxPatches];
size_t g_count = 0;
Saved  g_saved[kMaxPatches];
size_t g_nSaved = 0;

void Put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24); }

void AddRaw(uintptr_t addr, unsigned len, const uint8_t* expect, const uint8_t* data)
{
    if (g_count >= kMaxPatches) return;
    Patch& p = g_patches[g_count++];
    p.addr = addr; p.len = uint8_t(len);
    for (unsigned i = 0; i < len; ++i) { p.expect[i] = expect[i]; p.data[i] = data[i]; }
}

// 32-bit immediate / operand.
void Dword(uintptr_t addr, uint32_t expectVal, uint32_t value)
{
    uint8_t e[4], d[4]; Put32(e, expectVal); Put32(d, value);
    AddRaw(addr, 4, e, d);
}

// 16-bit immediate.
void Word(uintptr_t addr, uint16_t expectVal, uint16_t value)
{
    const uint8_t e[2] = { uint8_t(expectVal), uint8_t(expectVal >> 8) };
    const uint8_t d[2] = { uint8_t(value), uint8_t(value >> 8) };
    AddRaw(addr, 2, e, d);
}

// Retarget the rel32 operand at `operand` (original callee `origTarget`).
void Rel32(uintptr_t operand, uintptr_t origTarget, const void* newTarget)
{
    Dword(operand, uint32_t(origTarget - operand - 4), uint32_t(reinterpret_cast<uintptr_t>(newTarget) - operand - 4));
}

// Overwrite 5 bytes with `call newTarget`.
void Call5(uintptr_t addr, const uint8_t (&orig)[5], const void* newTarget)
{
    uint8_t d[5]; d[0] = 0xE8;
    Put32(d + 1, uint32_t(reinterpret_cast<uintptr_t>(newTarget) - addr - 5));
    AddRaw(addr, 5, orig, d);
}

void BuildPatches(uint32_t W, uint32_t w43, uint32_t half, uint32_t v18, uint32_t v512)
{
    (void)W; (void)w43;
    g_count = 0;
    const uint32_t kW = kScreenWidthVar;            // 0x00C409D4: operand of `fild`/`mov` that reads the width
    const uint32_t pW43 = uint32_t(reinterpret_cast<uintptr_t>(&sr_w43));

    // 3D projection (0x467A30) and the two 2D scale set-ups read the width: use w43 instead.
    Dword(0x467A32, kW, pW43);
    Dword(0x471338, kW, pW43);
    Dword(0x473838, kW, pW43);

    // Model translation X, text width scaling.
    { static const uint8_t o[5] = { 0x0F, 0xBF, 0x10, 0x03, 0xD1 }; Call5(0x46BB5C, o, reinterpret_cast<void*>(&sr_thunkA)); }
    { static const uint8_t o[5] = { 0x68, 0xB0, 0x5B, 0x4F, 0x00 }; Call5(0x47E359, o, reinterpret_cast<void*>(&sr_thunkB)); }

    // Virtual half width (was 0x100) and full-screen quad width (was 0x200).
    Dword(0x49E8B6, 0x100, half);
    Word (0x4A1D6E, 0x200, uint16_t(v512));

    // Screen centre X: six calls of 0x42D740.
    static const uintptr_t kCenterSites[6] = { 0x4A6045, 0x4A9A68, 0x4A9D94, 0x4A9F55, 0x4AE1A6, 0x4AF653 };
    for (uintptr_t s : kCenterSites) Rel32(s + 1, 0x42D740, reinterpret_cast<void*>(&sr_thunkC));

    // Seven 'mov eax, [width] ... imm 0x1B600' sequences (ring/fade effects).
    static const uintptr_t kEffectSites[7] = { 0x4A82EF, 0x4A8036, 0x4A840F, 0x4A859B, 0x4A86CC, 0x4A8784, 0x4A883C };
    for (uintptr_t s : kEffectSites) { Dword(s + 1, kW, pW43); Dword(s + 0x17, 0x1B600, v18); }

    // Call of 0x481480 (clip bounds 0..320).
    Rel32(0x4818C7, 0x481480, reinterpret_cast<void*>(&sr_thunkD));

    // +-512 bounds.
    Word(0x4ABB57, 0x0200, uint16_t(v512));
    Word(0x4ABB63, 0xFE00, uint16_t(0u - v512));

    // Clip rectangle: x1 >= -extra, x2 <= 512 + extra, full-screen rect.
    { static const uint8_t o[5] = { 0xB8, 0x01, 0x00, 0x00, 0x00 }; Call5(0x4D5A07, o, reinterpret_cast<void*>(&sr_thunkE)); }
    { static const uint8_t o[5] = { 0x7D, 0x03, 0x66, 0x89, 0x0E }; Call5(0x4D5A17, o, reinterpret_cast<void*>(&sr_thunkF)); }
    Word(0x4D5A27, 0x0200, uint16_t(half + 0x100));

    // 0.625 and 4/3 (the legacy method overwrote the latter with width / height).
    Dword(0x4EC354, 0x3F200000, 0x3F200000);
    Dword(0x4EC358, 0x3FAAAAAB, 0x3FAAAAAB);
}

bool Matches(const Patch& p)
{
    const uint8_t* m = reinterpret_cast<const uint8_t*>(p.addr);
    for (unsigned i = 0; i < p.len; ++i)
        if (m[i] != p.expect[i]) return false;
    return true;
}

void Save(const Patch& p)
{
    for (size_t i = 0; i < g_nSaved; ++i)
        if (g_saved[i].addr == p.addr) return;
    if (g_nSaved >= kMaxPatches) return;
    Saved& s = g_saved[g_nSaved++];
    s.addr = p.addr; s.len = p.len;
    CopyBytes(s.orig, reinterpret_cast<void*>(p.addr), p.len);
}

void Restore()
{
    for (size_t i = 0; i < g_nSaved; ++i)
        WriteMemory(g_saved[i].addr, g_saved[i].orig, g_saved[i].len);
    g_active = false;
}

} // namespace

void SetWidescreenMode(int mode) { g_mode = mode; }
int  WidescreenMode()            { return g_mode; }

bool ApplyWidescreen()
{
    if (!g_userEnabled)
        return false;

    const int W = At<int>(kScreenWidthVar);
    const int H = At<int>(kScreenHeightVar);
    if (W <= 0 || H <= 0)
        return false;

    const uint32_t w43 = uint32_t((H * 4) / 3);
    if (uint32_t(W) <= w43) {                 // 4:3 or narrower: leave the game alone
        if (g_active) Restore();
        return false;
    }

    // All divisions are unsigned and truncating, exactly as in SR1Patch.
    const uint32_t uW   = uint32_t(W);
    const uint32_t half = (256u * uW) / w43;
    const uint32_t a0c  = (uW * 0xA0u) / w43 - 0xA0u;
    const uint32_t a08  = ((uW << 11) / w43) - 0x800u;
    const uint32_t v18  = ((uW << 17) / w43) - 0x4A00u;
    const uint32_t v512 = ((uW << 9) / w43);

    sr_w43 = w43; sr_half = half; sr_a08 = a08; sr_a0c = a0c;
    BuildPatches(uW, w43, half, v18, v512);

    if (!g_verified) {
        for (size_t i = 0; i < g_count; ++i) {
            if (!Matches(g_patches[i])) {
                g_log.Printf("Widescreen: unexpected bytes at %08X - this is not the expected kain2.exe, widescreen patches skipped",
                             unsigned(g_patches[i].addr));
                return false;
            }
        }
        g_verified = true;
    }

    for (size_t i = 0; i < g_count; ++i) {
        Save(g_patches[i]);
        WriteMemory(g_patches[i].addr, g_patches[i].data, g_patches[i].len);
    }
    g_active = true;
    g_log.Printf("Widescreen: %dx%d w43=%u half=%u", W, H, unsigned(w43), unsigned(half));
    return true;
}

void ToggleWidescreen()
{
    g_userEnabled = !g_userEnabled;
    if (!g_userEnabled) { if (g_active) Restore(); }
    else ApplyWidescreen();
}

} // namespace srhook
