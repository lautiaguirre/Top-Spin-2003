// XDK library interception (HLE).
// Reads the XbSymbolDatabase table for the running XBE (bin\symbols\<xbe>.txt, produced by
// third_party/xbsdb_build/XbSymbolDatabaseCLI.exe -e) and redirects the entry of every function of
// the hardware-facing libraries (D3D8, DSOUND) to a generated stub.
// Stage 2: stubs log the call and stop. Later stages register PC implementations with HookImplement().
#include "core.h"
#include <stdio.h>
#include <vector>
#include <map>
#include <algorithm>
#include <intrin.h>

struct XdkSymbol {
    std::string lib, conv, name;
    uint32_t addr = 0;
    int stackArgs = 0;      // dwords cleaned by callee (stdcall/fastcall/thiscall)
    void* impl = nullptr;   // PC implementation (same calling convention), if any
};
static std::vector<XdkSymbol> g_syms;
static uint8_t* g_hookStubs;
static size_t   g_hookUsed;
static int      g_hookLimit = -1;  // TOPSPIN_HOOK_LIMIT=N stops after N distinct unimplemented calls (-1 = never)

void InputRegister();
void D3DRegister();
void XmvRegister();
void NetRegister();
void AudioRegister();
void RegisterImplementations() { InputRegister(); D3DRegister(); AudioRegister(); XmvRegister(); NetRegister(); }

static const char* kHookedLibs[] = { "D3D8", "DSOUND" };

// "D3D8__FUN__stdcall__D3DDevice_SetTexture(psh Stage, psh pTexture) = 0x001a91c0"
static bool ParseLine(const char* line, XdkSymbol& s)
{
    const char* fun = strstr(line, "__FUN__");
    if (!fun) return false;
    s.lib.assign(line, fun - line);
    const char* conv = fun + 7;
    const char* convEnd = strstr(conv, "__");
    const char* paren = strchr(conv, '(');
    const char* eq = strstr(line, " = 0x");
    if (!convEnd || !paren || !eq || convEnd > paren) return false;
    s.conv.assign(conv, convEnd - conv);
    s.name.assign(convEnd + 2, paren - (convEnd + 2));
    s.addr = strtoul(eq + 5, nullptr, 16);
    // count parameters passed on the stack
    int total = 0, reg = 0;
    std::string params(paren + 1, strchr(paren, ')') ? strchr(paren, ')') - paren - 1 : 0);
    if (!params.empty()) {
        total = 1 + (int)std::count(params.begin(), params.end(), ',');
        size_t p = 0;
        while ((p = params.find("ecx ", p)) != std::string::npos) { reg++; p += 4; }
        p = 0;
        while ((p = params.find("edx ", p)) != std::string::npos) { reg++; p += 4; }
    }
    s.stackArgs = total - reg;
    return true;
}

static bool Hooked(const std::string& lib)
{
    for (const char* l : kHookedLibs) if (lib == l) return true;
    return false;
}

// ---- implementations registered by name (any library), and variable lookup
static std::map<std::string, void*>& Impls() { static std::map<std::string, void*> m; return m; }
static std::map<std::string, uint32_t> g_vars;

void HookImplement(const char* name, void* fn) { Impls()[name] = fn; }
// Functions of hooked libraries that must keep running natively (they only touch guest state we keep valid).
static std::map<std::string, bool>& Natives() { static std::map<std::string, bool> m; return m; }
void HookKeepNative(const char* name) { Natives()[name] = true; }
uint32_t XdkVariable(const char* name) { auto it = g_vars.find(name); return it == g_vars.end() ? 0 : it->second; }
uint32_t XdkFunction(const char* name) { for (auto& s : g_syms) if (s.name == name) return s.addr; return 0; }

// Called from stubs: stack = [index][pushad x8][guest ret][stack args...]
static void __cdecl HookUnimplemented(uint32_t index)
{
    // /GS may copy `index` to a shadow local, so address the caller's frame explicitly.
    uint32_t* p = (uint32_t*)_AddressOfReturnAddress() + 1;
    const XdkSymbol& s = g_syms[index];
    { char k[160]; _snprintf(k, sizeof k, "xdk unimplemented %s::%s", s.lib.c_str(), s.name.c_str()); TestCount(k); }
    static std::vector<char> seen(4096);
    if (index < seen.size() && seen[index]) return;   // log each unimplemented function once
    if (index < seen.size()) seen[index] = 1;
    Log("XDK unimplemented %s::%s [%s, %d stack args] from %08x  ecx=%08x edx=%08x  args %08x %08x %08x %08x",
        s.lib.c_str(), s.name.c_str(), s.conv.c_str(), s.stackArgs, p[9], p[7], p[6], p[10], p[11], p[12], p[13]);
    static long n = 0;
    if (g_hookLimit >= 0 && InterlockedIncrement(&n) > g_hookLimit) {
        char why[160];
        sprintf(why, "first unimplemented XDK call: %s::%s", s.lib.c_str(), s.name.c_str());
        FatalStop(why);
    }
}

static void* MakeHookStub(uint32_t index)
{
    uint8_t* c = g_hookStubs + g_hookUsed;
    size_t i = 0;
    c[i++] = 0x60;                                                               // pushad
    c[i++] = 0x68; *(uint32_t*)(c + i) = index; i += 4;                          // push index
    c[i++] = 0xB8; *(uint32_t*)(c + i) = (uint32_t)(uintptr_t)&HookUnimplemented; i += 4;
    c[i++] = 0xFF; c[i++] = 0xD0;                                                // call eax
    c[i++] = 0x83; c[i++] = 0xC4; c[i++] = 0x04;                                 // add esp, 4
    c[i++] = 0x61;                                                               // popad
    c[i++] = 0x31; c[i++] = 0xC0;                                                // xor eax, eax (S_OK / NULL)
    int args = g_syms[index].stackArgs;
    if (args > 0) { c[i++] = 0xC2; *(uint16_t*)(c + i) = (uint16_t)(args * 4); i += 2; }
    else c[i++] = 0xC3;
    g_hookUsed += (i + 15) & ~15;
    return c;
}

// Stack bytes popped by each ORIGINAL function (tools/ghidra_scripts/ExportStackPurge.java, from the
// RET instructions Ghidra finds in the body). XbSymbolDatabase signatures are generic across XDK
// versions and are sometimes wrong for 5558 (e.g. D3DDevice_GetPixelShader pops 4, not 8).
static std::map<uint32_t, int> LoadPurgeTable(const std::string& path)
{
    std::map<uint32_t, int> t;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return t;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        unsigned addr; char purge[16];
        if (sscanf(line, "%x %15s", &addr, purge) == 2 && purge[0] != '?') t[addr] = atoi(purge) / 4;
    }
    fclose(f);
    return t;
}

static void WriteJmp(uint32_t from, const void* to)
{
    uint8_t* p = (uint8_t*)(uintptr_t)from;
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)to - (from + 5));
}

void HooksInstall()
{
    std::string xbe = g_xbe.name;
    std::string path = g_rootDir + "\\symbols\\" + xbe.substr(0, xbe.size() - 4) + ".txt";
    FILE* f = fopen(path.c_str(), "r");
    if (!f) { Log("hooks: no symbol table %s (XDK libraries run unhooked)", path.c_str()); return; }
    void RegisterImplementations();
    RegisterImplementations();
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        XdkSymbol s;
        const char* var = strstr(line, "__VAR__");
        if (var) {
            const char* eq = strstr(line, " = 0x");
            if (eq) g_vars[std::string(var + 7, eq - (var + 7))] = strtoul(eq + 5, nullptr, 16);
            continue;
        }
        if (!ParseLine(line, s)) continue;
        auto it = Impls().find(s.name);
        if (it != Impls().end()) s.impl = it->second;
        if (Natives().count(s.name)) continue;
        if (s.impl || Hooked(s.lib)) g_syms.push_back(s);
    }
    fclose(f);
    int implemented = 0;
    for (auto& s : g_syms) if (s.impl) implemented++;
    Log("hooks: %d functions with PC implementations", implemented);
    std::sort(g_syms.begin(), g_syms.end(), [](const XdkSymbol& a, const XdkSymbol& b) { return a.addr < b.addr; });

    char* lim = getenv("TOPSPIN_HOOK_LIMIT");
    if (lim) g_hookLimit = atoi(lim);
    g_hookStubs = (uint8_t*)VirtualAlloc(nullptr, 0x20000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    // Cross-check the stack-argument counts derived from the signatures against the original code:
    // a mismatch unbalances the guest stack. Stubs take the original value; PC implementations are
    // reported so their signature can be fixed.
    std::string purgePath = path.substr(0, path.size() - 4) + ".purge.txt";
    std::map<uint32_t, int> purge = LoadPurgeTable(purgePath);
    if (purge.empty()) Log("hooks: no stack purge table %s (signatures used as-is)", purgePath.c_str());
    int mismatches = 0;
    for (size_t i = 0; i < g_syms.size(); i++) {
        XdkSymbol& s = g_syms[i];
        if (s.conv == "cdecl") continue;
        auto pit = purge.find(s.addr);
        if (pit == purge.end()) continue;
        int orig = pit->second;
        if (orig == s.stackArgs) continue;
        mismatches++;
        Log("hooks: %s::%s signature says %d stack args, original code pops %d%s", s.lib.c_str(), s.name.c_str(),
            s.stackArgs, orig, s.impl ? "  <-- CHECK PC IMPLEMENTATION" : " (stub adjusted)");
        if (!s.impl) s.stackArgs = orig;
    }
    Log("hooks: %d stack-argument mismatches between signatures and original code", mismatches);

    int hooked = 0, skipped = 0;
    for (size_t i = 0; i < g_syms.size(); i++) {
        // a 5-byte jmp must not run into the next known function
        if (i + 1 < g_syms.size() && g_syms[i + 1].addr - g_syms[i].addr < 5) { skipped++; continue; }
        void* target = g_syms[i].impl ? g_syms[i].impl : MakeHookStub((uint32_t)i);
        WriteJmp(g_syms[i].addr, target);
        hooked++;
    }
    Log("hooks: %d XDK functions redirected (%d skipped: too short) from %s", hooked, skipped, path.c_str());
}
