// Automated test bench support (F1): run directory, event log shared by every process of a run
// (XBE relaunches start new processes), frame-time statistics, hang detection, counters of
// unsupported features and an end-of-process summary.
//
// Environment:
//   TOPSPIN_RUNDIR=<dir>        outputs (events.log, screenshots, fps_*.csv); default: the exe folder
//   TOPSPIN_HANG_SEC=N          no presented frame for N s -> "hang" (thread dump, process ends)
//   TOPSPIN_TEST_END=Mod@I:F    PASS and exit when instance I of module Mod (e.g. Menu@2) presents F frames
#include "core.h"
#include <stdio.h>
#include <stdarg.h>
#include <vector>
#include <map>
#include <algorithm>

std::string g_outDir;
static FILE* g_events;
static CRITICAL_SECTION g_lock;
static std::string g_module, g_xbeName;         // "Menu", "Game", ...
static int g_instance = 1;            // n-th process of this module within the run
static DWORD g_startTick;
static volatile LONG g_ended;
static std::map<std::string, uint64_t> g_counts;
static std::vector<float> g_frameMs;
static LARGE_INTEGER g_qpf, g_lastFrame;
static volatile DWORD g_lastFrameTick;
static DWORD g_hangSec = getenv("TOPSPIN_HANG_SEC") ? atoi(getenv("TOPSPIN_HANG_SEC")) : 0;
static std::string g_endModule; static int g_endInstance; static DWORD g_endFrames;
// per-second profile
static FILE* g_fpsCsv; static DWORD g_secStart; static DWORD g_secFrames; static float g_secMax;

const std::string& TestModule() { return g_module; }
int TestInstance() { return g_instance; }

void TestEvent(const char* fmt, ...)
{
    char buf[1024];
    va_list ap; va_start(ap, fmt);
    int n = _vsnprintf(buf, sizeof buf - 1, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof buf - 1;
    buf[n] = 0;
    Log("test: %s", buf);
    if (!g_events) return;
    EnterCriticalSection(&g_lock);
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(g_events, "%02u:%02u:%02u.%03u pid %lu %s#%d %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            GetCurrentProcessId(), g_module.c_str(), g_instance, buf);
    fflush(g_events);
    LeaveCriticalSection(&g_lock);
}

void TestCount(const char* key, uint32_t n)
{
    if (!g_events) return;
    EnterCriticalSection(&g_lock);
    g_counts[key] += n;
    LeaveCriticalSection(&g_lock);
}

void TestInit(const std::string& xbeName)
{
    InitializeCriticalSection(&g_lock);
    size_t a = xbeName.find('('), b = xbeName.find(')');
    g_module = (a != std::string::npos && b > a) ? xbeName.substr(a + 1, b - a - 1) : xbeName.substr(0, xbeName.find('.'));
    // launch paths come in any case ("topspin(menu).xbe"): use the canonical module names
    for (const char* known : { "Menu", "Game", "Career", "Training", "Shop", "PlayerCreator", "Online", "Stop", "default" })
        if (!_stricmp(g_module.c_str(), known)) g_module = known;
    g_startTick = GetTickCount();
    QueryPerformanceFrequency(&g_qpf);
    const char* dir = getenv("TOPSPIN_RUNDIR");
    if (!dir) { g_outDir = g_rootDir; return; }   // not a test run: no event log
    g_outDir = dir;
    CreateDirectoryA(g_outDir.c_str(), nullptr);
    std::string ev = g_outDir + "\\events.log";
    // instance number = previous starts of this module in this run
    if (FILE* f = fopen(ev.c_str(), "r")) {
        char line[1200]; std::string tag = " start " + g_module + " ";
        while (fgets(line, sizeof line, f)) if (strstr(line, tag.c_str())) g_instance++;
        fclose(f);
    }
    g_events = fopen(ev.c_str(), "a");
    g_frameMs.reserve(60 * 60 * 20);
    if (const char* e = getenv("TOPSPIN_TEST_END")) {
        char mod[64] = {}; int inst = 0; unsigned fr = 0;
        if (sscanf(e, "%63[^@]@%d:%u", mod, &inst, &fr) == 3) { g_endModule = mod; g_endInstance = inst; g_endFrames = fr; }
    }
    char csv[MAX_PATH]; sprintf(csv, "%s\\fps_%s_%d.csv", g_outDir.c_str(), g_module.c_str(), g_instance);
    g_fpsCsv = fopen(csv, "w");
    if (g_fpsCsv) fprintf(g_fpsCsv, "second,frames,max_ms\n");
    g_xbeName = xbeName;
}

std::string TestLogPath()
{
    if (!g_events) return g_rootDir + "\\TopSpin.log";
    return g_outDir + "\\log_" + g_module + "_" + std::to_string(g_instance) + ".txt";
}

void TestStart() { if (g_events) TestEvent("start %s %s", g_module.c_str(), g_xbeName.c_str()); }

void TestFrame()
{
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    DWORD tick = GetTickCount();
    if (g_lastFrame.QuadPart) {
        float ms = (float)((now.QuadPart - g_lastFrame.QuadPart) * 1000.0 / g_qpf.QuadPart);
        if (g_events) g_frameMs.push_back(ms);
        if (ms > g_secMax) g_secMax = ms;
    }
    g_lastFrame = now;
    g_lastFrameTick = tick;
    if (!g_secStart) g_secStart = tick;
    g_secFrames++;
    if (tick - g_secStart >= 1000) {
        if (g_fpsCsv) { fprintf(g_fpsCsv, "%lu,%lu,%.1f\n", (tick - g_startTick) / 1000, g_secFrames, g_secMax); fflush(g_fpsCsv); }
        g_secStart = tick; g_secFrames = 0; g_secMax = 0;
    }
    if (!g_endModule.empty() && g_module == g_endModule && g_instance >= g_endInstance && g_frameMs.size() + 1 >= g_endFrames) {
        TestEvent("PASS reached %s#%d frame %u", g_module.c_str(), g_instance, (unsigned)g_frameMs.size() + 1);
        void TestEnd(const char*);
        TestEnd("test end condition reached");
        LogFlush();
        ExitProcess(0);
    }
}

// Called by the main thread's supervision loop (every 250 ms).
void TestTick()
{
    // the test runner asks for a clean stop (summary included) by creating <rundir>\stop
    if (g_events && GetFileAttributesA((g_outDir + "\\stop").c_str()) != INVALID_FILE_ATTRIBUTES) {
        TestEvent("stopped by the test runner");
        TestEnd("stopped by the test runner");
        LogFlush();
        TerminateProcess(GetCurrentProcess(), 0);
    }
    if (!g_hangSec) return;
    DWORD last = g_lastFrameTick ? g_lastFrameTick : g_startTick;
    DWORD limit = g_lastFrameTick ? g_hangSec : g_hangSec * 3;   // boot/loading gets more time
    if (GetTickCount() - last > limit * 1000) {
        char why[128];
        sprintf(why, "hang: no frame presented for %lu s (frames so far %u)", limit, (unsigned)g_frameMs.size());
        TestEvent("FAIL %s", why);
        FatalStop(why);
    }
}

static float Pct(std::vector<float>& v, double p)
{
    if (v.empty()) return 0;
    size_t k = (size_t)std::min<double>(v.size() - 1, p * (v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[k];
}

void TestEnd(const char* reason)
{
    if (InterlockedExchange(&g_ended, 1)) return;
    if (!g_events) return;
    std::vector<float> v = g_frameMs;
    size_t n = v.size();
    double total = 0; size_t over20 = 0, over34 = 0, over100 = 0;
    for (float ms : v) { total += ms; over20 += ms > 20; over34 += ms > 34; over100 += ms > 100; }
    float p50 = Pct(v, .5), p95 = Pct(v, .95), p99 = Pct(v, .99), mx = n ? *std::max_element(v.begin(), v.end()) : 0;
    TestEvent("end %s after %.1f s: %s", g_module.c_str(), (GetTickCount() - g_startTick) / 1000.0, reason);
    TestEvent("frames %u avg_fps %.1f p50 %.1fms p95 %.1fms p99 %.1fms max %.0fms  >20ms %u  >34ms %u  >100ms %u",
              (unsigned)n + 1, n ? n * 1000.0 / total : 0.0, p50, p95, p99, mx, (unsigned)over20, (unsigned)over34, (unsigned)over100);
    EnterCriticalSection(&g_lock);
    std::map<std::string, uint64_t> c = g_counts;
    LeaveCriticalSection(&g_lock);
    for (auto& kv : c) TestEvent("count %s = %llu", kv.first.c_str(), kv.second);
    if (g_fpsCsv) fflush(g_fpsCsv);
}
