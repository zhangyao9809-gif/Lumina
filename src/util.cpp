// Lumina — utilities: strings, paths, PNG, clipboard, settings, library, toast
#include "app.h"
#include <cstdarg>
#include <cstdio>

App g;

std::wstring U8ToW(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
std::string WToU8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring Fmt(const wchar_t* fmt, ...) {
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 2047, fmt, ap);
    va_end(ap);
    buf[2047] = 0;
    return buf;
}
std::wstring ErrText(DWORD err) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&msg, 0, nullptr);
    std::wstring s = msg ? msg : L"";
    if (msg) LocalFree(msg);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'。')) s.pop_back();
    if (s.empty()) s = Fmt(L"错误代码 %lu", err);
    return s;
}
std::wstring HrText(HRESULT hr) {
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) return ErrText(HRESULT_CODE(hr));
    std::wstring t = ErrText((DWORD)hr);
    return Fmt(L"%s (0x%08X)", t.c_str(), (unsigned)hr);
}

std::wstring DesktopDir(std::wstring* err) {
    PWSTR p = nullptr;
    std::wstring r;
    HRESULT hr = SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &p);
    if (SUCCEEDED(hr) && p) r = p;
    else if (err) *err = L"无法解析桌面目录：" + HrText(hr);
    if (p) CoTaskMemFree(p);
    return r;
}
static std::wstring KnownDir(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
std::wstring SaveDir(std::wstring* err) {
    if (!g.s.saveDir.empty()) {
        DWORD a = GetFileAttributesW(g.s.saveDir.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return g.s.saveDir;
    }
    return DesktopDir(err);
}
std::wstring AppDataDir() {
    if (!g.testDir.empty()) return g.testDir;
    std::wstring d = KnownDir(FOLDERID_RoamingAppData) + L"\\Lumina";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
std::wstring ThumbDir() {
    if (!g.testDir.empty()) {
        CreateDirectoryW((g.testDir + L"\\thumbs").c_str(), nullptr);
        return g.testDir + L"\\thumbs";
    }
    std::wstring d = KnownDir(FOLDERID_LocalAppData) + L"\\Lumina";
    CreateDirectoryW(d.c_str(), nullptr);
    d += L"\\thumbs";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
std::wstring TimeStampName() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return Fmt(L"%04d-%02d-%02d %02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}
bool CreateUniqueFile(const std::wstring& dir, const std::wstring& base, const std::wstring& ext,
                      std::wstring& outPath, HANDLE& outHandle, std::wstring& err) {
    outHandle = INVALID_HANDLE_VALUE;
    for (int i = 1; i < 10000; i++) {
        std::wstring p = dir + L"\\" + base + (i == 1 ? L"" : Fmt(L" (%d)", i)) + ext;
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { outPath = p; outHandle = h; return true; }
        DWORD e = GetLastError();
        if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) continue;
        err = ErrText(e);
        return false;
    }
    err = L"同名文件过多";
    return false;
}

// ---------------- WIC ----------------
static IWICImagingFactory* Wic() {
    thread_local IWICImagingFactory* f = nullptr;
    if (!f) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
    return f;
}

bool EncodePng(const Image& img, std::vector<BYTE>& out, std::wstring& err) {
    IWICImagingFactory* f = Wic();
    if (!f) { err = L"WIC 不可用"; return false; }
    IStream* stream = nullptr;
    HRESULT hr = CreateStreamOnHGlobal(nullptr, TRUE, &stream);
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    if (SUCCEEDED(hr)) hr = f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    if (SUCCEEDED(hr)) hr = enc->Initialize(stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(&frame, &props);
    if (SUCCEEDED(hr)) hr = frame->Initialize(props);
    if (SUCCEEDED(hr)) hr = frame->SetSize(img.w, img.h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&fmt);
    if (SUCCEEDED(hr)) {
        if (IsEqualGUID(fmt, GUID_WICPixelFormat24bppBGR)) {
            UINT stride = (UINT)img.w * 3;
            std::vector<BYTE> row((size_t)stride * 64);
            for (int y0 = 0; y0 < img.h && SUCCEEDED(hr); y0 += 64) {
                int n = std::min(64, img.h - y0);
                for (int y = 0; y < n; y++) {
                    const uint32_t* s = &img.px[(size_t)(y0 + y) * img.w];
                    BYTE* d = &row[(size_t)y * stride];
                    for (int x = 0; x < img.w; x++) {
                        uint32_t c = s[x];
                        d[0] = (BYTE)c; d[1] = (BYTE)(c >> 8); d[2] = (BYTE)(c >> 16);
                        d += 3;
                    }
                }
                hr = frame->WritePixels(n, stride, stride * n, row.data());
            }
        } else {
            hr = frame->WritePixels(img.h, img.w * 4, img.w * 4 * img.h, (BYTE*)img.px.data());
        }
    }
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = enc->Commit();
    if (SUCCEEDED(hr)) {
        HGLOBAL hg = nullptr;
        GetHGlobalFromStream(stream, &hg);
        STATSTG st = {};
        stream->Stat(&st, STATFLAG_NONAME);
        size_t n = (size_t)st.cbSize.QuadPart;
        void* p = GlobalLock(hg);
        out.assign((BYTE*)p, (BYTE*)p + n);
        GlobalUnlock(hg);
    } else {
        err = L"PNG 编码失败：" + HrText(hr);
    }
    if (props) props->Release();
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (stream) stream->Release();
    return SUCCEEDED(hr);
}

static bool WriteAll(HANDLE h, const std::vector<BYTE>& data, std::wstring& err) {
    size_t off = 0;
    while (off < data.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - off, 1 << 24), wr = 0;
        if (!WriteFile(h, data.data() + off, chunk, &wr, nullptr) || wr == 0) {
            DWORD e = GetLastError();
            err = (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) ? L"磁盘空间不足" : ErrText(e);
            return false;
        }
        off += wr;
    }
    return true;
}

bool SaveImagePng(const Image& img, std::wstring& outPath, std::wstring& err) {
    std::vector<BYTE> png;
    if (!EncodePng(img, png, err)) return false;
    std::wstring derr;
    std::wstring dir = SaveDir(&derr);
    if (dir.empty()) { err = derr; return false; }
    HANDLE h;
    if (!CreateUniqueFile(dir, L"Lumina 截图 " + TimeStampName(), L".png", outPath, h, err)) {
        err = L"无法在保存目录创建文件：" + err;
        return false;
    }
    bool ok = WriteAll(h, png, err);
    CloseHandle(h);
    if (!ok) { DeleteFileW(outPath.c_str()); outPath.clear(); err = L"写入失败：" + err; }
    return ok;
}

bool WritePngFile(const Image& img, const std::wstring& path, std::wstring& err) {
    std::vector<BYTE> png;
    if (!EncodePng(img, png, err)) return false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = ErrText(GetLastError()); return false; }
    bool ok = WriteAll(h, png, err);
    CloseHandle(h);
    return ok;
}

bool LoadImageFile(const std::wstring& path, Image& out, int maxW) {
    IWICImagingFactory* f = Wic();
    if (!f) return false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr;
    IWICFormatConverter* cv = nullptr;
    HRESULT hr = f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec);
    if (SUCCEEDED(hr)) hr = dec->GetFrame(0, &fr);
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = fr->GetSize(&w, &h);
    IWICBitmapSource* src = fr;
    if (SUCCEEDED(hr) && maxW > 0 && (int)w > maxW) {
        UINT nw = maxW, nh = std::max<UINT>(1, (UINT)((double)h * maxW / w));
        hr = f->CreateBitmapScaler(&sc);
        if (SUCCEEDED(hr)) hr = sc->Initialize(fr, nw, nh, WICBitmapInterpolationModeFant);
        if (SUCCEEDED(hr)) { src = sc; w = nw; h = nh; }
    }
    if (SUCCEEDED(hr)) hr = f->CreateFormatConverter(&cv);
    if (SUCCEEDED(hr)) hr = cv->Initialize(src, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr)) {
        out.w = w; out.h = h;
        out.px.resize((size_t)w * h);
        hr = cv->CopyPixels(nullptr, w * 4, w * 4 * h, (BYTE*)out.px.data());
    }
    if (cv) cv->Release();
    if (sc) sc->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    return SUCCEEDED(hr);
}

// area-averaging resample (good for downscale), bilinear-ish for upscale
Image ScaleImage(const Image& src, int w, int h) {
    Image d;
    d.w = std::max(1, w); d.h = std::max(1, h);
    d.px.resize((size_t)d.w * d.h);
    double sx = (double)src.w / d.w, sy = (double)src.h / d.h;
    for (int y = 0; y < d.h; y++) {
        double y0 = y * sy, y1 = std::min<double>(src.h, (y + 1) * sy);
        int iy0 = (int)y0, iy1 = std::max(iy0 + 1, (int)std::ceil(y1));
        for (int x = 0; x < d.w; x++) {
            double x0 = x * sx, x1 = std::min<double>(src.w, (x + 1) * sx);
            int ix0 = (int)x0, ix1 = std::max(ix0 + 1, (int)std::ceil(x1));
            uint32_t r = 0, gg = 0, b = 0, n = 0;
            int stepx = std::max(1, (ix1 - ix0) / 8), stepy = std::max(1, (iy1 - iy0) / 8);
            for (int yy = iy0; yy < iy1 && yy < src.h; yy += stepy)
                for (int xx = ix0; xx < ix1 && xx < src.w; xx += stepx) {
                    uint32_t c = src.px[(size_t)yy * src.w + xx];
                    b += c & 255; gg += (c >> 8) & 255; r += (c >> 16) & 255; n++;
                }
            if (!n) n = 1;
            d.px[(size_t)y * d.w + x] = 0xFF000000u | ((r / n) << 16) | ((gg / n) << 8) | (b / n);
        }
    }
    return d;
}

Gdiplus::Bitmap* ImageToBitmap(const Image& img) {
    auto* bmp = new Gdiplus::Bitmap(img.w, img.h, PixelFormat32bppARGB);
    Gdiplus::BitmapData bd;
    Gdiplus::Rect r(0, 0, img.w, img.h);
    if (bmp->LockBits(&r, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int y = 0; y < img.h; y++)
            memcpy((BYTE*)bd.Scan0 + (size_t)y * bd.Stride, &img.px[(size_t)y * img.w], (size_t)img.w * 4);
        bmp->UnlockBits(&bd);
    }
    return bmp;
}

// ---------------- clipboard ----------------
// Compressing a 4K PNG takes ~200 ms. The bitmap goes on the clipboard at once; the PNG is encoded in the
// background and delivered through delayed rendering (WM_RENDERFORMAT) when some program asks for it.
static std::future<std::vector<BYTE>> g_clipPng;
static UINT PngFormat() { static const UINT f = RegisterClipboardFormatW(L"PNG"); return f; }

static HGLOBAL ToGlobal(const std::vector<BYTE>& v) {
    HGLOBAL h = v.empty() ? nullptr : GlobalAlloc(GMEM_MOVEABLE, v.size());
    if (h) { memcpy(GlobalLock(h), v.data(), v.size()); GlobalUnlock(h); }
    return h;
}

void ClipboardRenderPng(UINT format) {
    if (format != PngFormat() || !g_clipPng.valid()) return;
    if (HGLOBAL h = ToGlobal(g_clipPng.get())) if (!SetClipboardData(format, h)) GlobalFree(h);
}

void ClipboardRenderAll(HWND owner) {  // we are exiting: leave a complete clipboard behind
    if (!g_clipPng.valid() || !OpenClipboard(owner)) return;
    if (GetClipboardOwner() == owner) ClipboardRenderPng(PngFormat());
    CloseClipboard();
}

ClipErr CopyImageToClipboard(const Image& img, std::wstring& err) {
    // Build CF_DIB (24bpp bottom-up, widely compatible) and "PNG" (lossless, used by Office/Chromium)
    int stride = ((img.w * 3) + 3) & ~3;
    size_t dibSize = sizeof(BITMAPINFOHEADER) + (size_t)stride * img.h;
    HGLOBAL hDib = GlobalAlloc(GMEM_MOVEABLE, dibSize);
    if (!hDib) { err = L"内存不足"; return ClipErr::Failed; }
    {
        BYTE* p = (BYTE*)GlobalLock(hDib);
        BITMAPINFOHEADER* bi = (BITMAPINFOHEADER*)p;
        memset(bi, 0, sizeof(*bi));
        bi->biSize = sizeof(*bi);
        bi->biWidth = img.w;
        bi->biHeight = img.h;
        bi->biPlanes = 1;
        bi->biBitCount = 24;
        bi->biCompression = BI_RGB;
        bi->biSizeImage = (DWORD)((size_t)stride * img.h);
        BYTE* bits = p + sizeof(*bi);
        for (int y = 0; y < img.h; y++) {
            const uint32_t* s = &img.px[(size_t)(img.h - 1 - y) * img.w];
            BYTE* d = bits + (size_t)y * stride;
            for (int x = 0; x < img.w; x++) {
                uint32_t c = s[x];
                d[0] = (BYTE)c; d[1] = (BYTE)(c >> 8); d[2] = (BYTE)(c >> 16);
                d += 3;
            }
        }
        GlobalUnlock(hDib);
    }
    auto encode = [src = std::make_shared<Image>(img)] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::vector<BYTE> png;
        std::wstring e;
        if (!EncodePng(*src, png, e)) png.clear();
        CoUninitialize();
        return png;
    };
    bool opened = false;
    for (int i = 0; i < 25; i++) {  // clipboard may be held briefly by another process
        if (OpenClipboard(g.main)) { opened = true; break; }
        Sleep(30);
    }
    if (!opened) {
        GlobalFree(hDib);
        err = L"剪贴板被其他程序占用";
        return ClipErr::Busy;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, hDib) != nullptr;
    if (!ok) { err = L"写入剪贴板失败：" + ErrText(GetLastError()); GlobalFree(hDib); }
    g_clipPng = std::async(std::launch::async, encode);
    if (g.main) SetClipboardData(PngFormat(), nullptr);
    else ClipboardRenderPng(PngFormat());  // nobody around to answer WM_RENDERFORMAT
    CloseClipboard();
    return ok ? ClipErr::Ok : ClipErr::Failed;
}

// ---------------- monitors / dpi ----------------
UINT DpiForRect(const RECT& r) {
    HMONITOR m = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    return dx;
}
UINT DpiForPoint(POINT p) { RECT r = {p.x, p.y, p.x + 1, p.y + 1}; return DpiForRect(r); }
static RECT MonRect(HMONITOR m, bool work) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(m, &mi);
    return work ? mi.rcWork : mi.rcMonitor;
}
RECT MonitorRectFromPoint(POINT p, bool work) { return MonRect(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), work); }
RECT MonitorRectFromRect(const RECT& r, bool work) { return MonRect(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), work); }
RECT VirtualScreenRect() {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}
bool SetCloak(HWND h, bool on) {
    BOOL v = on ? TRUE : FALSE;
    return SUCCEEDED(DwmSetWindowAttribute(h, 13 /*DWMWA_CLOAK*/, &v, sizeof(v)));
}
bool IsWin10_2004OrLater() {
    static int cached = -1;
    if (cached >= 0) return cached != 0;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt || GetProcAddress(nt, "wine_get_version")) {
        cached = 0;
        return false;
    }
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")));
    if (!fn) {
        cached = 0;
        return false;
    }
    OSVERSIONINFOW vi = {};
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (fn(&vi) == 0 && (vi.dwMajorVersion > 10 || (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 19041))) {
        cached = 1;
    } else {
        cached = 0;
    }
    return cached != 0;
}
void DisableTransitions(HWND h) {
    BOOL v = TRUE;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &v, sizeof(v));
}
bool ExcludeFromCapture(HWND h, bool on) {
    if (!h || !IsWindow(h) || !IsWindowVisible(h)) return false;
    DWORD cur = WDA_NONE;
    DWORD target = on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    if (GetWindowDisplayAffinity(h, &cur) && cur == target) return true;
    return SetWindowDisplayAffinity(h, target) != FALSE;
}

bool CaptureScreenRect(const RECT& r, Image& out) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    out.w = w; out.h = h;
    out.px.assign((size_t)w * h, 0xFF000000u);
    return GrabDesktop(r, out.px.data());
}

uint64_t NowQpc100ns() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (uint64_t)((__int128)c.QuadPart * 10000000 / f.QuadPart);
}

int64_t FileTimeNow() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}
std::wstring FormatClock(int64_t t, bool withDate) {
    FILETIME ft = {(DWORD)t, (DWORD)(t >> 32)}, lft;
    FileTimeToLocalFileTime(&ft, &lft);
    SYSTEMTIME st;
    FileTimeToSystemTime(&lft, &st);
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (withDate || st.wYear != now.wYear || st.wMonth != now.wMonth || st.wDay != now.wDay)
        return Fmt(L"%d月%d日 %02d:%02d", st.wMonth, st.wDay, st.wHour, st.wMinute);
    return Fmt(L"%02d:%02d", st.wHour, st.wMinute);
}
void OpenInExplorer(const std::wstring& path, bool select) {
    if (select) {
        PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
        if (pidl) { SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0); ILFree(pidl); return; }
    }
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

std::wstring ChooseFontFamily() {
    const wchar_t* names[] = {
        L"PingFang SC", L"Microsoft YaHei UI", L"Microsoft YaHei",
        L"WenQuanYi Micro Hei", L"Noto Sans CJK SC", L"Segoe UI"
    };
    for (auto n : names) {
        Gdiplus::FontFamily ff(n);
        if (ff.GetLastStatus() == Gdiplus::Ok && ff.IsAvailable()) return n;
    }
    return L"Segoe UI";
}

// ---------------- toast (non-layered SetWindowRgn so WDA_EXCLUDEFROMCAPTURE works 100%) ----------------
static HWND g_toast = nullptr;
static std::wstring g_toastText;
static bool g_toastErr = false;
static float g_toastScale = 1.f;

static LRESULT CALLBACK ToastProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER) { KillTimer(h, 1); ShowWindow(h, SW_HIDE); return 0; }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        using namespace Gdiplus;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        int W = std::max(1, (int)(rc.right - rc.left));
        int H = std::max(1, (int)(rc.bottom - rc.top));
        HDC mdc = CreateCompatibleDC(dc);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(mdc, bmp);
        {
            Graphics gg(mdc);
            gg.SetCompositingQuality(CompositingQualityHighSpeed);
            gg.SetSmoothingMode(SmoothingModeAntiAlias);
            gg.SetTextRenderingHint(gfx::TextHint(g_toastScale));
            gg.Clear(Color(255, 29, 29, 31));
            float s = g_toastScale;
            GraphicsPath bp;
            gfx::RoundRectPath(bp, RectF(0.75f, 0.75f, W - 1.5f, H - 1.5f), (H - 1.5f) / 2.f);
            Pen edge(Color(42, 255, 255, 255), 1.f);
            gg.DrawPath(&edge, &bp);
            float pad = 22 * s, x = pad;
            if (g_toastErr) {
                SolidBrush rb(Color(255, 255, 69, 58));
                gg.FillEllipse(&rb, x, H / 2.f - 5 * s, 10 * s, 10 * s);
                x += 22 * s;
            }
            gfx::Text(gg, g_toastText, x, (H - 14 * s * 1.32f) / 2.f, 14 * s, 500,
                      Color(255, 255, 255, 255), 0, 0, W - x - pad);
        }
        BitBlt(dc, 0, 0, W, H, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, old);
        DeleteObject(bmp);
        DeleteDC(mdc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void ShowToast(const std::wstring& text, bool error, const RECT* nearRect) {
    using namespace Gdiplus;
    if (!g_toast) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = ToastProc;
        wc.hInstance = g.hinst;
        wc.lpszClassName = L"ShiPingToast";
        RegisterClassW(&wc);
        g_toast = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                  wc.lpszClassName, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, g.hinst, nullptr);
        DisableTransitions(g_toast);
    }
    g_toastText = text;
    g_toastErr = error;
    POINT cur;
    GetCursorPos(&cur);
    RECT work = nearRect ? MonitorRectFromRect(*nearRect, true) : MonitorRectFromPoint(cur, true);
    float s = std::max(1.f, (nearRect ? DpiForRect(*nearRect) : DpiForPoint(cur)) / 96.f);
    g_toastScale = s;
    float tw;
    {
        Bitmap tmp(1, 1, PixelFormat32bppPARGB);
        Graphics gg(&tmp);
        tw = gfx::TextWidth(gg, text, 14 * s, 500);
    }
    int pad = (int)(22 * s), hgt = (int)(44 * s);
    int wdt = std::min((int)(tw + pad * 2 + (error ? 26 * s : 0)), (int)(work.right - work.left - 40 * s));
    POINT pos = {(work.left + work.right - wdt) / 2, work.bottom - hgt - (int)(56 * s)};
    HRGN rgn = CreateRoundRectRgn(0, 0, wdt + 1, hgt + 1, hgt, hgt);
    SetWindowRgn(g_toast, rgn, TRUE);
    SetWindowPos(g_toast, HWND_TOPMOST, pos.x, pos.y, wdt, hgt, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_toast, nullptr, FALSE);
    UpdateWindow(g_toast);
    ExcludeFromCapture(g_toast, true);
    SetTimer(g_toast, 1, error ? 4500 : 2400, nullptr);
}
void PostToast(const std::wstring& text, bool error) {
    auto* p = new std::wstring((error ? L"!" : L" ") + text);
    if (!PostMessageW(g.main, WM_APP_TOAST, 0, (LPARAM)p)) delete p;
}

// ---------------- auto-start (HKCU\...\Run) ----------------
static constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#ifdef LUMINA_TEST
static constexpr const wchar_t* kRunVal = L"Lumina.SelfTest";  // never touch the real entry
#else
static constexpr const wchar_t* kRunVal = L"Lumina";
#endif

bool GetAutoStartEnabled() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    LONG r = RegQueryValueExW(hk, kRunVal, nullptr, &type, nullptr, &cb);
    RegCloseKey(hk);
    return r == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t);
}

bool SetAutoStartEnabled(bool on, std::wstring* err) {
    HKEY hk = nullptr;
    LONG r = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr);
    if (r != ERROR_SUCCESS) {
        if (err) *err = ErrText((DWORD)r);
        return false;
    }
    if (on) {
        wchar_t exe[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            RegCloseKey(hk);
            if (err) *err = L"无法获取程序路径";
            return false;
        }
        std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\" --autostart";
        r = RegSetValueExW(hk, kRunVal, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                           (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(hk, kRunVal);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(hk);
    if (r != ERROR_SUCCESS) {
        if (err) *err = ErrText((DWORD)r);
        return false;
    }
    return true;
}

// ---------------- settings ----------------
static std::wstring IniPath() { return AppDataDir() + L"\\settings.ini"; }
static int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, IniPath().c_str());
}
static void IniSet(const wchar_t* sec, const wchar_t* key, int v) {
    WritePrivateProfileStringW(sec, key, std::to_wstring(v).c_str(), IniPath().c_str());
}
static const wchar_t* kHkKeys[HK_COUNT] = {
    L"region", L"window", L"full", L"scroll", L"record", L"recWindow", L"recRegion", L"pause"
};

void PresetHotkeys(bool classic) {
    const UINT CS = MOD_CONTROL | MOD_SHIFT, CA = MOD_CONTROL | MOD_ALT;
    g.s.hk[HK_REGION]  = classic ? HotkeyDef{CA, 'S'} : HotkeyDef{CS, 'A'};
    g.s.hk[HK_WINDOW]  = {CS, 'W'};
    g.s.hk[HK_FULL]    = classic ? HotkeyDef{CA, 'F'} : HotkeyDef{CS, 'F'};
    g.s.hk[HK_SCROLL]  = {CS, 'L'};
    g.s.hk[HK_RECORD]  = classic ? HotkeyDef{CA, 'R'} : HotkeyDef{CS, 'R'};
    g.s.hk[HK_REC_WIN] = {CA, 'W'};
    g.s.hk[HK_REC_REG] = {CA, 'A'};
    g.s.hk[HK_PAUSE]   = {CA, 'P'};
}

// The ini file is ANSI, so the folder (any Unicode path) is kept in its own UTF-8 file
static std::wstring SaveDirFile() { return AppDataDir() + L"\\save_dir.txt"; }
static std::wstring LoadSaveDir() {
    HANDLE h = CreateFileW(SaveDirFile().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    char buf[4096];
    DWORD rd = 0;
    ReadFile(h, buf, sizeof(buf), &rd, nullptr);
    CloseHandle(h);
    return U8ToW(std::string(buf, rd));
}
static void StoreSaveDir() {
    if (g.s.saveDir == LoadSaveDir()) return;
    if (g.s.saveDir.empty()) { DeleteFileW(SaveDirFile().c_str()); return; }
    std::string u8 = WToU8(g.s.saveDir);
    HANDLE h = CreateFileW(SaveDirFile().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, u8.data(), (DWORD)u8.size(), &wr, nullptr);
    CloseHandle(h);
}

void LoadSettings() {
    PresetHotkeys(false);
    for (int i = 0; i < HK_COUNT; i++) {
        int v = IniInt(L"hotkeys", kHkKeys[i], -1);
        if (v >= 0) { g.s.hk[i].mods = (v >> 16) & 0xFFFF; g.s.hk[i].vk = v & 0xFFFF; }
    }
    g.s.sysAudio = IniInt(L"record", L"sysAudio", 1) != 0;
    g.s.mic = IniInt(L"record", L"mic", 0) != 0;
    g.s.quality = std::clamp(IniInt(L"record", L"quality", 0), 0, 1);
    g.s.resolution = std::clamp(IniInt(L"record", L"resolution", 0), 0, 2);
    g.s.fps = IniInt(L"record", L"fps", 30) == 60 ? 60 : 30;
    g.s.recMode = std::clamp(IniInt(L"record", L"mode", 0), 0, 2);
    g.s.closeToTray = IniInt(L"general", L"closeToTray", 1) != 0;
    g.s.trayHintShown = IniInt(L"general", L"trayHintShown", 0) != 0;
    g.s.autoStart = GetAutoStartEnabled();
    g.s.autoSave = IniInt(L"general", L"autoSave", 0) != 0;
    g.s.saveDir = LoadSaveDir();
}
void SaveSettings() {
    for (int i = 0; i < HK_COUNT; i++) IniSet(L"hotkeys", kHkKeys[i], (int)((g.s.hk[i].mods << 16) | g.s.hk[i].vk));
    IniSet(L"record", L"sysAudio", g.s.sysAudio);
    IniSet(L"record", L"mic", g.s.mic);
    IniSet(L"record", L"quality", g.s.quality);
    IniSet(L"record", L"resolution", g.s.resolution);
    IniSet(L"record", L"fps", g.s.fps);
    IniSet(L"record", L"mode", g.s.recMode);
    IniSet(L"general", L"closeToTray", g.s.closeToTray);
    IniSet(L"general", L"trayHintShown", g.s.trayHintShown);
    IniSet(L"general", L"autoSave", g.s.autoSave);
    StoreSaveDir();
}

// ---------------- library ----------------
static std::wstring LibPath() { return AppDataDir() + L"\\library.tsv"; }
static std::mutex g_libMx;

void LibAdd(const LibItem& it) {
    std::lock_guard<std::mutex> lk(g_libMx);
    std::string line = std::to_string(it.type) + "\t" + std::to_string(it.time) + "\t" + std::to_string(it.duration) +
                       "\t" + WToU8(it.path) + "\t" + WToU8(it.thumb) + "\n";
    HANDLE h = CreateFileW(LibPath().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr;
    WriteFile(h, line.data(), (DWORD)line.size(), &wr, nullptr);
    CloseHandle(h);
}

std::vector<LibItem> LibList(size_t maxItems) {
    std::lock_guard<std::mutex> lk(g_libMx);
    std::vector<LibItem> all;
    HANDLE h = CreateFileW(LibPath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return all;
    LARGE_INTEGER sz;
    GetFileSizeEx(h, &sz);
    std::string data((size_t)std::min<LONGLONG>(sz.QuadPart, 32 << 20), 0);
    DWORD rd = 0;
    if (!data.empty()) ReadFile(h, &data[0], (DWORD)data.size(), &rd, nullptr);
    CloseHandle(h);
    data.resize(rd);
    size_t pos = 0;
    while (pos < data.size()) {
        size_t e = data.find('\n', pos);
        if (e == std::string::npos) e = data.size();
        std::string line = data.substr(pos, e - pos);
        pos = e + 1;
        std::vector<std::string> f;
        size_t p = 0;
        while (true) {
            size_t t = line.find('\t', p);
            f.push_back(line.substr(p, t == std::string::npos ? std::string::npos : t - p));
            if (t == std::string::npos) break;
            p = t + 1;
        }
        if (f.size() < 5) continue;
        LibItem it;
        it.type = atoi(f[0].c_str());
        it.time = _atoi64(f[1].c_str());
        it.duration = atoi(f[2].c_str());
        it.path = U8ToW(f[3]);
        it.thumb = U8ToW(f[4]);
        all.push_back(it);
    }
    std::vector<LibItem> out;
    for (auto it = all.rbegin(); it != all.rend() && out.size() < maxItems; ++it)
        if (GetFileAttributesW(it->path.c_str()) != INVALID_FILE_ATTRIBUTES) out.push_back(*it);
    return out;
}

void SaveThumb(const Image& img, LibItem& it) {
    if (img.empty()) return;
    int tw = std::min(480, img.w);
    int th = std::max(1, (int)((double)img.h * tw / img.w));
    if (th > 480) { th = 480; tw = std::max(1, (int)((double)img.w * th / img.h)); }
    Image t = ScaleImage(img, tw, th);
    std::wstring p = ThumbDir() + L"\\" + std::to_wstring(it.time) + L".png", err;
    if (WritePngFile(t, p, err)) it.thumb = p;
}

// ---------------- hotkeys ----------------
void UnregisterHotkeys() {
    for (int i = 0; i < HK_COUNT; i++) UnregisterHotKey(g.main, 100 + i);
}
void RegisterHotkeys(bool includePause) {
    UnregisterHotkeys();
    for (int i = 0; i < HK_COUNT; i++) {
        g.hkOk[i] = false;
        if (i == HK_PAUSE && !includePause) continue;
        const HotkeyDef& d = g.s.hk[i];
        if (!d.vk) continue;
        g.hkOk[i] = RegisterHotKey(g.main, 100 + i, d.mods | MOD_NOREPEAT, d.vk) != FALSE;
    }
}
std::wstring HotkeyText(const HotkeyDef& d) {
    if (!d.vk) return L"未设置";
    std::wstring s;
    if (d.mods & MOD_CONTROL) s += L"Ctrl + ";
    if (d.mods & MOD_ALT) s += L"Alt + ";
    if (d.mods & MOD_SHIFT) s += L"Shift + ";
    if (d.mods & MOD_WIN) s += L"Win + ";
    UINT vk = d.vk;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) s += (wchar_t)vk;
    else if (vk >= VK_F1 && vk <= VK_F24) s += Fmt(L"F%d", vk - VK_F1 + 1);
    else if (vk == VK_SNAPSHOT) s += L"PrtSc";
    else {
        UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        LONG lp = sc << 16;
        if (vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
            vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN)
            lp |= 1 << 24;
        wchar_t nm[64] = {};
        if (GetKeyNameTextW(lp, nm, 64) > 0) s += nm;
        else s += Fmt(L"0x%02X", vk);
    }
    return s;
}
std::wstring HotkeyStatusText(int id) {
    const HotkeyDef& d = g.s.hk[id];
    if (!d.vk) return L"未设置快捷键";
    if (id == HK_PAUSE) return HotkeyText(d);
    if (!g.hkOk[id]) return HotkeyText(d) + L"（被占用，未生效）";
    return HotkeyText(d);
}
