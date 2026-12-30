// Djokovic mod (tools\djokovic): match rules that apply only to him. Active when override\djokovic_reglas.txt exists.
// He is recognised by his Style attribute: 116 = "Djoko Prime", 117 = "Djoko 2026", numbers the game does not have (its table ends at
// 115), so nobody else can use them. Djoko 2026 has the same advantages, but his top spin, risk and drop shots do go out when badly aimed
// (see kStyle26).
//   - his own entry in the style table (strokes and running from the rules of the unused style "Becker" of Player.adb)
//   - In The Zone meter always full
//   - each shot works on a private copy of its GamePlaySetting.pml block; his copies get a tighter landing area, less scatter, more pace
//   - top spin (B / circle) always lands in, like the safe shot (A / cross); lob (Y / triangle) can only miss when he is very badly placed
//   - risk and drop shots (RT/LT, R2/L2): the good zone around the line of the meter is twice as wide and the meter runs slower
// Every hook goes through a stub that keeps all registers, because the game was built with link time code generation.
#include "core.h"
#include "nadal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int kStyle = 116, kStyle26 = 117;
static bool  g_on;                                     // rules active (the diagnostics below also work without them)
static bool  g_shotLog = getenv("TOPSPIN_SHOTLOG") != nullptr;
static uint8_t* g_cur;                                 // strike being launched (inside 0xA3E50)
enum { SAFE = 0, TOPSPIN = 1, SLICE = 2, DROP = 3, LOB = 4, RISK = 5 };

struct Rules {                                         // override\djokovic_reglas.txt: "name = value"
    float zona_linea = 0.30f;                          // half width of the good zone of the RT/LT meter (the game: 0.15; the meter goes 0..1)
    float medidor_lento = 1.15f;                       // duration of that meter
    float velocidad_tiro = 1.05f;                      // pace of his strokes and serve
    float dispersion = 0.5f;                           // scatter of the landing point
    float globo_minimo = 0.35f;                        // lob: only below this stroke quality (0..1) can it miss
} g_r;

template <class T> static T& At(void* p, int off) { return *(T*)((uint8_t*)p + off); }
static bool IsHim(void* player) { return g_on && player && (At<int>(player, 0xADC) == kStyle || At<int>(player, 0xADC) == kStyle26); }
static bool Is26(void* player) { return IsHim(player) && At<int>(player, 0xADC) == kStyle26; }
static bool IsHuman(void* player) { return At<int>(At<void*>(player, 0x74), 8) == 0; }

// ---------------------------------------------------------------- hook stubs
static uint8_t* g_code; static size_t g_used;

static void* MakeStub(uint32_t orig, int nargs, HookFn pre, HookFn post) {
    if (!g_code) g_code = (uint8_t*)VirtualAlloc(nullptr, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    uint8_t* s = g_code + g_used; uint8_t* start = s;
    auto b = [&](std::initializer_list<int> l) { for (int x : l) *s++ = (uint8_t)x; };
    auto d = [&](uint32_t v) { memcpy(s, &v, 4); s += 4; };
    auto call = [&](uint32_t to) { *s++ = 0xE8; d(to - (uint32_t)(uintptr_t)(s + 4)); };
    auto save = [&] {
        b({ 0x9C, 0x60, 0x81, 0xEC }); d(128);                                                        // pushfd; pushad; sub esp,128
        for (int i = 0; i < 8; i++) { b({ 0x0F, 0x11, 0x84 | i << 3, 0x24 }); d(16 * i); }             // movups [esp+16i],xmm(i)
    };
    auto restore = [&] {
        for (int i = 0; i < 8; i++) { b({ 0x0F, 0x10, 0x84 | i << 3, 0x24 }); d(16 * i); }
        b({ 0x81, 0xC4 }); d(128); b({ 0x61, 0x9D });                                                 // add esp,128; popad; popfd
    };
    const uint32_t kSaved = 128 + 32 + 4;
    if (pre) {
        save();
        b({ 0x8D, 0x84, 0x24 }); d(kSaved + 4);                                                       // lea eax,[esp+saved+4]
        b({ 0x50, 0x51 }); call((uint32_t)(uintptr_t)pre); b({ 0x83, 0xC4, 0x08 });                    // push eax; push ecx; call; add esp,8
        restore();
    }
    b({ 0x51 });                                                                                      // push ecx
    for (int i = 0; i < nargs; i++) b({ 0xFF, 0x74, 0x24, 4 * (nargs + 1) });                          // push [esp+4(n+1)]
    call(orig);
    if (post) {
        save();
        b({ 0x8D, 0x84, 0x24 }); d(kSaved + 8);                                                       // lea eax,[esp+saved+8]
        b({ 0x8B, 0x8C, 0x24 }); d(kSaved);                                                           // mov ecx,[esp+saved]
        b({ 0x50, 0x51 }); call((uint32_t)(uintptr_t)post); b({ 0x83, 0xC4, 0x08 });
        restore();
    }
    b({ 0x8D, 0x64, 0x24, 0x04, 0xC2, 4 * nargs, 0x00 });                                             // lea esp,[esp+4]; ret 4n
    g_used = (g_used + (s - start) + 15) & ~15u;
    return start;
}

// Redirects the given "call orig" instructions to a stub. Nothing is changed unless every site is what we expect.
bool ModHook(const char* what, uint32_t orig, int nargs, HookFn pre, HookFn post, std::initializer_list<uint32_t> sites) {
    for (uint32_t a : sites)
        if (*(uint8_t*)a != 0xE8 || a + 5 + *(uint32_t*)(a + 1) != orig) { Log("mod: %s not hooked (%x is different)", what, a); return false; }
    uint32_t to = (uint32_t)(uintptr_t)MakeStub(orig, nargs, pre, post);
    for (uint32_t a : sites) {
        DWORD prot; VirtualProtect((void*)a, 5, PAGE_EXECUTE_READWRITE, &prot);
        *(uint32_t*)(a + 1) = to - (a + 5);
        VirtualProtect((void*)a, 5, prot, &prot); FlushInstructionCache(GetCurrentProcess(), (void*)a, 5);
    }
    return true;
}

// ---------------------------------------------------------------- In The Zone
static bool TeamHasHim(uint8_t* team) {
    uint8_t** p = At<uint8_t**>(team, 0x50);
    for (int i = 0, n = At<int>(team, 0x54); i < n && i < 4; i++) if (IsHim(p[i])) return true;
    return false;
}
static void FillZone(uint8_t* team) {
    float max = At<float>(At<uint8_t*>(team, 0x34), 0xC80);
    At<float>(team, 0x98) = max; At<uint8_t>(team, 0x9C) = 1;                                          // value, active
    At<uint8_t>(team, 0xA4) = 1; At<float>(team, 0xA8) = 1.0f;                                         // what the HUD shows
}
static void ZoneEvent(uint8_t* meter, uint32_t*) {
    uint8_t* team = At<uint8_t*>(meter, 8);
    if (team && team + 0x98 == meter && TeamHasHim(team)) FillZone(team);
}

// ---------------------------------------------------------------- shot settings
struct Range { float t, bad[2], good[2]; };            // value = lerp(bad, good, t), t = the player's skill
static void Cap(float& v, float max) { if (v > max) v = max; }
static void CapX(Range& r, float max) { Cap(r.bad[1], max); Cap(r.good[1], max); }                    // [0] near the net, [1] near the baseline
static void CapY(Range& r, float max) { Cap(r.bad[0], max); Cap(r.bad[1], max); Cap(r.good[0], max); Cap(r.good[1], max); }
static void Mul(uint8_t* cfg, std::initializer_list<int> offs, float k) { for (int o : offs) At<float>(cfg, o) *= k; }

static void TuneShot(uint8_t* cfg, int type, bool is26) {         // cfg: private copy of a Strike item; In/Out are fractions of half the court
    Range *inX = &At<Range>(cfg, 0x04), *inY = inX + 1, *outX = inX + 2, *outY = inX + 3;
    if (type == SAFE) {                                // a normal shot of his is a good one: deeper and wider than anybody's
        for (float* v : { &inX->good[1], &inX->bad[1] }) *v = 0.84f;
        for (float* v : { &outX->good[1], &outX->bad[1] }) *v = 0.90f;
        for (float* v : { &inY->good[0], &inY->good[1], &inY->bad[0], &inY->bad[1] }) *v = 0.80f;
        for (float* v : { &outY->good[0], &outY->good[1], &outY->bad[0], &outY->bad[1] }) *v = 0.88f;
    } else if (is26 && (type == TOPSPIN || type == RISK)) {        // held too long, the aim goes past the lines (risk: the game's own limits)
        if (type == TOPSPIN) {
            outX->bad[1] = outX->good[1] = 1.06f;
            for (float* v : { &outY->good[0], &outY->good[1], &outY->bad[0], &outY->bad[1] }) *v = 1.12f;
        }
    } else if (type != DROP) {
        float x = type == RISK ? 0.95f : 0.94f, y = type == RISK ? 0.94f : 0.92f;
        CapX(*outX, x); CapY(*outY, y); CapX(*inX, x - 0.02f); CapY(*inY, y - 0.02f);
    }
    Mul(cfg, { 0x54, 0x58 }, 1.2f);                                                                   // aiming speed
    if (type != LOB && type != DROP) Mul(cfg, { 0x120, 0x124 }, g_r.velocidad_tiro);                   // ShotSpeed MinCoef / MaxCoef
    Mul(cfg, { 0x140, 0x144 }, g_r.dispersion);                                                       // ImpreCoef
    Mul(cfg, { 0x1FC, 0x200, 0x204, 0x208, 0x210, 0x214, 0x218, 0x21C }, g_r.dispersion * 0.6f);       // OverPower Impre, ImpreAdd
}
static void ShotConfig(uint8_t* cfg, uint32_t*) {
    uint8_t* strike = cfg - 0x47C;
    void* p = At<void*>(strike, 0x1A0);
    if (IsHim(p)) TuneShot(cfg, At<int>(strike, 0x3DC), Is26(p));
}
static void ServeConfig(uint8_t* cfg, uint32_t*) {
    if (!IsHim(At<void*>(cfg - 0x1F8, 0x90))) return;
    Range *outX = &At<Range>(cfg, 0x04) + 2, *outY = outX + 1;
    CapX(*outX, 0.95f);                                // fractions of the service box; the game lets him aim up to 10% past the lines
    Cap(outY->bad[0], 0.96f); Cap(outY->good[0], 0.96f); Cap(outY->bad[1], -0.03f); Cap(outY->good[1], -0.03f);   // [0] wide, [1] centre line
    Mul(cfg, { 0x120, 0x124 }, g_r.velocidad_tiro);
    Mul(cfg, { 0x140, 0x144 }, g_r.dispersion);
}

// ---------------------------------------------------------------- RT / LT meter
static void MeterStart(uint8_t* player, int off, float k) { if (IsHim(player)) At<float>(player, off) *= k; }
static void DropPre(uint8_t* p, uint32_t*)  { MeterStart(p, 0x166C, g_r.medidor_lento); }
static void DropPost(uint8_t* p, uint32_t*) { MeterStart(p, 0x166C, 1 / g_r.medidor_lento); }
static void RiskPre(uint8_t* p, uint32_t*)  { MeterStart(p, 0x1668, g_r.medidor_lento); }
static void RiskPost(uint8_t* p, uint32_t*) { MeterStart(p, 0x1668, 1 / g_r.medidor_lento); }

// 0x996B0 stops the meter when the button is released, and centres it if it is within 0.15 of the line (with the zone active).
static bool g_meterSet; static float g_meterOld;
static void MeterPre(uint8_t* s, uint32_t*) {
    DelPotroMeterPre(s);
    g_meterSet = false;
    uint8_t* p = At<uint8_t*>(s, 0x1A0); int type = At<int>(s, 0x3DC);
    if ((type != RISK && type != DROP) || At<uint8_t>(s, 0x43C) || !IsHim(p)) return;
    float v = At<float>(s, 0x440), d = fabsf(v - 0.5f);
    if (!IsHuman(p) && v < At<float>(s, 0x448)) return;
    float miss = d <= g_r.zona_linea ? 0 : Is26(p) ? d : 0.15f + (d - g_r.zona_linea) * 0.6f;           // just past the zone: a small error, not a big one
    g_meterSet = true; g_meterOld = v; At<float>(s, 0x440) = v < 0.5f ? 0.5f - miss : 0.5f + miss;
}
static void MeterPost(uint8_t* s, uint32_t*) {
    if (g_meterSet && !At<uint8_t>(s, 0x43C)) At<float>(s, 0x440) = g_meterOld;                        // not released yet
    g_meterSet = false;
    DelPotroMeterPost(s);
}

// ---------------------------------------------------------------- landing point
// The button pressed is at +0x3E0; a stretched player turns it into a safe shot at +0x3DC.
static bool CannotMiss(uint8_t* s) {
    int type = At<int>(s, 0x3E0);
    if (DelPotroSure(s)) return true;
    if (!IsHim(At<void*>(s, 0x1A0))) return false;
    if (type == TOPSPIN) return !Is26(At<void*>(s, 0x1A0));
    if (type == SAFE) return true;
    if ((type == RISK || type == DROP) && Is26(At<void*>(s, 0x1A0))) return fabsf(At<float>(s, 0x440) - 0.5f) <= g_r.zona_linea;   // well timed: in
    return type == LOB && At<float>(s, 0x6CC) >= g_r.globo_minimo;
}
static void KeepIn(uint8_t* s, float* xy) {
    if (!CannotMiss(s)) return;
    float l = *(float*)0x412CFC * 0.5f - 60, w = *(float*)0x412D04 * 0.5f - 30;                        // centimetres
    if (!(l > 0 && w > 0)) return;
    if (fabsf(xy[0]) > l) xy[0] = xy[0] < 0 ? -l : l;
    if (fabsf(xy[1]) > w) xy[1] = xy[1] < 0 ? -w : w;
}
static void Shank(uint8_t* s, uint32_t*) { if (CannotMiss(s)) At<uint8_t>(s, 0x708) = 0; }              // 0xA2940: random mishit
// Drop shot of Djoko 2026 released too late: the game only makes it longer, never out. It also drifts to the side he was aiming at.
// (Released too early the game already sends it to the net.)
static void DropWide(uint8_t* s, float* xy) {
    float d = At<float>(s, 0x440) - 0.5f;
    if (At<int>(s, 0x3DC) != DROP || d <= g_r.zona_linea || !Is26(At<void*>(s, 0x1A0))) return;
    float t = (d - g_r.zona_linea) / (0.501f - g_r.zona_linea), w = *(float*)0x412D04 * 0.5f, k = 150 + 350 * (t > 1 ? 1 : t);
    xy[1] += xy[1] < 0 ? -k : k;
    if (fabsf(xy[1]) > w + 200) xy[1] = xy[1] < 0 ? -w - 200 : w + 200;
}
static void Scatter(uint8_t* desc, uint32_t* a) {                                                      // 0xA2E50: adds the error to the target
    KeepIn((uint8_t*)a[0], (float*)desc + 4); DropWide((uint8_t*)a[0], (float*)desc + 4);
}

// ---------------------------------------------------------------- diagnostics (TOPSPIN_SHOTLOG): every shot and where it bounced
static float g_target[3]; static int g_solved; static uint8_t* g_flying; static float g_lastZ, g_lastX, g_lastY, g_side; static int g_flyStyle, g_flyType, g_shots;
static void LaunchPre(uint8_t* s, uint32_t* a) { g_cur = s; g_solved = -1; NadalLaunch(s, (float*)a[0]); FedererLaunch(s, (float*)a[0]); DelPotroLaunch(s, (float*)a[0]); }
static void SolvePre(uint8_t* ball, uint32_t* a) {                                                          // 0xB0850(desc, ...): trajectory to the target
    if (!g_cur) return;
    DelPotroSolve(g_cur, ball, (float*)a[0], (int)a[3]);
    KeepIn(g_cur, (float*)a[0]);
    memcpy(g_target, (void*)a[0], 12); g_solved = 1; NadalSolve(g_cur, ball, (int)a[3]);
}
static void LaunchPost(uint8_t* s, uint32_t* a) {
    g_cur = nullptr; NadalLaunched(s); DelPotroLaunched(s, *(float*)(a[0] + 0x24));
    if (!g_shotLog) return;
    uint8_t* p = At<uint8_t*>(s, 0x1A0); uint8_t* ball = At<uint8_t*>(p, 0xAF4); uint8_t* team = At<uint8_t*>(p, 0xAF0);
    static const char* kT[] = { "safe", "topspin", "slice", "drop", "lob", "risk" };
    int t0 = At<int>(s, 0x3E0), t1 = At<int>(s, 0x3DC);
    Log("shot %d style %d human %d button %s->%s meter %.2f quality %.2f impre %.2f over %.2f mishit %d forced %d target %.0f %.0f kmh %.0f zone %.0f/%d player %.0f %.0f anim %d", ++g_shots,
        At<int>(p, 0xADC), IsHuman(p), t0 >= 0 && t0 < 6 ? kT[t0] : "?", t1 >= 0 && t1 < 6 ? kT[t1] : "?", At<float>(s, 0x440), At<float>(s, 0x6CC), At<float>(s, 0x46C),
        At<float>(s, 0x470), At<uint8_t>(s, 0x708), At<uint8_t>(s, 0x72D), g_target[0], g_target[1], *(float*)(a[0] + 0x24) * 0.036f,
        At<float>(team, 0x98), At<uint8_t>(team, 0x9C), At<float>(p, 4), At<float>(p, 8), At<int>(p, 0x548));   // anim: 985..1003 = clay slides
    g_flying = ball; g_flyStyle = At<int>(p, 0xADC); g_flyType = t0; g_side = At<float>(p, 4); g_lastZ = 1e9f;
}
static bool g_falling;
static void BallTrack(uint8_t* p) {                    // first bounce after a shot = the lowest point where the ball turns up again
    if (!g_flying || At<uint8_t*>(p, 0xAF4) != g_flying) return;
    float x = At<float>(g_flying, 8), y = At<float>(g_flying, 0xC), z = At<float>(g_flying, 0x10);
    if (x == g_lastX && y == g_lastY && z == g_lastZ) return;
    if (g_lastZ > 1e8f) g_falling = false;
    else if ((x - g_lastX) * g_side > 0 && g_lastX * g_side < 0) { Log("bounce %d style %d type %d hit back in the air VOLLEY", g_shots, g_flyStyle, g_flyType); g_flying = nullptr; return; }
    else if (z < g_lastZ) g_falling = true;
    if (g_falling && z > g_lastZ && g_lastZ < 45) {
        float l = *(float*)0x412CFC * 0.5f, w = *(float*)0x412D04 * 0.5f;
        bool net = g_lastX * g_side > 0;
        bool out = !net && (fabsf(g_lastX) > l + 4 || fabsf(g_lastY) > w + 4);
        Log("bounce %d style %d type %d at %.0f %.0f (court %.0f %.0f) %s", g_shots, g_flyStyle, g_flyType, g_lastX, g_lastY, l, w, net ? "NET" : out ? "OUT" : "in");
        g_flying = nullptr; return;
    }
    g_lastX = x; g_lastY = y; g_lastZ = z;
}

// Test bot for a human player (script button "BOT_B", "BOT_RT"...): puts him where the ball is coming and hits it with that button,
// the stick held at random towards a line and the release at a random moment.
static struct { uint8_t* me; float bx, by; int press, hold, start, ax, ay; DWORD last; } g_bot;
static void BotFrame(uint8_t* p) {
    static const bool on = getenv("TOPSPIN_SHOTBOT") != nullptr;
    if (!on || !IsHuman(p) || (g_bot.me && g_bot.me != p)) return;
    auto& b = g_bot; b.me = p;
    uint8_t* ball = At<uint8_t*>(p, 0xAF4); if (!ball) return;
    float px = At<float>(p, 4), x = At<float>(ball, 8), y = At<float>(ball, 0xC), vx = x - b.bx, vy = y - b.by;
    b.bx = x; b.by = y;
    float side = px < 0 ? -1.f : 1.f;
    if (!b.last) srand(GetTickCount() * 31 + GetCurrentProcessId());
    if (!b.last || fabsf(vx) > 8) b.last = GetTickCount();
    bool coming = vx * side > 3 && vx * side < 150 && (px - x) * side > 0;
    if (!coming) { b.press = 0; b.start = 0; return; }
    if (!b.start) { b.start = 20 + rand() % 25; b.hold = 8 + rand() % 40; b.ax = rand() % 3 - 1; b.ay = rand() % 3 - 1; }
    float n = (px - x) / vx, ty = y + vy * n, d = ty - At<float>(p, 8);
    if (b.press) { b.press++; return; }
    if (n < b.start) { b.press = 1; return; }
    float off = fabsf(d) < 1 ? 75.f : d > 0 ? 75.f : -75.f;                                            // forehand or backhand, the nearest
    static const int fixed = atoi(getenv("TOPSPIN_SHOTBOT")); if (fixed > 1) off = fixed == 2 ? 75.f : -75.f;   // 2, 3: always the same side
    if (fabsf(d - off) > 20 && fabsf(ty) < 700) At<float>(p, 8) += (d - off) * 0.3f;
}
int DjokovicTestBot(short& lx, short& ly) {            // 1: hold the button, 2: press A (serve, skip scenes)
    auto& b = g_bot; DWORD now = GetTickCount();
    if (!b.press) return (!b.last || now - b.last > 1500) && now % 700 < 100 ? 2 : 0;
    lx = (short)(b.ax * 32767); ly = (short)(b.ay * 32767);
    return b.press <= b.hold;
}

// 0xA5AE0: once per frame for every player
static void PlayerFrame(uint8_t* p, uint32_t*) {
    if (IsHim(p) && At<uint8_t*>(p, 0xAF0) && At<uint8_t*>(p, 0xAEC)) {
        uint8_t* team = At<uint8_t*>(p, 0xAF0);
        if (At<uint8_t*>(team, 0x34) == At<uint8_t*>(p, 0xAEC)) FillZone(team);
    }
    NadalFrame(p);
    DelPotroFrame(p);
    if (g_shotLog) { BallTrack(p); BotFrame(p); }
}

// ---------------------------------------------------------------- style table entry
static void StyleEntry() {
    // 0xA855A: "cmp ecx,ebx / jl +2 / xor ecx,ecx": indexes past the end of the table (edx) fall back to entry 0 (Hewitt).
    static const uint8_t kOld[6] = { 0x3B, 0xCB, 0x7C, 0x02, 0x33, 0xC9 };
    uint8_t* site = (uint8_t*)0xA855A;
    if (memcmp(site, kOld, 6) || strcmp((const char*)*(uint32_t*)0x2FC98C, "Hewitt")) { Log("mod: Djokovic: style table is different"); return; }
    uint8_t* mem = (uint8_t*)VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) return;
    // Style 116, 117 (both Djokovics): "Becker"; 118 (Del Potro): "Gambill". Queries and two handed backhand: Hewitt's.
    uint32_t* index = (uint32_t*)(mem + 0x300);
    for (int i = 0; i < 3; i++) {
        char* name = (char*)mem + 0x100 + 16 * i; strcpy(name, i < 2 ? "Becker" : "Gambill");
        uint32_t* e = (uint32_t*)(mem + 0x208 + 16 * i);                                               // same address modulo 16 as the table
        memcpy(e, (void*)0x2FC988, 16);
        e[1] = e[2] = (uint32_t)(uintptr_t)name;                                                       // strokes, running
        index[i] = ((uint32_t)(uintptr_t)e - 0x2FC988) >> 4;                                           // index of e (wraps)
    }
    uint8_t* s = mem;
    auto b = [&](std::initializer_list<int> l) { for (int x : l) *s++ = (uint8_t)x; };
    auto d = [&](uint32_t v) { memcpy(s, &v, 4); s += 4; };
    b({ 0x83, 0xF9, 16, 0x72, 0x16, 0x83, 0xF9, 18, 0x77, 0x11, 0x81, 0xFA }); d(0x2FC988);            // cmp ecx,16; jb A; cmp ecx,18; ja A; cmp edx,2FC988h
    b({ 0x75, 0x09, 0x8B, 0x0C, 0x8D }); d((uint32_t)(uintptr_t)(index - 16));                         // jne A; mov ecx,[index+ecx*4-64]
    b({ 0xEB, 0x06, 0x3B, 0xCB, 0x7C, 0x02, 0x33, 0xC9, 0xE9 }); d((uint32_t)(uintptr_t)(site + 6) - (uint32_t)(uintptr_t)(s + 4));   // jmp B; A: old code; B: jmp back
    DWORD prot; VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &prot);
    site[0] = 0xE9; *(int32_t*)(site + 1) = (int32_t)(mem - (site + 5)); site[5] = 0x90;
    VirtualProtect(site, 6, prot, &prot); FlushInstructionCache(GetCurrentProcess(), site, 6);
}

void DjokovicInstall() {
    FILE* f = fopen((g_rootDir + "/override/djokovic_reglas.txt").c_str(), "r");
    if (f) {
        g_on = true;
        struct { const char* n; float* v; float lo, hi; } k[] = { { "zona_linea", &g_r.zona_linea, 0.15f, 0.5f }, { "medidor_lento", &g_r.medidor_lento, 0.5f, 3 },
            { "velocidad_tiro", &g_r.velocidad_tiro, 0.5f, 1.5f }, { "dispersion", &g_r.dispersion, 0, 2 }, { "globo_minimo", &g_r.globo_minimo, 0, 1 } };
        char line[256], name[64]; float v;
        while (fgets(line, sizeof line, f))
            if (sscanf(line, " %63[a-z_] = %f", name, &v) == 2)
                for (auto& e : k) if (!strcmp(e.n, name)) *e.v = v < e.lo ? e.lo : v > e.hi ? e.hi : v;
        fclose(f);
    }
    bool nadal = NadalInstall(g_shotLog);                                                             // nadal.cpp: uses the launch and frame hooks
    bool delpo = DelPotroInstall();                                                                    // delpotro.cpp: uses the frame hook
    if (!g_on && !nadal && !delpo && !g_shotLog) return;
    if (g_on || delpo) StyleEntry();
    int n = 0;
    n += ModHook("shot settings", 0x947C0, 1, nullptr, ShotConfig, { 0x9C4F4 });
    n += ModHook("serve settings", 0x941F0, 1, nullptr, ServeConfig, { 0x9E5ED });
    n += ModHook("zone events", 0xAA6D0, 2, nullptr, ZoneEvent, { 0xA5482, 0xA54DA, 0xB4259 });
    n += ModHook("player frame", 0xA5AE0, 0, nullptr, PlayerFrame, { 0xA64E7, 0xA6D34 });
    n += ModHook("drop meter", 0x9C0F0, 3, DropPre, DropPost, { 0x9D60F });
    n += ModHook("risk meter", 0x9C2B0, 3, RiskPre, RiskPost, { 0x9D5E0 });
    n += ModHook("meter release", 0x996B0, 0, MeterPre, MeterPost, { 0x9CAEA });
    n += ModHook("mishit", 0xA2940, 0, nullptr, Shank, { 0xA526B });
    n += ModHook("scatter", 0xA2E50, 1, nullptr, Scatter, { 0xA3EE2 });
    n += ModHook("launch", 0xA3E50, 1, LaunchPre, LaunchPost, { 0xA4D62, 0xA4E96, 0xA4FE9, 0xA5162 });
    n += ModHook("trajectory", 0xB0850, 4, SolvePre, nullptr, { 0xA3AEC, 0xA3B1A, 0xA3D2C, 0xA3DA5, 0xA3E04, 0xA3E32, 0xA45A6, 0xA4683, 0xA48D4, 0xA490F, 0xA4ADB, 0xA4BA2, 0xA5879 });
    Log("mod: Djokovic's rules %s, %d of 11 hooks", g_on ? "on" : "off", n);
}
