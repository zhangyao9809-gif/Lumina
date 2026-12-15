// Lumina — entry point, PerMonitorV2 DPI init, single-instance guard, self-test CLI, message loop
#include "app.h"
#include <cstdio>

static void EnablePerMonitorDpi() {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        using Fn = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(u32, "SetProcessDpiAwarenessContext")));
        if (fn && fn((HANDLE)-4 /*DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2*/)) return;
    }
    SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);
}

// Nothing here reads the "terminate called after..." text; this keeps the C++ demangler out of the exe
namespace __gnu_cxx { void __verbose_terminate_handler() { abort(); } }

#ifdef LUMINA_TEST
static void WriteLogFile(const std::wstring& path, const std::wstring& log) {
    std::string u8 = WToU8(log);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, u8.data(), (DWORD)u8.size(), &wr, nullptr);
        CloseHandle(h);
    }
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(out, u8.data(), (DWORD)u8.size(), &wr, nullptr);
    }
}

static bool TestHotkeysAndPresets(std::wstring& log) {
    Settings saved = g.s;
    PresetHotkeys(false);
    if (HotkeyText(g.s.hk[HK_REGION]) != L"Ctrl + Shift + A" ||
        HotkeyText(g.s.hk[HK_WINDOW]) != L"Ctrl + Shift + W" ||
        HotkeyText(g.s.hk[HK_FULL]) != L"Ctrl + Shift + F" ||
        HotkeyText(g.s.hk[HK_SCROLL]) != L"Ctrl + Shift + L" ||
        HotkeyText(g.s.hk[HK_RECORD]) != L"Ctrl + Shift + R" ||
        HotkeyText(g.s.hk[HK_REC_WIN]) != L"Ctrl + Alt + W" ||
        HotkeyText(g.s.hk[HK_REC_REG]) != L"Ctrl + Alt + A" ||
        HotkeyText(g.s.hk[HK_PAUSE]) != L"Ctrl + Alt + P") {
        g.s = saved;
        log += L"[FAIL] Default UI hotkey preset mismatch\n";
        return false;
    }
    PresetHotkeys(true);
    if (HotkeyText(g.s.hk[HK_REGION]) != L"Ctrl + Alt + S" ||
        HotkeyText(g.s.hk[HK_FULL]) != L"Ctrl + Alt + F" ||
        HotkeyText(g.s.hk[HK_RECORD]) != L"Ctrl + Alt + R" ||
        HotkeyText(g.s.hk[HK_REC_WIN]) != L"Ctrl + Alt + W" ||
        HotkeyText(g.s.hk[HK_REC_REG]) != L"Ctrl + Alt + A" ||
        HotkeyText(g.s.hk[HK_PAUSE]) != L"Ctrl + Alt + P") {
        g.s = saved;
        log += L"[FAIL] Classic hotkey preset mismatch\n";
        return false;
    }
    g.s = saved;
    log += L"[PASS] Hotkey presets & formatting verified\n";
    return true;
}
#endif

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    g.hinst = hInst;
    EnablePerMonitorDpi();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring mode, outDir;
    bool autoStartLaunch = false;
    for (int i = 1; i < argc; i++) {
#ifdef LUMINA_TEST
        if (!wcsncmp(argv[i], L"--", 2) && wcscmp(argv[i], L"--autostart") && i + 1 < argc) {
            mode = argv[i];
            outDir = g.testDir = argv[++i];
            continue;
        }
#endif
        if (!wcscmp(argv[i], L"--autostart")) {
            autoStartLaunch = true;
        }
    }
    if (argv) LocalFree(argv);

    if (mode.empty()) {
        HANDLE mtx = CreateMutexW(nullptr, FALSE, L"Local\\Lumina_SingleInstance_v1");
        if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND existing = FindWindowW(L"ShiPingMain", nullptr);
            if (existing) PostMessageW(existing, WM_APP_SHOW, 0, 0);
            CloseHandle(mtx);
            return 0;
        }
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g.gdipToken, &gsi, nullptr);

    g.iconBig = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    g.iconSmall = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    g.fontFamily = ChooseFontFamily();
    LoadSettings();

    int exitCode = 0;
#ifdef LUMINA_TEST
    if (!mode.empty()) CreateDirectoryW(outDir.c_str(), nullptr);
    if (mode == L"--bench-full" || mode == L"--bench-full60" || mode == L"--bench-avi" ||
        mode == L"--bench-window" || mode == L"--bench-logoff") {
        std::wstring log;
        g.s.saveDir = outDir;
        g.s.fps = mode == L"--bench-full60" ? 60 : 30;
        g.s.quality = mode == L"--bench-avi" ? 1 : 0;
        exitCode = BenchRecord(outDir, mode == L"--bench-window" ? 1 : mode == L"--bench-logoff" ? 2 : 0, 6, log) ? 0 : 1;
        WriteLogFile(outDir + L"\\bench.log", log);
    } else if (mode == L"--bench-scroll" || mode == L"--bench-shot") {
        std::wstring log;
        g.s.saveDir = outDir;
        exitCode = (mode == L"--bench-shot" ? BenchShot(log) : BenchScroll(log)) ? 0 : 1;
        WriteLogFile(outDir + L"\\bench.log", log);
    } else if (mode == L"--render-ui") {
        MainRenderViewsForTest(outDir);
    } else if (mode == L"--selftest") {
        std::wstring log;
        g.s.saveDir = outDir;
        bool ok = SelfTestStitch(log);
        ok = OverlaySelfTest(outDir, log) && ok;
        ok = SelfTestPin(log) && ok;
        ok = TestHotkeysAndPresets(log) && ok;
        ok = SelfTestMainUiControls(log) && ok;
        ok = SelfTestEncode(outDir, true, log) && ok;
        ok = SelfTestRecLifecycle(outDir, log) && ok;
        SelfTestEncode(outDir, false, log); // logs MF status (may be unavailable under Wine)
        WriteLogFile(outDir + L"\\selftest.log", log);
        exitCode = ok ? 0 : 1;
    } else
#endif
    {
        wchar_t exePath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, exePath, nullptr);
        }
        if (CreateMainWindow(autoStartLaunch ? SW_HIDE : nShow)) {
            RegisterHotkeys(false);
            std::thread(WarmUpCapture).detach();
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (!MainIsCapturingHotkey() ||
                    (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN &&
                     msg.message != WM_KEYUP && msg.message != WM_SYSKEYUP)) {
                    TranslateMessage(&msg);
                }
                DispatchMessageW(&msg);
            }
            if (GetRecState() != RecState::Idle) RecordStop(0);
        } else {
            exitCode = 1;
        }
    }

    // Cached fonts/paths/bitmaps live in globals: free them while GDI+ is still running
    MainReleaseCaches();
    OverlayReleaseCaches();
    gfx::ReleaseCaches();
    if (g.gdipToken) Gdiplus::GdiplusShutdown(g.gdipToken);
    CoUninitialize();
    return exitCode;
}
