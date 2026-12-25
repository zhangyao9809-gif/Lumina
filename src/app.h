// Lumina — shared declarations
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#undef WINVER
#define WINVER 0x0A00
#undef NTDDI_VERSION
#define NTDDI_VERSION 0x0A00000A

#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <algorithm>
#include <cstdint>
#include <cmath>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shellscalingapi.h>
#include <commctrl.h>
#include <wincodec.h>

#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <thread>
#include <functional>
#include <future>
#include <deque>
#include <map>
#include <condition_variable>

#define APP_NAME L"Lumina"
#define APP_VERSION L"1.2.0"

// ---------- custom messages ----------
enum : UINT {
    WM_APP_TRAY = WM_APP + 1,
    WM_APP_REC_DONE,        // lParam = RecResult*
    WM_APP_REC_STOPREQ,     // wParam reason (0 user, 1 disk, 2 write error, 3 limit)
    WM_APP_REFRESH,         // library / state changed
    WM_APP_MICLEVEL,        // wParam = level 0..100
    WM_APP_UIA,             // overlay: UIA results available
    WM_APP_SHOW,            // second instance asks to show
    WM_APP_TOAST,           // lParam = std::wstring* (from worker threads)
};

// ---------- basic image (BGRA, top-down, opaque) ----------
struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;
    bool empty() const { return w <= 0 || h <= 0; }
};

// ---------- hotkeys ----------
enum HotkeyId { HK_REGION = 0, HK_WINDOW, HK_FULL, HK_SCROLL, HK_RECORD, HK_REC_WIN, HK_REC_REG, HK_PAUSE, HK_COUNT };
struct HotkeyDef { UINT mods = 0; UINT vk = 0; };

// ---------- settings ----------
struct Settings {
    HotkeyDef hk[HK_COUNT];
    bool sysAudio = true;
    bool mic = false;
    int quality = 0;     // 0 高清近无损 (H.264 MP4), 1 无损 (RGB24 AVI)
    int resolution = 0;  // 0 原画, 1 1080p, 2 720p
    int fps = 30;        // 30 / 60
    int recMode = 0;     // 0 全屏, 1 窗口, 2 区域
    bool closeToTray = true;
    bool trayHintShown = false;
    bool autoStart = false;
    bool autoSave = false;   // also write a PNG when a screenshot is copied
    std::wstring saveDir;    // empty = Desktop
};

struct App {
    HINSTANCE hinst = nullptr;
    HWND main = nullptr;
    Settings s;
    bool hkOk[HK_COUNT] = {};
    ULONG_PTR gdipToken = 0;
    std::wstring fontFamily = L"Microsoft YaHei UI";
    std::atomic<bool> captureActive{false};
    bool quitting = false;
    HICON iconBig = nullptr, iconSmall = nullptr;
    std::wstring testDir;    // test builds: keep settings/library out of the real profile
};
extern App g;

// ---------- util.cpp ----------
std::wstring U8ToW(const std::string& s);
std::string WToU8(const std::wstring& s);
std::wstring Fmt(const wchar_t* fmt, ...);
std::wstring ErrText(DWORD err);
std::wstring HrText(HRESULT hr);
std::wstring DesktopDir(std::wstring* err = nullptr);
std::wstring SaveDir(std::wstring* err = nullptr);  // user folder, or Desktop when unset/unavailable
std::wstring AppDataDir();   // %APPDATA%\Lumina
std::wstring ThumbDir();     // %LOCALAPPDATA%\Lumina\thumbs
std::wstring TimeStampName(); // 2026-12-05 183709
bool CreateUniqueFile(const std::wstring& dir, const std::wstring& base, const std::wstring& ext,
                      std::wstring& outPath, HANDLE& outHandle, std::wstring& err);
bool EncodePng(const Image& img, std::vector<BYTE>& out, std::wstring& err);
bool SaveImagePng(const Image& img, std::wstring& outPath, std::wstring& err);
bool WritePngFile(const Image& img, const std::wstring& path, std::wstring& err);
bool LoadImageFile(const std::wstring& path, Image& out, int maxW = 0);
Image ScaleImage(const Image& src, int w, int h);
Gdiplus::Bitmap* ImageToBitmap(const Image& img);
enum class ClipErr { Ok, Busy, Failed };
void ClipboardRenderPng(UINT format);
void ClipboardRenderAll(HWND owner);
ClipErr CopyImageToClipboard(const Image& img, std::wstring& err);
UINT DpiForRect(const RECT& r);
UINT DpiForPoint(POINT p);
RECT MonitorRectFromPoint(POINT p, bool work = false);
RECT MonitorRectFromRect(const RECT& r, bool work = false);
RECT VirtualScreenRect();
bool SetCloak(HWND h, bool on);
bool IsWin10_2004OrLater();
void DisableTransitions(HWND h);
bool ExcludeFromCapture(HWND h, bool on);
bool CaptureScreenRect(const RECT& r, Image& out); // physical px, opaque
uint64_t NowQpc100ns();
void ShowToast(const std::wstring& text, bool error = false, const RECT* nearRect = nullptr);
void PostToast(const std::wstring& text, bool error = false); // thread-safe
std::wstring ChooseFontFamily();
int64_t FileTimeNow();
std::wstring FormatClock(int64_t ft, bool withDate);
void OpenInExplorer(const std::wstring& path, bool select);
bool GetAutoStartEnabled();
bool SetAutoStartEnabled(bool on, std::wstring* err = nullptr);

// settings / library
void LoadSettings();
void SaveSettings();
void PresetHotkeys(bool classic);
struct LibItem { int type = 0; std::wstring path, thumb; int64_t time = 0; int duration = 0; };
void LibAdd(const LibItem& it);
std::vector<LibItem> LibList(size_t maxItems);
void SaveThumb(const Image& img, LibItem& it);

// hotkeys
void RegisterHotkeys(bool includePause);
void UnregisterHotkeys();
std::wstring HotkeyText(const HotkeyDef& d);
std::wstring HotkeyStatusText(int id); // effective combo or 未生效

// ---------- gfx.cpp ----------
namespace gfx {
using namespace Gdiplus;
// Palette: warm paper, ink, one clay accent; pastel grounds behind the illustrations
constexpr uint32_t PAPER = 0xF6F1E6, SURFACE = 0xFFFDF8, LINE = 0xE2D9C7, TRACK = 0xEAE2D2, INK = 0x1F1E1B, MUTED = 0x635F55,
                  ACCENT = 0xB4532F, ACCENT_HI = 0xC66240, CLAY = 0xD97757, DANGER = 0xBE3A26, DANGER_HI = 0xD04B36,
                  LIVE = 0xE0402F, OCHRE = 0xE9A23B, LEAF = 0x67896A,
                  G_SAGE = 0xCBD6C3, G_SKY = 0xC6D6DF, G_BUTTER = 0xF0DBAC, G_BLUSH = 0xEFD0C0, G_LILAC = 0xD5CEE0;
#define TT(s) s  // marks a serif heading: res/gen_font.py collects these characters for the embedded font
constexpr int SERIF = 1000;  // pass as text weight
Color C(uint32_t rgb, int a = 255);
void RoundRectPath(GraphicsPath& p, RectF r, float rad);
void FillRound(Graphics& g, RectF r, float rad, const Color& c);
void Panel(Graphics& g, RectF r, float rad, uint32_t fill = SURFACE);  // flat sheet with a hairline
void StrokeRound(Graphics& g, RectF r, float rad, const Color& c, float width);
void ShadowSmall(Graphics& g, RectF r, float rad, float scale);
enum Icon { I_REGION, I_WINDOW, I_MONITOR, I_SCROLL, I_RECT, I_ARROW, I_PEN, I_TEXT, I_MOSAIC, I_UNDO,
            I_PIN, I_COPY, I_SAVE, I_MIC, I_MIC_OFF, I_CAMERA, I_PAUSE, I_PLAY, I_STOP, I_SPEAKER, I_CLOSE,
            I_CHEVRON, I_FOLDER, I_GEAR, I_CHECK };
void DrawIcon(Graphics& g, Icon id, float x, float y, float size, const Color& c, float stroke = 1.5f);
void Text(Graphics& g, const std::wstring& s, float x, float y, float px, int weight, const Color& c,
          int align = 0 /*0 left 1 center 2 right*/, float tracking = 0.f, float boxW = 0);
float TextWidth(Graphics& g, const std::wstring& s, float px, int weight, float tracking = 0.f);
// Hand-drawn illustrations (art.cpp)
enum Art { A_REGION, A_WINDOW, A_FULL, A_SCROLL, A_REC_FULL, A_REC_WINDOW, A_REC_REGION, A_EMPTY, A_HERO, A_ICON, A_ICON_SMALL };
void ParsePath(const wchar_t* s, GraphicsPath& stroke, GraphicsPath* fill = nullptr);
void DrawArt(Graphics& g, Art a, RectF box);  // centred in box, keeps proportions
void Squiggle(Graphics& g, float x, float y, float w, float s, const Color& c);
void ReleaseArt();
TextRenderingHint TextHint(float scale);
void ReleaseCaches();  // must run before GdiplusShutdown
}

// ---------- overlay.cpp ----------
enum class CapMode { Region, Window, Full };
enum class CapSource { Button, Hotkey, Tray };
void StartScreenshot(CapMode mode, CapSource src);
// Pick a region/window for recording. cb(ok, rect) is called on the UI thread.
void StartPick(bool windowOnly, CapSource src, std::function<void(bool, RECT)> cb, const wchar_t* startLabel = L"开始录制");
// action: 0 copy + save, 1 copy (plus save when Settings::autoSave), 2 save
void OutputImage(const Image& img, int action, RECT screenRc, std::wstring* savedPathOut = nullptr);
void OverlayReleaseCaches();
bool OverlayActive();
bool OverlaySelfTest(const std::wstring& outDir, std::wstring& log);
void OverlayRenderToolbarPreview(const std::wstring& outPath);

// ---------- pin.cpp ----------
HWND PinCreate(const Image& img, RECT screenRc);
int PinCount();
void PinDestroyAll();
bool SelfTestPin(std::wstring& log);
void PinRenderPreview(const std::wstring& outPath);

// ---------- capture.cpp ----------
// Grabs a w x h desktop rectangle. Same = nothing on screen changed, dst left untouched.
class ScreenGrabber {
public:
    enum Result { Fail, Same, New };
    ScreenGrabber(int w, int h);
    ~ScreenGrabber();
    Result Grab(POINT origin, uint32_t* dst);
    void Restore(uint32_t* dst, RECT r);  // undo drawing on dst inside r (only meaningful after Same)
    bool UsingGpu() const;
private:
    ScreenGrabber(const ScreenGrabber&) = delete;
    struct Impl;
    Impl* d_;
};
// One-off capture of any desktop area (r.w * r.h pixels, opaque), correct on HDR monitors too
bool GrabDesktop(const RECT& r, uint32_t* dst);
void WarmUpCapture();  // call once, off the UI thread
void ParallelRows(int h, const std::function<void(int, int)>& fn);  // fn(y0, y1), y0 even

// ---------- scroll.cpp ----------
class Stitcher {
public:
    enum Result { Still, Moved, Lost, Full };
    Result Feed(const Image& frame);
    Image Finish();
    int Height() const { return rows_ + std::max(0, foot_); }
    bool Scrolled() const { return foot_ >= 0; }
private:
    Image last_;
    std::vector<uint64_t> sig_;
    std::vector<uint32_t> px_;
    int rows_ = 0, pos_ = 0, foot_ = -1;
};
void ScrollShotToggle(CapSource src);
bool ScrollShotActive();
void ScrollRenderBarPreview(const std::wstring& outPath);
bool SelfTestStitch(std::wstring& log);
HWND CreateTestPage();
bool BenchScroll(std::wstring& log);
void BenchHdrColor(std::wstring& log);
bool BenchShot(std::wstring& log);

// ---------- recorder.cpp ----------
enum class RecState { Idle, Recording, Paused, Stopping };
RecState GetRecState();
void RecordToggle(CapSource src);  // start (by settings.recMode) or stop
void RecordStart(int mode, CapSource src);
void RecordStop(int reason = 0);
void RecordPauseToggle();
void OnRecDone(LPARAM lp);
bool MediaFoundationOk();
// mic level meter for settings panel
void MicMeterEnable(bool on);
// self test helpers
bool SelfTestEncode(const std::wstring& dir, bool lossless, std::wstring& log);
bool BenchRecord(const std::wstring& dir, int mode, int seconds, std::wstring& log);
bool SelfTestRecLifecycle(const std::wstring& dir, std::wstring& log);
void RecRenderBarPreview(const std::wstring& outPath);

// ---------- mainwin.cpp ----------
bool CreateMainWindow(int nShow);
void MainRefresh();         // re-layout / repaint (library, hotkeys, state)
void MainNotifyMicLevel(int level);
bool MainIsCapturingHotkey();
void ShowMainWindow();
void MainReleaseCaches();
void MainRenderViewsForTest(const std::wstring& outDir);
bool SelfTestMainUiControls(std::wstring& log);
