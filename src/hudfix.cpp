#include "srhook/hudfix.h"
#include "srhook/addresses.h"
#include "srhook/log.h"
#include "srhook/patch_engine.h"
#include <iterator>

#if defined(_MSC_VER)
#  include <intrin.h>
#  define SRHOOK_RETURN_ADDRESS() _ReturnAddress()
#else
#  define SRHOOK_RETURN_ADDRESS() __builtin_return_address(0)
#endif

namespace srhook {
using namespace addr;

namespace {

template <typename T> inline T& At(uintptr_t a) { return *reinterpret_cast<T*>(a); }

// Game's triangle submit: void __cdecl f(unsigned flags, Vertex tri[3]); a vertex is 32 bytes
// with float x at +0 and float y at +4 (screen pixels).
constexpr uintptr_t kSubmitTriangle = 0x004768F0;
constexpr size_t    kVertexSize     = 0x20;
constexpr size_t    kTriangleSize   = kVertexSize * 3;

using SubmitFn = void(__cdecl*)(unsigned, const void*);

struct Config {
    volatile bool enabled = true;
    int   mode      = 1;       // 1 anchored, 2 centered
    float edge      = 0.30f;   // left/right anchor zone (fraction of screen width)
    float center    = 0.40f;   // centered band starts here (and mirrored)
    bool  log       = false;   // HudFixLog=1: write the first triangles seen to SRHook.log
} g_cfg;

// 2D renderers that submit triangles through kSubmitTriangle. Every call site is an E8 rel32.
// "2D" here means they build vertices from PSX-style prim data / the screen size instead of
// going through the 3D vertex transformer (call [0xC409B8]).
struct Site { uintptr_t call; };
struct Group { unsigned bit; const char* what; Site sites[4]; unsigned count; };

constexpr Group kGroups[] = {
    { 0,  "46F6B0 screen quad",        { {0x46FEB1},{0x46FED2} },                                   2 },
    { 1,  "46FEF0 screen quad",        { {0x4700B3},{0x4700D1} },                                   2 },
    { 2,  "471330 effect",             { {0x4716B1},{0x4716C3} },                                   2 },
    { 3,  "4716E0 effect",             { {0x4719CE},{0x4719D9},{0x4719F1} },                        3 },
    { 4,  "473830 sprite/prim setup",  { {0x473A93} },                                              1 },
    { 5,  "4A89A0 effect",             { {0x4A8E32},{0x4A8E47},{0x4A8E80},{0x4A8E95} },             4 },
    { 6,  "473DA0 2D prim",            { {0x473F82},{0x474038} },                                   2 },
    { 7,  "4742E0 2D prim",            { {0x474442},{0x4744B3} },                                   2 },
    { 8,  "4744D0 2D prim",            { {0x474680} },                                              1 },
    { 9,  "474690 2D prim",            { {0x4748B6} },                                              1 },
    { 10, "4748D0 2D prim",            { {0x474AF8},{0x474BAF} },                                   2 },
    { 11, "474BC0 2D prim",            { {0x474D65},{0x474DD7} },                                   2 },
};

// Default: the 2D primitive renderers that share the 2D scale globals (0xC4099C..0xC409AC):
// groups 4 and 6..11. The 'screen quad / effect' groups (0..3, 5) are off by default.
constexpr unsigned kDefaultGroups = (1u << 4) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11);

// Piecewise horizontal remap: x in screen pixels, W = screen width, s = 4:3 width / W.
inline float Remap(float x, float W, float s)
{
    const float full = W * (1.0f - s);              // shift that anchors to the right edge
    if (g_cfg.mode == 2)
        return x * s + full * 0.5f;

    const float L = g_cfg.edge, C = g_cfg.center;
    float u = x / W;
    float shift;
    if (u <= L)              shift = 0.0f;
    else if (u < C)          shift = full * 0.5f * (u - L) / (C - L);
    else if (u <= 1.0f - C)  shift = full * 0.5f;
    else if (u < 1.0f - L)   shift = full * 0.5f + full * 0.5f * (u - (1.0f - C)) / (C - L);
    else                     shift = full;
    return x * s + shift;
}

int g_logBudget = 800;

void __cdecl HudSubmitHook(unsigned flags, const void* tri)
{
    if (g_cfg.log && g_logBudget > 0) {
        --g_logBudget;
        const float* v = static_cast<const float*>(tri);
        float lo = v[0], hi = v[0], ylo = v[1], yhi = v[1];
        for (int i = 1; i < 3; ++i) {
            const float x = v[i * 8], y = v[i * 8 + 1];
            if (x < lo) lo = x;
            if (x > hi) hi = x;
            if (y < ylo) ylo = y;
            if (y > yhi) yhi = y;
        }
        // caller = return address into the 2D renderer; x/y are the triangle's pixel bounds
        g_log.Printf("HudFix tri: caller=%08X flags=%08X x=%d..%d y=%d..%d",
                     static_cast<unsigned>(reinterpret_cast<uintptr_t>(SRHOOK_RETURN_ADDRESS())), flags,
                     static_cast<int>(lo), static_cast<int>(hi), static_cast<int>(ylo), static_cast<int>(yhi));
    }
    alignas(8) unsigned char buf[kTriangleSize];
    CopyBytes(buf, tri, kTriangleSize);

    const int w = At<int>(kScreenWidthVar);
    const int h = At<int>(kScreenHeightVar);
    if (g_cfg.enabled && w > 0 && h > 0 && w * 3 > h * 4 + (h / 50)) { // wider than ~4:3
        const float W = static_cast<float>(w);
        const float s = (static_cast<float>(h) * (4.0f / 3.0f)) / W;
        float* x0 = reinterpret_cast<float*>(buf);
        float* x1 = reinterpret_cast<float*>(buf + kVertexSize);
        float* x2 = reinterpret_cast<float*>(buf + 2 * kVertexSize);

        float lo = *x0, hi = *x0;
        if (*x1 < lo) lo = *x1; if (*x1 > hi) hi = *x1;
        if (*x2 < lo) lo = *x2; if (*x2 > hi) hi = *x2;

        // Triangles that span the whole width are fades/backdrops: leave them alone so they
        // keep covering the full screen.
        const bool fullWidth = (lo <= 1.0f && hi >= W - 1.0f);
        if (!fullWidth) {
            *x0 = Remap(*x0, W, s);
            *x1 = Remap(*x1, W, s);
            *x2 = Remap(*x2, W, s);
        }
    }
    reinterpret_cast<SubmitFn>(kSubmitTriangle)(flags, buf);
}

} // namespace

void ToggleHudFix() { g_cfg.enabled = !g_cfg.enabled; }

void InstallHudFix(const Ini* ini)
{
    int  enabled = 1, mode = 1, edgePct = 30, centerPct = 40, logTris = 0;
    unsigned groups = kDefaultGroups;
    if (ini) {
        enabled   = ini->ReadInt("Hook", "HudFix",          1,                 true);
        mode      = ini->ReadInt("Hook", "HudFixMode",      1,                 true);
        edgePct   = ini->ReadInt("Hook", "HudFixEdgePct",   30,                true);
        centerPct = ini->ReadInt("Hook", "HudFixCenterPct", 40,                true);
        groups    = static_cast<unsigned>(ini->ReadInt("Hook", "HudFixGroups", static_cast<int>(kDefaultGroups), true));
        logTris   = ini->ReadInt("Hook", "HudFixLog", 0, true);
    }
    if (mode != 2) mode = 1;
    if (edgePct   < 0)  edgePct = 0;
    if (centerPct < edgePct + 1) centerPct = edgePct + 1;
    if (centerPct > 50) centerPct = 50;
    g_cfg.enabled = enabled != 0;
    g_cfg.mode    = mode;
    g_cfg.edge    = edgePct / 100.0f;
    g_cfg.center  = centerPct / 100.0f;
    g_cfg.log     = logTris != 0;

    // The hook is installed even when HudFix=0 so F9 can enable it later; while disabled it
    // forwards the triangle untouched.
    for (const Group& g : kGroups) {
        if (!(groups & (1u << g.bit)))
            continue;
        for (unsigned i = 0; i < g.count; ++i) {
            const uintptr_t site = g.sites[i].call;
            if (At<BYTE>(site) != 0xE8)        // sanity: must be a call rel32
                continue;
            PointerPatch p = { site, reinterpret_cast<uintptr_t>(&HudSubmitHook), PatchKind::Rel32, 0 };
            ApplyPointerPatches(&p, 1);
        }
        SRHOOK_LOG("HudFix: patched group %u (%s)", g.bit, g.what);
    }
}

} // namespace srhook
