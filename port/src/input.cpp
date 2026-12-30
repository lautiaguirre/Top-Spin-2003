// Xbox controller API (XAPI XPP/XID) on top of Windows XInput and DirectInput (PlayStation and other HID pads).
// Replaces the title's statically linked USB stack: XInitDevices, XGetDevices, XGetDeviceChanges,
// XInputOpen/Close/GetState/SetState/GetCapabilities.
#include "core.h"
#include <Xinput.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <vector>
#include <stdio.h>
#include <math.h>

#pragma comment(lib, "xinput9_1_0.lib")
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "ole32.lib")

uint32_t XdkVariable(const char* name);
void HookImplement(const char* name, void* fn);

#pragma pack(push, 2)
struct XboxGamepad {               // XINPUT_GAMEPAD (Xbox)
    WORD  wButtons;                // DPAD_UP 1, DOWN 2, LEFT 4, RIGHT 8, START 0x10, BACK 0x20, LTHUMB 0x40, RTHUMB 0x80
    BYTE  bAnalogButtons[8];       // A, B, X, Y, BLACK, WHITE, LEFT_TRIGGER, RIGHT_TRIGGER
    SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
};
struct XboxState { DWORD dwPacketNumber; XboxGamepad Gamepad; };
struct XboxCapabilities { BYTE SubType; WORD Reserved; XboxGamepad In; WORD OutLeft, OutRight; };
#pragma pack(pop)

static const uintptr_t kHandleBase = 0x58500000;
static DWORD g_lastMask[8];
static DWORD g_packet[4];
static XboxGamepad g_lastPad[4];

static bool IsGamepadType(void* type) { return (uint32_t)(uintptr_t)type == XdkVariable("g_DeviceType_Gamepad"); }

// ------------------------------------------------------------------ physical controllers
// Ports 1-4 are filled with the PC's controllers: XInput pads (Xbox 360/One/Series and compatibles) and DirectInput
// pads (PlayStation 4/5 controllers, other HID gamepads), in connection order. A background thread polls them and
// keeps a snapshot per port in Xbox format; the title reads the snapshot (cheap, no device access on its threads).
// PlayStation layout -> Xbox: Cross = A, Circle = B, Square = X, Triangle = Y, L1 = White, R1 = Black, L2/R2 =
// analog triggers, Options = Start, Share / touchpad = Back, L3/R3 = stick clicks, sticks and d-pad as is.
struct PhysPad {
    int kind = 0;                    // 0 none, 1 XInput, 2 DirectInput
    DWORD xi = 0;                    // XInput user index
    GUID inst = {};                  // DirectInput instance
    IDirectInputDevice8W* dev = nullptr;
    bool sony = false;
    int fails = 0;
    char name[64] = {};
};
static PhysPad g_phys[4];            // by Xbox port
static XboxGamepad g_physState[4];
static SRWLOCK g_physLock = SRWLOCK_INIT;
static volatile LONG g_physMask;     // ports with a physical controller
static IDirectInput8W* g_di;
static HWND g_diWnd;

static void FreePort(int port)
{
    PhysPad& p = g_phys[port];
    if (p.kind) Log("input: controller on port %d disconnected (%s)", port + 1, p.name);
    if (p.dev) { p.dev->Unacquire(); p.dev->Release(); }
    p = PhysPad();
    memset(&g_physState[port], 0, sizeof g_physState[port]);
}
static int FreeSlot() { for (int i = 0; i < 4; i++) if (!g_phys[i].kind) return i; return -1; }

// XInput devices also show up in DirectInput: skip those (their raw input device name contains "IG_").
static bool IsXInputDevice(DWORD vidpid)
{
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || !n) return false;
    std::vector<RAWINPUTDEVICELIST> list(n);
    n = GetRawInputDeviceList(list.data(), &n, sizeof(RAWINPUTDEVICELIST));
    if (n == (UINT)-1) return false;
    for (UINT i = 0; i < n; i++) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        wchar_t name[512]; UINT len = 512;
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, name, &len) == (UINT)-1) continue;
        _wcsupr_s(name);
        if (!wcsstr(name, L"IG_")) continue;
        const wchar_t* v = wcsstr(name, L"VID_"); const wchar_t* pp = wcsstr(name, L"PID_");
        if (!v || !pp) continue;
        DWORD vid = wcstoul(v + 4, nullptr, 16), pid = wcstoul(pp + 4, nullptr, 16);
        if (MAKELONG(vid, pid) == vidpid) return true;
    }
    return false;
}

static BOOL CALLBACK EnumPad(LPCDIDEVICEINSTANCEW di, void*)
{
    for (auto& p : g_phys) if (p.kind == 2 && p.inst == di->guidInstance) return DIENUM_CONTINUE;   // already open
    DWORD vidpid = di->guidProduct.Data1;
    if (IsXInputDevice(vidpid)) return DIENUM_CONTINUE;
    int port = FreeSlot();
    if (port < 0) return DIENUM_STOP;
    IDirectInputDevice8W* dev = nullptr;
    if (FAILED(g_di->CreateDevice(di->guidInstance, &dev, nullptr))) return DIENUM_CONTINUE;
    dev->SetDataFormat(&c_dfDIJoystick2);
    dev->SetCooperativeLevel(g_diWnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
    DIPROPRANGE r = {}; r.diph.dwSize = sizeof r; r.diph.dwHeaderSize = sizeof r.diph; r.diph.dwHow = DIPH_DEVICE;
    r.lMin = -32768; r.lMax = 32767;
    dev->SetProperty(DIPROP_RANGE, &r.diph);   // every axis
    DIPROPDWORD dz = {}; dz.diph.dwSize = sizeof dz; dz.diph.dwHeaderSize = sizeof dz.diph; dz.diph.dwHow = DIPH_DEVICE; dz.dwData = 0;
    dev->SetProperty(DIPROP_DEADZONE, &dz.diph);   // raw values: the title applies its own dead zone
    dev->Acquire();
    PhysPad& p = g_phys[port];
    p.kind = 2; p.inst = di->guidInstance; p.dev = dev; p.sony = LOWORD(vidpid) == 0x054C;
    WideCharToMultiByte(CP_UTF8, 0, di->tszProductName, -1, p.name, sizeof p.name, nullptr, nullptr);
    Log("input: %s (VID %04x PID %04x, DirectInput%s) on port %d", p.name, LOWORD(vidpid), HIWORD(vidpid), p.sony ? ", PlayStation layout" : "", port + 1);
    return DIENUM_CONTINUE;
}

static SHORT Axis(LONG v) { return (SHORT)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
static SHORT AxisInv(LONG v) { LONG w = -v - 1; return Axis(w); }   // DirectInput Y grows downwards, Xbox upwards
static BYTE Trigger(LONG v) { LONG t = (v + 32768) >> 8; return (BYTE)(t < 0 ? 0 : t > 255 ? 255 : t); }

// Radial dead zone (PlayStation sticks rest a few percent off centre; Xbox pads report clean zeros sooner)
static void DeadZone(SHORT& x, SHORT& y)
{
    const double dz = 3500;
    double fx = x, fy = y, m = sqrt(fx * fx + fy * fy);
    if (m < dz) { x = y = 0; return; }
    double k = (m - dz) / (32767.0 - dz) / m * 32767.0;
    fx *= k; fy *= k;
    x = (SHORT)(fx > 32767 ? 32767 : fx < -32768 ? -32768 : fx);
    y = (SHORT)(fy > 32767 ? 32767 : fy < -32768 ? -32768 : fy);
}

static bool PollDirectInput(PhysPad& p, XboxGamepad& g)
{
    if (FAILED(p.dev->Poll())) { p.dev->Acquire(); p.dev->Poll(); }
    DIJOYSTATE2 j;
    HRESULT hr = p.dev->GetDeviceState(sizeof j, &j);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) { p.dev->Acquire(); hr = p.dev->GetDeviceState(sizeof j, &j); }
    if (FAILED(hr)) return false;
    memset(&g, 0, sizeof g);
    auto btn = [&](int i) { return (j.rgbButtons[i] & 0x80) != 0; };
    DWORD pov = j.rgdwPOV[0];
    if (LOWORD(pov) != 0xFFFF) {   // hundredths of a degree, clockwise from up
        if (pov >= 31500 || pov <= 4500) g.wButtons |= 1;
        if (pov >= 4500 && pov <= 13500) g.wButtons |= 8;
        if (pov >= 13500 && pov <= 22500) g.wButtons |= 2;
        if (pov >= 22500 && pov <= 31500) g.wButtons |= 4;
    }
    g.sThumbLX = Axis(j.lX); g.sThumbLY = AxisInv(j.lY);
    if (p.sony) {
        // DualShock 4 / DualSense: 0 Square 1 Cross 2 Circle 3 Triangle 4 L1 5 R1 6 L2 7 R2 8 Share 9 Options
        // 10 L3 11 R3 12 PS 13 touchpad; right stick Z / Rz, analog triggers Rx (L2) / Ry (R2)
        g.bAnalogButtons[0] = btn(1) ? 255 : 0;   // A = Cross
        g.bAnalogButtons[1] = btn(2) ? 255 : 0;   // B = Circle
        g.bAnalogButtons[2] = btn(0) ? 255 : 0;   // X = Square
        g.bAnalogButtons[3] = btn(3) ? 255 : 0;   // Y = Triangle
        g.bAnalogButtons[4] = btn(5) ? 255 : 0;   // Black = R1
        g.bAnalogButtons[5] = btn(4) ? 255 : 0;   // White = L1
        g.bAnalogButtons[6] = Trigger(j.lRx);     // L2
        g.bAnalogButtons[7] = Trigger(j.lRy);     // R2
        if (btn(6) && !g.bAnalogButtons[6]) g.bAnalogButtons[6] = 255;   // digital fallback (drivers without the axes)
        if (btn(7) && !g.bAnalogButtons[7]) g.bAnalogButtons[7] = 255;
        if (btn(9)) g.wButtons |= 0x10;                 // Start = Options
        if (btn(8) || btn(13)) g.wButtons |= 0x20;      // Back = Share / touchpad
        if (btn(10)) g.wButtons |= 0x40;
        if (btn(11)) g.wButtons |= 0x80;
        g.sThumbRX = Axis(j.lZ); g.sThumbRY = AxisInv(j.lRz);
    } else {
        // generic HID gamepad, common Xbox-like order: 0 A 1 B 2 X 3 Y 4 LB 5 RB 6 Back 7 Start 8 LS 9 RS;
        // right stick Rx / Ry, triggers on Z (shared axis) or buttons 10 / 11
        for (int i = 0; i < 4; i++) g.bAnalogButtons[i] = btn(i) ? 255 : 0;
        g.bAnalogButtons[4] = btn(5) ? 255 : 0;
        g.bAnalogButtons[5] = btn(4) ? 255 : 0;
        if (btn(6)) g.wButtons |= 0x20;
        if (btn(7)) g.wButtons |= 0x10;
        if (btn(8)) g.wButtons |= 0x40;
        if (btn(9)) g.wButtons |= 0x80;
        g.sThumbRX = Axis(j.lRx); g.sThumbRY = AxisInv(j.lRy);
        if (j.lZ > 4000) g.bAnalogButtons[6] = (BYTE)((j.lZ >> 7) & 255);
        if (j.lZ < -4000) g.bAnalogButtons[7] = (BYTE)(((-j.lZ) >> 7) & 255);
        if (btn(10)) g.bAnalogButtons[6] = 255;
        if (btn(11)) g.bAnalogButtons[7] = 255;
    }
    DeadZone(g.sThumbLX, g.sThumbLY);
    DeadZone(g.sThumbRX, g.sThumbRY);
    for (int t = 6; t < 8; t++) if (g.bAnalogButtons[t] < 8) g.bAnalogButtons[t] = 0;
    return true;
}

static void FromXInput(const XINPUT_GAMEPAD& p, XboxGamepad& g)
{
    WORD b = p.wButtons;
    g.wButtons = (b & XINPUT_GAMEPAD_DPAD_UP ? 1 : 0) | (b & XINPUT_GAMEPAD_DPAD_DOWN ? 2 : 0) |
                 (b & XINPUT_GAMEPAD_DPAD_LEFT ? 4 : 0) | (b & XINPUT_GAMEPAD_DPAD_RIGHT ? 8 : 0) |
                 (b & XINPUT_GAMEPAD_START ? 0x10 : 0) | (b & XINPUT_GAMEPAD_BACK ? 0x20 : 0) |
                 (b & XINPUT_GAMEPAD_LEFT_THUMB ? 0x40 : 0) | (b & XINPUT_GAMEPAD_RIGHT_THUMB ? 0x80 : 0);
    g.bAnalogButtons[0] = b & XINPUT_GAMEPAD_A ? 255 : 0;
    g.bAnalogButtons[1] = b & XINPUT_GAMEPAD_B ? 255 : 0;
    g.bAnalogButtons[2] = b & XINPUT_GAMEPAD_X ? 255 : 0;
    g.bAnalogButtons[3] = b & XINPUT_GAMEPAD_Y ? 255 : 0;
    g.bAnalogButtons[4] = b & XINPUT_GAMEPAD_RIGHT_SHOULDER ? 255 : 0;   // Black
    g.bAnalogButtons[5] = b & XINPUT_GAMEPAD_LEFT_SHOULDER ? 255 : 0;    // White
    g.bAnalogButtons[6] = p.bLeftTrigger;
    g.bAnalogButtons[7] = p.bRightTrigger;
    g.sThumbLX = p.sThumbLX; g.sThumbLY = p.sThumbLY; g.sThumbRX = p.sThumbRX; g.sThumbRY = p.sThumbRY;
}

static DWORD WINAPI PadThread(void*)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // DirectInput needs a top-level window of this process for the cooperative level (never shown)
    WNDCLASSW wc = {}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"TopSpinInput";
    RegisterClassW(&wc);
    g_diWnd = CreateWindowW(wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, (void**)&g_di, nullptr))) {
        Log("input: DirectInput not available (only XInput controllers)");
        g_di = nullptr;
    }
    DWORD lastEnum = 0, lastXiScan = 0;
    for (DWORD tick = 0;; tick++) {
        DWORD now = GetTickCount();
        XboxGamepad st[4] = {};
        bool scanXi = now - lastXiScan >= 1000;   // XInputGetState on empty slots is slow: probe them once a second
        if (scanXi) lastXiScan = now;
        AcquireSRWLockExclusive(&g_physLock);
        // XInput: open slots, new pads
        for (DWORD i = 0; i < 4; i++) {
            int port = -1;
            for (int k = 0; k < 4; k++) if (g_phys[k].kind == 1 && g_phys[k].xi == i) port = k;
            if (port < 0 && !scanXi) continue;
            XINPUT_STATE s;
            if (XInputGetState(i, &s) == ERROR_SUCCESS) {
                if (port < 0 && (port = FreeSlot()) >= 0) {
                    g_phys[port].kind = 1; g_phys[port].xi = i; sprintf(g_phys[port].name, "XInput controller %lu", i + 1);
                    Log("input: XInput controller %lu on port %d", i + 1, port + 1);
                }
                if (port >= 0) FromXInput(s.Gamepad, st[port]);
            } else if (port >= 0) FreePort(port);
        }
        // DirectInput: poll; new devices every 2 s
        for (int k = 0; k < 4; k++) {
            if (g_phys[k].kind != 2) continue;
            if (PollDirectInput(g_phys[k], st[k])) g_phys[k].fails = 0;
            else if (++g_phys[k].fails > 100) FreePort(k);   // unplugged
        }
        if (g_di && now - lastEnum >= 2000) {
            lastEnum = now;
            g_di->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumPad, nullptr, DIEDFL_ATTACHEDONLY);
        }
        LONG mask = 0;
        static bool padLog = getenv("TOPSPIN_PADLOG") != nullptr;   // diagnostics: every change of a physical pad
        for (int k = 0; k < 4; k++) if (g_phys[k].kind) {
            mask |= 1 << k;
            const XboxGamepad& n = st[k];
            if (padLog && memcmp(&n, &g_physState[k], sizeof n))
                Log("pad%d: buttons %02x A%u B%u X%u Y%u Bk%u Wh%u LT%u RT%u L(%d,%d) R(%d,%d)", k + 1, n.wButtons, n.bAnalogButtons[0], n.bAnalogButtons[1],
                    n.bAnalogButtons[2], n.bAnalogButtons[3], n.bAnalogButtons[4], n.bAnalogButtons[5], n.bAnalogButtons[6], n.bAnalogButtons[7],
                    n.sThumbLX, n.sThumbLY, n.sThumbRX, n.sThumbRY);
            g_physState[k] = n;
        }
        ReleaseSRWLockExclusive(&g_physLock);
        InterlockedExchange(&g_physMask, mask);
        Sleep(4);
    }
}

static bool PhysState(int port, XboxGamepad& g)
{
    AcquireSRWLockShared(&g_physLock);
    bool ok = g_phys[port].kind != 0;
    if (ok) g = g_physState[port];
    ReleaseSRWLockShared(&g_physLock);
    return ok;
}

// Like real hardware, controllers are enumerated a moment after XInitDevices: they show up as insertions
// through XGetDeviceChanges (the menus activate a pad on that event, not on XGetDevices).
// Pads always appear through an insertion event of XGetDeviceChanges (Game.xbe opens the ports of the match only
// on that event: reporting them already present in XGetDevices makes it ask to "reconnect the controller to
// port 2"). After an XBE relaunch the pads were enumerated already, so the event comes sooner (300 ms).
static DWORD g_initTick;
bool g_relaunched;   // set by KernelSetLaunchData
static DWORD ConnectedMask()
{
    if (!g_initTick || GetTickCount() - g_initTick < (g_relaunched ? 300u : 1500u)) return 0;
    DWORD mask = (DWORD)g_physMask;
    // Keyboard: port 1 always works (alone or together with the controller on port 1).
    mask |= 1;
    // Tests: TOPSPIN_PADS=N simulates N connected pads (ports without a real pad are driven by scripts only).
    static int sim = getenv("TOPSPIN_PADS") ? atoi(getenv("TOPSPIN_PADS")) : 0;
    for (int i = 0; i < sim && i < 4; i++) mask |= 1u << i;
    return mask;
}

static int PortOf(HANDLE h)
{
    uintptr_t v = (uintptr_t)h;
    return (v >= kHandleBase && v < kHandleBase + 4) ? (int)(v - kHandleBase) : -1;
}

static void __stdcall X_XInitDevices(DWORD count, void* types)
{
    static bool started;
    if (!started) { started = true; CreateThread(nullptr, 0, PadThread, nullptr, 0, nullptr); }
    g_initTick = GetTickCount();
    Log("XInitDevices(%lu) -> XInput + DirectInput", count);
}

static DWORD __stdcall X_XGetDevices(void* type)
{
    if (!IsGamepadType(type)) return 0;   // memory units, IR dongle, ...: none
    DWORD m = ConnectedMask();
    static int n; if (n++ < 5) Log("XGetDevices -> %lx", m);
    g_lastMask[0] = m;
    return m;
}

static BOOL __stdcall X_XGetDeviceChanges(void* type, DWORD* ins, DWORD* rem)
{
    *ins = *rem = 0;
    static int calls; if (calls++ < 3) Log("XGetDeviceChanges call #%d (type %p gamepad %d)", calls, type, IsGamepadType(type));
    if (!IsGamepadType(type)) return FALSE;
    DWORD m = ConnectedMask();
    *ins = m & ~g_lastMask[0];
    *rem = g_lastMask[0] & ~m;
    if (*ins || *rem) Log("XGetDeviceChanges: inserted %lx removed %lx", *ins, *rem);
    g_lastMask[0] = m;
    return (*ins || *rem) ? TRUE : FALSE;
}

static HANDLE __stdcall X_XInputOpen(void* type, DWORD port, DWORD slot, void* poll)
{
    if (!IsGamepadType(type) || port > 3 || !(ConnectedMask() & (1u << port))) {
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return nullptr;
    }
    Log("XInputOpen(port %lu)", port);
    return (HANDLE)(kHandleBase + port);
}

static void __stdcall X_XInputClose(HANDLE h) { Log("XInputClose(port %d)", PortOf(h)); }

static void Keyboard(XboxGamepad& g)
{
    // keyboard only counts while the game window has focus
    bool GfxHasFocus();
    bool focus = GfxHasFocus();
    auto k = [focus](int vk) { return focus && (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (k(VK_UP)) g.wButtons |= 1;
    if (k(VK_DOWN)) g.wButtons |= 2;
    if (k(VK_LEFT)) g.wButtons |= 4;
    if (k(VK_RIGHT)) g.wButtons |= 8;
    if (k(VK_RETURN)) g.wButtons |= 0x10;
    if (k(VK_BACK) || k(VK_ESCAPE)) g.wButtons |= 0x20;
    const int keys[8] = { 'Z', 'X', 'A', 'S', 'C', 'D', 'Q', 'E' };   // A B X Y Black White LT RT
    for (int i = 0; i < 8; i++) if (k(keys[i])) g.bAnalogButtons[i] = 255;
    if (k('J')) g.sThumbLX = -32767;
    if (k('L')) g.sThumbLX = 32767;
    if (k('I')) g.sThumbLY = 32767;
    if (k('K')) g.sThumbLY = -32767;
}

// Scripted input for automated tests: TOPSPIN_INPUT_<MODULE> (e.g. TOPSPIN_INPUT_MENU for TopSpin(Menu).xbe)
// = "ms:BUTTON,ms:BUTTON,..." - each button is held for 150 ms at that time (ms since the first poll).
// Buttons: START BACK A B X Y UP DOWN LEFT RIGHT BLACK WHITE LT RT.
// Item syntax: <at>[+<hold>][~<end>/<period>]:<BUTTON>[+<BUTTON>...]   (times in ms; end 0 = forever)
//   e.g. "8000:START"  "9000+2000:SL"  "20000~0/700:A"  "20000~0/1500+600:RND"
// Extra buttons: SL SR SU SD (left stick), RND (random stick direction, changes every press).
// The value may be "@<file>" (script read from a text file; newlines work as commas, '#' starts a comment).
// From the second process of a module in a test run (XBE relaunch) TOPSPIN_INPUT_<MODULE><n> is used instead
// (e.g. TOPSPIN_INPUT_MENU2 after the match), so the first script is not replayed.
// Port 2..4 scripts: TOPSPIN_INPUT_<MODULE>[n]_P2 .. _P4 (same syntax, same time base).
struct ScriptPress { DWORD at, hold, end, period; std::string button; };
static std::vector<ScriptPress> g_scripts[4];
static DWORD g_scriptStart;
static DWORD g_holdMs = getenv("TOPSPIN_INPUT_HOLD") ? atoi(getenv("TOPSPIN_INPUT_HOLD")) : 150;
static void LoadScript(int port)
{
    static bool loaded[4];
    if (loaded[port]) return;
    loaded[port] = true;
    std::vector<ScriptPress>& g_script = g_scripts[port];
    std::string mod = TestModule();
    for (auto& c : mod) c = (char)toupper((unsigned char)c);
    std::string var = "TOPSPIN_INPUT_" + mod;
    if (TestInstance() > 1) var += std::to_string(TestInstance());
    if (port) var += "_P" + std::to_string(port + 1);
    const char* v = getenv(var.c_str());
    if (!v) return;
    std::string s = v;
    if (!s.empty() && s[0] == '@') {
        std::string text;
        if (FILE* f = fopen(s.c_str() + 1, "r")) {
            char line[1024];
            while (fgets(line, sizeof line, f)) { char* h = strchr(line, '#'); if (h) *h = 0; text += line; text += ','; }
            fclose(f);
        } else Log("input script file %s not found", s.c_str() + 1);
        s = text;
    }
    for (auto& c : s) if (c == '\n' || c == '\r' || c == ' ' || c == '\t') c = ',';
    size_t pos = 0;
    while (pos < s.size()) {
        size_t comma = s.find(',', pos); if (comma == std::string::npos) comma = s.size();
        std::string item = s.substr(pos, comma - pos);
        pos = comma + 1;
        size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        ScriptPress p = { 0, g_holdMs, 0, 0, item.substr(colon + 1) };
        const char* q = item.c_str();
        char* e;
        p.at = strtoul(q, &e, 10);
        if (*e == '+') p.hold = strtoul(e + 1, &e, 10);
        if (*e == '~') {
            p.end = strtoul(e + 1, &e, 10);
            if (*e == '/') p.period = strtoul(e + 1, &e, 10);
            if (*e == '+') p.hold = strtoul(e + 1, &e, 10);
            if (!p.end) p.end = 0xFFFFFFFF;
        }
        g_script.push_back(p);
    }
    Log("input script %s: %u items", var.c_str(), (unsigned)g_script.size());
}
static void ApplyButton(XboxGamepad& g, const std::string& b, DWORD seed)
{
    if (b == "UP") g.wButtons |= 1; else if (b == "DOWN") g.wButtons |= 2; else if (b == "LEFT") g.wButtons |= 4;
    else if (b == "RIGHT") g.wButtons |= 8; else if (b == "START") g.wButtons |= 0x10; else if (b == "BACK") g.wButtons |= 0x20;
    else if (b == "A") g.bAnalogButtons[0] = 255; else if (b == "B") g.bAnalogButtons[1] = 255;
    else if (b == "X") g.bAnalogButtons[2] = 255; else if (b == "Y") g.bAnalogButtons[3] = 255;
    else if (b == "BLACK") g.bAnalogButtons[4] = 255; else if (b == "WHITE") g.bAnalogButtons[5] = 255;
    else if (b == "LT") g.bAnalogButtons[6] = 255; else if (b == "RT") g.bAnalogButtons[7] = 255;
    else if (b == "SL") g.sThumbLX = -32767; else if (b == "SR") g.sThumbLX = 32767;
    else if (b == "SU") g.sThumbLY = 32767; else if (b == "SD") g.sThumbLY = -32767;
    else if (b.compare(0, 4, "BOT_") == 0) {            // test bot of djokovic.cpp (TOPSPIN_SHOTLOG, TOPSPIN_SHOTBOT): "BOT_" + button
        int DjokovicTestBot(short& lx, short& ly);
        if (int k = DjokovicTestBot(g.sThumbLX, g.sThumbLY)) ApplyButton(g, k == 2 ? "A" : b.substr(4), seed);
    }
    else if (b == "RND") {
        static const short dx[9] = { 0, 1, 1, 0, -1, -1, -1, 0, 1 }, dy[9] = { 0, 0, 1, 1, 1, 0, -1, -1, -1 };
        DWORD r = (seed * 2654435761u) >> 16;
        g.sThumbLX = (SHORT)(dx[r % 9] * 32767); g.sThumbLY = (SHORT)(dy[r % 9] * 32767);
    }
}
static void Script(XboxGamepad& g, int port)
{
    LoadScript(port);
    const std::vector<ScriptPress>& g_script = g_scripts[port];
    if (g_script.empty()) return;
    if (!g_scriptStart) g_scriptStart = GetTickCount();
    DWORD t = GetTickCount() - g_scriptStart;
    static DWORD calls; calls++;
    for (auto& p : g_script) {
        if (t < p.at) continue;
        DWORD k = 0, start = p.at;
        if (p.period) {
            if (t >= p.end) continue;
            k = (t - p.at) / p.period;
            start = p.at + k * p.period;
        }
        if (t >= start + p.hold) continue;
        static const ScriptPress* lastLoggedP[4]; static DWORD lastKP[4];
        const ScriptPress*& lastLogged = lastLoggedP[port]; DWORD& lastK = lastKP[port];
        if (!p.period && lastLogged != &p) { lastLogged = &p; Log("input script P%d: %s at %lu ms (poll #%lu)", port + 1, p.button.c_str(), t, calls); }
        else if (p.period && (lastLogged != &p || lastK != k) && k % 50 == 0) { lastLogged = &p; lastK = k; Log("input script P%d: %s repeat #%lu at %lu ms", port + 1, p.button.c_str(), k, t); }
        size_t s = 0;
        while (s <= p.button.size()) {
            size_t plus = p.button.find('+', s); if (plus == std::string::npos) plus = p.button.size();
            ApplyButton(g, p.button.substr(s, plus - s), k * 7919 + p.at + port * 131);
            s = plus + 1;
        }
    }
}

static DWORD __stdcall X_XInputGetState(HANDLE h, XboxState* out)
{
    int port = PortOf(h);
    if (port < 0) return ERROR_DEVICE_NOT_CONNECTED;
    XboxGamepad g = {};
    if (!PhysState(port, g) && !(ConnectedMask() & (1u << port))) return ERROR_DEVICE_NOT_CONNECTED;
    if (port == 0) Keyboard(g);   // the keyboard adds to the controller on port 1
    Script(g, port);
    void DelPotroPad(int port, uint8_t* buttons);
    DelPotroPad(port, g.bAnalogButtons);   // delpotro.cpp: takes the second RT / R2 press
    if (memcmp(&g, &g_lastPad[port], sizeof g) != 0) { g_packet[port]++; g_lastPad[port] = g; }
    out->dwPacketNumber = g_packet[port];
    out->Gamepad = g;
    return ERROR_SUCCESS;
}

static DWORD __stdcall X_XInputSetState(HANDLE h, uint8_t* feedback)
{
    int port = PortOf(h);
    if (port < 0) return ERROR_DEVICE_NOT_CONNECTED;
    // XINPUT_FEEDBACK: header { DWORD dwStatus; HANDLE hEvent; BYTE Reserved[58]; } then { WORD left, right }
    XINPUT_VIBRATION v = { *(WORD*)(feedback + 66), *(WORD*)(feedback + 68) };
    AcquireSRWLockShared(&g_physLock);
    if (g_phys[port].kind == 1) XInputSetState(g_phys[port].xi, &v);   // rumble: XInput pads only
    ReleaseSRWLockShared(&g_physLock);
    *(DWORD*)feedback = ERROR_SUCCESS;
    HANDLE ev = *(HANDLE*)(feedback + 4);
    if (ev) SetEvent(ev);
    return ERROR_IO_PENDING;
}

static DWORD __stdcall X_XInputGetCapabilities(HANDLE h, XboxCapabilities* caps)
{
    if (PortOf(h) < 0) return ERROR_DEVICE_NOT_CONNECTED;
    memset(caps, 0, sizeof *caps);
    caps->SubType = 1;   // XINPUT_DEVSUBTYPE_GC_GAMEPAD
    caps->In.wButtons = 0xFF;
    memset(caps->In.bAnalogButtons, 0xFF, 8);
    caps->In.sThumbLX = caps->In.sThumbLY = caps->In.sThumbRX = caps->In.sThumbRY = (SHORT)0xFFFF;
    caps->OutLeft = caps->OutRight = 0xFFFF;
    return ERROR_SUCCESS;
}

void InputRegister()
{
    HookImplement("XInitDevices", (void*)&X_XInitDevices);
    HookImplement("XGetDevices", (void*)&X_XGetDevices);
    HookImplement("XGetDeviceChanges", (void*)&X_XGetDeviceChanges);
    HookImplement("XInputOpen", (void*)&X_XInputOpen);
    HookImplement("XInputClose", (void*)&X_XInputClose);
    HookImplement("XInputGetState", (void*)&X_XInputGetState);
    HookImplement("XInputSetState", (void*)&X_XInputSetState);
    HookImplement("XInputGetCapabilities", (void*)&X_XInputGetCapabilities);
}
