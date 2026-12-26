// Stand-in DirectDraw objects handed to Winplay.dll (the game's .RPL player). Winplay then decodes into
// plain memory and draws to a primary surface that is really a buffer of ours, so the game's own DirectDraw
// display is never torn down. Only the methods Winplay 1999 calls for fullscreen playback exist.
// Declared inside video.cpp's anonymous namespace.

// Draws a 16-bit 565 picture through the game's display, at (x, y) inside a black canvas that is then
// scaled to the screen's 4:3 area (defined in video.cpp).
void ShowFrame565(const BYTE* pixels, int pitch, int width, int height, int canvasWidth, int canvasHeight,
                  int x, int y);

struct FakeSurface {
    const void* const* vtbl;
    long refs;
    int width, height, pitch;
    BYTE* pixels;           // RGB565
    bool primary;           // the "screen": what is written here is shown
    bool blanking;          // primary: Winplay is clearing the screen, not drawing a frame
    int left, top, right, bottom;   // primary: the area the decoder has drawn to (empty if right == 0)
};

// Marks pixels nothing has drawn to. Black that the decoder writes is 0, so it still counts as drawn.
constexpr WORD kUntouched = 0x0001;

void ResetScreen(FakeSurface* s)
{
    WORD* p = reinterpret_cast<WORD*>(s->pixels);
    for (int i = s->pitch / 2 * s->height - 1; i >= 0; --i) p[i] = kUntouched;
    s->left = s->width;
    s->top = s->height;
    s->right = s->bottom = 0;
}

// The retail player decodes a 320x240 movie 1:1 into the top-left of its 640x480 screen, so what has
// been drawn is measured and only that is shown: doubled if it fits in 320x240, else as it is.
void ShowScreen(FakeSurface* s)
{
    for (int y = 0; y < s->height; ++y) {
        const WORD* row = reinterpret_cast<const WORD*>(s->pixels + y * s->pitch);
        int first = 0;
        while (first < s->width && row[first] == kUntouched) ++first;
        if (first == s->width) continue;
        int last = s->width - 1;
        while (row[last] == kUntouched) --last;
        if (first < s->left) s->left = first;
        if (last >= s->right) s->right = last + 1;
        if (y < s->top) s->top = y;
        if (y >= s->bottom) s->bottom = y + 1;
    }
    if (s->right == 0) return;
    const int w = s->right - s->left, h = s->bottom - s->top;
    const bool small = w <= s->width / 2 && h <= s->height / 2;
    const int cw = small ? s->width / 2 : s->width, ch = small ? s->height / 2 : s->height;
    ShowFrame565(s->pixels + s->top * s->pitch + s->left * 2, s->pitch, w, h, cw, ch, (cw - w) / 2,
                 (ch - h) / 2);
}

long __stdcall SurfQueryInterface(FakeSurface* s, const void*, void** out) { ++s->refs; *out = s; return 0; }
ULONG __stdcall SurfAddRef(FakeSurface* s) { return ++s->refs; }
ULONG __stdcall SurfRelease(FakeSurface* s)
{
    const long refs = --s->refs;
    if (refs == 0) HeapFree(GetProcessHeap(), 0, s);     // header and pixels are one block
    return refs;
}

long __stdcall SurfBlt(FakeSurface*, RECT*, FakeSurface* src, RECT* r, DWORD, void*)
{
    if (!src) return 0;                                  // colour fill: nothing to show
    int x = 0, y = 0, w = src->width, h = src->height;
    if (r) {
        if (r->right < w) w = r->right;
        if (r->bottom < h) h = r->bottom;
        x = r->left; y = r->top; w -= x; h -= y;
    }
    if (x >= 0 && y >= 0 && w > 0 && h > 0)
        ShowFrame565(src->pixels + y * src->pitch + x * 2, src->pitch, w, h, w, h, 0, 0);
    return 0;
}

long __stdcall SurfGetPixelFormat(FakeSurface*, DWORD* pf)
{
    pf[1] = 0x40;           // DDPF_RGB
    pf[2] = 0;
    pf[3] = 16;
    pf[4] = 0xF800; pf[5] = 0x07E0; pf[6] = 0x001F; pf[7] = 0;
    return 0;
}

void Describe(const FakeSurface* s, DWORD* desc)         // DDSURFACEDESC as dwords
{
    desc[2] = s->height;
    desc[3] = s->width;
    desc[4] = s->pitch;
    desc[9] = reinterpret_cast<DWORD>(s->pixels);
}
long __stdcall SurfGetSurfaceDesc(FakeSurface* s, DWORD* desc)
{
    s->blanking = true;     // only Player_BlankScreen asks, just before it locks and clears
    Describe(s, desc);
    return 0;
}
long __stdcall SurfIsLost(FakeSurface*) { return 0; }
long __stdcall SurfLock(FakeSurface* s, RECT*, DWORD* desc, DWORD, HANDLE) { Describe(s, desc); return 0; }
long __stdcall SurfRestore(FakeSurface*) { return 0; }
// Retail playback decodes straight into the locked primary surface, so a finished frame is one Unlock.
long __stdcall SurfUnlock(FakeSurface* s, void*)
{
    if (!s->primary) return 0;
    if (s->blanking) {
        s->blanking = false;
        ResetScreen(s);
    } else {
        ShowScreen(s);
    }
    return 0;
}

template <typename F> inline const void* Slot(F* f) { return reinterpret_cast<const void*>(f); }

const void* g_surfaceVtbl[33];

FakeSurface* NewSurface(int width, int height)
{
    const int pitch = ((width * 2) + 3) & ~3;
    void* mem = HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, sizeof(FakeSurface) + pitch * height);
    if (!mem) return nullptr;
    FakeSurface* s = static_cast<FakeSurface*>(mem);
    s->vtbl = g_surfaceVtbl;
    s->refs = 1;
    s->width = width;
    s->height = height;
    s->pitch = pitch;
    s->pixels = reinterpret_cast<BYTE*>(s + 1);
    return s;
}

// --- IDirectDraw2 ---------------------------------------------------------------------------------
struct FakeDDraw { const void* const* vtbl; };

ULONG __stdcall DDrawRelease(FakeDDraw*) { return 0; }   // static object
long __stdcall DDrawCreateSurface(FakeDDraw*, const DWORD* desc, FakeSurface** out, void*)
{
    const bool primary = (desc[26] & 0x200) != 0;        // DDSCAPS_PRIMARYSURFACE
    *out = NewSurface(primary ? 640 : desc[3], primary ? 480 : desc[2]);
    if (*out && primary) {
        (*out)->primary = true;
        ResetScreen(*out);
    }
    return *out ? 0 : static_cast<long>(0x8007000E);     // DDERR_OUTOFMEMORY
}
long __stdcall DDrawGetCaps(FakeDDraw*, void*, void*) { return 0; }
long __stdcall DDrawGetDisplayMode(FakeDDraw*, DWORD* desc)
{
    desc[2] = 480; desc[3] = 640; desc[21] = 16;         // what Winplay wants: it then changes no mode
    return 0;
}
long __stdcall DDrawRestoreDisplayMode(FakeDDraw*) { return 0; }
long __stdcall DDrawSetCooperativeLevel(FakeDDraw*, HWND, DWORD) { return 0; }
long __stdcall DDrawSetDisplayMode(FakeDDraw*, DWORD, DWORD, DWORD, DWORD, DWORD) { return 0; }

const void* g_ddrawVtbl[22];
FakeDDraw g_ddraw = { g_ddrawVtbl };

void BuildVtables()
{
    g_surfaceVtbl[0x00 / 4] = Slot(&SurfQueryInterface);
    g_surfaceVtbl[0x04 / 4] = Slot(&SurfAddRef);
    g_surfaceVtbl[0x08 / 4] = Slot(&SurfRelease);
    g_surfaceVtbl[0x14 / 4] = Slot(&SurfBlt);
    g_surfaceVtbl[0x54 / 4] = Slot(&SurfGetPixelFormat);
    g_surfaceVtbl[0x58 / 4] = Slot(&SurfGetSurfaceDesc);
    g_surfaceVtbl[0x60 / 4] = Slot(&SurfIsLost);
    g_surfaceVtbl[0x64 / 4] = Slot(&SurfLock);
    g_surfaceVtbl[0x6C / 4] = Slot(&SurfRestore);
    g_surfaceVtbl[0x80 / 4] = Slot(&SurfUnlock);
    g_ddrawVtbl[0x08 / 4] = Slot(&DDrawRelease);
    g_ddrawVtbl[0x18 / 4] = Slot(&DDrawCreateSurface);
    g_ddrawVtbl[0x2C / 4] = Slot(&DDrawGetCaps);
    g_ddrawVtbl[0x30 / 4] = Slot(&DDrawGetDisplayMode);
    g_ddrawVtbl[0x4C / 4] = Slot(&DDrawRestoreDisplayMode);
    g_ddrawVtbl[0x50 / 4] = Slot(&DDrawSetCooperativeLevel);
    g_ddrawVtbl[0x54 / 4] = Slot(&DDrawSetDisplayMode);
}
