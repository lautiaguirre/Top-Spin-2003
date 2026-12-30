// Federer mod (tools\federer): his power volley (RT / R2) is 25% faster, and his serve never goes out because of where it is aimed (wide, over the centre line or deep).
// The game lets the aim go up to 10% past the lines of the service box. The only miss left is the power serve (RT / LT) released
// badly: 0x9ED70 then replaces the length of the target itself (long, or into the net) after this hook.
// He shares the Style attribute (101) with Sampras, so he is recognised by the attributes tools\federer\stats.py gives him:
// Backhand = Volley = Serve, all above Forehand. CHANGE BOTH FILES TOGETHER.
#include "core.h"
#include "nadal.h"
#include <math.h>
#include <string.h>

static const float kPowerVolley = 1.25f;               // pace of his RT / R2 volley, 1 = the game's

template <class T> static T& At(void* p, int off) { return *(T*)((uint8_t*)p + off); }

static bool IsFederer(uint8_t* p) {
    float fh = At<float>(p, 0xA44), bh = At<float>(p, 0xA58), volley = At<float>(p, 0xA6C), serve = At<float>(p, 0xA80);
    if (At<int>(p, 0xADC) != 101) return false;
    bool his = fabsf(bh - volley) < 0.01f && fabsf(bh - serve) < 0.01f && bh > fh + 0.02f;
    static uint8_t* seen[4]; static int n;
    bool known = n >= 4;
    for (int i = 0; i < n; i++) if (seen[i] == p) known = true;
    if (!known) { seen[n++] = p; Log("mod: style 101, forehand %.2f backhand %.2f volley %.2f serve %.2f: %s", fh, bh, volley, serve, his ? "Federer" : "not Federer"); }
    return his;
}

// The stroke's animation rule (Player.adb) is a volley: same test as the game (0x97FB0 with 0x40CAC8 = "<Qualifier>=<Volley>").
static bool IsVolley(uint8_t* s) {
    uint8_t* cur = ((uint8_t*(__thiscall*)(void*))At<void*>(At<void*>(s, 0), 0xC))(s);
    uint8_t* rule = cur ? At<uint8_t*>(cur, 8) : nullptr;
    if (!rule) return false;
    int n = At<int>(rule, 0x58), *q = At<int*>(rule, 0x54);
    for (int i = 0; q && i < n && i < 64; i++) if (q[i] == *(int*)0x40CAC8) return true;
    return false;
}
void FedererLaunch(uint8_t* s, float* pace) {          // before every shot (0xA3E50), from the launch hook of djokovic.cpp
    uint8_t* p = At<uint8_t*>(s, 0x1A0);
    const int RISK = 5;                                // button at +0x3E0; a stretched player turns it into a safe shot at +0x3DC
    if (!p || !IsFederer(p) || (At<int>(s, 0x3E0) != RISK && At<int>(s, 0x3DC) != RISK)) return;
    if (*pace <= 0 || !IsVolley(s)) return;            // -1: emergency return, the game does not use the pace
    float old = *pace; *pace *= kPowerVolley;
    Log("mod: Federer's power volley, pace %.1f -> %.1f", old, *pace);
}

// v inside [30 cm, edge - 30 cm] on the side of the box, given by the middle of the aiming area (lo, hi)
static float Inside(float v, float lo, float hi, float edge) {
    float s = lo + hi < 0 ? -1.f : 1.f, a = v * s;
    return s * (a < 30 ? 30 : a > edge - 30 ? edge - 30 : a);
}
static void __cdecl ServeLaunch(uint8_t* s, uint8_t* player) {      // 0x9ED70(this = serve, player)
    if (!player || !IsFederer(player)) return;
    float len = *(float*)0x412CF8, wid = *(float*)0x412D04 * 0.5f;  // service line and singles sideline, centimetres from the middle
    if (!(len > 300 && len < 1000 && wid > 300)) return;
    if (wid > 411.5f) wid = 411.5f;
    float &x = At<float>(s, 0x94), &y = At<float>(s, 0x98), x0 = x, y0 = y;
    x = Inside(x, At<float>(s, 0x170), At<float>(s, 0x174), len);
    y = Inside(y, At<float>(s, 0x180), At<float>(s, 0x184), wid);
    if (x != x0 || y != y0) Log("mod: Federer's serve kept in: %.0f %.0f -> %.0f %.0f", x0, y0, x, y);
}

void FedererInstall() {
    const uint32_t site = 0x9F68B, orig = 0x9ED70;
    if (*(uint8_t*)site != 0xE8 || site + 5 + *(uint32_t*)(site + 1) != orig) { Log("mod: Federer's serve not hooked"); return; }
    uint8_t* mem = (uint8_t*)VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) return;
    // Every register is kept (the game was built with link time code generation), then on to the original function.
    uint8_t* s = mem;
    auto b = [&](std::initializer_list<int> l) { for (int x : l) *s++ = (uint8_t)x; };
    auto d = [&](uint32_t v) { memcpy(s, &v, 4); s += 4; };
    b({ 0x9C, 0x60, 0x81, 0xEC }); d(128);                                                            // pushfd; pushad; sub esp,128
    for (int i = 0; i < 8; i++) { b({ 0x0F, 0x11, 0x84 | i << 3, 0x24 }); d(16 * i); }                 // movups [esp+16i],xmm(i)
    b({ 0xFF, 0xB4, 0x24 }); d(128 + 36 + 4);                                                         // push [player]
    b({ 0x51, 0xE8 }); d((uint32_t)(uintptr_t)ServeLaunch - (uint32_t)(uintptr_t)(s + 4));            // push ecx; call ServeLaunch
    b({ 0x83, 0xC4, 0x08 });                                                                          // add esp,8
    for (int i = 0; i < 8; i++) { b({ 0x0F, 0x10, 0x84 | i << 3, 0x24 }); d(16 * i); }
    b({ 0x81, 0xC4 }); d(128); b({ 0x61, 0x9D, 0xE9 }); d(orig - (uint32_t)(uintptr_t)(s + 4));       // add esp,128; popad; popfd; jmp orig
    DWORD prot; VirtualProtect((void*)site, 5, PAGE_EXECUTE_READWRITE, &prot);
    *(uint32_t*)(site + 1) = (uint32_t)(uintptr_t)mem - (site + 5);
    VirtualProtect((void*)site, 5, prot, &prot); FlushInstructionCache(GetCurrentProcess(), (void*)site, 5);
    Log("mod: Federer's serve rule on");
}
