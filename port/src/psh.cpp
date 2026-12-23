// Xbox pixel pipeline -> HLSL ps_5_0.
//  1) Pixel shaders (D3DPIXELSHADERDEF): NV2A register combiners - up to 8 general combiner stages
//     (RGB + alpha portions) and a final combiner, plus per-stage texture modes.
//  2) Fixed function (pixel shader 0): texture stage states (COLOROP/ALPHAOP/args), as the XDK would
//     program the combiners itself.
// Constant values are not baked in: they come from the PS constant buffer, so one shader serves every value.
#include "core.h"
#include <string>
#include <stdio.h>

// D3DPIXELSHADERDEF, same order as D3D__RenderState[0..56] + the three mapping dwords
enum {
    PS_ALPHA_IN = 0, PS_FINAL_ABCD = 8, PS_FINAL_EFG = 9, PS_CONST0 = 10, PS_CONST1 = 18, PS_ALPHA_OUT = 26,
    PS_RGB_IN = 34, PS_COMPARE = 42, PS_FINAL_C0 = 43, PS_FINAL_C1 = 44, PS_RGB_OUT = 45, PS_COUNT = 53,
    PS_TEXMODES = 54, PS_DOTMAP = 55, PS_INPUTTEX = 56, PS_C0MAP = 57, PS_C1MAP = 58, PS_FINALMAP = 59, PS_DWORDS = 60
};

// Common declarations for both generators. Inputs match the vertex stage output (VSOut).
static const char* kPsHeader = R"(
struct PSIn { float4 pos : SV_Position; float4 d0 : COLOR0; float4 d1 : COLOR1; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; float fog : FOG; };
cbuffer PSC : register(b1) {
    float4 SC0[8];      // per-stage combiner constant 0 (already resolved from PSConstant0 / D3D constants)
    float4 SC1[8];
    float4 FC0, FC1;    // final combiner constants
    float4 tfactor;     // D3DRS_TEXTUREFACTOR
    float4 alphaTest;   // x enabled, y ref, z func
    float4 uvScale[4];  // xy: texel->normalized for linear textures, z: texture bound
    float4 bumpEnv[4];  // mat00, mat01, mat10, mat11 per stage
    float4 fogColor;
    float4 colorKey[4]; // D3DTSS_COLORKEYCOLOR per stage
    float4 shadow[4];   // x: stage samples a depth buffer (shadow map), y: 1 / depth-buffer z scale, z: D3DRS_SHADOWFUNC
};
Texture2D tex0 : register(t0); Texture2D tex1 : register(t1); Texture2D tex2 : register(t2); Texture2D tex3 : register(t3);
SamplerState smp0 : register(s0); SamplerState smp1 : register(s1); SamplerState smp2 : register(s2); SamplerState smp3 : register(s3);
bool Cmp(float a, float b, int f) {
    if (f == 0) return false; if (f == 1) return a < b; if (f == 2) return a == b; if (f == 3) return a <= b;
    if (f == 4) return a > b; if (f == 5) return a != b; if (f == 6) return a >= b; return true;
}
float2 Proj(float4 t) { return t.xy / (t.w != 0 ? t.w : 1.0); }
// NV2A shadow buffers: sampling a depth-format texture compares the texture coordinate's r/q (in depth-buffer
// units) with the stored depth; 4 taps (Gather) give the filtered edge the hardware produces.
float4 ShadowSample(Texture2D t, SamplerState s, float4 tc, float2 uvs, float4 sh) {
    float q = tc.w != 0 ? tc.w : 1.0;
    float zr = tc.z / q * sh.y;
    float4 g = t.Gather(s, tc.xy / q * uvs);
    int f = (int)sh.z;
    float lit = ((Cmp(zr, g.x, f) ? 1 : 0) + (Cmp(zr, g.y, f) ? 1 : 0) + (Cmp(zr, g.z, f) ? 1 : 0) + (Cmp(zr, g.w, f) ? 1 : 0)) * 0.25;
    return lit.xxxx;
}
// The D24S8 depth buffer read through a colour format (A8B8G8R8 view of its memory): bytes are stencil, depth[7:0],
// depth[15:8], depth[23:16] -> R, G, B, A. Unfiltered (Load), like reading the raw words.
float4 DepthAsColor(Texture2D t, float4 tc, float2 uvs) {
    uint w, h; t.GetDimensions(w, h);
    float2 uv = Proj(tc) * uvs;
    int2 p = clamp(int2(uv * float2(w, h)), int2(0, 0), int2(w - 1, h - 1));
    uint d = (uint)(t.Load(int3(p, 0)).r * 16777215.0 + 0.5);
    return float4(0, (d & 255) / 255.0, ((d >> 8) & 255) / 255.0, (d >> 16) / 255.0);
}
)";

static const char* kRegName[16] = { "Z", "C0", "C1", "FOG", "V0", "V1", "?6", "?7", "T0", "T1", "T2", "T3", "R0", "R1", "VR", "EF" };

static std::string Reg(int r, int stage)
{
    switch (r) {
    case 0: return "float4(0,0,0,0)";
    case 1: return stage < 0 ? "FC0" : "SC0[" + std::to_string(stage) + "]";
    case 2: return stage < 0 ? "FC1" : "SC1[" + std::to_string(stage) + "]";
    case 3: return "float4(fogColor.rgb, i.fog)";
    case 4: return "V0"; case 5: return "V1";
    case 8: return "T0"; case 9: return "T1"; case 10: return "T2"; case 11: return "T3";
    case 12: return "R0"; case 13: return "R1";
    case 14: return "VR"; case 15: return "EF";
    }
    return "float4(0,0,0,0)";
}
// One 8-bit combiner input: reg (bits 0-3), alpha channel (bit 4), mapping (bits 5-7). rgb = RGB portion.
static std::string Input(DWORD in, bool rgb, int stage)
{
    int r = in & 15, alpha = (in >> 4) & 1, map = (in >> 5) & 7;
    std::string v = Reg(r, stage);
    if (rgb) v = alpha ? "(" + v + ").aaa" : "(" + v + ").rgb";
    else v = alpha ? "(" + v + ").a" : "(" + v + ").b";
    switch (map) {
    case 0: return "max(" + v + ", 0)";                 // UNSIGNED_IDENTITY
    case 1: return "(1 - saturate(" + v + "))";         // UNSIGNED_INVERT
    case 2: return "(2 * max(" + v + ", 0) - 1)";       // EXPAND_NORMAL
    case 3: return "(1 - 2 * max(" + v + ", 0))";       // EXPAND_NEGATE
    case 4: return "(max(" + v + ", 0) - 0.5)";         // HALFBIAS_NORMAL
    case 5: return "(0.5 - max(" + v + ", 0))";         // HALFBIAS_NEGATE
    case 6: return "(" + v + ")";                       // SIGNED_IDENTITY
    default: return "(-(" + v + "))";                   // SIGNED_NEGATE
    }
}
static std::string OutMap(const std::string& x, int m)
{
    switch (m) {
    case 1: return "clamp(" + x + " - 0.5, -1, 1)";
    case 2: return "clamp(" + x + " * 2, -1, 1)";
    case 3: return "clamp((" + x + " - 0.5) * 2, -1, 1)";
    case 4: return "clamp(" + x + " * 4, -1, 1)";
    case 6: return "clamp(" + x + " * 0.5, -1, 1)";
    default: return "clamp(" + x + ", -1, 1)";
    }
}
// D3DTSS_COLORKEYOP (index 9: 1 alpha, 2 rgba, 3 kill) and D3DTSS_ALPHAKILL (index 11: 4 = kill alpha 0)
static std::string KeyCode(int s, const DWORD* tss)
{
    if (!tss) return "";
    const DWORD* t = tss + s * 32;
    std::string n = std::to_string(s), code;
    std::string match = "all(abs(T" + n + " - colorKey[" + n + "]) < 0.02)";
    switch (t[9] & 3) {
    case 1: code += "  if (" + match + ") T" + n + ".a = 0;\n"; break;
    case 2: code += "  if (" + match + ") T" + n + " = float4(0,0,0,0);\n"; break;
    case 3: code += "  if (" + match + ") discard;\n"; break;
    }
    if (t[11] & 4) code += "  if (T" + n + ".a == 0) discard;\n";
    return code;
}
static std::string TexSample(int s, int mode, const DWORD* d)
{
    std::string n = std::to_string(s), tc = "i.t" + n;
    std::string sc = "uvScale[" + n + "].xy";
    switch (mode) {
    case 0: return "  float4 T" + n + " = float4(0,0,0,0);\n";
    case 1: case 2: case 3:   // PROJECT2D / PROJECT3D / CUBEMAP (cube: sampled as 2D until cubemaps exist)
        return "  float4 T" + n + " = shadow[" + n + "].x > 1.5 ? DepthAsColor(tex" + n + ", " + tc + ", " + sc + ") : "
               "shadow[" + n + "].x > 0 ? ShadowSample(tex" + n + ", smp" + n + ", " + tc + ", " + sc + ", shadow[" + n + "]) : "
               "uvScale[" + n + "].z > 0 ? tex" + n + ".Sample(smp" + n + ", Proj(" + tc + ") * " + sc + ") : float4(1,1,1,1);\n";
    case 4: return "  float4 T" + n + " = saturate(" + tc + ");\n";   // PASSTHRU
    case 5: {                                                            // CLIPPLANE
        DWORD cmp = (d[PS_COMPARE] >> (s * 4)) & 15;
        std::string code = "  float4 T" + n + " = float4(0,0,0,0);\n";
        const char* c = "xyzw";
        for (int k = 0; k < 4; k++) code += std::string("  if (") + tc + "." + c[k] + ((cmp >> k) & 1 ? " < 0" : " >= 0") + ") discard;\n";
        return code;
    }
    case 6: case 7: {                                                    // BUMPENVMAP(_LUM): offset by previous stage du/dv
        int src = s ? s - 1 : 0;
        std::string p = "T" + std::to_string(src);
        std::string m = "bumpEnv[" + n + "]";
        return "  float2 du" + n + " = " + p + ".rg * 2 - 1;\n"
               "  float4 T" + n + " = uvScale[" + n + "].z > 0 ? tex" + n + ".Sample(smp" + n + ", (Proj(" + tc + ") + float2(dot(du" + n + ", " + m + ".xz), dot(du" + n + ", " + m + ".yw))) * " + sc + ") : float4(1,1,1,1);\n";
    }
    case 9: case 10: case 11: case 12: case 13: case 14: case 17: case 18: {
        // Dot-product addressing: dp_n = dot(texcoord_n.xyz, mapped color of an earlier stage's texture).
        // DOTPRODUCT only produces dp_n; DOT_ST samples at (dp_{n-1}, dp_n); DOT_STR_3D/CUBE use 3 dots (2D here).
        int srcStage = s == 1 ? 0 : (int)((d[PS_INPUTTEX] >> (s == 2 ? 16 : 20)) & 0xF);
        if (srcStage >= s) srcStage = 0;
        DWORD map = (d[PS_DOTMAP] >> (4 * (s - 1))) & 7;
        std::string src = "T" + std::to_string(srcStage) + ".rgb";
        std::string v;
        switch (map) {
        case 0: v = src; break;                                   // ZERO_TO_ONE
        case 1: case 2: case 3: v = "(" + src + " * 2 - 1)"; break; // MINUS1_TO_1 (D3D/GL/NV)
        default: v = src; break;                                  // HILO modes: approximated
        }
        std::string code = "  dp" + n + " = dot(" + tc + ".xyz, " + v + ");\n";
        if (mode == 17 || mode == 10) code += "  float4 T" + n + " = float4(dp" + n + ", dp" + n + ", dp" + n + ", dp" + n + ");\n";
        else {
            std::string first = s >= 2 && mode >= 13 && mode <= 14 ? "dp" + std::to_string(s - 2) : "dp" + std::to_string(s - 1);
            if (mode >= 13 && mode <= 14) first = "dp" + std::to_string(s - 1);
            code += "  float4 T" + n + " = uvScale[" + n + "].z > 0 ? tex" + n + ".Sample(smp" + n + ", float2(" + first + ", dp" + n + ") * " + sc + ") : float4(1,1,1,1);\n";
        }
        return code;
    }
    default:
        return "  float4 T" + n + " = uvScale[" + n + "].z > 0 ? tex" + n + ".Sample(smp" + n + ", Proj(" + tc + ") * " + sc + ") : float4(1,1,1,1);\n";
    }
}

std::string PshCombinersToHlsl(const DWORD* d, const DWORD* tss)
{
    std::string h = kPsHeader;
    h += "float4 main(PSIn i) : SV_Target {\n";
    h += "  float4 V0 = i.d0, V1 = i.d1;\n  float dp0 = 0, dp1 = 0, dp2 = 0, dp3 = 0;\n";
    DWORD modes = d[PS_TEXMODES];
    for (int s = 0; s < 4; s++) { DWORD m = (modes >> (s * 5)) & 31; h += TexSample(s, m, d); if (m) h += KeyCode(s, tss); }
    h += "  float4 R0 = float4(0, 0, 0, T0.a), R1 = float4(0,0,0,0);\n";   // r0.a starts as t0.a
    int count = d[PS_COUNT] & 0xF;
    if (count > 8) count = 8;
    char b[64];
    for (int s = 0; s < count; s++) {
        DWORD rin = d[PS_RGB_IN + s], ain = d[PS_ALPHA_IN + s], rout = d[PS_RGB_OUT + s], aout = d[PS_ALPHA_OUT + s];
        sprintf(b, "  { // stage %d\n", s); h += b;
        // RGB portion
        std::string A = Input(rin >> 24, true, s), B = Input((rin >> 16) & 255, true, s), C = Input((rin >> 8) & 255, true, s), D = Input(rin & 255, true, s);
        DWORD rf = rout >> 12;
        h += "    float3 rab = " + std::string((rf & 2) ? "dot(" + A + ", " + B + ").xxx" : A + " * " + B) + ";\n";
        h += "    float3 rcd = " + std::string((rf & 1) ? "dot(" + C + ", " + D + ").xxx" : C + " * " + D) + ";\n";
        h += "    float3 rsum = " + std::string((rf & 4) ? "(R0.a >= 0.5) ? rcd : rab" : "rab + rcd") + ";\n";
        int rm = (rf >> 3) & 7;
        h += "    rab = " + OutMap("rab", rm) + "; rcd = " + OutMap("rcd", rm) + "; rsum = " + OutMap("rsum", rm) + ";\n";
        // alpha portion
        std::string a = Input(ain >> 24, false, s), bb = Input((ain >> 16) & 255, false, s), c = Input((ain >> 8) & 255, false, s), dd = Input(ain & 255, false, s);
        DWORD af = aout >> 12;
        h += "    float aab = " + a + " * " + bb + ";\n";
        h += "    float acd = " + c + " * " + dd + ";\n";
        h += "    float asum = " + std::string((af & 4) ? "(R0.a >= 0.5) ? acd : aab" : "aab + acd") + ";\n";
        int am = (af >> 3) & 7;
        h += "    aab = " + OutMap("aab", am) + "; acd = " + OutMap("acd", am) + "; asum = " + OutMap("asum", am) + ";\n";
        // writes (after every read of this stage)
        auto wr = [&](int reg, const std::string& v, const char* comp) {
            if (reg == 0 || reg == 1 || reg == 2 || reg == 3 || reg > 13) return;
            h += "    " + Reg(reg, s) + "." + comp + " = " + v + ";\n";
        };
        wr((rout >> 4) & 15, "rab", "rgb"); wr(rout & 15, "rcd", "rgb"); wr((rout >> 8) & 15, "rsum", "rgb");
        wr((aout >> 4) & 15, "aab", "a"); wr(aout & 15, "acd", "a"); wr((aout >> 8) & 15, "asum", "a");
        if (rf & 0x80) wr((rout >> 4) & 15, "rab.b", "a");   // AB_BLUE_TO_ALPHA
        if (rf & 0x40) wr(rout & 15, "rcd.b", "a");          // CD_BLUE_TO_ALPHA
        h += "  }\n";
    }
    DWORD abcd = d[PS_FINAL_ABCD], efg = d[PS_FINAL_EFG];
    if (abcd || efg) {
        DWORD fl = efg & 0xFF;
        h += std::string("  float4 VR = float4(") + ((fl & 0x40) ? "1 - V1.rgb" : "V1.rgb") + " + " + ((fl & 0x20) ? "1 - R0.rgb" : "R0.rgb") + ", 0);\n";
        if (fl & 0x80) h += "  VR = saturate(VR);\n";
        std::string E = Input(efg >> 24, true, -1), F = Input((efg >> 16) & 255, true, -1);
        h += "  float4 EF = float4(" + E + " * " + F + ", 0);\n";
        std::string A = Input(abcd >> 24, true, -1), B = Input((abcd >> 16) & 255, true, -1), C = Input((abcd >> 8) & 255, true, -1), D = Input(abcd & 255, true, -1);
        std::string G = Input((efg >> 8) & 255, false, -1);
        h += "  float4 o = float4(saturate(" + A + " * " + B + " + (1 - " + A + ") * " + C + " + " + D + "), saturate(" + G + "));\n";
    } else {
        h += "  float4 o = saturate(R0);\n";
    }
    h += "  if (alphaTest.x > 0 && !Cmp(o.a, alphaTest.y, (int)alphaTest.z)) discard;\n";
    h += "  return o;\n}\n";
    return h;
}

// ------------------------------------------------------------------ fixed function (texture stage states)
// tss: D3D__TextureState[4][32] (Xbox order: ...COLOROP 12, COLORARG0 13, ARG1 14, ARG2 15, ALPHAOP 16,
// ALPHAARG0 17, ARG1 18, ARG2 19, RESULTARG 20, ..., TEXCOORDINDEX 28)
enum { TSS_COLOROP = 12, TSS_COLORARG0 = 13, TSS_COLORARG1 = 14, TSS_COLORARG2 = 15, TSS_ALPHAOP = 16, TSS_ALPHAARG0 = 17,
       TSS_ALPHAARG1 = 18, TSS_ALPHAARG2 = 19, TSS_RESULTARG = 20, TSS_TEXCOORDINDEX = 28 };

static std::string Arg(DWORD a, int s, bool alpha)
{
    std::string v;
    switch (a & 0xF) {
    case 0: v = "i.d0"; break;           // DIFFUSE
    case 1: v = "cur"; break;            // CURRENT
    case 2: v = "T" + std::to_string(s); break;   // TEXTURE
    case 3: v = "tfactor"; break;        // TFACTOR
    case 4: v = "i.d1"; break;           // SPECULAR
    case 5: v = "tmp"; break;            // TEMP
    default: v = "float4(1,1,1,1)"; break;
    }
    if (a & 0x20) v = "(" + v + ").aaaa";             // ALPHAREPLICATE
    if (a & 0x10) v = "(1 - " + v + ")";             // COMPLEMENT
    return alpha ? "(" + v + ").a" : "(" + v + ").rgb";
}
// Xbox D3DTEXTUREOP values (differ from PC D3D8 from 12 on)
static std::string Op(DWORD op, const std::string& a0, const std::string& a1, const std::string& a2, int s, bool alpha)
{
    std::string ta = "T" + std::to_string(s) + ".a", one = alpha ? "1.0" : "float3(1,1,1)";
    switch (op) {
    case 2: return a1;                                   // SELECTARG1
    case 3: return a2;                                   // SELECTARG2
    case 4: return a1 + " * " + a2;                      // MODULATE
    case 5: return "2 * " + a1 + " * " + a2;             // MODULATE2X
    case 6: return "4 * " + a1 + " * " + a2;             // MODULATE4X
    case 7: return a1 + " + " + a2;                      // ADD
    case 8: return a1 + " + " + a2 + " - 0.5";           // ADDSIGNED
    case 9: return "2 * (" + a1 + " + " + a2 + " - 0.5)";// ADDSIGNED2X
    case 10: return a1 + " - " + a2;                     // SUBTRACT
    case 11: return a1 + " + " + a2 + " * (1 - " + a1 + ")";   // ADDSMOOTH
    case 12: return "lerp(" + a2 + ", " + a1 + ", i.d0.a)";    // BLENDDIFFUSEALPHA
    case 13: return "lerp(" + a2 + ", " + a1 + ", cur.a)";     // BLENDCURRENTALPHA
    case 14: return "lerp(" + a2 + ", " + a1 + ", " + ta + ")";// BLENDTEXTUREALPHA
    case 15: return "lerp(" + a2 + ", " + a1 + ", tfactor.a)"; // BLENDFACTORALPHA
    case 16: return a1 + " + " + a2 + " * (1 - " + ta + ")";   // BLENDTEXTUREALPHAPM
    case 17: return a1;                                  // PREMODULATE (approx.)
    case 18: return alpha ? a1 : a1 + " + (" + a1 + ") * 0 + " + a2;   // MODULATEALPHA_ADDCOLOR (approx.)
    case 22: return alpha ? "saturate(dot(" + a1 + " * 2 - 1, " + a2 + " * 2 - 1))" : "saturate(dot(" + a1 + " * 2 - 1, " + a2 + " * 2 - 1)).xxx";   // DOTPRODUCT3
    case 23: return a0 + " + " + a1 + " * " + a2;        // MULTIPLYADD
    case 24: return "lerp(" + a2 + ", " + a1 + ", " + a0 + ")";   // LERP
    default: return a1;
    }
}

std::string PshFixedToHlsl(const DWORD* tss /* [4][32] */, DWORD boundMask)
{
    std::string h = kPsHeader;
    h += "float4 main(PSIn i) : SV_Target {\n";
    for (int s = 0; s < 4; s++) {
        const DWORD* t = tss + s * 32;
        DWORD ci = t[TSS_TEXCOORDINDEX] & 3;
        std::string n = std::to_string(s), tc = "i.t" + std::to_string(ci);
        if (boundMask & (1u << s))
            h += "  float4 T" + n + " = tex" + n + ".Sample(smp" + n + ", Proj(" + tc + ") * uvScale[" + n + "].xy);\n";
        else h += "  float4 T" + n + " = float4(1,1,1,1);\n";
        if (boundMask & (1u << s)) h += KeyCode(s, tss);
    }
    h += "  float4 cur = i.d0, tmp = float4(0,0,0,0);\n";
    for (int s = 0; s < 4; s++) {
        const DWORD* t = tss + s * 32;
        DWORD cop = t[TSS_COLOROP], aop = t[TSS_ALPHAOP];
        if (cop <= 1) break;   // DISABLE ends the cascade
        std::string c = Op(cop, Arg(t[TSS_COLORARG0], s, false), Arg(t[TSS_COLORARG1], s, false), Arg(t[TSS_COLORARG2], s, false), s, false);
        std::string a = aop <= 1 ? "cur.a" : Op(aop, Arg(t[TSS_ALPHAARG0], s, true), Arg(t[TSS_ALPHAARG1], s, true), Arg(t[TSS_ALPHAARG2], s, true), s, true);
        std::string dst = (t[TSS_RESULTARG] & 0xF) == 5 ? "tmp" : "cur";
        h += "  { float3 c = saturate(" + c + "); float a = saturate(" + a + "); " + dst + " = float4(c, a); }\n";
    }
    h += "  if (alphaTest.x > 0 && !Cmp(cur.a, alphaTest.y, (int)alphaTest.z)) discard;\n";
    h += "  return cur;\n}\n";
    return h;
}

// Short description for logs.
std::string PshDescribe(const DWORD* d)
{
    char b[256];
    sprintf(b, "stages %lu texmodes %05lx final %08lx/%08lx", d[PS_COUNT] & 0xF, d[PS_TEXMODES], d[PS_FINAL_ABCD], d[PS_FINAL_EFG]);
    std::string s = b;
    for (DWORD i = 0; i < (d[PS_COUNT] & 0xF) && i < 8; i++) {
        sprintf(b, " | s%lu rgb %08lx>%05lx a %08lx>%05lx", i, d[PS_RGB_IN + i], d[PS_RGB_OUT + i], d[PS_ALPHA_IN + i], d[PS_ALPHA_OUT + i]);
        s += b;
    }
    return s;
}
