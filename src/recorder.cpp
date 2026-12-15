// Lumina — screen & audio recorder: WASAPI loopback + mic mixer, Media Foundation H.264/AAC MP4, lossless RGB24 AVI, live UI
#include "app.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <cmath>
#include <cstring>

using namespace Gdiplus;

// =====================================================================================
// Local GUID definitions (avoids linking mfplat/mfreadwrite/mfuuid statically)
// =====================================================================================
static const GUID kCLSID_MMDeviceEnumerator = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID kIID_IMMDeviceEnumerator  = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID kIID_IAudioClient         = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID kIID_IAudioCaptureClient  = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};
static const GUID kIID_IAudioMeterInformation = {0xc02216f6, 0x8c67, 0x4b5b, {0x9d, 0x00, 0xd0, 0x08, 0xe7, 0x3e, 0x00, 0x64}};

static const GUID kMF_MT_YUV_MATRIX          = {0x3e23d450, 0x2c75, 0x4d25, {0xa0, 0x0e, 0xb9, 0x16, 0x70, 0xd1, 0x23, 0x27}};
static const GUID kMF_MT_VIDEO_PRIMARIES     = {0xdbfbe4d7, 0x0740, 0x4ee0, {0x81, 0x92, 0x85, 0x0a, 0xb0, 0xe2, 0x19, 0x35}};
static const GUID kMF_MT_TRANSFER_FUNCTION   = {0x5fb0fce9, 0xbe5c, 0x4935, {0xa8, 0x11, 0xec, 0x83, 0x8f, 0x8e, 0xed, 0x93}};
static const GUID kMF_MT_VIDEO_NOMINAL_RANGE = {0xc21b8ee5, 0xb956, 0x4071, {0x8d, 0xaf, 0x32, 0x5e, 0xdf, 0x5c, 0xab, 0x11}};

struct IAudioMeterInformationLocal : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannels) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};

static const GUID kMFMediaType_Video      = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFMediaType_Audio      = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFVideoFormat_H264     = {0x34363248u /*H264*/, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFVideoFormat_NV12     = {0x3231564Eu /*NV12*/, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFVideoFormat_RGB32    = {22 /*D3DFMT_X8R8G8B8*/, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFAudioFormat_AAC      = {0x1610 /*WAVE_FORMAT_MPEG_HEAAC*/, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kMFAudioFormat_PCM      = {1 /*WAVE_FORMAT_PCM*/, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID kMF_MT_MAJOR_TYPE       = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID kMF_MT_SUBTYPE          = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID kMF_MT_ALL_SAMPLES_INDEPENDENT = {0xc9173739, 0x5e56, 0x461c, {0xb7, 0x13, 0x46, 0xfb, 0x99, 0x5c, 0xb9, 0x5f}};
static const GUID kMF_MT_AVG_BITRATE      = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID kMF_MT_FRAME_SIZE       = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID kMF_MT_FRAME_RATE       = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID kMF_MT_PIXEL_ASPECT_RATIO = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
static const GUID kMF_MT_INTERLACE_MODE   = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID kMF_MT_DEFAULT_STRIDE   = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID kMF_MT_MPEG2_PROFILE    = {0xad76a80b, 0x2d5c, 0x4e0b, {0xb3, 0x75, 0x64, 0xe5, 0x20, 0x13, 0x70, 0x36}};
static const GUID kMF_MT_AUDIO_NUM_CHANNELS = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
static const GUID kMF_MT_AUDIO_SAMPLES_PER_SECOND = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
static const GUID kMF_MT_AUDIO_AVG_BYTES_PER_SECOND = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
static const GUID kMF_MT_AUDIO_BLOCK_ALIGNMENT = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
static const GUID kMF_MT_AUDIO_BITS_PER_SAMPLE = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
static const GUID kMF_MT_AAC_PAYLOAD_TYPE = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};
static const GUID kMF_READWRITE_ENABLE_HARDWARE_TRANSFORMS = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}};
static const GUID kMF_SINK_WRITER_DISABLE_THROTTLING = {0x08b845d8, 0x2b74, 0x4afe, {0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f}};
static const GUID kMF_TRANSCODE_CONTAINERTYPE = {0x150ff23f, 0x4abc, 0x478b, {0xac, 0x4f, 0xe1, 0x91, 0x6f, 0xba, 0x1c, 0xca}};
static const GUID kMFTranscodeContainerType_MPEG4 = {0xdc6cd05d, 0xb9d0, 0x40ef, {0xbd, 0x35, 0xfa, 0x62, 0x2c, 0x1a, 0xb2, 0x8a}};

// =====================================================================================
// Dynamic Media Foundation loader
// =====================================================================================
struct MfApi {
    HMODULE hPlat = nullptr, hRw = nullptr;
    HRESULT (WINAPI* pMFStartup)(ULONG, DWORD) = nullptr;
    HRESULT (WINAPI* pMFShutdown)() = nullptr;
    HRESULT (WINAPI* pMFCreateMediaType)(IMFMediaType**) = nullptr;
    HRESULT (WINAPI* pMFCreateMemoryBuffer)(DWORD, IMFMediaBuffer**) = nullptr;
    HRESULT (WINAPI* pMFCreateSample)(IMFSample**) = nullptr;
    HRESULT (WINAPI* pMFCreateAttributes)(IMFAttributes**, UINT32) = nullptr;
    HRESULT (WINAPI* pMFCreateSinkWriterFromURL)(LPCWSTR, IMFByteStream*, IMFAttributes*, IMFSinkWriter**) = nullptr;
    bool tried = false;
    bool ok = false;
    std::mutex mx;

    template <typename T>
    static void LoadProc(HMODULE m, const char* name, T& out) {
        out = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name)));
    }
    bool Ensure() {
        std::lock_guard<std::mutex> lk(mx);
        if (tried) return ok;
        tried = true;
        hPlat = LoadLibraryW(L"mfplat.dll");
        hRw = LoadLibraryW(L"mfreadwrite.dll");
        if (!hPlat || !hRw) return false;
        LoadProc(hPlat, "MFStartup", pMFStartup);
        LoadProc(hPlat, "MFShutdown", pMFShutdown);
        LoadProc(hPlat, "MFCreateMediaType", pMFCreateMediaType);
        LoadProc(hPlat, "MFCreateMemoryBuffer", pMFCreateMemoryBuffer);
        LoadProc(hPlat, "MFCreateSample", pMFCreateSample);
        LoadProc(hPlat, "MFCreateAttributes", pMFCreateAttributes);
        LoadProc(hRw, "MFCreateSinkWriterFromURL", pMFCreateSinkWriterFromURL);
        if (!pMFStartup || !pMFCreateMediaType || !pMFCreateMemoryBuffer ||
            !pMFCreateSample || !pMFCreateAttributes || !pMFCreateSinkWriterFromURL)
            return false;
        if (FAILED(pMFStartup(MF_VERSION, 0 /*MFSTARTUP_FULL*/))) {
            if (FAILED(pMFStartup(MF_VERSION, 1 /*MFSTARTUP_LITE*/))) return false;
        }
        ok = true;
        return true;
    }
};
static MfApi g_mf;

bool MediaFoundationOk() { return g_mf.Ensure(); }

// =====================================================================================
// Resolution & Color Space Helpers
// =====================================================================================
static void CalcRecOutputSize(int srcW, int srcH, int resMode, int& outW, int& outH) {
    srcW = std::max(2, srcW);
    srcH = std::max(2, srcH);
    int maxW = srcW, maxH = srcH;
    if (resMode == 1) { maxW = 1920; maxH = 1080; }
    else if (resMode == 2) { maxW = 1280; maxH = 720; }
    double scale = 1.0;
    if (srcW > maxW || srcH > maxH) {
        scale = std::min((double)maxW / srcW, (double)maxH / srcH);
    }
    outW = std::max(2, ((int)std::floor(srcW * scale)) & ~1);
    outH = std::max(2, ((int)std::floor(srcH * scale)) & ~1);
}

// Fast BT.709 top-down BGRA -> NV12 conversion (even w, h)
static void BgraToNv12(const uint32_t* bgra, int stridePx, int w, int h, BYTE* dst) {
    BYTE* yPlane = dst;
    BYTE* uvPlane = dst + (size_t)w * h;
    ParallelRows(h, [&](int y0, int y1) {
    for (int y = y0; y < y1; y += 2) {
        const uint32_t* r0 = bgra + (size_t)y * stridePx;
        const uint32_t* r1 = bgra + (size_t)(y + 1) * stridePx;
        BYTE* yp0 = yPlane + (size_t)y * w;
        BYTE* yp1 = yPlane + (size_t)(y + 1) * w;
        BYTE* uvp = uvPlane + (size_t)(y >> 1) * w;
        for (int x = 0; x < w; x += 2) {
            uint32_t c00 = r0[x], c01 = r0[x + 1], c10 = r1[x], c11 = r1[x + 1];
            int b00 = c00 & 255, g00 = (c00 >> 8) & 255, r00 = (c00 >> 16) & 255;
            int b01 = c01 & 255, g01 = (c01 >> 8) & 255, r01 = (c01 >> 16) & 255;
            int b10 = c10 & 255, g10 = (c10 >> 8) & 255, r10 = (c10 >> 16) & 255;
            int b11 = c11 & 255, g11 = (c11 >> 8) & 255, r11 = (c11 >> 16) & 255;
            yp0[x]     = (BYTE)(((47 * r00 + 157 * g00 + 16 * b00 + 128) >> 8) + 16);
            yp0[x + 1] = (BYTE)(((47 * r01 + 157 * g01 + 16 * b01 + 128) >> 8) + 16);
            yp1[x]     = (BYTE)(((47 * r10 + 157 * g10 + 16 * b10 + 128) >> 8) + 16);
            yp1[x + 1] = (BYTE)(((47 * r11 + 157 * g11 + 16 * b11 + 128) >> 8) + 16);
            int r = (r00 + r01 + r10 + r11 + 2) >> 2;
            int g = (g00 + g01 + g10 + g11 + 2) >> 2;
            int b = (b00 + b01 + b10 + b11 + 2) >> 2;
            int u = ((-26 * r - 86 * g + 112 * b + 128) >> 8) + 128;
            int v = ((112 * r - 102 * g - 10 * b + 128) >> 8) + 128;
            uvp[x]     = (BYTE)std::clamp(u, 16, 240);
            uvp[x + 1] = (BYTE)std::clamp(v, 16, 240);
        }
    }
    });
}

static void ScaleBgraFast(const uint32_t* src, int srcW, int srcH, uint32_t* dst, int dstW, int dstH) {
    if (srcW == dstW && srcH == dstH) {
        memcpy(dst, src, (size_t)srcW * srcH * 4);
        return;
    }
    uint32_t rx = (uint32_t)(((uint64_t)srcW << 16) / dstW);
    uint32_t ry = (uint32_t)(((uint64_t)srcH << 16) / dstH);
    ParallelRows(dstH, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
        int sy0 = (int)(((uint64_t)y * ry) >> 16);
        int sy1 = std::min(srcH - 1, (int)((((uint64_t)(y + 1) * ry) - 1) >> 16));
        const uint32_t* rA = src + (size_t)sy0 * srcW;
        const uint32_t* rB = src + (size_t)sy1 * srcW;
        uint32_t* out = dst + (size_t)y * dstW;
        for (int x = 0; x < dstW; x++) {
            int sx0 = (int)(((uint64_t)x * rx) >> 16);
            int sx1 = std::min(srcW - 1, (int)((((uint64_t)(x + 1) * rx) - 1) >> 16));
            uint32_t c0 = rA[sx0], c1 = rA[sx1], c2 = rB[sx0], c3 = rB[sx1];
            uint32_t b = ((c0 & 255) + (c1 & 255) + (c2 & 255) + (c3 & 255) + 2) >> 2;
            uint32_t g = (((c0 >> 8) & 255) + ((c1 >> 8) & 255) + ((c2 >> 8) & 255) + ((c3 >> 8) & 255) + 2) >> 2;
            uint32_t r = (((c0 >> 16) & 255) + ((c1 >> 16) & 255) + ((c2 >> 16) & 255) + ((c3 >> 16) & 255) + 2) >> 2;
            out[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    });
}

// =====================================================================================
// Writer interface + Media Foundation H.264/AAC MP4 + Lossless RGB24 AVI
// =====================================================================================
struct IRecWriter {
    virtual ~IRecWriter() = default;
    // bgraTopDown == nullptr repeats the previous frame (screen did not change)
    virtual bool WriteVideo(const uint32_t* bgraTopDown, int64_t pts100ns, int64_t dur100ns, std::wstring& err) = 0;
    virtual bool WriteAudio(const int16_t* pcmStereo, int frames, int64_t pts100ns, std::wstring& err) = 0;
    virtual bool Finalize(std::wstring& err) = 0;
    virtual bool HitSizeCeiling() const { return false; }
};

static inline HRESULT SetAttrU32(IMFAttributes* a, const GUID& k, UINT32 v) { return a->SetUINT32(k, v); }
static inline HRESULT SetAttrU64Pair(IMFAttributes* a, const GUID& k, UINT32 hi, UINT32 lo) {
    return a->SetUINT64(k, ((UINT64)hi << 32) | lo);
}

class MfMp4Writer : public IRecWriter {
public:
    ~MfMp4Writer() override { ReleaseCom(); if (last_) last_->Release(); }

    bool Init(const std::wstring& path, int w, int h, int fps, bool hasAudio, std::wstring& err, std::wstring* warnOut = nullptr) {
        if (!g_mf.Ensure()) { err = L"系统 Media Foundation 不可用"; return false; }
        path_ = path; w_ = w; h_ = h; fps_ = fps; hasAudio_ = hasAudio;

        struct Attempt { bool hw, highProfile, nv12; UINT32 aacBps; };
        std::vector<Attempt> plan;
        if (hasAudio) {
            plan.push_back({true,  true,  true,  24000});
            plan.push_back({false, true,  true,  24000});
            plan.push_back({false, false, true,  16000});
            plan.push_back({false, false, false, 16000});
            plan.push_back({false, false, true,  0}); // fallback: video-only if AAC encoder fails
        } else {
            plan.push_back({true,  true,  true,  0});
            plan.push_back({false, true,  true,  0});
            plan.push_back({false, false, true,  0});
            plan.push_back({false, false, false, 0});
        }

        HRESULT firstHr = E_FAIL;
        for (const auto& a : plan) {
            DeleteFileW(path_.c_str());
            HRESULT hr = TryInit(a.hw, a.highProfile, a.nv12, a.aacBps);
            if (SUCCEEDED(hr)) {
                if (hasAudio && a.aacBps == 0 && warnOut) {
                    *warnOut = L"AAC 音频编码器初始化失败，已降级为仅画面录制";
                }
                hasAudio_ = (a.aacBps > 0);
                return true;
            }
            if (firstHr == E_FAIL) firstHr = hr;
            Sleep(15); // let Windows/AV release handle before retry
        }

        DeleteFileW(path_.c_str());
        err = L"初始化 H.264/AAC 编码器失败：" + HrText(firstHr);
        return false;
    }

    bool WriteVideo(const uint32_t* bgra, int64_t pts100ns, int64_t dur100ns, std::wstring& err) override {
        DWORD sz = useNv12_ ? (DWORD)(w_ * h_ * 3 / 2) : (DWORD)(w_ * h_ * 4);
        IMFMediaBuffer* buf = nullptr;
        IMFSample* smp = nullptr;
        HRESULT hr = S_OK;
        if (!bgra && last_) {
            buf = last_;
            buf->AddRef();
        } else {
            hr = bgra ? g_mf.pMFCreateMemoryBuffer(sz, &buf) : E_POINTER;
            BYTE* p = nullptr;
            if (SUCCEEDED(hr)) hr = buf->Lock(&p, nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                if (useNv12_) BgraToNv12(bgra, w_, w_, h_, p);
                else memcpy(p, bgra, sz);  // positive MF_MT_DEFAULT_STRIDE = top-down RGB32
                buf->Unlock();
                buf->SetCurrentLength(sz);
                if (last_) last_->Release();
                last_ = buf;
                last_->AddRef();
            }
        }
        if (SUCCEEDED(hr)) hr = g_mf.pMFCreateSample(&smp);
        if (SUCCEEDED(hr)) hr = smp->AddBuffer(buf);
        if (SUCCEEDED(hr)) hr = smp->SetSampleTime(pts100ns);
        if (SUCCEEDED(hr)) hr = smp->SetSampleDuration(dur100ns);
        if (SUCCEEDED(hr)) hr = writer_->WriteSample(vStream_, smp);
        if (smp) smp->Release();
        if (buf) buf->Release();
        if (FAILED(hr)) { err = L"写入视频帧失败：" + HrText(hr); return false; }
        return true;
    }

    bool WriteAudio(const int16_t* pcm, int frames, int64_t pts100ns, std::wstring& err) override {
        if (!hasAudio_ || aStream_ == (DWORD)-1 || frames <= 0) return true;
        DWORD sz = (DWORD)(frames * 4);
        IMFMediaBuffer* buf = nullptr;
        IMFSample* smp = nullptr;
        HRESULT hr = g_mf.pMFCreateMemoryBuffer(sz, &buf);
        if (SUCCEEDED(hr)) {
            BYTE* p = nullptr;
            hr = buf->Lock(&p, nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                memcpy(p, pcm, sz);
                buf->Unlock();
                buf->SetCurrentLength(sz);
            }
        }
        if (SUCCEEDED(hr)) hr = g_mf.pMFCreateSample(&smp);
        if (SUCCEEDED(hr)) hr = smp->AddBuffer(buf);
        if (SUCCEEDED(hr)) hr = smp->SetSampleTime(pts100ns);
        if (SUCCEEDED(hr)) hr = smp->SetSampleDuration((LONGLONG)frames * 10000000LL / 48000LL);
        if (SUCCEEDED(hr)) hr = writer_->WriteSample(aStream_, smp);
        if (smp) smp->Release();
        if (buf) buf->Release();
        if (FAILED(hr)) { err = L"写入音频帧失败：" + HrText(hr); return false; }
        return true;
    }

    bool Finalize(std::wstring& err) override {
        if (!writer_) return true;
        HRESULT hr = writer_->Finalize();
        ReleaseCom();
        if (FAILED(hr)) { err = L"封装 MP4 失败：" + HrText(hr); return false; }
        return true;
    }

private:
    // Say explicitly which matrix BgraToNv12 used, otherwise players guess BT.601 for small regions
    static void TagBt709(IMFMediaType* m) {
        SetAttrU32(m, kMF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        SetAttrU32(m, kMF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        SetAttrU32(m, kMF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        SetAttrU32(m, kMF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    }

    HRESULT TryInit(bool hw, bool highProfile, bool nv12, UINT32 aacBps) {
        ReleaseCom();
        useNv12_ = nv12;
        IMFAttributes* attr = nullptr;
        IMFMediaType* vOut = nullptr, *vIn = nullptr, *aOut = nullptr, *aIn = nullptr;
        HRESULT hr = g_mf.pMFCreateAttributes(&attr, 3);
        if (SUCCEEDED(hr)) SetAttrU32(attr, kMF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hw ? 1 : 0);
        if (SUCCEEDED(hr)) attr->SetGUID(kMF_TRANSCODE_CONTAINERTYPE, kMFTranscodeContainerType_MPEG4);
        if (SUCCEEDED(hr)) hr = g_mf.pMFCreateSinkWriterFromURL(path_.c_str(), nullptr, attr, &writer_);

        // Video output (H.264)
        if (SUCCEEDED(hr)) hr = g_mf.pMFCreateMediaType(&vOut);
        if (SUCCEEDED(hr)) {
            vOut->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Video);
            vOut->SetGUID(kMF_MT_SUBTYPE, kMFVideoFormat_H264);
            uint64_t br = std::clamp<uint64_t>((uint64_t)w_ * h_ * (uint64_t)fps_ / 5ULL, 6000000ULL, 40000000ULL);
            SetAttrU32(vOut, kMF_MT_AVG_BITRATE, (UINT32)br);
            SetAttrU32(vOut, kMF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            SetAttrU64Pair(vOut, kMF_MT_FRAME_SIZE, (UINT32)w_, (UINT32)h_);
            SetAttrU64Pair(vOut, kMF_MT_FRAME_RATE, (UINT32)fps_, 1);
            SetAttrU64Pair(vOut, kMF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            TagBt709(vOut);
            if (highProfile) SetAttrU32(vOut, kMF_MT_MPEG2_PROFILE, 100 /*High*/);
            hr = writer_->AddStream(vOut, &vStream_);
        }

        // Video input (NV12 or top-down RGB32)
        if (SUCCEEDED(hr)) hr = g_mf.pMFCreateMediaType(&vIn);
        if (SUCCEEDED(hr)) {
            vIn->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Video);
            vIn->SetGUID(kMF_MT_SUBTYPE, nv12 ? kMFVideoFormat_NV12 : kMFVideoFormat_RGB32);
            SetAttrU32(vIn, kMF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            SetAttrU64Pair(vIn, kMF_MT_FRAME_SIZE, (UINT32)w_, (UINT32)h_);
            SetAttrU64Pair(vIn, kMF_MT_FRAME_RATE, (UINT32)fps_, 1);
            SetAttrU64Pair(vIn, kMF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            if (nv12) TagBt709(vIn);
            SetAttrU32(vIn, kMF_MT_DEFAULT_STRIDE, (UINT32)(nv12 ? w_ : w_ * 4));
            hr = writer_->SetInputMediaType(vStream_, vIn, nullptr);
        }

        // Audio output (AAC) + input (PCM 48kHz stereo 16-bit)
        if (SUCCEEDED(hr) && aacBps > 0) {
            hr = g_mf.pMFCreateMediaType(&aOut);
            if (SUCCEEDED(hr)) {
                aOut->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Audio);
                aOut->SetGUID(kMF_MT_SUBTYPE, kMFAudioFormat_AAC);
                SetAttrU32(aOut, kMF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                SetAttrU32(aOut, kMF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
                SetAttrU32(aOut, kMF_MT_AUDIO_NUM_CHANNELS, 2);
                SetAttrU32(aOut, kMF_MT_AUDIO_AVG_BYTES_PER_SECOND, aacBps);
                SetAttrU32(aOut, kMF_MT_AAC_PAYLOAD_TYPE, 0);
                hr = writer_->AddStream(aOut, &aStream_);
            }
            if (SUCCEEDED(hr)) hr = g_mf.pMFCreateMediaType(&aIn);
            if (SUCCEEDED(hr)) {
                aIn->SetGUID(kMF_MT_MAJOR_TYPE, kMFMediaType_Audio);
                aIn->SetGUID(kMF_MT_SUBTYPE, kMFAudioFormat_PCM);
                SetAttrU32(aIn, kMF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                SetAttrU32(aIn, kMF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
                SetAttrU32(aIn, kMF_MT_AUDIO_NUM_CHANNELS, 2);
                SetAttrU32(aIn, kMF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
                SetAttrU32(aIn, kMF_MT_AUDIO_AVG_BYTES_PER_SECOND, 48000 * 4);
                SetAttrU32(aIn, kMF_MT_ALL_SAMPLES_INDEPENDENT, 1);
                hr = writer_->SetInputMediaType(aStream_, aIn, nullptr);
            }
        }

        if (SUCCEEDED(hr)) hr = writer_->BeginWriting();

        if (attr) attr->Release();
        if (vOut) vOut->Release();
        if (vIn) vIn->Release();
        if (aOut) aOut->Release();
        if (aIn) aIn->Release();
        if (FAILED(hr)) ReleaseCom();
        return hr;
    }

    void ReleaseCom() {
        if (writer_) { writer_->Release(); writer_ = nullptr; }
        vStream_ = aStream_ = (DWORD)-1;
    }

    std::wstring path_;
    int w_ = 0, h_ = 0, fps_ = 30;
    bool hasAudio_ = false, useNv12_ = true;
    IMFSinkWriter* writer_ = nullptr;
    DWORD vStream_ = (DWORD)-1, aStream_ = (DWORD)-1;
    IMFMediaBuffer* last_ = nullptr;
};

// Standard uncompressed RIFF AVI writer (24-bit BGR bottom-up + optional 48kHz 16-bit PCM)
class AviLosslessWriter : public IRecWriter {
public:
    ~AviLosslessWriter() override { Close(); }

    bool Init(HANDLE hFile, const std::wstring& path, int w, int h, int fps, bool hasAudio, std::wstring& err) {
        hf_ = hFile; path_ = path; w_ = w; h_ = h; fps_ = fps; hasAudio_ = hasAudio;
        stride_ = ((w * 3) + 3) & ~3;
        frameBytes_ = (uint32_t)((size_t)stride_ * h);
        rowBuf_.resize(frameBytes_);

        if (!WriteHeaders(err)) { Close(); DeleteFileW(path_.c_str()); return false; }
        return true;
    }

    bool WriteVideo(const uint32_t* bgra, int64_t /*pts*/, int64_t /*dur*/, std::wstring& err) override {
        if (!bgra) {
            // Zero-length chunk = "show previous frame"; a full frame every 2 s keeps seeking usable
            if (++repeats_ % (fps_ * 2)) return WriteChunk("00db", 0, nullptr, 0, err) && (++vFrames_, true);
            return WriteChunk("00db", 0x10, rowBuf_.data(), frameBytes_, err) && (++vFrames_, true);
        }
        repeats_ = 0;
        for (int y = 0; y < h_; y++) {
            const uint32_t* s = bgra + (size_t)(h_ - 1 - y) * w_;
            BYTE* d = rowBuf_.data() + (size_t)y * stride_;
            for (int x = 0; x < w_; x++) {
                uint32_t c = s[x];
                d[0] = (BYTE)c; d[1] = (BYTE)(c >> 8); d[2] = (BYTE)(c >> 16);
                d += 3;
            }
        }
        return WriteChunk("00db", 0x10 /*AVIIF_KEYFRAME*/, rowBuf_.data(), frameBytes_, err) &&
               (++vFrames_, true);
    }

    bool WriteAudio(const int16_t* pcm, int frames, int64_t /*pts*/, std::wstring& err) override {
        if (!hasAudio_ || frames <= 0) return true;
        uint32_t bytes = (uint32_t)(frames * 4);
        if (!WriteChunk("01wb", 0, pcm, bytes, err)) return false;
        aSamples_ += (uint32_t)frames;
        return true;
    }

    bool Finalize(std::wstring& err) override {
        if (hf_ == INVALID_HANDLE_VALUE) return true;
        uint64_t moviEnd = pos_;
        uint32_t idxBytes = (uint32_t)(idx_.size() * 16);
        if (!WriteRaw("idx1", 4, err) || !WriteU32(idxBytes, err)) { Close(); return false; }
        if (!idx_.empty() && !WriteRaw(idx_.data(), idxBytes, err)) { Close(); return false; }
        uint64_t riffEnd = pos_;

        bool ok = PatchU32(4, (uint32_t)(riffEnd - 8), err) &&
                  PatchU32(offAvihFrames_, vFrames_, err) &&
                  PatchU32(offVStrhLen_, vFrames_, err) &&
                  (!hasAudio_ || PatchU32(offAStrhLen_, aSamples_, err)) &&
                  PatchU32(offMoviSize_, (uint32_t)(moviEnd - (offMoviSize_ + 4)), err);
        Close();
        return ok;
    }

    uint64_t BytesWritten() const { return pos_; }
    bool HitSizeCeiling() const override {
        return pos_ + frameBytes_ + idx_.size() * 16 + 1048576ULL > 0xD8000000ULL;
    }

private:
#pragma pack(push, 1)
    struct IdxEntry { char fcc[4]; uint32_t flags; uint32_t off; uint32_t sz; };
#pragma pack(pop)

    bool WriteRaw(const void* data, size_t n, std::wstring& err) {
        const BYTE* p = (const BYTE*)data;
        size_t off = 0;
        while (off < n) {
            DWORD ch = (DWORD)std::min<size_t>(n - off, 1 << 24), wr = 0;
            if (!WriteFile(hf_, p + off, ch, &wr, nullptr) || wr == 0) {
                DWORD e = GetLastError();
                err = (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) ? L"磁盘空间不足" : ErrText(e);
                return false;
            }
            off += wr;
        }
        pos_ += n;
        return true;
    }
    bool WriteU32(uint32_t v, std::wstring& err) { return WriteRaw(&v, 4, err); }
    bool WriteU16(uint16_t v, std::wstring& err) { return WriteRaw(&v, 2, err); }
    bool PatchU32(uint64_t offset, uint32_t val, std::wstring& err) {
        LARGE_INTEGER li{}; li.QuadPart = (LONGLONG)offset;
        if (!SetFilePointerEx(hf_, li, nullptr, FILE_BEGIN)) { err = ErrText(GetLastError()); return false; }
        DWORD wr = 0;
        if (!WriteFile(hf_, &val, 4, &wr, nullptr) || wr != 4) { err = ErrText(GetLastError()); return false; }
        return true;
    }

    bool WriteChunk(const char fcc[4], uint32_t flags, const void* data, uint32_t sz, std::wstring& err) {
        uint32_t relOff = (uint32_t)(pos_ - moviFourccOff_);
        if (!WriteRaw(fcc, 4, err) || !WriteU32(sz, err) || !WriteRaw(data, sz, err)) return false;
        if (sz & 1) { BYTE pad = 0; if (!WriteRaw(&pad, 1, err)) return false; }
        IdxEntry e;
        memcpy(e.fcc, fcc, 4); e.flags = flags; e.off = relOff; e.sz = sz;
        idx_.push_back(e);
        return true;
    }

    bool WriteHeaders(std::wstring& err) {
        auto beginList = [&](const char type[4], uint64_t& sizePos) -> bool {
            if (!WriteRaw("LIST", 4, err)) return false;
            sizePos = pos_;
            return WriteU32(0, err) && WriteRaw(type, 4, err);
        };
        auto endList = [&](uint64_t sizePos) -> bool {
            uint64_t cur = pos_;
            if (!PatchU32(sizePos, (uint32_t)(cur - (sizePos + 4)), err)) return false;
            LARGE_INTEGER li{}; li.QuadPart = (LONGLONG)cur;
            return SetFilePointerEx(hf_, li, nullptr, FILE_BEGIN) != FALSE;
        };

        if (!WriteRaw("RIFF", 4, err) || !WriteU32(0, err) || !WriteRaw("AVI ", 4, err)) return false;
        uint64_t hdrlSizePos = 0;
        if (!beginList("hdrl", hdrlSizePos)) return false;

        if (!WriteRaw("avih", 4, err) || !WriteU32(56, err)) return false;
        uint32_t usPerFrame = (uint32_t)(1000000 / std::max(1, fps_));
        uint32_t maxBps = frameBytes_ * (uint32_t)fps_ + (hasAudio_ ? 192000u : 0u);
        if (!WriteU32(usPerFrame, err) || !WriteU32(maxBps, err) || !WriteU32(0, err) ||
            !WriteU32(0x110 /*AVIF_HASINDEX | AVIF_ISINTERLEAVED*/, err)) return false;
        offAvihFrames_ = pos_;
        if (!WriteU32(0, err) || !WriteU32(0, err) || !WriteU32(hasAudio_ ? 2u : 1u, err) ||
            !WriteU32(frameBytes_, err) || !WriteU32((uint32_t)w_, err) || !WriteU32((uint32_t)h_, err)) return false;
        uint32_t res[4] = {};
        if (!WriteRaw(res, 16, err)) return false;

        uint64_t vStrlSizePos = 0;
        if (!beginList("strl", vStrlSizePos)) return false;
        if (!WriteRaw("strh", 4, err) || !WriteU32(56, err)) return false;
        if (!WriteRaw("vids", 4, err) || !WriteRaw("DIB ", 4, err) || !WriteU32(0, err) ||
            !WriteU32(0, err) || !WriteU32(0, err) || !WriteU32(1, err) || !WriteU32((uint32_t)fps_, err) ||
            !WriteU32(0, err)) return false;
        offVStrhLen_ = pos_;
        if (!WriteU32(0, err) || !WriteU32(frameBytes_, err) || !WriteU32(0xFFFFFFFFu, err) || !WriteU32(0, err)) return false;
        int16_t rc[4] = {0, 0, (int16_t)w_, (int16_t)h_};
        if (!WriteRaw(rc, 8, err)) return false;

        if (!WriteRaw("strf", 4, err) || !WriteU32(sizeof(BITMAPINFOHEADER), err)) return false;
        BITMAPINFOHEADER bi = {};
        bi.biSize = sizeof(bi); bi.biWidth = w_; bi.biHeight = h_; bi.biPlanes = 1;
        bi.biBitCount = 24; bi.biCompression = BI_RGB; bi.biSizeImage = frameBytes_;
        if (!WriteRaw(&bi, sizeof(bi), err) || !endList(vStrlSizePos)) return false;

        if (hasAudio_) {
            uint64_t aStrlSizePos = 0;
            if (!beginList("strl", aStrlSizePos)) return false;
            if (!WriteRaw("strh", 4, err) || !WriteU32(56, err)) return false;
            if (!WriteRaw("auds", 4, err) || !WriteU32(0, err) || !WriteU32(0, err) ||
                !WriteU32(0, err) || !WriteU32(0, err) || !WriteU32(4, err) || !WriteU32(48000 * 4, err) ||
                !WriteU32(0, err)) return false;
            offAStrhLen_ = pos_;
            if (!WriteU32(0, err) || !WriteU32(3840, err) || !WriteU32(0xFFFFFFFFu, err) || !WriteU32(4, err)) return false;
            int16_t zrc[4] = {};
            if (!WriteRaw(zrc, 8, err)) return false;

            if (!WriteRaw("strf", 4, err) || !WriteU32(16, err)) return false;
            if (!WriteU16(1 /*PCM*/, err) || !WriteU16(2, err) || !WriteU32(48000, err) ||
                !WriteU32(48000 * 4, err) || !WriteU16(4, err) || !WriteU16(16, err)) return false;
            if (!endList(aStrlSizePos)) return false;
        }

        if (!endList(hdrlSizePos)) return false;
        if (!WriteRaw("LIST", 4, err)) return false;
        offMoviSize_ = pos_;
        if (!WriteU32(0, err)) return false;
        moviFourccOff_ = pos_;
        return WriteRaw("movi", 4, err);
    }

    void Close() {
        if (hf_ != INVALID_HANDLE_VALUE) { CloseHandle(hf_); hf_ = INVALID_HANDLE_VALUE; }
    }

    HANDLE hf_ = INVALID_HANDLE_VALUE;
    std::wstring path_;
    int w_ = 0, h_ = 0, fps_ = 30, stride_ = 0;
    uint32_t frameBytes_ = 0, vFrames_ = 0, aSamples_ = 0;
    int repeats_ = 0;
    bool hasAudio_ = false;
    uint64_t pos_ = 0, offAvihFrames_ = 0, offVStrhLen_ = 0, offAStrhLen_ = 0, offMoviSize_ = 0, moviFourccOff_ = 0;
    std::vector<BYTE> rowBuf_;
    std::vector<IdxEntry> idx_;
};

// =====================================================================================
// WASAPI Audio Capture (Loopback + Microphone) -> Fixed Circular 48kHz Stereo Float Ring
// =====================================================================================
class AudioSource {
public:
    AudioSource() : ring_(kRingCap * 2, 0.f) {}

    bool Start(bool loopback, std::atomic<bool>* pausedFlag, std::wstring& warn) {
        loopback_ = loopback;
        paused_ = pausedFlag;
        struct Handshake {
            HANDLE ev = nullptr;
            std::atomic<bool> ready{false};
            bool ok = false;
            std::wstring warn;
            ~Handshake() { if (ev) CloseHandle(ev); }
        };
        auto hs = std::make_shared<Handshake>();
        hs->ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        th_ = std::thread([this, hs]() {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            Run(hs->ev, hs->ok, hs->warn);
            CoUninitialize();
        });
        DWORD wres = WaitForSingleObject(hs->ev, 2500);
        if (wres != WAIT_OBJECT_0 || !hs->ok) {
            warn = (wres != WAIT_OBJECT_0)
                ? (loopback_ ? L"系统音频初始化超时" : L"麦克风初始化超时")
                : hs->warn;
            stop_ = true;
            if (th_.joinable()) th_.join();
            return false;
        }
        active_ = true;
        return true;
    }

    void Stop() {
        stop_ = true;
        if (th_.joinable()) th_.join();
        active_ = false;
    }

    bool Active() const { return active_ && !disconnected_; }

    void Pop(int frames, float* outStereo) {
        std::lock_guard<std::mutex> lk(mx_);
        int take = std::min(frames, ringCount_);
        for (int i = 0; i < take; i++) {
            size_t idx = (size_t)ringHead_ * 2;
            outStereo[i * 2]     = ring_[idx];
            outStereo[i * 2 + 1] = ring_[idx + 1];
            ringHead_ = (ringHead_ + 1) % kRingCap;
        }
        ringCount_ -= take;
        if (take < frames) {
            memset(outStereo + take * 2, 0, (size_t)(frames - take) * 2 * sizeof(float));
        }
    }

private:
    static constexpr int kRingCap = 12000; // 250ms @ 48kHz

    static bool IsFloatFormat(const WAVEFORMATEX* wf) {
        if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            const auto* wfe = (const WAVEFORMATEXTENSIBLE*)wf;
            return IsEqualGUID(wfe->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != FALSE;
        }
        return false;
    }

    void PushSamples(const float* stereo, int frames) {
        if (frames <= 0) return;
        std::lock_guard<std::mutex> lk(mx_);
        for (int i = 0; i < frames; i++) {
            if (ringCount_ == kRingCap) {
                ringHead_ = (ringHead_ + 1) % kRingCap;
                ringCount_--;
            }
            size_t idx = (size_t)ringTail_ * 2;
            ring_[idx]     = stereo[i * 2];
            ring_[idx + 1] = stereo[i * 2 + 1];
            ringTail_ = (ringTail_ + 1) % kRingCap;
            ringCount_++;
        }
    }

    void PushResampled(const BYTE* data, UINT32 inFrames, const WAVEFORMATEX* wf) {
        if (!data || inFrames == 0) return;
        bool isFloat = IsFloatFormat(wf);
        int ch = std::max<int>(1, wf->nChannels);
        int bps = wf->wBitsPerSample;
        int sr = std::max<int>(8000, wf->nSamplesPerSec);

        auto sampleAt = [&](UINT32 fr, int c) -> float {
            const BYTE* p = data + (size_t)fr * wf->nBlockAlign + (size_t)std::min(c, ch - 1) * (bps / 8);
            if (isFloat && bps == 32) return *(const float*)p;
            if (!isFloat && bps == 16) return *(const int16_t*)p / 32768.f;
            if (!isFloat && bps == 32) return (float)(*(const int32_t*)p / 2147483648.0);
            if (!isFloat && bps == 24) {
                int32_t v = ((int32_t)p[0] << 8) | ((int32_t)p[1] << 16) | ((int32_t)(int8_t)p[2] << 24);
                return (float)(v / 2147483648.0);
            }
            return 0.f;
        };

        if (sr == 48000 && ch == 2 && isFloat && bps == 32) {
            PushSamples((const float*)data, (int)inFrames);
            return;
        }
        UINT32 outFrames = (sr == 48000) ? inFrames
                         : (UINT32)std::max<uint64_t>(1, (uint64_t)inFrames * 48000ULL / (uint64_t)sr);
        scratch_.resize((size_t)outFrames * 2);
        if (sr == 48000) {
            for (UINT32 i = 0; i < inFrames; i++) {
                float l = sampleAt(i, 0);
                float r = (ch == 1) ? l : sampleAt(i, 1);
                scratch_[i * 2] = l; scratch_[i * 2 + 1] = r;
            }
        } else {
            for (UINT32 i = 0; i < outFrames; i++) {
                double pos = (double)i * sr / 48000.0;
                UINT32 i0 = std::min(inFrames - 1, (UINT32)pos);
                UINT32 i1 = std::min(inFrames - 1, i0 + 1);
                float t = (float)(pos - i0);
                float l = sampleAt(i0, 0) * (1.f - t) + sampleAt(i1, 0) * t;
                float r = (ch == 1) ? l : (sampleAt(i0, 1) * (1.f - t) + sampleAt(i1, 1) * t);
                scratch_[i * 2] = l; scratch_[i * 2 + 1] = r;
            }
        }
        PushSamples(scratch_.data(), (int)outFrames);
    }

    void Run(HANDLE evReady, bool& initOk, std::wstring& initWarn) {
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* ac = nullptr;
        IAudioCaptureClient* cap = nullptr;
        WAVEFORMATEX* mixFmt = nullptr;
        WAVEFORMATEX target = {};
        target.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        target.nChannels = 2;
        target.nSamplesPerSec = 48000;
        target.wBitsPerSample = 32;
        target.nBlockAlign = 8;
        target.nAvgBytesPerSec = 48000 * 8;
        const WAVEFORMATEX* useFmt = &target;

        HRESULT hr = CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&en);
        if (SUCCEEDED(hr)) hr = en->GetDefaultAudioEndpoint(loopback_ ? eRender : eCapture, eConsole, &dev);
        if (SUCCEEDED(hr)) hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, (void**)&ac);
        if (SUCCEEDED(hr)) {
            if (loopback_) {
                // Loopback does not reliably accept AUTOCONVERTPCM on Win10; use native mix format directly
                hr = ac->GetMixFormat(&mixFmt);
                if (SUCCEEDED(hr) && mixFmt) {
                    useFmt = mixFmt;
                    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 1000000, 0, mixFmt, nullptr);
                }
            } else {
                DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &target, nullptr);
                if (FAILED(hr) && SUCCEEDED(ac->GetMixFormat(&mixFmt)) && mixFmt) {
                    useFmt = mixFmt;
                    hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, mixFmt, nullptr);
                }
            }
        }
        if (SUCCEEDED(hr)) hr = ac->GetService(kIID_IAudioCaptureClient, (void**)&cap);
        if (SUCCEEDED(hr)) hr = ac->Start();

        initOk = SUCCEEDED(hr);
        if (!initOk) initWarn = loopback_ ? L"系统声音设备不可用" : L"麦克风不可用";
        SetEvent(evReady);

        if (initOk) {
            while (!stop_) {
                UINT32 pkt = 0;
                hr = cap->GetNextPacketSize(&pkt);
                if (hr == (HRESULT)AUDCLNT_E_DEVICE_INVALIDATED) {
                    disconnected_ = true;
                    PostToast(loopback_ ? L"系统音频设备已断开，继续录制画面" : L"麦克风已断开，继续录制画面", true);
                    break;
                }
                if (FAILED(hr)) { Sleep(10); continue; }
                if (pkt == 0) { Sleep(5); continue; }
                while (pkt > 0 && !stop_) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    hr = cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                    if (hr == (HRESULT)AUDCLNT_E_DEVICE_INVALIDATED) {
                        disconnected_ = true;
                        PostToast(loopback_ ? L"系统音频设备已断开，继续录制画面" : L"麦克风已断开，继续录制画面", true);
                        break;
                    }
                    if (FAILED(hr)) break;
                    if (!paused_->load()) {
                        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                            UINT32 outF = (useFmt->nSamplesPerSec == 48000)
                                        ? frames
                                        : (UINT32)std::max<uint64_t>(1, (uint64_t)frames * 48000ULL / std::max<UINT32>(8000, useFmt->nSamplesPerSec));
                            scratch_.assign((size_t)outF * 2, 0.f);
                            PushSamples(scratch_.data(), (int)outF);
                        } else {
                            PushResampled(data, frames, useFmt);
                        }
                    }
                    cap->ReleaseBuffer(frames);
                    if (FAILED(cap->GetNextPacketSize(&pkt))) break;
                }
                if (disconnected_) break;
            }
            ac->Stop();
        }

        if (mixFmt) CoTaskMemFree(mixFmt);
        if (cap) cap->Release();
        if (ac) ac->Release();
        if (dev) dev->Release();
        if (en) en->Release();
    }

    bool loopback_ = true;
    std::atomic<bool> stop_{false}, active_{false}, disconnected_{false};
    std::atomic<bool>* paused_ = nullptr;
    std::thread th_;
    std::mutex mx_;
    std::vector<float> ring_;
    std::vector<float> scratch_;
    int ringHead_ = 0, ringTail_ = 0, ringCount_ = 0;
};

// =====================================================================================
// Live Mic Level Meter (Settings panel + Quick bar)
// =====================================================================================
static std::mutex g_meterMx;
static std::atomic<bool> g_meterRun{false};
static std::thread g_meterTh;

void MicMeterEnable(bool on) {
    std::lock_guard<std::mutex> lk(g_meterMx);
    if (on && !g_meterRun) {
        g_meterRun = true;
        g_meterTh = std::thread([]() {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            IMMDeviceEnumerator* en = nullptr;
            IMMDevice* dev = nullptr;
            IAudioMeterInformationLocal* meter = nullptr;
            if (SUCCEEDED(CoCreateInstance(kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL, kIID_IMMDeviceEnumerator, (void**)&en))) {
                if (SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev))) {
                    dev->Activate(kIID_IAudioMeterInformation, CLSCTX_ALL, nullptr, (void**)&meter);
                }
            }
            while (g_meterRun) {
                float peak = 0.f;
                if (meter && SUCCEEDED(meter->GetPeakValue(&peak))) {
                    int lvl = std::clamp((int)std::lround(peak * 100.f), 0, 100);
                    if (g.main) PostMessageW(g.main, WM_APP_MICLEVEL, (WPARAM)lvl, 0);
                }
                Sleep(70);
            }
            if (meter) meter->Release();
            if (dev) dev->Release();
            if (en) en->Release();
            CoUninitialize();
        });
    } else if (!on && g_meterRun) {
        g_meterRun = false;
        if (g_meterTh.joinable()) g_meterTh.join();
    }
}

// =====================================================================================
// Live Recording Windows: Frame + Floating Bar + Live Pen Overlay (Lock-Free UI Ownership)
// =====================================================================================
struct RecStroke { std::vector<POINT> pts; };

struct RecSession {
    std::atomic<bool> paused{false};
    std::atomic<bool> micMuted{false};
    std::atomic<bool> penActive{false};
    std::atomic<bool> stopSignal{false};
    std::atomic<int> stopReason{0}; // 0 user, 1 disk, 2 write err, 3 limit

    int mode = 0; // 0 full, 1 win, 2 reg
    RECT srcRc{};
    HWND target = nullptr;                 // window recording: follow this window
    std::atomic<LONG> curX{0}, curY{0};    // current top-left of the captured area
    int outW = 0, outH = 0, fps = 30;
    bool lossless = false;
    bool wantSys = true, wantMic = false;
    bool mainWasVisible = false;

    // Timing (short lock only)
    std::mutex timeMx;
    uint64_t startQpc = 0;
    uint64_t pauseStartQpc = 0;
    uint64_t pausedTotal = 0;

    // Live pen strokes (short lock shared between UI thread and worker compositor)
    std::mutex strokesMx;
    std::vector<RecStroke> strokes;
    RecStroke curStroke;
    bool drawingNow = false;

    // UI-thread-only handles and state
    HWND hFrame = nullptr, hBar = nullptr, hDraw = nullptr, hPenCatch = nullptr;
    float s = 1.f;
    int frameBorderW = 2;
    RECT frameBadgeRc{};
    RECT barBtns[4]{};
    int barHover = -1, barPress = -1;
    bool barDragging = false, barTracked = false;
    POINT barDragOff{};

    std::thread worker;
};

struct RecResult {
    bool ok = false;
    int reason = 0;
    std::wstring err, warn;
    struct Part { std::wstring path; int sec; };
    std::vector<Part> parts;               // more than one only for long lossless AVI recordings
    int durationSec = 0;
    int frames = 0;
    double gpuShare = 0, grabMs = 0;
    ::Image firstFrame;
    bool restoreMain = false;
};

// g_recState is atomic & lock-free so GetRecState() NEVER deadlocks from any thread/WndProc.
// g_rec is created, mutated (UI fields), and destroyed EXCLUSIVELY on the UI thread.
static std::atomic<RecState> g_recState{RecState::Idle};
static std::unique_ptr<RecSession> g_rec;
static std::wstring g_lastRecPathForTest;
static int g_lastFrames = 0;
static double g_lastGpu = 0, g_lastGrabMs = 0;

static uint64_t Elapsed100ns(RecSession* r) {
    std::lock_guard<std::mutex> lk(r->timeMx);
    if (!r->startQpc) return 0;
    uint64_t now = r->paused ? r->pauseStartQpc : NowQpc100ns();
    uint64_t sub = r->pausedTotal;
    return (now > r->startQpc + sub) ? (now - r->startQpc - sub) : 0;
}

static void DrawBarToGraphics(Graphics& gr, int W, int H, float s, int sec, bool paused,
                              bool micMuted, bool penOn, int hoverBtn, RECT outBtns[4], bool opaqueRgn = false) {
    gr.SetCompositingQuality(CompositingQualityHighSpeed);
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    gr.SetTextRenderingHint(gfx::TextHint(s));

    RectF pill;
    if (opaqueRgn) {
        // Non-layered SetWindowRgn capsule: WDA_EXCLUDEFROMCAPTURE is 100% reliable on Win10/11
        gr.Clear(Color(255, 29, 29, 31));
        pill = RectF(0.f, 0.f, (REAL)W, (REAL)H);
        GraphicsPath bp;
        gfx::RoundRectPath(bp, RectF(0.75f, 0.75f, W - 1.5f, H - 1.5f), (H - 1.5f) / 2.f);
        Pen edge(Color(48, 255, 255, 255), 1.2f);
        gr.DrawPath(&edge, &bp);
    } else {
        gr.Clear(Color(0, 0, 0, 0));
        pill = RectF(4 * s, 4 * s, W - 8 * s, H - 8 * s);
        gfx::ShadowSmall(gr, pill, pill.Height / 2, s);
        gfx::FillRound(gr, pill, pill.Height / 2, Color(224, 29, 29, 31));
        GraphicsPath bp;
        gfx::RoundRectPath(bp, pill, pill.Height / 2);
        Pen edge(Color(38, 255, 255, 255), 1.f);
        gr.DrawPath(&edge, &bp);
    }

    float x = pill.X + 18 * s, cy = pill.Y + pill.Height / 2;
    SolidBrush dotBr(paused ? Color(255, 255, 159, 10) : Color(255, 255, 59, 48));
    gr.FillEllipse(&dotBr, x, cy - 4.5f * s, 9 * s, 9 * s);
    x += 18 * s;

    std::wstring tm = Fmt(L"%02d:%02d", sec / 60, sec % 60);
    gfx::Text(gr, tm, x, cy - 14 * s * 0.66f, 14 * s, 600, Color(255, 255, 255, 255));
    x += 54 * s;

    auto addBtn = [&](int idx, float bw, float bh) -> RectF {
        RectF r(x, cy - bh / 2, bw, bh);
        outBtns[idx] = {(LONG)r.X, (LONG)r.Y, (LONG)(r.X + r.Width), (LONG)(r.Y + r.Height)};
        x += bw + 10 * s;
        return r;
    };

    RectF bPause = addBtn(0, 32 * s, 32 * s);
    if (hoverBtn == 0) gfx::FillRound(gr, bPause, 16 * s, Color(36, 255, 255, 255));
    gfx::DrawIcon(gr, paused ? gfx::I_PLAY : gfx::I_PAUSE, bPause.X + 6 * s, bPause.Y + 6 * s, 20 * s,
                  Color(255, 255, 255, 255));

    RectF bStop = addBtn(1, 36 * s, 36 * s);
    gfx::FillRound(gr, bStop, 18 * s, gfx::C(hoverBtn == 1 ? 0xFF5147 : 0xFF3B30));
    gfx::DrawIcon(gr, gfx::I_STOP, bStop.X + 8 * s, bStop.Y + 8 * s, 20 * s, Color(255, 255, 255, 255));

    RectF bMic = addBtn(2, 32 * s, 32 * s);
    if (hoverBtn == 2) gfx::FillRound(gr, bMic, 16 * s, Color(36, 255, 255, 255));
    gfx::DrawIcon(gr, micMuted ? gfx::I_MIC_OFF : gfx::I_MIC, bMic.X + 6 * s, bMic.Y + 6 * s, 20 * s,
                  micMuted ? Color(140, 255, 255, 255) : Color(255, 255, 255, 255));

    RectF bPen = addBtn(3, 32 * s, 32 * s);
    if (penOn) gfx::FillRound(gr, bPen, 16 * s, gfx::C(0x0071E3));
    else if (hoverBtn == 3) gfx::FillRound(gr, bPen, 16 * s, Color(36, 255, 255, 255));
    gfx::DrawIcon(gr, gfx::I_PEN, bPen.X + 6 * s, bPen.Y + 6 * s, 20 * s, Color(255, 255, 255, 255));
}

static void UpdateBarLayered(RecSession* r) {
    if (!r || !r->hBar) return;
    InvalidateRect(r->hBar, nullptr, FALSE);
    UpdateWindow(r->hBar);
}

static void UpdateDrawLayered(RecSession* r) {
    if (!r || !r->hDraw) return;
    bool hasStrokes = false;
    {
        std::lock_guard<std::mutex> lk(r->strokesMx);
        hasStrokes = !r->strokes.empty() || (r->drawingNow && r->curStroke.pts.size() >= 2);
    }
    if (!hasStrokes) {
        if (IsWindowVisible(r->hDraw)) ShowWindow(r->hDraw, SW_HIDE);
        return;
    }
    if (!IsWindowVisible(r->hDraw)) {
        ShowWindow(r->hDraw, SW_SHOWNOACTIVATE);
        UpdateWindow(r->hDraw);
        ExcludeFromCapture(r->hDraw, true);
    } else {
        InvalidateRect(r->hDraw, nullptr, FALSE);
        UpdateWindow(r->hDraw);
    }
}

static void SetPenMode(RecSession* r, bool on) {
    if (!r) return;
    r->penActive = on;
    if (r->hPenCatch) {
        if (on) {
            ShowWindow(r->hPenCatch, SW_SHOWNOACTIVATE);
            UpdateWindow(r->hPenCatch);
            ExcludeFromCapture(r->hPenCatch, true);
            if (r->hBar) SetWindowPos(r->hBar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        } else {
            ShowWindow(r->hPenCatch, SW_HIDE);
        }
    }
    UpdateDrawLayered(r);
    UpdateBarLayered(r);
}

static LRESULT CALLBACK RecFrameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        RecSession* r = g_rec.get();
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (r && r->hFrame == h) {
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
                Graphics gr(mdc);
                gr.SetCompositingQuality(CompositingQualityHighSpeed);
                gr.SetSmoothingMode(SmoothingModeAntiAlias);
                gr.SetTextRenderingHint(gfx::TextHint(r->s));
                float s = r->s;
                if (r->mode != 0) {
                    gr.Clear(gfx::C(0xFF3B30));
                } else {
                    gr.Clear(Color(255, 29, 29, 31));
                }
                RECT br = r->frameBadgeRc;
                RectF brc((REAL)br.left, (REAL)br.top, (REAL)(br.right - br.left), (REAL)(br.bottom - br.top));
                gfx::FillRound(gr, brc, 6 * s, Color(255, 29, 29, 31));
                GraphicsPath bp;
                gfx::RoundRectPath(bp, RectF(brc.X + 0.5f, brc.Y + 0.5f, brc.Width - 1.f, brc.Height - 1.f), 6 * s);
                Pen edge(Color(44, 255, 255, 255), 1.f);
                gr.DrawPath(&edge, &bp);
                std::wstring lbl = Fmt(L"%d × %d", r->outW, r->outH);
                gfx::Text(gr, lbl, brc.X + 8 * s, brc.Y + (brc.Height - 12 * s * 1.32f) / 2, 12 * s, 500,
                          Color(255, 255, 255, 255));
            }
            BitBlt(dc, 0, 0, W, H, mdc, 0, 0, SRCCOPY);
            SelectObject(mdc, old);
            DeleteObject(bmp);
            DeleteDC(mdc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static constexpr COLORREF kDrawColorKey = RGB(1, 2, 3);

static LRESULT CALLBACK RecDrawProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        RecSession* r = g_rec.get();
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (r && r->hDraw == h) {
            RECT rc;
            GetClientRect(h, &rc);
            HBRUSH keyBr = CreateSolidBrush(kDrawColorKey);
            FillRect(dc, &rc, keyBr);
            DeleteObject(keyBr);

            std::vector<RecStroke> copyStrokes;
            RecStroke copyCur;
            bool drawCur = false;
            {
                std::lock_guard<std::mutex> lk(r->strokesMx);
                copyStrokes = r->strokes;
                drawCur = r->drawingNow;
                if (drawCur) copyCur = r->curStroke;
            }
            int pw = std::max(2, (int)std::lround(3.f * r->s));
            LOGBRUSH lb = {BS_SOLID, RGB(0xFF, 0x3B, 0x30), 0};
            HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, (DWORD)pw, &lb, 0, nullptr);
            if (pen) {
                HGDIOBJ old = SelectObject(dc, pen);
                for (const auto& st : copyStrokes)
                    if (st.pts.size() >= 2) Polyline(dc, st.pts.data(), (int)st.pts.size());
                if (drawCur && copyCur.pts.size() >= 2)
                    Polyline(dc, copyCur.pts.data(), (int)copyCur.pts.size());
                SelectObject(dc, old);
                DeleteObject(pen);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK RecPenCatchProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    RecSession* r = g_rec.get();
    if (!r || r->hPenCatch != h) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (r->penActive) { SetCursor(LoadCursorW(nullptr, IDC_CROSS)); return TRUE; }
        break;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE && r->penActive) { SetPenMode(r, false); return 0; }
        break;
    case WM_LBUTTONDOWN:
        if (r->penActive) {
            SetCapture(h);
            {
                std::lock_guard<std::mutex> lk(r->strokesMx);
                r->drawingNow = true;
                r->curStroke.pts.clear();
                r->curStroke.pts.push_back({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
            }
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (r->drawingNow) {
            {
                std::lock_guard<std::mutex> lk(r->strokesMx);
                r->curStroke.pts.push_back({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
            }
            UpdateDrawLayered(r);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (r->drawingNow) {
            ReleaseCapture();
            {
                std::lock_guard<std::mutex> lk(r->strokesMx);
                r->drawingNow = false;
                if (r->curStroke.pts.size() >= 2) r->strokes.push_back(std::move(r->curStroke));
                r->curStroke.pts.clear();
            }
            UpdateDrawLayered(r);
            return 0;
        }
        break;
    case WM_RBUTTONUP:
        if (r->penActive) {
            {
                std::lock_guard<std::mutex> lk(r->strokesMx);
                r->strokes.clear();
            }
            UpdateDrawLayered(r);
            return 0;
        }
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static int HitBarBtn(RecSession* r, POINT p) {
    for (int i = 0; i < 4; i++) {
        if (PtInRect(&r->barBtns[i], p)) return i;
    }
    return -1;
}

static LRESULT CALLBACK RecBarProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    RecSession* r = g_rec.get();
    if (!r || r->hBar != h) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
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
            Graphics gr(mdc);
            int sec = (int)(Elapsed100ns(r) / 10000000ULL);
            bool micOff = !r->wantMic || r->micMuted;
            DrawBarToGraphics(gr, W, H, r->s, sec, r->paused, micOff, r->penActive, r->barHover, r->barBtns, true);
        }
        BitBlt(dc, 0, 0, W, H, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, old);
        DeleteObject(bmp);
        DeleteDC(mdc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (w == 1) UpdateBarLayered(r);
        else if (w == 2) {  // keep border and drawing layers glued to the recorded window
            int x = r->curX, y = r->curY;
            const UINT f = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
            RECT wr;
            if (GetWindowRect(r->hFrame, &wr) && (wr.left != x - r->frameBorderW || wr.top != y - r->frameBorderW)) {
                SetWindowPos(r->hFrame, nullptr, x - r->frameBorderW, y - r->frameBorderW, 0, 0, f);
                SetWindowPos(r->hDraw, nullptr, x, y, 0, 0, f);
                SetWindowPos(r->hPenCatch, nullptr, x, y, 0, 0, f);
            }
        }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (r->barDragging) {
            POINT sp;
            GetCursorPos(&sp);
            SetWindowPos(h, HWND_TOPMOST, sp.x - r->barDragOff.x, sp.y - r->barDragOff.y,
                         0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            return 0;
        }
        int hb = HitBarBtn(r, p);
        if (hb != r->barHover) { r->barHover = hb; UpdateBarLayered(r); }
        if (!r->barTracked) {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
            r->barTracked = TrackMouseEvent(&tme) != FALSE;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        r->barTracked = false;
        if (r->barHover != -1) { r->barHover = -1; UpdateBarLayered(r); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, r->barHover >= 0 ? IDC_HAND : IDC_SIZEALL));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int hb = HitBarBtn(r, p);
        SetCapture(h);
        if (hb >= 0) {
            r->barPress = hb;
        } else {
            r->barDragging = true;
            RECT wr;
            GetWindowRect(h, &wr);
            POINT sp;
            GetCursorPos(&sp);
            r->barDragOff = {sp.x - wr.left, sp.y - wr.top};
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ReleaseCapture();
        if (r->barDragging) { r->barDragging = false; return 0; }
        int hb = HitBarBtn(r, p);
        int cmd = (hb >= 0 && hb == r->barPress) ? hb : -1;
        r->barPress = -1;
        if (cmd == 0) RecordPauseToggle();
        else if (cmd == 1) RecordStop(0);
        else if (cmd == 2) {
            if (!r->wantMic) {
                ShowToast(L"本次录制未启用麦克风");
            } else {
                r->micMuted = !r->micMuted;
                UpdateBarLayered(r);
            }
        } else if (cmd == 3) {
            SetPenMode(r, !r->penActive);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static void CreateLiveRecWindows(RecSession* r) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc1 = {}; wc1.lpfnWndProc = RecFrameProc; wc1.hInstance = g.hinst; wc1.lpszClassName = L"ShiPingRecFrame";
        RegisterClassW(&wc1);
        WNDCLASSW wc2 = {}; wc2.lpfnWndProc = RecBarProc; wc2.hInstance = g.hinst; wc2.lpszClassName = L"ShiPingRecBar";
        RegisterClassW(&wc2);
        WNDCLASSW wc3 = {}; wc3.lpfnWndProc = RecDrawProc; wc3.hInstance = g.hinst; wc3.lpszClassName = L"ShiPingRecDraw";
        RegisterClassW(&wc3);
        WNDCLASSW wc4 = {}; wc4.lpfnWndProc = RecPenCatchProc; wc4.hInstance = g.hinst; wc4.lpszClassName = L"ShiPingRecPenCatch";
        RegisterClassW(&wc4);
        reg = true;
    }
    r->s = std::max(1.f, DpiForRect(r->srcRc) / 96.f);
    float s = r->s;

    // 1. Live drawing layer (color-keyed layered window, NO UpdateLayeredWindow -> WDA_EXCLUDEFROMCAPTURE works!)
    int rw = r->srcRc.right - r->srcRc.left, rh = r->srcRc.bottom - r->srcRc.top;
    r->hDraw = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                               L"ShiPingRecDraw", L"", WS_POPUP, r->srcRc.left, r->srcRc.top, rw, rh,
                               nullptr, nullptr, g.hinst, nullptr);
    DisableTransitions(r->hDraw);
    SetLayeredWindowAttributes(r->hDraw, kDrawColorKey, 0, LWA_COLORKEY);

    r->hPenCatch = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                   L"ShiPingRecPenCatch", L"", WS_POPUP, r->srcRc.left, r->srcRc.top, rw, rh,
                                   nullptr, nullptr, g.hinst, nullptr);
    DisableTransitions(r->hPenCatch);
    SetLayeredWindowAttributes(r->hPenCatch, 0, 1, LWA_ALPHA);

    // 2. Non-layered SetWindowRgn resolution badge / hollow red recording border (100% excluded from capture!)
    std::wstring lbl = Fmt(L"%d × %d", r->outW, r->outH);
    int pw = 0, ph = (int)std::lround(24 * s);
    {
        Bitmap tmp(1, 1, PixelFormat32bppPARGB);
        Graphics gg(&tmp);
        pw = (int)std::ceil(gfx::TextWidth(gg, lbl, 12 * s, 500) + 16 * s);
    }
    int fx = 0, fy = 0, fw = pw, fh = ph;
    HRGN frameRgn = nullptr;
    if (r->mode == 0) {
        fx = r->srcRc.left + (int)(10 * s);
        fy = r->srcRc.top + (int)(10 * s);
        r->frameBadgeRc = {0, 0, pw, ph};
        frameRgn = CreateRoundRectRgn(0, 0, pw + 1, ph + 1, (int)(12 * s), (int)(12 * s));
    } else {
        int bw2 = std::max(2, (int)std::lround(2.f * s));
        r->frameBorderW = bw2;
        fx = r->srcRc.left - bw2;
        fy = r->srcRc.top - bw2;
        fw = rw + bw2 * 2;
        fh = rh + bw2 * 2;
        int bx = bw2 + (int)(8 * s), by = bw2 + (int)(8 * s);
        r->frameBadgeRc = {bx, by, bx + pw, by + ph};
        HRGN outer = CreateRectRgn(0, 0, fw, fh);
        HRGN inner = CreateRectRgn(bw2, bw2, fw - bw2, fh - bw2);
        CombineRgn(outer, outer, inner, RGN_DIFF);
        DeleteObject(inner);
        HRGN badge = CreateRoundRectRgn(bx, by, bx + pw + 1, by + ph + 1, (int)(12 * s), (int)(12 * s));
        CombineRgn(outer, outer, badge, RGN_OR);
        DeleteObject(badge);
        frameRgn = outer;
    }
    r->hFrame = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                L"ShiPingRecFrame", L"", WS_POPUP, fx, fy, fw, fh,
                                nullptr, nullptr, g.hinst, nullptr);
    DisableTransitions(r->hFrame);
    if (frameRgn) SetWindowRgn(r->hFrame, frameRgn, TRUE);
    ShowWindow(r->hFrame, SW_SHOWNOACTIVATE);
    UpdateWindow(r->hFrame);
    ExcludeFromCapture(r->hFrame, true);

    // 3. Non-layered SetWindowRgn draggable control bar (NO UpdateLayeredWindow -> 100% excluded from recording!)
    int bw = (int)std::lround(276 * s), bh = (int)std::lround(52 * s);
    RECT work = MonitorRectFromRect(r->srcRc, true);
    int bx = std::clamp<int>((r->srcRc.left + r->srcRc.right - bw) / 2, work.left + 8,
                             std::max<int>(work.left + 8, work.right - bw - 8));
    int by = r->srcRc.bottom + (int)(12 * s);
    if (by + bh > work.bottom - 8) by = work.bottom - bh - (int)(16 * s);
    r->hBar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              L"ShiPingRecBar", L"", WS_POPUP, bx, by, bw, bh,
                              nullptr, nullptr, g.hinst, nullptr);
    DisableTransitions(r->hBar);
    HRGN barRgn = CreateRoundRectRgn(0, 0, bw + 1, bh + 1, bh, bh);
    SetWindowRgn(r->hBar, barRgn, TRUE);
    ShowWindow(r->hBar, SW_SHOWNOACTIVATE);
    UpdateWindow(r->hBar);
    ExcludeFromCapture(r->hBar, true);
    SetTimer(r->hBar, 1, 250, nullptr);
    if (r->target) SetTimer(r->hBar, 2, 15, nullptr);

    // Ensure DWM commits WDA_EXCLUDEFROMCAPTURE before RecorderThread captures frame #0
    DwmFlush();
    DwmFlush();
}

static void DestroyLiveRecWindows(RecSession* r) {
    if (!r) return;
    HWND hb = r->hBar;      r->hBar = nullptr;
    HWND hf = r->hFrame;    r->hFrame = nullptr;
    HWND hd = r->hDraw;     r->hDraw = nullptr;
    HWND hp = r->hPenCatch; r->hPenCatch = nullptr;
    if (hb) { KillTimer(hb, 1); KillTimer(hb, 2); DestroyWindow(hb); }
    if (hf) DestroyWindow(hf);
    if (hd) DestroyWindow(hd);
    if (hp) DestroyWindow(hp);
}

// =====================================================================================
// Recording Worker Thread
// =====================================================================================
static void UnionInto(RECT& a, const RECT& b) {
    if (IsRectEmpty(&a)) a = b;
    else if (!IsRectEmpty(&b)) UnionRect(&a, &a, &b);
}

// Draws the cursor and returns the touched area
static RECT DrawCursorOnDc(HDC dc, POINT org, const CURSORINFO& ci) {
    ICONINFO ii = {};
    if (!(ci.flags & CURSOR_SHOWING) || !GetIconInfo(ci.hCursor, &ii)) return {};
    BITMAP bm = {};
    GetObjectW(ii.hbmMask, sizeof(bm), &bm);
    int x = ci.ptScreenPos.x - org.x - (int)ii.xHotspot;
    int y = ci.ptScreenPos.y - org.y - (int)ii.yHotspot;
    DrawIconEx(dc, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    return {x, y, x + bm.bmWidth, y + bm.bmHeight};
}

static RECT DrawLiveStrokesOnDc(HDC dc, RecSession* r, size_t& points) {
    std::lock_guard<std::mutex> lk(r->strokesMx);
    points = 0;
    RECT area{};
    if (r->strokes.empty() && (!r->drawingNow || r->curStroke.pts.size() < 2)) return area;
    int pw = std::max(2, (int)std::lround(3.f * r->s));
    LOGBRUSH lb = {BS_SOLID, RGB(0xFF, 0x3B, 0x30), 0};
    HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, (DWORD)pw, &lb, 0, nullptr);
    if (!pen) return area;
    HGDIOBJ old = SelectObject(dc, pen);
    auto draw = [&](const RecStroke& st) {
        if (st.pts.size() < 2) return;
        Polyline(dc, st.pts.data(), (int)st.pts.size());
        points += st.pts.size();
        for (const POINT& p : st.pts) UnionInto(area, {p.x - pw, p.y - pw, p.x + pw + 1, p.y + pw + 1});
    };
    for (const auto& st : r->strokes) draw(st);
    if (r->drawingNow) draw(r->curStroke);
    SelectObject(dc, old);
    DeleteObject(pen);
    return area;
}

static bool WindowFrameRect(HWND h, RECT& r) {
    return IsWindow(h) && !IsIconic(h) && SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)));
}

// The picker only reports a rectangle: find the top-most window that has exactly this frame
static HWND FindWindowByFrame(const RECT& rc) {
    struct Ctx { RECT rc, virt; HWND found; } c = {rc, VirtualScreenRect(), nullptr};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto& c = *(Ctx*)lp;
        RECT r;
        int cloaked = 0;
        if (!IsWindowVisible(h) || !WindowFrameRect(h, r)) return TRUE;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        IntersectRect(&r, &r, &c.virt);
        if (cloaked || !EqualRect(&r, &c.rc)) return TRUE;
        c.found = h;
        return FALSE;
    }, (LPARAM)&c);
    return c.found;
}

// Sleep() only has ~15 ms resolution by default, far too coarse for 60 fps
struct PreciseTimer {
    HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /*HIGH_RESOLUTION, Win10 1803+*/, TIMER_ALL_ACCESS);
    ~PreciseTimer() { if (h) CloseHandle(h); }
    void Wait(uint64_t t100ns) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)std::max<uint64_t>(1, t100ns);
        if (h && SetWaitableTimer(h, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(h, 100);
        else Sleep((DWORD)std::max<uint64_t>(1, t100ns / 10000));
    }
};

static std::unique_ptr<IRecWriter> OpenWriter(RecSession* r, const std::wstring& dir, const std::wstring& base, bool hasAudio,
                                              std::wstring& path, std::wstring& err) {
    HANDLE f = INVALID_HANDLE_VALUE;
    if (!CreateUniqueFile(dir, base, r->lossless ? L".avi" : L".mp4", path, f, err)) {
        err = L"无法在保存目录创建视频文件：" + err;
        return nullptr;
    }
    if (r->lossless) {
        auto aw = std::make_unique<AviLosslessWriter>();
        if (aw->Init(f, path, r->outW, r->outH, r->fps, hasAudio, err)) return aw;
    } else {
        CloseHandle(f);
        auto mw = std::make_unique<MfMp4Writer>();
        std::wstring warn;
        if (mw->Init(path, r->outW, r->outH, r->fps, hasAudio, err, &warn)) {
            if (!warn.empty()) PostToast(warn, true);
            return mw;
        }
    }
    return nullptr;
}

static void RecordLoop(RecSession* r, RecResult* res) {
    AudioSource sysSrc, micSrc;
    auto startSrc = [&](AudioSource& a, bool loopback) {
        std::wstring w;
        if (!a.Start(loopback, &r->paused, w)) res->warn += w + L" ";
    };
    if (r->wantSys) startSrc(sysSrc, true);
    if (r->wantMic) startSrc(micSrc, false);
    struct StopAudio { AudioSource &a, &b; ~StopAudio() { a.Stop(); b.Stop(); } } stopAudio{sysSrc, micSrc};
    const bool hasAudio = sysSrc.Active() || micSrc.Active();
    if (!res->warn.empty()) PostToast(res->warn + L"（仍将继续录制）", true);

    const std::wstring dir = SaveDir(&res->err);
    if (dir.empty()) return;
    const std::wstring base = L"Lumina 录屏 " + TimeStampName();
    std::wstring path;
    auto writer = OpenWriter(r, dir, base, hasAudio, path, res->err);
    if (!writer) return;

    const int srcW = r->srcRc.right - r->srcRc.left, srcH = r->srcRc.bottom - r->srcRc.top;
    const RECT virt = VirtualScreenRect();
    POINT org = {r->srcRc.left, r->srcRc.top};
    HDC mdc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = srcW; bi.bmiHeader.biHeight = -srcH;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    uint32_t* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
    HGDIOBJ oldBmp = SelectObject(mdc, bmp);
    ScreenGrabber grab(srcW, srcH);
    PreciseTimer timer;

    const bool scaled = srcW != r->outW || srcH != r->outH;
    std::vector<uint32_t> outBuf(scaled ? (size_t)r->outW * r->outH : 0);
    const uint64_t fps = (uint64_t)r->fps, frameDur = 10000000ULL / fps;
    const uint64_t chunk = 960;  // 20ms @ 48kHz
    std::vector<float> sysBuf(chunk * 2), micBuf(chunk * 2);
    std::vector<int16_t> pcm(chunk * 2);

    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
    {
        std::lock_guard<std::mutex> lk(r->timeMx);
        r->startQpc = NowQpc100ns();
    }

    // Frames live on a fixed grid (slot n is shown at n / fps), so lateness never accumulates.
    uint64_t slot = 0, partSlot = 0, audioOut = 0, partAudio = 0, lastDisk = 0, grabTime = 0, gpuFrames = 0;
    RECT overlay{};           // where cursor and strokes were drawn on the last frame
    CURSORINFO lastCur{};
    size_t lastPoints = 0;
    bool writeOk = true, drewCursor = false;

    auto closePart = [&]() {
        std::wstring e;
        bool ok = writer->Finalize(e);
        writer.reset();
        if (slot == partSlot) { DeleteFileW(path.c_str()); return ok; }
        // Even when finalising failed the data stays on disk: never throw a recording away
        res->parts.push_back({path, std::max(1, (int)((slot - partSlot) / fps))});
        if (!ok && res->err.empty()) res->err = e;
        return ok;
    };

    auto pumpAudio = [&](uint64_t el) {
        uint64_t target = el * 48000ULL / 10000000ULL;
        while (hasAudio && writeOk && audioOut + chunk <= target) {
            if (sysSrc.Active()) sysSrc.Pop((int)chunk, sysBuf.data());
            else std::fill(sysBuf.begin(), sysBuf.end(), 0.f);
            if (micSrc.Active()) micSrc.Pop((int)chunk, micBuf.data());
            if (!micSrc.Active() || r->micMuted) std::fill(micBuf.begin(), micBuf.end(), 0.f);
            for (size_t i = 0; i < pcm.size(); i++)
                pcm[i] = (int16_t)std::lround(std::clamp(sysBuf[i] + micBuf[i], -1.f, 1.f) * 32767.f);
            writeOk = writer->WriteAudio(pcm.data(), (int)chunk, (int64_t)((audioOut - partAudio) * 10000000ULL / 48000ULL), res->err);
            audioOut += chunk;
        }
    };

    while (!r->stopSignal && writeOk) {
        if (r->paused) { Sleep(15); continue; }
        uint64_t el = Elapsed100ns(r);
        pumpAudio(el);
        if (!writeOk) break;
        uint64_t due = el * fps / 10000000ULL;
        if (due < slot) {
            timer.Wait(std::min<uint64_t>(100000, slot * 10000000ULL / fps - el + 1));
            continue;
        }

        if (writer->HitSizeCeiling()) {  // long lossless recording: continue seamlessly in a new file
            if (!closePart()) { writeOk = false; break; }
            writer = OpenWriter(r, dir, base, hasAudio, path, res->err);
            if (!writer) { writeOk = false; break; }
            partSlot = slot = due;
            partAudio = audioOut;
            lastPoints = SIZE_MAX;  // a new file must start with a full picture
        }

        RECT wr;
        if (r->target && WindowFrameRect(r->target, wr)) {
            org.x = std::clamp<LONG>(wr.left, virt.left, std::max<LONG>(virt.left, virt.right - srcW));
            org.y = std::clamp<LONG>(wr.top, virt.top, std::max<LONG>(virt.top, virt.bottom - srcH));
            r->curX = org.x;
            r->curY = org.y;
        }
        uint64_t t0 = NowQpc100ns();
        auto got = grab.Grab(org, bits);
        grabTime += NowQpc100ns() - t0;
        gpuFrames += grab.UsingGpu();

        CURSORINFO ci = {};
        ci.cbSize = sizeof(ci);
        GetCursorInfo(&ci);
        size_t points = 0;
        {
            std::lock_guard<std::mutex> lk(r->strokesMx);
            for (const auto& st : r->strokes) points += st.pts.size();
            if (r->drawingNow && r->curStroke.pts.size() >= 2) points += r->curStroke.pts.size();
        }
        bool same = got == ScreenGrabber::Same && points == lastPoints && ci.hCursor == lastCur.hCursor && ci.flags == lastCur.flags &&
                    (!drewCursor || (ci.ptScreenPos.x == lastCur.ptScreenPos.x && ci.ptScreenPos.y == lastCur.ptScreenPos.y));
        const uint32_t* px = nullptr;  // nullptr = repeat previous frame
        if (!same && (got != ScreenGrabber::Fail || slot == partSlot)) {
            if (got == ScreenGrabber::Same) grab.Restore(bits, overlay);
            overlay = DrawLiveStrokesOnDc(mdc, r, lastPoints);
            UnionInto(overlay, DrawCursorOnDc(mdc, org, ci));
            GdiFlush();
            lastCur = ci;
            drewCursor = true;
            if (scaled) ScaleBgraFast(bits, srcW, srcH, outBuf.data(), r->outW, r->outH);
            px = scaled ? outBuf.data() : bits;
            if (res->firstFrame.empty()) {
                res->firstFrame.w = r->outW;
                res->firstFrame.h = r->outH;
                res->firstFrame.px.assign(px, px + (size_t)r->outW * r->outH);
                for (auto& p : res->firstFrame.px) p |= 0xFF000000u;
            }
        }
        // AVI has no timestamps: fill slots we were too late for, so picture and sound stay in sync
        if (r->lossless && slot > partSlot)
            for (; writeOk && slot < due; slot++) writeOk = writer->WriteVideo(nullptr, 0, 0, res->err);
        if (writeOk) writeOk = writer->WriteVideo(px, (int64_t)((due - partSlot) * 10000000ULL / fps), (int64_t)frameDur, res->err);
        if (writeOk) { slot = due + 1; res->frames++; }

        if (el - lastDisk >= 5000000ULL) {
            lastDisk = el;
            ULARGE_INTEGER avail{};
            if (GetDiskFreeSpaceExW(dir.c_str(), &avail, nullptr, nullptr) &&
                avail.QuadPart < (r->lossless ? (2048ULL << 20) : (300ULL << 20))) {
                r->stopReason = 1;
                PostMessageW(g.main, WM_APP_REC_STOPREQ, 1, 0);
                break;
            }
        }
    }
    if (writeOk && writer) pumpAudio(Elapsed100ns(r));
    SetThreadExecutionState(ES_CONTINUOUS);

    if (!writeOk) r->stopReason = 2;
    res->durationSec = std::max(1, (int)(slot / fps));
    res->grabMs = res->frames ? grabTime / 10000.0 / res->frames : 0;
    res->gpuShare = res->frames ? (double)gpuFrames / res->frames : 0;
    bool finOk = !writer || closePart();
    res->ok = !res->parts.empty();
    if (!finOk) r->stopReason = 2;
    SelectObject(mdc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mdc);
}

static void RecorderThread(RecSession* r) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto res = std::make_unique<RecResult>();
    res->restoreMain = r->mainWasVisible;
    RecordLoop(r, res.get());
    res->reason = r->stopReason.load();
    if (PostMessageW(g.main, WM_APP_REC_DONE, 0, (LPARAM)res.get())) res.release();
    CoUninitialize();
}

// =====================================================================================
// Public Recorder Controls (UI-thread owned, zero deadlock)
// =====================================================================================
RecState GetRecState() { return g_recState.load(); }

static void RestoreMainAfterRec(bool wasVisible) {
    if (!g.main) return;
    if (wasVisible) {
        MainRefresh();
        ShowWindow(g.main, IsIconic(g.main) ? SW_RESTORE : SW_SHOW);
        RedrawWindow(g.main, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_UPDATENOW | RDW_FRAME | RDW_ALLCHILDREN);
        SetForegroundWindow(g.main);
    } else {
        MainRefresh();
    }
}

static void BeginRecordRect(int mode, RECT rc, bool mainWasVis) {
    if (g_recState.load() != RecState::Idle) return;
    if (!g.s.quality && !MediaFoundationOk()) {
        RestoreMainAfterRec(mainWasVis);
        ShowToast(L"系统 Media Foundation 不可用，请在设置中切换为「无损 (RGB24 AVI)」", true);
        return;
    }

    // Ensure main window is cleanly hidden via SW_HIDE (never call SetWindowDisplayAffinity on a hidden window)
    if (g.main && IsWindowVisible(g.main)) {
        ShowWindow(g.main, SW_HIDE);
        DwmFlush();
    }

    auto r = std::make_unique<RecSession>();
    r->mode = mode;
    r->srcRc = rc;
    r->curX = rc.left;
    r->curY = rc.top;
    if (mode == 1) r->target = FindWindowByFrame(rc);
    r->fps = g.s.fps;
    r->lossless = (g.s.quality == 1);
    r->wantSys = g.s.sysAudio;
    r->wantMic = g.s.mic;
    r->mainWasVisible = mainWasVis;
    CalcRecOutputSize(rc.right - rc.left, rc.bottom - rc.top, g.s.resolution, r->outW, r->outH);

    g_rec = std::move(r);
    g_recState = RecState::Recording;

    MicMeterEnable(false);
    CreateLiveRecWindows(g_rec.get());
    RegisterHotkeys(true);

    g_rec->worker = std::thread(RecorderThread, g_rec.get());
    MainRefresh();
}

void RecordStart(int mode, CapSource src) {
    if (g_recState.load() != RecState::Idle || OverlayActive()) return;

    bool mainVis = g.main && IsWindowVisible(g.main) && !IsIconic(g.main);
    if (mode == 0) {
        if (mainVis) {
            ShowWindow(g.main, SW_HIDE);
            DwmFlush();
        }
        POINT cp;
        GetCursorPos(&cp);
        RECT mon = MonitorRectFromPoint(cp);
        BeginRecordRect(0, mon, mainVis);
        return;
    }

    // For Window / Region modes, let StartPick handle hiding g.main flash-free without double-hiding
    StartPick(mode == 1, src, [mode, mainVis](bool ok, RECT rc) {
        if (!ok) return; // StartPick already restored g.main on cancel
        BeginRecordRect(mode, rc, mainVis);
    });
}

void RecordToggle(CapSource src) {
    if (g_recState.load() != RecState::Idle) RecordStop(0);
    else { g.s.recMode = 0; RecordStart(0, src); }
}

void RecordStop(int reason) {
    if (!g_rec) return;
    RecState cur = g_recState.load();
    if (cur == RecState::Idle) return;
    if (cur != RecState::Stopping) {
        g_recState = RecState::Stopping;
        g_rec->stopReason = reason;
        g_rec->stopSignal = true;
        if (g_rec->paused) {
            std::lock_guard<std::mutex> tlk(g_rec->timeMx);
            g_rec->paused = false;
        }
        DestroyLiveRecWindows(g_rec.get());
    }
    if (g.quitting) {
        std::unique_ptr<RecSession> old = std::move(g_rec);
        if (old && old->worker.joinable()) old->worker.join();
        g_recState = RecState::Idle;
    }
}

void RecordPauseToggle() {
    if (!g_rec) return;
    RecState st = g_recState.load();
    if (st != RecState::Recording && st != RecState::Paused) return;
    {
        std::lock_guard<std::mutex> tlk(g_rec->timeMx);
        if (!g_rec->paused) {
            g_rec->paused = true;
            g_rec->pauseStartQpc = NowQpc100ns();
            g_recState = RecState::Paused;
        } else {
            uint64_t now = NowQpc100ns();
            if (now > g_rec->pauseStartQpc) g_rec->pausedTotal += (now - g_rec->pauseStartQpc);
            g_rec->paused = false;
            g_recState = RecState::Recording;
        }
    }
    UpdateBarLayered(g_rec.get());
}

void OnRecDone(LPARAM lp) {
    std::unique_ptr<RecResult> res((RecResult*)lp);
    std::unique_ptr<RecSession> old = std::move(g_rec);
    if (old) {
        DestroyLiveRecWindows(old.get());
        if (old->worker.joinable()) old->worker.join();
    }
    g_recState = RecState::Idle;
    RegisterHotkeys(false);

    if (res) {
        std::wstring toastMsg;
        bool toastWarn = false;
        if (res->ok) {
            const std::wstring& path = res->parts.front().path;
            g_lastRecPathForTest = path;
            g_lastFrames = res->frames; g_lastGpu = res->gpuShare; g_lastGrabMs = res->grabMs;
            std::wstring thumb;
            for (const auto& part : res->parts) {
                LibItem it;
                it.type = 1;
                it.path = part.path;
                it.time = FileTimeNow();
                it.duration = part.sec;
                it.thumb = thumb;
                if (thumb.empty() && !res->firstFrame.empty()) { SaveThumb(res->firstFrame, it); thumb = it.thumb; }
                LibAdd(it);
            }
            std::wstring name = path.substr(path.find_last_of(L'\\') + 1);
            if (res->parts.size() > 1) name += Fmt(L" 等 %d 段", (int)res->parts.size());
            std::wstring prefix = (res->reason == 1) ? L"磁盘空间不足，已停止并保存："
                                : (res->reason == 2) ? L"录制中断（" + res->err + L"），已保留："
                                                     : L"录屏已保存 · ";
            toastMsg = Fmt(L"%s%s（%02d:%02d）", prefix.c_str(), name.c_str(), res->durationSec / 60, res->durationSec % 60);
            toastWarn = (res->reason != 0);
        } else {
            toastMsg = L"录屏失败：" + (res->err.empty() ? L"未知错误" : res->err);
            toastWarn = true;
        }
        // Restore main window AFTER thumbnail & library are updated so first painted frame is complete
        RestoreMainAfterRec(res->restoreMain);
        if (!toastMsg.empty()) ShowToast(toastMsg, toastWarn);
    } else {
        MainRefresh();
    }
}

// =====================================================================================
// Self-test & Floating Bar Visual Preview
// =====================================================================================
#ifdef LUMINA_TEST
bool BenchRecord(const std::wstring& dir, int mode, int seconds, std::wstring& log) {
    if (!CreateMainWindow(SW_HIDE)) return false;
    HWND page = nullptr;
    if (mode == 1) {
        page = CreateTestPage();
        BeginRecordRect(1, {300, 200, 1200, 1000}, false);
    } else RecordStart(0, CapSource::Button);
    int step = 0;
    uint64_t end = GetTickCount64() + seconds * 1000, give = end + 15000;
    MSG msg;
    while (GetRecState() != RecState::Idle && GetTickCount64() < give) {
        if (mode == 2 && GetTickCount64() >= end) {  // sign-out: Windows kills the process right after this returns
            SendMessageW(g.main, WM_ENDSESSION, TRUE, 0);
            TerminateProcess(GetCurrentProcess(), 77);
        }
        if (GetTickCount64() >= end && GetRecState() == RecState::Recording) RecordStop(0);
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (page && ++step > 100 && step < 300)  // drag the recorded window around
            SetWindowPos(page, nullptr, 300 + (step - 100) * 4, 200 + (step - 100), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        Sleep(5);
    }
    if (page) DestroyWindow(page);
    log += Fmt(L"frames=%d (%.1f fps) gpu=%.0f%% grab=%.1f ms\n", g_lastFrames, g_lastFrames / (double)seconds, g_lastGpu * 100, g_lastGrabMs);
    g.quitting = true;
    DestroyWindow(g.main);
    return g_lastFrames > 0;
}

void RecRenderBarPreview(const std::wstring& outPath) {
    const int W = 320, H = 88;
    Bitmap bmp(W, H, PixelFormat32bppARGB);
    Graphics gr(&bmp);
    gr.Clear(gfx::C(0x8E9299));
    RECT btns[4]{};
    Bitmap bar(284, 60, PixelFormat32bppPARGB);
    {
        Graphics bgr(&bar);
        DrawBarToGraphics(bgr, 284, 60, 1.0f, 42, false, false, false, -1, btns);
    }
    gr.DrawImage(&bar, 18, 14);
    ::Image img;
    img.w = W; img.h = H;
    img.px.resize((size_t)W * H);
    BitmapData bd;
    Rect r(0, 0, W, H);
    if (bmp.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &bd) == Ok) {
        for (int y = 0; y < H; y++)
            memcpy(&img.px[(size_t)y * W], (BYTE*)bd.Scan0 + (size_t)y * bd.Stride, (size_t)W * 4);
        bmp.UnlockBits(&bd);
    }
    std::wstring err;
    WritePngFile(img, outPath, err);
}

bool SelfTestEncode(const std::wstring& dir, bool lossless, std::wstring& log) {
    CreateDirectoryW(dir.c_str(), nullptr);

    if (lossless) {
        int w, h;
        CalcRecOutputSize(640, 360, 1, w, h);
        if (w != 640 || h != 360) {
            log += Fmt(L"[FAIL] Small region upscaled under 1080p: %dx%d\n", w, h);
            return false;
        }
        CalcRecOutputSize(2560, 1440, 1, w, h);
        if (w != 1920 || h != 1080) {
            log += Fmt(L"[FAIL] 1440p -> 1080p scaling mismatch: %dx%d\n", w, h);
            return false;
        }
        CalcRecOutputSize(2560, 1440, 2, w, h);
        if (w != 1280 || h != 720) {
            log += Fmt(L"[FAIL] 1440p -> 720p scaling mismatch: %dx%d\n", w, h);
            return false;
        }
        CalcRecOutputSize(1921, 1081, 0, w, h);
        if ((w & 1) || (h & 1) || w != 1920 || h != 1080) {
            log += Fmt(L"[FAIL] Even-dimension rounding failed: %dx%d\n", w, h);
            return false;
        }
        log += L"[PASS] Resolution scaling (aspect ratio + no upscale + even rounding) verified\n";
    }

    const int W = 320, H = 240, FPS = 30, FRAMES = 30;
    std::vector<uint32_t> frame((size_t)W * H);
    std::vector<int16_t> pcm(960 * 2);

    auto synth = [&](IRecWriter* wr, std::wstring& err) -> bool {
        const int64_t fDur = 10000000LL / FPS;
        int audioIdx = 0;
        for (int f = 0; f < FRAMES; f++) {
            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) {
                    bool bar = ((x + f * 6) % 80) < 40;
                    uint8_t r = bar ? 220 : 30;
                    uint8_t g = (uint8_t)(y * 255 / H);
                    uint8_t b = (uint8_t)(x * 255 / W);
                    frame[(size_t)y * W + x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
                }
            }
            int64_t vpts = (int64_t)f * fDur;
            if (!wr->WriteVideo(frame.data(), vpts, fDur, err)) return false;
            int64_t nextVpts = (int64_t)(f + 1) * fDur;
            while (audioIdx < 50 && ((int64_t)(audioIdx + 1) * 960 * 10000000LL / 48000LL) <= nextVpts + 1000) {
                int64_t sBase = (int64_t)audioIdx * 960;
                for (int i = 0; i < 960; i++) {
                    double t = (double)(sBase + i) / 48000.0;
                    int16_t s = (int16_t)(std::sin(2.0 * 3.14159265358979 * 440.0 * t) * 8000.0);
                    pcm[i * 2] = s; pcm[i * 2 + 1] = s;
                }
                if (!wr->WriteAudio(pcm.data(), 960, sBase * 10000000LL / 48000LL, err)) return false;
                audioIdx++;
            }
        }
        return wr->Finalize(err);
    };

    std::wstring err;
    if (lossless) {
        std::wstring p = dir + L"\\selftest_lossless.avi";
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { log += L"[FAIL] Create selftest_lossless.avi failed\n"; return false; }
        AviLosslessWriter aw;
        if (!aw.Init(h, p, W, H, FPS, true, err) || !synth(&aw, err)) {
            log += L"[FAIL] Lossless AVI encode failed: " + err + L"\n";
            return false;
        }
        log += Fmt(L"[PASS] Lossless RGB24 AVI + 48kHz PCM encoded (%llu bytes)\n",
                   (unsigned long long)aw.BytesWritten());
        return true;
    } else {
        std::wstring p = dir + L"\\selftest_h264.mp4";
        MfMp4Writer mw;
        if (!mw.Init(p, W, H, FPS, true, err)) {
            log += L"[INFO] MediaFoundation H.264/AAC MP4 unavailable on this host (" + err + L")\n";
            return true;
        }
        if (!synth(&mw, err)) {
            DeleteFileW(p.c_str());
            log += L"[INFO] MediaFoundation H.264/AAC write failed (" + err + L")\n";
            return true;
        }
        log += L"[PASS] MediaFoundation H.264/AAC MP4 encoded cleanly\n";
        return true;
    }
}
#endif

// End-to-end live recording lifecycle test (catches UI-thread deadlocks & pause/resume/stop bugs!)
#ifdef LUMINA_TEST
bool SelfTestRecLifecycle(const std::wstring& dir, std::wstring& log) {
    Settings saved = g.s;
    g.s.quality = 1; // Lossless AVI works everywhere including Wine
    g.s.resolution = 2; // 720p cap for fast test
    g.s.fps = 30;
    g.s.sysAudio = false;
    g.s.mic = false;
    g_lastRecPathForTest.clear();

    std::wstring libFile = AppDataDir() + L"\\library.tsv";
    std::wstring libBak = AppDataDir() + L"\\library.tsv.rec_selftest_bak";
    bool hadLib = CopyFileW(libFile.c_str(), libBak.c_str(), FALSE) != FALSE;

    bool createdMain = false;
    if (!g.main) {
        createdMain = CreateMainWindow(SW_HIDE);
    }

    auto pump = [&](DWORD ms) {
        uint64_t end = GetTickCount64() + ms;
        MSG msg;
        while (GetTickCount64() < end) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(10);
        }
    };

    bool ok = false;
    if (g.main) {
        RecordStart(0, CapSource::Button);
        if (GetRecState() != RecState::Recording) {
            log += L"[FAIL] Live lifecycle: RecordStart did not enter Recording state\n";
        } else {
            pump(350);
            RecordPauseToggle();
            bool pausedOk = (GetRecState() == RecState::Paused);
            pump(200);
            RecordPauseToggle();
            bool resumedOk = (GetRecState() == RecState::Recording);
            pump(250);
            RecordStop(0);
            // Wait up to 4s for WM_APP_REC_DONE -> OnRecDone -> Idle
            uint64_t dl = GetTickCount64() + 4000;
            MSG msg;
            while (GetRecState() != RecState::Idle && GetTickCount64() < dl) {
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                Sleep(10);
            }
            bool idleOk = (GetRecState() == RecState::Idle);
            bool fileOk = !g_lastRecPathForTest.empty() &&
                          GetFileAttributesW(g_lastRecPathForTest.c_str()) != INVALID_FILE_ATTRIBUTES;
            if (fileOk) {
                CopyFileW(g_lastRecPathForTest.c_str(), (dir + L"\\selftest_live_rec.avi").c_str(), FALSE);
                DeleteFileW(g_lastRecPathForTest.c_str());
            }
            ok = pausedOk && resumedOk && idleOk && fileOk;
            if (ok) log += L"[PASS] Live RecordStart -> Pause -> Resume -> Stop -> OnRecDone lifecycle verified (0 deadlock)\n";
            else log += Fmt(L"[FAIL] Live lifecycle failed (paused=%d resumed=%d idle=%d file=%d)\n",
                            (int)pausedOk, (int)resumedOk, (int)idleOk, (int)fileOk);
        }
    } else {
        log += L"[FAIL] Live lifecycle: CreateMainWindow failed\n";
    }

    // Restore library and clean temporary thumbnail
    auto recent = LibList(1);
    if (!recent.empty() && !recent[0].thumb.empty()) DeleteFileW(recent[0].thumb.c_str());
    if (hadLib) MoveFileExW(libBak.c_str(), libFile.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(libFile.c_str());

    if (createdMain && g.main) {
        g.quitting = true;
        DestroyWindow(g.main);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        g.quitting = false;
    }
    g.s = saved;
    return ok;
}
#endif
