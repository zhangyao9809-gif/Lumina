// Lumina — screen grabber: DXGI Desktop Duplication (GPU) with automatic GDI fallback
#include "app.h"
#include <d3d11.h>
#include <dxgi1_6.h>

template <typename T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

// On an HDR desktop the legacy duplication call just clips, which makes normal content far too bright.
// Read the FP16 surface (1.0 = 80 nits) instead and map the user's SDR white level back to 255.
static bool IsHdr(IDXGIOutput* o) {
    IDXGIOutput6* o6 = nullptr;
    DXGI_OUTPUT_DESC1 d{};
    bool hdr = SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput6), (void**)&o6)) && SUCCEEDED(o6->GetDesc1(&d)) &&
               d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    Rel(o6);
    return hdr;
}

static float SdrWhite(const wchar_t* gdiName) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm)) return 1.f;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr)) return 1.f;
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME n{};
        n.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(n), paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&n.header) || wcscmp(n.viewGdiDeviceName, gdiName)) continue;
        struct { DISPLAYCONFIG_DEVICE_INFO_HEADER header; ULONG level; } w{};
        w.header = {(DISPLAYCONFIG_DEVICE_INFO_TYPE)11 /*GET_SDR_WHITE_LEVEL*/, sizeof(w), paths[i].targetInfo.adapterId,
                    paths[i].targetInfo.id};
        if (!DisplayConfigGetDeviceInfo(&w.header) && w.level) return w.level / 1000.f;
    }
    return 1.f;
}

struct ScreenGrabber::Impl {
    std::vector<uint8_t> lut;  // half float bits -> sRGB byte; empty on SDR desktops
    int w = 0, h = 0;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGIOutputDuplication* dup = nullptr;
    ID3D11Texture2D* staging = nullptr;
    D3D11_MAPPED_SUBRESOURCE map{};
    bool mapped = false;   // staging holds a clean (cursor-free) copy of the last frame
    RECT out{};            // desktop rect of the duplicated output
    uint64_t retryAt = 0;
    // GDI fallback
    HDC sdc = nullptr, mdc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* bits = nullptr;

    void Unmap() { if (mapped) { ctx->Unmap(staging, 0); mapped = false; } }
    void CloseDxgi() {
        if (staging) Unmap();
        Rel(staging); Rel(dup); Rel(ctx); Rel(dev);
    }
    ~Impl() {
        CloseDxgi();
        if (mdc) { SelectObject(mdc, old); DeleteObject(bmp); DeleteDC(mdc); }
        if (sdc) ReleaseDC(nullptr, sdc);
    }

    bool Duplicate(IDXGIOutput1* o, const wchar_t* gdiName) {
        lut.clear();
        if (!IsHdr(o)) return SUCCEEDED(o->DuplicateOutput(dev, &dup));
        IDXGIOutput5* o5 = nullptr;
        DXGI_FORMAT want = DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput5), (void**)&o5))) o5->DuplicateOutput1(dev, 0, 1, &want, &dup);
        Rel(o5);
        if (!dup) return false;  // GDI still gives correct colours
        float white = SdrWhite(gdiName);
        lut.resize(65536);
        for (int i = 0; i < 0x7C01; i++) {  // negative values and NaN stay 0
            int e = i >> 10, f = i & 1023;
            float v = (e ? ldexpf(1024.f + f, e - 25) : ldexpf((float)f, -24)) / white;
            v = v >= 1.f ? 1.f : v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - 0.055f;
            lut[i] = (uint8_t)(v * 255.f + 0.5f);
        }
        return true;
    }

    bool OpenDxgi(const RECT& rc) {
        CloseDxgi();
        static HMODULE hDxgi = LoadLibraryW(L"dxgi.dll"), hD3d = LoadLibraryW(L"d3d11.dll");
        if (!hDxgi || !hD3d) return false;
        auto mkFactory = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(
            reinterpret_cast<void*>(GetProcAddress(hDxgi, "CreateDXGIFactory1")));
        auto mkDevice = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
            reinterpret_cast<void*>(GetProcAddress(hD3d, "D3D11CreateDevice")));
        IDXGIFactory1* fac = nullptr;
        if (!mkFactory || !mkDevice || FAILED(mkFactory(__uuidof(IDXGIFactory1), (void**)&fac))) return false;
        IDXGIAdapter1* ad = nullptr;
        for (UINT a = 0; !dup && fac->EnumAdapters1(a, &ad) == S_OK; a++) {
            IDXGIOutput* o = nullptr;
            for (UINT i = 0; !dup && ad->EnumOutputs(i, &o) == S_OK; i++) {
                DXGI_OUTPUT_DESC d{};
                o->GetDesc(&d);
                const RECT& m = d.DesktopCoordinates;
                bool inside = rc.left >= m.left && rc.top >= m.top && rc.right <= m.right && rc.bottom <= m.bottom;
                // Rotated panels deliver unrotated textures: leave those to GDI
                if (inside && d.Rotation <= DXGI_MODE_ROTATION_IDENTITY) {
                    IDXGIOutput1* o1 = nullptr;
                    if (SUCCEEDED(mkDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                           D3D11_SDK_VERSION, &dev, nullptr, &ctx)) &&
                        SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput1), (void**)&o1)) &&
                        Duplicate(o1, d.DeviceName))
                        out = m;
                    Rel(o1);
                    if (!dup) { Rel(ctx); Rel(dev); }
                }
                Rel(o);
            }
            Rel(ad);
        }
        Rel(fac);
        if (!dup) return false;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w; td.Height = h;
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = lut.empty() ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &staging))) { CloseDxgi(); return false; }
        return true;
    }

    bool GrabGdi(POINT org, uint32_t* dst) {
        if (!mdc) {
            sdc = GetDC(nullptr);
            mdc = CreateCompatibleDC(sdc);
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
            bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
            old = SelectObject(mdc, bmp);
        }
        if (!bits || !BitBlt(mdc, 0, 0, w, h, sdc, org.x, org.y, SRCCOPY)) return false;
        GdiFlush();
        memcpy(dst, bits, (size_t)w * h * 4);
        return true;
    }

    void CopyRows(uint32_t* dst, const RECT& r) {
        const int n = r.right - r.left;
        if (lut.empty()) {
            for (int y = r.top; y < r.bottom; y++)
                memcpy(dst + (size_t)y * w + r.left, (const BYTE*)map.pData + (size_t)y * map.RowPitch + (size_t)r.left * 4, (size_t)n * 4);
            return;
        }
        const uint8_t* q = lut.data();
        ParallelRows(r.bottom - r.top, [&](int y0, int y1) {
            for (int y = r.top + y0; y < r.top + y1; y++) {
                auto* s = (const uint16_t*)((const BYTE*)map.pData + (size_t)y * map.RowPitch) + (size_t)r.left * 4;
                uint32_t* o = dst + (size_t)y * w + r.left;
                for (int x = 0; x < n; x++, s += 4) o[x] = 0xFF000000u | q[s[0]] << 16 | q[s[1]] << 8 | q[s[2]];
            }
        });
    }
};

ScreenGrabber::ScreenGrabber(int w, int h) : d_(new Impl) { d_->w = w; d_->h = h; }
ScreenGrabber::~ScreenGrabber() { delete d_; }
bool ScreenGrabber::UsingGpu() const { return d_->dup != nullptr; }

ScreenGrabber::Result ScreenGrabber::Grab(POINT org, uint32_t* dst) {
    Impl& d = *d_;
    RECT rc = {org.x, org.y, org.x + d.w, org.y + d.h};
    bool inside = d.dup && rc.left >= d.out.left && rc.top >= d.out.top && rc.right <= d.out.right && rc.bottom <= d.out.bottom;
    bool fresh = false;
    if (!inside) {
        uint64_t now = GetTickCount64();
        if (now >= d.retryAt) {  // first use, access lost, or the region moved to another monitor
            d.retryAt = now + 1000;
            inside = fresh = d.OpenDxgi(rc);
        }
    }
    if (inside) {
        DXGI_OUTDUPL_FRAME_INFO fi{};
        IDXGIResource* res = nullptr;
        HRESULT hr = d.dup->AcquireNextFrame(fresh ? 200 : 0, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT && d.mapped) return Same;
        if (SUCCEEDED(hr)) {
            bool changed = fi.LastPresentTime.QuadPart != 0 || !d.mapped;
            ID3D11Texture2D* tex = nullptr;
            if (changed && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex))) {
                d.Unmap();
                D3D11_BOX box = {(UINT)(rc.left - d.out.left), (UINT)(rc.top - d.out.top), 0,
                                 (UINT)(rc.right - d.out.left), (UINT)(rc.bottom - d.out.top), 1};
                d.ctx->CopySubresourceRegion(d.staging, 0, 0, 0, 0, tex, 0, &box);
                tex->Release();
                d.mapped = SUCCEEDED(d.ctx->Map(d.staging, 0, D3D11_MAP_READ, 0, &d.map));
            }
            Rel(res);
            d.dup->ReleaseFrame();
            if (d.mapped) {
                if (!changed) return Same;
                d.CopyRows(dst, {0, 0, d.w, d.h});
                return New;
            }
        } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
            d.CloseDxgi();  // mode switch, UAC/lock screen, fullscreen game ...: reopen shortly
        }
    }
    return d.GrabGdi(org, dst) ? New : Fail;
}

void ScreenGrabber::Restore(uint32_t* dst, RECT r) {
    RECT full = {0, 0, d_->w, d_->h};
    if (d_->mapped && IntersectRect(&r, &r, &full)) d_->CopyRows(dst, r);
}

// ---------------- parallel rows on the OS thread pool ----------------
struct RowJob {
    const std::function<void(int, int)>* fn;
    int h, step;
    std::atomic<int> next{0};
};
static void RunRows(RowJob* j) {
    for (int y; (y = j->next.fetch_add(j->step)) < j->h;) (*j->fn)(y, std::min(j->h, y + j->step));
}
void ParallelRows(int h, const std::function<void(int, int)>& fn) {
    static const int cores = [] { SYSTEM_INFO si; GetSystemInfo(&si); return (int)si.dwNumberOfProcessors; }();
    int n = std::clamp(cores / 2, 1, 6);
    RowJob j;
    j.fn = &fn; j.h = h; j.step = std::max(2, (h / (n * 3) + 1) & ~1);  // even steps keep NV12 row pairs together
    PTP_WORK w = (n > 1 && h >= 256)
        ? CreateThreadpoolWork([](PTP_CALLBACK_INSTANCE, void* p, PTP_WORK) { RunRows((RowJob*)p); }, &j, nullptr)
        : nullptr;
    for (int i = 1; w && i < n; i++) SubmitThreadpoolWork(w);
    RunRows(&j);
    if (w) { WaitForThreadpoolWorkCallbacks(w, FALSE); CloseThreadpoolWork(w); }
}
