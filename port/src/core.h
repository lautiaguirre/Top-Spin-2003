// Shared declarations for TopSpinCore.dll (Xbox XBE runtime for Windows).
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <stdint.h>
#include <string>

// ---------------------------------------------------------------- logging
void LogInit(const char* path);
void Log(const char* fmt, ...);
void LogFlush();

// ---------------------------------------------------------------- NTSTATUS
typedef LONG XNTSTATUS;
#define X_STATUS_SUCCESS                 ((XNTSTATUS)0x00000000L)
#define X_STATUS_TIMEOUT                 ((XNTSTATUS)0x00000102L)
#define X_STATUS_PENDING                 ((XNTSTATUS)0x00000103L)
#define X_STATUS_BUFFER_OVERFLOW         ((XNTSTATUS)0x80000005L)
#define X_STATUS_NO_MORE_FILES           ((XNTSTATUS)0x80000006L)
#define X_STATUS_UNSUCCESSFUL            ((XNTSTATUS)0xC0000001L)
#define X_STATUS_NOT_IMPLEMENTED         ((XNTSTATUS)0xC0000002L)
#define X_STATUS_INVALID_INFO_CLASS      ((XNTSTATUS)0xC0000003L)
#define X_STATUS_INVALID_HANDLE          ((XNTSTATUS)0xC0000008L)
#define X_STATUS_INVALID_PARAMETER       ((XNTSTATUS)0xC000000DL)
#define X_STATUS_NO_SUCH_FILE            ((XNTSTATUS)0xC000000FL)
#define X_STATUS_END_OF_FILE             ((XNTSTATUS)0xC0000011L)
#define X_STATUS_NO_MEMORY               ((XNTSTATUS)0xC0000017L)
#define X_STATUS_ACCESS_DENIED           ((XNTSTATUS)0xC0000022L)
#define X_STATUS_BUFFER_TOO_SMALL        ((XNTSTATUS)0xC0000023L)
#define X_STATUS_OBJECT_NAME_INVALID     ((XNTSTATUS)0xC0000033L)
#define X_STATUS_OBJECT_NAME_NOT_FOUND   ((XNTSTATUS)0xC0000034L)
#define X_STATUS_OBJECT_NAME_COLLISION   ((XNTSTATUS)0xC0000035L)
#define X_STATUS_OBJECT_PATH_NOT_FOUND   ((XNTSTATUS)0xC000003AL)
#define X_STATUS_DISK_FULL               ((XNTSTATUS)0xC000007FL)
#define X_STATUS_INSUFFICIENT_RESOURCES  ((XNTSTATUS)0xC000009AL)
#define X_STATUS_FILE_IS_A_DIRECTORY     ((XNTSTATUS)0xC00000BAL)
#define X_STATUS_DIRECTORY_NOT_EMPTY     ((XNTSTATUS)0xC0000101L)
#define X_STATUS_NOT_A_DIRECTORY         ((XNTSTATUS)0xC0000103L)

// ---------------------------------------------------------------- Xbox types
#pragma pack(push, 4)
struct XANSI_STRING { USHORT Length; USHORT MaximumLength; char* Buffer; };
struct XUNICODE_STRING { USHORT Length; USHORT MaximumLength; wchar_t* Buffer; };
struct XOBJECT_ATTRIBUTES { HANDLE RootDirectory; XANSI_STRING* ObjectName; ULONG Attributes; };
struct XIO_STATUS_BLOCK { union { XNTSTATUS Status; void* Pointer; }; ULONG_PTR Information; };
struct XDISPATCHER_HEADER { UCHAR Type; UCHAR Absolute; UCHAR Size; UCHAR Inserted; LONG SignalState; LIST_ENTRY WaitListHead; };
#pragma pack(pop)

// ---------------------------------------------------------------- memory map
const uint32_t XBE_BASE          = 0x00010000;
const uint32_t XBE_RESERVE_END   = 0x00810000;   // covered by the launcher image
const uint32_t CONTIG_BASE       = 0x80000000;   // Xbox contiguous/physical window
const uint32_t CONTIG_SIZE       = 0x04000000;   // 64 MB, like a retail Xbox

// ---------------------------------------------------------------- per-thread Xbox state
// Guest code reads fs:[0x04] (TLS array), fs:[0x20] (PRCB), fs:[0x24] (IRQL),
// fs:[0x28] (current KTHREAD) and fs:[0x58]. Every such instruction is patched
// at load time to read one of these Windows TLS slots instead.
enum XSlot { XS_TLSARRAY, XS_PRCB, XS_IRQL, XS_THREAD, XS_PCR58, XS_COUNT };
extern DWORD g_slotIndex[XS_COUNT];

struct XThread {
    uint8_t  kthread[0x400];     // fake KTHREAD/ETHREAD (TlsData at +0x28)
    uint8_t  prcb[0x400];        // fake KPRCB (CurrentThread at +0x00)
    void*    tlsArray[4];        // fs:[4] -> tlsArray, tlsArray[0] -> TLS block
    uint8_t* tlsData;
    HANDLE   handle;
    DWORD    tid;
    void*    startRoutine;
    void*    startContext;
    void*    systemRoutine;
    uint32_t tlsSize;
    const char* name;
};
XThread* XThreadCreateCtx(uint32_t tlsSize, const char* name);
void     XThreadBind(XThread* t);      // set TLS slots for the calling Windows thread
XThread* XThreadCurrent();
XThread* XThreadFromHandle(HANDLE h);
XThread* XThreadFromKThread(void* kthread);
void     XThreadRegister(XThread* t);
void     XThreadDumpAll(const char* why);

// ---------------------------------------------------------------- loader state
struct XbeInfo {
    std::string name;            // e.g. "TopSpin(Game).xbe"
    uint32_t entry;
    uint32_t thunk;
    uint32_t tlsAddr;
    uint32_t tlsSize;
    uint32_t stackSize;
    uint32_t titleId;
    uint32_t imageSize;
};
extern XbeInfo g_xbe;
extern std::string g_rootDir;    // folder that holds TopSpin.exe
extern std::string g_gameDir;    // extracted disc (maps to D:)
extern std::string g_dataDir;    // emulated hard disk partitions

// ---------------------------------------------------------------- kernel
void KernelInit();
void KernelPatchThunks(uint32_t thunkVa);
void KernelStartTickThread();
void FilesInit();
void DjokovicInstall();   // match rules of the Djokovic mod (djokovic.cpp)
void FedererInstall();    // serve rule of the Federer mod (federer.cpp)
void HooksInstall();   // XDK library interception (hooks.cpp)
void KernelSetLaunchData(const uint8_t* page);   // restores the LaunchDataPage after a relaunch

// helpers shared by kernel modules
void* ContigAlloc(uint32_t size, uint32_t align);
bool  ContigFree(void* p);
uint32_t ContigSize(void* p);
uint32_t TimeoutToMs(const LARGE_INTEGER* t);
void  FatalStop(const char* reason);

// testrun.cpp (automated test bench)
extern std::string g_outDir;     // screenshots / test outputs (TOPSPIN_RUNDIR or the exe folder)
void TestInit(const std::string& xbeName);
std::string TestLogPath();
void TestStart();
void TestEvent(const char* fmt, ...);
void TestCount(const char* key, uint32_t n = 1);
void TestFrame();
void TestTick();
void TestEnd(const char* reason);
int  TestInstance();
const std::string& TestModule();

// Readable-memory check without raising exceptions (IsBadReadPtr faults internally).
// MemReadable answers from a small cache of committed regions (hot paths call it for every draw/texture);
// every decommit/release/protection change of guest memory calls MemInvalidate() first.
bool MemReadable(const void* p, size_t n);
void MemInvalidate();
inline bool MemReadableSlow(const void* p, size_t n)
{
    MEMORY_BASIC_INFORMATION m;
    const uint8_t* a = (const uint8_t*)p;
    while (n) {
        if (!VirtualQuery(a, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        size_t avail = (const uint8_t*)m.BaseAddress + m.RegionSize - a;
        if (avail >= n) return true;
        a += avail; n -= avail;
    }
    return true;
}
