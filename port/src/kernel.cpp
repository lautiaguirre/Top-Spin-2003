// xboxkrnl.exe replacement: the exports Top Spin imports, implemented on Win32.
#include "core.h"
#include <deque>
#include <stdio.h>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <map>

#pragma comment(lib, "winmm.lib")

HANDLE StartGuestThread(XThread* t, uint32_t stack, bool suspended);

// ============================================================== kernel data exports
static volatile ULONG k_KeTickCount;
static void*  k_LaunchDataPage;
static struct { ULONG Flags; UCHAR GpuRevision, McpRevision, Unknown3, Unknown4; } k_XboxHardwareInfo = { 0, 0xD4, 0xB1, 0, 0 };
static USHORT k_XboxKrnlVersion[4] = { 1, 0, 5838, 1 };
static UCHAR  k_XboxHDKey[16], k_XboxSignatureKey[16], k_XboxLANKey[16], k_XboxAlternateSignatureKeys[16][16], k_XePublicKeyData[284];
static char   k_ImageFileNameBuf[MAX_PATH];
static XANSI_STRING k_XeImageFileName;
static uint8_t k_PsThreadObjectType[64], k_ExEventObjectType[64], k_IoFileObjectType[64], k_IdexChannelObject[256];
static ULONG  k_HalBootSMCVideoMode = 0;
static ULONG  k_HalDiskCachePartitionCount = 3;
static char   k_DiskModel[] = "TOPSPIN-NATIVE-HDD", k_DiskSerial[] = "0000000001";
static XANSI_STRING k_HalDiskModelNumber = { sizeof k_DiskModel - 1, sizeof k_DiskModel, k_DiskModel };
static XANSI_STRING k_HalDiskSerialNumber = { sizeof k_DiskSerial - 1, sizeof k_DiskSerial, k_DiskSerial };

// ============================================================== helpers
uint32_t TimeoutToMs(const LARGE_INTEGER* t)
{
    if (!t) return INFINITE;
    LONGLONG v = t->QuadPart;
    if (v == 0) return 0;
    if (v < 0) { LONGLONG ms = (-v + 9999) / 10000; return ms > 0x7FFFFFFF ? INFINITE : (uint32_t)ms; }
    FILETIME now; GetSystemTimeAsFileTime(&now);
    LONGLONG n = ((LONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
    return v <= n ? 0 : (uint32_t)((v - n) / 10000);
}

static XNTSTATUS WaitResult(DWORD r)
{
    if (r == WAIT_FAILED) return X_STATUS_INVALID_HANDLE;
    return (XNTSTATUS)r;   // WAIT_OBJECT_0+n, WAIT_ABANDONED, WAIT_IO_COMPLETION(=STATUS_USER_APC), WAIT_TIMEOUT match NTSTATUS values
}

// ---- contiguous memory allocator (0x80000000 window)
static std::mutex g_contigLock;
static std::map<uint32_t, uint32_t> g_contigBlocks;   // offset -> size
static uint32_t g_contigTop = CONTIG_SIZE - 0x10000;  // top 64K reserved for GPU instance memory

void* ContigAlloc(uint32_t size, uint32_t align)
{
    if (align < 0x1000) align = 0x1000;
    size = (size + 0xFFF) & ~0xFFFu;
    std::lock_guard<std::mutex> g(g_contigLock);
    uint32_t cur = 0x00100000;   // keep the first MB free (Xbox kernel area)
    for (auto& b : g_contigBlocks) {
        uint32_t start = (cur + align - 1) & ~(align - 1);
        if (start + size <= b.first) { cur = start; goto found; }
        cur = b.first + b.second;
    }
    cur = (cur + align - 1) & ~(align - 1);
    if (cur + size > g_contigTop) return nullptr;
found:
    g_contigBlocks[cur] = size;
    void* p = VirtualAlloc((void*)(uintptr_t)(CONTIG_BASE + cur), size, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (p) memset(p, 0, size);
    return p;
}

// Logs how the 64 MB contiguous window is used (diagnostics when it runs out).
void ContigReport(const char* why)
{
    std::lock_guard<std::mutex> g(g_contigLock);
    uint64_t used = 0; uint32_t big = 0, maxFree = 0, prev = 0x00100000;
    std::map<uint32_t, uint32_t> bySize;
    for (auto& b : g_contigBlocks) {
        used += b.second; if (b.second >= 0x100000) big++;
        if (b.first > prev && b.first - prev > maxFree) maxFree = b.first - prev;
        prev = b.first + b.second;
        uint32_t bucket = 1; while (bucket < b.second) bucket <<= 1; bySize[bucket] += b.second;
    }
    Log("contig (%s): %u blocks, %.1f MB used, %u blocks >= 1 MB, largest gap %.1f MB, top %.1f MB", why,
        (unsigned)g_contigBlocks.size(), used / 1048576.0, big, maxFree / 1048576.0, prev / 1048576.0);
    std::string s; char b[48];
    for (auto& kv : bySize) { sprintf(b, " <=%uK:%.1fMB", kv.first >> 10, kv.second / 1048576.0); s += b; }
    Log("contig   by size:%s", s.c_str());
}

bool ContigFree(void* p)
{
    uint32_t off = (uint32_t)(uintptr_t)p - CONTIG_BASE;
    std::lock_guard<std::mutex> g(g_contigLock);
    auto it = g_contigBlocks.find(off);
    if (it == g_contigBlocks.end()) return false;
    MemInvalidate();
    VirtualFree(p, it->second, MEM_DECOMMIT);
    g_contigBlocks.erase(it);
    return true;
}

uint32_t ContigSize(void* p)
{
    uint32_t off = (uint32_t)(uintptr_t)p - CONTIG_BASE;
    std::lock_guard<std::mutex> g(g_contigLock);
    auto it = g_contigBlocks.find(off);
    return it == g_contigBlocks.end() ? 0 : it->second;
}

static bool InContig(const void* p) { uint32_t a = (uint32_t)(uintptr_t)p; return a >= CONTIG_BASE && a < CONTIG_BASE + CONTIG_SIZE; }

// ---- kernel dispatcher objects living in guest memory (KEVENT etc.)
static std::mutex g_dispLock;
static std::unordered_map<void*, HANDLE> g_dispEvents;

static HANDLE DispatcherEvent(void* obj)
{
    std::lock_guard<std::mutex> g(g_dispLock);
    auto it = g_dispEvents.find(obj);
    if (it != g_dispEvents.end()) return it->second;
    XDISPATCHER_HEADER* h = (XDISPATCHER_HEADER*)obj;
    HANDLE e = CreateEventA(nullptr, h->Type == 0 /* NotificationEvent */ || h->Type == 8 /* NotificationTimer */, h->SignalState != 0, nullptr);
    g_dispEvents[obj] = e;
    return e;
}

// ---- critical sections (Xbox RTL_CRITICAL_SECTION is 28 bytes, different layout)
static SRWLOCK g_csLock = SRWLOCK_INIT;
static std::unordered_map<void*, CRITICAL_SECTION*> g_cs;

static CRITICAL_SECTION* HostCS(void* x)
{
    AcquireSRWLockShared(&g_csLock);
    auto it = g_cs.find(x);
    CRITICAL_SECTION* c = it == g_cs.end() ? nullptr : it->second;
    ReleaseSRWLockShared(&g_csLock);
    if (c) return c;
    AcquireSRWLockExclusive(&g_csLock);
    auto it2 = g_cs.find(x);
    if (it2 != g_cs.end()) c = it2->second;
    else { c = new CRITICAL_SECTION; InitializeCriticalSectionAndSpinCount(c, 1000); g_cs[x] = c; }
    ReleaseSRWLockExclusive(&g_csLock);
    return c;
}

// ---- pseudo handles for symbolic link objects
struct SymLink { std::string name, target; };
static std::mutex g_linkLock;
static std::vector<SymLink> g_links;
const uintptr_t LINK_HANDLE_BASE = 0x7F000000;

std::string LinkTarget(const std::string& drive)   // drive like "D:"
{
    std::lock_guard<std::mutex> g(g_linkLock);
    for (auto& l : g_links) if (_stricmp(l.name.c_str(), drive.c_str()) == 0) return l.target;
    return "";
}

static std::string AnsiStr(const XANSI_STRING* s) { return s && s->Buffer ? std::string(s->Buffer, s->Length) : std::string(); }

static std::string NormalizeLinkName(std::string n)
{
    if (n.compare(0, 4, "\\??\\") == 0) n = n.substr(4);
    return n;
}

// ============================================================== Av / Hal
static void* __stdcall AvGetSavedDataAddress() { return nullptr; }
static void  __stdcall AvSendTVEncoderOption(void* reg, ULONG option, ULONG param, ULONG* result)
{
    Log("AvSendTVEncoderOption(opt %lu, param %lx)", option, param);
    if (result) *result = (option == 6 /* AV_QUERY_AV_CAPABILITIES */) ? 0x00400101 /* 60Hz | NTSC-M | standard pack */ : 0;
}
static ULONG __stdcall AvSetDisplayMode(void* reg, ULONG step, ULONG mode, ULONG format, ULONG pitch, ULONG fb)
{
    Log("AvSetDisplayMode(step %lu mode %lx fmt %lx pitch %lu fb %08lx)", step, mode, format, pitch, fb);
    return 0;
}
static void  __stdcall AvSetSavedDataAddress(void* a) {}

static ULONG __stdcall HalGetInterruptVector(ULONG level, UCHAR* irql) { if (irql) *irql = (UCHAR)(0x1B - level); return 0x30 + level; }
static void  __stdcall HalReadWritePCISpace(ULONG bus, ULONG slot, ULONG reg, void* buf, ULONG len, BOOLEAN write)
{
    Log("HalReadWritePCISpace(bus %lu slot %lu reg %lx len %lu %s)", bus, slot, reg, len, write ? "write" : "read");
    if (!write) memset(buf, 0, len);
}
static void  __stdcall HalRegisterShutdownNotification(void* reg, BOOLEAN on) {}
// XLaunchNewImage = LaunchDataPage (LAUNCH_DATA_HEADER: type, titleId, szLaunchPath[520], flags; data at +0x400)
// + HalReturnToFirmware(ReturnFirmwareQuickReboot). We start a fresh process on the requested XBE and hand it the
// page through a file (--launchdata), like the Xbox keeps that page across the reboot.
void RelaunchWithXbe(const std::string& xbe, const std::string& launchFile);
static void  __stdcall HalReturnToFirmware(ULONG routine)
{
    Log("HalReturnToFirmware(%lu)", routine);
    if (routine == 2 && k_LaunchDataPage) {
        uint8_t* p = (uint8_t*)k_LaunchDataPage;
        std::string path((const char*)(p + 8), strnlen((const char*)(p + 8), 520));
        Log("  launch data: type %u title %08x path '%s'", *(uint32_t*)p, *(uint32_t*)(p + 4), path.c_str());
        size_t cut = path.find_last_of(";\\");
        std::string xbe = cut == std::string::npos ? path : path.substr(cut + 1);
        if (xbe.empty()) xbe = "default.xbe";
        std::string file = g_rootDir + "\\launchdata.bin";
        if (FILE* f = fopen(file.c_str(), "wb")) { fwrite(p, 1, 0x1000, f); fclose(f); }
        RelaunchWithXbe(xbe, file);
    }
    if (routine == 2) RelaunchWithXbe("default.xbe", "");   // back to the title's first XBE
    Log("title asked to return to the dashboard: exiting");
    TestEvent("FAIL title returned to the dashboard (routine %lu)", routine);
    TestEnd("dashboard");
    LogFlush();
    ExitProcess(0);
}
void KernelSetLaunchData(const uint8_t* page)
{
    void* p = ContigAlloc(0x1000, 0x1000);
    if (!p) return;
    memcpy(p, page, 0x1000);
    k_LaunchDataPage = p;
    extern bool g_relaunched; g_relaunched = true;
    Log("launch data page restored at %p: type %u path '%s'", p, *(uint32_t*)p, (char*)p + 8);
}
static BOOLEAN __stdcall HalIsResetOrShutdownPending() { return FALSE; }
static void  __stdcall HalInitiateShutdown() { FatalStop("HalInitiateShutdown"); }

// ============================================================== Dbg / Ex
static ULONG __cdecl DbgPrint(const char* fmt, ...)
{
    char buf[1024];
    va_list ap; va_start(ap, fmt);
    _vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    buf[sizeof buf - 1] = 0;
    size_t n = strlen(buf); while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    Log("[DbgPrint] %s", buf);
    return 0;
}

static void* __stdcall ExAllocatePoolWithTag(ULONG size, ULONG tag) { return HeapAlloc(GetProcessHeap(), 0, size ? size : 1); }
static void  __stdcall ExFreePool(void* p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
static ULONG __stdcall ExQueryPoolBlockSize(void* p) { return (ULONG)HeapSize(GetProcessHeap(), 0, p); }

static XNTSTATUS __stdcall ExQueryNonVolatileSetting(ULONG index, ULONG* type, void* value, ULONG len, ULONG* resultLen)
{
    ULONG v = 0, t = 4 /* REG_DWORD */, size = 4;
    switch (index) {
    case 0x7:   v = 1; break;            // XC_LANGUAGE: English
    case 0x8:   v = 0; break;            // XC_VIDEO flags (no widescreen/HD yet)
    case 0x9:   v = 0; break;            // XC_AUDIO: stereo
    case 0xA:   v = 0; break;            // parental control games
    case 0xC:   v = 0; break;            // parental control movies
    case 0x11:  v = 0; break;            // misc flags
    case 0x12:  v = 1; break;            // DVD region
    case 0x103: v = 0x00400100; break;   // AV region NTSC-M 60Hz
    case 0x104: v = 1; break;            // game region North America
    case 0x0:   v = 0; break;            // timezone bias
    default:
        Log("ExQueryNonVolatileSetting(%lx) -> zero", index);
        size = len;
        if (value) memset(value, 0, len);
        if (type) *type = 3;
        if (resultLen) *resultLen = len;
        return X_STATUS_SUCCESS;
    }
    if (type) *type = t;
    if (value && len >= 4) *(ULONG*)value = v;
    if (resultLen) *resultLen = size;
    return X_STATUS_SUCCESS;
}

// ============================================================== Io
static XNTSTATUS __stdcall IoCreateDevice(void* drv, ULONG extSize, XANSI_STRING* name, ULONG type, BOOLEAN excl, void** dev)
{
    Log("IoCreateDevice(%s, type %lu)", AnsiStr(name).c_str(), type);
    return X_STATUS_INSUFFICIENT_RESOURCES;
}
static XNTSTATUS __stdcall IoCreateSymbolicLink(XANSI_STRING* link, XANSI_STRING* device)
{
    std::string l = NormalizeLinkName(AnsiStr(link)), d = AnsiStr(device);
    Log("IoCreateSymbolicLink(%s -> %s)", l.c_str(), d.c_str());
    std::lock_guard<std::mutex> g(g_linkLock);
    for (auto& e : g_links) if (_stricmp(e.name.c_str(), l.c_str()) == 0) { e.target = d; return X_STATUS_SUCCESS; }
    g_links.push_back({ l, d });
    return X_STATUS_SUCCESS;
}
static XNTSTATUS __stdcall IoDeleteSymbolicLink(XANSI_STRING* link)
{
    std::string l = NormalizeLinkName(AnsiStr(link));
    Log("IoDeleteSymbolicLink(%s)", l.c_str());
    std::lock_guard<std::mutex> g(g_linkLock);
    for (size_t i = 0; i < g_links.size(); i++) if (_stricmp(g_links[i].name.c_str(), l.c_str()) == 0) { g_links.erase(g_links.begin() + i); break; }
    return X_STATUS_SUCCESS;
}
static XNTSTATUS __stdcall IoDismountVolumeByName(XANSI_STRING* name) { Log("IoDismountVolumeByName(%s)", AnsiStr(name).c_str()); return X_STATUS_SUCCESS; }

// ============================================================== Ke
static void __stdcall KeBugCheck(ULONG code) { char b[64]; sprintf(b, "KeBugCheck(%08lx)", code); FatalStop(b); }
static BOOLEAN __stdcall KeConnectInterrupt(void* intr) { Log("KeConnectInterrupt(%p)", intr); return TRUE; }
static XNTSTATUS __stdcall KeDelayExecutionThread(CHAR mode, BOOLEAN alertable, LARGE_INTEGER* interval)
{
    DWORD r = SleepEx(TimeoutToMs(interval), alertable);
    return r == WAIT_IO_COMPLETION ? 0xC0 : X_STATUS_SUCCESS;
}
static BOOLEAN __stdcall KeDisconnectInterrupt(void* intr) { return TRUE; }
static void __stdcall KeInitializeDpc(void* dpc, void* routine, void* ctx)
{
    uint8_t* d = (uint8_t*)dpc;
    memset(d, 0, 0x1C);
    *(USHORT*)d = 0x13;                    // DpcObject
    *(void**)(d + 0x0C) = routine;         // DeferredRoutine
    *(void**)(d + 0x10) = ctx;             // DeferredContext
}
static void __stdcall KeInitializeInterrupt(void* intr, void* isr, void* ctx, ULONG vector, UCHAR irql, ULONG mode, BOOLEAN share)
{
    Log("KeInitializeInterrupt(vector %lx, isr %p)", vector, isr);
    memset(intr, 0, 0x70);
}
static void __stdcall KeInitializeTimerEx(void* timer, ULONG type) { memset(timer, 0, 0x28); ((uint8_t*)timer)[0] = (UCHAR)(8 + type); }
static unsigned __int64 __stdcall KeQueryPerformanceCounter() { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; }
static unsigned __int64 __stdcall KeQueryPerformanceFrequency() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }
static void __stdcall KeQuerySystemTime(LARGE_INTEGER* t) { GetSystemTimeAsFileTime((FILETIME*)t); }

static UCHAR CurIrql() { return (UCHAR)(uintptr_t)TlsGetValue(g_slotIndex[XS_IRQL]); }
static void  SetIrql(UCHAR v) { TlsSetValue(g_slotIndex[XS_IRQL], (void*)(uintptr_t)v); }
// ---- IRQL, DPCs and timers
// On the (single CPU) Xbox a thread at IRQL >= DISPATCH_LEVEL cannot be interrupted by a DPC: libraries such as XACT
// protect their state from their own timer DPC just by raising the IRQL. Here DPCs run on a host thread, so raising
// to DISPATCH_LEVEL takes a global (recursive) lock that the DPC thread also holds while it runs a DPC.
static CRITICAL_SECTION g_dpcLock;
static bool g_dpcInit = [] { InitializeCriticalSectionAndSpinCount(&g_dpcLock, 4000); return true; }();
static UCHAR __stdcall KeRaiseIrqlToDpcLevel() { UCHAR o = CurIrql(); if (o < 2) EnterCriticalSection(&g_dpcLock); SetIrql(2); return o; }
static UCHAR __fastcall KfRaiseIrql(UCHAR n) { UCHAR o = CurIrql(); if (o < 2 && n >= 2) EnterCriticalSection(&g_dpcLock); SetIrql(n); return o; }
static void  __fastcall KfLowerIrql(UCHAR n) { UCHAR o = CurIrql(); SetIrql(n); if (o >= 2 && n < 2) LeaveCriticalSection(&g_dpcLock); }

// KDPC: Type(2) Inserted(1) pad(1) DpcListEntry(8) DeferredRoutine +0x0C, DeferredContext +0x10, SystemArgument1/2 +0x14/+0x18
// KTIMER: Header(0x10) DueTime +0x10 TimerListEntry +0x18 Dpc +0x20 Period +0x24
struct XTimer { void* timer; double due; LONG periodMs; void* dpc; };
static std::mutex g_timerLock;
static std::vector<XTimer> g_timers;
static std::deque<void*> g_dpcQueue;
static HANDLE g_dpcWake;
static double HostSeconds() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart / f.QuadPart; }

static void RunDpc(void* dpc)   // DPC thread, g_dpcLock held, IRQL 2
{
    uint8_t* d = (uint8_t*)dpc;
    void* routine = *(void**)(d + 0x0C);
    if (routine) ((void(__stdcall*)(void*, void*, void*, void*))routine)(dpc, *(void**)(d + 0x10), *(void**)(d + 0x14), *(void**)(d + 0x18));
}
static DWORD WINAPI DpcThread(LPVOID)
{
    XThread* t = XThreadCreateCtx(g_xbe.tlsSize, "dpc");
    XThreadBind(t);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    timeBeginPeriod(1);
    for (;;) {
        std::vector<void*> run;
        DWORD waitMs = INFINITE;
        {
            std::lock_guard<std::mutex> g(g_timerLock);
            double now = HostSeconds();
            for (size_t i = 0; i < g_timers.size();) {
                XTimer& x = g_timers[i];
                if (x.due <= now) {
                    XDISPATCHER_HEADER* h = (XDISPATCHER_HEADER*)x.timer;
                    h->SignalState = 1;
                    SetEvent(DispatcherEvent(x.timer));
                    if (x.dpc) {
                        uint8_t* d = (uint8_t*)x.dpc;
                        LARGE_INTEGER st; GetSystemTimeAsFileTime((FILETIME*)&st);
                        *(DWORD*)(d + 0x14) = st.LowPart; *(DWORD*)(d + 0x18) = (DWORD)st.HighPart;
                        run.push_back(x.dpc);
                    }
                    if (x.periodMs > 0) { x.due = now + x.periodMs / 1000.0; i++; }
                    else { h->Inserted = 0; g_timers.erase(g_timers.begin() + i); }
                    continue;
                }
                DWORD ms = (DWORD)((x.due - now) * 1000.0);
                if (ms < waitMs) waitMs = ms;
                i++;
            }
            while (!g_dpcQueue.empty()) { void* d = g_dpcQueue.front(); g_dpcQueue.pop_front(); ((uint8_t*)d)[2] = 0; run.push_back(d); }
        }
        if (!run.empty()) {
            EnterCriticalSection(&g_dpcLock); SetIrql(2);
            for (void* d : run) RunDpc(d);
            SetIrql(0); LeaveCriticalSection(&g_dpcLock);
            continue;
        }
        WaitForSingleObject(g_dpcWake, waitMs);
    }
}
static void DpcStart()
{
    static std::once_flag once;
    std::call_once(once, [] { g_dpcWake = CreateEventA(nullptr, FALSE, FALSE, nullptr); CreateThread(nullptr, 0x40000, DpcThread, nullptr, 0, nullptr); });
}
static BOOLEAN __stdcall KeInsertQueueDpc(void* dpc, void* a1, void* a2)
{
    DpcStart();
    uint8_t* d = (uint8_t*)dpc;
    {
        std::lock_guard<std::mutex> g(g_timerLock);
        if (d[2]) return FALSE;
        d[2] = 1; *(void**)(d + 0x14) = a1; *(void**)(d + 0x18) = a2;
        g_dpcQueue.push_back(dpc);
    }
    SetEvent(g_dpcWake);
    return TRUE;
}
static BOOLEAN __stdcall KeRemoveQueueDpc(void* dpc)
{
    std::lock_guard<std::mutex> g(g_timerLock);
    uint8_t* d = (uint8_t*)dpc;
    if (!d[2]) return FALSE;
    for (auto it = g_dpcQueue.begin(); it != g_dpcQueue.end(); ++it) if (*it == dpc) { g_dpcQueue.erase(it); break; }
    d[2] = 0;
    return TRUE;
}
static BOOLEAN CancelTimerLocked(void* timer)
{
    for (size_t i = 0; i < g_timers.size(); i++)
        if (g_timers[i].timer == timer) { g_timers.erase(g_timers.begin() + i); ((XDISPATCHER_HEADER*)timer)->Inserted = 0; return TRUE; }
    return FALSE;
}
static BOOLEAN __stdcall KeCancelTimer(void* timer) { std::lock_guard<std::mutex> g(g_timerLock); return CancelTimerLocked(timer); }
static BOOLEAN __stdcall KeSetTimerEx(void* timer, LARGE_INTEGER due, LONG periodMs, void* dpc)
{
    DpcStart();
    double now = HostSeconds(), delay;
    if (due.QuadPart < 0) delay = -due.QuadPart / 1e7;                       // relative, 100 ns units
    else { LARGE_INTEGER st; GetSystemTimeAsFileTime((FILETIME*)&st); delay = (due.QuadPart - st.QuadPart) / 1e7; }   // absolute system time
    if (delay < 0) delay = 0;
    BOOLEAN was;
    {
        std::lock_guard<std::mutex> g(g_timerLock);
        was = CancelTimerLocked(timer);
        XDISPATCHER_HEADER* h = (XDISPATCHER_HEADER*)timer;
        h->SignalState = 0; h->Inserted = 1;
        ResetEvent(DispatcherEvent(timer));
        *(void**)((uint8_t*)timer + 0x20) = dpc; *(LONG*)((uint8_t*)timer + 0x24) = periodMs;
        g_timers.push_back({ timer, now + delay, periodMs, dpc });
    }
    SetEvent(g_dpcWake);
    return was;
}
static BOOLEAN __stdcall KeSetTimer(void* timer, LARGE_INTEGER due, void* dpc) { return KeSetTimerEx(timer, due, 0, dpc); }

static void __stdcall KeRestoreFloatingPointState(void* save) {}
static XNTSTATUS __stdcall KeSaveFloatingPointState(void* save) { return X_STATUS_SUCCESS; }

static LONG __stdcall KeSetBasePriorityThread(void* kthread, LONG increment)
{
    XThread* t = XThreadFromKThread(kthread);
    if (t && t->handle) {
        int prio = increment >= 15 ? THREAD_PRIORITY_TIME_CRITICAL : increment <= -15 ? THREAD_PRIORITY_IDLE :
                   increment > 2 ? THREAD_PRIORITY_HIGHEST : increment < -2 ? THREAD_PRIORITY_LOWEST : increment;
        SetThreadPriority(t->handle, prio);
    }
    return 0;
}
static LONG __stdcall KeSetEvent(void* ev, LONG incr, BOOLEAN wait)
{
    XDISPATCHER_HEADER* h = (XDISPATCHER_HEADER*)ev;
    LONG old = h->SignalState;
    h->SignalState = 1;
    SetEvent(DispatcherEvent(ev));
    return old;
}
static void __stdcall KeStallExecutionProcessor(ULONG us)
{
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    do { QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart < us);
}
static BOOLEAN __stdcall KeSynchronizeExecution(void* intr, BOOLEAN (__stdcall *routine)(void*), void* ctx) { return routine(ctx); }
static XNTSTATUS __stdcall KeWaitForSingleObject(void* obj, ULONG reason, CHAR mode, BOOLEAN alertable, LARGE_INTEGER* timeout)
{
    XDISPATCHER_HEADER* h = (XDISPATCHER_HEADER*)obj;
    if (h->Type > 1) Log("KeWaitForSingleObject on dispatcher type %u (treated as event)", h->Type);
    DWORD r = WaitForSingleObjectEx(DispatcherEvent(obj), TimeoutToMs(timeout), alertable);
    if (r == WAIT_OBJECT_0 && h->Type == 1) h->SignalState = 0;
    return WaitResult(r);
}

// ============================================================== Mm
static void* __stdcall MmAllocateContiguousMemory(ULONG size) { void* p = ContigAlloc(size, 0x1000); Log("MmAllocateContiguousMemory(%lx) -> %p", size, p); return p; }
static void* __stdcall MmAllocateContiguousMemoryEx(ULONG size, ULONG lo, ULONG hi, ULONG align, ULONG prot)
{
    void* p = ContigAlloc(size, align);
    Log("MmAllocateContiguousMemoryEx(%lx, align %lx, prot %lx) -> %p", size, align, prot, p);
    return p;
}
static void* __stdcall MmAllocateSystemMemory(ULONG size, ULONG prot) { return VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
static void* __stdcall MmClaimGpuInstanceMemory(ULONG size, ULONG* padding)
{
    if (padding) *padding = 0x10000;
    void* top = (void*)(uintptr_t)(CONTIG_BASE + CONTIG_SIZE - 0x10000);
    VirtualAlloc((uint8_t*)top - size, size + 0x10000, MEM_COMMIT, PAGE_READWRITE);
    Log("MmClaimGpuInstanceMemory(%lx) -> %p", size, top);
    return top;
}
static void  __stdcall MmFreeContiguousMemory(void* p) { if (!ContigFree(p)) Log("MmFreeContiguousMemory(%p): unknown block", p); }
static ULONG __stdcall MmFreeSystemMemory(void* p, ULONG size) { MemInvalidate(); VirtualFree(p, 0, MEM_RELEASE); return size; }
static ULONG __stdcall MmGetPhysicalAddress(void* p)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return InContig(p) ? a - CONTIG_BASE : (a & 0x03FFFFFF);
}
static void  __stdcall MmLockUnlockBufferPages(void* p, ULONG n, BOOLEAN unlock) {}
static void  __stdcall MmLockUnlockPhysicalPage(ULONG phys, BOOLEAN unlock) {}
static void  __stdcall MmPersistContiguousMemory(void* p, ULONG n, BOOLEAN persist) { Log("MmPersistContiguousMemory(%p, %lx, %d)", p, n, persist); }
static ULONG __stdcall MmQueryAddressProtect(void* p) { MEMORY_BASIC_INFORMATION m; return VirtualQuery(p, &m, sizeof m) ? m.Protect : 0; }
static ULONG __stdcall MmQueryAllocationSize(void* p)
{
    if (InContig(p)) return ContigSize(p);
    MEMORY_BASIC_INFORMATION m; return VirtualQuery(p, &m, sizeof m) ? (ULONG)m.RegionSize : 0;
}
static XNTSTATUS __stdcall MmQueryStatistics(ULONG* stats)
{
    if (!stats || stats[0] != 0x24) return X_STATUS_INVALID_PARAMETER;
    stats[1] = CONTIG_SIZE / 0x1000;  // TotalPhysicalPages
    stats[2] = 0x2000;                // AvailablePages (32 MB)
    for (int i = 3; i < 9; i++) stats[i] = 0;
    return X_STATUS_SUCCESS;
}
static void  __stdcall MmSetAddressProtect(void* p, ULONG n, ULONG prot) { MemInvalidate(); DWORD o; VirtualProtect(p, n, prot & 0xFF, &o); }

// ============================================================== Nt (memory / objects / sync)
// The Xbox kernel is NT-derived and its callers (the XAPI heap above all) rely on NT semantics:
// BaseAddress/RegionSize are written back rounded to page boundaries, MEM_DECOMMIT with size 0
// means "the whole region", etc. VirtualAlloc/VirtualFree do not write anything back, so the heap
// used to believe a commit started at the requested (unaligned) address with the requested size.
// Call the ntdll system services directly so the guest gets exactly the NT behaviour.
typedef LONG (NTAPI* NtAllocateVirtualMemoryFn)(HANDLE, PVOID*, ULONG_PTR, PSIZE_T, ULONG, ULONG);
typedef LONG (NTAPI* NtFreeVirtualMemoryFn)(HANDLE, PVOID*, PSIZE_T, ULONG);
static NtAllocateVirtualMemoryFn p_NtAllocateVirtualMemory;
static NtFreeVirtualMemoryFn     p_NtFreeVirtualMemory;
static bool g_traceVm = getenv("TOPSPIN_TRACE_VM") != nullptr;

static XNTSTATUS __stdcall NtAllocateVirtualMemory(void** base, ULONG zeroBits, SIZE_T* size, ULONG type, ULONG prot)
{
    // Xbox-only flags (MEM_NOZERO 0x800000, ...) are dropped; Windows rejects unknown bits.
    ULONG t = type & (MEM_COMMIT | MEM_RESERVE | MEM_TOP_DOWN | MEM_RESET);
    DWORD p = prot & 0xFF; if (!p) p = PAGE_READWRITE;
    void* inBase = *base; SIZE_T inSize = *size;
    LONG st = p_NtAllocateVirtualMemory(GetCurrentProcess(), base, zeroBits, size, t, p);
    if (st < 0)
        Log("NtAllocateVirtualMemory(base %p size %lx type %lx prot %lx) failed %08lx", inBase, (ULONG)inSize, type, prot, st);
    else if (g_traceVm)
        Log("NtAllocateVirtualMemory(%p, %lx, type %lx) -> %p, %lx", inBase, (ULONG)inSize, type, *base, (ULONG)*size);
    return st;
}
static XNTSTATUS __stdcall NtFreeVirtualMemory(void** base, SIZE_T* size, ULONG type)
{
    void* inBase = *base; SIZE_T inSize = *size;
    MemInvalidate();
    LONG st = p_NtFreeVirtualMemory(GetCurrentProcess(), base, size, type & (MEM_DECOMMIT | MEM_RELEASE));
    if (st < 0)
        Log("NtFreeVirtualMemory(base %p size %lx type %lx) failed %08lx", inBase, (ULONG)inSize, type, st);
    else if (g_traceVm)
        Log("NtFreeVirtualMemory(%p, %lx, type %lx) -> %p, %lx", inBase, (ULONG)inSize, type, *base, (ULONG)*size);
    return st;
}
static XNTSTATUS __stdcall NtQueryVirtualMemory(void* base, MEMORY_BASIC_INFORMATION* info)
{
    return VirtualQuery(base, info, sizeof *info) ? X_STATUS_SUCCESS : X_STATUS_INVALID_PARAMETER;
}

XNTSTATUS FileClose(HANDLE h, bool* wasFile);
static XNTSTATUS __stdcall NtClose(HANDLE h)
{
    if ((uintptr_t)h >= LINK_HANDLE_BASE && (uintptr_t)h < LINK_HANDLE_BASE + 0x1000) return X_STATUS_SUCCESS;
    bool wasFile = false;
    XNTSTATUS s = FileClose(h, &wasFile);
    if (wasFile) return s;
    return CloseHandle(h) ? X_STATUS_SUCCESS : X_STATUS_INVALID_HANDLE;
}

static std::string ObjName(XOBJECT_ATTRIBUTES* oa)
{
    if (!oa || !oa->ObjectName) return "";
    std::string n = AnsiStr(oa->ObjectName);
    for (char& c : n) if (c == '\\') c = '_';
    return n.empty() ? n : "TopSpinX_" + n;
}

static XNTSTATUS __stdcall NtCreateEvent(HANDLE* h, XOBJECT_ATTRIBUTES* oa, ULONG type, BOOLEAN init)
{
    std::string n = ObjName(oa);
    *h = CreateEventA(nullptr, type == 0, init, n.empty() ? nullptr : n.c_str());
    return *h ? X_STATUS_SUCCESS : X_STATUS_INSUFFICIENT_RESOURCES;
}
static XNTSTATUS __stdcall NtCreateMutant(HANDLE* h, XOBJECT_ATTRIBUTES* oa, BOOLEAN owner)
{
    std::string n = ObjName(oa);
    *h = CreateMutexA(nullptr, owner, n.empty() ? nullptr : n.c_str());
    return *h ? X_STATUS_SUCCESS : X_STATUS_INSUFFICIENT_RESOURCES;
}
static XNTSTATUS __stdcall NtCreateSemaphore(HANDLE* h, XOBJECT_ATTRIBUTES* oa, LONG init, LONG max)
{
    std::string n = ObjName(oa);
    *h = CreateSemaphoreA(nullptr, init, max, n.empty() ? nullptr : n.c_str());
    return *h ? X_STATUS_SUCCESS : X_STATUS_INSUFFICIENT_RESOURCES;
}
static XNTSTATUS __stdcall NtReleaseMutant(HANDLE h, LONG* prev) { if (prev) *prev = 0; return ReleaseMutex(h) ? X_STATUS_SUCCESS : 0xC0000046 /* MUTANT_NOT_OWNED */; }
static XNTSTATUS __stdcall NtReleaseSemaphore(HANDLE h, LONG n, LONG* prev) { return ReleaseSemaphore(h, n, prev) ? X_STATUS_SUCCESS : 0xC0000047; }
static XNTSTATUS __stdcall NtSetEvent(HANDLE h, LONG* prev) { if (prev) *prev = 0; return SetEvent(h) ? X_STATUS_SUCCESS : X_STATUS_INVALID_HANDLE; }
static XNTSTATUS __stdcall NtResumeThread(HANDLE h, ULONG* prev) { DWORD r = ResumeThread(h); if (prev) *prev = r; return r == (DWORD)-1 ? X_STATUS_INVALID_HANDLE : X_STATUS_SUCCESS; }
static XNTSTATUS __stdcall NtSuspendThread(HANDLE h, ULONG* prev) { DWORD r = SuspendThread(h); if (prev) *prev = r; return r == (DWORD)-1 ? X_STATUS_INVALID_HANDLE : X_STATUS_SUCCESS; }
bool FileIsGuestFile(HANDLE h);
static XNTSTATUS __stdcall NtWaitForSingleObject(HANDLE h, BOOLEAN alertable, LARGE_INTEGER* timeout)
{
    if (FileIsGuestFile(h)) return X_STATUS_SUCCESS;
    return WaitResult(WaitForSingleObjectEx(h, TimeoutToMs(timeout), alertable));
}
static XNTSTATUS __stdcall NtWaitForSingleObjectEx(HANDLE h, CHAR mode, BOOLEAN alertable, LARGE_INTEGER* timeout)
{
    if (FileIsGuestFile(h)) return X_STATUS_SUCCESS;
    return WaitResult(WaitForSingleObjectEx(h, TimeoutToMs(timeout), alertable));
}
static XNTSTATUS __stdcall NtWaitForMultipleObjectsEx(ULONG count, HANDLE* hs, ULONG waitType, CHAR mode, BOOLEAN alertable, LARGE_INTEGER* timeout)
{
    if (waitType != 0)   // WaitAny: a file handle is already signaled
        for (ULONG i = 0; i < count; i++) if (FileIsGuestFile(hs[i])) return (XNTSTATUS)i;
    return WaitResult(WaitForMultipleObjectsEx(count, hs, waitType == 0 /* WaitAll */, TimeoutToMs(timeout), alertable));
}
static XNTSTATUS __stdcall NtYieldExecution() { SwitchToThread(); return X_STATUS_SUCCESS; }

static XNTSTATUS __stdcall NtOpenSymbolicLinkObject(HANDLE* h, XOBJECT_ATTRIBUTES* oa)
{
    std::string n = NormalizeLinkName(AnsiStr(oa ? oa->ObjectName : nullptr));
    std::lock_guard<std::mutex> g(g_linkLock);
    for (size_t i = 0; i < g_links.size(); i++)
        if (_stricmp(g_links[i].name.c_str(), n.c_str()) == 0) { *h = (HANDLE)(LINK_HANDLE_BASE + i); Log("NtOpenSymbolicLinkObject(%s) ok", n.c_str()); return X_STATUS_SUCCESS; }
    Log("NtOpenSymbolicLinkObject(%s) not found", n.c_str());
    return X_STATUS_OBJECT_NAME_NOT_FOUND;
}
static XNTSTATUS __stdcall NtQuerySymbolicLinkObject(HANDLE h, XANSI_STRING* target, ULONG* retLen)
{
    size_t i = (uintptr_t)h - LINK_HANDLE_BASE;
    std::lock_guard<std::mutex> g(g_linkLock);
    if (i >= g_links.size()) return X_STATUS_INVALID_HANDLE;
    const std::string& t = g_links[i].target;
    if (retLen) *retLen = (ULONG)t.size();
    if (!target || target->MaximumLength < t.size()) return X_STATUS_BUFFER_TOO_SMALL;
    memcpy(target->Buffer, t.data(), t.size());
    target->Length = (USHORT)t.size();
    return X_STATUS_SUCCESS;
}

// ============================================================== Ob / Ps
static XNTSTATUS __stdcall ObReferenceObjectByHandle(HANDLE h, void* type, void** obj)
{
    if (type == k_PsThreadObjectType || type == nullptr) {
        XThread* t = (h == (HANDLE)-2) ? XThreadCurrent() : XThreadFromHandle(h);
        if (t) { *obj = t->kthread; return X_STATUS_SUCCESS; }
        if (type) { Log("ObReferenceObjectByHandle(%p): unknown thread", h); return X_STATUS_INVALID_HANDLE; }
    }
    *obj = h;
    return X_STATUS_SUCCESS;
}
static void __fastcall ObfDereferenceObject(void* obj) {}

static XNTSTATUS __stdcall PsCreateSystemThreadEx(HANDLE* handle, ULONG extSize, ULONG stackSize, ULONG tlsSize, HANDLE* tid,
                                                  void* start, void* ctx, BOOLEAN suspended, BOOLEAN debugger, void* system)
{
    static int counter = 0;
    char* name = (char*)malloc(16); sprintf(name, "t%d", ++counter);
    XThread* t = XThreadCreateCtx(tlsSize ? tlsSize : g_xbe.tlsSize, name);
    t->startRoutine = start; t->startContext = ctx; t->systemRoutine = system;
    HANDLE h = StartGuestThread(t, stackSize, suspended != 0);
    Log("PsCreateSystemThreadEx(start %p ctx %p sys %p stack %lx tls %lx%s) -> %s handle %p", start, ctx, system, stackSize, tlsSize,
        suspended ? " suspended" : "", name, h);
    if (handle) *handle = h;
    if (tid) *tid = (HANDLE)(uintptr_t)t->tid;
    return X_STATUS_SUCCESS;
}
static void __stdcall PsTerminateSystemThread(XNTSTATUS st) { Log("PsTerminateSystemThread(%lx)", st); ExitThread(st); }

// ============================================================== Rtl
static XNTSTATUS __stdcall RtlAnsiStringToUnicodeString(XUNICODE_STRING* d, XANSI_STRING* s, BOOLEAN alloc)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s->Buffer, s->Length, nullptr, 0);
    if (alloc) { d->MaximumLength = (USHORT)((n + 1) * 2); d->Buffer = (wchar_t*)HeapAlloc(GetProcessHeap(), 0, d->MaximumLength); }
    else if (d->MaximumLength < n * 2) return X_STATUS_BUFFER_OVERFLOW;
    MultiByteToWideChar(CP_ACP, 0, s->Buffer, s->Length, d->Buffer, n);
    d->Length = (USHORT)(n * 2);
    if (d->MaximumLength > d->Length) d->Buffer[n] = 0;
    return X_STATUS_SUCCESS;
}
static XNTSTATUS __stdcall RtlUnicodeStringToAnsiString(XANSI_STRING* d, XUNICODE_STRING* s, BOOLEAN alloc)
{
    int n = WideCharToMultiByte(CP_ACP, 0, s->Buffer, s->Length / 2, nullptr, 0, nullptr, nullptr);
    if (alloc) { d->MaximumLength = (USHORT)(n + 1); d->Buffer = (char*)HeapAlloc(GetProcessHeap(), 0, n + 1); }
    else if (d->MaximumLength < n) return X_STATUS_BUFFER_OVERFLOW;
    WideCharToMultiByte(CP_ACP, 0, s->Buffer, s->Length / 2, d->Buffer, n, nullptr, nullptr);
    d->Length = (USHORT)n;
    if (d->MaximumLength > n) d->Buffer[n] = 0;
    return X_STATUS_SUCCESS;
}
static ULONG __stdcall RtlCompareMemoryUlong(void* src, ULONG len, ULONG pattern)
{
    ULONG* p = (ULONG*)src; ULONG n = len / 4, i = 0;
    while (i < n && p[i] == pattern) i++;
    return i * 4;
}
static void __stdcall RtlEnterCriticalSection(void* cs) { EnterCriticalSection(HostCS(cs)); }
static void __stdcall RtlLeaveCriticalSection(void* cs) { LeaveCriticalSection(HostCS(cs)); }
static void __stdcall RtlInitializeCriticalSection(void* cs) { memset(cs, 0, 28); HostCS(cs); }
static BOOLEAN __stdcall RtlEqualString(XANSI_STRING* a, XANSI_STRING* b, BOOLEAN ci)
{
    if (a->Length != b->Length) return FALSE;
    return (ci ? _strnicmp(a->Buffer, b->Buffer, a->Length) : strncmp(a->Buffer, b->Buffer, a->Length)) == 0;
}
static void __stdcall RtlInitAnsiString(XANSI_STRING* d, const char* s)
{
    d->Buffer = (char*)s;
    d->Length = s ? (USHORT)strlen(s) : 0;
    d->MaximumLength = s ? d->Length + 1 : 0;
}

typedef ULONG (NTAPI *RtlNtStatusToDosErrorFn)(LONG);
typedef void  (NTAPI *RtlRaiseExceptionFn)(EXCEPTION_RECORD*);
typedef void  (NTAPI *RtlUnwindFn)(void*, void*, EXCEPTION_RECORD*, void*);
static RtlNtStatusToDosErrorFn p_RtlNtStatusToDosError;
static RtlRaiseExceptionFn     p_RtlRaiseException;
static RtlUnwindFn             p_RtlUnwind;

static ULONG __stdcall RtlNtStatusToDosError_(XNTSTATUS s) { return p_RtlNtStatusToDosError(s); }
static void  __stdcall RtlRaiseException_(EXCEPTION_RECORD* r) { Log("RtlRaiseException(%08lx at %p)", r->ExceptionCode, r->ExceptionAddress); p_RtlRaiseException(r); }

// RtlUnwind must run on the caller's frame: forward with an identical stack.
static __declspec(naked) void RtlUnwind_()
{
    __asm jmp dword ptr [p_RtlUnwind]
}

#pragma pack(push, 2)
struct XTIME_FIELDS { SHORT Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday; };
#pragma pack(pop)
static void __stdcall RtlTimeToTimeFields(LARGE_INTEGER* t, XTIME_FIELDS* f)
{
    SYSTEMTIME s; FileTimeToSystemTime((FILETIME*)t, &s);
    f->Year = s.wYear; f->Month = s.wMonth; f->Day = s.wDay; f->Hour = s.wHour; f->Minute = s.wMinute;
    f->Second = s.wSecond; f->Milliseconds = s.wMilliseconds; f->Weekday = s.wDayOfWeek;
}
static BOOLEAN __stdcall RtlTimeFieldsToTime(XTIME_FIELDS* f, LARGE_INTEGER* t)
{
    SYSTEMTIME s = { (WORD)f->Year, (WORD)f->Month, 0, (WORD)f->Day, (WORD)f->Hour, (WORD)f->Minute, (WORD)f->Second, (WORD)f->Milliseconds };
    return SystemTimeToFileTime(&s, (FILETIME*)t);
}

// ============================================================== Xe / Xc
static XNTSTATUS __stdcall XeLoadSection(uint32_t* sec)
{
    const char* name = (const char*)(uintptr_t)sec[5];
    sec[6]++;   // SectionReferenceCount (all sections are preloaded)
    Log("XeLoadSection(%s) refs %u", name, sec[6]);
    return X_STATUS_SUCCESS;
}
static XNTSTATUS __stdcall XeUnloadSection(uint32_t* sec)
{
    if (sec[6]) sec[6]--;
    Log("XeUnloadSection(%s) refs %u", (const char*)(uintptr_t)sec[5], sec[6]);
    return X_STATUS_SUCCESS;
}

// --- SHA-1 / HMAC-SHA1 (used for save-game signatures)
struct Sha1 { uint32_t h[5]; uint64_t len; uint8_t buf[64]; uint32_t n; };
static uint32_t rol(uint32_t v, int s) { return (v << s) | (v >> (32 - s)); }
static void Sha1Block(Sha1* c, const uint8_t* p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = (p[i * 4] << 24) | (p[i * 4 + 1] << 16) | (p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & cc) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ cc ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & cc) | (b & d) | (cc & d); k = 0x8F1BBCDC; }
        else { f = b ^ cc ^ d; k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = cc; cc = rol(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}
static void Sha1Init(Sha1* c) { c->h[0] = 0x67452301; c->h[1] = 0xEFCDAB89; c->h[2] = 0x98BADCFE; c->h[3] = 0x10325476; c->h[4] = 0xC3D2E1F0; c->len = 0; c->n = 0; }
static void Sha1Update(Sha1* c, const uint8_t* p, uint32_t n)
{
    c->len += n;
    while (n--) { c->buf[c->n++] = *p++; if (c->n == 64) { Sha1Block(c, c->buf); c->n = 0; } }
}
static void Sha1Final(Sha1* c, uint8_t* out)
{
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80; Sha1Update(c, &pad, 1);
    uint8_t z = 0; while (c->n != 56) Sha1Update(c, &z, 1);
    uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    Sha1Update(c, l, 8);
    for (int i = 0; i < 5; i++) { out[i * 4] = (uint8_t)(c->h[i] >> 24); out[i * 4 + 1] = (uint8_t)(c->h[i] >> 16); out[i * 4 + 2] = (uint8_t)(c->h[i] >> 8); out[i * 4 + 3] = (uint8_t)c->h[i]; }
}
static void __stdcall XcSHAInit(Sha1* c) { Sha1Init(c); }
static void __stdcall XcSHAUpdate(Sha1* c, const uint8_t* p, ULONG n) { Sha1Update(c, p, n); }
static void __stdcall XcSHAFinal(Sha1* c, uint8_t* out) { Sha1Final(c, out); }
static void __stdcall XcHMAC(const uint8_t* key, ULONG keyLen, const uint8_t* d1, ULONG l1, const uint8_t* d2, ULONG l2, uint8_t* out)
{
    uint8_t k[64] = {}, ipad[64], opad[64], inner[20];
    if (keyLen > 64) { Sha1 c; Sha1Init(&c); Sha1Update(&c, key, keyLen); Sha1Final(&c, k); } else memcpy(k, key, keyLen);
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5C; }
    Sha1 c; Sha1Init(&c); Sha1Update(&c, ipad, 64); if (d1) Sha1Update(&c, d1, l1); if (d2) Sha1Update(&c, d2, l2); Sha1Final(&c, inner);
    Sha1Init(&c); Sha1Update(&c, opad, 64); Sha1Update(&c, inner, 20); Sha1Final(&c, out);
}
static void __stdcall XcRC4Key(uint8_t* s, ULONG len, const uint8_t* key)
{
    for (int i = 0; i < 256; i++) s[i] = (uint8_t)i;
    for (int i = 0, j = 0; i < 256; i++) { j = (j + s[i] + key[i % len]) & 255; uint8_t t = s[i]; s[i] = s[j]; s[j] = t; }
    s[256] = s[257] = 0;
}
static void __stdcall XcRC4Crypt(uint8_t* s, ULONG len, uint8_t* data)
{
    uint8_t i = s[256], j = s[257];
    for (ULONG n = 0; n < len; n++) { i++; j += s[i]; uint8_t t = s[i]; s[i] = s[j]; s[j] = t; data[n] ^= s[(uint8_t)(s[i] + s[j])]; }
    s[256] = i; s[257] = j;
}
static BOOLEAN __stdcall XcVerifyPKCS1Signature(void* sig, void* key, void* digest) { Log("XcVerifyPKCS1Signature -> TRUE"); return TRUE; }

// ============================================================== file system (files.cpp)
XNTSTATUS __stdcall NtCreateFile(HANDLE*, ACCESS_MASK, XOBJECT_ATTRIBUTES*, XIO_STATUS_BLOCK*, LARGE_INTEGER*, ULONG, ULONG, ULONG, ULONG);
XNTSTATUS __stdcall NtOpenFile(HANDLE*, ACCESS_MASK, XOBJECT_ATTRIBUTES*, XIO_STATUS_BLOCK*, ULONG, ULONG);
XNTSTATUS __stdcall NtReadFile(HANDLE, HANDLE, void*, void*, XIO_STATUS_BLOCK*, void*, ULONG, LARGE_INTEGER*);
XNTSTATUS __stdcall NtWriteFile(HANDLE, HANDLE, void*, void*, XIO_STATUS_BLOCK*, const void*, ULONG, LARGE_INTEGER*);
XNTSTATUS __stdcall NtQueryInformationFile(HANDLE, XIO_STATUS_BLOCK*, void*, ULONG, ULONG);
XNTSTATUS __stdcall NtSetInformationFile(HANDLE, XIO_STATUS_BLOCK*, void*, ULONG, ULONG);
XNTSTATUS __stdcall NtQueryVolumeInformationFile(HANDLE, XIO_STATUS_BLOCK*, void*, ULONG, ULONG);
XNTSTATUS __stdcall NtQueryFullAttributesFile(XOBJECT_ATTRIBUTES*, void*);
XNTSTATUS __stdcall NtQueryDirectoryFile(HANDLE, HANDLE, void*, void*, XIO_STATUS_BLOCK*, void*, ULONG, ULONG, XANSI_STRING*, BOOLEAN);
XNTSTATUS __stdcall NtFlushBuffersFile(HANDLE, XIO_STATUS_BLOCK*);
XNTSTATUS __stdcall NtDeviceIoControlFile(HANDLE, HANDLE, void*, void*, XIO_STATUS_BLOCK*, ULONG, void*, ULONG, void*, ULONG);
XNTSTATUS __stdcall NtFsControlFile(HANDLE, HANDLE, void*, void*, XIO_STATUS_BLOCK*, ULONG, void*, ULONG, void*, ULONG);

// ============================================================== export table
struct KExport { int ord; const char* name; int args; void* fn; bool data; };
#define F(o, n, a) { o, #n, a, (void*)&n, false }
#define FN(o, n, a, impl) { o, #n, a, (void*)&impl, false }
#define D(o, n, var) { o, #n, 0, (void*)&var, true }
#define U(o, n, a) { o, #n, a, nullptr, false }

static KExport g_exports[] = {
    F(1, AvGetSavedDataAddress, 0), F(2, AvSendTVEncoderOption, 4), F(3, AvSetDisplayMode, 6), F(4, AvSetSavedDataAddress, 1),
    F(8, DbgPrint, 0),
    F(15, ExAllocatePoolWithTag, 2), D(16, ExEventObjectType, k_ExEventObjectType), F(17, ExFreePool, 1), F(23, ExQueryPoolBlockSize, 1),
    F(24, ExQueryNonVolatileSetting, 5),
    U(35, FscGetCacheSize, 0), U(37, FscSetCacheSize, 1),
    D(40, HalDiskCachePartitionCount, k_HalDiskCachePartitionCount), D(41, HalDiskModelNumber, k_HalDiskModelNumber),
    D(42, HalDiskSerialNumber, k_HalDiskSerialNumber),
    F(44, HalGetInterruptVector, 2), F(46, HalReadWritePCISpace, 6), F(47, HalRegisterShutdownNotification, 2), F(49, HalReturnToFirmware, 1),
    F(65, IoCreateDevice, 6), F(67, IoCreateSymbolicLink, 2), F(69, IoDeleteSymbolicLink, 1), D(71, IoFileObjectType, k_IoFileObjectType),
    U(74, IoInvalidDeviceRequest, 2), U(81, IoStartNextPacket, 1), U(83, IoStartPacket, 3), U(87, IofCompleteRequest, 2),
    F(91, IoDismountVolumeByName, 1),
    F(95, KeBugCheck, 1), F(97, KeCancelTimer, 1), F(98, KeConnectInterrupt, 1), F(99, KeDelayExecutionThread, 3),
    F(100, KeDisconnectInterrupt, 1), F(107, KeInitializeDpc, 3), F(109, KeInitializeInterrupt, 7), F(113, KeInitializeTimerEx, 2),
    F(119, KeInsertQueueDpc, 3), F(126, KeQueryPerformanceCounter, 0), F(127, KeQueryPerformanceFrequency, 0),
    F(128, KeQuerySystemTime, 1), F(129, KeRaiseIrqlToDpcLevel, 0), F(137, KeRemoveQueueDpc, 1),
    F(139, KeRestoreFloatingPointState, 1), F(142, KeSaveFloatingPointState, 1), F(143, KeSetBasePriorityThread, 2),
    F(145, KeSetEvent, 3), F(149, KeSetTimer, 4), F(150, KeSetTimerEx, 5), F(151, KeStallExecutionProcessor, 1),
    F(153, KeSynchronizeExecution, 3), D(156, KeTickCount, k_KeTickCount), F(159, KeWaitForSingleObject, 5),
    F(160, KfRaiseIrql, 0), F(161, KfLowerIrql, 0), D(164, LaunchDataPage, k_LaunchDataPage),
    F(165, MmAllocateContiguousMemory, 1), F(166, MmAllocateContiguousMemoryEx, 5), F(167, MmAllocateSystemMemory, 2),
    F(168, MmClaimGpuInstanceMemory, 2), F(171, MmFreeContiguousMemory, 1), F(172, MmFreeSystemMemory, 2),
    F(173, MmGetPhysicalAddress, 1), F(175, MmLockUnlockBufferPages, 3), F(176, MmLockUnlockPhysicalPage, 2),
    F(178, MmPersistContiguousMemory, 3), F(179, MmQueryAddressProtect, 1), F(180, MmQueryAllocationSize, 1),
    F(181, MmQueryStatistics, 1), F(182, MmSetAddressProtect, 3),
    F(184, NtAllocateVirtualMemory, 5), F(187, NtClose, 1), F(189, NtCreateEvent, 4), F(190, NtCreateFile, 9),
    F(192, NtCreateMutant, 3), F(193, NtCreateSemaphore, 4), F(196, NtDeviceIoControlFile, 10), F(198, NtFlushBuffersFile, 2),
    F(199, NtFreeVirtualMemory, 3), F(200, NtFsControlFile, 10), F(202, NtOpenFile, 6), F(203, NtOpenSymbolicLinkObject, 2),
    F(207, NtQueryDirectoryFile, 10), F(210, NtQueryFullAttributesFile, 2), F(211, NtQueryInformationFile, 5),
    F(215, NtQuerySymbolicLinkObject, 3), F(217, NtQueryVirtualMemory, 2), F(218, NtQueryVolumeInformationFile, 5),
    F(219, NtReadFile, 8), F(221, NtReleaseMutant, 2), F(222, NtReleaseSemaphore, 3), F(224, NtResumeThread, 2),
    F(225, NtSetEvent, 2), F(226, NtSetInformationFile, 5), F(231, NtSuspendThread, 2), F(233, NtWaitForSingleObject, 3),
    F(234, NtWaitForSingleObjectEx, 4), F(235, NtWaitForMultipleObjectsEx, 6), F(236, NtWriteFile, 8), F(238, NtYieldExecution, 0),
    F(246, ObReferenceObjectByHandle, 3), F(250, ObfDereferenceObject, 0), U(252, PhyGetLinkState, 1), U(253, PhyInitialize, 2),
    F(255, PsCreateSystemThreadEx, 10), F(258, PsTerminateSystemThread, 1), D(259, PsThreadObjectType, k_PsThreadObjectType),
    F(260, RtlAnsiStringToUnicodeString, 3), F(269, RtlCompareMemoryUlong, 3), F(277, RtlEnterCriticalSection, 1),
    F(279, RtlEqualString, 3), F(289, RtlInitAnsiString, 2), F(291, RtlInitializeCriticalSection, 1), F(294, RtlLeaveCriticalSection, 1),
    FN(301, RtlNtStatusToDosError, 1, RtlNtStatusToDosError_), FN(302, RtlRaiseException, 1, RtlRaiseException_),
    F(304, RtlTimeFieldsToTime, 2), F(305, RtlTimeToTimeFields, 2), F(308, RtlUnicodeStringToAnsiString, 3),
    FN(312, RtlUnwind, 4, RtlUnwind_),
    D(322, XboxHardwareInfo, k_XboxHardwareInfo), D(323, XboxHDKey, k_XboxHDKey), D(324, XboxKrnlVersion, k_XboxKrnlVersion),
    D(325, XboxSignatureKey, k_XboxSignatureKey), D(326, XeImageFileName, k_XeImageFileName),
    F(327, XeLoadSection, 1), F(328, XeUnloadSection, 1),
    F(335, XcSHAInit, 1), F(336, XcSHAUpdate, 3), F(337, XcSHAFinal, 2), F(338, XcRC4Key, 3), F(339, XcRC4Crypt, 3), F(340, XcHMAC, 7),
    F(344, XcVerifyPKCS1Signature, 3), U(345, XcModExp, 5), U(346, XcDESKeyParity, 2), U(347, XcKeyTable, 3), U(349, XcBlockCryptCBC, 7),
    D(353, XboxLANKey, k_XboxLANKey), D(354, XboxAlternateSignatureKeys, k_XboxAlternateSignatureKeys),
    D(355, XePublicKeyData, k_XePublicKeyData), D(356, HalBootSMCVideoMode, k_HalBootSMCVideoMode),
    D(357, IdexChannelObject, k_IdexChannelObject), F(358, HalIsResetOrShutdownPending, 0), U(359, IoMarkIrpMustComplete, 1),
    F(360, HalInitiateShutdown, 0),
};

// ============================================================== call tracing / stubs
static uint8_t* g_stubMem;
static size_t   g_stubUsed;
static long     g_callCount[400];
static int      g_traceLimit = 40;

static KExport* FindExport(int ord) { for (auto& e : g_exports) if (e.ord == ord) return &e; return nullptr; }

// Called from generated stubs. Stack: [ord][pushad x8][guest ret][args...]
static void __cdecl TraceHook(uint32_t ord)
{
    uint32_t* p = &ord;
    long n = InterlockedIncrement(&g_callCount[ord]);
    if (n > g_traceLimit) return;
    KExport* e = FindExport((int)ord);
    Log("K %-32s from %08x  args %08x %08x %08x %08x%s", e ? e->name : "?", p[9], p[10], p[11], p[12], p[13],
        n == g_traceLimit ? "  (further calls not logged)" : "");
}

static uint32_t __cdecl UnimplHook(uint32_t ord)
{
    uint32_t* p = &ord;
    KExport* e = FindExport((int)ord);
    Log("!! UNIMPLEMENTED kernel export %d %s called from %08x (args %08x %08x %08x)", ord, e ? e->name : "?", p[1], p[2], p[3], p[4]);
    return (uint32_t)X_STATUS_NOT_IMPLEMENTED;
}

static uint8_t* Emit(const uint8_t* code, size_t n) { uint8_t* p = g_stubMem + g_stubUsed; memcpy(p, code, n); g_stubUsed += (n + 15) & ~15; return p; }

static void* MakeTraceStub(int ord, void* impl)
{
    uint8_t c[32]; size_t i = 0;
    c[i++] = 0x60;                                                     // pushad
    c[i++] = 0x68; *(uint32_t*)(c + i) = ord; i += 4;                  // push ord
    c[i++] = 0xB8; *(uint32_t*)(c + i) = (uint32_t)(uintptr_t)&TraceHook; i += 4; // mov eax, TraceHook
    c[i++] = 0xFF; c[i++] = 0xD0;                                      // call eax
    c[i++] = 0x83; c[i++] = 0xC4; c[i++] = 0x04;                       // add esp, 4
    c[i++] = 0x61;                                                     // popad
    c[i++] = 0x68; *(uint32_t*)(c + i) = (uint32_t)(uintptr_t)impl; i += 4;      // push impl
    c[i++] = 0xC3;                                                     // ret (jump to impl)
    return Emit(c, i);
}

static void* MakeUnimplStub(int ord, int args)
{
    uint8_t c[32]; size_t i = 0;
    c[i++] = 0x68; *(uint32_t*)(c + i) = ord; i += 4;                  // push ord
    c[i++] = 0xB8; *(uint32_t*)(c + i) = (uint32_t)(uintptr_t)&UnimplHook; i += 4;
    c[i++] = 0xFF; c[i++] = 0xD0;                                      // call eax
    c[i++] = 0x83; c[i++] = 0xC4; c[i++] = 0x04;                       // add esp, 4
    if (args) { c[i++] = 0xC2; *(uint16_t*)(c + i) = (uint16_t)(args * 4); i += 2; }  // ret n
    else c[i++] = 0xC3;
    return Emit(c, i);
}

static DWORD WINAPI TickThread(LPVOID)
{
    timeBeginPeriod(1);
    DWORD start = timeGetTime();
    for (;;) { k_KeTickCount = timeGetTime() - start; Sleep(1); }
}

void KernelStartTickThread() { CreateThread(nullptr, 0, TickThread, nullptr, 0, nullptr); }

void KernelInit()
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    p_RtlNtStatusToDosError = (RtlNtStatusToDosErrorFn)GetProcAddress(nt, "RtlNtStatusToDosError");
    p_RtlRaiseException = (RtlRaiseExceptionFn)GetProcAddress(nt, "RtlRaiseException");
    p_RtlUnwind = (RtlUnwindFn)GetProcAddress(nt, "RtlUnwind");
    p_NtAllocateVirtualMemory = (NtAllocateVirtualMemoryFn)GetProcAddress(nt, "NtAllocateVirtualMemory");
    p_NtFreeVirtualMemory = (NtFreeVirtualMemoryFn)GetProcAddress(nt, "NtFreeVirtualMemory");

    sprintf(k_ImageFileNameBuf, "\\Device\\CdRom0\\%s", g_xbe.name.c_str());
    RtlInitAnsiString(&k_XeImageFileName, k_ImageFileNameBuf);
    for (int i = 0; i < 16; i++) { k_XboxSignatureKey[i] = (UCHAR)(0x5A ^ i); k_XboxHDKey[i] = (UCHAR)(0xA5 ^ i); }

    // \??\D: points at the folder that holds the running XBE
    g_links.push_back({ "D:", "\\Device\\CdRom0" });

    // XAPI walks the PE header of xboxkrnl.exe, which a real Xbox maps at 0x80010000, and checks
    // whether its last section is "INIT". Provide a minimal kernel image header with one ".text".
    uint8_t* k = (uint8_t*)VirtualAlloc((void*)(uintptr_t)(CONTIG_BASE + 0x10000), 0x1000, MEM_COMMIT, PAGE_READWRITE);
    if (k) {
        k[0] = 'M'; k[1] = 'Z';
        *(uint32_t*)(k + 0x3C) = 0x80;
        memcpy(k + 0x80, "PE\0\0", 4);
        *(uint16_t*)(k + 0x84) = 0x014C;      // Machine
        *(uint16_t*)(k + 0x86) = 1;           // NumberOfSections
        *(uint16_t*)(k + 0x94) = 0xE0;        // SizeOfOptionalHeader
        *(uint16_t*)(k + 0x98) = 0x010B;      // PE32
        memcpy(k + 0x80 + 0x18 + 0xE0, ".text\0\0\0", 8);
    }

    char* t = getenv("TOPSPIN_TRACE");
    if (t) g_traceLimit = atoi(t);
    g_stubMem = (uint8_t*)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
}

void KernelPatchThunks(uint32_t thunkVa)
{
    uint32_t* slot = (uint32_t*)(uintptr_t)thunkVa;
    int n = 0, unimpl = 0, missing = 0;
    for (; *slot; slot++, n++) {
        int ord = (int)(*slot & 0x7FFFFFFF);
        KExport* e = FindExport(ord);
        void* target;
        if (!e) { target = MakeUnimplStub(ord, 0); missing++; Log("  ordinal %d not in export table", ord); }
        else if (e->data) target = e->fn;
        else if (!e->fn) { target = MakeUnimplStub(ord, e->args); unimpl++; }
        else target = g_traceLimit > 0 ? MakeTraceStub(ord, e->fn) : e->fn;
        *slot = (uint32_t)(uintptr_t)target;
    }
    Log("kernel thunks: %d imports wired (%d stubs, %d unknown ordinals)", n, unimpl, missing);
}
