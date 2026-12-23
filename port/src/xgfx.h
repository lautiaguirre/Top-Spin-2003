// Interface between the Xbox D3D8 HLE layer (d3d_headless.cpp) and the D3D11 renderer (render.cpp, gfx.cpp).
#pragma once
#include "core.h"

// Decoded view of an Xbox pixel container (texture or surface), ours or created by the title.
struct XTexDesc {
    const uint8_t* mem;     // level 0, face 0
    DWORD width, height;    // level 0
    DWORD levels;
    DWORD format;           // Xbox D3DFORMAT code
    DWORD pitch;            // linear formats only (0 = swizzled / compressed)
    bool  cube;
};
bool XTexDescribe(const void* res, XTexDesc* d);


// gfx.cpp
struct ID3D11Device; struct ID3D11DeviceContext; struct ID3D11RenderTargetView; struct ID3D11DepthStencilView;
bool GfxInit(DWORD width, DWORD height);
bool GfxActive();
void GfxClear(DWORD flags, DWORD color, float z, DWORD stencil);
void GfxPresent(DWORD presentationInterval);   // Xbox D3DPRESENT_INTERVAL_* value
ID3D11Device*           GfxDevice();
ID3D11DeviceContext*    GfxContext();
ID3D11RenderTargetView* GfxBackBuffer();
ID3D11DepthStencilView* GfxDepth();
DWORD GfxWidth();
DWORD GfxHeight();
DWORD GfxScale();
struct ID3D11Texture2D;
ID3D11Texture2D* GfxBackTexture();
ID3D11Texture2D* GfxDepthTexture();      // internal resolution multiplier of the back buffer

// render.cpp
void RenderInit();
void RenderSetTexture(DWORD stage, const void* tex);
void RenderSetRenderStateSimple(DWORD method, DWORD value);
void RenderSetRenderState(DWORD index, DWORD value);
DWORD RenderPresentInterval();
void RenderDefaultStates();
// draws from user memory with an FVF vertex layout (returns false when the layout is not supported yet)
bool RenderDrawUP(DWORD fvf, DWORD prim, DWORD count, const void* data, DWORD stride, const WORD* indices);
void RenderFrameEnd();
// D3D overlay (video scaler): draws a (YUY2) surface over the frame, src/dst = RECT {l, t, r, b} or null = whole
void RenderDrawOverlay(const void* surface, const LONG* src, const LONG* dst);
void RenderSetBackBufferMemory(const void* color, DWORD colorBytes, const void* depth, DWORD depthBytes);
void RenderSetTransform(DWORD state, const float* m);   // D3DTS_* (Xbox numbering)
void RenderForgetMemory(const void* mem);   // a resource's memory was freed (drop render targets tied to it)
// programmable vertex shaders (vsh.cpp translates NV2A microcode)
DWORD RenderCreateVertexShader(const DWORD* decl, const DWORD* func);
void  RenderSetVertexShaderConstant(int reg, const float* data, DWORD count);   // hardware register (D3D + 96)
void  RenderGetVertexShaderConstant(int reg, float* data, DWORD count);
void  RenderSetViewport(const DWORD* vp);
void  RenderLoadProgram(const DWORD* func, DWORD address);
void  RenderLoadShaderProgram(DWORD handle, DWORD address);
DWORD RenderSelectDirect(const DWORD* vaf, DWORD address);
DWORD RenderSelect(DWORD handle, DWORD address);
void  RenderPushMethod(DWORD method, DWORD value);
void  RenderPushStats();
void  RenderSetRenderTarget(const void* color, const void* depth, bool isBack);
void  RenderClear(DWORD count, const LONG* rects, DWORD flags, DWORD color, float z, DWORD stencil);
void  RenderSetPixelShaderDef(const DWORD* def);   // nullptr = fixed function
void  RenderSetPixelShaderConstant(DWORD reg, const float* data, DWORD count);
void  RenderSetTextureStageState(DWORD stage, DWORD index, DWORD value);
void  RenderAllowVertexCache(bool allow);   // next programmable draw reads from vertex buffers (cacheable)
void  RenderNotifyVertexShader(DWORD h);
void  RenderCopyRects(const void* src, const LONG* rects, DWORD n, const void* dst, const LONG* points);
void  RenderNotifyTarget(bool isBackBuffer);
bool  RenderDrawProgrammable(DWORD handle, DWORD prim, DWORD start, DWORD count, const WORD* indices, DWORD baseVertex,
                             const uint8_t* const* streamMem, const DWORD* streamStride);
