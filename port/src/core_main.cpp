// TopSpinCore.dll - loads an original Xbox XBE into this process and runs it
// natively. Stage 1: loader, FS-segment fixups, kernel shims and diagnostics.
#include "core.h"
#include <stdio.h>
#include <stdarg.h>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

// Names a host (non-guest) code address: module!symbol+offset (uses TopSpinCore.pdb when present).
static void DescribeHostAddress(DWORD addr, char* out, size_t n)
{
    static bool symInit = false;
    if (!symInit) { symInit = true; SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES); SymInitialize(GetCurrentProcess(), nullptr, TRUE); }
    HMODULE mod = nullptr; char modName[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)addr, &mod))
        GetModuleFileNameA(mod, modName, sizeof modName);
    const char* base = strrchr(modName, '\\'); base = base ? base + 1 : modName;
    char buf[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO* si = (SYMBOL_INFO*)buf; si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
    DWORD64 disp = 0;
    IMAGEHLP_LINE64 line = { sizeof line }; DWORD ldisp = 0;
    if (SymFromAddr(GetCurrentProcess(), addr, &disp, si)) {
        if (SymGetLineFromAddr64(GetCurrentProcess(), addr, &ldisp, &line))
            _snprintf(out, n, "%s!%s+%llx (%s:%lu)", base, si->Name, disp, strrchr(line.FileName, '\\') ? strrchr(line.FileName, '\\') + 1 : line.FileName, line.LineNumber);
        else _snprintf(out, n, "%s!%s+%llx", base, si->Name, disp);
    } else _snprintf(out, n, "%s+%lx", base, mod ? addr - (DWORD)(uintptr_t)mod : addr);
}

static void WritePeStub(uint8_t* b);

// ---- MemReadable region cache (see core.h)
static SRWLOCK g_memLock = SRWLOCK_INIT;
struct MemRegion { uintptr_t lo, hi; };
static MemRegion g_memCache[16];
static unsigned g_memNext;
static volatile LONG g_memGen;   // a region queried before an invalidation must not be cached after it
void MemInvalidate()
{
    InterlockedIncrement(&g_memGen);
    AcquireSRWLockExclusive(&g_memLock);
    memset(g_memCache, 0, sizeof g_memCache);
    ReleaseSRWLockExclusive(&g_memLock);
}
bool MemReadable(const void* p, size_t n)
{
    uintptr_t a = (uintptr_t)p, b = a + (n ? n : 1);
    if (b < a) return false;
    AcquireSRWLockShared(&g_memLock);
    for (const MemRegion& r : g_memCache) if (a >= r.lo && b <= r.hi) { ReleaseSRWLockShared(&g_memLock); return true; }
    ReleaseSRWLockShared(&g_memLock);
    LONG gen = g_memGen;
    if (!MemReadableSlow(p, n)) return false;
    // cache the region holding the start address (most queries fit in one region)
    MEMORY_BASIC_INFORMATION m;
    if (VirtualQuery(p, &m, sizeof m)) {
        AcquireSRWLockExclusive(&g_memLock);
        if (gen == g_memGen && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            g_memCache[g_memNext++ % 16] = { (uintptr_t)m.BaseAddress, (uintptr_t)m.BaseAddress + m.RegionSize };
        ReleaseSRWLockExclusive(&g_memLock);
    }
    return true;
}

XbeInfo     g_xbe;
std::string g_rootDir, g_gameDir, g_dataDir;
DWORD       g_slotIndex[XS_COUNT];

// =========================================================== logging
static FILE* g_log;
static CRITICAL_SECTION g_logLock;

static bool g_console;
bool g_interactive = true;   // a player's session (not a test run / --timeout): fatal errors show a message box
void LogInit(const char* path)
{
    InitializeCriticalSection(&g_logLock);
    g_log = fopen(path, "w");
    // console window only on request (TOPSPIN_CONSOLE=1): writing every log line to it slows the game down
    if (getenv("TOPSPIN_CONSOLE") && atoi(getenv("TOPSPIN_CONSOLE"))) { AllocConsole(); freopen("CONOUT$", "w", stdout); g_console = true; }
}

void Log(const char* fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(buf, sizeof buf - 2, fmt, ap);
    va_end(ap);
    if (n < 0) n = (int)sizeof buf - 2;
    buf[n] = 0;
    EnterCriticalSection(&g_logLock);
    DWORD ms = GetTickCount();
    if (g_log) { fprintf(g_log, "[%7lu.%03lu %5lu] %s\n", ms / 1000 % 10000000, ms % 1000, GetCurrentThreadId(), buf); fflush(g_log); }
    if (g_console) printf("%s\n", buf);
    LeaveCriticalSection(&g_logLock);
}

void LogFlush() { if (g_log) fflush(g_log); }

void FatalStop(const char* reason)
{
    Log("==== STOP: %s", reason);
    TestEvent("FAIL %s", reason);
    XThreadDumpAll(reason);
    TestEnd(reason);
    LogFlush();
    if (g_interactive) {
        std::string msg = std::string("Top Spin se detuvo por un error:\n\n") + reason +
                          "\n\nEl detalle quedó en TopSpin.log (carpeta del juego).";
        wchar_t w[1024]; MultiByteToWideChar(CP_UTF8, 0, msg.c_str(), -1, w, 1024);   // the source text is UTF-8
        MessageBoxW(nullptr, w, L"Top Spin", MB_ICONERROR | MB_OK | MB_TOPMOST | MB_SETFOREGROUND);
    }
    TerminateProcess(GetCurrentProcess(), 0);
}

// =========================================================== threads
static std::mutex g_threadLock;
static std::vector<XThread*> g_threads;

XThread* XThreadCreateCtx(uint32_t tlsSize, const char* name)
{
    XThread* t = (XThread*)VirtualAlloc(nullptr, sizeof(XThread), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    t->tlsSize = tlsSize;
    t->name = name;
    t->tlsData = (uint8_t*)VirtualAlloc(nullptr, tlsSize + 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    // copy TLS template (raw data), rest is zero-filled
    if (g_xbe.tlsAddr) {
        uint32_t* dir = (uint32_t*)(uintptr_t)g_xbe.tlsAddr;
        uint32_t rawStart = dir[0], rawEnd = dir[1];
        if (rawEnd > rawStart) memcpy(t->tlsData + 4, (void*)(uintptr_t)rawStart, rawEnd - rawStart);
    }
    // Xbox layout (see XapiThreadStartup at 0x1639F): the TLS block sits right below the stack base.
    //   fs:[4] (StackBase) = TlsData + TlsSize, XAPI's TLS index = -(TlsSize / 4),
    //   so fs:[4][index] == TlsData[0], which points at the TLS data (TlsData + 4).
    *(void**)t->tlsData = t->tlsData + 4;
    *(void**)(t->kthread + 0x28) = t->tlsData;   // KTHREAD.TlsData
    *(void**)(t->prcb + 0x00) = t->kthread;      // KPRCB.CurrentThread
    return t;
}

void XThreadRegister(XThread* t)
{
    std::lock_guard<std::mutex> g(g_threadLock);
    g_threads.push_back(t);
}

void XThreadBind(XThread* t)
{
    t->tid = GetCurrentThreadId();
    TlsSetValue(g_slotIndex[XS_TLSARRAY], t->tlsData + t->tlsSize);
    TlsSetValue(g_slotIndex[XS_PRCB], t->prcb);
    TlsSetValue(g_slotIndex[XS_IRQL], (void*)0);
    TlsSetValue(g_slotIndex[XS_THREAD], t->kthread);
    TlsSetValue(g_slotIndex[XS_PCR58], (void*)0);
}

XThread* XThreadCurrent() { return (XThread*)((uint8_t*)TlsGetValue(g_slotIndex[XS_THREAD]) - offsetof(XThread, kthread)); }

XThread* XThreadFromHandle(HANDLE h)
{
    DWORD tid = GetThreadId(h);
    std::lock_guard<std::mutex> g(g_threadLock);
    for (XThread* t : g_threads) if (t->tid == tid) return t;
    return nullptr;
}

XThread* XThreadFromKThread(void* k)
{
    std::lock_guard<std::mutex> g(g_threadLock);
    for (XThread* t : g_threads) if ((void*)t->kthread == k) return t;
    return nullptr;
}

// Walk the EBP chain and print guest return addresses (title image range only).
static void LogGuestCallers(uint32_t ebp, const char* prefix)
{
    char buf[400]; int n = 0;
    n += sprintf(buf + n, "%s guest callers:", prefix);
    for (int i = 0; i < 16 && ebp >= 0x10000 && MemReadableSlow((void*)(uintptr_t)ebp, 8); i++) {
        uint32_t ret = ((uint32_t*)(uintptr_t)ebp)[1];
        uint32_t next = ((uint32_t*)(uintptr_t)ebp)[0];
        if (ret >= XBE_BASE && ret < XBE_RESERVE_END) n += sprintf(buf + n, " %08x", ret);
        if (next <= ebp) break;
        ebp = next;
    }
    Log("%s", buf);
}

// Heuristic stack scan for frames compiled without EBP chains: every dword on the stack that points
// into guest code right after a CALL instruction is reported as a probable return address.
static void LogStackScan(uint32_t esp, const char* prefix)
{
    char buf[600]; int n = 0;
    n += sprintf(buf + n, "%s stack scan:", prefix);
    int found = 0;
    for (int i = 0; i < 512 && found < 16; i++) {
        uint32_t* slot = (uint32_t*)(uintptr_t)(esp + i * 4);
        if (!MemReadableSlow(slot, 4)) break;
        uint32_t ret = *slot;
        if (ret < XBE_BASE + 0x1000 || ret >= XBE_RESERVE_END) continue;
        const uint8_t* r = (const uint8_t*)(uintptr_t)ret;
        if (!MemReadableSlow(r - 6, 6)) continue;
        bool call = r[-5] == 0xE8 ||                                  // call rel32
                    (r[-2] == 0xFF && (r[-1] & 0x38) == 0x10) ||      // call reg / [reg]
                    (r[-3] == 0xFF && (r[-2] & 0x38) == 0x10) ||      // call [reg+d8]
                    (r[-6] == 0xFF && (r[-5] & 0x38) == 0x10);        // call [d32] / [reg+d32]
        if (!call) continue;
        n += sprintf(buf + n, " [esp+%x]=%08x", i * 4, ret);
        found++;
    }
    Log("%s", buf);
}

void XThreadDumpAll(const char* why)
{
    std::vector<XThread*> copy;
    { std::lock_guard<std::mutex> g(g_threadLock); copy = g_threads; }
    Log("---- thread dump (%s): %u guest threads", why, (unsigned)copy.size());
    for (XThread* t : copy) {
        if (t->tid == GetCurrentThreadId() || !t->handle) { Log("  tid %lu %s (current)", t->tid, t->name); continue; }
        // Hold the log lock while the thread is suspended: if it were suspended inside Log(), our own logging
        // would deadlock the process (seen in a PvP test run). Only lock-free calls until ResumeThread.
        EnterCriticalSection(&g_logLock);
        if (SuspendThread(t->handle) == (DWORD)-1) { LeaveCriticalSection(&g_logLock); Log("  tid %lu %s: cannot suspend", t->tid, t->name); continue; }
        CONTEXT c; c.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(t->handle, &c)) {
            uint32_t* sp = (uint32_t*)(uintptr_t)c.Esp;
            Log("  tid %lu %-10s EIP %08lx ESP %08lx EBP %08lx  stack: %08x %08x %08x %08x %08x %08x",
                t->tid, t->name, c.Eip, c.Esp, c.Ebp,
                !MemReadableSlow(sp, 24) ? 0 : sp[0], !MemReadableSlow(sp, 24) ? 0 : sp[1], !MemReadableSlow(sp, 24) ? 0 : sp[2],
                !MemReadableSlow(sp, 24) ? 0 : sp[3], !MemReadableSlow(sp, 24) ? 0 : sp[4], !MemReadableSlow(sp, 24) ? 0 : sp[5]);
            LogGuestCallers(c.Ebp, "   ");
            LogStackScan(c.Esp, "   ");
            // a thread blocked in NtWaitForSingleObject has the handle as the first argument
            if (MemReadableSlow(sp, 8) && sp[1] && sp[1] < 0x100000 && !(sp[1] & 3)) {
                typedef LONG (NTAPI* NtQueryObjectFn)(HANDLE, int, PVOID, ULONG, PULONG);
                static NtQueryObjectFn q = (NtQueryObjectFn)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryObject");
                uint8_t info[512] = {};
                if (q && q((HANDLE)(uintptr_t)sp[1], 2 /* ObjectTypeInformation */, info, sizeof info, nullptr) >= 0) {
                    struct { USHORT Length, MaximumLength; PWSTR Buffer; }* name = (decltype(name))info;
                    Log("    waiting on handle %x: %.*ls", sp[1], name->Length / 2, name->Buffer);
                }
            }
        }
        ResumeThread(t->handle);
        LeaveCriticalSection(&g_logLock);
    }
}

// =========================================================== XBE loading
#pragma pack(push, 1)
struct XbeHeader {
    char     magic[4];
    uint8_t  sig[256];
    uint32_t base, headersSize, imageSize, imageHeaderSize, timestamp, certAddr, numSections, sectionsAddr,
             initFlags, entry, tlsAddr, stackSize, peHeapReserve, peHeapCommit, peBase, peSize, peChecksum,
             peTimestamp, debugPath, debugFile, debugUFile, thunk, importDir, numLibs, libsAddr,
             kernelLibAddr, xapiLibAddr, logoAddr, logoSize;
};
struct XbeSection {
    uint32_t flags, va, vsize, raw, rsize, nameAddr, refCount, headRef, tailRef;
    uint8_t  digest[20];
};
#pragma pack(pop)

volatile DWORD g_gameTimer;   // TOPSPIN_TIMERLOG (see LoadXbe)
// Host replacements for the title's RDTSC routines (see LoadXbe): the Xbox TSC runs at 733.33 MHz.
static unsigned __int64 XboxTicks()
{
    static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    const unsigned __int64 hz = 733333333ull;
    return (unsigned __int64)c.QuadPart / f.QuadPart * hz + ((unsigned __int64)c.QuadPart % f.QuadPart) * hz / f.QuadPart;
}
static BOOL __stdcall XboxQueryPerformanceCounter(LARGE_INTEGER* out) { out->QuadPart = (LONGLONG)XboxTicks(); return TRUE; }
static unsigned __int64 __cdecl XboxRdtsc() { return XboxTicks(); }

static bool LoadXbe(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { Log("cannot open %s", path.c_str()); return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d(size);
    fread(d.data(), 1, size, f);
    fclose(f);

    XbeHeader* h = (XbeHeader*)d.data();
    if (memcmp(h->magic, "XBEH", 4) != 0 || h->base != XBE_BASE) { Log("not a supported XBE"); return false; }
    if (h->base + h->imageSize > XBE_RESERVE_END) { Log("image too large: %08x", h->imageSize); return false; }

    uint32_t entry = h->entry ^ 0xA8FC57AB, thunk = h->thunk ^ 0x5B6D40B6;   // retail keys
    if (entry >= 0x10000000) { entry = h->entry ^ 0x94859D4B; thunk = h->thunk ^ 0xEFB1F152; }

    // headers (+ PE overlay so Windows can still create threads, see WritePeStub)
    memcpy((void*)(uintptr_t)XBE_BASE, d.data(), h->headersSize);
    WritePeStub((uint8_t*)(uintptr_t)XBE_BASE);
    // sections
    XbeSection* sec = (XbeSection*)(d.data() + (h->sectionsAddr - h->base));
    for (uint32_t i = 0; i < h->numSections; i++) {
        const char* name = (const char*)(d.data() + (sec[i].nameAddr - h->base));
        memcpy((void*)(uintptr_t)sec[i].va, d.data() + sec[i].raw, sec[i].rsize);
        Log("  section %-10s va %08x vsize %07x flags %x", name, sec[i].va, sec[i].vsize, sec[i].flags);
    }

    g_xbe.entry = entry;
    g_xbe.thunk = thunk;
    g_xbe.tlsAddr = h->tlsAddr;
    g_xbe.stackSize = h->stackSize;
    g_xbe.imageSize = h->imageSize;
    g_xbe.titleId = *(uint32_t*)(uintptr_t)(h->certAddr + 8);
    if (h->tlsAddr) {
        uint32_t* dir = (uint32_t*)(uintptr_t)h->tlsAddr;
        g_xbe.tlsSize = (dir[1] - dir[0]) + dir[4];
        if (dir[2]) *(uint32_t*)(uintptr_t)dir[2] = 0;   // TLS index
    }
    Log("XBE %s: entry %08x thunk %08x tls %08x (size %x) title %08x", g_xbe.name.c_str(), entry, thunk,
        g_xbe.tlsAddr, g_xbe.tlsSize, g_xbe.titleId);

    // FS-segment fixups in executable sections
    const uint32_t fsOffsets[XS_COUNT] = { 0x04, 0x20, 0x24, 0x28, 0x58 };
    int patched[XS_COUNT] = {};
    for (uint32_t i = 0; i < h->numSections; i++) {
        if (!(sec[i].flags & 4)) continue;
        uint8_t* p = (uint8_t*)(uintptr_t)sec[i].va;
        uint32_t n = sec[i].rsize;
        for (uint32_t k = 0; k + 8 < n; k++) {
            if (p[k] != 0x64) continue;
            uint32_t dispAt;
            uint8_t op = p[k + 1];
            if (op == 0xA1) dispAt = k + 2;                                                   // mov eax, fs:[d]
            else if (op == 0x8B && (p[k + 2] & 0xC7) == 0x05) dispAt = k + 3;                // mov r32, fs:[d]
            else if (op == 0x0F && p[k + 2] == 0xB6 && (p[k + 3] & 0xC7) == 0x05) dispAt = k + 4; // movzx r32, byte fs:[d]
            else continue;
            uint32_t disp = *(uint32_t*)(p + dispAt);
            for (int s = 0; s < XS_COUNT; s++) {
                if (disp == fsOffsets[s]) {
                    *(uint32_t*)(p + dispAt) = 0xE10 + 4 * g_slotIndex[s];   // TEB.TlsSlots[idx]
                    patched[s]++;
                    break;
                }
            }
        }
    }
    Log("FS fixups: tls %d, prcb %d, irql %d, thread %d, pcr58 %d", patched[0], patched[1], patched[2], patched[3], patched[4]);

    // RDTSC time base. On the Xbox, XAPI QueryPerformanceCounter is a bare RDTSC and the frequency is the fixed
    // 733.33 MHz of its CPU, so on a PC (TSC at several GHz) everything timed with it ran ~4x too fast (intro and
    // between-match animations). Both RDTSC routines are redirected to a counter scaled to 733.33 MHz:
    //   XAPI QueryPerformanceCounter: mov ecx,[esp+4] / rdtsc / mov [ecx],eax / mov [ecx+4],edx / xor eax,eax / inc eax / ret 4
    //   D3D helper:                    rdtsc / ret   (between int3 padding)
    static const uint8_t kQpc[] = { 0x8B, 0x4C, 0x24, 0x04, 0x0F, 0x31, 0x89, 0x01, 0x89, 0x51, 0x04, 0x33, 0xC0, 0x40, 0xC2, 0x04, 0x00 };
    static const uint8_t kTsc[] = { 0xCC, 0x0F, 0x31, 0xC3, 0xCC, 0xCC };
    int tscPatched = 0;
    for (uint32_t i = 0; i < h->numSections; i++) {
        if (!(sec[i].flags & 4)) continue;
        uint8_t* p = (uint8_t*)(uintptr_t)sec[i].va;
        uint32_t n = sec[i].rsize;
        for (uint32_t k = 0; k + sizeof kQpc <= n; k++) {
            uint8_t* at = nullptr; void* to = nullptr;
            if (!memcmp(p + k, kQpc, sizeof kQpc)) { at = p + k; to = (void*)&XboxQueryPerformanceCounter; }
            else if (!memcmp(p + k, kTsc, sizeof kTsc)) { at = p + k + 1; to = (void*)&XboxRdtsc; }
            if (!at) continue;
            at[0] = 0xE9; *(int32_t*)(at + 1) = (int32_t)((uintptr_t)to - ((uintptr_t)at + 5));
            Log("rdtsc routine at %08x -> host counter scaled to 733.33 MHz", (uint32_t)(uintptr_t)at);
            tscPatched++;
        }
    }
    if (!tscPatched) Log("warning: no RDTSC routine found (timing may run at the host TSC rate)");
    // TOPSPIN_TIMERLOG: Game.xbe frame timer (0x24a90, ECX = timer): a trampoline records the timer pointer so
    // D3DDevice_Swap can log its fields (dt us, scaled dt, fixed rate, scale).
    if (getenv("TOPSPIN_TIMERLOG")) {
        uint8_t* fn = (uint8_t*)(uintptr_t)0x24a90;
        static const uint8_t kPro[] = { 0x83, 0xEC, 0x08, 0x53, 0x56 };   // sub esp,8 / push ebx / push esi
        if (MemReadable(fn, 5) && !memcmp(fn, kPro, 5)) {
            uint8_t* t = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            uint8_t* q = t;
            *q++ = 0x89; *q++ = 0x0D; *(uint32_t*)q = (uint32_t)(uintptr_t)&g_gameTimer; q += 4;   // mov [g_gameTimer], ecx
            memcpy(q, kPro, 5); q += 5;
            *q++ = 0xE9; *(int32_t*)q = (int32_t)((uintptr_t)fn + 5 - ((uintptr_t)q + 4)); q += 4;
            fn[0] = 0xE9; *(int32_t*)(fn + 1) = (int32_t)((uintptr_t)t - ((uintptr_t)fn + 5));
            Log("timer log: trampoline at 0x24a90");
        }
    }
    return true;
}

// =========================================================== exceptions
static LONG CALLBACK VectoredHandler(EXCEPTION_POINTERS* ep)
{
    EXCEPTION_RECORD* r = ep->ExceptionRecord;
    CONTEXT* c = ep->ContextRecord;
    DWORD code = r->ExceptionCode;
    if (code == 0x406D1388 /* thread name */ || code == DBG_PRINTEXCEPTION_C || code == 0x4001000A ||
        code == 0xE06D7363 /* C++ throw (handled inside graphics drivers) */) return EXCEPTION_CONTINUE_SEARCH;
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        uint32_t addr = (uint32_t)r->ExceptionInformation[1];
        if (addr != 0xFE80200C) TestCount("exception: access violation");   // APU counter reads are emulated
        const char* kind = r->ExceptionInformation[0] == 1 ? "write" : r->ExceptionInformation[0] == 8 ? "exec" : "read";
        if (addr >= 0xFD000000 && addr < 0xFE000000) {
            Log("*** GPU (NV2A) register %s at %08x from EIP %08lx  eax=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx",
                kind, addr, c->Eip, c->Eax, c->Ecx, c->Edx, c->Esi, c->Edi);
            FatalStop("reached Xbox GPU hardware access (end of stage 1)");
        }
        // APU sample counter (DirectSoundGetSampleTime, inlined into XACT/DSOUND): 48 kHz since boot.
        if (addr == 0xFE80200C && r->ExceptionInformation[0] == 0) {
            static LARGE_INTEGER freq, start;
            if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&start); }
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            DWORD samples = (DWORD)((now.QuadPart - start.QuadPart) * 48000 / freq.QuadPart);
            const uint8_t* ip = (const uint8_t*)(uintptr_t)c->Eip;
            if (ip[0] == 0xA1) { c->Eax = samples; c->Eip += 5; return EXCEPTION_CONTINUE_EXECUTION; }   // mov eax, [moffs32]
            if (ip[0] == 0x8B && (ip[1] & 0xC7) == 0x05) {                                              // mov r32, [disp32]
                DWORD* regs[8] = { &c->Eax, &c->Ecx, &c->Edx, &c->Ebx, &c->Esp, &c->Ebp, &c->Esi, &c->Edi };
                *regs[(ip[1] >> 3) & 7] = samples; c->Eip += 6; return EXCEPTION_CONTINUE_EXECUTION;
            }
        }
        if (addr >= 0xFE000000) {
            Log("*** Xbox hardware register %s at %08x from EIP %08lx", kind, addr, c->Eip);
            FatalStop("reached Xbox hardware access");
        }
        Log("*** access violation (%s %08x) at EIP %08lx  eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx ebp=%08lx esp=%08lx",
            kind, addr, c->Eip, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
        if (c->Eip < XBE_BASE || c->Eip >= XBE_RESERVE_END) {
            char where[400]; DescribeHostAddress(c->Eip, where, sizeof where);
            Log("    in host code: %s", where);
        }
        LogGuestCallers(c->Ebp, "   ");
        LogStackScan(c->Esp, "   ");
        if (MemReadable((void*)(uintptr_t)(c->Esp - 16), 64)) {
            const uint32_t* s = (const uint32_t*)(uintptr_t)(c->Esp - 16);
            Log("    stack [esp-10]: %08x %08x %08x %08x | %08x %08x %08x %08x %08x %08x %08x %08x",
                s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8], s[9], s[10], s[11]);
        }
        // TOPSPIN_DUMP_AT_AV=3054a4,3054a4*  -> dump 8 dwords at each address ('*' = dereference first)
        if (const char* spec = getenv("TOPSPIN_DUMP_AT_AV")) {
            const char* q = spec;
            while (*q) {
                char* end; uint32_t a = strtoul(q, &end, 16);
                if (end == q) break;
                int derefs = 0;
                while (*end == '*') { derefs++; end++; }
                for (int k = 0; k < derefs && MemReadable((void*)(uintptr_t)a, 4); k++) a = *(uint32_t*)(uintptr_t)a;
                if (MemReadable((void*)(uintptr_t)a, 32)) {
                    const uint32_t* d = (const uint32_t*)(uintptr_t)a;
                    Log("    dump %08x: %08x %08x %08x %08x %08x %08x %08x %08x", a, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
                } else Log("    dump %08x: unreadable", a);
                q = *end == ',' ? end + 1 : end;
            }
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (code == EXCEPTION_PRIV_INSTRUCTION || code == EXCEPTION_ILLEGAL_INSTRUCTION) {
        uint8_t* ip = (uint8_t*)(uintptr_t)c->Eip;
        // Cache-control / interrupt-flag instructions used by the XDK (e.g. WBINVD before handing
        // memory to the GPU) have no meaning in a user-mode process: turn them into NOPs in place,
        // so the trap happens only once per site.
        int len = 0;
        const char* what = nullptr;
        if (ip[0] == 0x0F && ip[1] == 0x09) { len = 2; what = "wbinvd"; }
        else if (ip[0] == 0x0F && ip[1] == 0x08) { len = 2; what = "invd"; }
        else if (ip[0] == 0xFA) { len = 1; what = "cli"; }
        else if (ip[0] == 0xFB) { len = 1; what = "sti"; }
        if (len) {
            DWORD old;
            VirtualProtect(ip, len, PAGE_EXECUTE_READWRITE, &old);
            memset(ip, 0x90, len);
            VirtualProtect(ip, len, old, &old);
            FlushInstructionCache(GetCurrentProcess(), ip, len);
            Log("%s at EIP %08lx -> patched to nop", what, c->Eip);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        Log("*** %s at EIP %08lx bytes %02x %02x %02x %02x", code == EXCEPTION_PRIV_INSTRUCTION ? "privileged instruction" : "illegal instruction",
            c->Eip, ip[0], ip[1], ip[2], ip[3]);
        FatalStop("unsupported instruction");
    }
    Log("*** exception %08lx at EIP %08lx", code, c->Eip);
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* ep)
{
    Log("*** UNHANDLED exception %08lx at EIP %08lx", ep->ExceptionRecord->ExceptionCode, ep->ContextRecord->Eip);
    FatalStop("unhandled exception");
    return EXCEPTION_EXECUTE_HANDLER;
}

// =========================================================== guest thread start
static void CallGuest2(void* fn, void* a, void* b)
{
    __asm {
        mov esi, esp
        push b
        push a
        call fn
        mov esp, esi
    }
}

static DWORD WINAPI GuestThreadProc(LPVOID p)
{
    XThread* t = (XThread*)p;
    XThreadBind(t);
    Log("guest thread %s started (start %p ctx %p sys %p)", t->name, t->startRoutine, t->startContext, t->systemRoutine);
    if (t->systemRoutine) CallGuest2(t->systemRoutine, t->startRoutine, t->startContext);
    else CallGuest2(t->startRoutine, t->startContext, nullptr);
    Log("guest thread %s returned", t->name);
    return 0;
}

HANDLE StartGuestThread(XThread* t, uint32_t stack, bool suspended)
{
    if (stack < 0x40000) stack = 0x40000;
    // t->handle is our private handle (guests close theirs right away); the guest gets a duplicate.
    t->handle = CreateThread(nullptr, stack, GuestThreadProc, t, CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, &t->tid);
    if (!t->handle) { Log("CreateThread for guest thread %s failed: %lu", t->name, GetLastError()); return nullptr; }
    HANDLE guest = nullptr;
    DuplicateHandle(GetCurrentProcess(), t->handle, GetCurrentProcess(), &guest, 0, FALSE, DUPLICATE_SAME_ACCESS);
    XThreadRegister(t);
    if (!suspended) ResumeThread(t->handle);
    return guest;
}

// =========================================================== entry
static std::string DirOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? "." : p.substr(0, s); }
static bool DirExists(const std::string& p) { DWORD a = GetFileAttributesA(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }

static std::string g_launchFile;
// Starts this same executable on another XBE (keeping --game/--timeout) and ends the current process.
void RelaunchWithXbe(const std::string& xbe, const std::string& launchFile)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring cmd = L"\"" + std::wstring(argv[0]) + L"\"";
    for (int i = 1; i < argc; i++) {
        std::wstring s = argv[i];
        if ((s == L"--xbe" || s == L"--launchdata") && i + 1 < argc) { i++; continue; }
        cmd += L" \"" + s + L"\"";
    }
    LocalFree(argv);
    wchar_t w[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, xbe.c_str(), -1, w, MAX_PATH);
    cmd += L" --xbe \"" + std::wstring(w) + L"\"";
    if (!launchFile.empty()) {
        MultiByteToWideChar(CP_ACP, 0, launchFile.c_str(), -1, w, MAX_PATH);
        cmd += L" --launchdata \"" + std::wstring(w) + L"\"";
    }
    Log("relaunch: %ls", cmd.c_str());
    TestEvent("relaunch -> %s", xbe.c_str());
    TestEnd(("relaunch -> " + xbe).c_str());
    LogFlush();
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        ExitProcess(0);
    }
    Log("relaunch failed: %lu", GetLastError());
}

static void ParseArgs(std::string& xbeName, int& timeoutSec)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        char a[MAX_PATH];
        WideCharToMultiByte(CP_ACP, 0, argv[i], -1, a, sizeof a, nullptr, nullptr);
        std::string s = a;
        if (s == "--xbe" && i + 1 < argc) { WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, a, sizeof a, nullptr, nullptr); xbeName = a; }
        else if (s == "--game" && i + 1 < argc) { WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, a, sizeof a, nullptr, nullptr); g_gameDir = a; }
        else if (s == "--timeout" && i + 1 < argc) { WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, a, sizeof a, nullptr, nullptr); timeoutSec = atoi(a); }
        else if (s == "--windowed") { _putenv("TOPSPIN_WINDOWED=1"); SetEnvironmentVariableA("TOPSPIN_WINDOWED", "1"); }
        else if (s == "--launchdata" && i + 1 < argc) { WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, a, sizeof a, nullptr, nullptr); g_launchFile = a; }
    }
    LocalFree(argv);
}

typedef LONG (NTAPI *NtUnmapViewOfSectionFn)(HANDLE, PVOID);

// The Windows kernel reads the main image's PE header at its original base (0x10000) whenever a
// thread is created (default stack sizes). The XBE header must live at the same address, so we
// overlay a minimal PE header on the parts of the XBE header that are unused at run time:
// "MZ" over the magic and the NT headers inside the 256-byte RSA signature (0x04-0x103).
static void WritePeStub(uint8_t* b)
{
    b[0] = 'M'; b[1] = 'Z';
    *(uint32_t*)(b + 0x3C) = 0x40;                 // e_lfanew
    memset(b + 0x40, 0, 0x78);
    memcpy(b + 0x40, "PE\0\0", 4);
    *(uint16_t*)(b + 0x44) = 0x014C;               // Machine i386
    *(uint16_t*)(b + 0x46) = 0;                    // NumberOfSections
    *(uint16_t*)(b + 0x54) = 0xE0;                 // SizeOfOptionalHeader
    *(uint16_t*)(b + 0x56) = 0x0102;               // EXECUTABLE_IMAGE | 32BIT_MACHINE
    uint8_t* oh = b + 0x58;
    *(uint16_t*)(oh + 0x00) = 0x010B;              // PE32
    *(uint32_t*)(oh + 0x1C) = XBE_BASE;            // ImageBase
    *(uint32_t*)(oh + 0x20) = 0x1000;              // SectionAlignment
    *(uint32_t*)(oh + 0x24) = 0x200;               // FileAlignment
    *(uint16_t*)(oh + 0x28) = 4;                   // OS version
    *(uint16_t*)(oh + 0x30) = 4;                   // subsystem version
    *(uint32_t*)(oh + 0x38) = XBE_RESERVE_END - XBE_BASE;   // SizeOfImage
    *(uint32_t*)(oh + 0x3C) = 0x1000;              // SizeOfHeaders
    *(uint16_t*)(oh + 0x44) = 3;                   // CONSOLE
    *(uint32_t*)(oh + 0x48) = 0x100000;            // SizeOfStackReserve
    *(uint32_t*)(oh + 0x4C) = 0x10000;             // SizeOfStackCommit
    *(uint32_t*)(oh + 0x50) = 0x100000;            // SizeOfHeapReserve
    *(uint32_t*)(oh + 0x54) = 0x1000;              // SizeOfHeapCommit
    *(uint32_t*)(oh + 0x5C) = 0;                   // NumberOfRvaAndSizes: no data directories
}

static DWORD WINAPI NopThread(LPVOID) { return 0; }
static DWORD g_probe[3];
static void ProbeThread(int i)
{
    HANDLE h = CreateThread(nullptr, 0x40000, NopThread, nullptr, 0, nullptr);
    g_probe[i] = h ? 0 : GetLastError();
    if (h) { WaitForSingleObject(h, INFINITE); CloseHandle(h); }
}

#pragma comment(linker, "/EXPORT:CoreMain=_CoreMain@0")
extern "C" void WINAPI CoreMain()
{
    // 1. Take over the Xbox address range held by the launcher image.
    NtUnmapViewOfSectionFn unmap = (NtUnmapViewOfSectionFn)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtUnmapViewOfSection");
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    ProbeThread(0);
    LONG st = unmap(GetCurrentProcess(), (PVOID)(uintptr_t)XBE_BASE);
    void* img = VirtualAlloc((void*)(uintptr_t)XBE_BASE, XBE_RESERVE_END - XBE_BASE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (img) WritePeStub((uint8_t*)img);
    ProbeThread(1);
    void* contig = VirtualAlloc((void*)(uintptr_t)CONTIG_BASE, CONTIG_SIZE, MEM_RESERVE, PAGE_EXECUTE_READWRITE);

    g_rootDir = DirOf(exe);
    std::string xbeName = "default.xbe";   // like the Xbox: intro videos (START skips them), then Menu
    int timeoutSec = 0;   // no watchdog unless --timeout is given (tests)
    ParseArgs(xbeName, timeoutSec);
    g_interactive = timeoutSec == 0 && !getenv("TOPSPIN_RUNDIR");
    TestInit(xbeName);    // run directory / instance number (no logging yet)
    LogInit(TestLogPath().c_str());
    TestStart();
    Log("TopSpin native runtime - stage 1");
    Log("unmap launcher: %08lx, image region %p, contiguous region %p", st, img, contig);
    if (img != (void*)(uintptr_t)XBE_BASE || contig != (void*)(uintptr_t)CONTIG_BASE) FatalStop("could not reserve Xbox memory map");

    if (g_gameDir.empty()) {
        for (const char* cand : { "\\game", "\\..\\game", "\\..\\..\\game" })
            if (DirExists(g_rootDir + cand)) { g_gameDir = g_rootDir + cand; break; }
    }
    if (g_gameDir.empty()) FatalStop("no se encontró la carpeta \"game\" con los archivos del disco (junto a TopSpin.exe, o usar --game <carpeta>)");
    if (GetFileAttributesA((g_gameDir + "\\default.xbe").c_str()) == INVALID_FILE_ATTRIBUTES)
        FatalStop("la carpeta \"game\" no contiene los archivos del disco de Top Spin (falta default.xbe)");
    char full[MAX_PATH];
    GetFullPathNameA(g_gameDir.c_str(), MAX_PATH, full, nullptr);
    g_gameDir = full;
    g_dataDir = g_rootDir + "\\xboxhdd";
    CreateDirectoryA(g_dataDir.c_str(), nullptr);
    Log("game dir: %s", g_gameDir.c_str());
    Log("hdd dir : %s", g_dataDir.c_str());

    // 2. TLS slots used by the patched fs: instructions (must be in TEB.TlsSlots).
    for (int s = 0; s < XS_COUNT; s++) {
        g_slotIndex[s] = TlsAlloc();
        if (g_slotIndex[s] >= 64) FatalStop("TLS slot index >= 64");
    }

    AddVectoredExceptionHandler(1, VectoredHandler);
    SetUnhandledExceptionFilter(UnhandledFilter);

    // 3. Load and fix up the XBE, wire the kernel.
    g_xbe.name = xbeName;
    if (!LoadXbe(g_gameDir + "\\" + xbeName)) FatalStop("XBE load failed");
    // Nadal mod (tools\nadal): the running rules are asked for with the 2nd name of the style entry, "Warren" for everybody.
    // Style 102 (entry "Chang", used only by Nadal) asks for its own instead.
    if ((strstr(xbeName.c_str(), "Game") || strstr(xbeName.c_str(), "game")) && GetFileAttributesA((g_rootDir + "/override/nadal_moves.txt").c_str()) != INVALID_FILE_ATTRIBUTES) {
        uint32_t* e = (uint32_t*)0x2FC9A8;   // {query table, style, running style, hand}
        if (e[1] == 0x231718 && e[2] == 0x2316A4 && !strcmp((const char*)0x231718, "Chang")) { e[2] = e[1]; Log("mod: Nadal's own running style"); }
        // Clay: 0xA8594 "mov esi,22EA58h" picks the clay table, whose queries ask for Style = Clay before the player's own style.
        // Nadal's entry (ecx) gets a copy of that table that asks for "Matt", a style of nobody that the exe knows (his sliding forehands with the lasso finish).
        static const uint8_t kMov[5] = { 0xBE, 0x58, 0xEA, 0x22, 0x00 };
        uint8_t* site = (uint8_t*)0xA8594;
        uint8_t* mem = memcmp(site, kMov, 5) ? nullptr : (uint8_t*)VirtualAlloc(nullptr, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (mem) {
            const uint32_t* src = (const uint32_t*)0x22EA58;   // {id, query} pairs, id 0x1B ends it
            uint32_t* tab = (uint32_t*)(mem + 0x40);
            char* str = (char*)mem + 0x240; char* lim = (char*)mem + 0x4000; bool ok = false;
            for (int i = 0; i < 32; i++) {
                tab[2 * i] = src[2 * i]; tab[2 * i + 1] = src[2 * i + 1];
                if (src[2 * i] == 0x1B) { ok = true; break; }
                const char* q = (const char*)src[2 * i + 1]; size_t n = strlen(q) + 1;
                if (str + n > lim) break;
                memcpy(str, q, n); tab[2 * i + 1] = (uint32_t)(uintptr_t)str;
                for (char* c = str; (c = strstr(c, "<Clay>")) != nullptr; c += 6) memcpy(c + 1, "Matt", 4);
                str += n;
            }
            if (ok) {
                uint8_t* s = mem;
                auto rel = [&](const void* to) { *(int32_t*)s = (int32_t)((const uint8_t*)to - (s + 4)); s += 4; };
                memcpy(s, kMov, 5); s += 5;                                            // mov esi,22EA58h
                *s++ = 0x81; *s++ = 0xF9; *(uint32_t*)s = 0x2FC9A8; s += 4;            // cmp ecx,2FC9A8h
                *s++ = 0x75; *s++ = 0x05; *s++ = 0xBE; *(uint32_t*)s = (uint32_t)(uintptr_t)tab; s += 4;   // jne +5; mov esi,tab
                *s++ = 0xE9; rel(site + 5);                                            // jmp back
                DWORD prot; VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &prot);
                site[0] = 0xE9; *(int32_t*)(site + 1) = (int32_t)(mem - (site + 5));
                VirtualProtect(site, 5, prot, &prot); FlushInstructionCache(GetCurrentProcess(), site, 5);
                Log("mod: Nadal's own clay strokes");
            }
        }
    }
    if (strstr(xbeName.c_str(), "Game") || strstr(xbeName.c_str(), "game")) { DjokovicInstall(); FedererInstall(); }   // tools\djokovic, tools\federer
    ProbeThread(2);
    Log("thread probes: before unmap %lu, after unmap %lu, after XBE load %lu", g_probe[0], g_probe[1], g_probe[2]);
    KernelInit();
    if (!g_launchFile.empty()) {

        uint8_t page[0x1000] = {};
        if (FILE* f = fopen(g_launchFile.c_str(), "rb")) { fread(page, 1, sizeof page, f); fclose(f); KernelSetLaunchData(page); }
    }
    FilesInit();
    KernelPatchThunks(g_xbe.thunk);
    HooksInstall();
    KernelStartTickThread();

    // 4. Run the title's entry point on a guest thread.
    // XAPI sizes thread TLS as round4(raw + zerofill) + 12 (0x114 for Top Spin); use the same here.
    XThread* mainT = XThreadCreateCtx(((g_xbe.tlsSize + 3) & ~3u) + 12, "main");
    mainT->startRoutine = (void*)(uintptr_t)g_xbe.entry;
    HANDLE h = StartGuestThread(mainT, 0x100000, false);
    if (h) CloseHandle(h);
    Log("title started; watchdog %d s", timeoutSec);

    // The XBE entry thread normally returns after starting the title's main thread, so wait until
    // every guest thread is gone (or the watchdog fires).
    DWORD deadline = timeoutSec > 0 ? GetTickCount() + timeoutSec * 1000 : 0;
    for (;;) {
        Sleep(250);
        int alive = 0;
        {
            std::lock_guard<std::mutex> g(g_threadLock);
            for (XThread* t : g_threads) if (t->handle && WaitForSingleObject(t->handle, 0) == WAIT_TIMEOUT) alive++;
        }
        if (!alive) FatalStop("all guest threads exited");
        TestTick();
        static DWORD lastSample = GetTickCount();
        // periodic thread sampling: diagnostics only (TOPSPIN_SAMPLE_SEC=N), it suspends the game's threads
        static DWORD sampleSec = getenv("TOPSPIN_SAMPLE_SEC") ? atoi(getenv("TOPSPIN_SAMPLE_SEC")) : 0;
        if (sampleSec && GetTickCount() - lastSample > sampleSec * 1000) { lastSample = GetTickCount(); XThreadDumpAll("periodic sample"); }
        if (deadline && (int)(GetTickCount() - deadline) > 0) FatalStop("watchdog timeout (title still running)");
    }
}

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
