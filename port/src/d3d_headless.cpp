// Headless Direct3D 8 (Xbox) + DirectSound replacement for stage 2.
// Returns valid fake objects (device, surfaces, textures, buffers backed by real memory) so the
// title can initialise and run its main loop without a GPU. Nothing is drawn yet: stage 3 replaces
// these bodies with a D3D11 renderer. Resource layouts follow the Xbox D3D structs:
//   D3DResource { Common, Data, Lock }  D3DPixelContainer +{ Format, Size }  D3DSurface +{ Parent }
#include "xgfx.h"
#include <vector>
#include <unordered_set>

void HookImplement(const char* name, void* fn);
void HookKeepNative(const char* name);
uint32_t XdkVariable(const char* name);

struct XRes {                     // Xbox-visible part first, our bookkeeping after it
    DWORD Common, Data, Lock, Format, Size;
    XRes* Parent;
    DWORD pad[10];
    // --- private
    uint8_t* mem; DWORD bytes; DWORD width, height, levels, pitch, fmt;
    DWORD memKind;   // 0 = alias of another resource's memory, 1 = ContigAlloc, 2 = VirtualAlloc
};
enum { T_VB = 0x00000000, T_IB = 0x00010000, T_PUSH = 0x00020000, T_TEX = 0x00040000, T_SURF = 0x00050000 };

// Resources are not always created through our hooks: the title also builds bare 0x14-byte headers
// itself (operator new + XGSetTextureHeader + D3DResource_Register, or headers inside XPR/WAD files).
// Only objects we allocated have the private tail, so every function that reads it must check first.
static std::unordered_set<const void*> g_ownRes;
static SRWLOCK g_ownLock = SRWLOCK_INIT;
static bool IsOwn(const void* r)
{
    AcquireSRWLockShared(&g_ownLock);
    bool own = g_ownRes.count(r) != 0;
    ReleaseSRWLockShared(&g_ownLock);
    return own;
}

static XRes* NewRes(DWORD type, DWORD bytes)
{
    XRes* r = (XRes*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(XRes));
    AcquireSRWLockExclusive(&g_ownLock); g_ownRes.insert(r); ReleaseSRWLockExclusive(&g_ownLock);
    r->Common = type | 1;
    r->bytes = bytes ? bytes : 16;
    r->mem = (uint8_t*)ContigAlloc(r->bytes, 0x1000);
    r->memKind = 1;
    if (!r->mem) {
        // Out of the 64 MB window: titles that turn Data into a virtual address with "| 0x80000000" would
        // corrupt memory with this fallback, so make it loud.
        r->mem = (uint8_t*)VirtualAlloc(nullptr, r->bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        r->memKind = 2;
        void ContigReport(const char*);
        static int n; if (n++ < 3) { Log("NewRes: contiguous memory exhausted for %lu bytes (type %lx)", r->bytes, type); ContigReport("NewRes"); }
        TestCount("contiguous memory exhausted (resource fallback)");
    }
    // Virtual address (0x80xxxxxx): works both for code that uses Data directly and for code
    // that converts a physical address with Data | 0x80000000.
    r->Data = (DWORD)(uintptr_t)r->mem;
    return r;
}

static XRes* NewSurface(DWORD w, DWORD h, DWORD fmt, XRes* parent = nullptr)
{
    XRes* s = NewRes(T_SURF, w * h * 4);
    s->width = w; s->height = h; s->pitch = w * 4; s->fmt = fmt; s->levels = 1; s->Parent = parent;
    s->Format = 0x1 | (2 << 4) | (fmt << 8);
    s->Size = (w - 1) | ((h - 1) << 12) | (((s->pitch / 64) - 1) << 24);
    return s;
}

// ------------------------------------------------------------------ device state
static uint8_t g_device[0x4000];
static XRes *g_backBuffer, *g_depth, *g_renderTarget, *g_zTarget;
static void* g_textures[4];
static void* g_streams[16]; static DWORD g_strides[16];
static float g_transforms[512][16];
static DWORD g_viewport[6] = { 0, 0, 640, 480, 0, 0x3F800000 };
static DWORD g_vertexShader, g_pixelShader;
static DWORD g_bbWidth = 640, g_bbHeight = 480;
static std::vector<DWORD> g_push(0x40000);
static DWORD g_frames, g_lastFrameTick;
void AudioPump();
static void ProcessPendingFrees();

// ------------------------------------------------------------------ draw statistics (stage 3 survey)
// TOPSPIN_DRAWSTATS=1 logs, every 120 frames, what the title submitted: draw entry points, vertex shader
// handles (programmable = bit 0 set, otherwise FVF), primitive types and texture formats.
#include <map>
static bool g_drawStats = getenv("TOPSPIN_DRAWSTATS") != nullptr;
static std::map<std::string, DWORD> g_statCalls;
static std::map<DWORD, DWORD> g_statVs, g_statPrim, g_statTexFmt;
static void StatDraw(const char* fn, DWORD prim, DWORD count)
{
    if (!g_drawStats) return;
    g_statCalls[fn]++; g_statPrim[prim]++; g_statVs[g_vertexShader]++;
    for (void* t : g_textures) if (t) g_statTexFmt[(((XRes*)t)->Format >> 8) & 0xFF]++;
}
static void StatCall(const char* fn)
{
    if (g_drawStats) g_statCalls[fn]++;
    if (strstr(fn, "failed") || strstr(fn, "unsupported")) { char k[64]; sprintf(k, "draw %s", fn); TestCount(k); }
}
static void StatFlush()
{
    if (!g_drawStats || g_frames % 120) return;
    RenderPushStats();
    std::string s;
    char b[64];
    for (auto& kv : g_statCalls) { sprintf(b, " %s=%lu", kv.first.c_str(), kv.second); s += b; }
    Log("drawstats frame %lu calls:%s", g_frames, s.c_str());
    s.clear();
    for (auto& kv : g_statVs) { sprintf(b, " %lx:%lu", kv.first, kv.second); s += b; }
    Log("drawstats   vs:%s", s.c_str());
    s.clear();
    for (auto& kv : g_statPrim) { sprintf(b, " %lu:%lu", kv.first, kv.second); s += b; }
    for (auto& kv : g_statTexFmt) { sprintf(b, " fmt%02lx:%lu", kv.first, kv.second); s += kv.first == g_statTexFmt.begin()->first ? std::string(" | tex") + b : b; }
    Log("drawstats   prim:%s", s.c_str());
    g_statCalls.clear(); g_statVs.clear(); g_statPrim.clear(); g_statTexFmt.clear();
}
static void GatherStreams(const uint8_t** mem, DWORD* strides);
static bool TargetIsBackBuffer();
static bool IsFvf(DWORD vs) { return vs && !(vs & 1); }
static void DrawProg(const char* fn, DWORD prim, DWORD start, DWORD count, const WORD* idx, const uint8_t* upData, DWORD upStride)
{
    if (!GfxActive()) return;
    if (IsFvf(g_vertexShader) && !upData) {
        // Fixed-function (FVF) draw from a vertex buffer: the in-match HUD (score panel, speed, power bar...) is drawn
        // this way. Same path as the UP draws, reading stream 0 (+ start / BaseVertexIndex).
        const uint8_t* mem[16]; DWORD strides[16];
        GatherStreams(mem, strides);
        if (!mem[0] || !strides[0]) { StatCall("FVF-VB:failed"); return; }
        DWORD baseVertex = *(DWORD*)(g_device + 0x1C);
        const uint8_t* data = mem[0] + (size_t)(idx ? baseVertex : start) * strides[0];
        StatCall(RenderDrawUP(g_vertexShader, prim, count, data, strides[0], idx) ? "FVF-VB:drawn" : "FVF-VB:unsupported");
        return;
    }
    if ((g_vertexShader & 1) == 0) return;
    if (!TargetIsBackBuffer()) { StatCall("P:offscreen"); return; }
    const uint8_t* mem[16]; DWORD strides[16];
    GatherStreams(mem, strides);
    if (upData) { mem[0] = upData; strides[0] = upStride; }
    DWORD baseVertex = *(DWORD*)(g_device + 0x1C);   // written by the native SetIndices
    RenderAllowVertexCache(upData == nullptr);
    StatCall(RenderDrawProgrammable(g_vertexShader, prim, start, count, idx, upData ? 0 : baseVertex, mem, strides) ? "P:drawn" : "P:failed");
}
static LONG __stdcall D3DDevice_DrawVertices(DWORD prim, DWORD start, DWORD count) { StatDraw("DrawVertices", prim, count); DrawProg("DrawVertices", prim, start, count, nullptr, nullptr, 0); return 0; }
static LONG __stdcall D3DDevice_DrawIndexedVertices(DWORD prim, DWORD count, const WORD* idx) { StatDraw("DrawIndexedVertices", prim, count); DrawProg("DrawIndexedVertices", prim, 0, count, idx, nullptr, 0); return 0; }
static bool TargetIsBackBuffer() { return true; }   // offscreen targets are rendered too (render.cpp)
static LONG __stdcall D3DDevice_DrawVerticesUP(DWORD prim, DWORD count, const void* data, DWORD stride)
{
    StatDraw("DrawVerticesUP", prim, count);
    if (!IsFvf(g_vertexShader)) DrawProg("DrawVerticesUP", prim, 0, count, nullptr, (const uint8_t*)data, stride);
    else if (!TargetIsBackBuffer()) StatCall("UP:offscreen");
    else if (GfxActive()) StatCall(RenderDrawUP(g_vertexShader, prim, count, data, stride, nullptr) ? "UP:drawn" : "UP:unsupported");
    return 0;
}
static LONG __stdcall D3DDevice_DrawIndexedVerticesUP(DWORD prim, DWORD count, const WORD* idx, const void* data, DWORD stride)
{
    StatDraw("DrawIndexedVerticesUP", prim, count);
    if (!IsFvf(g_vertexShader)) DrawProg("DrawIndexedVerticesUP", prim, 0, count, idx, (const uint8_t*)data, stride);
    else if (!TargetIsBackBuffer()) StatCall("UP:offscreen");
    else if (GfxActive()) StatCall(RenderDrawUP(g_vertexShader, prim, count, data, stride, idx) ? "UP:drawn" : "UP:unsupported");
    return 0;
}
static LONG __stdcall D3DDevice_Begin(DWORD prim) { StatDraw("Begin", prim, 0); TestCount("draw Begin/End:unsupported"); return 0; }
// Decode the NV2A methods the title wrote between BeginPush and EndPush.
// Header: bits 18-28 count, bit 30 non-increasing, bits 13-15 subchannel, bits 2-12 method.
static LONG __stdcall D3DDevice_EndPush(DWORD* end)
{
    StatCall("EndPush");
    DWORD* p = g_push.data();
    if (end < p || end > p + g_push.size()) return 0;
    while (p < end) {
        DWORD h = *p++;
        if (h & 0x20000003) break;   // jump/call commands: not expected here
        DWORD count = (h >> 18) & 0x7FF, method = h & 0x1FFC;
        bool ni = (h & 0x40000000) != 0;
        for (DWORD i = 0; i < count && p < end; i++) RenderPushMethod(ni ? method : method + i * 4, *p++);
    }
    return 0;
}

// ------------------------------------------------------------------ creation / presentation
static void __stdcall D3D_SetPushBufferSize(DWORD size, DWORD kick) {}
static LONG __stdcall Direct3D_CreateDevice(DWORD adapter, DWORD type, HWND hwnd, DWORD flags, DWORD* pp, void** out)
{
    g_bbWidth = pp && pp[0] ? pp[0] : 640;
    g_bbHeight = pp && pp[1] ? pp[1] : 480;
    Log("Direct3D_CreateDevice: %lux%lu format %lx backbuffers %lu flags %lx", g_bbWidth, g_bbHeight, pp ? pp[2] : 0, pp ? pp[3] : 0, flags);
    if (pp) Log("Direct3D_CreateDevice: refresh %lu Hz, presentation interval %lx, swap effect %lx", pp[11], pp[12], pp[5]);
    RenderDefaultStates();
    // D3DRS_PRESENTATIONINTERVAL (deferred state 127): the title switches it at run time (2 = 30 fps in the
    // cinematics, 0x80000001 in play, immediate while loading); D3DDevice_Swap paces frames with it.
    RenderSetRenderState(127, pp && pp[12] ? pp[12] : 1);
    { DWORD vp[6] = { 0, 0, g_bbWidth, g_bbHeight, 0, 0x3F800000 }; RenderSetViewport(vp); }
    GfxInit(g_bbWidth, g_bbHeight);
    g_backBuffer = NewSurface(g_bbWidth, g_bbHeight, 0x1E);
    g_depth = NewSurface(g_bbWidth, g_bbHeight, 0x2A);
    RenderSetBackBufferMemory(g_backBuffer->mem, g_backBuffer->bytes, g_depth->mem, g_depth->bytes);
    g_renderTarget = g_backBuffer; g_zTarget = g_depth;
    g_viewport[2] = g_bbWidth; g_viewport[3] = g_bbHeight;
    for (int i = 0; i < 512; i++) for (int k = 0; k < 4; k++) g_transforms[i][k * 5] = 1.0f;
    *out = g_device;
    // D3D functions that still run natively (unnamed ones, inlined getters) read the global device
    // pointer; point it at our fake device (zeroed state = nothing bound).
    uint32_t pDevice = XdkVariable("D3D_g_pDevice");
    if (pDevice) *(void**)(uintptr_t)pDevice = g_device;
    else Log("Direct3D_CreateDevice: D3D_g_pDevice not in symbol table");
    return 0;
}
static LONG __stdcall D3DDevice_GetDeviceCaps(uint8_t* c)
{
    // D3DCAPS8 (0xD4 bytes) with NV2A-like limits
    memset(c, 0, 0xD4);
    auto u = [&](int off, DWORD v) { *(DWORD*)(c + off) = v; };
    auto f = [&](int off, float v) { *(float*)(c + off) = v; };
    u(0x00, 1);                                   // D3DDEVTYPE_HAL
    for (int off = 0x1C; off <= 0x54; off += 4) u(off, 0xFFFFFFFF);   // capability bit fields: everything...
    // ...except TextureCaps, where some bits are restrictions: SQUAREONLY (0x20) made the title's D3DX load the
    // 640x480 loading screens into 512x512 textures (cropped: black strip on the right). NV2A: power-of-two
    // swizzled textures, cube/volume maps with mipmaps, projected, alpha.
    u(0x3C, 0x1 | 0x2 | 0x4 | 0x40 | 0x400 | 0x800 | 0x2000 | 0x4000 | 0x8000 | 0x10000 | 0x20000 | 0x40000);
    u(0x58, 4096); u(0x5C, 4096); u(0x60, 512);   // MaxTextureWidth/Height, MaxVolumeExtent
    u(0x64, 8192); u(0x68, 4096); u(0x6C, 8);     // repeat, aspect, anisotropy
    f(0x70, 1e10f);
    f(0x74, -1e8f); f(0x78, -1e8f); f(0x7C, 1e8f); f(0x80, 1e8f);
    u(0x88, 0xFF); u(0x8C, 0x00080008); u(0x90, 0xFFFFFFFF);
    u(0x94, 4); u(0x98, 4); u(0x9C, 0xFF); u(0xA0, 8); u(0xA4, 4); u(0xA8, 4); u(0xAC, 0);
    f(0xB0, 64.0f); u(0xB4, 0xFFFFF); u(0xB8, 0xFFFFF); u(0xBC, 16); u(0xC0, 256);
    u(0xC4, 0xFFFE0101); u(0xC8, 192); u(0xCC, 0xFFFF0101); f(0xD0, 1.0f);
    return 0;
}
static LONG __stdcall D3DDevice_GetDisplayMode(DWORD* m)
{
    m[0] = g_bbWidth; m[1] = g_bbHeight; m[2] = 60; m[3] = 0; m[4] = 0x1E;   // Width, Height, Refresh, Flags, Format
    return 0;
}
static LONG __stdcall D3DDevice_Clear(DWORD count, const void* rects, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (GfxActive()) RenderClear(count, (const LONG*)rects, flags, color, z, stencil);   // viewport / rects (D3DRECT)
    return 0;
}
static LONG __stdcall D3DDevice_Reset(void* pp) { return 0; }
static ULONG __stdcall D3DDevice_Release() { return 1; }
static void __stdcall D3DDevice_GetCreationParameters(DWORD* p) { memset(p, 0, 16); p[1] = 1; }
// ---- overlay (video scaler): XMV players show fullscreen videos through it
static const XRes* g_overlaySurface; static bool g_overlayOn; static LONG g_overlaySrc[4], g_overlayDst[4]; static bool g_overlayHasSrc, g_overlayHasDst;
static LONG __stdcall D3DDevice_EnableOverlay(BOOL enable) { g_overlayOn = enable != 0; if (!enable) g_overlaySurface = nullptr; return 0; }
static LONG __stdcall D3DDevice_UpdateOverlay(const XRes* s, const LONG* src, const LONG* dst, BOOL colorKey, DWORD key)
{
    g_overlaySurface = s;
    g_overlayHasSrc = src != nullptr; if (src) memcpy(g_overlaySrc, src, 16);
    g_overlayHasDst = dst != nullptr; if (dst) memcpy(g_overlayDst, dst, 16);
    return 0;
}
static BOOL __stdcall D3DDevice_GetOverlayUpdateStatus() { return TRUE; }

static DWORD __stdcall D3DDevice_Swap(DWORD flags)
{
    g_frames++;
    TestFrame();
    DWORD now = GetTickCount();
    if (g_frames == 1 || g_frames % 300 == 0) Log("D3DDevice_Swap: frame %lu flags %lx", g_frames, flags);
    {   extern volatile DWORD g_gameTimer;
        if (g_gameTimer && g_frames % 30 == 0) {
            const DWORD* t = (const DWORD*)(uintptr_t)g_gameTimer;
            Log("timer: f%lu dt %ld scaled %g avg %g scale %g count %lu fps %g fixed %g", g_frames, (long)t[0], *(const float*)&t[1], *(const float*)&t[2], *(const float*)&t[3], t[4], *(const float*)&t[5], *(const float*)&t[6]);
        }
    }
    StatFlush();
    ProcessPendingFrees();
    AudioPump();
    if (GfxActive() && g_overlayOn && g_overlaySurface)
        RenderDrawOverlay(g_overlaySurface, g_overlayHasSrc ? g_overlaySrc : nullptr, g_overlayHasDst ? g_overlayDst : nullptr);
    if (GfxActive()) GfxPresent(RenderPresentInterval());   // paced like the Xbox display (see gfx.cpp)
    else {
        // headless: pace like a 60 Hz display so timing-based game logic behaves
        DWORD n = RenderPresentInterval() & 0xF, want = n ? 16 * n : 0;
        DWORD spent = now - g_lastFrameTick;
        if (spent < want) Sleep(want - spent);
    }
    g_lastFrameTick = GetTickCount();
    return g_frames;
}

// ------------------------------------------------------------------ resources
// Reference counts live in Common's low 16 bits (D3DCOMMON_REFCOUNT_MASK), like the XDK. Our own resources are
// freed when the count reaches 0, a few frames later (the GPU-side caches may still use them in this frame) and
// never while bound to the device. Headers built by the title (XPR/WAD) only count; their memory is the title's.
struct PendingFree { XRes* r; DWORD frame; };
static std::vector<PendingFree> g_pendingFree;
static SRWLOCK g_freeLock = SRWLOCK_INIT;
static ULONG __stdcall D3DResource_AddRef(XRes* r)
{
    if (!r) return 0;
    if ((r->Common & 0xFFFF) < 0xFFFF) r->Common++;
    return r->Common & 0xFFFF;
}
static ULONG __stdcall D3DResource_Release(XRes* r)
{
    if (!r) return 0;
    DWORD c = r->Common & 0xFFFF;
    if (c) { r->Common--; c--; }
    if (!c && IsOwn(r) && r != g_backBuffer && r != g_depth) {
        AcquireSRWLockExclusive(&g_freeLock);
        g_pendingFree.push_back({ r, g_frames });
        ReleaseSRWLockExclusive(&g_freeLock);
    }
    return c;
}
static void ProcessPendingFrees()  // called from Swap
{
    std::vector<XRes*> doFree;
    AcquireSRWLockExclusive(&g_freeLock);
    for (size_t i = 0; i < g_pendingFree.size();) {
        PendingFree& p = g_pendingFree[i];
        if (g_frames - p.frame < 3) { i++; continue; }
        XRes* r = p.r;
        bool bound = r == g_renderTarget || r == g_zTarget;
        for (void* t : g_textures) bound |= t == r;
        for (void* v : g_streams) bound |= v == r;
        if ((r->Common & 0xFFFF) == 0 && !bound) doFree.push_back(r);
        if ((r->Common & 0xFFFF) != 0 || !bound) { g_pendingFree[i] = g_pendingFree.back(); g_pendingFree.pop_back(); }
        else i++;   // still bound: retry next frame
    }
    ReleaseSRWLockExclusive(&g_freeLock);
    for (XRes* r : doFree) {
        AcquireSRWLockExclusive(&g_ownLock);
        bool own = g_ownRes.erase(r) != 0;
        ReleaseSRWLockExclusive(&g_ownLock);
        if (!own) continue;   // already freed (released twice)
        if (r->memKind) RenderForgetMemory(r->mem);
        if (r->memKind == 1) ContigFree(r->mem);
        else if (r->memKind == 2) { MemInvalidate(); VirtualFree(r->mem, 0, MEM_RELEASE); }
        HeapFree(GetProcessHeap(), 0, r);
        TestCount("d3d resources freed");
    }
}
static void __stdcall D3DResource_Register(XRes* r, void* base) { r->Data += (DWORD)(uintptr_t)base; }
static void __stdcall D3DResource_BlockUntilNotBusy(XRes* r) {}
static void* __stdcall D3D_AllocContiguousMemory(DWORD size, DWORD attr) { return ContigAlloc(size, 0x1000); }

static XRes* __stdcall D3DDevice_CreateVertexBuffer2(DWORD len) { return NewRes(T_VB, len); }
static XRes* __stdcall D3DDevice_CreateIndexBuffer2(DWORD len) { return NewRes(T_IB, len); }
static void* __stdcall D3DVertexBuffer_Lock2(XRes* vb, DWORD flags) { return (void*)(uintptr_t)(vb->Data | 0x80000000); }

// Textures follow the Xbox layout exactly, like the XDK creates them: swizzled / compressed formats have Size = 0 and
// log2 dimensions + mip count in Format (levels tightly packed, cube faces 128-byte aligned); only linear formats carry
// a pitch in Size. (They used to be created "linear" for every format: the renderer then took normalized UVs as texel
// coordinates and menu portraits / images showed as one blurry colour.)
static bool IsLinearXboxFormat(DWORD f)
{
    return (f >= 0x10 && f <= 0x13) || f == 0x16 || f == 0x17 || (f >= 0x1B && f <= 0x20) || f == 0x24 || f == 0x25 ||
           (f >= 0x2E && f <= 0x31) || (f >= 0x35 && f <= 0x37) || (f >= 0x3D && f <= 0x41);
}
static DWORD Log2Ceil(DWORD v) { DWORD l = 0; while ((1u << l) < v) l++; return l; }
static void LevelLayout(const XRes* r, DWORD level, DWORD* pitch, DWORD* bytes);
static DWORD FormatBpp(DWORD f);
static XRes* __stdcall D3DDevice_CreateTexture2(DWORD w, DWORD h, DWORD d, DWORD levels, DWORD usage, DWORD fmt, DWORD rtype)
{
    if (!w) w = 1; if (!h) h = 1; if (!d) d = 1;
    bool cube = rtype == 5 /* D3DRTYPE_CUBETEXTURE */, volume = rtype == 4 /* D3DRTYPE_VOLUMETEXTURE */;
    DWORD faces = cube ? 6 : 1;
    XRes hdr = {};
    if (IsLinearXboxFormat(fmt)) {
        DWORD pitch = (w * FormatBpp(fmt) / 8 + 63) & ~63u;
        hdr.Format = 0x1 | (2 << 4) | (fmt << 8) | (1 << 16);
        hdr.Size = (w - 1) | ((h - 1) << 12) | (((pitch / 64) - 1) << 24);
        levels = 1;
    } else {
        DWORD lw = Log2Ceil(w), lh = Log2Ceil(h), ld = Log2Ceil(d);
        DWORD maxLevels = 1 + (lw > lh ? lw : lh);
        if (!levels || levels > maxLevels) levels = maxLevels;
        hdr.Format = 0x1 | (cube ? 0x4 : 0) | ((volume ? 3u : 2u) << 4) | (fmt << 8) | ((levels & 0xF) << 16) | (lw << 20) | (lh << 24) | (ld << 28);
        hdr.Size = 0;
    }
    DWORD faceBytes = 0, p, b;
    for (DWORD l = 0; l < levels; l++) { LevelLayout(&hdr, l, &p, &b); faceBytes += b * (volume ? ((d >> l) ? (d >> l) : 1) : 1); }
    if (cube) faceBytes = (faceBytes + 0x7F) & ~0x7Fu;
    XRes* t = NewRes(T_TEX, faceBytes * faces + 0x80);
    t->Format = hdr.Format; t->Size = hdr.Size;
    t->width = w; t->height = h; t->levels = levels; t->fmt = fmt;
    LevelLayout(t, 0, &t->pitch, &b);
    return t;
}
static DWORD FormatBpp(DWORD f);
static void PixelInfo(const XRes* r, DWORD level, DWORD* w, DWORD* h, DWORD* fmt);
static bool IsDxt(DWORD f) { return f == 0x0C || f == 0x0E || f == 0x0F; }

// Memory of a pixel container, from the Xbox-visible header only (works for foreign headers).
static uint8_t* ContainerMemory(const XRes* r)
{
    DWORD d = r->Data;
    // A physical address (real XDK Register) maps to the contiguous window at 0x80000000.
    if (d < CONTIG_SIZE && !MemReadable((void*)(uintptr_t)d, 1)) d |= CONTIG_BASE;
    return (uint8_t*)(uintptr_t)d;
}
static DWORD ContainerLevels(const XRes* r)
{
    if (IsOwn(r)) return r->levels ? r->levels : 1;
    DWORD n = (r->Format >> 16) & 0xF;
    return n ? n : 1;
}
// Pitch and byte size of one mip level, following the Xbox layout rules: linear containers
// (Size != 0) carry their pitch in Size; swizzled ones are tightly packed; DXT uses 4x4 blocks.
static void LevelLayout(const XRes* r, DWORD level, DWORD* pitch, DWORD* bytes)
{
    DWORD w, h, fmt;
    PixelInfo(r, level, &w, &h, &fmt);
    if (r->Size) {
        *pitch = (((r->Size >> 24) & 0xFF) + 1) * 64;
        *bytes = *pitch * h;
    } else if (IsDxt(fmt)) {
        DWORD block = fmt == 0x0C ? 8 : 16;
        DWORD bw = w > 4 ? w / 4 : 1, bh = h > 4 ? h / 4 : 1;
        *pitch = bw * block;
        *bytes = bw * bh * block;
    } else {
        *pitch = w * FormatBpp(fmt) / 8;
        *bytes = *pitch * h;
    }
    if (!*pitch) *pitch = 1;
}
static uint8_t* LevelBits(XRes* t, DWORD level, DWORD face, DWORD* pitch)
{
    DWORD levels = ContainerLevels(t), off = 0, p, b;
    if (face) {
        DWORD faceBytes = 0;
        for (DWORD l = 0; l < levels; l++) { LevelLayout(t, l, &p, &b); faceBytes += b; }
        off = face * ((faceBytes + 0x7F) & ~0x7Fu);    // cube faces are 128-byte aligned
    }
    for (DWORD l = 0; l < level && l < levels; l++) { LevelLayout(t, l, &p, &b); off += b; }
    LevelLayout(t, level, pitch, &b);
    return ContainerMemory(t) + off;
}

static DWORD __stdcall D3DBaseTexture_GetLevelCount(XRes* t) { return ContainerLevels(t); }

bool XTexDescribe(const void* res, XTexDesc* d)
{
    const XRes* r = (const XRes*)res;
    if (!r || !r->Format) return false;
    DWORD fmt;
    PixelInfo(r, 0, &d->width, &d->height, &fmt);
    d->format = fmt;
    d->mem = ContainerMemory(r);
    d->levels = ContainerLevels(r);
    d->pitch = r->Size ? ((((r->Size >> 24) & 0xFF) + 1) * 64) : 0;
    d->cube = (r->Format & 0x4) != 0;   // D3DFORMAT_CUBEMAP
    return true;
}
static XRes* __stdcall D3DCubeTexture_GetCubeMapSurface2(XRes* t, DWORD face, DWORD level)
{
    // The surface aliases the texture level (writes through it must land in the texture).
    DWORD w, h, fmt, pitch, bytes;
    PixelInfo(t, level, &w, &h, &fmt);
    LevelLayout(t, level, &pitch, &bytes);
    XRes* s = (XRes*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(XRes));
    AcquireSRWLockExclusive(&g_ownLock); g_ownRes.insert(s); ReleaseSRWLockExclusive(&g_ownLock);
    s->Common = T_SURF | 1;
    s->mem = LevelBits(t, level, face, &pitch);
    s->Data = (DWORD)(uintptr_t)s->mem;
    s->bytes = bytes; s->width = w; s->height = h; s->pitch = pitch; s->fmt = fmt; s->levels = 1; s->Parent = t;
    // keep context/format bits, 2D dimension, a single mip level
    s->Format = ((t->Format & 0xFF0F) | (2 << 4)) | (1 << 16);
    s->Size = t->Size ? (w - 1) | ((h - 1) << 12) | (t->Size & 0xFF000000) : 0;
    if (!s->Size) {   // swizzled: log2 dimensions of this level
        DWORD lu = 0, lv = 0;
        while ((1u << lu) < w) lu++;
        while ((1u << lv) < h) lv++;
        s->Format |= (lu << 20) | (lv << 24);
    }
    return s;
}
static XRes* __stdcall D3DTexture_GetSurfaceLevel2(XRes* t, DWORD level) { return D3DCubeTexture_GetCubeMapSurface2(t, 0, level); }

static LONG __stdcall D3DTexture_LockRect(XRes* t, DWORD level, DWORD* lr, void* rect, DWORD flags)
{
    DWORD pitch; uint8_t* bits = LevelBits(t, level, 0, &pitch);
    lr[0] = pitch; lr[1] = (DWORD)(uintptr_t)bits;
    return 0;
}
static LONG __stdcall D3DCubeTexture_LockRect(XRes* t, DWORD face, DWORD level, DWORD* lr, void* rect, DWORD flags)
{
    DWORD pitch; uint8_t* bits = LevelBits(t, level, face, &pitch);
    lr[0] = pitch; lr[1] = (DWORD)(uintptr_t)bits;
    return 0;
}
static LONG __stdcall D3DSurface_LockRect(XRes* s, DWORD* lr, void* rect, DWORD flags)
{
    if (IsOwn(s)) { lr[0] = s->pitch ? s->pitch : 4; lr[1] = (DWORD)(uintptr_t)s->mem; return 0; }
    DWORD pitch, bytes; LevelLayout(s, 0, &pitch, &bytes);
    lr[0] = pitch; lr[1] = (DWORD)(uintptr_t)ContainerMemory(s);
    return 0;
}
// Bits per pixel of an Xbox D3DFORMAT code (bits 8-15 of D3DPixelContainer::Format).
static DWORD FormatBpp(DWORD f)
{
    switch (f) {
    case 0x0C: return 4;                                   // DXT1
    case 0x0E: case 0x0F: return 8;                        // DXT3, DXT5
    case 0x00: case 0x01: case 0x0B: case 0x13: case 0x19: case 0x1A: case 0x1B: return 8;   // L8, AL8, P8, A8...
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x10: case 0x11: case 0x1C: case 0x1D:
    case 0x27: case 0x28: case 0x2C: case 0x2D: case 0x30: case 0x31: case 0x24: case 0x25: return 16;
    default: return 32;
    }
}

// Decode width/height/format of any Xbox pixel container (ours or loaded from an XPR/WAD file).
static void PixelInfo(const XRes* r, DWORD level, DWORD* w, DWORD* h, DWORD* fmt)
{
    *fmt = (r->Format >> 8) & 0xFF;
    if (r->Size) { *w = (r->Size & 0xFFF) + 1; *h = ((r->Size >> 12) & 0xFFF) + 1; }
    else { *w = 1u << ((r->Format >> 20) & 0xF); *h = 1u << ((r->Format >> 24) & 0xF); }
    *w >>= level; *h >>= level;
    if (!*w) *w = 1; if (!*h) *h = 1;
}

static void FillSurfaceDesc(const XRes* r, DWORD level, DWORD* d)
{
    DWORD w, h, fmt;
    PixelInfo(r, level, &w, &h, &fmt);
    // D3DSURFACE_DESC: Format, Type, Usage, Size, MultiSampleType, Width, Height
    d[0] = fmt; d[1] = 1 /* D3DRTYPE_SURFACE */; d[2] = 0; d[3] = w * h * FormatBpp(fmt) / 8; d[4] = 0; d[5] = w; d[6] = h;
}

static LONG __stdcall D3DSurface_GetDesc(XRes* s, DWORD* d) { FillSurfaceDesc(s, 0, d); return 0; }
static void __stdcall Get2DSurfaceDesc(XRes* pc, DWORD level, DWORD* d) { FillSurfaceDesc(pc, level, d); }

// ------------------------------------------------------------------ device getters / setters
// Get* hand out a new reference, like the XDK (the title releases it afterwards).
static XRes* __stdcall D3DDevice_GetBackBuffer2(LONG index) { D3DResource_AddRef(g_backBuffer); return g_backBuffer; }
static XRes* __stdcall D3DDevice_GetRenderTarget2() { D3DResource_AddRef(g_renderTarget); return g_renderTarget; }
static XRes* __stdcall D3DDevice_GetDepthStencilSurface2() { D3DResource_AddRef(g_zTarget); return g_zTarget; }
static LONG __stdcall D3DDevice_SetRenderTarget(XRes* rt, XRes* z)
{
    if (rt) g_renderTarget = rt;
    g_zTarget = z;
    RenderNotifyTarget(g_renderTarget == g_backBuffer);
    if (GfxActive()) RenderSetRenderTarget(g_renderTarget, z, g_renderTarget == g_backBuffer);
    // like the Xbox runtime, a new render target resets the viewport to the whole surface
    if (rt) {
        XTexDesc vd;
        if (XTexDescribe(g_renderTarget, &vd)) {
            DWORD vp[6] = { 0, 0, vd.width, vd.height, 0, 0x3F800000 };
            memcpy(g_viewport, vp, 24);
            RenderSetViewport(vp);
        }
    }
    static std::unordered_set<uint64_t> seenPairs;   // log each (color, depth) memory pair once
    XTexDesc cd0 = {}, zd0 = {};
    if (rt) XTexDescribe(rt, &cd0);
    if (z) XTexDescribe(z, &zd0);
    if (rt && seenPairs.insert(((uint64_t)(uintptr_t)cd0.mem << 32) | (uint32_t)(uintptr_t)zd0.mem).second && seenPairs.size() < 200) {
        XTexDesc d; XTexDescribe(rt, &d);
        XTexDesc zd = {}; if (z) XTexDescribe(z, &zd);
        Log("SetRenderTarget %p (%s) %lux%lu fmt %02lx data %p  depth %p %lux%lu fmt %02lx data %p", rt, rt == g_backBuffer ? "back buffer" : "offscreen", d.width, d.height, d.format, d.mem, z, zd.width, zd.height, zd.format, zd.mem);
    }
    return 0;
}
static LONG __stdcall D3DDevice_SetRenderTargetFast(XRes* rt, XRes* z, DWORD flags) { return D3DDevice_SetRenderTarget(rt, z); }
static LONG __stdcall D3DDevice_SetTransform(DWORD state, const float* m) { if (state < 512) memcpy(g_transforms[state], m, 64); RenderSetTransform(state, m); return 0; }
static LONG __stdcall D3DDevice_GetTransform(DWORD state, float* m) { memcpy(m, g_transforms[state < 512 ? state : 0], 64); return 0; }
static LONG __stdcall D3DDevice_SetViewport(const DWORD* v) { memcpy(g_viewport, v, 24); RenderSetViewport(v); return 0; }
static LONG __stdcall D3DDevice_GetViewport(DWORD* v) { memcpy(v, g_viewport, 24); return 0; }
static LONG __stdcall D3DDevice_SetTexture(DWORD stage, void* t)
{
    if (stage < 4) g_textures[stage] = t;
    RenderSetTexture(stage, t);
    return 0;
}
// SwitchTexture(Method, Data, Format): fast path that only changes address/format of a stage's texture.
// Method = NV097_SET_TEXTURE_OFFSET(stage) = 0x1B00 + stage * 0x40.
static XRes g_switchTex[4];
static LONG __fastcall D3DDevice_SwitchTexture(DWORD method, DWORD data, DWORD format)
{
    DWORD stage = (((method & 0x1FFC) - 0x1B00) / 0x40) & 3;
    XRes& t = g_switchTex[stage];
    const XRes* prev = (const XRes*)g_textures[stage];
    t.Common = T_TEX | 1; t.Data = data; t.Format = format;
    t.Size = prev && prev != &t ? prev->Size : 0;
    g_textures[stage] = &t;
    RenderSetTexture(stage, &t);
    return 0;
}
static LONG __fastcall D3DDevice_SetRenderState_Simple(DWORD method, DWORD value) { RenderSetRenderStateSimple(method, value); return 0; }
// complex render states: the original setters keep D3D__RenderState current; ours must too
template <int I> static LONG __stdcall SetComplexRS(DWORD v) { RenderSetRenderState(I, v); return 0; }
static void* __stdcall D3DDevice_GetTexture2(DWORD stage) { void* t = stage < 4 ? g_textures[stage] : nullptr; D3DResource_AddRef((XRes*)t); return t; }
static LONG __stdcall D3DDevice_SetStreamSource(DWORD n, void* vb, DWORD stride) { if (n < 16) { g_streams[n] = vb; g_strides[n] = stride; } return 0; }
static void* __stdcall D3DDevice_GetStreamSource2(DWORD n, DWORD* stride) { if (stride) *stride = n < 16 ? g_strides[n] : 0; void* v = n < 16 ? g_streams[n] : nullptr; D3DResource_AddRef((XRes*)v); return v; }
static LONG __stdcall D3DDevice_CreateVertexShader(const DWORD* decl, const DWORD* func, DWORD* h, DWORD usage)
{
    *h = RenderCreateVertexShader(decl, func);   // programmable shader handles have bit 0 set
    return 0;
}
static LONG __stdcall D3DDevice_GetVertexShader(DWORD* h) { *h = g_vertexShader; return 0; }
static LONG __stdcall D3DDevice_SetVertexShader(DWORD h) { g_vertexShader = h; RenderNotifyVertexShader(h); return 0; }
static LONG __stdcall D3DDevice_LoadVertexShaderProgram(const DWORD* func, DWORD address) { RenderLoadProgram(func, address); return 0; }
static LONG __stdcall D3DDevice_LoadVertexShader(DWORD handle, DWORD address) { RenderLoadShaderProgram(handle, address); return 0; }
static LONG __stdcall D3DDevice_SelectVertexShaderDirect(const DWORD* vaf, DWORD address) { g_vertexShader = RenderSelectDirect(vaf, address); RenderNotifyVertexShader(g_vertexShader); return 0; }
static LONG __stdcall D3DDevice_SelectVertexShader(DWORD handle, DWORD address) { g_vertexShader = RenderSelect(handle, address); RenderNotifyVertexShader(g_vertexShader); return 0; }
static LONG __stdcall D3DDevice_GetVertexShaderConstant(LONG reg, float* data, DWORD count) { RenderGetVertexShaderConstant(reg + 96, data, count); return 0; }
// constant setters: the register is already the hardware index (0..191) in the fast/fastcall variants
static LONG __fastcall SetVSConst1(LONG reg, const float* data) { RenderSetVertexShaderConstant(reg, data, 1); return 0; }
static LONG __fastcall SetVSConst4(LONG reg, const float* data) { RenderSetVertexShaderConstant(reg, data, 4); return 0; }
// NotInline(Fast): the count is in DWORDS (the original copies `count` dwords, 16 per NV2A method header)
static LONG __fastcall SetVSConstN(LONG reg, const float* data, DWORD dwords) { RenderSetVertexShaderConstant(reg, data, dwords / 4); return 0; }
static void GatherStreams(const uint8_t** mem, DWORD* strides)
{
    for (int i = 0; i < 16; i++) {
        const XRes* vb = (const XRes*)g_streams[i];
        mem[i] = vb ? (IsOwn(vb) ? vb->mem : ContainerMemory(vb)) : nullptr;
        strides[i] = g_strides[i];
    }
}
// Pixel shader handles point to a private copy of the D3DPIXELSHADERDEF (60 dwords).
static LONG __stdcall D3DDevice_CreatePixelShader(const DWORD* def, DWORD* h)
{
    DWORD* copy = (DWORD*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 64 * 4);
    if (def && MemReadable(def, 60 * 4)) memcpy(copy, def, 60 * 4);
    *h = (DWORD)(uintptr_t)copy;
    return 0;
}
static LONG __stdcall D3DDevice_SetPixelShaderProgram(const DWORD* def) { RenderSetPixelShaderDef(def); return 0; }
static LONG __stdcall D3DDevice_SetPixelShaderConstant(DWORD reg, const float* data, DWORD count) { RenderSetPixelShaderConstant(reg, data, count); return 0; }
static LONG __stdcall D3DDevice_SetTextureState_TexCoordIndex(DWORD stage, DWORD v) { RenderSetTextureStageState(stage, 28, v); return 0; }
static LONG __stdcall D3DDevice_SetTextureState_BumpEnv(DWORD stage, DWORD type, DWORD v) { RenderSetTextureStageState(stage, type, v); return 0; }
static LONG __stdcall D3DDevice_SetTextureState_BorderColor(DWORD stage, DWORD v) { RenderSetTextureStageState(stage, 29, v); return 0; }
static LONG __stdcall D3DDevice_SetTextureState_ColorKeyColor(DWORD stage, DWORD v) { RenderSetTextureStageState(stage, 30, v); return 0; }
// XDK 5558: GetPixelShader(DWORD* pHandle) - the original ends in RET 4. XbSymbolDatabase lists a
// later two-argument signature (Name, pHandle); using it unbalanced the guest stack.
static LONG __stdcall D3DDevice_GetPixelShader(DWORD* h) { if (h) *h = g_pixelShader; return 0; }
static LONG __stdcall D3DDevice_SetPixelShader(DWORD h) { g_pixelShader = h; RenderSetPixelShaderDef(h ? (const DWORD*)(uintptr_t)h : nullptr); return 0; }
static LONG __stdcall D3DDevice_GetVisibilityTestResult(DWORD idx, DWORD* result, void* ts) { if (result) *result = 0x10000; return 0; }
static DWORD* __stdcall D3DDevice_BeginPush_4(DWORD count)
{
    StatCall("BeginPush");
    if (count + 16 > g_push.size()) g_push.resize(count + 16);
    return g_push.data();   // stage 3: decode these NV2A methods
}

// ------------------------------------------------------------------ no-ops (state, drawing)
static LONG __stdcall Nop0() { return 0; }
static LONG __stdcall Nop1(DWORD) { return 0; }
static LONG __stdcall Nop2(DWORD, DWORD) { return 0; }
static LONG __stdcall Nop3(DWORD, DWORD, DWORD) { return 0; }
static LONG __stdcall Nop4(DWORD, DWORD, DWORD, DWORD) { return 0; }
static LONG __stdcall Nop5(DWORD, DWORD, DWORD, DWORD, DWORD) { return 0; }
// pSourceSurface, pSourceRectsArray, cRects, pDestinationSurface, pDestPointsArray
static LONG __stdcall D3DDevice_CopyRects(XRes* src, const LONG* rects, DWORD n, XRes* dst, const LONG* points) { if (GfxActive()) RenderCopyRects(src, rects, n, dst, points); return 0; }
static LONG __stdcall Nop6(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD) { return 0; }
static LONG __fastcall FastNop(DWORD, DWORD) { return 0; }
static LONG __fastcall FastNop1(DWORD, DWORD, DWORD) { return 0; }
static LONG __fastcall FastNop1b(DWORD, DWORD, DWORD) { return 0; }

static ULONG __stdcall RefOne(void*) { return 1; }
void D3DRegister()
{
#define R(n) HookImplement(#n, (void*)&n)
    R(D3D_SetPushBufferSize); R(Direct3D_CreateDevice); R(D3DDevice_Reset); R(D3DDevice_Release);
    R(D3DDevice_GetDeviceCaps); R(D3DDevice_GetDisplayMode);
    R(D3DDevice_GetCreationParameters); R(D3DDevice_Swap);
    R(D3DResource_AddRef); R(D3DResource_Release); R(D3DResource_Register); R(D3DResource_BlockUntilNotBusy);
    R(D3D_AllocContiguousMemory); R(D3DDevice_CreateVertexBuffer2); R(D3DDevice_CreateIndexBuffer2); R(D3DVertexBuffer_Lock2);
    R(D3DDevice_CreateTexture2); R(D3DBaseTexture_GetLevelCount); R(D3DTexture_GetSurfaceLevel2); R(D3DCubeTexture_GetCubeMapSurface2);
    R(D3DTexture_LockRect); R(D3DCubeTexture_LockRect); R(D3DSurface_LockRect); R(D3DSurface_GetDesc); R(Get2DSurfaceDesc);
    R(D3DDevice_GetBackBuffer2); R(D3DDevice_GetRenderTarget2); R(D3DDevice_GetDepthStencilSurface2);
    R(D3DDevice_SetRenderTarget); R(D3DDevice_SetRenderTargetFast); R(D3DDevice_SetTransform); R(D3DDevice_GetTransform); R(D3DDevice_EnableOverlay); R(D3DDevice_UpdateOverlay); R(D3DDevice_GetOverlayUpdateStatus);
    R(D3DDevice_SetViewport); R(D3DDevice_GetViewport); R(D3DDevice_SetTexture); R(D3DDevice_GetTexture2);
    R(D3DDevice_SetStreamSource); R(D3DDevice_GetStreamSource2); R(D3DDevice_CreateVertexShader); R(D3DDevice_GetVertexShader);
    R(D3DDevice_SetVertexShader); R(D3DDevice_GetVertexShaderConstant); R(D3DDevice_CreatePixelShader); R(D3DDevice_GetPixelShader);
    R(D3DDevice_SetPixelShader); R(D3DDevice_GetVisibilityTestResult); R(D3DDevice_BeginPush_4);
#undef R
    for (const char* n : { "DSound_CRefCount_AddRef", "DSound_CRefCount_Release" }) HookImplement(n, (void*)&RefOne);
    // fastcall state setters
    for (const char* n : { "D3DDevice_SetRenderState_Simple" })
        HookImplement(n, (void*)&FastNop);
    for (const char* n : { "D3DDevice_SetVertexShaderConstantNotInlineFast", "D3DDevice_SetVertexShaderConstantNotInline" })
        HookImplement(n, (void*)&FastNop1);
    HookImplement("D3DDevice_SwitchTexture", (void*)&D3DDevice_SwitchTexture);
    // stdcall no-ops by argument count
    for (const char* n : { "D3DDevice_BeginVisibilityTest", "D3DDevice_End", "DirectSoundUseFullHRTF" }) HookImplement(n, (void*)&Nop0);
    for (const char* n : { "D3DDevice_EndVisibilityTest", "D3DDevice_EndPush", "D3DDevice_SetShaderConstantMode", "D3DDevice_DeleteVertexShader",
                           "D3DDevice_DeletePixelShader", "D3DDevice_SetPixelShaderProgram", "D3DDevice_Begin" })
        HookImplement(n, (void*)&Nop1);
    for (const char* n : { "D3DDevice_GetTile", "D3DDevice_SetTile", "D3DDevice_SetScreenSpaceOffset",
                           "D3DDevice_SetVertexDataColor", "D3DDevice_SetTextureState_TexCoordIndex",
                           "D3DDevice_SetTextureState_BorderColor", "D3DDevice_SetTextureState_ColorKeyColor" })
        HookImplement(n, (void*)&Nop2);
    for (const char* n : { "D3DDevice_SetScissors", "D3DDevice_SetPixelShaderConstant", "D3DDevice_DrawVertices", "D3DDevice_DrawIndexedVertices",
                           "D3DDevice_SetVertexData2f", "D3DDevice_SetTextureState_BumpEnv" })
        HookImplement(n, (void*)&Nop3);
    HookImplement("D3DDevice_DrawVerticesUP", (void*)&Nop4);
    HookImplement("D3DDevice_CopyRects", (void*)&D3DDevice_CopyRects);
    for (const char* n : { "D3DDevice_DrawIndexedVerticesUP", "D3DDevice_SetVertexData4f" }) HookImplement(n, (void*)&Nop5);
    HookImplement("D3DDevice_Clear", (void*)&D3DDevice_Clear);
    // draw entry points (registered last: they override the no-op lists above)
#define R(n) HookImplement(#n, (void*)&n)
    R(D3DDevice_DrawVertices); R(D3DDevice_DrawIndexedVertices); R(D3DDevice_DrawVerticesUP); R(D3DDevice_DrawIndexedVerticesUP);
    R(D3DDevice_Begin); R(D3DDevice_EndPush);
#undef R
    // complex render states (index in D3D__RenderState, XDK 5558)
#define CRS(n, i) HookImplement("D3DDevice_SetRenderState_" #n, (void*)&SetComplexRS<i>)
    CRS(PSTextureModes, 136); CRS(VertexBlend, 137); CRS(FogColor, 138); CRS(FillMode, 139); CRS(BackFillMode, 140);
    CRS(TwoSidedLighting, 141); CRS(NormalizeNormals, 142); CRS(ZEnable, 143); CRS(StencilEnable, 144); CRS(StencilFail, 145);
    CRS(FrontFace, 146); CRS(CullMode, 147); CRS(TextureFactor, 148); CRS(ZBias, 149); CRS(LogicOp, 150); CRS(EdgeAntiAlias, 151);
    CRS(MultiSampleAntiAlias, 152); CRS(MultiSampleMask, 153); CRS(MultiSampleMode, 154); CRS(MultiSampleRenderTargetMode, 155);
    CRS(ShadowFunc, 156); CRS(LineWidth, 157); CRS(SampleAlpha, 158); CRS(Dxt1NoiseEnable, 159); CRS(YuvEnable, 160);
    CRS(OcclusionCullEnable, 161); CRS(StencilCullEnable, 162); CRS(RopZCmpAlwaysRead, 163); CRS(RopZRead, 164); CRS(DoNotCullUncompressed, 165);
#undef CRS
    HookImplement("D3DDevice_SetRenderState_Simple", (void*)&D3DDevice_SetRenderState_Simple);
    HookImplement("D3DDevice_SetVertexShaderConstant1", (void*)&SetVSConst1);
    HookImplement("D3DDevice_SetVertexShaderConstant1Fast", (void*)&SetVSConst1);
    HookImplement("D3DDevice_SetVertexShaderConstant4", (void*)&SetVSConst4);
    HookImplement("D3DDevice_SetVertexShaderConstantNotInline", (void*)&SetVSConstN);
    HookImplement("D3DDevice_SetVertexShaderConstantNotInlineFast", (void*)&SetVSConstN);
    // SetIndices runs natively: it stores pIndexBuffer->Data in the (unnamed) D3D__IndexData global that the
    // title's inline DrawIndexedPrimitive adds StartIndex to, plus the buffer / BaseVertexIndex in the device.
    HookKeepNative("D3DDevice_SetIndices");
    HookImplement("D3DDevice_LoadVertexShaderProgram", (void*)&D3DDevice_LoadVertexShaderProgram);
    HookImplement("D3DDevice_LoadVertexShader", (void*)&D3DDevice_LoadVertexShader);
    HookImplement("D3DDevice_SelectVertexShaderDirect", (void*)&D3DDevice_SelectVertexShaderDirect);
    HookImplement("D3DDevice_SelectVertexShader", (void*)&D3DDevice_SelectVertexShader);
    HookImplement("D3DDevice_SetPixelShaderProgram", (void*)&D3DDevice_SetPixelShaderProgram);
    HookImplement("D3DDevice_SetPixelShaderConstant", (void*)&D3DDevice_SetPixelShaderConstant);
    HookImplement("D3DDevice_SetTextureState_TexCoordIndex", (void*)&D3DDevice_SetTextureState_TexCoordIndex);
    HookImplement("D3DDevice_SetTextureState_BumpEnv", (void*)&D3DDevice_SetTextureState_BumpEnv);
    HookImplement("D3DDevice_SetTextureState_BorderColor", (void*)&D3DDevice_SetTextureState_BorderColor);
    HookImplement("D3DDevice_SetTextureState_ColorKeyColor", (void*)&D3DDevice_SetTextureState_ColorKeyColor);
}
