// Xbox object-namespace file I/O mapped onto host folders.
//   \Device\CdRom0                 -> extracted disc (read-only)
//   \Device\Harddisk0\Partition1   -> xboxhdd\E   (TDATA/UDATA saves)
//   \Device\Harddisk0\Partition2   -> xboxhdd\C
//   \Device\Harddisk0\Partition3-5 -> xboxhdd\X, Y, Z (cache)
#include "core.h"
#include <mutex>
#include <unordered_map>
#include <vector>

std::string LinkTarget(const std::string& drive);

struct XFile {
    std::string path;     // host path
    bool dir = false;
    bool readOnly = false;
    HANDLE find = INVALID_HANDLE_VALUE;
    std::string findMask;
};
static std::mutex g_fileLock;
static std::unordered_map<HANDLE, XFile*> g_files;
static int g_fileLogLimit = 400;

void FilesInit()
{
    for (const char* p : { "\\E", "\\C", "\\X", "\\Y", "\\Z" }) CreateDirectoryA((g_dataDir + p).c_str(), nullptr);
}

static XFile* GetFile(HANDLE h)
{
    std::lock_guard<std::mutex> g(g_fileLock);
    auto it = g_files.find(h);
    return it == g_files.end() ? nullptr : it->second;
}
// Every file I/O here completes before returning, so a file object is always "signaled" (NT semantics:
// XAPI's GetOverlappedResult waits on the file handle when the OVERLAPPED has no event).
bool FileIsGuestFile(HANDLE h) { return GetFile(h) != nullptr; }

XNTSTATUS FileClose(HANDLE h, bool* wasFile)
{
    XFile* f;
    {
        std::lock_guard<std::mutex> g(g_fileLock);
        auto it = g_files.find(h);
        if (it == g_files.end()) { *wasFile = false; return X_STATUS_SUCCESS; }
        f = it->second;
        g_files.erase(it);
    }
    *wasFile = true;
    if (f->find != INVALID_HANDLE_VALUE) FindClose(f->find);
    delete f;
    return CloseHandle(h) ? X_STATUS_SUCCESS : X_STATUS_INVALID_HANDLE;
}

static XNTSTATUS FromWin32(DWORD e)
{
    switch (e) {
    case ERROR_FILE_NOT_FOUND: return X_STATUS_OBJECT_NAME_NOT_FOUND;
    case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_NAME: return X_STATUS_OBJECT_PATH_NOT_FOUND;
    case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: return X_STATUS_OBJECT_NAME_COLLISION;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: return X_STATUS_ACCESS_DENIED;
    case ERROR_HANDLE_EOF: return X_STATUS_END_OF_FILE;
    case ERROR_DIR_NOT_EMPTY: return X_STATUS_DIRECTORY_NOT_EMPTY;
    case ERROR_DISK_FULL: return X_STATUS_DISK_FULL;
    case ERROR_DIRECTORY: return X_STATUS_NOT_A_DIRECTORY;
    default: return X_STATUS_UNSUCCESSFUL;
    }
}

static bool ResolvePathDisc(XOBJECT_ATTRIBUTES* oa, std::string& host, bool& readOnly, bool& rawVolume);
// Translate an Xbox object path to a host path. readOnly set for the disc.
// Disc files can be replaced without touching the extracted disc: <exe dir>\override\<path inside the disc> wins
// when it exists (port mods, e.g. the renamed player's WADs made by tools\mod_player_name.py).
static bool ResolvePath(XOBJECT_ATTRIBUTES* oa, std::string& host, bool& readOnly, bool& rawVolume)
{
    if (!ResolvePathDisc(oa, host, readOnly, rawVolume)) return false;
    if (readOnly && !rawVolume && host.size() > g_gameDir.size() && _strnicmp(host.c_str(), g_gameDir.c_str(), g_gameDir.size()) == 0) {
        std::string ov = g_rootDir + "\\override" + host.substr(g_gameDir.size());
        DWORD a = GetFileAttributesA(ov.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
            static int n; if (n++ < 50) Log("override: %s", ov.c_str());
            host = ov;
        }
    }
    return true;
}
static bool ResolvePathDisc(XOBJECT_ATTRIBUTES* oa, std::string& host, bool& readOnly, bool& rawVolume)
{
    readOnly = false; rawVolume = false;
    std::string name = oa && oa->ObjectName && oa->ObjectName->Buffer ? std::string(oa->ObjectName->Buffer, oa->ObjectName->Length) : "";
    // XAPI passes drive paths ("d:\Main.ini") relative to ObDosDevicesDirectory, i.e. (HANDLE)-3.
    if (oa && (oa->RootDirectory == (HANDLE)(intptr_t)-3 || oa->RootDirectory == (HANDLE)(intptr_t)-4)) {
        if (name.compare(0, 4, "\\??\\") != 0) name = "\\??\\" + name;
    } else if (oa && oa->RootDirectory) {
        XFile* root = GetFile(oa->RootDirectory);
        if (!root) return false;
        host = root->path;
        readOnly = root->readOnly;
        if (!name.empty()) host += (name[0] == '\\' ? "" : "\\") + name;
        return true;
    }
    if (name.compare(0, 4, "\\??\\") == 0) name = name.substr(4);
    if (name.size() >= 2 && name[1] == ':') {
        std::string target = LinkTarget(name.substr(0, 2));
        if (target.empty()) return false;
        name = target + name.substr(2);
    }
    struct Map { const char* dev; std::string dir; bool ro; };
    const Map maps[] = {
        { "\\Device\\CdRom0", g_gameDir, true },
        { "\\Device\\Harddisk0\\Partition1", g_dataDir + "\\E", false },
        { "\\Device\\Harddisk0\\Partition2", g_dataDir + "\\C", false },
        { "\\Device\\Harddisk0\\Partition3", g_dataDir + "\\X", false },
        { "\\Device\\Harddisk0\\Partition4", g_dataDir + "\\Y", false },
        { "\\Device\\Harddisk0\\Partition5", g_dataDir + "\\Z", false },
        { "\\Device\\Harddisk0\\Partition0", g_dataDir + "\\partition0", false },
    };
    for (const Map& m : maps) {
        size_t n = strlen(m.dev);
        if (_strnicmp(name.c_str(), m.dev, n) == 0 && (name.size() == n || name[n] == '\\')) {
            std::string rest = name.substr(n);
            while (!rest.empty() && rest.back() == '\\') rest.pop_back();
            rawVolume = rest.empty();
            host = m.dir + rest;
            readOnly = m.ro;
            return true;
        }
    }
    return false;
}

static void FileLog(const char* fmt, const char* a, const char* b, XNTSTATUS s)
{
    static long n = 0;
    if (InterlockedIncrement(&n) <= g_fileLogLimit) Log(fmt, a, b, s);
}

XNTSTATUS __stdcall NtCreateFile(HANDLE* out, ACCESS_MASK access, XOBJECT_ATTRIBUTES* oa, XIO_STATUS_BLOCK* iosb, LARGE_INTEGER* allocSize,
                                 ULONG attrs, ULONG share, ULONG disposition, ULONG options)
{
    std::string xname = oa && oa->ObjectName ? std::string(oa->ObjectName->Buffer, oa->ObjectName->Length) : "";
    std::string host; bool ro, raw;
    if (!ResolvePath(oa, host, ro, raw)) {
        FileLog("NtCreateFile(%s) -> unmapped path%s %08lx", xname.c_str(), "", X_STATUS_OBJECT_PATH_NOT_FOUND);
        iosb->Status = X_STATUS_OBJECT_PATH_NOT_FOUND;
        return X_STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (raw && ro) {
        options |= 1;   // opening the DVD volume itself: hand out a handle to the disc folder
    } else if (raw && !(options & 1)) {
        // raw volume / partition access (XAPI cache database at Partition0+0x800, cache partition
        // format/mount): back it with a zero-filled image file created on first use.
        host += ".img";
        ro = false;
        if (GetFileAttributesA(host.c_str()) == INVALID_FILE_ATTRIBUTES) {
            HANDLE img = CreateFileA(host.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (img != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER sz; sz.QuadPart = 0x100000;
                SetFilePointerEx(img, sz, nullptr, FILE_BEGIN);
                SetEndOfFile(img);
                CloseHandle(img);
                Log("created raw volume image %s", host.c_str());
            }
        }
    }
    bool wantDir = (options & 0x1) != 0;           // FILE_DIRECTORY_FILE
    bool nonDir  = (options & 0x40) != 0;          // FILE_NON_DIRECTORY_FILE
    DWORD a = GetFileAttributesA(host.c_str());
    bool exists = a != INVALID_FILE_ATTRIBUTES;
    bool isDir = exists && (a & FILE_ATTRIBUTE_DIRECTORY);
    ULONG info = 1;  // FILE_OPENED
    HANDLE h;

    if (wantDir || isDir) {
        if (isDir && nonDir) { iosb->Status = X_STATUS_FILE_IS_A_DIRECTORY; return X_STATUS_FILE_IS_A_DIRECTORY; }
        if (exists && !isDir) { iosb->Status = X_STATUS_NOT_A_DIRECTORY; return X_STATUS_NOT_A_DIRECTORY; }
        if (!exists) {
            if (ro || !(disposition == 2 || disposition == 3)) {
                XNTSTATUS s = X_STATUS_OBJECT_NAME_NOT_FOUND;
                FileLog("NtCreateFile(%s) dir -> %s %08lx", xname.c_str(), "not found", s);
                iosb->Status = s; return s;
            }
            if (!CreateDirectoryA(host.c_str(), nullptr)) { XNTSTATUS s = FromWin32(GetLastError()); iosb->Status = s; return s; }
            info = 2;  // FILE_CREATED
        } else if (disposition == 2) { iosb->Status = X_STATUS_OBJECT_NAME_COLLISION; return X_STATUS_OBJECT_NAME_COLLISION; }
        h = CreateFileA(host.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        isDir = true;
    } else {
        static const DWORD dispMap[] = { CREATE_ALWAYS, OPEN_EXISTING, CREATE_NEW, OPEN_ALWAYS, TRUNCATE_EXISTING, CREATE_ALWAYS };
        if (disposition > 5) { iosb->Status = X_STATUS_INVALID_PARAMETER; return X_STATUS_INVALID_PARAMETER; }
        bool write = (access & (GENERIC_WRITE | GENERIC_ALL | 0x2 /*WRITE_DATA*/ | 0x4 /*APPEND*/ | 0x100 /*WRITE_ATTR*/ | DELETE)) != 0
                     || disposition != 1;
        if (ro && write && disposition != 1) {
            FileLog("NtCreateFile(%s) -> %s %08lx", xname.c_str(), "write on read-only disc", X_STATUS_ACCESS_DENIED);
            iosb->Status = X_STATUS_ACCESS_DENIED; return X_STATUS_ACCESS_DENIED;
        }
        if (ro) write = false;
        DWORD flags = FILE_ATTRIBUTE_NORMAL | ((options & 0x1000) ? FILE_FLAG_DELETE_ON_CLOSE : 0);
        // Retry briefly on sharing/access errors: antivirus scanners hold freshly written files.
        for (int attempt = 0; ; attempt++) {
            h = CreateFileA(host.c_str(), GENERIC_READ | (write ? GENERIC_WRITE : 0), FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, dispMap[disposition], flags, nullptr);
            DWORD e = GetLastError();
            if (h != INVALID_HANDLE_VALUE || attempt >= 20 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED)) break;
            Sleep(100);
        }
        if (h != INVALID_HANDLE_VALUE) {
            if (disposition == 0) info = 0;                                  // FILE_SUPERSEDED
            else if (disposition == 2) info = 2;
            else if (disposition == 3) info = exists ? 1 : 2;
            else if (disposition == 4 || disposition == 5) info = exists ? 3 : 2;  // FILE_OVERWRITTEN
        }
    }
    if (h == INVALID_HANDLE_VALUE) {
        XNTSTATUS s = FromWin32(GetLastError());
        FileLog("NtCreateFile(%s) -> %s failed %08lx", xname.c_str(), host.c_str(), s);
        iosb->Status = s; iosb->Information = 0;
        return s;
    }
    XFile* f = new XFile;
    f->path = host; f->dir = isDir; f->readOnly = ro;
    { std::lock_guard<std::mutex> g(g_fileLock); g_files[h] = f; }
    *out = h;
    iosb->Status = X_STATUS_SUCCESS;
    iosb->Information = info;
    FileLog("NtCreateFile(%s) -> %s ok", xname.c_str(), host.c_str(), 0);
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtOpenFile(HANDLE* out, ACCESS_MASK access, XOBJECT_ATTRIBUTES* oa, XIO_STATUS_BLOCK* iosb, ULONG share, ULONG options)
{
    return NtCreateFile(out, access, oa, iosb, nullptr, 0, share, 1 /* FILE_OPEN */, options);
}

struct ApcCall { void* routine; void* ctx; XIO_STATUS_BLOCK* iosb; };
static void CALLBACK ApcTrampoline(ULONG_PTR p)
{
    ApcCall* a = (ApcCall*)p;
    typedef void (__stdcall *IoApc)(void*, XIO_STATUS_BLOCK*, ULONG);
    ((IoApc)a->routine)(a->ctx, a->iosb, 0);
    delete a;
}

static void Complete(HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb)
{
    if (ev) SetEvent(ev);
    if (apc) QueueUserAPC(ApcTrampoline, GetCurrentThread(), (ULONG_PTR) new ApcCall{ apc, apcCtx, iosb });
}

static bool UseCurrentPosition(LARGE_INTEGER* off) { return !off || (off->LowPart == 0xFFFFFFFE && off->HighPart == -1); }

XNTSTATUS __stdcall NtReadFile(HANDLE h, HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb, void* buf, ULONG len, LARGE_INTEGER* off)
{
    DWORD got = 0;
    BOOL ok;
    static bool trace = getenv("TOPSPIN_TRACE_IO") != nullptr;
    if (trace) {
        XFile* f = GetFile(h);
        Log("NtReadFile(%p %s, buf %p, len %lx, off %s%llx, ev %p, apc %p) ...", h, f ? f->path.c_str() : "?", buf, len,
            UseCurrentPosition(off) ? "cur " : "", UseCurrentPosition(off) ? 0ull : (unsigned long long)off->QuadPart, ev, apc);
    }
    if (UseCurrentPosition(off)) ok = ReadFile(h, buf, len, &got, nullptr);
    else { OVERLAPPED o = {}; o.Offset = off->LowPart; o.OffsetHigh = off->HighPart; ok = ReadFile(h, buf, len, &got, &o); }
    XNTSTATUS s = X_STATUS_SUCCESS;
    if (!ok) { DWORD e = GetLastError(); s = e == ERROR_HANDLE_EOF ? X_STATUS_END_OF_FILE : FromWin32(e); }
    else if (got == 0 && len > 0) s = X_STATUS_END_OF_FILE;
    iosb->Status = s; iosb->Information = got;
    Complete(ev, apc, apcCtx, iosb);
    return s;
}

XNTSTATUS __stdcall NtWriteFile(HANDLE h, HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb, const void* buf, ULONG len, LARGE_INTEGER* off)
{
    XFile* f = GetFile(h);
    if (f && f->readOnly) { iosb->Status = X_STATUS_ACCESS_DENIED; return X_STATUS_ACCESS_DENIED; }
    DWORD put = 0;
    BOOL ok;
    if (UseCurrentPosition(off)) ok = WriteFile(h, buf, len, &put, nullptr);
    else if (off->LowPart == 0xFFFFFFFF && off->HighPart == -1) { SetFilePointer(h, 0, nullptr, FILE_END); ok = WriteFile(h, buf, len, &put, nullptr); }
    else { OVERLAPPED o = {}; o.Offset = off->LowPart; o.OffsetHigh = off->HighPart; ok = WriteFile(h, buf, len, &put, &o); }
    XNTSTATUS s = ok ? X_STATUS_SUCCESS : FromWin32(GetLastError());
    iosb->Status = s; iosb->Information = put;
    Complete(ev, apc, apcCtx, iosb);
    return s;
}

static void FillTimes(LARGE_INTEGER* t, const FILETIME& c, const FILETIME& a, const FILETIME& w)
{
    t[0].LowPart = c.dwLowDateTime; t[0].HighPart = c.dwHighDateTime;
    t[1].LowPart = a.dwLowDateTime; t[1].HighPart = a.dwHighDateTime;
    t[2].LowPart = w.dwLowDateTime; t[2].HighPart = w.dwHighDateTime;
    t[3] = t[2];
}

static ULONG XAttrs(DWORD a) { return a & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_ARCHIVE) ? (a & 0x37) : FILE_ATTRIBUTE_NORMAL; }

XNTSTATUS __stdcall NtQueryInformationFile(HANDLE h, XIO_STATUS_BLOCK* iosb, void* info, ULONG len, ULONG cls)
{
    BY_HANDLE_FILE_INFORMATION bi;
    if (!GetFileInformationByHandle(h, &bi)) { iosb->Status = X_STATUS_INVALID_HANDLE; return X_STATUS_INVALID_HANDLE; }
    LARGE_INTEGER size; size.LowPart = bi.nFileSizeLow; size.HighPart = bi.nFileSizeHigh;
    LARGE_INTEGER alloc; alloc.QuadPart = (size.QuadPart + 0x3FFF) & ~0x3FFFLL;
    uint8_t* p = (uint8_t*)info;
    ULONG need = 0;
    switch (cls) {
    case 4:  // FileBasicInformation
        need = 40; if (len < need) break;
        FillTimes((LARGE_INTEGER*)p, bi.ftCreationTime, bi.ftLastAccessTime, bi.ftLastWriteTime);
        *(ULONG*)(p + 32) = XAttrs(bi.dwFileAttributes); *(ULONG*)(p + 36) = 0;
        break;
    case 5:  // FileStandardInformation
        need = 24; if (len < need) break;
        ((LARGE_INTEGER*)p)[0] = alloc; ((LARGE_INTEGER*)p)[1] = size;
        *(ULONG*)(p + 16) = 1; p[20] = 0; p[21] = (bi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        break;
    case 14: { // FilePositionInformation
        need = 8; if (len < need) break;
        LARGE_INTEGER zero = {}, pos; SetFilePointerEx(h, zero, &pos, FILE_CURRENT);
        *(LARGE_INTEGER*)p = pos;
        break;
    }
    case 34: // FileNetworkOpenInformation
        need = 56; if (len < need) break;
        FillTimes((LARGE_INTEGER*)p, bi.ftCreationTime, bi.ftLastAccessTime, bi.ftLastWriteTime);
        ((LARGE_INTEGER*)p)[4] = alloc; ((LARGE_INTEGER*)p)[5] = size;
        *(ULONG*)(p + 48) = XAttrs(bi.dwFileAttributes); *(ULONG*)(p + 52) = 0;
        break;
    default:
        Log("NtQueryInformationFile: unsupported class %lu", cls);
        iosb->Status = X_STATUS_INVALID_INFO_CLASS;
        return X_STATUS_INVALID_INFO_CLASS;
    }
    if (len < need) { iosb->Status = X_STATUS_BUFFER_TOO_SMALL; return X_STATUS_BUFFER_TOO_SMALL; }
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = need;
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtSetInformationFile(HANDLE h, XIO_STATUS_BLOCK* iosb, void* info, ULONG len, ULONG cls)
{
    XFile* f = GetFile(h);
    XNTSTATUS s = X_STATUS_SUCCESS;
    switch (cls) {
    case 14: { LARGE_INTEGER p = *(LARGE_INTEGER*)info; if (!SetFilePointerEx(h, p, nullptr, FILE_BEGIN)) s = X_STATUS_INVALID_PARAMETER; break; }
    case 20: { // FileEndOfFileInformation
        LARGE_INTEGER zero = {}, cur, eof = *(LARGE_INTEGER*)info;
        SetFilePointerEx(h, zero, &cur, FILE_CURRENT);
        SetFilePointerEx(h, eof, nullptr, FILE_BEGIN);
        if (!SetEndOfFile(h)) s = FromWin32(GetLastError());
        SetFilePointerEx(h, cur, nullptr, FILE_BEGIN);
        break;
    }
    case 19: break;  // FileAllocationInformation
    case 4:  break;  // FileBasicInformation (times/attributes) - ignored
    case 13: {       // FileDispositionInformation
        FILE_DISPOSITION_INFO d = { *(BOOLEAN*)info };
        if (!SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d)) s = FromWin32(GetLastError());
        break;
    }
    case 10: {       // FileRenameInformation { BOOLEAN Replace; HANDLE Root; OBJECT_STRING Name }
        uint8_t* p = (uint8_t*)info;
        XOBJECT_ATTRIBUTES oa = { *(HANDLE*)(p + 4), (XANSI_STRING*)(p + 8), 0 };
        std::string dst; bool ro, raw;
        if (!f || !ResolvePath(&oa, dst, ro, raw) || ro) { s = X_STATUS_ACCESS_DENIED; break; }
        if (!MoveFileExA(f->path.c_str(), dst.c_str(), p[0] ? MOVEFILE_REPLACE_EXISTING : 0)) s = FromWin32(GetLastError());
        else f->path = dst;
        break;
    }
    default:
        Log("NtSetInformationFile: unsupported class %lu", cls);
        s = X_STATUS_INVALID_INFO_CLASS;
    }
    iosb->Status = s; iosb->Information = 0;
    return s;
}

// Sectors per cluster of the volume holding `path`: cache partitions (X/Y/Z) are formatted by XAPI
// with its own cluster size, recorded in the FATX header of the partition image.
static ULONG VolumeSectorsPerCluster(const std::string& path)
{
    for (const char* v : { "\\X", "\\Y", "\\Z" }) {
        std::string root = g_dataDir + v;
        if (_strnicmp(path.c_str(), root.c_str(), root.size()) == 0 && (path.size() == root.size() || path[root.size()] == '\\')) {
            FILE* img = fopen((root + ".img").c_str(), "rb");
            uint8_t hdr[16] = {};
            if (img) { fread(hdr, 1, sizeof hdr, img); fclose(img); }
            if (memcmp(hdr, "FATX", 4) == 0 && *(uint32_t*)(hdr + 8)) return *(uint32_t*)(hdr + 8);
        }
    }
    return 32;   // 16 KB clusters, like the Xbox data partition
}

XNTSTATUS __stdcall NtQueryVolumeInformationFile(HANDLE h, XIO_STATUS_BLOCK* iosb, void* info, ULONG len, ULONG cls)
{
    XFile* f = GetFile(h);
    uint8_t* p = (uint8_t*)info;
    ULONG need = 0;
    memset(info, 0, len);
    switch (cls) {
    case 1:  // FileFsVolumeInformation
        need = 18; *(ULONG*)(p + 8) = 0x70707070; break;
    case 3:  // FileFsSizeInformation
        need = 24;
    {
        ULONG spc = f ? VolumeSectorsPerCluster(f->path) : 32;
        ULONGLONG total = 0x400000000ULL, freeBytes = 0x200000000ULL;   // 16 GB / 8 GB
        if (spc != 32) { total = 0x2EE00000ULL; freeBytes = 0x2E000000ULL; } // cache partition: 750 MB
        ((LARGE_INTEGER*)p)[0].QuadPart = (LONGLONG)(total / (spc * 512));
        ((LARGE_INTEGER*)p)[1].QuadPart = (LONGLONG)(freeBytes / (spc * 512));
        *(ULONG*)(p + 16) = spc; *(ULONG*)(p + 20) = 512;
        break;
    }
    case 4:  // FileFsDeviceInformation
        need = 8; *(ULONG*)p = (f && f->readOnly) ? 2 /* CD_ROM */ : 7 /* DISK */; break;
    case 5:  // FileFsAttributeInformation
        need = 16; *(ULONG*)(p + 4) = 42; *(ULONG*)(p + 8) = 4; memcpy(p + 12, "FATX", 4); break;
    default:
        Log("NtQueryVolumeInformationFile: unsupported class %lu", cls);
        iosb->Status = X_STATUS_INVALID_INFO_CLASS; return X_STATUS_INVALID_INFO_CLASS;
    }
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = need;
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtQueryFullAttributesFile(XOBJECT_ATTRIBUTES* oa, void* info)
{
    std::string host; bool ro, raw;
    if (!ResolvePath(oa, host, ro, raw)) return X_STATUS_OBJECT_PATH_NOT_FOUND;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(host.c_str(), GetFileExInfoStandard, &d)) return FromWin32(GetLastError());
    uint8_t* p = (uint8_t*)info;
    FillTimes((LARGE_INTEGER*)p, d.ftCreationTime, d.ftLastAccessTime, d.ftLastWriteTime);
    LARGE_INTEGER size; size.LowPart = d.nFileSizeLow; size.HighPart = d.nFileSizeHigh;
    ((LARGE_INTEGER*)p)[4].QuadPart = (size.QuadPart + 0x3FFF) & ~0x3FFFLL;
    ((LARGE_INTEGER*)p)[5] = size;
    *(ULONG*)(p + 48) = XAttrs(d.dwFileAttributes); *(ULONG*)(p + 52) = 0;
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtQueryDirectoryFile(HANDLE h, HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb, void* info, ULONG len,
                                         ULONG cls, XANSI_STRING* mask, BOOLEAN restart)
{
    XFile* f = GetFile(h);
    if (!f || !f->dir) { iosb->Status = X_STATUS_INVALID_HANDLE; return X_STATUS_INVALID_HANDLE; }
    if (cls != 1) Log("NtQueryDirectoryFile: class %lu", cls);
    WIN32_FIND_DATAA fd;
    bool first = false;
    if (restart || f->find == INVALID_HANDLE_VALUE || (mask && mask->Buffer)) {
        std::string m = mask && mask->Buffer ? std::string(mask->Buffer, mask->Length) : "*";
        if (f->find == INVALID_HANDLE_VALUE || restart || m != f->findMask) {
            if (f->find != INVALID_HANDLE_VALUE) FindClose(f->find);
            f->findMask = m;
            f->find = FindFirstFileA((f->path + "\\" + m).c_str(), &fd);
            if (f->find == INVALID_HANDLE_VALUE) { iosb->Status = X_STATUS_NO_SUCH_FILE; return X_STATUS_NO_SUCH_FILE; }
            first = true;
        }
    }
    for (;;) {
        if (!first && !FindNextFileA(f->find, &fd)) { iosb->Status = X_STATUS_NO_MORE_FILES; return X_STATUS_NO_MORE_FILES; }
        first = false;
        if (strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, "..")) break;
    }
    ULONG nameLen = (ULONG)strlen(fd.cFileName);
    if (len < 64 + nameLen) { iosb->Status = X_STATUS_BUFFER_OVERFLOW; return X_STATUS_BUFFER_OVERFLOW; }
    uint8_t* p = (uint8_t*)info;
    memset(p, 0, 64);
    FillTimes((LARGE_INTEGER*)(p + 8), fd.ftCreationTime, fd.ftLastAccessTime, fd.ftLastWriteTime);
    LARGE_INTEGER size; size.LowPart = fd.nFileSizeLow; size.HighPart = fd.nFileSizeHigh;
    ((LARGE_INTEGER*)(p + 40))->QuadPart = size.QuadPart;
    ((LARGE_INTEGER*)(p + 48))->QuadPart = (size.QuadPart + 0x3FFF) & ~0x3FFFLL;
    *(ULONG*)(p + 56) = XAttrs(fd.dwFileAttributes);
    *(ULONG*)(p + 60) = nameLen;
    memcpy(p + 64, fd.cFileName, nameLen);
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = 64 + nameLen;
    if (ev) SetEvent(ev);
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtFlushBuffersFile(HANDLE h, XIO_STATUS_BLOCK* iosb)
{
    FlushFileBuffers(h);
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = 0;
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtDeviceIoControlFile(HANDLE h, HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb, ULONG code,
                                          void* in, ULONG inLen, void* out, ULONG outLen)
{
    XFile* f = GetFile(h);
    Log("NtDeviceIoControlFile(%s, ioctl %08lx, in %lu, out %lu)", f ? f->path.c_str() : "?", code, inLen, outLen);
    if (out) memset(out, 0, outLen);
    if (code == 0x00070000 && out && outLen >= 24) {      // IOCTL_DISK_GET_DRIVE_GEOMETRY
        ULONG* g = (ULONG*)out; g[0] = 0x100000; g[1] = 0; g[2] = 12; g[3] = 16; g[4] = 63; g[5] = 512;
    }
    if (code == 0x00074004 && out && outLen >= 32) {      // IOCTL_DISK_GET_PARTITION_INFO
        uint8_t* p = (uint8_t*)out;
        int num = 0;
        if (f) { char c = f->path.empty() ? 0 : f->path[f->path.size() - 5]; num = c == 'X' ? 3 : c == 'Y' ? 4 : c == 'Z' ? 5 : 1; }
        ((LARGE_INTEGER*)p)[0].QuadPart = 0x00080000LL + (LONGLONG)(num - 3) * 0x2EE00000LL;  // StartingOffset
        ((LARGE_INTEGER*)p)[1].QuadPart = 0x2EE00000LL;                                     // 750 MB, like an Xbox cache partition
        *(ULONG*)(p + 16) = 0;                 // HiddenSectors
        *(ULONG*)(p + 20) = num;               // PartitionNumber
        p[24] = 0x0E; p[25] = 0; p[26] = 1; p[27] = 0;   // type, boot, recognized, rewrite
    }
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = outLen;
    if (ev) SetEvent(ev);
    return X_STATUS_SUCCESS;
}

XNTSTATUS __stdcall NtFsControlFile(HANDLE h, HANDLE ev, void* apc, void* apcCtx, XIO_STATUS_BLOCK* iosb, ULONG code,
                                    void* in, ULONG inLen, void* out, ULONG outLen)
{
    Log("NtFsControlFile(fsctl %08lx)", code);
    iosb->Status = X_STATUS_SUCCESS; iosb->Information = 0;
    if (ev) SetEvent(ev);
    return X_STATUS_SUCCESS;
}
