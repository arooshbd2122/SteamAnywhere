// SteamAnywhere.exe — invisible Steam overlay target, controlled entirely
// through launch arguments (Steam: right-click game -> Properties ->
// General -> Launch Options).
//
// ARGUMENTS (prefix with - or -- or /, value after = or :):
//
//   -monitor=all                Cover every monitor (default)
//   -monitor=primary            Cover only the primary monitor
//   -monitor=0,2                Cover only monitor indices 0 and 2
//                                (bounding box of the selected monitors —
//                                 one window can't cover disjoint regions)
//
//   -timer=1800                 Auto-close after this many seconds
//                                (default 0 = run forever, close manually
//                                 from Steam)
//
//   -fps=15                     Internal render loop rate, 1-60
//                                (default 15 — higher = more CPU, rarely
//                                 needed, only here in case some setup
//                                 needs a faster heartbeat for the hook)
//
//   -list-monitors               Show detected monitor indices + resolutions
//                                 in a messagebox, then exit (use this once
//                                 to figure out indices for -monitor=)
//
//   -log                         Write a small debug log to
//                                 %TEMP%\SteamAnywhere.log (what args were
//                                 parsed, device lost/reset events, etc.)
//
//   -help                        Show usage in a messagebox, then exit
//
//   -steam                       Required ONLY if the parent-process check
//                                 (below) can't confirm Steam launched this.
//                                 Add it to Launch Options if you ever see
//                                 the "must be run through Steam" popup
//                                 despite launching it from your Library.
//
// Example Steam Launch Options:
//   -monitor=0 -timer=7200 -log
//
// LAUNCH-SOURCE CHECK:
//   On start, this checks whether its parent process is steam.exe (Steam
//   launches games as direct child processes, so this is detectable via
//   the standard process snapshot APIs — no official API for it, but this
//   is the same technique overlay/launcher tools commonly rely on). If the
//   parent isn't steam.exe, a normal double-click shows a popup explaining
//   this is meant to run through Steam, then exits — it won't silently sit
//   there invisible if someone just clicks it by accident. If Steam ever
//   changes its launch mechanism and this check stops recognizing it, add
//   -steam to Launch Options to skip the check entirely.
//
// BUILD (MSVC Developer Command Prompt):
//   cl /O2 /MT /EHsc /std:c++17 dummy_overlay.cpp d3d9.lib user32.lib gdi32.lib shcore.lib shell32.lib psapi.lib /Fe:SteamAnywhere.exe /link /SUBSYSTEM:WINDOWS
//
// BUILD (MinGW-w64):
//   g++ dummy_overlay.cpp -o SteamAnywhere.exe -ld3d9 -lgdi32 -luser32 -lshcore -lshell32 -lpsapi -mwindows -O2 -static -std=c++17

#define NOMINMAX  // windows.h's own max/min macros break std::max/std::clamp below
#include <windows.h>
#include <d3d9.h>
#include <shellscalingapi.h>
#include <shellapi.h>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cwctype>
#include <tlhelp32.h>
#include <psapi.h>

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "psapi.lib")

// ---------------- config (parsed from launch args) ----------------

struct Config {
    std::wstring monitorSelector = L"all";  // "all" | "primary" | "0,2,..."
    int timerSeconds = 0;                   // 0 = never auto-close
    int fps = 15;
    bool logging = false;
    bool listMonitors = false;
    bool showHelp = false;
    bool skipLaunchCheck = false;  // -steam : bypass the parent-process check
};

static Config g_cfg;
static std::wofstream g_logFile;

static void Log(const std::wstring& msg) {
    if (!g_cfg.logging) return;
    if (!g_logFile.is_open()) {
        wchar_t tempPath[MAX_PATH];
        GetTempPathW(MAX_PATH, tempPath);
        std::wstring path = std::wstring(tempPath) + L"SteamAnywhere.log";
        g_logFile.open(path, std::ios::app);
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[32];
    swprintf_s(ts, L"[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    g_logFile << ts << msg << std::endl;
    g_logFile.flush();
}

// ---------------- argument parsing ----------------

static std::wstring StripPrefix(std::wstring tok) {
    while (!tok.empty() && (tok[0] == L'-' || tok[0] == L'/')) tok.erase(0, 1);
    return tok;
}

static void ParseArgs() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;

    for (int i = 1; i < argc; i++) {
        std::wstring tok = StripPrefix(argv[i]);
        size_t sep = tok.find_first_of(L"=:");
        std::wstring key = (sep == std::wstring::npos) ? tok : tok.substr(0, sep);
        std::wstring val = (sep == std::wstring::npos) ? L"" : tok.substr(sep + 1);

        std::transform(key.begin(), key.end(), key.begin(), ::towlower);

        if (key == L"monitor") {
            g_cfg.monitorSelector = val.empty() ? L"all" : val;
        } else if (key == L"timer") {
            try { g_cfg.timerSeconds = std::max(0, std::stoi(val)); } catch (...) {}
        } else if (key == L"fps") {
            try { g_cfg.fps = std::clamp(std::stoi(val), 1, 60); } catch (...) {}
        } else if (key == L"log") {
            g_cfg.logging = true;
        } else if (key == L"list-monitors" || key == L"listmonitors") {
            g_cfg.listMonitors = true;
        } else if (key == L"help" || key == L"h" || key == L"?") {
            g_cfg.showHelp = true;
        } else if (key == L"steam") {
            g_cfg.skipLaunchCheck = true;
        }
    }

    LocalFree(argv);
}

static void ShowHelp() {
    MessageBoxW(nullptr,
        L"SteamAnywhere — launch argument reference\n\n"
        L"-monitor=all          Cover every monitor (default)\n"
        L"-monitor=primary      Cover only the primary monitor\n"
        L"-monitor=0,2          Cover only monitor indices 0 and 2\n"
        L"-timer=1800           Auto-close after N seconds (0 = never, default)\n"
        L"-fps=15               Internal render rate, 1-60 (default 15)\n"
        L"-list-monitors        Show monitor indices + resolutions, then exit\n"
        L"-log                  Write debug log to %TEMP%\\SteamAnywhere.log\n"
        L"-help                 This screen\n\n"
        L"-steam                Skip the launched-by-Steam check\n\n"
        L"Set these in Steam: right-click SteamAnywhere -> Properties -> "
        L"General -> Launch Options.\n"
        L"Example: -monitor=0 -timer=7200 -log",
        L"SteamAnywhere — Help", MB_OK | MB_ICONINFORMATION);
}

// ---------------- monitor enumeration ----------------

struct MonitorEntry {
    RECT rect;
    bool isPrimary;
};

static std::vector<MonitorEntry> g_monitors;

static BOOL CALLBACK MonitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof(MONITORINFO);
    GetMonitorInfoW(hMon, &mi);
    MonitorEntry e;
    e.rect = mi.rcMonitor;
    e.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    g_monitors.push_back(e);
    return TRUE;
}

static void EnumerateMonitors() {
    g_monitors.clear();
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, 0);
    // Stable, predictable ordering: left-to-right, then top-to-bottom —
    // EnumDisplayMonitors' own order isn't guaranteed consistent run to run.
    std::sort(g_monitors.begin(), g_monitors.end(), [](const MonitorEntry& a, const MonitorEntry& b) {
        if (a.rect.left != b.rect.left) return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });
}

static void ShowMonitorList() {
    EnumerateMonitors();
    std::wstringstream ss;
    ss << L"Detected monitors (use these indices with -monitor=):\n\n";
    for (size_t i = 0; i < g_monitors.size(); i++) {
        const auto& m = g_monitors[i];
        ss << L"  " << i << L": " << (m.rect.right - m.rect.left) << L"x" << (m.rect.bottom - m.rect.top)
           << L" at (" << m.rect.left << L"," << m.rect.top << L")"
           << (m.isPrimary ? L"  [primary]" : L"") << L"\n";
    }
    MessageBoxW(nullptr, ss.str().c_str(), L"SteamAnywhere — Monitors", MB_OK | MB_ICONINFORMATION);
}

struct ScreenRect { int x, y, w, h; };

// Resolves -monitor= into the actual screen rect (bounding box) the
// window should cover.
static ScreenRect ResolveTargetRect() {
    EnumerateMonitors();

    if (g_monitors.empty()) {
        // Fallback: whatever GetSystemMetrics says the virtual desktop is.
        return { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                 GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN) };
    }

    std::vector<int> selected;

    if (g_cfg.monitorSelector == L"all") {
        for (size_t i = 0; i < g_monitors.size(); i++) selected.push_back((int)i);
    } else if (g_cfg.monitorSelector == L"primary") {
        for (size_t i = 0; i < g_monitors.size(); i++) {
            if (g_monitors[i].isPrimary) { selected.push_back((int)i); break; }
        }
        if (selected.empty()) selected.push_back(0);
    } else {
        // comma-separated indices, e.g. "0,2"
        std::wstringstream ss(g_cfg.monitorSelector);
        std::wstring item;
        while (std::getline(ss, item, L',')) {
            try {
                int idx = std::stoi(item);
                if (idx >= 0 && idx < (int)g_monitors.size()) selected.push_back(idx);
            } catch (...) {}
        }
        if (selected.empty()) selected.push_back(0); // bad input -> safe fallback
    }

    RECT bbox = g_monitors[selected[0]].rect;
    for (int idx : selected) {
        UnionRect(&bbox, &bbox, &g_monitors[idx].rect);
    }

    return { bbox.left, bbox.top, bbox.right - bbox.left, bbox.bottom - bbox.top };
}

// ---------------- launch-source check ----------------

// Finds this process's parent PID via a toolhelp snapshot. There's no
// official "GetParentProcess" API — this snapshot-walk is the standard
// technique every launcher/overlay tool uses for this.
static DWORD GetParentProcessId() {
    DWORD pid = GetCurrentProcessId();
    DWORD parentPid = 0;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                parentPid = pe.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return parentPid;
}

static std::wstring GetProcessExeName(DWORD pid) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return L"";

    wchar_t path[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc, 0, path, &size)) {
        std::wstring full(path);
        size_t slash = full.find_last_of(L"\\/");
        result = (slash == std::wstring::npos) ? full : full.substr(slash + 1);
    }
    CloseHandle(hProc);
    return result;
}

// Returns true if we're confident Steam launched this process directly.
static bool LaunchedByValidSource() {
    DWORD parentPid = GetParentProcessId();
    if (parentPid == 0) return false;

    std::wstring parentExe = GetProcessExeName(parentPid);
    std::transform(parentExe.begin(), parentExe.end(), parentExe.begin(), ::towlower);

    // Steam always spawns Non-Steam Game shortcuts as a direct child of
    // steam.exe itself.
    return parentExe == L"steam.exe";
}

static void ShowMustRunThroughSteamPopup() {
    MessageBoxW(nullptr,
        L"SteamAnywhere is meant to be launched through Steam, not run directly.\n\n"
        L"Add it as a Non-Steam Game (Steam -> Add a Game -> Add a Non-Steam "
        L"Game), enable 'Enable Steam Overlay' in its Properties, then launch "
        L"it from your Library.\n\n"
        L"If you ARE launching it through Steam and still see this message, "
        L"Steam may have changed how it starts games — add -steam to this "
        L"shortcut's Launch Options to skip this check entirely.",
        L"SteamAnywhere", MB_OK | MB_ICONINFORMATION);
}

// ---------------- overlay-hook diagnostic ----------------

// Steam injects GameOverlayRenderer(64).dll into any process it launches
// with overlay enabled. Checking for it tells us, definitively, whether
// Steam even attempted to hook this process — the single most useful
// fact when the overlay isn't showing up and we need to know if the
// problem is on Steam's side (never tried) or this exe's side (tried,
// something about our device/window stopped it from working).
static void LogOverlayHookStatus() {
    if (!g_cfg.logging) return;
    bool hooked = (GetModuleHandleW(L"GameOverlayRenderer64.dll") != nullptr)
               || (GetModuleHandleW(L"GameOverlayRenderer.dll") != nullptr);
    Log(hooked
        ? L"GameOverlayRenderer DLL detected in this process — Steam DID attempt to hook us."
        : L"GameOverlayRenderer DLL NOT found in this process — Steam never attempted to hook us. "
          L"Check: overlay enabled in Steam Settings > In-Game, 'Enable Steam Overlay' checked on "
          L"this shortcut's Properties, and that it was launched via Steam's Play button (not double-clicked).");
}

// ---------------- D3D9 state ----------------

static LPDIRECT3D9 g_pD3D = nullptr;
static LPDIRECT3DDEVICE9 g_pDevice = nullptr;
static HWND g_hwnd = nullptr;
static bool g_running = true;
static bool g_deviceLost = false;
static ScreenRect g_targetRect;

static bool CreateD3DDevice(HWND hwnd) {
    if (!g_pD3D) {
        g_pD3D = Direct3DCreate9(D3D_SDK_VERSION);
        if (!g_pD3D) return false;
    }

    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = hwnd;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    // IMMEDIATE, not ONE (vsync) — an invisible, alpha-0 layered window
    // often never gets scheduled for a vblank by DWM, which makes a
    // vsync-locked Present() block forever. We pace frames ourselves via
    // Sleep() in the main loop instead, so we don't depend on DWM's
    // compositing schedule for a window nothing is ever drawn to.
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;

    Log(L"Calling CreateDevice (HWVP)...");
    HRESULT hr = g_pD3D->CreateDevice(
        D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
        D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &g_pDevice);
    Log(L"CreateDevice (HWVP) returned hr=0x" + std::to_wstring((unsigned long)hr));

    if (FAILED(hr)) {
        Log(L"HWVP device creation failed, falling back to software VP");
        hr = g_pD3D->CreateDevice(
            D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &g_pDevice);
        Log(L"CreateDevice (software VP) returned hr=0x" + std::to_wstring((unsigned long)hr));
    }

    return SUCCEEDED(hr);
}

static void ReleaseD3DDevice() {
    if (g_pDevice) { g_pDevice->Release(); g_pDevice = nullptr; }
}

static bool RecoverDevice(HWND hwnd) {
    Log(L"Recovering D3D device");
    ReleaseD3DDevice();
    return CreateD3DDevice(hwnd);
}

// ---------------- window ----------------

static void RepositionToTargetRect(HWND hwnd) {
    g_targetRect = ResolveTargetRect();
    SetWindowPos(hwnd, HWND_TOPMOST, g_targetRect.x, g_targetRect.y,
                 g_targetRect.w, g_targetRect.h, SWP_NOACTIVATE);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            g_running = false;
            PostQuitMessage(0);
            return 0;

        case WM_ACTIVATE:
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_DISPLAYCHANGE:
            Log(L"WM_DISPLAYCHANGE received");
            RepositionToTargetRect(hwnd);
            g_deviceLost = true;
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                Log(L"Resume from sleep detected");
                g_deviceLost = true;
            }
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) { g_running = false; PostQuitMessage(0); }
            return 0;

        default:
            return DefWindowProc(hwnd, msg, wParam, lParam);
    }
}

static HWND CreateInvisibleTargetWindow(HINSTANCE hInstance) {
    const wchar_t* className = L"SteamAnywhereTarget";

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    g_targetRect = ResolveTargetRect();
    Log(L"Target rect resolved: x=" + std::to_wstring(g_targetRect.x) +
        L" y=" + std::to_wstring(g_targetRect.y) +
        L" w=" + std::to_wstring(g_targetRect.w) +
        L" h=" + std::to_wstring(g_targetRect.h));

    DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT
                  | WS_EX_TOPMOST | WS_EX_NOACTIVATE;

    Log(L"Calling CreateWindowExW...");
    HWND hwnd = CreateWindowExW(
        exStyle, className, L"SteamAnywhere",
        WS_POPUP,
        g_targetRect.x, g_targetRect.y, g_targetRect.w, g_targetRect.h,
        nullptr, nullptr, hInstance, nullptr
    );

    if (!hwnd) {
        Log(L"CreateWindowExW FAILED, GetLastError=" + std::to_wstring(GetLastError()));
        return nullptr;
    }
    Log(L"Window created successfully");

    SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
    Log(L"SetLayeredWindowAttributes done");
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    Log(L"ShowWindow done");
    return hwnd;
}

// ---------------- entry point ----------------

static int RunApp(HINSTANCE hInstance) {
    ParseArgs();

    if (g_cfg.showHelp) { ShowHelp(); return 0; }
    if (g_cfg.listMonitors) { ShowMonitorList(); return 0; }

    if (!g_cfg.skipLaunchCheck && !LaunchedByValidSource()) {
        ShowMustRunThroughSteamPopup();
        return 0;
    }

    Log(L"Starting with monitor=" + g_cfg.monitorSelector +
        L" timer=" + std::to_wstring(g_cfg.timerSeconds) +
        L" fps=" + std::to_wstring(g_cfg.fps));

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"SteamAnywhere_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        Log(L"Another instance is already running, exiting");
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    g_hwnd = CreateInvisibleTargetWindow(hInstance);
    if (!g_hwnd) {
        Log(L"Window creation failed, aborting");
        if (mutex) CloseHandle(mutex);
        return 1;
    }
    if (!CreateD3DDevice(g_hwnd)) {
        Log(L"D3D device creation failed (both HWVP and software VP), aborting");
        if (mutex) CloseHandle(mutex);
        return 1;
    }
    Log(L"D3D device created successfully, entering main loop");

    ULONGLONG startTick = GetTickCount64();
    ULONGLONG frameDelayMs = 1000 / (ULONGLONG)g_cfg.fps;
    bool hookCheckDone = false;
    bool firstPresentLogged = false;

    MSG msg = {};
    while (g_running) {
        // Give Steam ~3 seconds to inject its overlay DLL before we check
        // for it — injection isn't instantaneous.
        if (!hookCheckDone && (GetTickCount64() - startTick) >= 3000) {
            LogOverlayHookStatus();
            hookCheckDone = true;
        }
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = false;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!g_running) break;

        if (g_cfg.timerSeconds > 0) {
            ULONGLONG elapsedSec = (GetTickCount64() - startTick) / 1000;
            if (elapsedSec >= (ULONGLONG)g_cfg.timerSeconds) {
                Log(L"Timer elapsed, closing");
                break;
            }
        }

        if (g_deviceLost) {
            if (RecoverDevice(g_hwnd)) {
                g_deviceLost = false;
            } else {
                Sleep(500);
                continue;
            }
        }

        HRESULT hr = g_pDevice->TestCooperativeLevel();
        if (hr == D3DERR_DEVICENOTRESET) { g_deviceLost = true; continue; }
        if (hr == D3DERR_DEVICELOST) { Sleep(100); continue; }

        g_pDevice->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(0, 0, 0, 0), 1.0f, 0);
        g_pDevice->Present(nullptr, nullptr, nullptr, nullptr);

        if (!firstPresentLogged) {
            Log(L"First Present() call completed successfully");
            firstPresentLogged = true;
        }

        Sleep((DWORD)frameDelayMs);
    }

    Log(L"Shutting down");
    ReleaseD3DDevice();
    if (g_pD3D) { g_pD3D->Release(); g_pD3D = nullptr; }
    if (mutex) CloseHandle(mutex);
    if (g_logFile.is_open()) g_logFile.close();
    return 0;
}

// Kept as a plain function with no SEH of its own — MSVC won't allow
// __try to share a function with C++ objects that need unwinding
// (std::wstring, etc.), so everything past "we know the exception code"
// has to happen outside the __except block itself.
static int HandleCrash(DWORD exceptionCode) {
    wchar_t buf[128];
    swprintf_s(buf, L"CRASH caught, exception code=0x%08X", exceptionCode);
    g_cfg.logging = true; // force this one line out even if -log wasn't passed
    Log(buf);
    MessageBoxW(nullptr,
        L"SteamAnywhere crashed. A crash log was written to "
        L"%TEMP%\\SteamAnywhere.log — check it or share it for help.",
        L"SteamAnywhere — Crash", MB_OK | MB_ICONERROR);
    return 1;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    DWORD crashCode = 0;

    // Structured exception handling wrapper: if anything in RunApp hard
    // crashes (access violation, etc.) instead of failing gracefully, this
    // catches it so we see why instead of the process just vanishing.
    __try {
        return RunApp(hInstance);
    }
    __except (crashCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return HandleCrash(crashCode);
    }
}
