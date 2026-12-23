/* TopSpin.exe - tiny launcher.
 *
 * Linked at a fixed base of 0x10000 with a large .bss so that, when Windows
 * creates the process, the Xbox title address range (0x10000-0x810000) is
 * occupied by this image instead of the environment block, heaps or stacks.
 * TopSpinCore.dll then unmaps this image and maps the XBE there.
 * Nothing in this file may run after CoreMain is called. */
#include <windows.h>

/* Keeps the image large enough to cover every Top Spin XBE (max ~0x450000). */
#pragma bss_seg(".xres")
static char g_reserve[0x800000];
#pragma bss_seg()

typedef void (WINAPI *CoreMainFn)(void);

static void Fail(const char* what)
{
    char msg[256];
    DWORD err = GetLastError(), n;
    HANDLE f;
    wsprintfA(msg, "TopSpin launcher: %s (error %lu)\r\n", what, err);
    MessageBoxA(NULL, msg, "Top Spin", MB_ICONERROR | MB_OK);
    f = CreateFileA("TopSpin-launcher-error.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, msg, lstrlenA(msg), &n, NULL); CloseHandle(f); }
    ExitProcess(1);
}

void __stdcall LauncherEntry(void)
{
    HMODULE core;
    CoreMainFn coreMain;
    g_reserve[0] = 0; /* keep the reservation referenced */
    core = LoadLibraryA("TopSpinCore.dll");
    if (!core) Fail("cannot load TopSpinCore.dll");
    coreMain = (CoreMainFn)GetProcAddress(core, "CoreMain");
    if (!coreMain) Fail("TopSpinCore.dll does not export CoreMain");
    coreMain(); /* never returns */
    ExitProcess(0);
}
