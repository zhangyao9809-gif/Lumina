// Lumina — scrolling long screenshot: the user scrolls, frames are stitched by row matching
#include "app.h"
using namespace Gdiplus;

// =====================================================================================
// Stitcher: finds the vertical shift between frames by voting on hashes of row segments.
// Segments that did not change (fixed headers, sidebars) never vote, so they cannot mislead.
// =====================================================================================
static constexpr int kStrips = 8;
static constexpr size_t kMaxPixels = 90000000;  // ~360 MB

static void HashRows(const ::Image& f, std::vector<uint64_t>& sig) {
    int usable = f.w - std::min(f.w / 12, 28);  // ignore the scrollbar
    sig.assign((size_t)f.h * kStrips, 0);
    for (int y = 0; y < f.h; y++) {
        const uint32_t* row = &f.px[(size_t)y * f.w];
        for (int k = 0; k < kStrips; k++) {
            int a = usable * k / kStrips, b = usable * (k + 1) / kStrips;
            uint64_t v = 1469598103934665603ULL;
            bool flat = true;
            for (int x = a; x < b; x++) {
                v = (v ^ row[x]) * 1099511628211ULL;
                flat = flat && row[x] == row[a];
            }
            sig[(size_t)y * kStrips + k] = flat ? (uint64_t)(row[a] & 0xFFFFFF) : (v | (1ULL << 63));  // top bit = has detail
        }
    }
}

Stitcher::Result Stitcher::Feed(const ::Image& f) {
    if (f.empty()) return Lost;
    std::vector<uint64_t> cur;
    HashRows(f, cur);
    if (last_.empty()) {
        last_ = f; sig_ = std::move(cur);
        px_ = f.px; rows_ = f.h;
        return Still;
    }
    if (f.w != last_.w || f.h != last_.h) return Lost;
    if (cur == sig_) return Still;
    const int h = f.h;

    std::vector<int> votes((size_t)h * 2 + 1, 0);
    std::vector<uint8_t> useful(cur.size(), 0);
    int detail = 0;
    std::vector<std::pair<uint64_t, int>> idx;
    for (int k = 0; k < kStrips; k++) {
        idx.clear();
        for (int y = 0; y < h; y++) {
            uint64_t s = sig_[(size_t)y * kStrips + k];
            if (s >> 63) idx.push_back({s, y});
        }
        std::sort(idx.begin(), idx.end());
        for (int y = 0; y < h; y++) {
            uint64_t s = cur[(size_t)y * kStrips + k];
            if (!(s >> 63) || s == sig_[(size_t)y * kStrips + k]) continue;
            detail++;
            auto lo = std::lower_bound(idx.begin(), idx.end(), std::make_pair(s, -1));
            auto hi = lo;
            while (hi != idx.end() && hi->first == s && hi - lo <= 6) ++hi;
            if (hi - lo > 6) continue;  // repeating pattern: not informative
            useful[(size_t)y * kStrips + k] = 1;
            for (; lo != hi; ++lo) votes[lo->second - y + h]++;
        }
    }
    if (!detail) { last_ = f; sig_ = std::move(cur); return Still; }
    int best = (int)(std::max_element(votes.begin(), votes.end()) - votes.begin());
    int dy = best - h;
    // Of the changed segments that could possibly reappear at this shift, at least 40 % must do so
    int possible = 0;
    for (int y = std::max(0, -dy); y < h - std::max(0, dy); y++)
        for (int k = 0; k < kStrips; k++) possible += useful[(size_t)y * kStrips + k];
    if (votes[best] < 8 || votes[best] * 5 < possible * 2) {
        // In-place change (hover, animation, caret) without scrolling
        int same = 0;
        for (size_t i = 0; i < cur.size(); i++) same += cur[i] == sig_[i];
        if ((size_t)same * 10 > cur.size() * 9) { last_ = f; sig_ = std::move(cur); return Still; }
        return Lost;  // keep the previous frame so scrolling back can re-align
    }

    if (foot_ < 0) {  // first real scroll: rows frozen at the bottom are a fixed footer
        foot_ = 0;
        while (foot_ < h / 3) {
            size_t r = (size_t)(h - 1 - foot_) * kStrips;
            if (!std::equal(cur.begin() + r, cur.begin() + r + kStrips, sig_.begin() + r)) break;
            foot_++;
        }
        rows_ = h - foot_;
        px_.resize((size_t)rows_ * f.w);
    }
    pos_ += dy;
    int add = std::min(pos_ + h - foot_ - rows_, h - foot_);
    last_ = f; sig_ = std::move(cur);
    if (add <= 0) return Moved;
    if (px_.size() + (size_t)add * f.w > kMaxPixels) return Full;
    auto from = f.px.begin() + (size_t)(h - foot_ - add) * f.w;
    px_.insert(px_.end(), from, from + (size_t)add * f.w);
    rows_ += add;
    return Moved;
}

::Image Stitcher::Finish() {
    ::Image out;
    out.w = last_.w;
    if (foot_ > 0) px_.insert(px_.end(), last_.px.end() - (size_t)foot_ * last_.w, last_.px.end());
    out.h = out.w ? (int)(px_.size() / out.w) : 0;
    out.px = std::move(px_);
    return out;
}

// =====================================================================================
// Session UI: hollow frame around the region + floating control bar
// =====================================================================================
struct ScrollSess {
    std::unique_ptr<ScreenGrabber> grab;
    RECT rc{};
    float s = 1.f;
    bool mainVis = false;
    HWND frame = nullptr, bar = nullptr;
    Stitcher st;
    Stitcher::Result state = Stitcher::Still;
    int hover = -1, press = -1;
    RECT btn[3]{};  // cancel, save, done
};
static std::unique_ptr<ScrollSess> g_ss;
static constexpr int kEscHotkey = 190;

bool ScrollShotActive() { return g_ss != nullptr; }

static void End(int action) {  // -1 cancel, 1 copy, 2 save
    if (!g_ss) return;
    auto ss = std::move(g_ss);
    KillTimer(ss->bar, 1);
    UnregisterHotKey(ss->bar, kEscHotkey);
    DestroyWindow(ss->bar);
    DestroyWindow(ss->frame);
    g.captureActive = false;
    if (action > 0) {
        ::Image img = ss->st.Finish();
        if (ss->mainVis) ShowMainWindow();
        OutputImage(img, action, ss->rc);
    } else if (ss->mainVis) {
        ShowMainWindow();
    }
}

static void PaintBar(ScrollSess* ss, Graphics& gr, int W, int H) {
    float s = ss->s;
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    gr.SetTextRenderingHint(gfx::TextHint(s));
    gr.Clear(Color(255, 29, 29, 31));
    GraphicsPath bp;
    gfx::RoundRectPath(bp, RectF(0.75f, 0.75f, W - 1.5f, H - 1.5f), (H - 1.5f) / 2.f);
    Pen edge(Color(48, 255, 255, 255), 1.2f);
    gr.DrawPath(&edge, &bp);
    bool bad = ss->state == Stitcher::Lost;
    std::wstring t = bad ? L"没跟上，请往回滚一点"
                   : ss->state == Stitcher::Full ? L"已达长度上限，请点完成"
                   : ss->st.Scrolled() ? Fmt(L"已拼接 %d px", ss->st.Height())
                                       : L"请向下滚动页面";
    gfx::Text(gr, t, 22 * s, (H - 14 * s * 1.32f) / 2, 14 * s, 600, bad ? Color(255, 255, 159, 10) : Color(255, 255, 255, 255));
    const wchar_t* names[3] = {L"取消", L"保存", L"完成"};
    float bw = 60 * s, bh = 34 * s, x = W - 9 * s - bw * 3 - 6 * s * 2;
    for (int i = 0; i < 3; i++, x += bw + 6 * s) {
        RectF r(x, (H - bh) / 2, bw, bh);
        ss->btn[i] = {(LONG)r.X, (LONG)r.Y, (LONG)(r.X + bw), (LONG)(r.Y + bh)};
        bool hov = ss->hover == i;
        gfx::FillRound(gr, r, bh / 2, i == 2 ? gfx::C(hov ? 0x2B8CF0 : 0x0071E3) : Color(hov ? 56 : 28, 255, 255, 255));
        gfx::Text(gr, names[i], x + bw / 2, (H - 13 * s * 1.32f) / 2, 13 * s, i == 2 ? 600 : 500, Color(255, 255, 255, 255), 1);
    }
}

static LRESULT CALLBACK ScrollProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    ScrollSess* ss = g_ss.get();
    if (!ss) return DefWindowProcW(h, m, w, l);
    if (m == WM_ERASEBKGND) return 1;
    if (h == ss->frame) {
        if (m == WM_NCHITTEST) return HTTRANSPARENT;
        if (m == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            HBRUSH b = CreateSolidBrush(RGB(0, 113, 227));
            FillRect(dc, &ps.rcPaint, b);
            DeleteObject(b);
            EndPaint(h, &ps);
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
    if (h != ss->bar) return DefWindowProcW(h, m, w, l);
    auto hit = [&]() {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        for (int i = 0; i < 3; i++) if (PtInRect(&ss->btn[i], p)) return i;
        return -1;
    };
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        Bitmap buf(rc.right, rc.bottom, PixelFormat32bppRGB);
        { Graphics gr(&buf); PaintBar(ss, gr, rc.right, rc.bottom); }
        Graphics(dc).DrawImage(&buf, 0, 0, rc.right, rc.bottom);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER: {
        if (ss->state == Stitcher::Full) return 0;
        ::Image f;
        f.w = ss->rc.right - ss->rc.left;
        f.h = ss->rc.bottom - ss->rc.top;
        f.px.resize((size_t)f.w * f.h);
        if (!ss->grab) ss->grab = std::make_unique<ScreenGrabber>(f.w, f.h);
        if (ss->grab->Grab({ss->rc.left, ss->rc.top}, f.px.data()) != ScreenGrabber::New) return 0;
        for (auto& p : f.px) p |= 0xFF000000u;
        int before = ss->st.Height();
        auto r = ss->st.Feed(f);
        if (r == Stitcher::Still && ss->state != Stitcher::Lost) return 0;
        bool repaint = r != ss->state || before != ss->st.Height();
        ss->state = r;
        if (repaint) InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_HOTKEY: End(-1); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, ss->hover >= 0 ? IDC_HAND : IDC_ARROW)); return TRUE;
    case WM_MOUSEMOVE: {
        int i = hit();
        if (i != ss->hover) {
            ss->hover = i;
            InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
        }
        return 0;
    }
    case WM_MOUSELEAVE: ss->hover = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: ss->press = hit(); return 0;
    case WM_LBUTTONUP: {
        int i = hit();
        if (i >= 0 && i == ss->press) End(i == 0 ? -1 : i == 1 ? 2 : 1);
        else ss->press = -1;
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static void Begin(RECT rc, bool mainVis) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = ScrollProc;
        wc.hInstance = g.hinst;
        wc.lpszClassName = L"LuminaScroll";
        RegisterClassW(&wc);
        reg = true;
    }
    g.captureActive = true;
    g_ss = std::make_unique<ScrollSess>();
    ScrollSess* ss = g_ss.get();
    ss->rc = rc;
    ss->mainVis = mainVis;
    float s = ss->s = std::max(1.f, DpiForRect(rc) / 96.f);
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    int b = std::max(2, (int)std::lround(2 * s)), w = rc.right - rc.left, h = rc.bottom - rc.top;
    ss->frame = CreateWindowExW(ex | WS_EX_TRANSPARENT, L"LuminaScroll", L"", WS_POPUP, rc.left - b, rc.top - b, w + b * 2, h + b * 2,
                                nullptr, nullptr, g.hinst, nullptr);
    HRGN rgn = CreateRectRgn(0, 0, w + b * 2, h + b * 2), in = CreateRectRgn(b, b, w + b, h + b);
    CombineRgn(rgn, rgn, in, RGN_DIFF);
    DeleteObject(in);
    SetWindowRgn(ss->frame, rgn, FALSE);

    int bw = (int)(410 * s), bh = (int)(52 * s);
    RECT work = MonitorRectFromRect(rc, true);
    int x = std::clamp<int>((rc.left + rc.right - bw) / 2, work.left + 8, std::max<int>(work.left + 8, work.right - bw - 8));
    int y = rc.bottom + (int)(12 * s);
    if (y + bh > work.bottom - 8) y = rc.top - bh - (int)(12 * s);
    if (y < work.top + 8) y = work.bottom - bh - (int)(16 * s);
    ss->bar = CreateWindowExW(ex, L"LuminaScroll", L"Lumina 长截图", WS_POPUP, x, y, bw, bh, nullptr, nullptr, g.hinst, nullptr);
    SetWindowRgn(ss->bar, CreateRoundRectRgn(0, 0, bw + 1, bh + 1, bh, bh), FALSE);
    for (HWND hw : {ss->frame, ss->bar}) {
        DisableTransitions(hw);
        ShowWindow(hw, SW_SHOWNOACTIVATE);
        UpdateWindow(hw);
        ExcludeFromCapture(hw, true);
    }
    RegisterHotKey(ss->bar, kEscHotkey, 0, VK_ESCAPE);
    DwmFlush();
    DwmFlush();
    SetTimer(ss->bar, 1, 50, nullptr);
}

// Toggle: the same hotkey starts picking a region and later finishes the stitch
void ScrollShotToggle(CapSource src) {
    if (g_ss) { End(1); return; }
    if (GetRecState() != RecState::Idle) { ShowToast(L"录屏时不能使用长截图", true); return; }
    bool vis = g.main && IsWindowVisible(g.main) && !IsIconic(g.main);
    StartPick(false, src, [vis](bool ok, RECT rc) { if (ok) Begin(rc, vis); }, L"开始滚动");
}

#ifdef LUMINA_TEST
void ScrollRenderBarPreview(const std::wstring& outPath) {
    ScrollSess ss;
    Bitmap buf(410, 52, PixelFormat32bppARGB);
    { Graphics gr(&buf); PaintBar(&ss, gr, 410, 52); }
    ::Image img;
    img.w = 410; img.h = 52;
    img.px.resize(410 * 52);
    for (int y = 0; y < 52; y++) for (int x = 0; x < 410; x++) { Color c; buf.GetPixel(x, y, &c); img.px[y * 410 + x] = c.GetValue(); }
    std::wstring err;
    WritePngFile(img, outPath, err);
}

// A real window with a fixed header and a scrollable page, to exercise live capture
static int g_pageTop = 0;
static LRESULT CALLBACK TestPageProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return 1;
    if (m != WM_PAINT) return DefWindowProcW(h, m, w, l);
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    ::Image im;
    im.w = rc.right; im.h = rc.bottom;
    im.px.resize((size_t)im.w * im.h);
    for (int y = 0; y < im.h; y++) for (int x = 0; x < im.w; x++) {
        int py = y - 60 + g_pageTop;
        uint32_t c = 0xFFFFFFFF;
        if (y < 60) c = 0xFF224488;
        else if ((py / 24) % 3 != 2) {
            uint32_t v = (uint32_t)(x / 6) * 73856093u ^ (uint32_t)(py / 3) * 19349663u;
            v = (v ^ (v >> 15)) * 2246822519u;
            if (!((v >> 16) & 3)) c = 0xFF202020;
        }
        im.px[(size_t)y * im.w + x] = c;
    }
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), im.w, -im.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    SetDIBitsToDevice(dc, 0, 0, im.w, im.h, 0, 0, 0, im.h, im.px.data(), &bi, DIB_RGB_COLORS);
    EndPaint(h, &ps);
    return 0;
}

HWND CreateTestPage() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = TestPageProc;
    wc.hInstance = g.hinst;
    wc.lpszClassName = L"LuminaTestPage";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"LuminaTestPage", L"Lumina test", WS_POPUP, 300, 200, 900, 800, nullptr,
                             nullptr, g.hinst, nullptr);
    DisableTransitions(h);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    UpdateWindow(h);
    return h;
}

bool BenchScroll(std::wstring& log) {
    if (!CreateMainWindow(SW_HIDE)) return false;
    HWND page = CreateTestPage();
    auto pump = [](int ms) {
        MSG msg;
        for (uint64_t end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(2))
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    };
    pump(300);
    Begin({300, 200, 1200, 1000}, false);
    pump(400);
    for (int notch = 0; notch < 20; notch++) {  // wheel notches with an eased animation, like browsers do
        int from = g_pageTop;
        for (int f = 1; f <= 8; f++) {
            g_pageTop = from + 150 * f * (16 - f) / 64;
            InvalidateRect(page, nullptr, FALSE);
            pump(16);
        }
        pump(60);
    }
    pump(400);
    bool ok = g_ss && g_ss->state != Stitcher::Lost;
    log += Fmt(L"scrolled=%d stitched=%d expected=%d\n", g_pageTop, g_ss ? g_ss->st.Height() : 0, 800 + g_pageTop);
    End(2);
    pump(200);
    DestroyWindow(page);
    g.quitting = true;
    DestroyWindow(g.main);
    return ok;
}

// Synthetic page with a fixed header, sidebar and footer, scrolled by uneven steps (incl. up and a lost jump)
bool SelfTestStitch(std::wstring& log) {
    const int W = 640, H = 480, PAGE = 3000, HEAD = 40, FOOT = 30, SIDE = 160;
    auto page = [](int x, int y) -> uint32_t {
        if ((y / 24) % 3 == 2) return 0xFFFFFFFF;  // blank lines between "paragraphs"
        uint32_t v = ((uint32_t)(x / 5) * 73856093u) ^ ((uint32_t)(y / 2) * 19349663u);
        v = (v ^ (v >> 15)) * 2246822519u;
        v = (v ^ (v >> 13)) * 3266489917u;
        return ((v >> 16) & 3) ? 0xFFFFFFFF : 0xFF202020;
    };
    auto shot = [&](int top) {
        ::Image f; f.w = W; f.h = H; f.px.resize(W * H);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            uint32_t c;
            if (y < HEAD) c = ((x / 7 + y / 3) & 1) ? 0xFF3366CC : 0xFF224488;
            else if (y >= H - FOOT) c = ((x / 9 + y / 4) & 1) ? 0xFFCC6633 : 0xFF884422;
            else if (x < SIDE) c = ((x / 4 * 7 + y / 6 * 3) % 5) ? 0xFFEEEEEE : 0xFF555555;
            else c = page(x, y - HEAD + top);
            f.px[y * W + x] = c;
        }
        return f;
    };
    Stitcher st;
    int top = 0;
    st.Feed(shot(0));
    for (int step : {37, 120, 1, 250, -90, 60, 200, 333, 0, 71, 300}) {
        top += step;
        auto r = st.Feed(shot(top));
        if (r == Stitcher::Lost) { log += Fmt(L"[FAIL] Stitch lost at step %d\n", step); return false; }
    }
    if (st.Feed(shot(top + 1400)) != Stitcher::Lost) { log += L"[FAIL] Stitch accepted a jump without overlap\n"; return false; }
    top += 150;
    st.Feed(shot(top));
    ::Image out = st.Finish();
    int expect = H + top;
    bool ok = out.w == W && out.h == expect && top < PAGE;
    for (int y = HEAD; ok && y < out.h - FOOT; y++)
        for (int x = SIDE; x < W; x++)
            if (out.px[(size_t)y * W + x] != page(x, y - HEAD)) { ok = false; log += Fmt(L"[FAIL] Stitch pixel mismatch at row %d\n", y); break; }
    log += ok ? Fmt(L"[PASS] Long screenshot stitched pixel-exact (%dx%d)\n", out.w, out.h)
              : Fmt(L"[FAIL] Stitch height %d, expected %d\n", out.h, expect);
    return ok;
}
#endif
