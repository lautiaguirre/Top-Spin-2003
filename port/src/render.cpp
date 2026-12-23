// Stage 3 renderer: translates Xbox D3D8 state and draws into Direct3D 11.
//  - textures: Xbox pixel containers (swizzled / linear / DXT) -> cached D3D11 textures
//  - render states: read from the title's own D3D__RenderState table (the XDK keeps it current;
//    simple states arrive through D3DDevice_SetRenderState_Simple as NV2A methods and are stored there too)
//  - draws: FVF vertices are converted on the CPU to one generic layout. Pre-transformed (XYZRHW)
//    geometry works now; programmable vertex shaders (NV2A microcode) come next.
#include "xgfx.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <vector>
#include <unordered_map>
#include <map>
#include <algorithm>
#include <mutex>
#include <stdio.h>

uint32_t XdkVariable(const char* name);
static uint64_t Fnv64(uint64_t h, uint64_t v) { for (int i = 0; i < 8; i++) { h ^= (v >> (i * 8)) & 0xFF; h *= 1099511628211ull; } return h; }

// Shader bytecode cache on disk (<exe folder>\shadercache\<hash>.cso): translated Xbox shaders are compiled once,
// later runs load them without the compile hitches. Key = HLSL source + entry + target + flags.
static HRESULT CachedCompile(const char* src, size_t size, const char* name, const D3D_SHADER_MACRO* defs, ID3DInclude* inc,
                             const char* entry, const char* target, UINT flags, UINT flags2, ID3DBlob** code, ID3DBlob** err)
{
    static const bool off = getenv("TOPSPIN_NOSHADERCACHE") != nullptr;
    uint64_t h = 14695981039346656037ull;
    auto mix = [&h](const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
    mix("v1", 2); mix(src, size); mix(entry, strlen(entry)); mix(target, strlen(target)); mix(&flags, 4);
    static std::string dir = g_rootDir + "\\shadercache";
    char path[MAX_PATH]; sprintf(path, "%s\\%016llx.cso", dir.c_str(), h);
    // The whole cache is read into memory on first use (during loading), so a shader first needed in the middle of a
    // match costs no file open: antivirus scans of each open caused small hitches.
    static std::mutex lock;
    static std::unordered_map<uint64_t, std::vector<uint8_t>> mem;
    static bool loaded;
    if (!off) {
        std::lock_guard<std::mutex> g(lock);
        if (!loaded) {
            loaded = true;
            WIN32_FIND_DATAA fd; HANDLE fh = FindFirstFileA((dir + "\\*.cso").c_str(), &fd);
            if (fh != INVALID_HANDLE_VALUE) {
                do {
                    unsigned long long k;
                    if (sscanf(fd.cFileName, "%16llx.cso", &k) != 1 || !fd.nFileSizeLow || fd.nFileSizeHigh) continue;
                    if (FILE* f = fopen((dir + "\\" + fd.cFileName).c_str(), "rb")) {
                        std::vector<uint8_t> b(fd.nFileSizeLow);
                        if (fread(b.data(), 1, b.size(), f) == b.size()) mem[k] = std::move(b);
                        fclose(f);
                    }
                } while (FindNextFileA(fh, &fd));
                FindClose(fh);
            }
            Log("render: shader cache: %u shaders preloaded", (unsigned)mem.size());
        }
        auto it = mem.find(h);
        if (it != mem.end() && SUCCEEDED(D3DCreateBlob(it->second.size(), code))) {
            memcpy((*code)->GetBufferPointer(), it->second.data(), it->second.size());
            if (err) *err = nullptr;
            return S_OK;
        }
    }
    HRESULT hr = D3DCompile(src, size, name, defs, inc, entry, target, flags, flags2, code, err);
    if (SUCCEEDED(hr) && !off) {
        CreateDirectoryA(dir.c_str(), nullptr);
        char tmp[MAX_PATH]; sprintf(tmp, "%s.%lu.tmp", path, GetCurrentThreadId());
        if (FILE* f = fopen(tmp, "wb")) {
            fwrite((*code)->GetBufferPointer(), 1, (*code)->GetBufferSize(), f); fclose(f);
            if (!MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) DeleteFileA(tmp);
        }
        std::lock_guard<std::mutex> g(lock);
        const uint8_t* p = (const uint8_t*)(*code)->GetBufferPointer();
        mem[h].assign(p, p + (*code)->GetBufferSize());
    }
    return hr;
}

// TOPSPIN_PROFILE=1: time spent per category, logged every 120 frames
static bool g_profile = getenv("TOPSPIN_PROFILE") != nullptr;
static double g_profT[8]; static const char* g_profName[8] = { "draw-total", "convert", "compile", "texture", "present", "frame", "", "" };
static double Now() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart * 1000.0 / f.QuadPart; }
struct ProfScope { int i; double t; ProfScope(int k) : i(k), t(g_profile ? Now() : 0) {} ~ProfScope() { if (g_profile) g_profT[i] += Now() - t; } };
void RenderProfile(int cat, double ms) { if (g_profile) g_profT[cat] += ms; }

static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static DWORD* g_rs;                 // title's D3D__RenderState table
static DWORD  g_rsLocal[256];       // fallback when the symbol is missing

// ------------------------------------------------------------------ render state indices (XDK 5558)
// Verified against the D3DRS_* variables of the symbol table (FogEnable = 92, CullMode = 147, ...).
enum {
    RS_ZFUNC = 57, RS_ALPHAFUNC = 58, RS_ALPHABLENDENABLE = 59, RS_ALPHATESTENABLE = 60, RS_ALPHAREF = 61,
    RS_SRCBLEND = 62, RS_DESTBLEND = 63, RS_ZWRITEENABLE = 64, RS_DITHERENABLE = 65, RS_SHADEMODE = 66,
    RS_COLORWRITEENABLE = 67, RS_STENCILZFAIL = 68, RS_STENCILPASS = 69, RS_STENCILFUNC = 70, RS_STENCILREF = 71,
    RS_STENCILMASK = 72, RS_STENCILWRITEMASK = 73, RS_BLENDOP = 74, RS_BLENDCOLOR = 75,
    RS_FOGENABLE = 92,
    RS_ZENABLE = 143, RS_STENCILENABLE = 144, RS_STENCILFAIL = 145, RS_FRONTFACE = 146, RS_CULLMODE = 147, RS_ZBIAS = 149, RS_SHADOWFUNC = 156,
    RS_TEXTUREFACTOR = 148,
};
static DWORD* Table()
{
    if (!g_rs) { uint32_t a = XdkVariable("D3D_g_RenderState"); g_rs = a ? (DWORD*)(uintptr_t)a : g_rsLocal; }
    return g_rs;
}
static DWORD RS(int i) { return Table()[i]; }

// NV2A (Kelvin) method -> render state, for D3DDevice_SetRenderState_Simple
static int SimpleMethodToState(DWORD method)
{
    switch (method) {
    case 0x300: return RS_ALPHATESTENABLE;  case 0x304: return RS_ALPHABLENDENABLE; case 0x310: return RS_DITHERENABLE;
    case 0x33C: return RS_ALPHAFUNC;        case 0x340: return RS_ALPHAREF;         case 0x344: return RS_SRCBLEND;
    case 0x348: return RS_DESTBLEND;        case 0x34C: return RS_BLENDCOLOR;       case 0x350: return RS_BLENDOP;
    case 0x354: return RS_ZFUNC;            case 0x358: return RS_COLORWRITEENABLE; case 0x35C: return RS_ZWRITEENABLE;
    case 0x360: return RS_STENCILWRITEMASK; case 0x364: return RS_STENCILFUNC;      case 0x368: return RS_STENCILREF;
    case 0x36C: return RS_STENCILMASK;      case 0x374: return RS_STENCILZFAIL;     case 0x378: return RS_STENCILPASS;
    case 0x37C: return RS_SHADEMODE;
    }
    return -1;
}

void RenderSetRenderStateSimple(DWORD encoded, DWORD value)
{
    DWORD method = encoded & 0x1FFC;
    int idx = SimpleMethodToState(method);
    if (idx >= 0) { Table()[idx] = value; return; }
    static std::map<DWORD, bool> seen;
    if (!seen[method]) { seen[method] = true; Log("render: SetRenderState_Simple method %04lx = %08lx (unmapped)", method, value); }
}
void RenderSetRenderState(DWORD index, DWORD value) { if (index < 256) Table()[index] = value; }
DWORD RenderPresentInterval() { return Table()[127]; }   // D3DRS_PRESENTATIONINTERVAL (deferred, XDK 5558)

// Xbox D3D defaults, normally written by the original Direct3D_CreateDevice (which we replace).
void RenderDefaultStates()
{
    DWORD* t = Table();
    t[RS_ZFUNC] = 0x203;            // LESSEQUAL
    t[RS_ALPHAFUNC] = 0x207;        // ALWAYS
    t[RS_ALPHABLENDENABLE] = 0; t[RS_ALPHATESTENABLE] = 0; t[RS_ALPHAREF] = 0;
    t[RS_SRCBLEND] = 1; t[RS_DESTBLEND] = 0;   // ONE, ZERO
    t[RS_ZWRITEENABLE] = 1; t[RS_DITHERENABLE] = 0;
    t[RS_SHADEMODE] = 0x1D01;       // GOURAUD
    t[RS_COLORWRITEENABLE] = 0x01010101;
    t[RS_STENCILZFAIL] = 0x1E00; t[RS_STENCILPASS] = 0x1E00; t[RS_STENCILFUNC] = 0x207;
    t[RS_STENCILREF] = 0; t[RS_STENCILMASK] = 0xFF; t[RS_STENCILWRITEMASK] = 0xFF;
    t[RS_BLENDOP] = 0x8006; t[RS_BLENDCOLOR] = 0;
    t[102] = 1;                     // LIGHTING
    t[139] = 0x1B02; t[140] = 0x1B02;   // FILLMODE, BACKFILLMODE: SOLID
    t[RS_ZENABLE] = 1; t[RS_STENCILENABLE] = 0; t[RS_STENCILFAIL] = 0x1E00;
    t[RS_FRONTFACE] = 0x900; t[RS_CULLMODE] = 0x901;   // CW front, cull CCW
    t[RS_TEXTUREFACTOR] = 0xFFFFFFFF;
    t[153] = 0xFFFFFFFF;            // MULTISAMPLEMASK
    t[157] = 0x3F800000;            // LINEWIDTH 1.0
    void RenderDefaultTextureStates();
    RenderDefaultTextureStates();
}

// ------------------------------------------------------------------ shaders
static const char* kShader = R"(
cbuffer CB : register(b0) {
    float4 screen;      // 2/width, 2/height
    float4 alphaTest;   // x: enabled, y: ref (0..1), z: func (0..7 = never..always)
    float4 texOn;       // x: texture 0 bound, zw: uv scale (linear Xbox textures use texel coordinates)
};
struct VSIn  { float4 pos : POSITION; float4 col : COLOR0; float4 spec : COLOR1; float4 uv0 : TEXCOORD0; float4 uv1 : TEXCOORD1; float4 uv2 : TEXCOORD2; float4 uv3 : TEXCOORD3; };
struct PSIn  { float4 pos : SV_Position; float4 d0 : COLOR0; float4 d1 : COLOR1; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; float fog : FOG; };
Texture2D tex0 : register(t0);
SamplerState smp0 : register(s0);
PSIn vs_rhw(VSIn i) {
    PSIn o;
    // RHW only drives perspective correction on the NV2A; titles pass FLT_MAX or 0 for flat 2D quads (1/RHW
    // would be a denormal w = 0 and the quad would be clipped away)
    float w = (i.pos.w > 1e-6 && i.pos.w < 1e6) ? 1.0 / i.pos.w : 1.0;
    float2 ndc = float2(i.pos.x * screen.x - 1.0, 1.0 - i.pos.y * screen.y);
    o.pos = float4(ndc * w, saturate(i.pos.z) * w, w);
    o.d0 = i.col; o.d1 = i.spec; o.t0 = i.uv0; o.t1 = i.uv1; o.t2 = i.uv2; o.t3 = i.uv3; o.fog = 1;
    return o;
}
bool Cmp(float a, float b, int f) {
    if (f == 0) return false; if (f == 1) return a < b; if (f == 2) return a == b; if (f == 3) return a <= b;
    if (f == 4) return a > b; if (f == 5) return a != b; if (f == 6) return a >= b; return true;
}
// D3DDevice_CopyRects on the GPU: a quad over the destination rect sampling the source rect
cbuffer CopyCB : register(b2) { float4 copyUv; float4 copyFlags; };   // uv origin.xy + size.zw; x: force alpha 1
struct CopyOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
CopyOut vs_copy(uint id : SV_VertexID) {
    CopyOut o; float2 c = float2(id & 1, id >> 1);
    o.pos = float4(c.x * 2 - 1, 1 - c.y * 2, 0, 1); o.uv = copyUv.xy + c * copyUv.zw; return o;
}
float4 ps_copy(CopyOut i) : SV_Target {
    float4 c = tex0.Sample(smp0, i.uv);
    if (copyFlags.x > 0) c.a = 1;
    return c;
}
// Clear of a sub-rectangle (Xbox Clear only touches the viewport / the given rects): colour in copyUv, depth in copyFlags.y
struct ClearOut { float4 c : SV_Target; float d : SV_Depth; };
ClearOut ps_clear(CopyOut i) { ClearOut o; o.c = copyUv; o.d = copyFlags.y; return o; }
float4 ps_main(PSIn i) : SV_Target {
    float4 c = i.d0;
    if (texOn.x > 0) c *= tex0.Sample(smp0, i.t0.xy * texOn.zw);
    if (alphaTest.x > 0 && !Cmp(c.a, alphaTest.y, (int)alphaTest.z)) discard;
    return c;
}
)";
struct CBData { float screen[4]; float alphaTest[4]; float texOn[4]; };
static ID3D11VertexShader* g_vsRhw;
static ID3D11PixelShader*  g_ps;
static ID3D11InputLayout*  g_layout;
static ID3D11Buffer *g_cb, *g_vb, *g_ib;
static UINT g_vbSize, g_ibSize;
static ID3D11SamplerState* g_sampler;
static ID3D11VertexShader* g_vsCopy;
static ID3D11PixelShader*  g_psCopy;
static ID3D11PixelShader* g_psClear;
static ID3D11Buffer*       g_copyCB;
static ID3D11SamplerState* g_copySampler;

// texture coordinates keep all their components (DOTPRODUCT / DOT_ST address with texcoord.xyz: power-shot refraction)
struct Vtx { float pos[4]; float col[4]; float spec[4]; float uv0[4]; float uv1[4]; float uv2[4]; float uv3[4]; };

static ID3DBlob* Compile(const char* entry, const char* target)
{
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = CachedCompile(kShader, strlen(kShader), "render", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) Log("render: shader %s failed: %s", entry, err ? (const char*)err->GetBufferPointer() : "?");
    if (err) err->Release();
    return code;
}

void RenderInit()
{
    g_dev = GfxDevice(); g_ctx = GfxContext();
    Log("render: render state table at %p", Table());

    ID3DBlob* vs = Compile("vs_rhw", "vs_5_0");
    ID3DBlob* ps = Compile("ps_main", "ps_5_0");
    if (!vs || !ps) return;
    g_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vsRhw);
    g_dev->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps);
    D3D11_INPUT_ELEMENT_DESC el[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 64, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 80, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 96, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_dev->CreateInputLayout(el, 7, vs->GetBufferPointer(), vs->GetBufferSize(), &g_layout);
    vs->Release(); ps->Release();

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = sizeof(CBData); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_dev->CreateBuffer(&bd, nullptr, &g_cb);

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &g_sampler);
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    g_dev->CreateSamplerState(&sd, &g_copySampler);

    if (ID3DBlob* b = Compile("vs_copy", "vs_5_0")) { g_dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_vsCopy); b->Release(); }
    if (ID3DBlob* b = Compile("ps_copy", "ps_5_0")) { g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_psCopy); b->Release(); }
    if (ID3DBlob* b = Compile("ps_clear", "ps_5_0")) { g_dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_psClear); b->Release(); }
    bd.ByteWidth = 32;
    g_dev->CreateBuffer(&bd, nullptr, &g_copyCB);
}

static void EnsureBuffer(ID3D11Buffer** b, UINT* size, UINT need, UINT bind)
{
    if (*b && *size >= need) return;
    if (*b) (*b)->Release();
    *size = need < 0x10000 ? 0x10000 : need * 2;
    D3D11_BUFFER_DESC d = {};
    d.ByteWidth = *size; d.Usage = D3D11_USAGE_DYNAMIC; d.BindFlags = bind; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_dev->CreateBuffer(&d, nullptr, b);
}

// Per-draw geometry goes into ring buffers mapped with NO_OVERWRITE (DISCARD only when the ring wraps), instead of
// a DISCARD of the whole buffer on every draw.
struct Ring { ID3D11Buffer* buf; UINT size, pos, bind; };
static Ring g_vring = { nullptr, 0, 0, D3D11_BIND_VERTEX_BUFFER }, g_iring = { nullptr, 0, 0, D3D11_BIND_INDEX_BUFFER };
static UINT RingUpload(Ring& r, const void* data, UINT bytes, UINT align)
{
    if (!r.buf || bytes > r.size) {
        if (r.buf) r.buf->Release();
        r.size = bytes * 2 > 0x400000 ? bytes * 2 : 0x400000;
        D3D11_BUFFER_DESC d = {};
        d.ByteWidth = r.size; d.Usage = D3D11_USAGE_DYNAMIC; d.BindFlags = r.bind; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        g_dev->CreateBuffer(&d, nullptr, &r.buf);
        r.pos = r.size;   // first map discards
    }
    UINT start = (r.pos + align - 1) / align * align;
    D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (start + bytes > r.size) { start = 0; mode = D3D11_MAP_WRITE_DISCARD; }
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(r.buf, 0, mode, 0, &m))) return 0;
    memcpy((uint8_t*)m.pData + start, data, bytes);
    g_ctx->Unmap(r.buf, 0);
    r.pos = start + bytes;
    return start;
}

// ------------------------------------------------------------------ textures
static int Bpp(DWORD f)
{
    switch (f) {
    case 0x00: case 0x01: case 0x0B: case 0x13: case 0x19: case 0x1B: case 0x1F: return 8;
    case 0x02: case 0x03: case 0x04: case 0x05: case 0x10: case 0x11: case 0x1A: case 0x1C: case 0x1D: case 0x20: case 0x28: case 0x24: case 0x25: return 16;
    default: return 32;
    }
}
static bool IsDxtFmt(DWORD f) { return f == 0x0C || f == 0x0E || f == 0x0F; }
static bool IsYuv(DWORD f) { return f == 0x24 || f == 0x25; }   // YUY2 / UYVY (video frames), always linear
// One row of packed 4:2:2 YUV (BT.601, video range) -> BGRA. YUY2 = Y0 U Y1 V, UYVY = U Y0 V Y1.
static void YuvRow(const uint8_t* src, uint32_t* dst, DWORD w, bool uyvy)
{
    auto clamp = [](int v) { return v < 0 ? 0 : v > 255 ? 255 : v; };
    for (DWORD x = 0; x + 1 < w + 1; x += 2) {
        int y0 = uyvy ? src[1] : src[0], u = uyvy ? src[0] : src[1], y1 = uyvy ? src[3] : src[2], v = uyvy ? src[2] : src[3];
        int d = u - 128, e = v - 128;
        for (int k = 0; k < 2 && x + k < w; k++) {
            int c = ((k ? y1 : y0) - 16) * 298;
            int r = clamp((c + 409 * e + 128) >> 8), g = clamp((c - 100 * d - 208 * e + 128) >> 8), b = clamp((c + 516 * d + 128) >> 8);
            dst[x + k] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
        src += 4;
    }
}
static bool IsLinear(DWORD f) { return f == 0x10 || f == 0x11 || f == 0x12 || f == 0x13 || (f >= 0x1B && f <= 0x20) || f == 0x24 || f == 0x25 || f == 0x2E || f == 0x30; }

// Xbox swizzle: bits of x and y interleaved (Morton order) up to the smaller dimension.
static void SwizzleMasks(DWORD w, DWORD h, DWORD* mx, DWORD* my)
{
    DWORD x = 0, y = 0, bit = 1, maskBit = 1; bool done;
    do {
        done = true;
        if (bit < w) { x |= maskBit; maskBit <<= 1; done = false; }
        if (bit < h) { y |= maskBit; maskBit <<= 1; done = false; }
        bit <<= 1;
    } while (!done);
    *mx = x; *my = y;
}
static DWORD Deposit(DWORD v, DWORD mask)   // software PDEP
{
    DWORD r = 0;
    for (DWORD m = mask; m; m &= m - 1) { if (v & 1) r |= m & ~(m - 1); v >>= 1; }
    return r;
}

static uint32_t ToBGRA(DWORD fmt, const uint8_t* p)
{
    auto x5 = [](DWORD v) { return (v << 3) | (v >> 2); };
    auto x6 = [](DWORD v) { return (v << 2) | (v >> 4); };
    auto x4 = [](DWORD v) { return (v << 4) | v; };
    DWORD a = 255, r, g, b;
    switch (fmt) {
    case 0x06: case 0x12: return *(const uint32_t*)p;                                      // A8R8G8B8
    case 0x07: case 0x1E: return *(const uint32_t*)p | 0xFF000000u;                        // X8R8G8B8
    case 0x05: case 0x11: { DWORD v = *(const uint16_t*)p; r = x5(v >> 11); g = x6((v >> 5) & 63); b = x5(v & 31); break; }
    case 0x02: case 0x10: { DWORD v = *(const uint16_t*)p; a = (v & 0x8000) ? 255 : 0; r = x5((v >> 10) & 31); g = x5((v >> 5) & 31); b = x5(v & 31); break; }
    case 0x03: case 0x1C: { DWORD v = *(const uint16_t*)p; r = x5((v >> 10) & 31); g = x5((v >> 5) & 31); b = x5(v & 31); break; }
    case 0x04: case 0x1D: { DWORD v = *(const uint16_t*)p; a = x4(v >> 12); r = x4((v >> 8) & 15); g = x4((v >> 4) & 15); b = x4(v & 15); break; }
    case 0x19: case 0x1F: a = p[0]; r = g = b = 255; break;                               // A8
    case 0x00: case 0x13: r = g = b = p[0]; break;                                         // L8
    case 0x01: case 0x1B: a = r = g = b = p[0]; break;                                     // AL8
    case 0x1A: case 0x20: r = g = b = p[0]; a = p[1]; break;                               // A8L8
    default: r = 255; g = 0; b = 255; break;                                               // unsupported: magenta
    }
    return (a << 24) | (r << 16) | (g << 8) | b;
}

struct TexEntry { ID3D11ShaderResourceView* srv; uint32_t hash; DWORD lastFrame; };
static std::unordered_map<uint64_t, TexEntry> g_texCache;
static DWORD g_renderFrame;
static std::map<DWORD, bool> g_unsupportedFmt;

static uint32_t SampleHash(const uint8_t* p, DWORD bytes)
{
    // Detects a texture reloaded at the same address (e.g. the player portrait in PLAYER SELECT). The sample positions
    // rotate through the 4 dwords of each 16-byte block: sampling only multiples of 16 read just the alpha half of
    // DXT2-5 blocks, identical in every portrait, and the previous player's image stayed on screen.
    uint32_t h = 2166136261u;
    if (bytes <= 1024) {
        for (DWORD i = 0; i + 4 <= bytes; i += 4) { h ^= *(const uint32_t*)(p + i); h *= 16777619u; }
        return h;
    }
    DWORD step = (bytes / 256) & ~15u;
    for (DWORD k = 0; k < 256; k++) {
        DWORD i = k * step + (k & 3) * 4;
        if (i + 4 > bytes) break;
        h ^= *(const uint32_t*)(p + i); h *= 16777619u;
    }
    h ^= *(const uint32_t*)(p + bytes - 4); h *= 16777619u;
    return h;
}

static DWORD LevelBytes(DWORD fmt, DWORD w, DWORD h, DWORD pitch)
{
    if (IsDxtFmt(fmt)) { DWORD bw = (w + 3) / 4, bh = (h + 3) / 4; return bw * bh * (fmt == 0x0C ? 8 : 16); }
    if (pitch) return pitch * h;
    return w * h * Bpp(fmt) / 8;
}

static DWORD g_texCreates, g_texBinds; static std::map<std::string, DWORD> g_texCreateKinds;
static ID3D11ShaderResourceView* CreateTexture(const XTexDesc& d)
{
    g_texCreates++;
    if (g_profile) { char k[64]; sprintf(k, "%02lx:%lux%lu@%p", d.format, d.width, d.height, d.mem); g_texCreateKinds[k]++; }
    DWORD fmt = d.format;
    bool dxt = IsDxtFmt(fmt), linear = d.pitch != 0 || IsLinear(fmt);
    DWORD levels = linear ? 1 : (d.levels ? d.levels : 1);
    // D3D11 requires BC textures with level 0 a multiple of 4
    DWORD w0 = d.width, h0 = d.height;
    if (dxt && ((w0 & 3) || (h0 & 3))) levels = 1;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = dxt ? (w0 + 3) & ~3u : w0; td.Height = dxt ? (h0 + 3) & ~3u : h0;
    td.MipLevels = levels; td.ArraySize = 1; td.SampleDesc.Count = 1;
    td.Format = dxt ? (fmt == 0x0C ? DXGI_FORMAT_BC1_UNORM : fmt == 0x0E ? DXGI_FORMAT_BC2_UNORM : DXGI_FORMAT_BC3_UNORM) : DXGI_FORMAT_B8G8R8A8_UNORM;
    td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    std::vector<D3D11_SUBRESOURCE_DATA> init(levels);
    std::vector<std::vector<uint32_t>> conv(levels);
    const uint8_t* src = d.mem;
    DWORD bpp = Bpp(fmt) / 8;
    for (DWORD l = 0; l < levels; l++) {
        DWORD w = w0 >> l, h = h0 >> l; if (!w) w = 1; if (!h) h = 1;
        if (dxt) {
            init[l].pSysMem = src;
            init[l].SysMemPitch = ((w + 3) / 4) * (fmt == 0x0C ? 8 : 16);
        } else {
            conv[l].resize(w * h);
            if (IsYuv(fmt)) {
                DWORD pitch = d.pitch ? d.pitch : w * 2;
                for (DWORD y = 0; y < h; y++) YuvRow(src + y * pitch, &conv[l][y * w], w, fmt == 0x25);
            } else if (linear) {
                DWORD pitch = d.pitch ? d.pitch : w * bpp;
                for (DWORD y = 0; y < h; y++) for (DWORD x = 0; x < w; x++) conv[l][y * w + x] = ToBGRA(fmt, src + y * pitch + x * bpp);
            } else {
                DWORD mx, my; SwizzleMasks(w, h, &mx, &my);
                std::vector<DWORD> xo(w);
                for (DWORD x = 0; x < w; x++) xo[x] = Deposit(x, mx);
                for (DWORD y = 0; y < h; y++) {
                    DWORD yo = Deposit(y, my);
                    for (DWORD x = 0; x < w; x++) conv[l][y * w + x] = ToBGRA(fmt, src + (xo[x] | yo) * bpp);
                }
            }
            init[l].pSysMem = conv[l].data();
            init[l].SysMemPitch = w * 4;
        }
        src += LevelBytes(fmt, w, h, linear ? d.pitch : 0);
    }
    // TOPSPIN_DUMPTEX=1: save decoded (non-DXT) textures >= 64x64 as bin	ex_<addr>_<fmt>.bmp
    static bool dumpTex = getenv("TOPSPIN_DUMPTEX") != nullptr;
    if (dumpTex && !dxt && w0 >= 64 && h0 >= 64) {
        char path[MAX_PATH]; sprintf(path, "%s\\tex_%p_%02lx_%lux%lu.bmp", g_rootDir.c_str(), d.mem, fmt, w0, h0);
        if (FILE* f = fopen(path, "wb")) {
            BITMAPFILEHEADER fh = {}; BITMAPINFOHEADER ih = {};
            ih.biSize = sizeof ih; ih.biWidth = w0; ih.biHeight = -(LONG)h0; ih.biPlanes = 1; ih.biBitCount = 32;
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + w0 * h0 * 4;
            fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f); fwrite(conv[0].data(), 4, w0 * h0, f); fclose(f);
        }
    }
    ID3D11Texture2D* tex = nullptr;
    HRESULT hr = g_dev->CreateTexture2D(&td, init.data(), &tex);
    if (FAILED(hr)) { Log("render: CreateTexture2D %lux%lu fmt %02lx levels %lu failed %08lx", w0, h0, fmt, levels, hr); return nullptr; }
    ID3D11ShaderResourceView* srv = nullptr;
    g_dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    return srv;
}

static ID3D11ShaderResourceView* g_boundSrv[4];
static DWORD g_boundData[4], g_boundFmt[4];
static float g_uvScale[4][2];
static float g_stageDepthInv[4];   // > 0: the stage samples a depth buffer (1 / its z scale)
static bool IsDepthFmt(DWORD f) { return f >= 0x2A && f <= 0x31; }   // D24S8, F24S8, D16, F16 (+ LIN_ variants)
// Depth buffers of offscreen targets, keyed by the title's surface memory: they can later be sampled (shadow maps).
struct DepthEntry { ID3D11DepthStencilView* dsv = nullptr; ID3D11ShaderResourceView* srv = nullptr; DWORD w = 0, h = 0; };
static std::unordered_map<const void*, DepthEntry> g_depths;

// Fast path: the Xbox header (Data, Format, Size) identifies the texture; once a texture was validated in the
// current frame it is bound without touching guest memory again.
static const uint8_t kZero4[4] = {};
static ID3D11ShaderResourceView* RenderTargetSrv(const void* mem);
struct TexFast { ID3D11ShaderResourceView* srv; float uv[2]; DWORD frame; };
static std::unordered_map<uint64_t, TexFast> g_texFast;

// TOPSPIN_POWERDUMP=N: for the first N frames that read the back buffer / depth buffer as a texture (power-shot
// effect), dump the NEXT frame in full: every draw (target, textures, states, pixel shader), offscreen targets and a
// screenshot.
static bool g_pdumpLogOnly, g_pdumpLogOnlyNext;   // pdump logging without the render target / screenshot files
static int  g_powerDumpLeft = getenv("TOPSPIN_POWERDUMP") ? atoi(getenv("TOPSPIN_POWERDUMP")) : 0;
static bool g_powerDumpNext, g_powerDumpThis;
// TOPSPIN_NOCLEARDUMP=N: same full dump for the first N frames whose back buffer colour was never cleared
static int  g_noClearDumpLeft = getenv("TOPSPIN_NOCLEARDUMP") ? atoi(getenv("TOPSPIN_NOCLEARDUMP")) : 0;
static bool g_bbColorCleared;
void GfxSaveScreenshotNow();
// Memory of the device's back buffer / depth buffer (the title may sample them as textures: post effects).
static const uint8_t *g_bbMem, *g_bbDepthMem; static DWORD g_bbBytes, g_bbDepthBytes;
void RenderSetBackBufferMemory(const void* color, DWORD colorBytes, const void* depth, DWORD depthBytes)
{
    g_bbMem = (const uint8_t*)color; g_bbBytes = colorBytes; g_bbDepthMem = (const uint8_t*)depth; g_bbDepthBytes = depthBytes;
    Log("render: back buffer memory %p (%lu bytes), depth %p (%lu bytes)", color, colorBytes, depth, depthBytes);
}

static DWORD CurTargetW(); static bool CurTargetIsBack();
// A GPU copy of the device's back buffer (depth = false) or depth buffer, refreshed on every call.
static ID3D11ShaderResourceView* DeviceBufferCopy(bool depth)
{
    ID3D11Texture2D* src = depth ? GfxDepthTexture() : GfxBackTexture();
    static ID3D11Texture2D* copy[2]; static ID3D11ShaderResourceView* copySrv[2];
    int k = depth ? 1 : 0;
    if (!src) return nullptr;
    D3D11_TEXTURE2D_DESC sd; src->GetDesc(&sd);
    D3D11_TEXTURE2D_DESC cd = {};
    if (copy[k]) copy[k]->GetDesc(&cd);
    if (!copy[k] || cd.Width != sd.Width || cd.Height != sd.Height) {
        if (copySrv[k]) copySrv[k]->Release();
        if (copy[k]) copy[k]->Release();
        copy[k] = nullptr; copySrv[k] = nullptr;
        cd = sd; cd.BindFlags = D3D11_BIND_SHADER_RESOURCE; cd.Usage = D3D11_USAGE_DEFAULT; cd.CPUAccessFlags = 0; cd.MiscFlags = 0;
        cd.Format = depth ? DXGI_FORMAT_R24G8_TYPELESS : sd.Format;
        if (SUCCEEDED(g_dev->CreateTexture2D(&cd, nullptr, &copy[k]))) {
            D3D11_SHADER_RESOURCE_VIEW_DESC vd = {}; vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; vd.Texture2D.MipLevels = 1;
            vd.Format = depth ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : sd.Format;
            g_dev->CreateShaderResourceView(copy[k], &vd, &copySrv[k]);
        }
        Log("render: %s buffer read as a texture: bound as a GPU copy", depth ? "depth" : "back");
    }
    if (copy[k]) g_ctx->CopyResource(copy[k], src);
    return copySrv[k];
}

// ---- per-player scale (bin\override\player_scale.txt, written by tools\mod_player_name.py)
// "S <scale>", then FNV-1a 64 hashes of the first 64 bytes of player textures: G = only his, X = his and other
// players' too (skin, eyes...), O = other players' only. A draw is his when its stage-0 texture is a G one, or an X
// one whose nearest G/O texture in memory is a G one (each player's textures are loaded together from his WAD, the
// shared ones are separate copies). How his draws are scaled: RenderPlayerScale.
static std::unordered_map<uint64_t, char> g_scaleTex;   // hash -> 'G' / 'X' / 'O'
static std::map<DWORD, bool> g_scaleSeen;                // address of a G (true) or O (false) texture seen bound
static float g_scaleValue = 1.0f;
static bool g_scaleOn;
static float g_texScale;   // his scale when the texture bound on stage 0 is his (0 = not his)
static DWORD g_scaleStat[8];   // rigid exact / predicted / own origin, skinned, -, shared texture his / others
static void LoadPlayerScale()
{
    static bool done;
    if (done) return;
    done = true;
    FILE* f = fopen((g_rootDir + "/override/player_scale.txt").c_str(), "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char tag; float sc; unsigned long long h;
        if (sscanf(line, "S %f", &sc) == 1) g_scaleValue = sc;
        else if (sscanf(line, "%c %llx", &tag, &h) == 2 && (tag == 'G' || tag == 'X' || tag == 'O')) g_scaleTex[h] = tag;
    }
    fclose(f);
    if (const char* e = getenv("TOPSPIN_PLAYERSCALE")) g_scaleValue = (float)atof(e);   // tests: exaggerated scale
    g_scaleOn = g_scaleValue > 0.5f && g_scaleValue < 2.0f && g_scaleValue != 1.0f && !g_scaleTex.empty();
    Log("render: player scale %.3f, %u textures", g_scaleValue, (unsigned)g_scaleTex.size());
}
static float TexturePlayerScale(DWORD data)
{
    const uint8_t* p = (const uint8_t*)(uintptr_t)(data < CONTIG_SIZE ? data | CONTIG_BASE : data);
    if (!data || !MemReadable(p, 64)) return 0;
    uint64_t h = 14695981039346656037ull;
    for (int i = 0; i < 64; i++) { h ^= p[i]; h *= 1099511628211ull; }
    auto it = g_scaleTex.find(h);
    char tag = it == g_scaleTex.end() ? 0 : it->second;
    if (tag != 'G' && tag != 'O') g_scaleSeen.erase(data);   // memory reused by something else
    if (tag == 'G' || tag == 'O') { g_scaleSeen[data] = tag == 'G'; return tag == 'G' ? g_scaleValue : 0; }
    if (tag != 'X') return 0;
    // shared texture: whose is the nearest player texture in memory
    auto hi = g_scaleSeen.lower_bound(data);
    DWORD best = ~0u; bool his = false;
    if (hi != g_scaleSeen.end()) { best = hi->first - data; his = hi->second; }
    if (hi != g_scaleSeen.begin()) { auto lo = std::prev(hi); if (data - lo->first < best) { best = data - lo->first; his = lo->second; } }
    g_scaleStat[his && best < 0x400000 ? 5 : 6]++;
    return his && best < 0x400000 ? g_scaleValue : 0;
}

void RenderSetTexture(DWORD stage, const void* res)
{
    if (stage == 0) g_texScale = 0;
    if (stage >= 4) return;
    ProfScope prof(3);
    g_stageDepthInv[stage] = 0;
    g_texBinds++;
    g_boundSrv[stage] = nullptr;
    g_uvScale[stage][0] = g_uvScale[stage][1] = 1.0f;
    g_boundData[stage] = g_boundFmt[stage] = 0;
    if (!res || !g_dev) return;
    const DWORD* hdr = (const DWORD*)res;   // Common, Data, Lock, Format, Size
    g_boundData[stage] = hdr[1]; g_boundFmt[stage] = hdr[3];
    LoadPlayerScale();
    if (stage == 0 && g_scaleOn) g_texScale = TexturePlayerScale(hdr[1]);
    {
        // Diagnostics: TOPSPIN_TEXTRACE=lo-hi (hex) logs each frame's binds whose Data falls in that range.
        static DWORD lo = 1, hi = 0;
        static bool init = [] { if (const char* e = getenv("TOPSPIN_TEXTRACE")) sscanf(e, "%lx-%lx", &lo, &hi); return true; }();
        (void)init;
        DWORD dp = hdr[1] | 0x80000000;
        if (dp >= lo && dp < hi) {
            static DWORD lastFrame, perFrame;
            if (lastFrame != g_renderFrame) { lastFrame = g_renderFrame; perFrame = 0; }
            if (perFrame++ < 24) Log("textrace f%lu st%lu data %08lx fmt %08lx size %08lx", g_renderFrame, stage, hdr[1], hdr[3], hdr[4]);
        }
    }
    uint64_t fkey = Fnv64(Fnv64(Fnv64(14695981039346656037ull, hdr[1]), hdr[3]), hdr[4]);
    static DWORD texLog = getenv("TOPSPIN_TEXLOG") ? atoi(getenv("TOPSPIN_TEXLOG")) : 0;
    bool tlog = texLog && g_renderFrame >= texLog && g_renderFrame < texLog + 2;
    auto ft = g_texFast.find(fkey);
    if (tlog) Log("texlog f%lu st%lu data %08lx fmt %08lx size %08lx%s", g_renderFrame, stage, hdr[1], hdr[3], hdr[4], ft != g_texFast.end() && ft->second.frame == g_renderFrame ? " fast" : "");
    if (ft != g_texFast.end() && ft->second.frame == g_renderFrame) {
        g_boundSrv[stage] = ft->second.srv; g_uvScale[stage][0] = ft->second.uv[0]; g_uvScale[stage][1] = ft->second.uv[1];
        return;
    }
    XTexDesc d;
    if (!XTexDescribe(res, &d) || d.cube) return;
    if (((hdr[3] >> 4) & 15) == 3) {   // volume texture (D3DFORMAT_DIMENSION 3): depth 2^PSIZE
        static std::map<uint64_t, bool> seen; uint64_t k = ((uint64_t)hdr[1] << 32) | hdr[3];
        if (seen.size() < 40 && !seen[k]) { seen[k] = true; Log("render: f%lu volume texture %lux%lux%u fmt %02lx data %08lx stage %lu", g_renderFrame, d.width, d.height, 1u << ((hdr[3] >> 28) & 15), d.format, hdr[1], stage); }
    }
    {
        // Post effects (power-shot blur/glow) sample the device's back buffer and depth buffer through texture headers
        // pointing at their memory. Those only exist on the GPU here: bind a copy of the current GPU contents instead
        // (reading guest memory gave zeros: the black trail behind power shots).
        bool inColor = g_bbMem && d.mem >= g_bbMem && d.mem < g_bbMem + g_bbBytes;
        bool inDepth = g_bbDepthMem && d.mem >= g_bbDepthMem && d.mem < g_bbDepthMem + g_bbDepthBytes;
        if (inColor || inDepth) {
            // (the depth-of-field of close-ups reads the colour into 160x120 / 320x240 and the depth onto the back buffer)
            bool dof = (inColor && (CurTargetW() == 160 || CurTargetW() == 320)) || (inDepth && CurTargetIsBack());
            if (g_powerDumpLeft > 0 && !dof && !g_powerDumpThis && !g_powerDumpNext) { g_powerDumpNext = true; g_powerDumpLeft--; }
            if (!dof) { void GfxFxShots(const char*); GfxFxShots("power effect"); }
            { static int n; if (!dof && n++ < 20) Log("render: f%lu %s buffer read as texture on stage %lu, target width %lu", g_renderFrame, inColor ? "back" : "depth", stage, CurTargetW()); }
            if (g_powerDumpThis) Log("pdump: stage %lu reads the %s buffer (fmt %02lx %lux%lu pitch %lu, mem offset %ld)", stage, inColor ? "back" : "depth",
                                     d.format, d.width, d.height, d.pitch, (long)(d.mem - (inColor ? g_bbMem : g_bbDepthMem)));
            if (ID3D11ShaderResourceView* srv = DeviceBufferCopy(inDepth)) {
                g_boundSrv[stage] = srv;
                g_uvScale[stage][0] = 1.0f / d.width; g_uvScale[stage][1] = 1.0f / d.height;   // linear views: texel UVs
                if (inDepth) g_stageDepthInv[stage] = -1;   // depth bytes read as colour (see DepthAsColor in psh.cpp)
            }
            return;
        }
    }
    if (ID3D11ShaderResourceView* rtSrv = RenderTargetSrv(d.mem)) {
        if (tlog) Log("texlog   -> render target %p (%lux%lu)", d.mem, d.width, d.height);
        g_boundSrv[stage] = rtSrv;
        if (d.pitch || IsLinear(d.format)) { g_uvScale[stage][0] = 1.0f / d.width; g_uvScale[stage][1] = 1.0f / d.height; }
        g_texFast[fkey] = { rtSrv, { g_uvScale[stage][0], g_uvScale[stage][1] }, g_renderFrame };
        return;
    }
    if (!MemReadable(d.mem, 4)) {
        static int bad; if (bad++ < 5) Log("render: texture %p memory %p not readable (Data %08lx)", res, d.mem, hdr[1]);
        return;
    }
    if (IsDepthFmt(d.format)) {   // shadow map: the depth buffer an offscreen pass rendered into
        auto it = g_depths.find(d.mem);
        if (it != g_depths.end()) {
            g_boundSrv[stage] = it->second.srv;
            bool d16 = d.format == 0x2C || d.format == 0x2D || d.format == 0x30 || d.format == 0x31;
            g_stageDepthInv[stage] = d16 ? 1.0f / 65535.0f : 1.0f / 16777215.0f;
            if (d.pitch || IsLinear(d.format)) { g_uvScale[stage][0] = 1.0f / d.width; g_uvScale[stage][1] = 1.0f / d.height; }
            return;
        }
    }
    bool known = IsDxtFmt(d.format) || IsYuv(d.format) || (ToBGRA(d.format, kZero4) != 0xFFFF00FFu);
    if (!known) {
        if (!g_unsupportedFmt[d.format]) { g_unsupportedFmt[d.format] = true; Log("render: texture format %02lx not supported yet (%lux%lu pitch %lu at %p, stage %lu)", d.format, d.width, d.height, d.pitch, d.mem, stage); }
        { char k[48]; sprintf(k, "texture bind: format %02lx unsupported", d.format); TestCount(k); }
        return;
    }
    if (d.pitch || IsLinear(d.format)) { g_uvScale[stage][0] = 1.0f / d.width; g_uvScale[stage][1] = 1.0f / d.height; }
    DWORD bytes = LevelBytes(d.format, d.width, d.height, d.pitch);
    uint64_t key = ((uint64_t)(uintptr_t)d.mem << 32) ^ ((uint64_t)d.format << 24) ^ (d.width << 12) ^ d.height;
    auto it = g_texCache.find(key);
    uint32_t hash = SampleHash(d.mem, bytes);
    if (tlog) Log("texlog   -> %lux%lu mem %p hash %08x %s", d.width, d.height, d.mem, hash, it != g_texCache.end() && it->second.hash == hash ? "cached" : "created");
    if (it != g_texCache.end() && it->second.hash == hash) { it->second.lastFrame = g_renderFrame; g_boundSrv[stage] = it->second.srv; }
    else {
        if (it != g_texCache.end() && it->second.srv) it->second.srv->Release();
        TexEntry e = { CreateTexture(d), hash, g_renderFrame };
        g_texCache[key] = e;
        g_boundSrv[stage] = e.srv;
    }
    g_texFast[fkey] = { g_boundSrv[stage], { g_uvScale[stage][0], g_uvScale[stage][1] }, g_renderFrame };
}

// ------------------------------------------------------------------ render targets
// Offscreen Xbox surfaces become D3D11 render targets keyed by their memory address; when the title later
// samples that memory as a texture, the render target's SRV is used instead of decoding guest memory.
struct RTEntry { ID3D11Texture2D* tex = nullptr; ID3D11RenderTargetView* rtv = nullptr; ID3D11ShaderResourceView* srv = nullptr; DWORD w = 0, h = 0; };
static std::unordered_map<const void*, RTEntry> g_rts;
static std::unordered_map<DWORD, ID3D11DepthStencilView*> g_rtDepths;
static ID3D11RenderTargetView* g_curRtv;
static ID3D11DepthStencilView* g_curDsv;
static DWORD g_curW = 640, g_curH = 480;   // logical (Xbox) size of the current target
static float g_curScale = 1;               // pixels per logical pixel (back buffer: internal resolution)
static float g_vpRect[6] = { 0, 0, 640, 480, 0, 1 };

static DWORD CurTargetW() { return g_curW; }
static bool CurTargetIsBack() { return !g_curRtv || g_curRtv == GfxBackBuffer(); }
static ID3D11ShaderResourceView* RenderTargetSrv(const void* mem)
{
    auto it = g_rts.find(mem);
    return it == g_rts.end() ? nullptr : it->second.srv;
}

// TOPSPIN_DUMPRT=N: at frame N save every offscreen target as bin/rt_<addr>.bmp
static void DumpRenderTargets(const char* prefix = "rt")
{
    for (auto& kv : g_rts) {
        RTEntry& e = kv.second;
        if (!e.tex) continue;
        D3D11_TEXTURE2D_DESC d; e.tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Texture2D* st = nullptr;
        if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &st))) continue;
        g_ctx->CopyResource(st, e.tex);
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
            char path[MAX_PATH]; sprintf(path, "%s\\%s_%p_%ux%u.bmp", g_outDir.c_str(), prefix, kv.first, d.Width, d.Height);
            if (FILE* f = fopen(path, "wb")) {
                BITMAPFILEHEADER fh = {}; BITMAPINFOHEADER ih = {};
                ih.biSize = sizeof ih; ih.biWidth = d.Width; ih.biHeight = -(LONG)d.Height; ih.biPlanes = 1; ih.biBitCount = 32;
                fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + d.Width * d.Height * 4;
                fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
                for (UINT y = 0; y < d.Height; y++) fwrite((uint8_t*)m.pData + y * m.RowPitch, 4, d.Width, f);
                fclose(f);
            }
            g_ctx->Unmap(st, 0);
        }
        st->Release();
    }
}

void RenderForgetMemory(const void* mem)
{
    auto it = g_rts.find(mem);
    if (it == g_rts.end()) return;
    RTEntry& e = it->second;
    if (e.rtv == g_curRtv) return;   // still the current target: keep it
    for (int i = 0; i < 4; i++) if (g_boundSrv[i] == e.srv) g_boundSrv[i] = nullptr;
    if (e.srv) e.srv->Release(); if (e.rtv) e.rtv->Release(); if (e.tex) e.tex->Release();
    g_rts.erase(it);
}

void RenderSetRenderTarget(const void* color, const void* depth, bool isBack)
{
    if (!g_dev) return;
    if (isBack || !color) {
        g_curRtv = GfxBackBuffer(); g_curDsv = GfxDepth(); g_curW = GfxWidth(); g_curH = GfxHeight(); g_curScale = (float)GfxScale();
    } else {
        XTexDesc d;
        if (!XTexDescribe(color, &d)) return;
        RTEntry& e = g_rts[d.mem];
        if (!e.tex || e.w != d.width || e.h != d.height) {
            if (e.srv) e.srv->Release(); if (e.rtv) e.rtv->Release(); if (e.tex) e.tex->Release();
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = d.width; td.Height = d.height; td.MipLevels = 1; td.ArraySize = 1; td.SampleDesc.Count = 1;
            // formats without alpha must sample alpha = 1 (R5G6B5 impostors rely on it)
            bool noAlpha = d.format == 0x05 || d.format == 0x11 || d.format == 0x03 || d.format == 0x1C || d.format == 0x07 || d.format == 0x1E;
            td.Format = noAlpha ? DXGI_FORMAT_B8G8R8X8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM; td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            g_dev->CreateTexture2D(&td, nullptr, &e.tex);
            g_dev->CreateRenderTargetView(e.tex, nullptr, &e.rtv);
            g_dev->CreateShaderResourceView(e.tex, nullptr, &e.srv);
            e.w = d.width; e.h = d.height;
            Log("render: offscreen target %lux%lu fmt %02lx at %p", d.width, d.height, d.format, d.mem);
        }
        g_curRtv = e.rtv; g_curW = d.width; g_curH = d.height; g_curScale = 1;
        g_curDsv = nullptr;
        if (depth) {
            // one depth buffer per title surface (memory), sampleable: shadow passes read it back as a texture
            XTexDesc zd = {};
            const void* zmem = XTexDescribe(depth, &zd) ? (const void*)zd.mem : nullptr;
            DepthEntry& de = g_depths[zmem];
            if (!de.dsv || de.w != d.width || de.h != d.height) {
                if (de.dsv) de.dsv->Release();
                if (de.srv) de.srv->Release();
                de = DepthEntry();
                D3D11_TEXTURE2D_DESC dd = {};
                dd.Width = d.width; dd.Height = d.height; dd.MipLevels = 1; dd.ArraySize = 1; dd.SampleDesc.Count = 1;
                dd.Format = DXGI_FORMAT_R24G8_TYPELESS; dd.Usage = D3D11_USAGE_DEFAULT;
                dd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
                ID3D11Texture2D* t = nullptr;
                g_dev->CreateTexture2D(&dd, nullptr, &t);
                if (t) {
                    D3D11_DEPTH_STENCIL_VIEW_DESC vd = {}; vd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
                    g_dev->CreateDepthStencilView(t, &vd, &de.dsv);
                    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {}; sd.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
                    g_dev->CreateShaderResourceView(t, &sd, &de.srv);
                    t->Release();
                }
                de.w = d.width; de.h = d.height;
                Log("render: offscreen depth %lux%lu fmt %02lx at %p", d.width, d.height, zd.format, zmem);
            }
            g_curDsv = de.dsv;
        }
        // the surface is now produced on the GPU: forget any decoded copy of its memory
        for (int i = 0; i < 4; i++) if (g_boundSrv[i] == e.srv) g_boundSrv[i] = nullptr;
    }
    if (g_powerDumpThis) Log("pdump: SetRenderTarget %s %p depth %p -> %lux%lu dsv %p", isBack ? "BACK" : "offscreen", color, depth, g_curW, g_curH, g_curDsv);
    ID3D11ShaderResourceView* none[4] = {};
    g_ctx->PSSetShaderResources(0, 4, none);   // a target may not stay bound as a texture
    g_ctx->OMSetRenderTargets(1, &g_curRtv, g_curDsv);
}

// D3DDevice_CopyRects: surface-to-surface copies (e.g. the frozen picture behind the replay transition is a copy
// of the back buffer into a 640x480 texture). Sources and destinations live on the GPU here: the source is the
// back buffer or an offscreen target, the destination becomes an offscreen target that later binds as a texture.
// rects: {left, top, right, bottom} in source pixels; points: destination top-left corners.
void RenderCopyRects(const void* src, const LONG* rects, DWORD n, const void* dst, const LONG* points)
{
    if (!g_dev || !g_vsCopy || !g_psCopy || !src || !dst) return;
    XTexDesc sd, dd;
    if (!XTexDescribe(src, &sd) || !XTexDescribe(dst, &dd)) return;
    bool srcIsBack = g_bbMem && sd.mem >= g_bbMem && sd.mem < g_bbMem + g_bbBytes;
    bool dstIsBack = g_bbMem && dd.mem >= g_bbMem && dd.mem < g_bbMem + g_bbBytes;
    if (srcIsBack && dstIsBack) return;
    ID3D11ShaderResourceView* srv = srcIsBack ? DeviceBufferCopy(false) : RenderTargetSrv(sd.mem);
    if (!srv) {
        static int n0; if (n0++ < 5) Log("render: CopyRects from %p (fmt %02lx %lux%lu): source not on the GPU, skipped", sd.mem, sd.format, sd.width, sd.height);
        TestCount("CopyRects: source not on the GPU");
        return;
    }
    ID3D11RenderTargetView* rtv; float scale = 1;
    bool dstNoAlpha = dd.format == 0x05 || dd.format == 0x11 || dd.format == 0x03 || dd.format == 0x1C || dd.format == 0x07 || dd.format == 0x1E;
    if (dstIsBack) { rtv = GfxBackBuffer(); scale = (float)GfxScale(); }
    else {
        RTEntry& e = g_rts[dd.mem];
        if (!e.tex || e.w != dd.width || e.h != dd.height) {
            if (e.srv) e.srv->Release(); if (e.rtv) e.rtv->Release(); if (e.tex) e.tex->Release();
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = dd.width; td.Height = dd.height; td.MipLevels = 1; td.ArraySize = 1; td.SampleDesc.Count = 1;
            td.Format = dstNoAlpha ? DXGI_FORMAT_B8G8R8X8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM; td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            g_dev->CreateTexture2D(&td, nullptr, &e.tex);
            g_dev->CreateRenderTargetView(e.tex, nullptr, &e.rtv);
            g_dev->CreateShaderResourceView(e.tex, nullptr, &e.srv);
            e.w = dd.width; e.h = dd.height;
            Log("render: CopyRects destination %lux%lu fmt %02lx at %p (now a GPU surface)", dd.width, dd.height, dd.format, dd.mem);
        }
        rtv = e.rtv;
        if (!rtv) return;
    }
    // X8 sources (the back buffer is X8R8G8B8) read back with alpha = 1
    bool srcNoAlpha = sd.format == 0x05 || sd.format == 0x11 || sd.format == 0x03 || sd.format == 0x1C || sd.format == 0x07 || sd.format == 0x1E;
    ID3D11ShaderResourceView* none[4] = {};
    g_ctx->PSSetShaderResources(0, 4, none);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    static ID3D11BlendState* nb; static ID3D11DepthStencilState* nd; static ID3D11RasterizerState* nr;
    if (!nb) {
        D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 0xF; g_dev->CreateBlendState(&b, &nb);
        D3D11_DEPTH_STENCIL_DESC ds = {}; g_dev->CreateDepthStencilState(&ds, &nd);
        D3D11_RASTERIZER_DESC r = {}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = FALSE; g_dev->CreateRasterizerState(&r, &nr);
    }
    g_ctx->OMSetBlendState(nb, nullptr, 0xFFFFFFFF); g_ctx->OMSetDepthStencilState(nd, 0); g_ctx->RSSetState(nr);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(g_vsCopy, nullptr, 0);
    g_ctx->PSSetShader(g_psCopy, nullptr, 0);
    g_ctx->VSSetConstantBuffers(2, 1, &g_copyCB); g_ctx->PSSetConstantBuffers(2, 1, &g_copyCB);
    g_ctx->PSSetShaderResources(0, 1, &srv);
    g_ctx->PSSetSamplers(0, 1, &g_copySampler);
    LONG full[4] = { 0, 0, (LONG)sd.width, (LONG)sd.height };
    if (!rects) n = 1;
    for (DWORD i = 0; i < n; i++) {
        const LONG* r = rects ? rects + i * 4 : full;
        LONG w = r[2] - r[0], h = r[3] - r[1];
        if (w <= 0 || h <= 0) continue;
        LONG dx = points ? points[i * 2] : r[0], dy = points ? points[i * 2 + 1] : r[1];
        float cb[8] = { (float)r[0] / sd.width, (float)r[1] / sd.height, (float)w / sd.width, (float)h / sd.height, srcNoAlpha ? 1.f : 0.f, 0, 0, 0 };
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(g_copyCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, cb, sizeof cb); g_ctx->Unmap(g_copyCB, 0); }
        D3D11_VIEWPORT vp = { dx * scale, dy * scale, w * scale, h * scale, 0, 1 };
        g_ctx->RSSetViewports(1, &vp);
        g_ctx->Draw(4, 0);
    }
    { static int n1; if (n1++ < 10) Log("render: CopyRects %p (%lux%lu fmt %02lx%s) -> %p (%lux%lu fmt %02lx%s), %lu rect(s)", sd.mem, sd.width, sd.height, sd.format, srcIsBack ? " back" : "",
                                         dd.mem, dd.width, dd.height, dd.format, dstIsBack ? " back" : "", rects ? n : 0); }
    g_ctx->PSSetShaderResources(0, 4, none);
    g_ctx->OMSetRenderTargets(1, &g_curRtv, g_curDsv);   // the title's target stays current; states are re-applied per draw
}

// Xbox Clear touches only the current viewport (no rects) or the given rects clipped to it: e.g. the replay's
// picture-in-picture clears its small viewport while the frozen full-screen picture around it must survive.
static void ClearRect(LONG x0, LONG y0, LONG x1, LONG y1, DWORD flags, const float* c, float z, DWORD stencil)
{
    if (x1 <= x0 || y1 <= y0 || !g_vsCopy || !g_psClear) return;
    static ID3D11BlendState* bsOn; static ID3D11BlendState* bsOff; static ID3D11RasterizerState* rs;
    static std::map<DWORD, ID3D11DepthStencilState*> dss;
    if (!bsOn) {
        D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 0xF; g_dev->CreateBlendState(&b, &bsOn);
        b.RenderTarget[0].RenderTargetWriteMask = 0; g_dev->CreateBlendState(&b, &bsOff);
        D3D11_RASTERIZER_DESC r = {}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = FALSE; g_dev->CreateRasterizerState(&r, &rs);
    }
    DWORD dk = flags & 3;
    ID3D11DepthStencilState*& ds = dss[dk];
    if (!ds) {
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthEnable = (dk & 1) ? TRUE : FALSE; d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; d.DepthFunc = D3D11_COMPARISON_ALWAYS;
        d.StencilEnable = (dk & 2) ? TRUE : FALSE; d.StencilReadMask = d.StencilWriteMask = 0xFF;
        d.FrontFace.StencilFunc = d.BackFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        d.FrontFace.StencilPassOp = d.BackFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        d.FrontFace.StencilFailOp = d.BackFace.StencilFailOp = D3D11_STENCIL_OP_REPLACE;
        d.FrontFace.StencilDepthFailOp = d.BackFace.StencilDepthFailOp = D3D11_STENCIL_OP_REPLACE;
        g_dev->CreateDepthStencilState(&d, &ds);
    }
    float cb[8] = { c[0], c[1], c[2], c[3], 0, z, 0, 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(g_copyCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, cb, sizeof cb); g_ctx->Unmap(g_copyCB, 0); }
    float sc = (g_curRtv == GfxBackBuffer()) ? (float)GfxScale() : 1.0f;
    D3D11_VIEWPORT vp = { x0 * sc, y0 * sc, (x1 - x0) * sc, (y1 - y0) * sc, 0, 1 };
    g_ctx->OMSetRenderTargets(1, &g_curRtv, (flags & 3) ? g_curDsv : nullptr);
    g_ctx->OMSetBlendState((flags & 0xF0) ? bsOn : bsOff, nullptr, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(ds, stencil & 0xFF);
    g_ctx->RSSetState(rs);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(g_vsCopy, nullptr, 0);
    g_ctx->PSSetShader(g_psClear, nullptr, 0);
    g_ctx->VSSetConstantBuffers(2, 1, &g_copyCB); g_ctx->PSSetConstantBuffers(2, 1, &g_copyCB);
    g_ctx->Draw(4, 0);
    g_ctx->OMSetRenderTargets(1, &g_curRtv, g_curDsv);   // states and viewport are re-applied per draw
}

void RenderClear(DWORD count, const LONG* rects, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!g_ctx) return;
    if (g_powerDumpThis) Log("pdump: Clear flags %lx color %08lx z %g target %lux%lu rects %lu", flags, color, z, g_curW, g_curH, rects ? count : 0);
    if ((flags & 0xF0) && (!g_curRtv || g_curRtv == GfxBackBuffer())) g_bbColorCleared = true;
    if (!g_curRtv) { g_curRtv = GfxBackBuffer(); g_curDsv = GfxDepth(); }
    float c[4] = { ((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f, (color & 0xFF) / 255.0f, (color >> 24) / 255.0f };
    // area: the viewport, intersected with each rect when given
    LONG vx0 = (LONG)g_vpRect[0], vy0 = (LONG)g_vpRect[1], vx1 = vx0 + (LONG)g_vpRect[2], vy1 = vy0 + (LONG)g_vpRect[3];
    if (vx0 < 0) vx0 = 0; if (vy0 < 0) vy0 = 0; if (vx1 > (LONG)g_curW) vx1 = g_curW; if (vy1 > (LONG)g_curH) vy1 = g_curH;
    if (vx1 <= vx0 || vy1 <= vy0) { vx0 = vy0 = 0; vx1 = g_curW; vy1 = g_curH; }
    bool whole = !(rects && count) && vx0 == 0 && vy0 == 0 && vx1 == (LONG)g_curW && vy1 == (LONG)g_curH;
    if (whole) {
        if ((flags & 0xF0) && g_curRtv) g_ctx->ClearRenderTargetView(g_curRtv, c);
        UINT df = ((flags & 1) ? D3D11_CLEAR_DEPTH : 0) | ((flags & 2) ? D3D11_CLEAR_STENCIL : 0);
        if (df && g_curDsv) g_ctx->ClearDepthStencilView(g_curDsv, df, z, (UINT8)stencil);
        return;
    }
    { static int n; if (n++ < 10) Log("render: partial Clear flags %lx (%ld,%ld)-(%ld,%ld) of %lux%lu, %lu rect(s)", flags, vx0, vy0, vx1, vy1, g_curW, g_curH, rects ? count : 0); }
    if (!(rects && count)) { ClearRect(vx0, vy0, vx1, vy1, flags, c, z, stencil); return; }
    for (DWORD i = 0; i < count; i++) {
        const LONG* r = rects + i * 4;   // D3DRECT x1, y1, x2, y2
        ClearRect(r[0] > vx0 ? r[0] : vx0, r[1] > vy0 ? r[1] : vy0, r[2] < vx1 ? r[2] : vx1, r[3] < vy1 ? r[3] : vy1, flags, c, z, stencil);
    }
}

static void SetViewportFor(bool screenSpace)
{
    D3D11_VIEWPORT vp;
    if (screenSpace) vp = { 0, 0, (float)g_curW, (float)g_curH, 0, 1 };   // pre-transformed: absolute pixels
    else vp = { g_vpRect[0], g_vpRect[1], g_vpRect[2], g_vpRect[3], 0, 1 }; // programs: NDC of the title's viewport
    if (vp.Width <= 0 || vp.Height <= 0) vp = { 0, 0, (float)g_curW, (float)g_curH, 0, 1 };
    float sc = (!g_curRtv || g_curRtv == GfxBackBuffer()) ? (float)GfxScale() : 1.0f;   // internal resolution
    vp.TopLeftX *= sc; vp.TopLeftY *= sc; vp.Width *= sc; vp.Height *= sc;
    g_ctx->RSSetViewports(1, &vp);
}

// ------------------------------------------------------------------ fixed state objects
static D3D11_BLEND MapBlend(DWORD v)
{
    switch (v) {
    case 0: return D3D11_BLEND_ZERO; case 1: return D3D11_BLEND_ONE;
    case 0x300: return D3D11_BLEND_SRC_COLOR; case 0x301: return D3D11_BLEND_INV_SRC_COLOR;
    case 0x302: return D3D11_BLEND_SRC_ALPHA; case 0x303: return D3D11_BLEND_INV_SRC_ALPHA;
    case 0x304: return D3D11_BLEND_DEST_ALPHA; case 0x305: return D3D11_BLEND_INV_DEST_ALPHA;
    case 0x306: return D3D11_BLEND_DEST_COLOR; case 0x307: return D3D11_BLEND_INV_DEST_COLOR;
    case 0x308: return D3D11_BLEND_SRC_ALPHA_SAT;
    case 0x8001: case 0x8003: return D3D11_BLEND_BLEND_FACTOR;
    case 0x8002: case 0x8004: return D3D11_BLEND_INV_BLEND_FACTOR;
    }
    return D3D11_BLEND_ONE;
}
static D3D11_BLEND AlphaOnly(D3D11_BLEND b)
{
    switch (b) {
    case D3D11_BLEND_SRC_COLOR: return D3D11_BLEND_SRC_ALPHA; case D3D11_BLEND_INV_SRC_COLOR: return D3D11_BLEND_INV_SRC_ALPHA;
    case D3D11_BLEND_DEST_COLOR: return D3D11_BLEND_DEST_ALPHA; case D3D11_BLEND_INV_DEST_COLOR: return D3D11_BLEND_INV_DEST_ALPHA;
    default: return b;
    }
}
static D3D11_BLEND_OP MapBlendOp(DWORD v)
{
    switch (v) { case 0x800A: return D3D11_BLEND_OP_SUBTRACT; case 0x800B: return D3D11_BLEND_OP_REV_SUBTRACT;
                 case 0x8007: return D3D11_BLEND_OP_MIN; case 0x8008: return D3D11_BLEND_OP_MAX; }
    return D3D11_BLEND_OP_ADD;
}
static D3D11_COMPARISON_FUNC MapCmp(DWORD v) { return (D3D11_COMPARISON_FUNC)(((v & 7)) + 1); }   // GL 0x200..0x207 -> NEVER..ALWAYS

static std::unordered_map<uint64_t, ID3D11BlendState*> g_blendCache;
static std::unordered_map<uint64_t, ID3D11DepthStencilState*> g_depthCache;
static std::unordered_map<uint64_t, ID3D11RasterizerState*> g_rasterCache;

static void ApplyStates(bool screenSpace)
{
    // blend
    DWORD be = RS(RS_ALPHABLENDENABLE) ? 1 : 0, sb = RS(RS_SRCBLEND), db = RS(RS_DESTBLEND), op = RS(RS_BLENDOP), cw = RS(RS_COLORWRITEENABLE);
    uint64_t bk = be | ((uint64_t)(sb & 0xFFFF) << 1) | ((uint64_t)(db & 0xFFFF) << 17) | ((uint64_t)(op & 0xFFFF) << 33) |
                  ((uint64_t)(((cw >> 16) & 1) | ((cw >> 7) & 2) | ((cw << 2) & 4) | ((cw >> 21) & 8)) << 49);
    ID3D11BlendState*& bs = g_blendCache[bk];
    if (!bs) {
        D3D11_BLEND_DESC d = {};
        auto& t = d.RenderTarget[0];
        t.BlendEnable = be;
        t.SrcBlend = MapBlend(sb); t.DestBlend = MapBlend(db); t.BlendOp = MapBlendOp(op);
        t.SrcBlendAlpha = AlphaOnly(t.SrcBlend); t.DestBlendAlpha = AlphaOnly(t.DestBlend); t.BlendOpAlpha = t.BlendOp;
        // Xbox COLORWRITEENABLE: R = bit16, G = bit8, B = bit0, A = bit24
        t.RenderTargetWriteMask = (UINT8)(((cw >> 16) & 1 ? D3D11_COLOR_WRITE_ENABLE_RED : 0) | ((cw >> 8) & 1 ? D3D11_COLOR_WRITE_ENABLE_GREEN : 0) |
                                          (cw & 1 ? D3D11_COLOR_WRITE_ENABLE_BLUE : 0) | ((cw >> 24) & 1 ? D3D11_COLOR_WRITE_ENABLE_ALPHA : 0));
        g_dev->CreateBlendState(&d, &bs);
    }
    DWORD bc = RS(RS_BLENDCOLOR);
    float factor[4] = { ((bc >> 16) & 255) / 255.f, ((bc >> 8) & 255) / 255.f, (bc & 255) / 255.f, (bc >> 24) / 255.f };
    g_ctx->OMSetBlendState(bs, factor, 0xFFFFFFFF);

    // depth / stencil
    DWORD ze = RS(RS_ZENABLE) ? 1 : 0, zf = RS(RS_ZFUNC), zw = RS(RS_ZWRITEENABLE) ? 1 : 0;
    uint64_t dk = ze | (zw << 1) | ((uint64_t)(zf & 0xFFFF) << 2);
    ID3D11DepthStencilState*& ds = g_depthCache[dk];
    if (!ds) {
        D3D11_DEPTH_STENCIL_DESC d = {};
        d.DepthEnable = ze; d.DepthWriteMask = zw ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        d.DepthFunc = zf ? MapCmp(zf) : D3D11_COMPARISON_LESS_EQUAL;
        g_dev->CreateDepthStencilState(&d, &ds);
    }
    g_ctx->OMSetDepthStencilState(ds, 0);

    // raster: Xbox D3DCULL_NONE = 0, CW = 0x900, CCW = 0x901
    DWORD cull = RS(RS_CULLMODE);
    // D3DRS_ZBIAS (0..16, larger = closer): polygon offset with factor = units = -ZBias (court lines, decals)
    DWORD zbias = RS(RS_ZBIAS) & 0xFF;
    { static bool seen[256]; if (zbias && !seen[zbias]) { seen[zbias] = true; Log("render: ZBias %lu in use", zbias); } }
    uint64_t rk = (cull & 0xFFFF) | ((uint64_t)zbias << 16);
    ID3D11RasterizerState*& rsState = g_rasterCache[rk];
    if (!rsState) {
        D3D11_RASTERIZER_DESC d = {};
        d.FillMode = D3D11_FILL_SOLID;
        d.CullMode = cull == 0x900 ? D3D11_CULL_FRONT : cull == 0x901 ? D3D11_CULL_BACK : D3D11_CULL_NONE;
        d.FrontCounterClockwise = FALSE;   // D3D convention: clockwise = front; D3DCULL_CCW culls counter-clockwise
        d.DepthClipEnable = FALSE;   // NV2A clamps depth instead of clipping at the far plane (backgrounds sit at z = 1)
        static int zs = getenv("TOPSPIN_ZBIAS_SCALE") ? atoi(getenv("TOPSPIN_ZBIAS_SCALE")) : 16;
        d.DepthBias = -(INT)zbias * zs;          // D24 units
        d.SlopeScaledDepthBias = zs < 0 ? (float)zbias : -(float)zbias;
        g_dev->CreateRasterizerState(&d, &rsState);
    }
    g_ctx->RSSetState(rsState);

    SetViewportFor(screenSpace);
    (void)screenSpace;
}

// ------------------------------------------------------------------ pixel stage (psh.cpp generates the HLSL)
std::string PshCombinersToHlsl(const DWORD* def, const DWORD* tss);
std::string PshFixedToHlsl(const DWORD* tss, DWORD boundMask);
std::string PshDescribe(const DWORD* def);
enum { PSD_CONST0 = 10, PSD_CONST1 = 18, PSD_FINAL_C0 = 43, PSD_FINAL_C1 = 44, PSD_C0MAP = 57, PSD_C1MAP = 58, PSD_FINALMAP = 59, PSD_DWORDS = 60 };
static bool  g_psOn;                 // a pixel shader is set (else fixed function from texture stage states)
static DWORD g_psDef[PSD_DWORDS];
static float g_psConst[8][4];        // D3D pixel shader constants c0-c7
static bool  g_psConstSet[8];
static float g_sc0[8][4], g_sc1[8][4], g_fc0[4], g_fc1[4];
static DWORD* g_tss;                 // title's D3D__TextureState[4][32]
static DWORD  g_tssLocal[4 * 32];
static std::unordered_map<std::string, ID3D11PixelShader*> g_psCache;
static std::unordered_map<uint64_t, ID3D11SamplerState*> g_samplerCache;
static ID3D11Buffer* g_psCB;
struct PSCB { float sc0[8][4], sc1[8][4], fc0[4], fc1[4], tfactor[4], alphaTest[4], uvScale[4][4], bumpEnv[4][4], fogColor[4], colorKey[4][4], shadow[4][4]; };

static DWORD* Tss()
{
    if (!g_tss) { uint32_t a = XdkVariable("D3D_g_DeferredTextureState"); g_tss = a ? (DWORD*)(uintptr_t)a : g_tssLocal; }
    return g_tss;
}
void RenderSetTextureStageState(DWORD stage, DWORD index, DWORD value) { if (stage < 4 && index < 32) Tss()[stage * 32 + index] = value; }
void RenderDefaultTextureStates()
{
    DWORD* t = Tss();
    for (int s = 0; s < 4; s++) {
        DWORD* x = t + s * 32;
        x[0] = x[1] = x[2] = 1;          // ADDRESSU/V/W = WRAP
        x[3] = x[4] = 2; x[5] = 0;       // MAG/MIN LINEAR, MIP NONE (Xbox titles set these explicitly)
        x[12] = s ? 1 : 4;               // COLOROP: MODULATE / DISABLE
        x[14] = 2; x[15] = 1;            // COLORARG1 TEXTURE, COLORARG2 CURRENT
        x[16] = s ? 1 : 2;               // ALPHAOP: SELECTARG1 / DISABLE
        x[18] = 2; x[19] = 1;
        x[20] = 1;                       // RESULTARG CURRENT
        x[28] = s;                       // TEXCOORDINDEX
    }
}
static void ColorToFloat(DWORD c, float* f) { f[0] = ((c >> 16) & 255) / 255.f; f[1] = ((c >> 8) & 255) / 255.f; f[2] = (c & 255) / 255.f; f[3] = (c >> 24) / 255.f; }

// Stage constants: the definition's values, replaced by D3D constants for stages mapped to them.
static void ResolvePsConstants()
{
    for (int i = 0; i < 8; i++) {
        DWORD m0 = (g_psDef[PSD_C0MAP] >> (i * 4)) & 15, m1 = (g_psDef[PSD_C1MAP] >> (i * 4)) & 15;
        if (m0 < 8 && g_psConstSet[m0]) memcpy(g_sc0[i], g_psConst[m0], 16); else ColorToFloat(g_psDef[PSD_CONST0 + i], g_sc0[i]);
        if (m1 < 8 && g_psConstSet[m1]) memcpy(g_sc1[i], g_psConst[m1], 16); else ColorToFloat(g_psDef[PSD_CONST1 + i], g_sc1[i]);
    }
    DWORD f0 = g_psDef[PSD_FINALMAP] & 15, f1 = (g_psDef[PSD_FINALMAP] >> 4) & 15;
    if (f0 < 8 && g_psConstSet[f0]) memcpy(g_fc0, g_psConst[f0], 16); else ColorToFloat(g_psDef[PSD_FINAL_C0], g_fc0);
    if (f1 < 8 && g_psConstSet[f1]) memcpy(g_fc1, g_psConst[f1], 16); else ColorToFloat(g_psDef[PSD_FINAL_C1], g_fc1);
}
void RenderSetPixelShaderDef(const DWORD* def)
{
    g_psOn = def != nullptr && MemReadable(def, PSD_DWORDS * 4);
    if (!g_psOn) return;
    memcpy(g_psDef, def, sizeof g_psDef);
    ResolvePsConstants();
    static std::unordered_map<std::string, bool> logged;
    std::string k((const char*)def, 60 * 4);
    if (logged.size() < 400 && !logged[k]) { logged[k] = true; Log("render: pixel shader #%u %s", (unsigned)logged.size(), PshDescribe(def).c_str()); }
}
void RenderSetPixelShaderConstant(DWORD reg, const float* data, DWORD count)
{
    for (DWORD i = 0; i < count && reg + i < 8; i++) { memcpy(g_psConst[reg + i], data + i * 4, 16); g_psConstSet[reg + i] = true; }
    if (g_psOn) ResolvePsConstants();
}

static ID3D11PixelShader* CurrentPixelShader(DWORD boundMask)
{
    std::string key;
    if (g_psOn) {
        key = "C";
        for (int i = 0; i < PSD_DWORDS; i++) {
            if ((i >= PSD_CONST0 && i < PSD_CONST1 + 8) || i == PSD_FINAL_C0 || i == PSD_FINAL_C1 || i >= PSD_C0MAP) continue;
            key.append((const char*)&g_psDef[i], 4);
        }
        for (int st = 0; st < 4; st++) { DWORD k = (Tss()[st * 32 + 9] & 3) | (Tss()[st * 32 + 11] & 4); key.append((const char*)&k, 4); }
    } else {
        key = "F";
        const DWORD* t = Tss();
        for (int st = 0; st < 4; st++) {
            const DWORD* x = t + st * 32;
            for (int i = 12; i <= 20; i++) key.append((const char*)&x[i], 4);
            DWORD k = (x[9] & 3) | (x[11] & 4); key.append((const char*)&k, 4);
            key.append((const char*)&x[28], 4);
            if (x[12] <= 1) break;
        }
        key.append((const char*)&boundMask, 4);
    }
    auto it = g_psCache.find(key);
    if (it != g_psCache.end()) return it->second;
    ProfScope prof(2);
    std::string src = g_psOn ? PshCombinersToHlsl(g_psDef, Tss()) : PshFixedToHlsl(Tss(), boundMask);
    ID3DBlob *code = nullptr, *err = nullptr;
    ID3D11PixelShader* ps = nullptr;
    if (SUCCEEDED(CachedCompile(src.c_str(), src.size(), "xpsh", nullptr, nullptr, "main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &code, &err))) {
        g_dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps);
        code->Release();
    } else {
        Log("render: pixel shader compile failed: %s\n%s", err ? (const char*)err->GetBufferPointer() : "?", src.c_str());
    }
    if (err) err->Release();
    g_psCache[key] = ps;
    return ps;
}

static D3D11_TEXTURE_ADDRESS_MODE XAddr(DWORD a)
{
    switch (a) {
    case 2: return D3D11_TEXTURE_ADDRESS_MIRROR;
    case 3: case 5: return D3D11_TEXTURE_ADDRESS_CLAMP;
    case 4: return D3D11_TEXTURE_ADDRESS_BORDER;
    default: return D3D11_TEXTURE_ADDRESS_WRAP;
    }
}
// Xbox D3DTSS: ADDRESSU/V/W 0-2, MAGFILTER 3, MINFILTER 4, MIPFILTER 5, MIPMAPLODBIAS 6 (float), MAXMIPLEVEL 7,
// MAXANISOTROPY 8, ..., BORDERCOLOR 29. Filters: POINT 1, LINEAR 2, ANISOTROPIC 3, QUINCUNX 4, GAUSSIANCUBIC 5.
static ID3D11SamplerState* StageSampler(int st)
{
    const DWORD* x = Tss() + st * 32;
    static int anisoOverride = getenv("TOPSPIN_ANISO") ? atoi(getenv("TOPSPIN_ANISO")) : 0;   // PC option: force N x
    uint64_t key = (x[0] & 7) | ((x[1] & 7) << 3) | ((x[2] & 7) << 6) | ((x[3] & 7) << 9) | ((x[4] & 7) << 12) | ((x[5] & 7) << 15) |
                   ((uint64_t)(x[7] & 15) << 18) | ((uint64_t)(x[8] & 31) << 22) | ((uint64_t)x[29] << 32);
    uint64_t key2 = x[6];   // LOD bias bits
    ID3D11SamplerState*& ss = g_samplerCache[key ^ (key2 * 0x9E3779B97F4A7C15ull)];
    if (!ss) {
        D3D11_SAMPLER_DESC d = {};
        bool linMag = x[3] >= 2, linMin = x[4] >= 2, mip = x[5] != 0, linMip = x[5] >= 2;
        DWORD aniso = x[8] ? x[8] : 1;
        if (anisoOverride > 1 && mip) aniso = anisoOverride;
        if ((x[3] == 3 || x[4] == 3 || (anisoOverride > 1 && mip && linMin)) && aniso > 1) { d.Filter = D3D11_FILTER_ANISOTROPIC; d.MaxAnisotropy = aniso > 16 ? 16 : aniso; }
        else d.Filter = (D3D11_FILTER)((linMin ? 0x10 : 0) | (linMag ? 0x4 : 0) | (linMip ? 0x1 : 0));
        d.AddressU = XAddr(x[0]); d.AddressV = XAddr(x[1]); d.AddressW = XAddr(x[2]);
        ColorToFloat(x[29], d.BorderColor);
        static bool lod0 = getenv("TOPSPIN_FORCE_LOD0") != nullptr;   // diagnostics: sample only mip level 0
        float bias; memcpy(&bias, &x[6], 4);
        if (!(bias > -16.f && bias < 16.f)) bias = 0;
        d.MipLODBias = bias;
        d.MinLOD = (float)(x[7] & 15);   // MAXMIPLEVEL = most detailed level allowed
        d.MaxLOD = mip && !lod0 ? D3D11_FLOAT32_MAX : d.MinLOD;
        g_dev->CreateSamplerState(&d, &ss);
        static int logged;
        if (logged++ < 40) Log("render: sampler stage %d addr %lu/%lu filt mag %lu min %lu mip %lu lodbias %.2f maxmip %lu aniso %lu", st, x[0], x[1], x[3], x[4], x[5], bias, x[7], x[8]);
    }
    return ss;
}

// Binds pixel shader, its constants, textures and samplers for the current state. Returns false if no shader.
static bool BindPixelStage()
{
    DWORD bound = 0;
    for (int i = 0; i < 4; i++) if (g_boundSrv[i]) bound |= 1u << i;
    ID3D11PixelShader* ps = CurrentPixelShader(bound);
    if (!ps) return false;
    PSCB cb = {};
    memcpy(cb.sc0, g_sc0, sizeof g_sc0); memcpy(cb.sc1, g_sc1, sizeof g_sc1); memcpy(cb.fc0, g_fc0, 16); memcpy(cb.fc1, g_fc1, 16);
    ColorToFloat(RS(RS_TEXTUREFACTOR), cb.tfactor);
    cb.alphaTest[0] = RS(RS_ALPHATESTENABLE) ? 1.f : 0.f;
    cb.alphaTest[1] = (RS(RS_ALPHAREF) & 255) / 255.f;
    cb.alphaTest[2] = (float)(RS(RS_ALPHAFUNC) & 7);
    const DWORD* t = Tss();
    ID3D11SamplerState* smp[4];
    for (int i = 0; i < 4; i++) {
        cb.uvScale[i][0] = g_uvScale[i][0]; cb.uvScale[i][1] = g_uvScale[i][1]; cb.uvScale[i][2] = g_boundSrv[i] ? 1.f : 0.f;
        if (g_stageDepthInv[i] > 0 && g_boundSrv[i]) {
            cb.shadow[i][0] = 1; cb.shadow[i][1] = g_stageDepthInv[i]; cb.shadow[i][2] = (float)(RS(RS_SHADOWFUNC) & 7);
        } else if (g_stageDepthInv[i] < 0 && g_boundSrv[i]) {
            cb.shadow[i][0] = 2;   // depth buffer viewed as colour
        }
        for (int k = 0; k < 4; k++) cb.bumpEnv[i][k] = *(const float*)&t[i * 32 + 22 + k];
        smp[i] = StageSampler(i);
    }
    ColorToFloat(RS(138), cb.fogColor);
    for (int i = 0; i < 4; i++) ColorToFloat(t[i * 32 + 30], cb.colorKey[i]);
    if (!g_psCB) {
        D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = sizeof(PSCB); bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        g_dev->CreateBuffer(&bd, nullptr, &g_psCB);
    }
    D3D11_MAPPED_SUBRESOURCE m;
    g_ctx->Map(g_psCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, &cb, sizeof cb); g_ctx->Unmap(g_psCB, 0);
    g_ctx->PSSetShader(ps, nullptr, 0);
    g_ctx->PSSetConstantBuffers(1, 1, &g_psCB);
    g_ctx->PSSetShaderResources(0, 4, g_boundSrv);
    g_ctx->PSSetSamplers(0, 4, smp);
    return true;
}

// ------------------------------------------------------------------ primitive conversion
// Xbox D3DPRIMITIVETYPE: 1 points, 2 lines, 3 line loop, 4 line strip, 5 tri list, 6 tri strip, 7 fan,
// 8 quad list, 9 quad strip, 10 polygon. Everything becomes point/line/triangle lists.
static D3D11_PRIMITIVE_TOPOLOGY BuildIndices(DWORD prim, DWORD n, std::vector<uint32_t>& out)
{
    out.clear();
    switch (prim) {
    case 1: for (DWORD i = 0; i < n; i++) out.push_back(i); return D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
    case 2: for (DWORD i = 0; i + 1 < n; i += 2) { out.push_back(i); out.push_back(i + 1); } return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    case 3: case 4:
        for (DWORD i = 0; i + 1 < n; i++) { out.push_back(i); out.push_back(i + 1); }
        if (prim == 3 && n > 2) { out.push_back(n - 1); out.push_back(0); }
        return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    case 5: for (DWORD i = 0; i + 2 < n; i += 3) { out.push_back(i); out.push_back(i + 1); out.push_back(i + 2); } break;
    case 6: for (DWORD i = 0; i + 2 < n; i++) {
                if (i & 1) { out.push_back(i + 1); out.push_back(i); out.push_back(i + 2); }
                else { out.push_back(i); out.push_back(i + 1); out.push_back(i + 2); } }
            break;
    case 7: case 10: for (DWORD i = 1; i + 1 < n; i++) { out.push_back(0); out.push_back(i); out.push_back(i + 1); } break;
    case 8: for (DWORD i = 0; i + 3 < n; i += 4) {
                out.push_back(i); out.push_back(i + 1); out.push_back(i + 2);
                out.push_back(i); out.push_back(i + 2); out.push_back(i + 3); }
            break;
    case 9: for (DWORD i = 0; i + 3 < n; i += 2) {
                out.push_back(i); out.push_back(i + 1); out.push_back(i + 2);
                out.push_back(i + 1); out.push_back(i + 3); out.push_back(i + 2); }
            break;
    }
    return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
}

// ------------------------------------------------------------------ draws
static std::map<DWORD, bool> g_unsupportedFvf;

// Fixed-function transforms (D3DDevice_SetTransform). Xbox D3DTRANSFORMSTATETYPE is compacted:
// VIEW = 0, PROJECTION = 1, TEXTURE0..3 = 2..5, WORLD..WORLD3 = 6..9.
static float g_xf[10][16];
void RenderSetTransform(DWORD state, const float* m)
{
    if (state >= 10 || !m) return;
    memcpy(g_xf[state], m, 64);
    static bool seen[10]; if (!seen[state]) { seen[state] = true; Log("render: SetTransform state %lu first set", state); }
}
static void MatMul(const float* a, const float* b, float* o)   // row-vector convention (D3D): o = a * b
{
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++)
        o[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c] + a[r * 4 + 3] * b[3 * 4 + c];
}


// TOPSPIN_PROBE: in pdump frames, read the back buffer back after every draw and log the draws that changed many
// pixels (count, bounding box, average colour): finds which draw paints a given artefact. Slow; diagnostics only.
static bool g_probeOn = getenv("TOPSPIN_PROBE") != nullptr;
static ID3D11Texture2D* g_probeTex;
static std::vector<uint32_t> g_probePrev;
static UINT g_probeW, g_probeH;
static int g_probeDraw;
static bool ProbeGrab(std::vector<uint32_t>& out)
{
    if (!g_curRtv) return false;
    ID3D11Resource* r = nullptr; g_curRtv->GetResource(&r);
    ID3D11Texture2D* t = nullptr; r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t); r->Release();
    if (!t) return false;
    D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
    if (d.SampleDesc.Count != 1) { t->Release(); return false; }
    if (g_probeTex) { D3D11_TEXTURE2D_DESC pd; g_probeTex->GetDesc(&pd); if (pd.Width != d.Width || pd.Height != d.Height || pd.Format != d.Format) { g_probeTex->Release(); g_probeTex = nullptr; } }
    if (!g_probeTex) {
        D3D11_TEXTURE2D_DESC sd = d; sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0; sd.MipLevels = 1; sd.ArraySize = 1;
        if (FAILED(g_dev->CreateTexture2D(&sd, nullptr, &g_probeTex))) { t->Release(); return false; }
    }
    g_ctx->CopySubresourceRegion(g_probeTex, 0, 0, 0, 0, t, 0, nullptr); t->Release();
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(g_ctx->Map(g_probeTex, 0, D3D11_MAP_READ, 0, &m))) return false;
    g_probeW = d.Width; g_probeH = d.Height; out.resize((size_t)d.Width * d.Height);
    for (UINT y = 0; y < d.Height; y++) memcpy(&out[(size_t)y * d.Width], (const uint8_t*)m.pData + (size_t)y * m.RowPitch, d.Width * 4);
    g_ctx->Unmap(g_probeTex, 0);
    return true;
}
static void ProbeDrawIndexed(UINT n, const char* what, DWORD id)
{
    bool probe = g_probeOn && g_powerDumpThis && g_curRtv == GfxBackBuffer();
    if (probe && g_probePrev.empty()) ProbeGrab(g_probePrev);
    g_ctx->DrawIndexed(n, 0, 0);
    if (!probe) return;
    std::vector<uint32_t> now;
    if (!ProbeGrab(now) || now.size() != g_probePrev.size()) { g_probePrev.clear(); return; }
    int changed = 0, x0 = 99999, y0 = 99999, x1 = -1, y1 = -1; double sr = 0, sg = 0, sb = 0;
    for (UINT y = 0; y < g_probeH; y++) for (UINT x = 0; x < g_probeW; x++) {
        uint32_t a = now[(size_t)y * g_probeW + x];
        if (a == g_probePrev[(size_t)y * g_probeW + x]) continue;
        changed++; if ((int)x < x0) x0 = x; if ((int)x > x1) x1 = x; if ((int)y < y0) y0 = y; if ((int)y > y1) y1 = y;
        sb += a & 255; sg += (a >> 8) & 255; sr += (a >> 16) & 255;
    }
    g_probeDraw++;
    if (changed >= 150) Log("probe: f%lu #%d %s %lx changed %d bbox %d,%d-%d,%d avg %02x%02x%02x", g_renderFrame, g_probeDraw, what, id, changed, x0, y0, x1, y1,
                           (int)(sr / changed), (int)(sg / changed), (int)(sb / changed));
    g_probePrev.swap(now);
}

bool RenderDrawUP(DWORD fvf, DWORD prim, DWORD count, const void* data, DWORD stride, const WORD* indices)
{
    if (!g_vsRhw || !data || !count) return false;
    DWORD posType = fvf & 0x00E;
    // XYZRHW (pre-transformed) or XYZ through the fixed-function transform (World * View * Projection + viewport).
    // Blended positions (XYZB1..4) are not supported yet.
    bool xyz = posType == 0x002;
    if (posType != 0x004 && !xyz) {
        if (!g_unsupportedFvf[fvf]) { g_unsupportedFvf[fvf] = true; Log("render: FVF %08lx not supported yet (blended positions)", fvf); }
        return false;
    }
    float wvp[16], wv[16];
    if (xyz) {
        static bool logged; if (!logged) { logged = true; Log("render: fixed-function transform in use (fvf %lx)", fvf); }
        MatMul(g_xf[6], g_xf[0], wv);
        MatMul(wv, g_xf[1], wvp);
    }
    // FVF layout
    DWORD off = xyz ? 12 : 16;
    if (fvf & 0x010) off += 12;           // normal
    if (fvf & 0x020) off += 4;            // point size
    int diffuseOff = (fvf & 0x040) ? (int)off : -1; if (fvf & 0x040) off += 4;
    int specOff = (fvf & 0x080) ? (int)off : -1; if (fvf & 0x080) off += 4;
    // texture coordinate sets: D3DFVF_TEXCOORDSIZEn (bits 16 + 2n: 0 = 2D, 1 = 3D, 2 = 4D, 3 = 1D); missing components
    // are 0 (w = 1, like the hardware)
    DWORD texCount = (fvf >> 8) & 0xF;
    int uvSet[4] = { -1, -1, -1, -1 }, uvDim[4] = { 2, 2, 2, 2 };
    for (DWORD t = 0; t < texCount && t < 8; t++) {
        static const int dims[4] = { 2, 3, 4, 1 };
        int dim = dims[(fvf >> (16 + 2 * t)) & 3];
        if (t < 4) { uvSet[t] = (int)off; uvDim[t] = dim; }
        off += dim * 4;
    }
    if (!stride) stride = off;

    // vertex count actually referenced
    std::vector<uint32_t> idx;
    D3D11_PRIMITIVE_TOPOLOGY topo = BuildIndices(prim, count, idx);
    if (idx.empty()) return true;
    DWORD nverts = count;
    if (indices) {
        DWORD maxv = 0;
        for (auto& i : idx) { i = indices[i]; if (i > maxv) maxv = i; }
        nverts = maxv + 1;
    }

    std::vector<Vtx> v(nverts);
    std::vector<uint8_t> behind;   // fixed-function transform: vertices behind the eye (w <= 0)
    if (xyz) behind.assign(nverts, 0);
    const uint8_t* p = (const uint8_t*)data;
    for (DWORD i = 0; i < nverts; i++, p += stride) {
        const float* f = (const float*)p;
        if (xyz) {
            float c[4];
            for (int k = 0; k < 4; k++) c[k] = f[0] * wvp[k] + f[1] * wvp[4 + k] + f[2] * wvp[8 + k] + wvp[12 + k];
            if (c[3] <= 1e-4f) behind[i] = 1;
            float w = c[3] > 1e-4f ? c[3] : 1e-4f;
            v[i].pos[0] = g_vpRect[0] + (c[0] / w * 0.5f + 0.5f) * g_vpRect[2];
            v[i].pos[1] = g_vpRect[1] + (0.5f - c[1] / w * 0.5f) * g_vpRect[3];
            v[i].pos[2] = g_vpRect[4] + c[2] / w * (g_vpRect[5] - g_vpRect[4]);
            v[i].pos[3] = 1.0f / w;
        } else {
            v[i].pos[0] = f[0]; v[i].pos[1] = f[1];
            float z = f[2]; if (z > 1.0f) z /= 16777215.0f;   // Xbox screen-space Z is in depth-buffer units (D24)
            v[i].pos[2] = z; v[i].pos[3] = f[3];
        }
        if (diffuseOff >= 0) {
            DWORD c = *(const DWORD*)(p + diffuseOff);
            v[i].col[0] = ((c >> 16) & 255) / 255.f; v[i].col[1] = ((c >> 8) & 255) / 255.f; v[i].col[2] = (c & 255) / 255.f; v[i].col[3] = (c >> 24) / 255.f;
        } else v[i].col[0] = v[i].col[1] = v[i].col[2] = v[i].col[3] = 1.0f;
        float* uvDst[4] = { v[i].uv0, v[i].uv1, v[i].uv2, v[i].uv3 };
        for (int t = 0; t < 4; t++) {
            if (uvSet[t] >= 0) {
                const float* q = (const float*)(p + uvSet[t]);
                for (int c = 0; c < 4; c++) uvDst[t][c] = c < uvDim[t] ? q[c] : (c == 3 ? 1.0f : 0.0f);
            }
            else if (t) memcpy(uvDst[t], uvDst[t - 1], 16);   // unused sets repeat the previous one
            else { uvDst[t][0] = uvDst[t][1] = uvDst[t][2] = 0; uvDst[t][3] = 1; }
        }
        if (specOff >= 0) {
            DWORD c = *(const DWORD*)(p + specOff);
            v[i].spec[0] = ((c >> 16) & 255) / 255.f; v[i].spec[1] = ((c >> 8) & 255) / 255.f; v[i].spec[2] = (c & 255) / 255.f; v[i].spec[3] = (c >> 24) / 255.f;
        } else v[i].spec[0] = v[i].spec[1] = v[i].spec[2] = v[i].spec[3] = 0.0f;
    }

    if (xyz && topo == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) {
        // no near-plane clipping yet: drop triangles with a vertex behind the eye (they would project as huge
        // streaks across the screen); the rest is unaffected
        size_t o = 0;
        for (size_t t = 0; t + 2 < idx.size(); t += 3)
            if (!behind[idx[t]] && !behind[idx[t + 1]] && !behind[idx[t + 2]]) { idx[o] = idx[t]; idx[o + 1] = idx[t + 1]; idx[o + 2] = idx[t + 2]; o += 3; }
        idx.resize(o);
        if (idx.empty()) return true;
    }
    D3D11_MAPPED_SUBRESOURCE m;
    UINT vOff = RingUpload(g_vring, v.data(), (UINT)(v.size() * sizeof(Vtx)), sizeof(Vtx));
    UINT iOff = RingUpload(g_iring, idx.data(), (UINT)(idx.size() * 4), 4);

    CBData cb = {};
    // pixels -> NDC of the CURRENT target (offscreen post-effect targets are 320x240 / 160x120, not the back buffer size)
    cb.screen[0] = 2.0f / (g_curW ? g_curW : GfxWidth()); cb.screen[1] = 2.0f / (g_curH ? g_curH : GfxHeight());
    cb.alphaTest[0] = RS(RS_ALPHATESTENABLE) ? 1.f : 0.f;
    cb.alphaTest[1] = (RS(RS_ALPHAREF) & 255) / 255.f;
    cb.alphaTest[2] = (float)(RS(RS_ALPHAFUNC) & 7);
    cb.texOn[0] = g_boundSrv[0] ? 1.f : 0.f;
    cb.texOn[2] = g_uvScale[0][0]; cb.texOn[3] = g_uvScale[0][1];
    g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, &cb, sizeof cb); g_ctx->Unmap(g_cb, 0);

    ApplyStates(true);
    static bool force = getenv("TOPSPIN_DEBUG_FORCE") != nullptr;
    if (force) {   // neutral states: isolates state-translation problems from geometry/texture problems
        static ID3D11BlendState* nb; static ID3D11DepthStencilState* nd; static ID3D11RasterizerState* nr;
        if (!nb) {
            D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 0xF; g_dev->CreateBlendState(&b, &nb);
            D3D11_DEPTH_STENCIL_DESC d = {}; g_dev->CreateDepthStencilState(&d, &nd);
            D3D11_RASTERIZER_DESC r = {}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = FALSE; g_dev->CreateRasterizerState(&r, &nr);
        }
        g_ctx->OMSetBlendState(nb, nullptr, 0xFFFFFFFF); g_ctx->OMSetDepthStencilState(nd, 0); g_ctx->RSSetState(nr);
        cb.alphaTest[0] = 0;
        g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, &cb, sizeof cb); g_ctx->Unmap(g_cb, 0);
    }
    if (g_powerDumpThis) {
        Log("pdump: UP fvf %lx prim %lu count %lu target %lux%lu%s | blend %lu %lx/%lx op %lx zen %lu zw %lu cw %08lx at %lu/%lx/%lx", fvf, prim, count, g_curW, g_curH,
            g_curRtv == GfxBackBuffer() ? " BACK" : "", RS(RS_ALPHABLENDENABLE), RS(RS_SRCBLEND), RS(RS_DESTBLEND), RS(RS_BLENDOP), RS(RS_ZENABLE), RS(RS_ZWRITEENABLE),
            RS(RS_COLORWRITEENABLE), RS(RS_ALPHATESTENABLE), RS(RS_ALPHAFUNC), RS(RS_ALPHAREF));
        for (int s = 0; s < 4; s++) if (g_boundData[s] || g_boundSrv[s])
            Log("pdump:   tex%d data %08lx fmt %08lx srv %p uvs %g %g depthInv %g", s, g_boundData[s], g_boundFmt[s], g_boundSrv[s], g_uvScale[s][0], g_uvScale[s][1], g_stageDepthInv[s]);
        Log("pdump:   ps %s", g_psOn ? PshDescribe(g_psDef).c_str() : "fixed");
        for (DWORD i = 0; i < nverts && i < 4; i++)
            Log("pdump:   v%lu pos %.1f %.1f %.4f %.4f col %.2f %.2f %.2f %.2f uv0 %.3f %.3f uv1 %.3f %.3f %.3f uv2 %.3f %.3f %.3f", i, v[i].pos[0], v[i].pos[1], v[i].pos[2], v[i].pos[3],
                v[i].col[0], v[i].col[1], v[i].col[2], v[i].col[3], v[i].uv0[0], v[i].uv0[1], v[i].uv1[0], v[i].uv1[1], v[i].uv1[2], v[i].uv2[0], v[i].uv2[1], v[i].uv2[2]);
    }
    static int logged;
    static std::map<uint64_t, bool> seenUp;   // one log per (fvf, prim, texture data, format)
    uint64_t upKey = ((uint64_t)fvf << 48) ^ ((uint64_t)prim << 40) ^ ((uint64_t)g_boundData[0] << 8) ^ g_boundFmt[0];
    if (logged < 60 && !seenUp[upKey]) {
        logged++; seenUp[upKey] = true;
        Log("render: UP draw tex0 data %08lx fmt %08lx", g_boundData[0], g_boundFmt[0]);
        Log("render: UP draw fvf %lx prim %lu count %lu stride %lu idx %d tex %p | blend %lu %lx/%lx zen %lu zfunc %lx zw %lu cull %lx cw %08lx at %lu/%lx/%lx",
            fvf, prim, count, stride, indices != nullptr, g_boundSrv[0], RS(RS_ALPHABLENDENABLE), RS(RS_SRCBLEND), RS(RS_DESTBLEND),
            RS(RS_ZENABLE), RS(RS_ZFUNC), RS(RS_ZWRITEENABLE), RS(RS_CULLMODE), RS(RS_COLORWRITEENABLE),
            RS(RS_ALPHATESTENABLE), RS(RS_ALPHAFUNC), RS(RS_ALPHAREF));
        for (DWORD i = 0; i < nverts && i < 4; i++)
            Log("render:   v%lu pos %.1f %.1f %.4f %.4f col %.2f %.2f %.2f %.2f uv %.3f %.3f", i, v[i].pos[0], v[i].pos[1], v[i].pos[2], v[i].pos[3],
                v[i].col[0], v[i].col[1], v[i].col[2], v[i].col[3], v[i].uv0[0], v[i].uv0[1]);
    }
    UINT vstride = sizeof(Vtx), voff = vOff;
    g_ctx->IASetInputLayout(g_layout);
    g_ctx->IASetVertexBuffers(0, 1, &g_vring.buf, &vstride, &voff);
    g_ctx->IASetIndexBuffer(g_iring.buf, DXGI_FORMAT_R32_UINT, iOff);
    g_ctx->IASetPrimitiveTopology(topo);
    g_ctx->VSSetShader(g_vsRhw, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    if (force || !BindPixelStage()) {
        g_ctx->PSSetShader(g_ps, nullptr, 0);
        g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
        g_ctx->PSSetShaderResources(0, 1, &g_boundSrv[0]);
        g_ctx->PSSetSamplers(0, 1, &g_sampler);
    }
    ProbeDrawIndexed((UINT)idx.size(), "UP", fvf);
    return true;
}

struct VBEntry { ID3D11Buffer* buf; uint32_t hash; DWORD lastFrame; };
static std::unordered_map<uint64_t, VBEntry> g_vbCache;
// Overlay surfaces (fullscreen XMV videos) are composited on top of the frame by the Xbox video scaler;
// here they are drawn as a textured quad into the back buffer right before Present.
void RenderDrawOverlay(const void* surface, const LONG* src, const LONG* dst)
{
    if (!g_dev || !surface || !g_vsRhw) return;
    // keep the title's stage-0 binding: the overlay is not part of its state
    ID3D11ShaderResourceView* keepSrv = g_boundSrv[0]; float keepUv[2] = { g_uvScale[0][0], g_uvScale[0][1] };
    DWORD keepData = g_boundData[0], keepFmt = g_boundFmt[0]; float keepDepth = g_stageDepthInv[0];
    RenderSetTexture(0, surface);
    ID3D11ShaderResourceView* srv = g_boundSrv[0];
    float uw = g_uvScale[0][0], uh = g_uvScale[0][1];
    g_boundSrv[0] = keepSrv; g_uvScale[0][0] = keepUv[0]; g_uvScale[0][1] = keepUv[1]; g_boundData[0] = keepData; g_boundFmt[0] = keepFmt; g_stageDepthInv[0] = keepDepth;
    if (!srv) return;
    XTexDesc d; if (!XTexDescribe(surface, &d)) return;
    float sl = 0, st = 0, sr = (float)d.width, sb = (float)d.height;
    if (src) { sl = (float)src[0]; st = (float)src[1]; sr = (float)src[2]; sb = (float)src[3]; }
    float dl = 0, dt = 0, dr = (float)GfxWidth(), db = (float)GfxHeight();
    if (dst && dst[2] > dst[0] && dst[3] > dst[1]) { dl = (float)dst[0]; dt = (float)dst[1]; dr = (float)dst[2]; db = (float)dst[3]; }
    // uvScale converts texel coordinates (linear YUY2 surfaces) to normalized ones
    if (uw == 1.0f && uh == 1.0f) { uw = 1.0f / d.width; uh = 1.0f / d.height; }
    Vtx v[4] = {};
    float px[4] = { dl, dr, dl, dr }, py[4] = { dt, dt, db, db }, tu[4] = { sl, sr, sl, sr }, tv[4] = { st, st, sb, sb };
    for (int i = 0; i < 4; i++) {
        v[i].pos[0] = px[i] - 0.5f; v[i].pos[1] = py[i] - 0.5f; v[i].pos[2] = 0; v[i].pos[3] = 1;
        v[i].col[0] = v[i].col[1] = v[i].col[2] = v[i].col[3] = 1;
        v[i].uv0[0] = tu[i]; v[i].uv0[1] = tv[i]; v[i].uv0[3] = 1;
    }
    UINT vOff = RingUpload(g_vring, v, sizeof v, sizeof(Vtx));
    static ID3D11BlendState* nb; static ID3D11DepthStencilState* nd; static ID3D11RasterizerState* nr;
    if (!nb) {
        D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 0xF; g_dev->CreateBlendState(&b, &nb);
        D3D11_DEPTH_STENCIL_DESC ds = {}; g_dev->CreateDepthStencilState(&ds, &nd);
        D3D11_RASTERIZER_DESC r = {}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = FALSE; g_dev->CreateRasterizerState(&r, &nr);
    }
    CBData cb = {};
    cb.screen[0] = 2.0f / GfxWidth(); cb.screen[1] = 2.0f / GfxHeight();
    cb.texOn[0] = 1; cb.texOn[2] = uw; cb.texOn[3] = uh;
    D3D11_MAPPED_SUBRESOURCE m;
    g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, &cb, sizeof cb); g_ctx->Unmap(g_cb, 0);
    ID3D11RenderTargetView* bb = GfxBackBuffer();
    g_ctx->OMSetRenderTargets(1, &bb, nullptr);
    D3D11_VIEWPORT vp = { 0, 0, (float)(GfxWidth() * GfxScale()), (float)(GfxHeight() * GfxScale()), 0, 1 };
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->OMSetBlendState(nb, nullptr, 0xFFFFFFFF); g_ctx->OMSetDepthStencilState(nd, 0); g_ctx->RSSetState(nr);
    UINT stride = sizeof(Vtx);
    g_ctx->IASetInputLayout(g_layout);
    g_ctx->IASetVertexBuffers(0, 1, &g_vring.buf, &stride, &vOff);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(g_vsRhw, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShader(g_ps, nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
    g_ctx->PSSetShaderResources(0, 1, &srv);
    g_ctx->PSSetSamplers(0, 1, &g_sampler);
    g_ctx->Draw(4, 0);
    g_ctx->OMSetRenderTargets(1, &g_curRtv, g_curDsv);   // the title's target stays current
}

void RenderFrameEnd()
{
    if (g_powerDumpThis && !g_pdumpLogOnly) {
        char pre[32]; sprintf(pre, "pdump%05lu", g_renderFrame);
        DumpRenderTargets(pre);
        GfxSaveScreenshotNow();
        Log("pdump: end of frame %lu", g_renderFrame);
    }
    if (!g_bbColorCleared) {
        static int n; if (n++ < 40) Log("render: frame %lu did not clear the back buffer colour", g_renderFrame);
        if (g_noClearDumpLeft > 0 && !g_powerDumpThis && g_renderFrame > 300) { g_noClearDumpLeft--; g_powerDumpThis = true; Log("pdump: ===== frame %lu (not cleared) =====", g_renderFrame); }
        else g_powerDumpThis = false;
    } else g_powerDumpThis = false;
    g_bbColorCleared = false;
    if (g_powerDumpThis && g_pdumpLogOnly && g_probeOn) GfxSaveScreenshotNow();
    g_probePrev.clear(); g_probeDraw = 0;
    g_pdumpLogOnly = g_pdumpLogOnlyNext; g_pdumpLogOnlyNext = false;
    if (g_powerDumpNext) g_powerDumpThis = true;
    g_powerDumpNext = false;
    if (g_powerDumpThis) Log("pdump: ===== frame %lu =====", g_renderFrame + 1);
    g_renderFrame++;
    static DWORD dumpRt = getenv("TOPSPIN_DUMPRT") ? atoi(getenv("TOPSPIN_DUMPRT")) : 0;
    if (dumpRt && g_renderFrame == dumpRt) DumpRenderTargets();
    if (g_profile) {
        static double last = Now();
        double now = Now(); g_profT[5] += now - last; last = now;
        if (g_renderFrame % 120 == 0) {
            std::string o; char b[64];
            for (int i = 0; i < 6; i++) { sprintf(b, " %s=%.1fms", g_profName[i], g_profT[i] / 120); o += b; g_profT[i] = 0; }
            Log("profile (per frame):%s texCreates/120f=%lu binds/f=%lu", o.c_str(), g_texCreates, g_texBinds / 120); g_texBinds = 0;
            std::string top; int n = 0;
            for (auto& kv : g_texCreateKinds) if (kv.second > 2 && n++ < 8) { top += " " + kv.first + "x" + std::to_string(kv.second); }
            if (!top.empty()) Log("profile   recreated textures:%s", top.c_str());
            g_texCreates = 0; g_texCreateKinds.clear();
        }
    }
    // drop textures unused for ~10 s
    if (g_renderFrame % 600 == 0) {
        double t0 = g_profile ? Now() : 0; size_t vb0 = g_vbCache.size(), tx0 = g_texCache.size();
        for (auto it = g_vbCache.begin(); it != g_vbCache.end();) {
            if (g_renderFrame - it->second.lastFrame > 600) { it->second.buf->Release(); it = g_vbCache.erase(it); }
            else ++it;
        }
        g_texFast.clear();
        for (auto it = g_texCache.begin(); it != g_texCache.end();) {
            if (g_renderFrame - it->second.lastFrame > 600) { if (it->second.srv) it->second.srv->Release(); it = g_texCache.erase(it); }
            else ++it;
        }
        if (g_profile) Log("profile purge f%lu: %.1f ms, vb %u -> %u, tex %u -> %u", g_renderFrame, Now() - t0,
                           (unsigned)vb0, (unsigned)g_vbCache.size(), (unsigned)tx0, (unsigned)g_texCache.size());
    }
}

// ================================================================== programmable vertex shaders
bool VshParse(const DWORD* func, std::vector<DWORD>& out, DWORD* type);
std::string VshDisassemble(const std::vector<DWORD>& prog);
std::string VshToHlsl(const std::vector<DWORD>& prog, DWORD inputMask);
DWORD VshInputMask(const std::vector<DWORD>& prog);

struct VElem { DWORD stream, offset, reg, type; };
struct XVShader {
    std::vector<DWORD> prog;
    std::vector<VElem> elems;
    std::vector<std::pair<DWORD, std::vector<float>>> constMem;   // D3DVSD_CONST blocks
    DWORD type = 0, inputMask = 0, declMask = 0;
    bool hasProgram = false, tried = false;
    int modelRows = -1;        // 1: oPos = v0 * c1..c4 (model->clip matrix in c1-c4)
    ID3D11VertexShader* vs = nullptr;
    ID3D11InputLayout* il = nullptr;
    std::vector<DWORD> regs;   // input registers fed, in layout order
};
static std::vector<XVShader*> g_vshaders;
static float g_vsConst[192][4];
static ID3D11Buffer* g_vsConstBuf;
static bool g_vsConstDirty = true;

static DWORD VdtSize(DWORD t)
{
    DWORD fmt = t & 0xF, n = t >> 4;
    switch (fmt) {
    case 2: return t == 0x72 ? 12 : n * 4;   // FLOATn / FLOAT2H
    case 0: return 4;                        // D3DCOLOR
    case 1: case 5: return n * 2;            // NORMSHORTn / SHORTn
    case 4: return n;                        // PBYTEn
    case 6: return 4;                        // NORMPACKED3
    }
    return 0;
}
static void VdtFetch(DWORD t, const uint8_t* p, float* o)
{
    o[0] = o[1] = o[2] = 0; o[3] = 1;
    DWORD fmt = t & 0xF, n = t >> 4;
    switch (fmt) {
    case 2:
        if (t == 0x72) { o[0] = ((const float*)p)[0]; o[1] = ((const float*)p)[1]; o[3] = ((const float*)p)[2]; break; }
        for (DWORD i = 0; i < n && i < 4; i++) o[i] = ((const float*)p)[i];
        break;
    case 0: o[0] = p[2] / 255.f; o[1] = p[1] / 255.f; o[2] = p[0] / 255.f; o[3] = p[3] / 255.f; break;   // BGRA bytes
    case 1: for (DWORD i = 0; i < n && i < 4; i++) { float v = ((const int16_t*)p)[i] / 32767.f; o[i] = v < -1 ? -1 : v; } break;
    case 5: for (DWORD i = 0; i < n && i < 4; i++) o[i] = ((const int16_t*)p)[i]; break;
    case 4: for (DWORD i = 0; i < n && i < 4; i++) o[i] = p[i] / 255.f; break;
    case 6: {
        DWORD v = *(const DWORD*)p;
        int x = (int)(v << 21) >> 21, y = (int)(v << 10) >> 21, z = (int)v >> 22;
        o[0] = x / 1023.f; o[1] = y / 1023.f; o[2] = z / 511.f; break;
    }
    }
}

DWORD RenderCreateVertexShader(const DWORD* decl, const DWORD* func)
{
    XVShader* s = new XVShader();
    DWORD stream = 0, offset[16] = {};
    if (decl) {
        for (int guard = 0; guard < 512 && MemReadable(decl, 4); guard++) {
            DWORD tok = *decl++;
            if (tok == 0xFFFFFFFF) break;
            DWORD kind = tok >> 29;
            if (kind == 1) { stream = tok & 0xF; }
            else if (kind == 2) {
                if (tok & 0x10000000) offset[stream] += ((tok >> 16) & 0xF) * ((tok & 0x08000000) ? 1 : 4);   // SKIP (dwords) / SKIPBYTES
                else {
                    DWORD type = (tok >> 16) & 0xFF, reg = tok & 0x1F;
                    if (reg < 16 && type != 0x02) { s->elems.push_back({ stream, offset[stream], reg, type }); s->declMask |= 1u << reg; }
                    offset[stream] += VdtSize(type);
                }
            } else if (kind == 4) {
                DWORD count = (tok >> 25) & 0xF, addr = tok & 0xFF;
                std::vector<float> v(count * 4);
                memcpy(v.data(), decl, count * 16); decl += count * 4;
                s->constMem.push_back({ addr, v });
            }
        }
    }
    if (func) s->hasProgram = VshParse(func, s->prog, &s->type);
    s->inputMask = s->hasProgram ? (VshInputMask(s->prog) & s->declMask) : 0;
    g_vshaders.push_back(s);
    DWORD handle = 0x1001 + 2 * (DWORD)(g_vshaders.size() - 1);
    static int logged;
    if (logged < 24) {
        logged++;
        std::string el;
        char b[64];
        for (auto& e : s->elems) { sprintf(b, " s%lu+%lu:v%lu/%02lx", e.stream, e.offset, e.reg, e.type); el += b; }
        Log("render: vertex shader %lx: type %lx, %u instructions, decl%s", handle, s->type, (unsigned)(s->prog.size() / 4), el.c_str());
        if (s->hasProgram) Log("render: vsh %lx\n%s", handle, VshDisassemble(s->prog).c_str());
    }
    return handle;
}
static XVShader* ShaderFromHandle(DWORD h)
{
    if (!(h & 1) || h < 0x1001) return nullptr;
    DWORD i = (h - 0x1001) / 2;
    return i < g_vshaders.size() ? g_vshaders[i] : nullptr;
}

// ------------------------------------------------------------------ NV2A program memory (136 instructions)
// LoadVertexShaderProgram/LoadVertexShader copy microcode to an address; SelectVertexShader(Direct) starts
// execution there (until the FINAL flag) with an attribute format (VAF) instead of a declaration.
static DWORD g_progMem[136 * 4];
static std::map<std::string, DWORD> g_directShaders;   // (program words + VAF) -> handle

void RenderLoadProgram(const DWORD* func, DWORD address)
{
    std::vector<DWORD> prog; DWORD type;
    if (!func || !MemReadable(func, 4)) return;
    DWORD n = func[0] >> 16;
    if (!n || address + n > 136 || !MemReadable(func, 4 + n * 16)) { Log("render: LoadVertexShaderProgram bad program (%lu instructions at %lu)", n, address); return; }
    memcpy(&g_progMem[address * 4], func + 1, n * 16);
    (void)prog; (void)type;
}
void RenderLoadShaderProgram(DWORD handle, DWORD address)
{
    XVShader* s = nullptr;
    if ((handle & 1) && handle >= 0x1001 && (handle - 0x1001) / 2 < g_vshaders.size()) s = g_vshaders[(handle - 0x1001) / 2];
    if (!s || s->prog.empty() || address * 4 + s->prog.size() > 136 * 4) return;
    memcpy(&g_progMem[address * 4], s->prog.data(), s->prog.size() * 4);
}

static DWORD SelectFromMemory(DWORD address, const std::vector<VElem>& elems, const char* what)
{
    if (address >= 136) return 0;
    std::vector<DWORD> prog;
    for (DWORD i = address; i < 136; i++) {
        prog.insert(prog.end(), &g_progMem[i * 4], &g_progMem[i * 4 + 4]);
        if (g_progMem[i * 4 + 3] & 1) break;   // FINAL
    }
    std::string key((const char*)prog.data(), prog.size() * 4);
    for (auto& e : elems) { key.append((const char*)&e, sizeof e); }
    auto it = g_directShaders.find(key);
    if (it != g_directShaders.end()) return it->second;
    XVShader* s = new XVShader();
    s->prog = prog; s->hasProgram = !prog.empty(); s->type = 0x2078;
    s->elems = elems;
    for (auto& e : elems) s->declMask |= 1u << e.reg;
    s->inputMask = VshInputMask(s->prog) & s->declMask;
    g_vshaders.push_back(s);
    DWORD handle = 0x1001 + 2 * (DWORD)(g_vshaders.size() - 1);
    g_directShaders[key] = handle;
    static int logged;
    if (logged < 40) {
        logged++;
        std::string el; char b[64];
        for (auto& e : elems) { sprintf(b, " s%lu+%lu:v%lu/%02lx", e.stream, e.offset, e.reg, e.type); el += b; }
        Log("render: %s @%lu -> shader %lx, %u instructions, attrs%s\n%s", what, address, handle, (unsigned)(prog.size() / 4), el.c_str(), VshDisassemble(prog).c_str());
    }
    return handle;
}

// D3DVERTEXATTRIBUTEFORMAT: 16 x { DWORD StreamIndex, Offset, Format; BYTE TessType, TessSource; (pad) }
// A NULL attribute format (or handle 0) keeps the current one, like the XDK: the court-lines pass of the
// stadium selects its program with pVAF = NULL after drawing the court, and got no vertex attributes at all.
static std::vector<VElem> g_curElems;
DWORD RenderSelectDirect(const DWORD* vaf, DWORD address)
{
    if (vaf && MemReadable(vaf, 256)) {
        g_curElems.clear();
        for (DWORD r = 0; r < 16; r++) {
            const DWORD* in = vaf + r * 4;
            if (in[2] != 0x02 && in[2] != 0 && VdtSize(in[2])) g_curElems.push_back({ in[0] & 15, in[1], r, in[2] });
        }
    }
    return SelectFromMemory(address, g_curElems, "SelectVertexShaderDirect");
}
DWORD RenderSelect(DWORD handle, DWORD address)
{
    XVShader* s = nullptr;
    if ((handle & 1) && handle >= 0x1001 && (handle - 0x1001) / 2 < g_vshaders.size()) s = g_vshaders[(handle - 0x1001) / 2];
    if (s) g_curElems = s->elems;
    return SelectFromMemory(address, g_curElems, "SelectVertexShader");
}

// ------------------------------------------------------------------ NV2A methods written by the title (BeginPush/EndPush)
bool RenderDrawProgrammable(DWORD handle, DWORD prim, DWORD start, DWORD count, const WORD* indices, DWORD baseVertex,
                            const uint8_t* const* streamMem, const DWORD* streamStride);
static DWORD g_curVS;            // current vertex shader handle (from the D3D hooks)
static bool  g_targetIsBack = true;
void RenderNotifyVertexShader(DWORD h) { g_curVS = h; }
void RenderNotifyTarget(bool isBackBuffer) { g_targetIsBack = isBackBuffer; }
static std::vector<DWORD> g_inline;
static DWORD g_inlinePrim;
static std::map<std::string, DWORD> g_inlineStats;
// Inline arrays carry whole vertices back to back, attributes as laid out by the current attribute format.
static DWORD FvfStride(DWORD fvf)
{
    static const DWORD pos[8] = { 0, 12, 16, 16, 20, 24, 28, 32 };   // D3DFVF_POSITION_MASK (bits 1-3): XYZ, XYZRHW, XYZB1..5
    DWORD s = pos[(fvf >> 1) & 7];
    if (fvf & 0x010) s += 12;   // normal
    if (fvf & 0x020) s += 4;    // point size
    if (fvf & 0x040) s += 4;    // diffuse
    if (fvf & 0x080) s += 4;    // specular
    static const DWORD dims[4] = { 2, 3, 4, 1 };
    for (DWORD t = 0; t < ((fvf >> 8) & 0xF); t++) s += dims[(fvf >> (16 + 2 * t)) & 3] * 4;
    return s;
}
static void DrawInline()
{
    if (g_inline.empty()) return;
    if (!(g_curVS & 1)) {
        // Fixed-function vertex format (SetVertexShader(FVF)): e.g. the ball trail (XYZ | DIFFUSE | TEX1, 24 bytes)
        DWORD stride = FvfStride(g_curVS);
        if (!stride) return;
        DWORD count = (DWORD)(g_inline.size() * 4 / stride);
        if (g_powerDumpThis) Log("pdump: INLINE fvf %lx prim %lu count %lu", g_curVS, g_inlinePrim, count);
        { static std::map<DWORD, bool> seen; if (!seen[g_curVS]) { seen[g_curVS] = true; Log("render: inline draws with FVF %lx (prim %lu, %lu vertices)", g_curVS, g_inlinePrim, count); } }
        static int otherDump = getenv("TOPSPIN_INLINEDUMP") ? atoi(getenv("TOPSPIN_INLINEDUMP")) : 0;
        if (otherDump > 0 && g_curVS != 0x142 && g_curVS != 0x104 && !g_powerDumpThis && !g_powerDumpNext) { otherDump--; g_powerDumpNext = true; }
        if (g_curVS == 0x142) { void GfxFxShots(const char*); GfxFxShots("ball trail"); }
        static int trailDump = getenv("TOPSPIN_TRAILDUMP") ? atoi(getenv("TOPSPIN_TRAILDUMP")) : 0;
        if (trailDump > 0 && g_curVS == 0x142 && !g_powerDumpThis && !g_powerDumpNext) { trailDump--; g_powerDumpNext = true; }
        // TOPSPIN_AFTERTRAIL=N: log (no files) every draw of the frame after a ball trail, N times (power-shot effects)
        static int afterTrail = getenv("TOPSPIN_AFTERTRAIL") ? atoi(getenv("TOPSPIN_AFTERTRAIL")) : 0;
        if (afterTrail > 0 && g_curVS == 0x142 && !g_powerDumpThis && !g_powerDumpNext) { afterTrail--; g_powerDumpNext = true; g_pdumpLogOnlyNext = true; }
        static int trailLog = getenv("TOPSPIN_TRAILLOG") ? atoi(getenv("TOPSPIN_TRAILLOG")) : 0;
        if (trailLog > 0 && g_curVS == 0x142) {
            trailLog--;
            const DWORD* t = Tss();
            Log("trail: prim %lu count %lu ps %d tex %08lx | st0 cop %lu %lx %lx aop %lu %lx %lx | st1 cop %lu %lx %lx aop %lu %lx %lx | blend %lu %lx/%lx at %lu zen %lu zw %lu cull %lx",
                g_inlinePrim, count, g_psOn, g_boundData[0], t[12], t[14], t[15], t[16], t[18], t[19], t[32 + 12], t[32 + 14], t[32 + 15], t[32 + 16], t[32 + 18], t[32 + 19],
                RS(RS_ALPHABLENDENABLE), RS(RS_SRCBLEND), RS(RS_DESTBLEND), RS(RS_ALPHATESTENABLE), RS(RS_ZENABLE), RS(RS_ZWRITEENABLE), RS(RS_CULLMODE));
            std::string cols; char t2[16];
            for (DWORD i = 0; i < count; i += 24) { sprintf(t2, " %08lx", g_inline[i * 6 + 3]); cols += t2; }
            const float* f0 = (const float*)&g_inline[0]; const float* f1 = (const float*)&g_inline[(count - 1) * 6];
            Log("trail:   f%lu from %g %g %g to %g %g %g cols%s", g_renderFrame, f0[0], f0[1], f0[2], f1[0], f1[1], f1[2], cols.c_str());
        }
        if (!RenderDrawUP(g_curVS, g_inlinePrim, count, g_inline.data(), stride, nullptr)) TestCount("draw inline FVF: unsupported");
        return;
    }
    XVShader* s = g_curVS >= 0x1001 && (g_curVS - 0x1001) / 2 < g_vshaders.size() ? g_vshaders[(g_curVS - 0x1001) / 2] : nullptr;
    if (!s) return;
    DWORD stride = 0;
    for (auto& e : s->elems) if (e.stream == 0 && e.offset + VdtSize(e.type) > stride) stride = e.offset + VdtSize(e.type);
    if (!stride) return;
    DWORD count = (DWORD)(g_inline.size() * 4 / stride);
    const uint8_t* mem[16] = { (const uint8_t*)g_inline.data() }; DWORD strides[16] = { stride };
    RenderDrawProgrammable(g_curVS, g_inlinePrim, 0, count, nullptr, 0, mem, strides);
}
static DWORD g_constLoad, g_progLoad;
static std::map<DWORD, DWORD> g_pushMethodStats;
static DWORD g_constBuf[4], g_constBufN, g_progBuf[4], g_progBufN;
void RenderPushMethod(DWORD method, DWORD value)
{
    if (method >= 0x0B80 && method < 0x0C00) {           // SET_TRANSFORM_CONSTANT
        g_constBuf[g_constBufN++] = value;
        if (g_constBufN == 4) { if (g_constLoad < 192) RenderSetVertexShaderConstant((int)g_constLoad, (const float*)g_constBuf, 1); g_constLoad++; g_constBufN = 0; }
        return;
    }
    if (method >= 0x0B00 && method < 0x0B80) {           // SET_TRANSFORM_PROGRAM
        g_progBuf[g_progBufN++] = value;
        if (g_progBufN == 4) { if (g_progLoad < 136) memcpy(&g_progMem[g_progLoad * 4], g_progBuf, 16); g_progLoad++; g_progBufN = 0; }
        return;
    }
    if (method == 0x1818) { g_inline.push_back(value); return; }   // INLINE_ARRAY: packed vertex data
    switch (method) {
    case 0x17FC:                                                  // SET_BEGIN_END
        if (value) { g_inlinePrim = value; g_inline.clear(); }
        else if (g_inlinePrim) { DrawInline(); g_inlinePrim = 0; }
        return;
    case 0x1EA4: g_constLoad = value; g_constBufN = 0; return;   // SET_TRANSFORM_CONSTANT_LOAD
    case 0x1E9C: g_progLoad = value; g_progBufN = 0; return;     // SET_TRANSFORM_PROGRAM_LOAD
    }
    g_pushMethodStats[method]++;
    static std::map<DWORD, bool> seenM;
    if (!seenM[method]) { seenM[method] = true; char k[48]; sprintf(k, "push method %04lx unhandled (first seen)", method); TestCount(k); }
}
void RenderPushStats()
{
    if (g_pushMethodStats.empty()) return;
    std::string out; char b[32];
    for (auto& kv : g_pushMethodStats) { sprintf(b, " %04lx:%lu", kv.first, kv.second); out += b; }
    Log("drawstats   push methods (not handled):%s", out.c_str());
    g_pushMethodStats.clear();
}

void RenderSetVertexShaderConstant(int reg, const float* data, DWORD count)
{
    for (DWORD i = 0; i < count; i++) {
        int r = reg + (int)i;
        if (r >= 0 && r < 192) memcpy(g_vsConst[r], data + i * 4, 16);
    }
    g_vsConstDirty = true;
}
void RenderGetVertexShaderConstant(int reg, float* data, DWORD count)
{
    for (DWORD i = 0; i < count; i++) { int r = reg + (int)i; if (r >= 0 && r < 192) memcpy(data + i * 4, g_vsConst[r], 16); else memset(data + i * 4, 0, 16); }
}
// Xbox D3D keeps the viewport transform in c-38 / c-37 for screen-space vertex programs.
void RenderSetViewport(const DWORD* vp)
{
    float x = (float)vp[0], y = (float)vp[1], w = (float)vp[2], h = (float)vp[3], mn = *(const float*)&vp[4], mx = *(const float*)&vp[5];
    g_vpRect[0] = x; g_vpRect[1] = y; g_vpRect[2] = w; g_vpRect[3] = h; g_vpRect[4] = mn; g_vpRect[5] = mx;
    {   // TOPSPIN_VPDUMP=N: full dump of the next frame after a small viewport on the back buffer (picture-in-picture)
        static int left = getenv("TOPSPIN_VPDUMP") ? atoi(getenv("TOPSPIN_VPDUMP")) : 0;
        if (left > 0 && !g_powerDumpThis && !g_powerDumpNext && (!g_curRtv || g_curRtv == GfxBackBuffer()) && w > 16 && w < 560 && h > 16) { left--; g_powerDumpNext = true; }
        if (g_powerDumpThis) Log("pdump: SetViewport %g %g %g %g z %g..%g", x, y, w, h, mn, mx);
    }
    const float zmax = 16777215.0f;
    float scale[4] = { w * 0.5f, -h * 0.5f, (mx - mn) * zmax, 0 }, off[4] = { x + w * 0.5f, y + h * 0.5f, mn * zmax, 0 };
    if (scale[2] == 0) scale[2] = zmax;
    RenderSetVertexShaderConstant(58, scale, 1);
    RenderSetVertexShaderConstant(59, off, 1);
}

static const char* kProgPS = R"(
struct PSIn { float4 pos : SV_Position; float4 d0 : COLOR0; float4 d1 : COLOR1; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; float fog : FOG; };
cbuffer CB : register(b0) { float4 screen; float4 alphaTest; float4 texOn; };
Texture2D tex0 : register(t0);
SamplerState smp0 : register(s0);
bool Cmp(float a, float b, int f) {
    if (f == 0) return false; if (f == 1) return a < b; if (f == 2) return a == b; if (f == 3) return a <= b;
    if (f == 4) return a > b; if (f == 5) return a != b; if (f == 6) return a >= b; return true;
}
float4 main(PSIn i) : SV_Target {
    float4 c = i.d0;
    if (texOn.x > 0) c *= tex0.Sample(smp0, i.t0.xy * texOn.zw);
    if (alphaTest.x > 0 && !Cmp(c.a, alphaTest.y, (int)alphaTest.z)) discard;
    return c;
}
)";
static ID3D11PixelShader* g_progPs;

static bool PrepareShader(XVShader* s)
{
    if (s->vs) return true;
    if (s->tried) return false;
    s->tried = true;
    if (!s->hasProgram) { Log("render: vertex shader without program (fixed function declaration) not supported yet"); return false; }
    ProfScope prof(2);
    std::string src = VshToHlsl(s->prog, s->inputMask);
    ID3DBlob *code = nullptr, *err = nullptr;
    HRESULT hr = CachedCompile(src.c_str(), src.size(), "xvsh", nullptr, nullptr, "main", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &code, &err);
    if (FAILED(hr)) {
        Log("render: vertex program compile failed: %s\n%s", err ? (const char*)err->GetBufferPointer() : "?", src.c_str());
        if (err) err->Release();
        return false;
    }
    if (err) { err->Release(); err = nullptr; }
    g_dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &s->vs);
    std::vector<D3D11_INPUT_ELEMENT_DESC> el;
    for (DWORD r = 0; r < 16; r++) if (s->inputMask & (1u << r)) {
        s->regs.push_back(r);
        el.push_back({ "ATTR", r, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)(el.size() * 16), D3D11_INPUT_PER_VERTEX_DATA, 0 });
    }
    if (!el.empty()) g_dev->CreateInputLayout(el.data(), (UINT)el.size(), code->GetBufferPointer(), code->GetBufferSize(), &s->il);
    code->Release();
    if (!g_progPs) {
        ID3DBlob* p = nullptr;
        if (SUCCEEDED(CachedCompile(kProgPS, strlen(kProgPS), "xps", nullptr, nullptr, "main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &p, &err))) {
            g_dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g_progPs); p->Release();
        } else if (err) { Log("render: program pixel shader failed: %s", (const char*)err->GetBufferPointer()); err->Release(); }
    }
    return s->vs != nullptr;
}

// streams: memory pointer + stride per stream (UP draws pass stream 0 directly)
// Converted vertex buffers for geometry that lives in vertex buffers (not UP/inline data), keyed by layout + source
// range, validated by a sampled hash of the source bytes. Static meshes are converted once.
static bool g_cacheNext;
void RenderAllowVertexCache(bool allow) { g_cacheNext = allow; }

// Scale for one of his draws (1 = none; see LoadPlayerScale). All his parts of a frame grow about the same point C on
// the ground under him (y = 0, world units cm, y up), so they stay together and his feet stay on the ground:
//  skinned (modelRows 2): oPos = bones(v0) * c1..c4, bones (c-96..) = world skinning matrices, c1..c4 = world->clip
//          (view-projection VP): c1..c3 *= s, c4 += (1-s) * C*VP.
//  rigid   (modelRows 1): oPos = v0 * c1..c4 = v0 * (M * VP), M = skinning matrix of the bone the part hangs from
//          (hair, eyes...): c1..c3 *= s, c4 += (1-s) * u*(c1..c3), u = (C - M.origin) in M's frame. M is solved
//          from the matrix and a VP of the same pass (16 equations, 12 unknowns: the residual tells a wrong pass);
//          the parts drawn before the first skinned draw of the frame use their M of the previous frames, extrapolated.
//  C: per player, median of the translations of his skinning matrices (near his feet for most bones), smoothed
//          over the frames; the player of a draw is the nearest C.
struct ScalePlayer { float c[3]; bool has; DWORD seen; std::vector<float> xs, ys, zs; };
struct ScaleM { float lin[3][3], o[3]; };
struct ScaleTrack { ScaleM m[2]; DWORD f[2] = { ~0u, ~0u }; };
struct ScalePending { float r[16]; int k; bool solved; };
static std::vector<ScalePlayer> g_scalePlayers;
static std::vector<ScaleTrack> g_scaleTracks;      // per rank of his rigid draws within the frame
static std::vector<ScalePending> g_scalePending;   // his rigid draws of this frame
static int g_scaleRigidK;
static DWORD g_scaleFrame = ~0u, g_scaleVPFrame = ~0u;
static float g_scaleVP[16];
// x * VP_lin ~= t (x: 3, VP_lin: rows vp[0..3], vp[4..7], vp[8..11]); returns the squared residual
static float ScaleSolve3(const float* vp, const float* t, float x[3])
{
    double A[3][3] = {}, r[3] = {};
    for (int j = 0; j < 3; j++) {
        for (int k = 0; k < 3; k++) for (int i = 0; i < 4; i++) A[j][k] += (double)vp[4 * j + i] * vp[4 * k + i];
        for (int i = 0; i < 4; i++) r[j] += (double)vp[4 * j + i] * t[i];
    }
    double det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0]) +
                 A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
    if (fabs(det) < 1e-40) return 1e30f;
    for (int c = 0; c < 3; c++) {
        double M[3][3];
        for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) M[j][k] = k == c ? r[j] : A[j][k];
        x[c] = (float)((M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
                        M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0])) / det);
    }
    float res = 0;
    for (int i = 0; i < 4; i++) { float e = x[0] * vp[i] + x[1] * vp[4 + i] + x[2] * vp[8 + i] - t[i]; res += e * e; }
    return res;
}
// M of a rigid matrix R = M * VP
static bool ScaleSolveM(const float* vp, const float* R, ScaleM& m)
{
    float res = 0, norm = 0, t[4];
    for (int row = 0; row < 3; row++) {
        res += ScaleSolve3(vp, R + 4 * row, m.lin[row]);
        for (int i = 0; i < 4; i++) norm += R[4 * row + i] * R[4 * row + i];
    }
    for (int i = 0; i < 4; i++) { t[i] = R[12 + i] - vp[12 + i]; norm += R[12 + i] * R[12 + i]; }
    res += ScaleSolve3(vp, t, m.o);
    return res <= 1e-6f * norm;
}
static void ScaleStoreTrack(int k, const ScaleM& m)
{
    if ((int)g_scaleTracks.size() <= k) g_scaleTracks.resize(k + 1);
    ScaleTrack& t = g_scaleTracks[k];
    if (t.f[0] != g_renderFrame) { t.m[1] = t.m[0]; t.f[1] = t.f[0]; }
    t.m[0] = m; t.f[0] = g_renderFrame;
}
static ScalePlayer* ScaleNearestPlayer(const float* p, float maxD)
{
    ScalePlayer* best = nullptr;
    float bd = maxD * maxD;
    for (ScalePlayer& pl : g_scalePlayers) {
        float dx = pl.c[0] - p[0], dz = pl.c[2] - p[2], d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = &pl; }
    }
    return best;
}
static float ScaleMedian(std::vector<float>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; }
static void ScaleNewFrame()
{
    g_scaleFrame = g_renderFrame;
    for (ScalePlayer& pl : g_scalePlayers) {
        if (pl.xs.empty()) continue;
        float t[3] = { ScaleMedian(pl.xs), ScaleMedian(pl.ys), ScaleMedian(pl.zs) };
        t[1] = fabsf(t[1]) < 150.0f ? 0.0f : t[1];   // on the court: the ground is y = 0
        if (!pl.has) { memcpy(pl.c, t, sizeof pl.c); pl.has = true; }
        else for (int i = 0; i < 3; i++) pl.c[i] += 0.35f * (t[i] - pl.c[i]);
        pl.xs.clear(); pl.ys.clear(); pl.zs.clear();
    }
    g_scalePlayers.erase(std::remove_if(g_scalePlayers.begin(), g_scalePlayers.end(),
                                        [](const ScalePlayer& pl) { return g_renderFrame - pl.seen > 120; }), g_scalePlayers.end());
    g_scalePending.clear();
    g_scaleRigidK = 0;
}
static float RenderPlayerScale(XVShader* s, float c4add[4])
{
    c4add[0] = c4add[1] = c4add[2] = c4add[3] = 0;
    if (!g_scaleOn) return 1.0f;
    if (s->modelRows < 0) {
        std::string d = VshDisassemble(s->prog);
        bool out = d.find("oPos.xyzw, v0.wwww, c4,") != std::string::npos;
        s->modelRows = !out ? 0 : d.find("v0.xxxx, c1,") != std::string::npos ? 1 : d.find("xxxx, c1,") != std::string::npos ? 2 : 0;
    }
    // Diagnostics: TOPSPIN_SCALELOG=f1,f2,... logs the model draws of those frames
    static std::vector<DWORD> logAt = [] { std::vector<DWORD> v; const char* e = getenv("TOPSPIN_SCALELOG");
        while (e && *e) { v.push_back(strtoul(e, (char**)&e, 10)); if (*e == ',') e++; else break; } return v; }();
    bool logIt = false;
    for (DWORD f : logAt) logIt |= g_renderFrame == f;
    if (logIt && s->modelRows)
        Log("scalelog f%lu kind %d tex %08lx sc %.2f c4 %g %g %g %g b0 %g %g %g", g_renderFrame, s->modelRows, g_boundData[0],
            g_texScale, g_vsConst[100][0], g_vsConst[100][1], g_vsConst[100][2], g_vsConst[100][3],
            g_vsConst[0][3], g_vsConst[1][3], g_vsConst[2][3]);
    if (!s->modelRows || !g_texScale) return 1.0f;
    if (g_scaleFrame != g_renderFrame) ScaleNewFrame();
    static DWORD statFrame;
    if (g_renderFrame - statFrame >= 600) {
        statFrame = g_renderFrame;
        Log("scale stats: rigid exact %lu predicted %lu own-origin %lu, skinned %lu; shared textures his %lu others %lu",
            g_scaleStat[0], g_scaleStat[1], g_scaleStat[2], g_scaleStat[3], g_scaleStat[5], g_scaleStat[6]);
    }
    const float* cur = &g_vsConst[97][0];
    const float sc = g_texScale;
    if (s->modelRows == 1) {
        int k = g_scaleRigidK++;
        g_scalePending.push_back({});
        ScalePending& pd = g_scalePending.back();
        memcpy(pd.r, cur, sizeof pd.r); pd.k = k; pd.solved = false;
        ScaleM m;
        bool have = false;
        if (g_scaleVPFrame == g_renderFrame && ScaleSolveM(g_scaleVP, cur, m)) {   // exact: a VP of this pass is known
            ScaleStoreTrack(k, m); pd.solved = true; have = true; g_scaleStat[0]++;
        } else if (k < (int)g_scaleTracks.size()) {
            const ScaleTrack& t = g_scaleTracks[k];
            if (t.f[0] != ~0u && g_renderFrame - t.f[0] <= 3) {
                m = t.m[0];
                if (t.f[1] == t.f[0] - 1 && t.f[0] == g_renderFrame - 1)   // extrapolate one frame
                    for (int r = 0; r < 3; r++) { m.o[r] = 2 * t.m[0].o[r] - t.m[1].o[r]; for (int c = 0; c < 3; c++) m.lin[r][c] = 2 * t.m[0].lin[r][c] - t.m[1].lin[r][c]; }
                have = true; g_scaleStat[1]++;
            }
        }
        ScalePlayer* pl = have ? ScaleNearestPlayer(m.o, 500.0f) : nullptr;
        if (!pl || !pl->has) { g_scaleStat[2]++; return sc; }   // first frames: about the part's own origin
        // u = (C - o) * lin^-1
        const float (*L)[3] = m.lin;
        float det = L[0][0] * (L[1][1] * L[2][2] - L[1][2] * L[2][1]) - L[0][1] * (L[1][0] * L[2][2] - L[1][2] * L[2][0]) +
                    L[0][2] * (L[1][0] * L[2][1] - L[1][1] * L[2][0]);
        if (fabsf(det) < 1e-12f) { g_scaleStat[2]++; return sc; }
        float inv[3][3] = {
            { (L[1][1] * L[2][2] - L[1][2] * L[2][1]) / det, (L[0][2] * L[2][1] - L[0][1] * L[2][2]) / det, (L[0][1] * L[1][2] - L[0][2] * L[1][1]) / det },
            { (L[1][2] * L[2][0] - L[1][0] * L[2][2]) / det, (L[0][0] * L[2][2] - L[0][2] * L[2][0]) / det, (L[0][2] * L[1][0] - L[0][0] * L[1][2]) / det },
            { (L[1][0] * L[2][1] - L[1][1] * L[2][0]) / det, (L[0][1] * L[2][0] - L[0][0] * L[2][1]) / det, (L[0][0] * L[1][1] - L[0][1] * L[1][0]) / det } };
        float d[3] = { pl->c[0] - m.o[0], pl->c[1] - m.o[1], pl->c[2] - m.o[2] }, u[3];
        for (int c = 0; c < 3; c++) u[c] = d[0] * inv[0][c] + d[1] * inv[1][c] + d[2] * inv[2][c];
        for (int i = 0; i < 4; i++) c4add[i] = (1.0f - sc) * (u[0] * cur[i] + u[1] * cur[4 + i] + u[2] * cur[8 + i]);
        if (logIt) Log("scalelog   rigid k%d C %g %g %g o %g %g %g", k, pl->c[0], pl->c[1], pl->c[2], m.o[0], m.o[1], m.o[2]);
        return sc;
    }
    // skinned: this pass's VP; solve the rigid parts drawn before it
    memcpy(g_scaleVP, cur, sizeof g_scaleVP); g_scaleVPFrame = g_renderFrame;
    for (ScalePending& pd : g_scalePending) {
        ScaleM m;
        if (!pd.solved && ScaleSolveM(cur, pd.r, m)) { ScaleStoreTrack(pd.k, m); pd.solved = true; }
    }
    g_scaleStat[3]++;
    const float b[3] = { g_vsConst[0][3], g_vsConst[1][3], g_vsConst[2][3] };   // translation of its first bone
    ScalePlayer* pl = ScaleNearestPlayer(b, 500.0f);
    if (!pl) {
        g_scalePlayers.push_back({});
        pl = &g_scalePlayers.back();
        pl->c[0] = b[0]; pl->c[1] = fabsf(b[1]) < 150.0f ? 0.0f : b[1]; pl->c[2] = b[2]; pl->has = false;
    }
    pl->seen = g_renderFrame;
    pl->xs.push_back(b[0]); pl->ys.push_back(b[1]); pl->zs.push_back(b[2]);
    const float* C = pl->c;
    for (int i = 0; i < 4; i++) c4add[i] = (1.0f - sc) * (C[0] * cur[i] + C[1] * cur[4 + i] + C[2] * cur[8 + i]);
    if (logIt) Log("scalelog   skinned C %g %g %g", C[0], C[1], C[2]);
    return sc;
}



bool RenderDrawProgrammable(DWORD handle, DWORD prim, DWORD start, DWORD count, const WORD* indices, DWORD baseVertex,
                            const uint8_t* const* streamMem, const DWORD* streamStride)
{
    static bool noCache = getenv("TOPSPIN_NOVBCACHE") != nullptr;
    bool cacheable = g_cacheNext && !noCache; g_cacheNext = false;
    ProfScope prof(0);
    XVShader* s = ShaderFromHandle(handle);
    if (!s || !g_dev || !count) return false;
    if (!PrepareShader(s)) return false;

    static std::vector<uint32_t> idx;   // reused (draws only come from the title's render thread)
    D3D11_PRIMITIVE_TOPOLOGY topo = BuildIndices(prim, count, idx);
    if (idx.empty()) return true;
    DWORD minV = 0xFFFFFFFF, maxV = 0;
    for (auto& i : idx) {
        i = indices ? indices[i] + baseVertex : start + i;
        if (i < minV) minV = i;
        if (i > maxV) maxV = i;
    }
    DWORD nverts = maxV - minV + 1;
    if (nverts > 0x100000) return false;
    for (auto& i : idx) i -= minV;

    size_t nregs = s->regs.size();
    ID3D11Buffer* vbuf = nullptr;
    uint64_t vkey = 0; uint32_t vhash = 2166136261u;
    if (cacheable) {
        vkey = Fnv64(Fnv64(Fnv64(14695981039346656037ull, (uintptr_t)s), minV), nverts);
        DWORD seen = 0;
        for (auto& e : s->elems) {
            if (seen & (1u << e.stream)) continue;
            seen |= 1u << e.stream;
            const uint8_t* base = streamMem[e.stream];
            DWORD stride = streamStride[e.stream];
            vkey = Fnv64(Fnv64(vkey, (uintptr_t)base), stride);
            if (!base || !MemReadable(base + (size_t)minV * stride, (size_t)nverts * stride)) { cacheable = false; break; }
            // 64 samples whose offset inside the vertex rotates (a step that is a multiple of the stride would
            // always read the same attribute)
            size_t bytes = (size_t)nverts * stride;
            const uint8_t* vb = base + (size_t)minV * stride;
            if (bytes <= 256) { for (size_t o = 0; o + 4 <= bytes; o += 4) { vhash ^= *(const uint32_t*)(vb + o); vhash *= 16777619u; } }
            else {
                size_t step = bytes / 64;
                for (size_t k = 0; k < 64; k++) {
                    size_t o = k * step + (k * 4) % (stride ? stride : 4);
                    if (o + 4 > bytes) break;
                    vhash ^= *(const uint32_t*)(vb + o); vhash *= 16777619u;
                }
            }
        }
        if (cacheable) {
            auto it = g_vbCache.find(vkey);
            if (it != g_vbCache.end() && it->second.hash == vhash) { vbuf = it->second.buf; it->second.lastFrame = g_renderFrame; }
            else if (it != g_vbCache.end()) { it->second.buf->Release(); g_vbCache.erase(it); }
        }
    }
    // fetch + convert the referenced vertices
    static std::vector<float> vtx;
    vtx.clear();
    ProfScope profConv(1);
    if (!vbuf) vtx.assign(nverts * (nregs ? nregs : 1) * 4, 0.0f);
    for (size_t k = 0; k < nregs && !vbuf; k++) {
        DWORD reg = s->regs[k];
        const VElem* e = nullptr;
        for (auto& x : s->elems) if (x.reg == reg) { e = &x; break; }
        if (!e) continue;
        const uint8_t* base = streamMem[e->stream];
        DWORD stride = streamStride[e->stream];
        if (!base) continue;
        if (!MemReadable(base + (size_t)minV * stride + e->offset, (size_t)(nverts - 1) * stride + VdtSize(e->type))) return false;
        for (DWORD v = 0; v < nverts; v++)
            VdtFetch(e->type, base + (size_t)(minV + v) * stride + e->offset, &vtx[(v * nregs + k) * 4]);
    }

    if (!g_vsConstBuf) {
        D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = sizeof g_vsConst; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        g_dev->CreateBuffer(&bd, nullptr, &g_vsConstBuf);
    }
    for (auto& cm : s->constMem) RenderSetVertexShaderConstant((int)cm.first, cm.second.data(), (DWORD)cm.second.size() / 4);
    float rows[4][4], c4add[4];
    float scale = RenderPlayerScale(s, c4add);
    if (scale != 1.0f) {
        memcpy(rows, &g_vsConst[97], sizeof rows);
        for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) g_vsConst[97 + r][c] *= scale;
        for (int c = 0; c < 4; c++) g_vsConst[100][c] += c4add[c];
        g_vsConstDirty = true;
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (g_vsConstDirty) {
        g_ctx->Map(g_vsConstBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, g_vsConst, sizeof g_vsConst); g_ctx->Unmap(g_vsConstBuf, 0);
        g_vsConstDirty = false;
    }
    if (scale != 1.0f) { memcpy(&g_vsConst[97], rows, sizeof rows); g_vsConstDirty = true; }   // the title's values again
    if (!vbuf && cacheable) {
        D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = (UINT)(vtx.size() * 4); bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd = { vtx.data() };
        if (SUCCEEDED(g_dev->CreateBuffer(&bd, &sd, &vbuf))) g_vbCache[vkey] = { vbuf, vhash, g_renderFrame };
    }
    UINT vOff = 0;
    if (!vbuf) {
        vOff = RingUpload(g_vring, vtx.data(), (UINT)(vtx.size() * 4), 16);
        vbuf = g_vring.buf;
    }
    UINT iOff = RingUpload(g_iring, idx.data(), (UINT)(idx.size() * 4), 4);

    CBData cb = {};
    cb.alphaTest[0] = RS(RS_ALPHATESTENABLE) ? 1.f : 0.f;
    cb.alphaTest[1] = (RS(RS_ALPHAREF) & 255) / 255.f;
    cb.alphaTest[2] = (float)(RS(RS_ALPHAFUNC) & 7);
    cb.texOn[0] = g_boundSrv[0] ? 1.f : 0.f;
    cb.texOn[2] = g_uvScale[0][0]; cb.texOn[3] = g_uvScale[0][1];
    g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, &cb, sizeof cb); g_ctx->Unmap(g_cb, 0);

    ApplyStates(false);
    if (g_powerDumpThis)
        Log("pdump: PROG vs %lx prim %lu count %lu target %lux%lu%s tex %08lx/%08lx %08lx/%08lx %08lx/%08lx %08lx/%08lx blend %lu %lx/%lx zen %lu zw %lu cw %08lx ps %s",
            handle, prim, count, g_curW, g_curH, g_curRtv == GfxBackBuffer() ? " BACK" : "", g_boundData[0], g_boundFmt[0], g_boundData[1], g_boundFmt[1],
            g_boundData[2], g_boundFmt[2], g_boundData[3], g_boundFmt[3], RS(RS_ALPHABLENDENABLE), RS(RS_SRCBLEND), RS(RS_DESTBLEND), RS(RS_ZENABLE),
            RS(RS_ZWRITEENABLE), RS(RS_COLORWRITEENABLE), g_psOn ? "combiners" : "fixed");
    // TOPSPIN_SPRITEDUMP=N: the sprite batches (vs 1017: FLOAT3 pos, SHORT2 uv, NORMSHORT2 row, D3DCOLOR) with more than
    // one sprite (power-shot ghost balls) trigger a full pdump of the next frame, N times; sprite draws are detailed
    static int spriteDump = getenv("TOPSPIN_SPRITEDUMP") ? atoi(getenv("TOPSPIN_SPRITEDUMP")) : 0;
    // Power-shot ghost balls: a sprite batch (FUN_0013a000, camera-facing quads) of the ball's past positions. They render
    // as opaque dark/olive squares (the "black trail" of strong shots) instead of soft translucent balls; until their
    // texture / blending is understood they are skipped. Crowd impostors (64x128 R5G6B5 render targets) and single
    // sprites (player shadows, impacts) still draw. TOPSPIN_GHOSTSPRITES=1 draws them anyway (to work on the real fix).
    static bool ghostSprites = getenv("TOPSPIN_GHOSTSPRITES") != nullptr;
    if (!ghostSprites && handle == 0x1017 && prim == 8 && count > 4 && g_boundFmt[0] != 0x07610521) {
        static std::map<DWORD, bool> seen;
        if (!seen[g_boundFmt[0]]) { seen[g_boundFmt[0]] = true; Log("render: f%lu ghost sprite batch skipped (%lu vertices, tex0 %08lx fmt %08lx)", g_renderFrame, count, g_boundData[0], g_boundFmt[0]); }
        return true;
    }
    if (spriteDump > 0 && handle == 0x1017 && count > 4 && g_boundFmt[0] != 0x07610521 && g_renderFrame > 300 && !g_powerDumpThis && !g_powerDumpNext) { spriteDump--; g_powerDumpNext = true; }
    if (g_powerDumpThis && handle == 0x1017) {
        for (int st = 0; st < 4; st++) if (g_boundData[st] || g_boundSrv[st])
            Log("pdump:   tex%d data %08lx fmt %08lx srv %p uvs %g %g", st, g_boundData[st], g_boundFmt[st], g_boundSrv[st], g_uvScale[st][0], g_uvScale[st][1]);
        const DWORD* t = Tss();
        for (int st = 0; st < 4; st++) Log("pdump:   tss%d cop %lu %lx %lx aop %lu %lx %lx tci %lx addr %lu %lu", st, t[st * 32 + 12], t[st * 32 + 14], t[st * 32 + 15], t[st * 32 + 16], t[st * 32 + 18], t[st * 32 + 19], t[st * 32 + 28], t[st * 32 + 0], t[st * 32 + 1]);
        Log("pdump:   at %lu/%lx/%lx cull %lx", RS(RS_ALPHATESTENABLE), RS(RS_ALPHAFUNC), RS(RS_ALPHAREF), RS(RS_CULLMODE));
        Log("pdump:   ps %s", g_psOn ? PshDescribe(g_psDef).c_str() : "fixed");
        if (!vtx.empty())
            for (DWORD v = 0; v < nverts && v < 8; v++) {
                const float* f = &vtx[v * nregs * 4];
                std::string line; char b2[64];
                for (size_t k = 0; k < nregs; k++) { sprintf(b2, " v%lu(%.3g %.3g %.3g %.3g)", s->regs[k], f[k * 4], f[k * 4 + 1], f[k * 4 + 2], f[k * 4 + 3]); line += b2; }
                Log("pdump:   vert%lu%s", v, line.c_str());
            }
    }
    static DWORD dumpFrame = getenv("TOPSPIN_DUMPFRAME") ? atoi(getenv("TOPSPIN_DUMPFRAME")) : 0;
    if (dumpFrame && g_renderFrame == dumpFrame) {
        static std::vector<DWORD> seen;   // program and constants of every shader, the first time it draws
        if (std::find(seen.begin(), seen.end(), handle) == seen.end()) {
            seen.push_back(handle);
            if (s->hasProgram) Log("dump: vsh %lx\n%s", handle, VshDisassemble(s->prog).c_str());
            for (int r = 0; r < 192; r++)
                if (g_vsConst[r][0] || g_vsConst[r][1] || g_vsConst[r][2] || g_vsConst[r][3])
                    Log("dump:   const c%d = %g %g %g %g", r - 96, g_vsConst[r][0], g_vsConst[r][1], g_vsConst[r][2], g_vsConst[r][3]);
        }
        Log("dump: vs %lx prim %lu count %lu idx %d verts %lu..%lu tex %p fmtscale %.4f | cull %lx zen %lu zf %lx zw %lu blend %lu %lx/%lx at %lu/%lx/%lx cw %08lx zbias %lu",
            handle, prim, count, indices != nullptr, minV, maxV, g_boundSrv[0], g_uvScale[0][0], RS(RS_CULLMODE), RS(RS_ZENABLE), RS(RS_ZFUNC), RS(RS_ZWRITEENABLE),
            RS(RS_ALPHABLENDENABLE), RS(RS_SRCBLEND), RS(RS_DESTBLEND), RS(RS_ALPHATESTENABLE), RS(RS_ALPHAFUNC), RS(RS_ALPHAREF), RS(RS_COLORWRITEENABLE), RS(RS_ZBIAS));
        Log("dump:   ps %s | tex0 %08lx/%08lx srv %p | tex1 %08lx/%08lx srv %p | tex2 %08lx | tex3 %08lx", g_psOn ? "combiners" : "fixed",
            g_boundData[0], g_boundFmt[0], g_boundSrv[0], g_boundData[1], g_boundFmt[1], g_boundSrv[1], g_boundData[2], g_boundData[3]);
        {   // first bytes of texture 0 (all zero = never filled by the title / by a GPU-only path)
            const DWORD* p = (const DWORD*)(uintptr_t)(g_boundData[0] < CONTIG_SIZE ? g_boundData[0] | CONTIG_BASE : g_boundData[0]);
            if (g_boundData[0] && MemReadable(p, 32)) Log("dump:   tex0 bytes %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
        }
        if (g_psOn) Log("dump:   %s", PshDescribe(g_psDef).c_str());
        for (int r = 96; r < 100; r++) Log("dump:   c%d = %g %g %g %g", r - 96, g_vsConst[r][0], g_vsConst[r][1], g_vsConst[r][2], g_vsConst[r][3]);
        Log("dump:   c58 = %g %g %g %g  c59 = %g %g %g %g", g_vsConst[58][0], g_vsConst[58][1], g_vsConst[58][2], g_vsConst[58][3], g_vsConst[59][0], g_vsConst[59][1], g_vsConst[59][2], g_vsConst[59][3]);
        for (DWORD v = 0; v < nverts && v < 6 && !vtx.empty(); v++) {
            const float* p = &vtx[v * (nregs ? nregs : 1) * 4];
            std::string all; char t[64];
            for (size_t k = 0; k < nregs; k++) { sprintf(t, " v%lu=(%g %g %g %g)", s->regs[k], p[k*4], p[k*4+1], p[k*4+2], p[k*4+3]); all += t; }
            Log("dump:   vertex %lu:%s", v, all.c_str());
            float cl[4];
            for (int r = 0; r < 4; r++) cl[r] = p[0] * g_vsConst[96 + r][0] + p[1] * g_vsConst[96 + r][1] + p[2] * g_vsConst[96 + r][2] + p[3] * g_vsConst[96 + r][3];
            Log("dump:   v%lu in %g %g %g %g -> clip %g %g %g %g", v, p[0], p[1], p[2], p[3], cl[0], cl[1], cl[2], cl[3]);
        }
        std::string ix;
        for (size_t k = 0; k < idx.size() && k < 12; k++) ix += std::to_string(idx[k]) + " ";
        Log("dump:   tri indices %s", ix.c_str());
    }
    UINT vstride = (UINT)((nregs ? nregs : 1) * 16), voff = vOff;
    g_ctx->IASetInputLayout(s->il);
    g_ctx->IASetVertexBuffers(0, 1, &vbuf, &vstride, &voff);
    g_ctx->IASetIndexBuffer(g_iring.buf, DXGI_FORMAT_R32_UINT, iOff);
    g_ctx->IASetPrimitiveTopology(topo);
    g_ctx->VSSetShader(s->vs, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &g_vsConstBuf);
    if (!BindPixelStage()) {
        g_ctx->PSSetShader(g_progPs, nullptr, 0);
        g_ctx->PSSetConstantBuffers(0, 1, &g_cb);
        g_ctx->PSSetShaderResources(0, 1, &g_boundSrv[0]);
        g_ctx->PSSetSamplers(0, 1, &g_sampler);
    }
    ProbeDrawIndexed((UINT)idx.size(), "PROG", handle);
    return true;
}
