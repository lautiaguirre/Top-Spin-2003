// NV2A (Xbox) vertex program microcode -> HLSL vs_5_0.
// Each instruction is 4 dwords (dword 0 unused) pairing a MAC op and an ILU op that read their inputs
// before either result is written. Field layout follows the NV2A "Kelvin" vertex program format.
#include "core.h"
#include <vector>
#include <string>
#include <stdio.h>

struct VshField { int dw, pos, bits; };
enum VshFld {
    F_ILU, F_MAC, F_CONST, F_V,
    F_A_NEG, F_A_SX, F_A_SY, F_A_SZ, F_A_SW, F_A_R, F_A_MUX,
    F_B_NEG, F_B_SX, F_B_SY, F_B_SZ, F_B_SW, F_B_R, F_B_MUX,
    F_C_NEG, F_C_SX, F_C_SY, F_C_SZ, F_C_SW, F_C_RHI, F_C_RLO, F_C_MUX,
    F_OUT_MAC_MASK, F_OUT_R, F_OUT_ILU_MASK, F_OUT_O_MASK, F_OUT_ORB, F_OUT_ADDR, F_OUT_MUX, F_A0X, F_FINAL
};
static const VshField kFields[] = {
    {1,25,3},{1,21,4},{1,13,8},{1,9,4},
    {1,8,1},{1,6,2},{1,4,2},{1,2,2},{1,0,2},{2,28,4},{2,26,2},
    {2,25,1},{2,23,2},{2,21,2},{2,19,2},{2,17,2},{2,13,4},{2,11,2},
    {2,10,1},{2,8,2},{2,6,2},{2,4,2},{2,2,2},{2,0,2},{3,30,2},{3,28,2},
    {3,24,4},{3,20,4},{3,16,4},{3,12,4},{3,11,1},{3,3,8},{3,2,1},{3,1,1},{3,0,1},
};
static DWORD Fld(const DWORD* in, VshFld f)
{
    const VshField& d = kFields[f];
    return (in[d.dw] >> d.pos) & ((1u << d.bits) - 1);
}

enum { MUX_R = 1, MUX_V = 2, MUX_C = 3 };
static const char* kMac[] = { "nop", "mov", "mul", "add", "mad", "dp3", "dph", "dp4", "dst", "min", "max", "slt", "sge", "arl", "?14", "?15" };
static const char* kIlu[] = { "nop", "mov", "rcp", "rcc", "rsq", "exp", "log", "lit" };
static const char* kOut[] = { "oPos", "o1", "o2", "oD0", "oD1", "oFog", "oPts", "oB0", "oB1", "oT0", "oT1", "oT2", "oT3", "o13", "o14", "o15" };

// Parses a function as passed to CreateVertexShader / LoadVertexShaderProgram:
// header dword (low word = type: 0x2078 program, 0x7778 write, 0x7378 state; high word = instruction count)
// followed by count * 4 dwords. Stops early at the FINAL flag.
bool VshParse(const DWORD* func, std::vector<DWORD>& out, DWORD* type)
{
    if (!func || !MemReadable(func, 4)) return false;
    DWORD hdr = func[0];
    DWORD n = hdr >> 16;
    if (type) *type = hdr & 0xFFFF;
    if (!n || n > 136 || !MemReadable(func, 4 + n * 16)) return false;
    out.assign(func + 1, func + 1 + n * 4);
    for (DWORD i = 0; i < n; i++) if (Fld(&out[i * 4], F_FINAL)) { out.resize((i + 1) * 4); break; }
    return true;
}

// ------------------------------------------------------------------ source operands
struct Src { int mux, reg; bool neg; int sw[4]; };
static Src ReadSrc(const DWORD* in, int which)
{
    Src s;
    if (which == 0) { s.mux = Fld(in, F_A_MUX); s.reg = Fld(in, F_A_R); s.neg = Fld(in, F_A_NEG); s.sw[0] = Fld(in, F_A_SX); s.sw[1] = Fld(in, F_A_SY); s.sw[2] = Fld(in, F_A_SZ); s.sw[3] = Fld(in, F_A_SW); }
    else if (which == 1) { s.mux = Fld(in, F_B_MUX); s.reg = Fld(in, F_B_R); s.neg = Fld(in, F_B_NEG); s.sw[0] = Fld(in, F_B_SX); s.sw[1] = Fld(in, F_B_SY); s.sw[2] = Fld(in, F_B_SZ); s.sw[3] = Fld(in, F_B_SW); }
    else { s.mux = Fld(in, F_C_MUX); s.reg = (Fld(in, F_C_RHI) << 2) | Fld(in, F_C_RLO); s.neg = Fld(in, F_C_NEG); s.sw[0] = Fld(in, F_C_SX); s.sw[1] = Fld(in, F_C_SY); s.sw[2] = Fld(in, F_C_SZ); s.sw[3] = Fld(in, F_C_SW); }
    return s;
}
static std::string SrcName(const DWORD* in, const Src& s, bool hlsl)
{
    char b[64];
    int c = Fld(in, F_CONST);
    bool rel = Fld(in, F_A0X) != 0;
    switch (s.mux) {
    case MUX_R: if (hlsl) sprintf(b, s.reg == 12 ? "O[0]" : "R[%d]", s.reg); else sprintf(b, "r%d", s.reg); break;
    case MUX_V: sprintf(b, hlsl ? "V[%d]" : "v%d", Fld(in, F_V)); break;
    case MUX_C:
        if (hlsl) { if (rel) sprintf(b, "C[clamp(a0 + %d, 0, 191)]", c); else sprintf(b, "C[%d]", c); }
        else { if (rel) sprintf(b, "c[a0.x+%d]", c - 96); else sprintf(b, "c%d", c - 96); }
        break;
    default: sprintf(b, hlsl ? "float4(0,0,0,0)" : "?"); break;
    }
    std::string r = b;
    static const char xyzw[] = "xyzw";
    if (!(s.sw[0] == 0 && s.sw[1] == 1 && s.sw[2] == 2 && s.sw[3] == 3)) {
        r += '.';
        for (int i = 0; i < 4; i++) r += xyzw[s.sw[i]];
    }
    if (s.neg) r = (hlsl ? "(-" : "-") + r + (hlsl ? ")" : "");
    return r;
}
static std::string MaskStr(DWORD m)
{
    std::string r;
    if (m & 8) r += 'x'; if (m & 4) r += 'y'; if (m & 2) r += 'z'; if (m & 1) r += 'w';
    return r;
}

// ------------------------------------------------------------------ disassembly (log / debugging)
std::string VshDisassemble(const std::vector<DWORD>& prog)
{
    std::string out;
    char line[256];
    for (size_t i = 0; i * 4 < prog.size(); i++) {
        const DWORD* in = &prog[i * 4];
        DWORD mac = Fld(in, F_MAC), ilu = Fld(in, F_ILU);
        DWORD macMask = Fld(in, F_OUT_MAC_MASK), iluMask = Fld(in, F_OUT_ILU_MASK), oMask = Fld(in, F_OUT_O_MASK);
        DWORD outR = Fld(in, F_OUT_R), orb = Fld(in, F_OUT_ORB), addr = Fld(in, F_OUT_ADDR), mux = Fld(in, F_OUT_MUX);
        std::string a = SrcName(in, ReadSrc(in, 0), false), b = SrcName(in, ReadSrc(in, 1), false), c = SrcName(in, ReadSrc(in, 2), false);
        std::string s;
        auto oName = [&]() -> std::string {
            char t[32];
            if (orb) return kOut[addr & 15];
            sprintf(t, "c%d", (int)addr - 96); return t;
        };
        if (mac) {
            std::string dst;
            if (macMask) dst += "r" + std::to_string(outR) + "." + MaskStr(macMask);
            if (oMask && mux == 0) dst += (dst.empty() ? "" : ",") + oName() + "." + MaskStr(oMask);
            if (mac == 13) dst = "a0.x";
            sprintf(line, "%s %s, %s, %s, %s", kMac[mac], dst.c_str(), a.c_str(), b.c_str(), c.c_str());
            s += line;
        }
        if (ilu) {
            std::string dst;
            if (iluMask) dst += "r" + std::to_string(mac ? 1 : outR) + "." + MaskStr(iluMask);
            if (oMask && mux == 1) dst += (dst.empty() ? "" : ",") + oName() + "." + MaskStr(oMask);
            sprintf(line, "%s%s %s, %s", s.empty() ? "" : " + ", kIlu[ilu], dst.c_str(), c.c_str());
            s += line;
        }
        if (s.empty()) s = "nop";
        sprintf(line, "  %3u: %08lx %08lx %08lx  %s%s\n", (unsigned)i, in[1], in[2], in[3], s.c_str(), Fld(in, F_FINAL) ? "  [final]" : "");
        out += line;
    }
    return out;
}

// ------------------------------------------------------------------ HLSL generation
// Inputs: V[0..15] (ATTRn semantics for the registers in inputMask). Constants: C[192] (hardware
// numbering, D3D register + 96). Output position is converted from Xbox screen space back to clip space
// with the viewport scale/offset the program itself used (c-38 / c-37 = C[58] / C[59]).
std::string VshToHlsl(const std::vector<DWORD>& prog, DWORD inputMask)
{
    std::string h;
    h += "cbuffer VSC : register(b0) { float4 C[192]; };\n";
    h += "struct VSIn {\n";
    for (int i = 0; i < 16; i++) if (inputMask & (1u << i)) h += "  float4 v" + std::to_string(i) + " : ATTR" + std::to_string(i) + ";\n";
    if (!inputMask) h += "  uint vid : SV_VertexID;\n";
    h += "};\n";
    h += "struct VSOut { float4 pos : SV_Position; float4 d0 : COLOR0; float4 d1 : COLOR1; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2; float4 t3 : TEXCOORD3; float fog : FOG; };\n";
    h += "VSOut main(VSIn In) {\n";
    h += "  float4 V[16]; float4 R[12]; float4 O[16]; int a0 = 0; float4 mac, ilu;\n";
    h += "  [unroll] for (int i = 0; i < 16; i++) { V[i] = float4(0,0,0,1); O[i] = float4(0,0,0,1); }\n";
    h += "  [unroll] for (int j = 0; j < 12; j++) R[j] = float4(0,0,0,0);\n";
    for (int i = 0; i < 16; i++) if (inputMask & (1u << i)) h += "  V[" + std::to_string(i) + "] = In.v" + std::to_string(i) + ";\n";

    char line[512];
    for (size_t i = 0; i * 4 < prog.size(); i++) {
        const DWORD* in = &prog[i * 4];
        DWORD mac = Fld(in, F_MAC), ilu = Fld(in, F_ILU);
        DWORD macMask = Fld(in, F_OUT_MAC_MASK), iluMask = Fld(in, F_OUT_ILU_MASK), oMask = Fld(in, F_OUT_O_MASK);
        DWORD outR = Fld(in, F_OUT_R), orb = Fld(in, F_OUT_ORB), addr = Fld(in, F_OUT_ADDR), mux = Fld(in, F_OUT_MUX);
        if (!mac && !ilu) continue;
        std::string a = SrcName(in, ReadSrc(in, 0), true), b = SrcName(in, ReadSrc(in, 1), true), c = SrcName(in, ReadSrc(in, 2), true);
        sprintf(line, "  // %u\n", (unsigned)i); h += line;
        // compute both results first: the pair reads its inputs before writing
        if (mac) {
            std::string e;
            switch (mac) {
            case 1: e = a; break;
            case 2: e = a + " * " + b; break;
            case 3: e = a + " + " + c; break;
            case 4: e = a + " * " + b + " + " + c; break;
            case 5: e = "dot((" + a + ").xyz, (" + b + ").xyz).xxxx"; break;
            case 6: e = "(dot((" + a + ").xyz, (" + b + ").xyz) + (" + b + ").w).xxxx"; break;
            case 7: e = "dot(" + a + ", " + b + ").xxxx"; break;
            case 8: e = "float4(1.0, (" + a + ").y * (" + b + ").y, (" + a + ").z, (" + b + ").w)"; break;
            case 9: e = "min(" + a + ", " + b + ")"; break;
            case 10: e = "max(" + a + ", " + b + ")"; break;
            case 11: e = "(float4)(" + a + " < " + b + ")"; break;
            case 12: e = "(float4)(" + a + " >= " + b + ")"; break;
            case 13: e = a; break;
            default: e = "float4(0,0,0,0)"; break;
            }
            h += "  mac = " + e + ";\n";
        }
        if (ilu) {
            std::string x = "(" + c + ").x", e;
            switch (ilu) {
            case 1: e = c; break;
            case 2: e = "(1.0 / " + x + ").xxxx"; break;
            case 3: e = "clamp(1.0 / " + x + ", -1.884467e+19, 1.884467e+19).xxxx"; break;   // RCC
            case 4: e = "rsqrt(abs(" + x + ")).xxxx"; break;
            case 5: e = "float4(exp2(floor(" + x + ")), frac(" + x + "), exp2(" + x + "), 1.0)"; break;
            case 6: e = "float4(floor(log2(abs(" + x + "))), abs(" + x + ") / exp2(floor(log2(abs(" + x + ")))), log2(abs(" + x + ")), 1.0)"; break;
            case 7: e = "float4(1.0, max((" + c + ").x, 0.0), ((" + c + ").x > 0.0) ? pow(max((" + c + ").y, 0.0), clamp((" + c + ").w, -127.9961, 127.9961)) : 0.0, 1.0)"; break;
            default: e = "float4(0,0,0,0)"; break;
            }
            h += "  ilu = " + e + ";\n";
        }
        auto tempName = [](DWORD r) { return r == 12 ? std::string("O[0]") : "R[" + std::to_string(r) + "]"; };
        auto outName = [&]() -> std::string {
            if (orb) return "O[" + std::to_string(addr & 15) + "]";
            return "";   // writes to the constant file (write/state programs) are not supported
        };
        if (mac == 13) h += "  a0 = (int)floor(mac.x + 0.001);\n";
        else if (mac) {
            if (macMask) h += "  " + tempName(outR) + "." + MaskStr(macMask) + " = mac." + MaskStr(macMask) + ";\n";
            if (oMask && mux == 0 && !outName().empty()) h += "  " + outName() + "." + MaskStr(oMask) + " = mac." + MaskStr(oMask) + ";\n";
        }
        if (ilu) {
            if (iluMask) h += "  " + tempName(mac ? 1 : outR) + "." + MaskStr(iluMask) + " = ilu." + MaskStr(iluMask) + ";\n";
            if (oMask && mux == 1 && !outName().empty()) h += "  " + outName() + "." + MaskStr(oMask) + " = ilu." + MaskStr(oMask) + ";\n";
        }
    }
    // Xbox programs output screen-space positions (x,y in pixels, z in depth-buffer units, w = clip w).
    h += "  VSOut o;\n";
    h += "  float4 p = O[0];\n";
    h += "  float w = (p.w == 0.0) ? 1.0 : p.w;\n";
    h += "  float3 sc = C[58].xyz, of = C[59].xyz;\n";
    h += "  float3 ndc = float3((p.x - of.x) / sc.x, (p.y - of.y) / sc.y, (p.z - of.z) / sc.z);\n";
    h += "  o.pos = float4(ndc * w, w);\n";
    h += "  o.d0 = saturate(O[3]); o.d1 = saturate(O[4]); o.t0 = O[9]; o.t1 = O[10]; o.t2 = O[11]; o.t3 = O[12]; o.fog = O[5].x;\n";
    h += "  return o;\n}\n";
    return h;
}

// Input registers read by a program (bit n = v<n>).
DWORD VshInputMask(const std::vector<DWORD>& prog)
{
    DWORD m = 0;
    for (size_t i = 0; i * 4 < prog.size(); i++) {
        const DWORD* in = &prog[i * 4];
        for (int s = 0; s < 3; s++) if (ReadSrc(in, s).mux == MUX_V) m |= 1u << Fld(in, F_V);
    }
    return m;
}
