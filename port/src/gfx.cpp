// PC presentation layer. Owns the game window, the Direct3D 11 device and the swap chain.
//  - The title renders into an internal back buffer (Xbox resolution x GfxScale(), 4:3) that persists between
//    frames like the Xbox's (the title never clears it during a match and some transitions draw over old frames).
//  - GfxPresent scales it into the window keeping the 4:3 aspect (black bars), so any window size, monitor or TV
//    works; borderless fullscreen by default (Alt+Enter / F11 toggle), windowed with --windowed/TOPSPIN_WINDOWED.
//  - Frame pacing follows the Xbox display: 60 Hz divided by the title's presentation interval (it switches to
//    2 = 30 fps for the cinematics, which advance one step per frame), whatever the PC display's refresh rate.
#include "xgfx.h"
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <math.h>

static HWND                    g_hwnd;
static ID3D11Device*           g_dev;
static ID3D11DeviceContext*    g_ctx;
static ID3D11DeviceContext1*   g_ctx1;
static IDXGISwapChain1*        g_swap;
static ID3D11RenderTargetView* g_rtv;        // internal back buffer
static ID3D11DepthStencilView* g_dsv;
static ID3D11Texture2D*        g_backTex;
static ID3D11Texture2D*        g_depthTex;   // kept: post effects read it back (render.cpp copies it)
static ID3D11ShaderResourceView* g_backSrv;
// final blit (own pipeline state, swapped in with SwapDeviceContextState so render.cpp's state is untouched)
static ID3DDeviceContextState* g_blitState;
static ID3D11VertexShader*     g_blitVs;
static ID3D11PixelShader*      g_blitPs;
static ID3D11SamplerState*     g_blitSampler;
static ID3D11RasterizerState*  g_blitRs;
static ID3D11RenderTargetView* g_swapRtv;
static UINT g_swapW, g_swapH;
static volatile LONG g_resizeW = -1, g_resizeH = -1;   // posted by the window thread, applied in GfxPresent
ID3D11Texture2D* GfxBackTexture() { return g_backTex; }
ID3D11Texture2D* GfxDepthTexture() { return g_depthTex; }
static DWORD g_frameNo, g_shotFrame = getenv("TOPSPIN_SCREENSHOT") ? atoi(getenv("TOPSPIN_SCREENSHOT")) : 0;
static DWORD g_shotEvery = getenv("TOPSPIN_SHOTEVERY") ? atoi(getenv("TOPSPIN_SHOTEVERY")) : 0;   // periodic captures (tests)
static DWORD g_width = 640, g_height = 480;
static HANDLE g_windowReady;
static bool g_headless = getenv("TOPSPIN_HEADLESS") != nullptr;   // keep the stage-2 behaviour (tests, CI)
static bool g_testRun = getenv("TOPSPIN_RUNDIR") != nullptr;
// Internal resolution: the back buffer (and its depth) is rendered at N x the Xbox resolution. TOPSPIN_SCALE=1..4
// forces it; by default it follows the monitor height (768p/1080p -> 2, 1440p -> 3, 4K -> 4).
// Offscreen targets stay native: the title samples them as textures.
static DWORD g_scale = 2;
DWORD GfxScale() { return g_swap ? g_scale : 1; }

bool GfxActive() { return g_swap != nullptr; }
ID3D11Device*           GfxDevice() { return g_dev; }
ID3D11DeviceContext*    GfxContext() { return g_ctx; }
ID3D11RenderTargetView* GfxBackBuffer() { return g_rtv; }
ID3D11DepthStencilView* GfxDepth() { return g_dsv; }
DWORD GfxWidth() { return g_width; }
DWORD GfxHeight() { return g_height; }
bool GfxHasFocus() { return !g_hwnd || GetForegroundWindow() == g_hwnd; }

// ------------------------------------------------------------------ window
static bool g_fullscreen;
static RECT g_windowedRect;   // window rect to restore when leaving fullscreen
static const DWORD kWindowedStyle = WS_OVERLAPPEDWINDOW;
static const DWORD kFullStyle = WS_POPUP;

static RECT MonitorRectOf(HWND h, bool work)
{
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
    return work ? mi.rcWork : mi.rcMonitor;
}

// Largest 4:3 client area (multiple of 640x480 steps of 160x120) that fits the work area, at most 2x.
static RECT DefaultWindowRect(HWND h)
{
    RECT wa = MonitorRectOf(h, true);
    LONG maxW = (wa.right - wa.left) * 9 / 10, maxH = (wa.bottom - wa.top) * 9 / 10;
    LONG cw = (LONG)g_width * 2, ch = (LONG)g_height * 2;
    while ((cw > maxW || ch > maxH) && cw > (LONG)g_width) { cw -= 160; ch -= 120; }
    RECT r = { 0, 0, cw, ch };
    AdjustWindowRect(&r, kWindowedStyle, FALSE);
    LONG w = r.right - r.left, hh = r.bottom - r.top;
    LONG x = wa.left + ((wa.right - wa.left) - w) / 2, y = wa.top + ((wa.bottom - wa.top) - hh) / 2;
    return { x, y, x + w, y + hh };
}

static void SetFullscreen(HWND h, bool on)
{
    if (on == g_fullscreen) return;
    if (on) {
        GetWindowRect(h, &g_windowedRect);
        RECT m = MonitorRectOf(h, false);
        SetWindowLongW(h, GWL_STYLE, kFullStyle | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        SetWindowLongW(h, GWL_STYLE, kWindowedStyle | WS_VISIBLE);
        RECT r = g_windowedRect;
        if (r.right <= r.left) r = DefaultWindowRect(h);
        SetWindowPos(h, HWND_NOTOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
    g_fullscreen = on;
    // the Menu <-> Game switches start a new process: it inherits the mode the player chose
    SetEnvironmentVariableA("TOPSPIN_WINDOWED", on ? "0" : "1");
    Log("gfx: %s", on ? "fullscreen (borderless)" : "windowed");
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
        Log("window closed by the user");
        TestEnd("window closed by the user");
        LogFlush();
        ExitProcess(0);
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) { InterlockedExchange(&g_resizeH, HIWORD(lp)); InterlockedExchange(&g_resizeW, LOWORD(lp)); }
        return 0;
    case WM_SETCURSOR:
        if (g_fullscreen && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // no mouse pointer over the game
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
        if (wp == VK_F11) { SetFullscreen(h, !g_fullscreen); return 0; }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN && (lp & (1 << 29))) { SetFullscreen(h, !g_fullscreen); return 0; }   // Alt+Enter
        if (wp == VK_F4) break;   // Alt+F4 -> WM_CLOSE
        return 0;                 // no menu-bar activation (Alt / F10 are game keys)
    case WM_SYSCHAR:
        return 0;                 // no beep on Alt+key
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// The window lives on its own thread so the message pump never depends on the game loop.
static DWORD WINAPI WindowThread(void*)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);

    wc.lpszClassName = L"TopSpinWindow";
    RegisterClassW(&wc);
    g_hwnd = CreateWindowW(wc.lpszClassName, L"Top Spin", kWindowedStyle, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    g_windowedRect = DefaultWindowRect(g_hwnd);
    const RECT& r = g_windowedRect;
    SetWindowPos(g_hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    // fullscreen by default (players); test runs and --windowed / TOPSPIN_WINDOWED=1 start in a window
    bool windowed = g_testRun || (getenv("TOPSPIN_WINDOWED") && atoi(getenv("TOPSPIN_WINDOWED")) != 0);
    if (!windowed) SetFullscreen(g_hwnd, true);
    // test runs show the window without taking the keyboard focus from the user
    ShowWindow(g_hwnd, g_testRun ? SW_SHOWNOACTIVATE : SW_SHOW);
    if (!g_testRun) SetForegroundWindow(g_hwnd);
    SetEvent(g_windowReady);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}

// ------------------------------------------------------------------ device
static const char kBlitHlsl[] =
    "Texture2D t : register(t0); SamplerState s : register(s0);\n"
    "struct V { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
    "V vs(uint id : SV_VertexID) { V o; float2 q = float2((id << 1) & 2, id & 2); o.uv = q; o.p = float4(q * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
    "float4 ps(V i) : SV_Target { return float4(t.Sample(s, i.uv).rgb, 1); }\n";

static bool CreateBlit()
{
    ID3DBlob *vb = nullptr, *pb = nullptr, *err = nullptr;
    if (FAILED(D3DCompile(kBlitHlsl, sizeof kBlitHlsl - 1, "blit", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vb, &err)) ||
        FAILED(D3DCompile(kBlitHlsl, sizeof kBlitHlsl - 1, "blit", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &pb, &err))) {
        Log("gfx: blit shader: %s", err ? (const char*)err->GetBufferPointer() : "?");
        return false;
    }
    g_dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &g_blitVs);
    g_dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &g_blitPs);
    vb->Release(); pb->Release();
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&sd, &g_blitSampler);
    D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    g_dev->CreateRasterizerState(&rd, &g_blitRs);
    ID3D11Device1* dev1 = nullptr;
    if (FAILED(g_dev->QueryInterface(__uuidof(ID3D11Device1), (void**)&dev1)) ||
        FAILED(g_ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&g_ctx1))) { Log("gfx: D3D11.1 not available"); return false; }
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = dev1->CreateDeviceContextState(0, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &g_blitState);
    dev1->Release();
    if (FAILED(hr)) { Log("gfx: CreateDeviceContextState failed %08lx", hr); return false; }
    return true;
}

static void ResizeSwap(UINT w, UINT h)
{
    if (w == 0 || h == 0) return;
    if (g_swapRtv) { g_swapRtv->Release(); g_swapRtv = nullptr; }
    HRESULT hr = g_swap->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) Log("gfx: ResizeBuffers %ux%u failed %08lx", w, h, hr);
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    if (bb) { g_dev->CreateRenderTargetView(bb, nullptr, &g_swapRtv); bb->Release(); }
    g_swapW = w; g_swapH = h;
    Log("gfx: output %ux%u", w, h);
}

bool GfxInit(DWORD width, DWORD height)
{
    if (g_headless) { Log("gfx: TOPSPIN_HEADLESS set, no window"); return false; }
    if (g_swap) return true;
    g_width = width; g_height = height;
    // real pixels on high-DPI screens (otherwise Windows scales the window up and the image gets blurry)
    {   typedef BOOL(WINAPI* SetCtx)(HANDLE);
        SetCtx f = (SetCtx)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
        if (!f || !f((HANDLE)-4 /* PER_MONITOR_AWARE_V2 */)) SetProcessDPIAware(); }
    g_windowReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, WindowThread, nullptr, 0, nullptr);
    WaitForSingleObject(g_windowReady, 5000);
    if (!g_hwnd) { Log("gfx: window creation failed"); return false; }

    // internal resolution from the monitor (or TOPSPIN_SCALE)
    if (const char* e = getenv("TOPSPIN_SCALE")) g_scale = (DWORD)atoi(e);
    else {
        RECT m = MonitorRectOf(g_hwnd, false);
        g_scale = (DWORD)floor((m.bottom - m.top) / (double)height + 0.5);
    }
    g_scale = g_scale < 1 ? 1 : g_scale > 4 ? 4 : g_scale;
    if (!getenv("TOPSPIN_SCALE") && g_scale < 2) g_scale = 2;   // supersampling even on small screens

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0 };
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 1, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr)) {
        Log("gfx: D3D11CreateDevice failed %08lx", hr);
        MessageBoxW(nullptr, L"Top Spin necesita una placa de video compatible con Direct3D 11.", L"Top Spin", MB_ICONERROR);
        return false;
    }

    IDXGIDevice* dxgiDev = nullptr; IDXGIAdapter* adapter = nullptr; IDXGIFactory2* factory = nullptr;
    g_dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);
    dxgiDev->GetAdapter(&adapter);
    adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
    DXGI_ADAPTER_DESC ad; adapter->GetDesc(&ad);

    RECT cr; GetClientRect(g_hwnd, &cr);
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = cr.right > 0 ? cr.right : width * 2; sd.Height = cr.bottom > 0 ? cr.bottom : height * 2;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_NONE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;   // the persistent buffer is the internal back buffer
    hr = factory->CreateSwapChainForHwnd(g_dev, g_hwnd, &sd, nullptr, nullptr, &g_swap);
    if (FAILED(hr)) { Log("gfx: CreateSwapChainForHwnd failed %08lx", hr); return false; }
    factory->MakeWindowAssociation(g_hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);   // our own fullscreen
    g_swapW = sd.Width; g_swapH = sd.Height;
    {   ID3D11Texture2D* bb = nullptr; g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        if (bb) { g_dev->CreateRenderTargetView(bb, nullptr, &g_swapRtv); bb->Release(); } }

    // internal back buffer (persistent, like the Xbox's)
    D3D11_TEXTURE2D_DESC bd = {};
    bd.Width = width * g_scale; bd.Height = height * g_scale; bd.MipLevels = 1; bd.ArraySize = 1;
    bd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; bd.SampleDesc.Count = 1;
    bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    g_dev->CreateTexture2D(&bd, nullptr, &g_backTex);
    g_dev->CreateRenderTargetView(g_backTex, nullptr, &g_rtv);
    g_dev->CreateShaderResourceView(g_backTex, nullptr, &g_backSrv);
    float black[4] = { 0, 0, 0, 1 }; g_ctx->ClearRenderTargetView(g_rtv, black);
    // depth/stencil buffer (Xbox D24S8)
    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = width * g_scale; dd.Height = height * g_scale; dd.MipLevels = 1; dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT; dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depth = nullptr;
    g_dev->CreateTexture2D(&dd, nullptr, &depth);
    g_dev->CreateDepthStencilView(depth, nullptr, &g_dsv);
    g_depthTex = depth;
    if (!CreateBlit()) return false;
    g_ctx->OMSetRenderTargets(1, &g_rtv, g_dsv);
    RenderInit();
    factory->Release(); adapter->Release(); dxgiDev->Release();

    char name[128]; WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, name, sizeof name, nullptr, nullptr);
    Log("gfx: D3D11 on %s, internal %lux%lu (scale %lux), output %ux%u, window %p", name, width * g_scale, height * g_scale,
        g_scale, g_swapW, g_swapH, g_hwnd);
    return true;
}

// Xbox D3DCLEAR flags: TARGET = 0xF0 (per channel), ZBUFFER = 0x01, STENCIL = 0x02. Color is ARGB.
void GfxClear(DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!g_swap) return;
    if (flags & 0xF0) {
        float c[4] = { ((color >> 16) & 0xFF) / 255.0f, ((color >> 8) & 0xFF) / 255.0f, (color & 0xFF) / 255.0f, (color >> 24) / 255.0f };
        g_ctx->ClearRenderTargetView(g_rtv, c);
    }
    UINT df = ((flags & 1) ? D3D11_CLEAR_DEPTH : 0) | ((flags & 2) ? D3D11_CLEAR_STENCIL : 0);
    if (df) g_ctx->ClearDepthStencilView(g_dsv, df, z, (UINT8)stencil);
}

// TOPSPIN_SCREENSHOT=N saves the back buffer of frame N as bin\screenshot_N.bmp (verification aid).
static void SaveTexture(ID3D11Texture2D* tex, const char* tag);
static void SaveScreenshot() { SaveTexture(g_backTex, ""); }
static void SaveTexture(ID3D11Texture2D* tex, const char* tag)
{
    D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(g_dev->CreateTexture2D(&d, nullptr, &st))) return;
    g_ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
        std::string mod = TestModule() + std::to_string(TestInstance());   // e.g. Game1, Menu2 (relaunches)
        char path[MAX_PATH]; sprintf(path, "%s\\screenshot%s_%s_%05lu.bmp", g_outDir.c_str(), tag, mod.c_str(), g_frameNo);
        FILE* f = fopen(path, "wb");
        if (f) {
            BITMAPFILEHEADER fh = {}; BITMAPINFOHEADER ih = {};
            ih.biSize = sizeof ih; ih.biWidth = d.Width; ih.biHeight = -(LONG)d.Height; ih.biPlanes = 1; ih.biBitCount = 32;
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + d.Width * d.Height * 4;
            fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
            for (UINT y = 0; y < d.Height; y++) fwrite((uint8_t*)m.pData + y * m.RowPitch, 4, d.Width, f);
            fclose(f);
            Log("gfx: screenshot %s", path);
        }
        g_ctx->Unmap(st, 0);
    }
    st->Release();
}

void GfxSaveScreenshotNow() { if (g_backTex) SaveScreenshot(); }

// Scales the internal back buffer into the swap chain, 4:3 centred with black bars.
static void Blit()
{
    if (!g_swapRtv || !g_blitState) return;
    ID3DDeviceContextState* prev = nullptr;
    g_ctx1->SwapDeviceContextState(g_blitState, &prev);
    float black[4] = { 0, 0, 0, 1 };
    g_ctx->ClearRenderTargetView(g_swapRtv, black);
    double aspect = (double)g_width / g_height;
    double vw = g_swapW, vh = g_swapW / aspect;
    if (vh > g_swapH) { vh = g_swapH; vw = g_swapH * aspect; }
    D3D11_VIEWPORT vp = { (float)floor((g_swapW - vw) / 2), (float)floor((g_swapH - vh) / 2), (float)floor(vw + 0.5), (float)floor(vh + 0.5), 0, 1 };
    g_ctx->OMSetRenderTargets(1, &g_swapRtv, nullptr);
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetState(g_blitRs);
    g_ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(nullptr, 0);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_blitVs, nullptr, 0);
    g_ctx->PSSetShader(g_blitPs, nullptr, 0);
    g_ctx->PSSetShaderResources(0, 1, &g_backSrv);
    g_ctx->PSSetSamplers(0, 1, &g_blitSampler);
    g_ctx->Draw(3, 0);
    // TOPSPIN_SHOTOUTPUT=N: also capture what the window shows (scaled, with the bars) on frame N
    static DWORD outShot = getenv("TOPSPIN_SHOTOUTPUT") ? atoi(getenv("TOPSPIN_SHOTOUTPUT")) : 0;
    if (outShot && g_frameNo == outShot) {
        ID3D11Texture2D* bb = nullptr; g_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        if (bb) { SaveTexture(bb, "OUT"); bb->Release(); }
    }
    ID3D11ShaderResourceView* none = nullptr;
    g_ctx->PSSetShaderResources(0, 1, &none);
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    g_ctx1->SwapDeviceContextState(prev, nullptr);
    if (prev) prev->Release();
}

// ------------------------------------------------------------------ frame pacing
// The Xbox shows frames on a 60 Hz (NTSC 59.94) display: interval n = one frame every n refreshes, immediate =
// no wait. When the PC display runs at ~60 Hz (or an exact multiple, up to 4 refreshes per Xbox frame) DXGI's
// vsync does the pacing; otherwise (75, 144, 165 Hz, 50 Hz TVs...) a high-resolution timer does.
static const double kXboxHz = 60000.0 / 1001.0;
static double QpcSeconds() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER c; QueryPerformanceCounter(&c); return (double)c.QuadPart / f.QuadPart; }

static double DisplayHz()
{
    static double hz = 60; static double lastCheck = -10;
    double now = QpcSeconds();
    if (now - lastCheck < 2.0) return hz;   // re-read now and then: the window may move to another monitor
    lastCheck = now;
    MONITORINFOEXW mi; mi.cbSize = sizeof mi;
    if (GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
        DEVMODEW dm = {}; dm.dmSize = sizeof dm;
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1) {
            double nhz = dm.dmDisplayFrequency;
            if (nhz != hz) Log("gfx: display refresh %.0f Hz", nhz);
            hz = nhz;
        }
    }
    return hz;
}

static void WaitUntil(double t)
{
    static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    for (;;) {
        double left = t - QpcSeconds();
        if (left <= 0) return;
        if (left > 0.0015) {
            if (timer) {
                LARGE_INTEGER due; due.QuadPart = -(LONGLONG)((left - 0.001) * 1e7);
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, 100);
            } else Sleep((DWORD)((left - 0.001) * 1000));
        } else YieldProcessor();
    }
}

static void PacedPresent(DWORD xboxInterval)
{
    static int forced = getenv("TOPSPIN_SWAPINTERVAL") ? atoi(getenv("TOPSPIN_SWAPINTERVAL")) : -1;   // tests
    UINT n = forced >= 0 ? (UINT)forced : (xboxInterval == 0 ? 1 : (xboxInterval & 0xF));   // 0 = DEFAULT (one)
    static UINT lastN = 99;
    if (n != lastN) { Log("gfx: presentation interval %lx -> %u", xboxInterval, n); lastN = n; }
    static double next = 0;
    double hz = DisplayHz(), mult = hz / kXboxHz;
    UINT k = (UINT)floor(mult + 0.5);
    static bool timerOnly = getenv("TOPSPIN_PACER") && !_stricmp(getenv("TOPSPIN_PACER"), "timer");   // tests
    bool vsyncPaced = !timerOnly && n > 0 && k >= 1 && fabs(mult - k) < 0.03 * k && n * k <= 4;
    if (vsyncPaced) {
        g_swap->Present(n * k, 0);
        next = 0;
        return;
    }
    if (n > 0) {
        double period = n / kXboxHz, now = QpcSeconds();
        if (next == 0 || now - next > period) next = now;   // first frame, or late: restart the schedule
        WaitUntil(next);
        next += period;
    }
    g_swap->Present(0, 0);
}

// TOPSPIN_FXSHOTS=N: the first N times a power-shot effect / ball trail starts, capture the next 30 frames (every 2nd)
static int g_fxLeft = getenv("TOPSPIN_FXSHOTS") ? atoi(getenv("TOPSPIN_FXSHOTS")) : 0, g_fxShots;
static DWORD g_fxLastFrame;
void GfxFxShots(const char* what)
{
    if (g_fxShots > 0 || g_fxLeft <= 0) { g_fxLastFrame = g_frameNo; return; }
    if (g_frameNo - g_fxLastFrame < 120) { g_fxLastFrame = g_frameNo; return; }   // same effect still running
    g_fxLeft--; g_fxShots = 30; g_fxLastFrame = g_frameNo;
    Log("gfx: %s at frame %lu: capturing", what, g_frameNo);
}

void GfxPresent(DWORD presentationInterval)
{
    if (!g_swap) return;
    g_frameNo++;
    // TOPSPIN_SHOTRANGE=a-b/step: dense captures of frames a..b (diagnostics of short effects)
    static DWORD rA, rB, rStep = [] { DWORD s = 0; if (const char* e = getenv("TOPSPIN_SHOTRANGE")) sscanf(e, "%lu-%lu/%lu", &rA, &rB, &s); return s ? s : 1; }();
    bool inRange = rB && g_frameNo >= rA && g_frameNo <= rB && (g_frameNo - rA) % rStep == 0;
    if ((g_shotFrame && (g_frameNo == g_shotFrame || g_frameNo == g_shotFrame * 2)) || (g_shotEvery && g_frameNo % g_shotEvery == 0) || inRange || (g_fxShots > 0 && (g_fxShots-- & 1) == 0)) SaveScreenshot();
    RenderFrameEnd();
    void RenderProfile(int cat, double ms);
    LARGE_INTEGER t0, t1, fq; QueryPerformanceCounter(&t0);
    LONG rw = InterlockedExchange(&g_resizeW, -1), rh = InterlockedExchange(&g_resizeH, -1);
    if (rw > 0 && rh > 0 && ((UINT)rw != g_swapW || (UINT)rh != g_swapH)) ResizeSwap((UINT)rw, (UINT)rh);
    Blit();
    PacedPresent(presentationInterval);
    QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&fq); RenderProfile(4, (t1.QuadPart - t0.QuadPart) * 1000.0 / fq.QuadPart);
    g_ctx->OMSetRenderTargets(1, &g_rtv, g_dsv);
}
