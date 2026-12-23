#include <windows.h>
#include <stdio.h>
extern "C" int mainCRTStartup();
static void* g_a; static void* g_b; static DWORD g_ea, g_eb;
extern "C" int EarlyEntry() {
    g_a = VirtualAlloc((void*)0x10000, 0x7F0000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE); g_ea = GetLastError();
    g_b = VirtualAlloc((void*)0x80000000, 0x4000000, MEM_RESERVE, PAGE_EXECUTE_READWRITE); g_eb = GetLastError();
    return mainCRTStartup();
}
int main() {
    printf("image 0x10000: %p (err %lu)\ncontig 0x80000000: %p (err %lu)\n", g_a, g_ea, g_b, g_eb);
    MEMORY_BASIC_INFORMATION m; for (unsigned a = 0x10000; a < 0x800000; a += (unsigned)m.RegionSize) { VirtualQuery((void*)a, &m, sizeof m); if (m.State != MEM_FREE && m.AllocationBase != g_a) printf("  used: %08x size %08x state %lx\n", a, (unsigned)m.RegionSize, m.State); }
    return 0;
}
