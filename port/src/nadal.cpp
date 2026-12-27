// Nadal mod (tools\nadal): harder lasso forehand on the run
// Active when override\nadal_reglas.txt exists; nadal_moves.txt lists the animations with the lasso finish. He has style 102.
// The game makes the pace proportional to the "quality" of the stroke animation (+0x6CC: 1 = normal, 0.6 = stretched). When he
// gets there just in time after a long run, stretched or still running, the pace is that of a normal forehand times potencia_latigazo. The target is not touched.
#include "core.h"
#include "nadal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool g_nadal, g_shotLog;
enum { SAFE = 0, TOPSPIN = 1, RISK = 5 };
template <class T> static T& At(void* p, int off) { return *(T*)((uint8_t*)p + off); }
static struct { float potencia_latigazo = 1.15f, corrida_metros = 3.5f, apuro = 2.5f; } g_n;
static uint8_t g_lasso[4096];
struct Run { uint8_t* p; float y0; struct { DWORD t; float x, y; } h[64]; int n; };
static Run g_run[4];
static Run* RunOf(uint8_t* p) {
    for (auto& r : g_run) { if (!r.p) { r.p = p; r.y0 = At<float>(p, 8); } if (r.p == p) return &r; }
    return nullptr;
}
void NadalFrame(uint8_t* p) {
    if (!g_nadal) return;
    Run* r = RunOf(p); if (!r) return;
    auto& h = r->h[r->n++ & 63]; h.t = GetTickCount(); h.x = At<float>(p, 4); h.y = At<float>(p, 8);
}
static float RunSpeed(Run* r, DWORD from, DWORD to) {  // cm/s between `from` and `to` ms ago
    DWORD now = GetTickCount(); int a = -1, b = -1;
    for (int i = r->n - 1; i >= 0 && i > r->n - 64; i--) {
        DWORD age = now - r->h[i & 63].t;
        if (b < 0 && age >= to) b = i;
        if (age <= from) a = i; else break;
    }
    if (a < 0 || b <= a) return 0;
    auto &A = r->h[a & 63], &B = r->h[b & 63];
    return B.t > A.t ? hypotf(B.x - A.x, B.y - A.y) * 1000.f / (B.t - A.t) : 0;
}
void NadalLaunch(uint8_t* s, float* pace) {       // pace: first field of the launch data of 0xA3E50
    uint8_t* p = At<uint8_t*>(s, 0x1A0);
    if (g_nadal && At<int>(p, 0xADC) == 102) {
        Run* r = RunOf(p); int anim = At<int>(p, 0x548), type = At<int>(s, 0x3DC); float q = At<float>(s, 0x6CC), old = *pace;
        bool lasso = anim > 0 && anim < (int)sizeof g_lasso && g_lasso[anim] && (type == SAFE || type == TOPSPIN || type == RISK);
        float run = r ? fabsf(At<float>(p, 8) - r->y0) / 100 : 0, late = r ? RunSpeed(r, 900, 300) / 100 : 0;
        // When he barely reaches it the game does not use the pace at all (-1, 0xA4D70): it plays a slow and high emergency return.
        bool rescue = *pace == -1 && type == SAFE && !At<uint8_t>(s, 0x713) && !At<uint8_t>(s, 0x72D);
        bool on = lasso && run >= g_n.corrida_metros && (late >= g_n.apuro || q < 1) && (*pace > 0 || rescue);    // still running, or stretched
        if (on && rescue) {                            // launch data of a normal stroke (0xA4BE0)
            *pace = ((float(__thiscall*)(void*))0xA2430)(s) * g_n.potencia_latigazo;
            pace[1] = 0.04f; pace[3] = 99; pace[7] = -1; pace[8] = 50;
        } else if (on) *pace *= g_n.potencia_latigazo / (q > 0.3f && q < 1 ? q : 1);
        if (g_shotLog) Log("nadal: anim %d lasso %d run %.1f m, speed %.1f %.1f %.1f %.1f m/s, quality %.2f pace %.2f -> %.2f%s", anim, lasso, run, r ? RunSpeed(r, 1000, 700) / 100 : 0,
            late, r ? RunSpeed(r, 600, 300) / 100 : 0, r ? RunSpeed(r, 300, 0) / 100 : 0, q, old, *pace, on ? " LATIGAZO" : "");
    }
    for (auto& r : g_run) if (r.p && r.p != p && At<float>(r.p, 4) * At<float>(p, 4) < 0) r.y0 = At<float>(r.p, 8);   // the others start running now
}

struct Key { const char* n; float* v; float lo, hi; };
static bool ReadRules(const char* name, std::initializer_list<Key> keys) {
    FILE* f = fopen((g_rootDir + "/override/" + name).c_str(), "r");
    if (!f) return false;
    char line[256], k[64]; float v;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, " %63[a-z_] = %f", k, &v) == 2)
            for (auto& e : keys) if (!strcmp(e.n, k)) *e.v = v < e.lo ? e.lo : v > e.hi ? e.hi : v;
    fclose(f);
    return true;
}
static int ReadLasso() {                               // "latigo = id id id ..." in nadal_moves.txt (written by tools\nadal\mod_nadal.py)
    FILE* f = fopen((g_rootDir + "/override/nadal_moves.txt").c_str(), "r");
    if (!f) return 0;
    char line[2048]; int n = 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "latigo =", 8))
            for (char* c = strtok(line + 8, " \r\n"); c; c = strtok(nullptr, " \r\n")) { int id = atoi(c); if (id > 0 && id < (int)sizeof g_lasso) { g_lasso[id] = 1; n++; } }
    fclose(f);
    return n;
}

bool NadalInstall(bool log) {
    g_shotLog = log;
    if (ReadRules("nadal_reglas.txt", { { "potencia_latigazo", &g_n.potencia_latigazo, 0.5f, 2 }, { "corrida_metros", &g_n.corrida_metros, 0, 20 }, { "apuro", &g_n.apuro, 0, 10 } })) {
        int k = ReadLasso(); g_nadal = k > 0;
        Log("mod: Nadal's lasso x%.2f after running %.1f m, %d animations", g_n.potencia_latigazo, g_n.corrida_metros, k);
    }
    return g_nadal;
}
