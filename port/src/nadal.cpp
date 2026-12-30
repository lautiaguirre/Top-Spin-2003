// Nadal mod (tools\nadal): harder lasso forehand on the run; risk forehand with heavy top spin (below)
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
static struct { float potencia_latigazo = 1.15f, corrida_metros = 3.5f, apuro = 2.5f, efecto_riesgo = 1.4f, caida_riesgo = 1.15f, pique_riesgo = 1.2f, respuesta_peor = 0.12f; } g_n;
static uint8_t g_lasso[4096], g_drive[4096];           // animations with the lasso finish; every forehand that is not a volley
struct Run { uint8_t* p; float y0; struct { DWORD t; float x, y; } h[64]; int n; };
static Run g_run[4];
static Run* RunOf(uint8_t* p) {
    for (auto& r : g_run) { if (!r.p) { r.p = p; r.y0 = At<float>(p, 8); } if (r.p == p) return &r; }
    return nullptr;
}

// ---------------------------------------------------------------- risk shot (RT / R2) with the forehand: more top spin, higher bounce, worse answer
// The ball has one "effect" per kind of shot (+0x2B4, index 5 = risk; copied to ball+0x1F0 by 0xC6510 at every launch): +0x20, +0x24 =
// coefficient of the bounce angle (multiplied later by that of the surface), +0x68 = how much it spins (0xA23B0, from the pace) and
// +0x08 = downward acceleration, the pull of the spin included.
// They are shared by both players, so they are only changed while his shot is being launched.
static const int kFx[4] = { 0x68, 0x08, 0x20, 0x24 };
static struct { uint8_t* fx; float old[4]; float k; } g_spin;                      // k: 0..1, how well the shot is timed
static struct { uint8_t* ball; uint8_t* by; float worse; int launch; DWORD t; } g_heavy;     // his last risk shot, until somebody hits the ball again
static struct { uint8_t* s; float impre[2]; } g_answer;
static float Timing(uint8_t* s) {                      // meter +0x440, 0.5 = the line; the game centres it when it is inside the orange zone (0.15)
    float d = fabsf(At<float>(s, 0x440) - 0.5f);
    return d <= 0.151f ? 1 : d >= 0.5f ? 0 : (0.5f - d) / 0.35f;
}
void NadalSolve(uint8_t* s, uint8_t* ball, int effect) {                            // before every trajectory (0xB0850) of a shot
    if (!g_nadal || g_spin.fx || effect != RISK || At<int>(s, 0x3DC) != RISK || At<int>(At<uint8_t*>(s, 0x1A0), 0xADC) != 102) return;
    int anim = At<int>(At<uint8_t*>(s, 0x1A0), 0x548);
    if (anim <= 0 || anim >= (int)sizeof g_drive || !g_drive[anim]) return;          // backhand or volley: the game's shot
    uint8_t* fx = At<uint8_t**>(ball, 0x2B4)[RISK]; float k = Timing(s);
    g_spin.fx = fx; g_spin.k = k;
    const float mul[4] = { g_n.efecto_riesgo, g_n.caida_riesgo, g_n.pique_riesgo, g_n.pique_riesgo };
    for (int i = 0; i < 4; i++) { float& v = At<float>(fx, kFx[i]); g_spin.old[i] = v; v *= 1 + (mul[i] - 1) * k; }
}
void NadalLaunched(uint8_t* s) {                       // after every shot
    if (g_answer.s == s) { At<float>(s, 0x5BC) = g_answer.impre[0]; At<float>(s, 0x5C0) = g_answer.impre[1]; }
    g_answer.s = nullptr;
    if (!g_spin.fx) return;
    for (int i = 0; i < 4; i++) At<float>(g_spin.fx, kFx[i]) = g_spin.old[i];
    uint8_t* p = At<uint8_t*>(s, 0x1A0); uint8_t* ball = At<uint8_t*>(p, 0xAF4);
    g_heavy = { ball, p, g_n.respuesta_peor * g_spin.k, At<int>(ball, 0x1A4), GetTickCount() };
    if (g_shotLog) Log("nadal: R2 meter %.2f timing %.2f spin %.3f pull %.2f bounce %.2f %.2f, answer %.1f%% worse", At<float>(s, 0x440), g_spin.k, g_spin.old[0], g_spin.old[1], g_spin.old[2], g_spin.old[3], g_heavy.worse * 100);
    g_spin.fx = nullptr;
}
static void Answer(uint8_t* s, uint8_t* p, float* pace) {                          // slower and less accurate; +0x1A4 counts the launches of the ball (serves too)
    uint8_t* ball = At<uint8_t*>(p, 0xAF4); auto h = g_heavy; g_heavy.ball = nullptr;
    if (!h.ball || h.ball != ball || At<int>(ball, 0x1A4) != h.launch || GetTickCount() - h.t > 8000 || At<float>(p, 4) * At<float>(h.by, 4) > 0 || h.worse <= 0) return;
    float old = *pace, angle = pace[7];
    if (*pace > 0) *pace *= 1 - h.worse;
    else if (At<int>(s, 0x3DC) == SAFE && pace[7] > 0 && pace[7] < 0.4f) {            // emergency return: launch angle (1 = straight up) instead of pace
        float a = sinf(pace[7] * 3.14159f) / ((1 - h.worse) * (1 - h.worse));        // same distance with that much less speed: v^2 ~ 1 / sin(2 angle)
        pace[7] = asinf(a < 0.99f ? a : 0.99f) / 3.14159f;
    }
    g_answer.s = s; g_answer.impre[0] = At<float>(s, 0x5BC); g_answer.impre[1] = At<float>(s, 0x5C0);
    At<float>(s, 0x5BC) *= 1 + h.worse; At<float>(s, 0x5C0) *= 1 + h.worse;          // ImpreCoef
    if (g_shotLog) Log("nadal: answer to his R2 %.1f%% worse, pace %.2f -> %.2f, angle %.2f -> %.2f", h.worse * 100, old, *pace, angle, pace[7]);
}
static void BounceLog(uint8_t* p) {                    // from the path the game computes ahead (ball+0x80), a few frames after every launch
    static int seen, wait; static uint8_t* me; if (!me) me = p;
    uint8_t* ball = At<uint8_t*>(p, 0xAF4); if (me != p || !ball) return;
    int n = At<int>(ball, 0x1A4); if (n != seen) { seen = n; wait = 6; }
    if (!wait || --wait) return;
    uint8_t* path = At<uint8_t*>(ball, 0x80); uint8_t* pt = path ? At<uint8_t*>(path, 8) : nullptr; if (!pt) return;
    int head = At<int>(path, 0x10), count = At<int>(path, 0x18); float fly = 0, top = 0, x0 = 0, xTop = 0, z12 = 0; int f0 = 0;
    for (int i = 0; i < count && i < 0x200; i++) {     // x, y, z, flags (low 4 bits = bounces so far); 60 per second
        uint8_t* e = pt + (head + i) % 0x220 * 16; int b = At<int>(e, 12) & 15; float z = At<float>(e, 8), x = At<float>(e, 0);
        if (!b) fly = fmaxf(fly, z);
        else if (b == 1) { if (!f0) { f0 = i; x0 = x; } if (z > top) { top = z; xTop = x; } if (fabsf(x - x0) < 300) z12 = z; }
        else break;
    }
    Log("nadal: path %d effect %d top %.0f cm, bounce after %d frames, then %.0f cm high at %.0f cm; %.0f cm high 3 m after the bounce", n, At<int>(ball, 0x334), fly, f0, top, fabsf(xTop - x0), z12);
}
void NadalFrame(uint8_t* p) {
    if (!g_nadal) return;
    Run* r = RunOf(p); if (!r) return;
    if (g_shotLog) BounceLog(p);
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
    if (g_nadal) Answer(s, p, pace);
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
static int ReadMoves(const char* key, uint8_t (&set)[4096]) {   // "latigo = id id id ...", "drive = ..." in nadal_moves.txt (written by tools\nadal\mod_nadal.py)
    FILE* f = fopen((g_rootDir + "/override/nadal_moves.txt").c_str(), "r");
    if (!f) return 0;
    static char line[16384]; int n = 0; size_t len = strlen(key);
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, len) && !strncmp(line + len, " =", 2))
            for (char* c = strtok(line + len + 2, " \r\n"); c; c = strtok(nullptr, " \r\n")) { int id = atoi(c); if (id > 0 && id < 4096) { set[id] = 1; n++; } }
    fclose(f);
    return n;
}

bool NadalInstall(bool log) {
    g_shotLog = log;
    if (ReadRules("nadal_reglas.txt", { { "potencia_latigazo", &g_n.potencia_latigazo, 0.5f, 2 }, { "corrida_metros", &g_n.corrida_metros, 0, 20 }, { "apuro", &g_n.apuro, 0, 10 },
            { "efecto_riesgo", &g_n.efecto_riesgo, 0.5f, 4 }, { "caida_riesgo", &g_n.caida_riesgo, 0.5f, 2 }, { "pique_riesgo", &g_n.pique_riesgo, 0.5f, 2 }, { "respuesta_peor", &g_n.respuesta_peor, 0, 0.5f } })) {
        int k = ReadMoves("latigo", g_lasso), d = ReadMoves("drive", g_drive); g_nadal = k > 0;
        Log("mod: Nadal's lasso x%.2f after running %.1f m, %d animations", g_n.potencia_latigazo, g_n.corrida_metros, k);
        Log("mod: Nadal's risk shot: spin x%.2f, pull x%.2f, bounce x%.2f, answer %.0f%% worse, %d forehands", g_n.efecto_riesgo, g_n.caida_riesgo, g_n.pique_riesgo, g_n.respuesta_peor * 100, d);
    }
    return g_nadal;
}
