// Del Potro mod (tools\delpotro): his height. Active when override\delpotro_reglas.txt exists.
// He is recognised by his Style attribute, 118, a number the game does not have (djokovic.cpp gives it the strokes of the unused
// style "Gambill" and his own running rules).
// The whole skeleton grows, not the picture: after the game has built the bone matrices of a figure, his are scaled about the point of
// the ground under him, so racket, ball in hand and shadow follow. The points where his strokes meet the ball (Player.evx: distance from
// the player and height) grow by the same factor, so the game places him for his longer reach and the racket meets the ball.
// Rules, only for him:
//   - forehand of more than 5 stars: more pace and less scatter than the game's best (safe, top spin and slice)
//   - RT / R2: 110% of the pace of a normal one on the forehand, 80% on the backhand
//   - double RT / R2: when the button is released in the orange zone the bar runs again and he can press it once more. The nearer to the
//     line, the more pace; with both in the zone it cannot miss and goes at 140%. The game never sees the second press (input.cpp).
#include "core.h"
#include "nadal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int kStyle = 118, kFigure = 0x380;        // the figure (skeleton) inside the player object
static float g_scale = 1.0f;
static bool g_on, g_log;
enum { DROP = 3, LOB = 4, RISK = 5 };
static struct { float altura = 0, velocidad = 1, estrellas_derecha = 5, r2_derecha = 1, r2_reves = 1, doble_r2 = 1, doble_r2_reves = 1, segundo_r2 = 0.4f, maquina_doble = 0; } g_r;
static uint8_t g_back[4096];                           // backhand animations (delpotro_moves.txt)
enum { STEP = 1, RUN = 2, STRAIGHT = 3 };
static uint8_t g_move[4096];                           // his short steps, fast runs, and fast runs straight ahead or back
static uint8_t* g_main[8]; static int g_mains;         // his figures; hands and face are figures of their own, hung from the first one
template <class T> static T& At(void* p, int off) { return *(T*)((uint8_t*)p + off); }

static bool IsMain(uint8_t* fig) {
    for (int i = 0; i < g_mains; i++) if (g_main[i] == fig) return At<int>(fig - kFigure, 0xADC) == kStyle;
    return false;
}
static bool IsHis(uint8_t* fig) {
    if (IsMain(fig)) return true;
    for (int i = 0; i < g_mains; i++) {
        if (!IsMain(g_main[i])) continue;
        uint8_t* part = At<uint8_t*>(g_main[i], 0x228);
        for (int k = 0, n = At<int>(g_main[i], 0x22C); part && k < n && k < 8; k++) if (At<uint8_t*>(part, 0x1C * k) == fig) return true;
    }
    return false;
}
// Speed: 0xA5AE0 has just worked out, from MoveSpeed and tiredness, the rate his animations are played at (+0x854); the steps themselves
// carry the player.
//   - His steps are 7% longer than everybody's (STRIDE in tools\delpotro\src\golpes.py): the rate goes down by as much.
//   - The others start a run with a clip of its own (441 before 442...), 0.7 s of acceleration that the game finds through the list of
//     transitions inside each animation. His runs are new and are not in those lists: he went from standing to full speed at once.
//     kStart is what Federer was measured doing, as a part of the full speed, every 0.1 s.
static const float kStride = 1.07f;
static void SpeedLog(uint8_t* p) {                     // TOPSPIN_SHOTLOG: cm/s in every 0.1 s of each stretch in the same animation
    static struct { uint8_t* p; float x, y, d, mark; int anim, prev, n; double t0; float v[24]; } h[4];
    static double f = 0; LARGE_INTEGER q; if (!f) { QueryPerformanceFrequency(&q); f = (double)q.QuadPart; }
    QueryPerformanceCounter(&q); double now = q.QuadPart / f;
    for (auto& e : h) {
        if (!e.p) e.p = p;
        if (e.p != p) continue;
        float x = At<float>(p, 4), y = At<float>(p, 8), s = hypotf(x - e.x, y - e.y); int id = At<int>(p, 0x548);
        if (id != e.anim || s > 40) {
            if (e.n >= 2 && e.d > 60) {
                char b[256]; int k = 0;
                for (int i = 0; i < e.n; i++) k += snprintf(b + k, sizeof b - k, " %.0f", e.v[i]);
                Log("run: style %d anim %d after %d, %.2f s:%s", At<int>(p, 0xADC), e.anim, e.prev, now - e.t0, b);
            }
            e.prev = e.anim; e.anim = id; e.d = e.mark = 0; e.n = 0; e.t0 = now;
        } else e.d += s;
        if (now - e.t0 >= 0.1 * (e.n + 1) && e.n < 24) { e.v[e.n++] = (e.d - e.mark) * 10; e.mark = e.d; }
        e.x = x; e.y = y;
        return;
    }
}
static const float kStart[2][9] = { { 0.42f, 0.55f, 0.68f, 0.78f, 0.87f, 0.92f, 0.97f, 1, 1 },          // sideways and diagonal
                                    { 0.10f, 0.20f, 0.45f, 0.57f, 0.70f, 0.81f, 0.91f, 0.97f, 1 } };    // straight ahead and back
static float Speed(uint8_t* p) {                       // what the rate has to be multiplied by
    static struct { uint8_t* p; float x, y, v; int anim; float ticks; } h[4];
    for (auto& e : h) {
        if (!e.p) e.p = p;
        if (e.p != p) continue;
        float x = At<float>(p, 4), y = At<float>(p, 8), s = hypotf(x - e.x, y - e.y); int id = At<int>(p, 0x548);
        int kind = id > 0 && id < (int)sizeof g_move ? g_move[id] : 0, was = e.anim > 0 && e.anim < (int)sizeof g_move ? g_move[e.anim] : 0;
        if (s < 40) e.v += (s - e.v) * 0.25f;          // cm per tick just now
        if (kind < RUN) e.ticks = 0;
        else if (was < RUN) {                          // he starts to run: from the speed he already has
            const float* k = kStart[kind == STRAIGHT]; float part = e.v / 11.2f;
            for (e.ticks = 0; e.ticks < 42 && k[(int)e.ticks / 6] < part; ) e.ticks += 6;
        } else e.ticks++;
        e.x = x; e.y = y; e.anim = id;
        float f = kind ? g_r.velocidad / kStride : g_r.velocidad;
        if (kind < RUN || e.ticks >= 48) return f;
        const float* k = kStart[kind == STRAIGHT]; int i = (int)e.ticks / 6; float t = e.ticks / 6 - i;
        return f * (k[i] + (k[i + 1] - k[i]) * t);
    }
    return 1;
}
void DelPotroFrame(uint8_t* player) {                  // once per tick for every player, after 0xA5AE0
    if (g_on && At<int>(player, 0xADC) == kStyle) At<float>(player, 0x854) *= Speed(player);
    if (g_log) SpeedLog(player);
    if (g_scale == 1.0f || At<int>(player, 0xADC) != kStyle) return;
    uint8_t* fig = player + kFigure;
    for (int i = 0; i < g_mains; i++) if (g_main[i] == fig) return;
    g_main[g_mains < 8 ? g_mains++ : 7] = fig;
    Log("mod: Del Potro's figure %p, scale %.3f", fig, g_scale);
}

// 0x60190(this = figure, pose): bone matrices (+0x50: root, then one per bone) and skinning matrices (+0x54, through the map +0x104)
static void Bones(uint8_t* fig, uint32_t*) {
    if (!g_mains || !IsHis(fig)) return;
    float* m = At<float*>(fig, 0x50); float* skin = At<float*>(fig, 0x54); uint16_t* map = At<uint16_t*>(fig, 0x104);
    unsigned n = At<unsigned>(fig, 100);
    if (!m || n > 64) return;
    const float s = g_scale, c[3] = { m[12], m[13], m[14] };
    uint64_t done = 0;
    for (unsigned i = 0; i < n; i++) {
        float* w = m + 16 * (i + 1);
        for (int k = 0; k < 3; k++) w[12 + k] = c[k] + s * (w[12 + k] - c[k]);
        unsigned x = skin && map ? map[i] : 0xFFFF;
        if (x >= 64 || (done >> x & 1)) continue;
        done |= 1ull << x;
        float* q = skin + 16 * x;
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) q[4 * r + k] *= s;
        for (int k = 0; k < 3; k++) q[12 + k] = c[k] + s * (q[12 + k] - c[k]);
    }
}
static void Contact(uint8_t* fig, int type, float* v) {                                               // type 4: measured by the game on the skeleton
    if (type != 4 && g_mains && IsHis(fig)) { v[0] *= g_scale; v[1] *= g_scale; }                      // distance, height
}
static void ContactNow(uint8_t* fig, uint32_t* a)  { Contact(fig, ((int*)a[0])[1], (float*)a[1]); }    // 0x5DF50(event, out)
static void ContactNext(uint8_t* fig, uint32_t* a) { Contact(fig, ((int*)a[0])[3], (float*)a[1]); }    // 0x5DEB0(event, out)

// ---------------------------------------------------------------- double RT / R2
static const float kZone = 0.15f;                      // half width of the orange zone of the game's bar (0..1, line at 0.5)
struct Second { uint8_t *s, *p; int state, port, button; float v, step, q; bool human; };              // state 1: running, 2: done
static Second g_two[4];
static struct { bool down; DWORD up; } g_pad[4][8];    // real state of the buttons; when each one was released
static bool g_hide[4][8];                              // second press: hidden from the game until it is released
static bool g_wasFree;
static uint8_t* g_first; static DWORD g_firstAt;       // test bot: stroke whose first bar is running

static Second* Of(uint8_t* s) { for (auto& t : g_two) if (t.state && t.s == s) return &t; return nullptr; }
static float Quality(float v) { float d = fabsf(v - 0.5f); return d <= kZone ? 1.f : d >= 0.5f ? 0.f : 1 - (d - kZone) / (0.5f - kZone); }
static int Now(uint8_t* p) { return ((int(__thiscall*)(void*))(*(void***)p)[0xB0 / 4])(p); }           // game ticks, 60 per second

static void Press(Second& t) {
    t.q = Quality(t.v); t.state = 2;
    if (g_log) Log("delpotro: second R2 at %.2f, quality %.2f", t.v, t.q);
    if (t.q == 1) t.v = 0.5f;                          // on the line, as the game shows the first one
}
void DelPotroPad(int port, uint8_t* buttons) {         // every reading of a pad, before the game sees it: 0..7 = A B X Y black white LT RT
    if (!g_on || port < 0 || port > 3) return;
    static const int bot = getenv("TOPSPIN_DELPOBOT") ? atoi(getenv("TOPSPIN_DELPOBOT")) : 0;   // tests: 1 = both perfect, 2 = second one anywhere
    if (bot && port == 0) for (auto& t : g_two) if (t.state == 1 && t.human) buttons[t.button] = t.v >= (bot == 2 ? 0.1f + 0.2f * (GetTickCount() / 700 % 5) : 0.42f) ? 255 : 0;
    if (bot && port == 0 && g_first && GetTickCount() - g_firstAt < 100 && !At<uint8_t>(g_first, 0x43C)) buttons[7] = At<float>(g_first, 0x440) < 0.45f ? 255 : 0;
    for (int b = 0; b < 8; b++) {
        bool down = buttons[b] > 30; auto& k = g_pad[port][b];
        if (down && !k.down)
            for (auto& t : g_two) if (t.state == 1 && t.human && t.port == port && t.button == b) { g_hide[port][b] = true; Press(t); }
        if (!down) { if (k.down) k.up = GetTickCount(); g_hide[port][b] = false; }
        k.down = down;
        if (g_hide[port][b]) buttons[b] = 0;
    }
}
void DelPotroMeterPre(uint8_t* s) { g_wasFree = !At<uint8_t>(s, 0x43C); }
void DelPotroMeterPost(uint8_t* s) {                   // 0x996B0: once per tick for every stroke under way
    uint8_t* p = At<uint8_t*>(s, 0x1A0);
    if (!g_on || !p) return;
    Second* t = Of(s);
    if (t && !At<uint8_t>(s, 0x43C)) { t->state = 0; t = nullptr; }                                    // another stroke in the same place
    if (At<int>(p, 0xADC) != kStyle || At<int>(s, 0x3DC) != RISK) return;
    if (!At<uint8_t>(s, 0x43C) && At<int>(At<void*>(p, 0x74), 8) == 0) { g_first = s; g_firstAt = GetTickCount(); }
    if (t) {
        if (t->state == 1) {
            t->v += t->step;
            if (!t->human && t->v >= t->q) Press(*t);
            else if (t->v >= 1) { t->v = 0.5f; t->q = 0; t->state = 2; }                              // not pressed: the first one counts
        }
        return;
    }
    if (!g_wasFree || !At<uint8_t>(s, 0x43C) || fabsf(At<float>(s, 0x440) - 0.5f) > kZone || At<uint8_t>(s, 0x456)) return;
    int left = At<uint8_t>(s, 0x12C) == 1 ? At<int>(s, 0x128) - Now(p) : 60;                           // ticks until he hits the ball
    bool human = At<int>(At<void*>(p, 0x74), 8) == 0;
    int port = -1, button = At<int>(s, 0x458); if (button < 0 || button > 7) button = 7;
    if (human) { DWORD best = 250, t = GetTickCount(); for (int i = 0; i < 4; i++) if (g_pad[i][button].up && t - g_pad[i][button].up <= best) { best = t - g_pad[i][button].up; port = i; } }
    if (g_log) Log("delpotro: first R2 perfect, %d ticks to the ball, button %d port %d", left, button, port);
    if (left < 9 || (human && port < 0) || (!human && rand() % 1000 >= g_r.maquina_doble * 1000)) return;
    float line = g_r.segundo_r2 * 60; if (line > left * 0.6f) line = left * 0.6f;                       // ticks until the line
    t = &g_two[0]; for (auto& k : g_two) if (k.p == p || !k.state) { t = &k; if (k.p == p) break; }
    *t = { s, p, 1, port, button, 0, 0.5f / line, human ? 0 : 0.5f + (rand() % 100 - 50) * 0.006f, human };
}
static void MeterShow(uint8_t* p, uint32_t* a) {       // 0x99CF0(this = player, value, visible): the bar on the screen
    for (auto& t : g_two) if (t.state && t.p == p && *(float*)&a[0] == At<float>(t.s, 0x440)) *(float*)&a[0] = t.v;
}
bool DelPotroSure(uint8_t* s) { Second* t = Of(s); return t && t->state == 2 && t->q >= 1; }          // both perfect: cannot miss

void DelPotroLaunch(uint8_t* s, float* pace) {         // before every shot (0xA3E50)
    uint8_t* p = At<uint8_t*>(s, 0x1A0);
    if (!g_on || !p || At<int>(p, 0xADC) != kStyle) return;
    int anim = At<int>(p, 0x548), type = At<int>(s, 0x3DC); bool back = anim > 0 && anim < (int)sizeof g_back && g_back[anim];
    float k = 1; Second* t = Of(s);
    if (type == RISK) {
        float one = back ? g_r.r2_reves : g_r.r2_derecha, two = back ? g_r.doble_r2_reves : g_r.doble_r2;
        k = one + (t && t->state == 2 ? t->q * (two - one) : 0);
    } else if (!back && type != DROP && type != LOB && g_r.estrellas_derecha > 5) {
        float more = g_r.estrellas_derecha - 5, less = powf(0.7f, more);
        k = 1 + 0.05f * more;
        for (int o : { 0x140, 0x144, 0x1FC, 0x200, 0x204, 0x208, 0x210, 0x214, 0x218, 0x21C }) At<float>(s, 0x47C + o) *= less;     // scatter, in this shot's own settings
    }
    float old = *pace;
    if (*pace > 0) *pace *= k;                         // -1: emergency return, the game does not use the pace
    if (t && t->state == 1) { t->state = 2; t->q = 0; t->v = 0.5f; }                                   // too late for the second one
    if (g_log) Log("delpotro: anim %d %s type %d, pace %.1f x%.2f -> %.1f%s", anim, back ? "backhand" : "forehand", type, old, k, *pace, DelPotroSure(s) ? " DOUBLE" : "");
}
// Above some 58 m/s no path clears the net and lands inside, and the game answers by cutting the speed by 10% up to three times: a double
// R2 came out slower than a single one. His R2 dips more instead (more top spin): +0x08 of the ball's "risk" effect is its downward
// acceleration (see nadal.cpp); it is copied to the ball at every launch, so it is put back right after the shot.
static struct { uint8_t* fx; float old, speed, target[3]; int tries, net; } g_dip;
void DelPotroSolve(uint8_t* s, uint8_t* ball, float* desc, int effect) {       // before every trajectory (0xB0850) of a shot; desc: x, y, z, speed
    if (!g_on || effect != RISK || At<int>(s, 0x3DC) != RISK || At<int>(At<uint8_t*>(s, 0x1A0), 0xADC) != kStyle) return;
    auto& d = g_dip;
    if (!d.fx) {
        d.fx = At<uint8_t**>(ball, 0x2B4)[RISK]; d.old = At<float>(d.fx, 8); d.speed = desc[3]; d.tries = d.net = 0;
        float over = d.speed / 58; if (over > 1) At<float>(d.fx, 8) = d.old * over * over;
    } else if (desc[3] < d.speed * 0.95f && d.tries < 3) {                      // no path: the game has lowered the speed (and moved the target)
        d.tries++; desc[3] = d.speed; memcpy(desc, d.target, 12); At<float>(d.fx, 8) *= 1.25f;
    }
    // last resort of the game, "at least this high over the net" (flags 0x601): it lowers the speed inside until it fits
    if (*(int*)&desc[0x54 / 4] == 0x601 && d.speed > 58) { At<float>(d.fx, 8) *= 1.5f; d.net++; }
    memcpy(d.target, desc, 12);
}
void DelPotroLaunched(uint8_t* s, float speed) {       // after every shot; speed of the ball
    if (!g_dip.fx) return;
    if (g_log) Log("delpotro: asked %.0f km/h, got %.0f, pull %.1f -> %.1f, %d retries, net %d", g_dip.speed * 3.6f, speed * 0.036f, g_dip.old, At<float>(g_dip.fx, 8), g_dip.tries, g_dip.net);
    At<float>(g_dip.fx, 8) = g_dip.old; g_dip.fx = nullptr;
}
static void ReadMoves() {
    FILE* f = fopen((g_rootDir + "/override/delpotro_moves.txt").c_str(), "r");
    if (!f) return;
    static char line[16384]; int n = 0;
    struct { const char* key; uint8_t* to; uint8_t value; } keys[] = { { "reves =", g_back, 1 }, { "pasos =", g_move, STEP }, { "corridas =", g_move, RUN }, { "corridas_rectas =", g_move, STRAIGHT } };
    while (fgets(line, sizeof line, f))
        for (auto& e : keys)
            if (!strncmp(line, e.key, strlen(e.key)))
                for (char* c = strtok(line + strlen(e.key), " \r\n"); c; c = strtok(nullptr, " \r\n")) { int id = atoi(c); if (id > 0 && id < (int)sizeof g_back) { e.to[id] = e.value; n++; } }
    fclose(f);
    Log("mod: Del Potro: %d backhand and running animations", n);
}

bool DelPotroInstall() {                               // false = no mod
    FILE* f = fopen((g_rootDir + "/override/delpotro_reglas.txt").c_str(), "r");
    if (!f) return false;
    struct { const char* n; float* v; float lo, hi; } keys[] = { { "altura", &g_r.altura, 1.5f, 2.6f }, { "velocidad", &g_r.velocidad, 0.5f, 1.5f }, { "estrellas_derecha", &g_r.estrellas_derecha, 5, 10 },
        { "r2_derecha", &g_r.r2_derecha, 0.3f, 2 }, { "r2_reves", &g_r.r2_reves, 0.3f, 2 }, { "doble_r2", &g_r.doble_r2, 0.3f, 2 },
        { "doble_r2_reves", &g_r.doble_r2_reves, 0.3f, 2 }, { "segundo_r2", &g_r.segundo_r2, 0.15f, 2 }, { "maquina_doble", &g_r.maquina_doble, 0, 1 } };
    char line[256], name[64]; float v;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, " %63[a-z_0-9] = %f", name, &v) == 2)
            for (auto& e : keys) if (!strcmp(e.n, name)) *e.v = v < e.lo ? e.lo : v > e.hi ? e.hi : v;
    fclose(f);
    g_on = true; g_log = getenv("TOPSPIN_SHOTLOG") != nullptr;
    if (g_r.altura > 0) g_scale = g_r.altura / 1.85f;  // the others are about 1.85 m
    ReadMoves();
    int n = ModHook("bar", 0x99CF0, 2, MeterShow, nullptr, { 0x9CAE3 });
    Log("mod: Del Potro's rules: forehand %.0f stars, R2 x%.2f / x%.2f, double x%.2f / x%.2f, %d of 1 hook", g_r.estrellas_derecha, g_r.r2_derecha, g_r.r2_reves, g_r.doble_r2, g_r.doble_r2_reves, n);
    n = 0;
    if (g_scale != 1.0f) {
        n += ModHook("bones", 0x60190, 1, nullptr, Bones, { 0x6040F, 0x60490 });
        n += ModHook("contact point", 0x5DF50, 2, nullptr, ContactNow, { 0xD22EE });
        n += ModHook("next contact point", 0x5DEB0, 2, nullptr, ContactNext, { 0xAC3BC });
    }
    Log("mod: Del Potro on, scale %.3f, %d of 3 hooks", g_scale, n);
    return true;
}
