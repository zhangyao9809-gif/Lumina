// Lumina — Snipaste-style floating pin windows: multi-pin, drag, wheel zoom, opacity, rotate/flip, context menu
#include "app.h"
#include <commdlg.h>

using namespace Gdiplus;

// =====================================================================================
// Lossless BGRA pixel transforms
// =====================================================================================
static void ImgRotateCW(::Image& img) {
    if (img.empty()) return;
    int sw = img.w, sh = img.h;
    int dw = sh, dh = sw;
    std::vector<uint32_t> dst((size_t)dw * dh);
    for (int y = 0; y < sh; y++) {
        const uint32_t* srow = &img.px[(size_t)y * sw];
        int dx = dw - 1 - y;
        for (int x = 0; x < sw; x++) {
            dst[(size_t)x * dw + dx] = srow[x];
        }
    }
    img.w = dw;
    img.h = dh;
    img.px = std::move(dst);
}

static void ImgRotateCCW(::Image& img) {
    if (img.empty()) return;
    int sw = img.w, sh = img.h;
    int dw = sh, dh = sw;
    std::vector<uint32_t> dst((size_t)dw * dh);
    for (int y = 0; y < sh; y++) {
        const uint32_t* srow = &img.px[(size_t)y * sw];
        for (int x = 0; x < sw; x++) {
            int dy = dh - 1 - x;
            dst[(size_t)dy * dw + y] = srow[x];
        }
    }
    img.w = dw;
    img.h = dh;
    img.px = std::move(dst);
}

static void ImgFlipH(::Image& img) {
    if (img.empty()) return;
    for (int y = 0; y < img.h; y++) {
        uint32_t* row = &img.px[(size_t)y * img.w];
        for (int x = 0; x < img.w / 2; x++) {
            std::swap(row[x], row[img.w - 1 - x]);
        }
    }
}

static void ImgFlipV(::Image& img) {
    if (img.empty()) return;
    for (int y = 0; y < img.h / 2; y++) {
        uint32_t* r1 = &img.px[(size_t)y * img.w];
        uint32_t* r2 = &img.px[(size_t)(img.h - 1 - y) * img.w];
        for (int x = 0; x < img.w; x++) std::swap(r1[x], r2[x]);
    }
}

// =====================================================================================
// Pin window state & list
// =====================================================================================
struct PinWin {
    HWND hwnd = nullptr;
    ::Image img;
    std::unique_ptr<Bitmap> bmp;
    float scale = 1.0f;
    BYTE alpha = 255;
    bool topmost = true;
    bool hovered = false;
    bool focused = false;
    bool mouseTracked = false;
    bool dragging = false;
    POINT dragCursor{};
    RECT dragStartRc{};
    std::wstring hudText;
    uint64_t hudUntil = 0;

    // cached backbuffer
    HDC memDc = nullptr;
    HBITMAP memBmp = nullptr;
    HGDIOBJ memOld = nullptr;
    int bw = 0, bh = 0;

    void FreeBuf() {
        if (memDc) {
            SelectObject(memDc, memOld);
            DeleteObject(memBmp);
            DeleteDC(memDc);
            memDc = nullptr; memBmp = nullptr; memOld = nullptr;
        }
        bw = bh = 0;
    }
    void EnsureBuf(HDC target, int w, int h) {
        if (memDc && bw == w && bh == h) return;
        FreeBuf();
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        memDc = CreateCompatibleDC(target);
        memBmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, nullptr, nullptr, 0);
        memOld = SelectObject(memDc, memBmp);
        bw = w; bh = h;
    }
    void RebuildBitmap() {
        bmp.reset(ImageToBitmap(img));
    }
    ~PinWin() { FreeBuf(); }
};

static std::vector<PinWin*> g_pins;
static constexpr UINT_PTR kPinHudTimer = 1;

static void PinShowHud(PinWin* p, const std::wstring& txt) {
    p->hudText = txt;
    p->hudUntil = GetTickCount64() + 950;
    if (p->hwnd) {
        SetTimer(p->hwnd, kPinHudTimer, 1000, nullptr);
        InvalidateRect(p->hwnd, nullptr, FALSE);
    }
}

static void ClampPinPos(int& x, int& y, int w, int h) {
    RECT v = VirtualScreenRect();
    int minVis = std::min(40, std::min(w, h));
    if (x + w < v.left + minVis) x = v.left + minVis - w;
    if (x > v.right - minVis) x = v.right - minVis;
    if (y + h < v.top + minVis) y = v.top + minVis - h;
    if (y > v.bottom - minVis) y = v.bottom - minVis;
}

static void PinApplyScale(PinWin* p, float nextScale, const POINT* anchorScreen, bool showHud) {
    nextScale = std::clamp(nextScale, 0.10f, 8.0f);
    int nw = std::max(24, (int)std::lround(p->img.w * nextScale));
    int nh = std::max(24, (int)std::lround(p->img.h * nextScale));
    // Re-derive effective scale if clamped by minimum size
    p->scale = nextScale;

    RECT wr{};
    GetWindowRect(p->hwnd, &wr);
    int ow = std::max(1, (int)(wr.right - wr.left));
    int oh = std::max(1, (int)(wr.bottom - wr.top));
    double ax = anchorScreen ? (double)(anchorScreen->x - wr.left) / ow : 0.5;
    double ay = anchorScreen ? (double)(anchorScreen->y - wr.top) / oh : 0.5;
    ax = std::clamp(ax, 0.0, 1.0);
    ay = std::clamp(ay, 0.0, 1.0);

    int nx = anchorScreen
                 ? (int)std::lround(anchorScreen->x - ax * nw)
                 : wr.left + (ow - nw) / 2;
    int ny = anchorScreen
                 ? (int)std::lround(anchorScreen->y - ay * nh)
                 : wr.top + (oh - nh) / 2;
    ClampPinPos(nx, ny, nw, nh);

    SetWindowPos(p->hwnd, nullptr, nx, ny, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
    if (showHud) PinShowHud(p, Fmt(L"%d%%", (int)std::lround(p->scale * 100.f)));
    InvalidateRect(p->hwnd, nullptr, FALSE);
}

static void PinApplyAlpha(PinWin* p, BYTE nextAlpha, bool showHud) {
    p->alpha = std::clamp<BYTE>(nextAlpha, 51, 255);
    SetLayeredWindowAttributes(p->hwnd, 0, p->alpha, LWA_ALPHA);
    if (showHud) PinShowHud(p, Fmt(L"不透明度 %d%%", (int)std::lround(p->alpha * 100.0 / 255.0)));
}

static void PinCopy(PinWin* p) {
    std::wstring err;
    RECT wr{};
    GetWindowRect(p->hwnd, &wr);
    if (CopyImageToClipboard(p->img, err) == ClipErr::Ok) {
        PinShowHud(p, L"已复制");
        ShowToast(Fmt(L"已复制贴图到剪贴板 · %d×%d", p->img.w, p->img.h), false, &wr);
    } else {
        ShowToast(L"复制贴图失败：" + err, true, &wr);
    }
}

static void PinSaveAs(PinWin* p) {
    std::wstring desk = DesktopDir();
    std::wstring defName = L"Lumina 贴图 " + TimeStampName() + L".png";
    wchar_t fileBuf[MAX_PATH * 2] = {};
    wcscpy_s(fileBuf, defName.c_str());

    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = p->hwnd;
    ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = (DWORD)std::size(fileBuf);
    ofn.lpstrInitialDir = desk.empty() ? nullptr : desk.c_str();
    ofn.lpstrDefExt = L"png";
    ofn.lpstrTitle = L"贴图另存为";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    // Temporarily yield topmost so Save dialog is never hidden behind the pin
    bool wasTop = p->topmost;
    if (wasTop) SetWindowPos(p->hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    BOOL chosen = GetSaveFileNameW(&ofn);
    if (wasTop && IsWindow(p->hwnd)) {
        SetWindowPos(p->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (!chosen) return;

    std::wstring path = fileBuf;
    std::wstring err;
    RECT wr{};
    GetWindowRect(p->hwnd, &wr);
    if (WritePngFile(p->img, path, err)) {
        size_t sl = path.find_last_of(L'\\');
        std::wstring name = (sl == std::wstring::npos) ? path : path.substr(sl + 1);
        PinShowHud(p, L"已保存");
        ShowToast(L"贴图已保存 · " + name, false, &wr);
    } else {
        ShowToast(L"保存贴图失败：" + err, true, &wr);
    }
}

static void PinRotate(PinWin* p, bool cw) {
    if (cw) ImgRotateCW(p->img);
    else ImgRotateCCW(p->img);
    p->RebuildBitmap();

    RECT wr{};
    GetWindowRect(p->hwnd, &wr);
    int cx = (wr.left + wr.right) / 2;
    int cy = (wr.top + wr.bottom) / 2;
    int nw = std::max(24, (int)std::lround(p->img.w * p->scale));
    int nh = std::max(24, (int)std::lround(p->img.h * p->scale));
    int nx = cx - nw / 2;
    int ny = cy - nh / 2;
    ClampPinPos(nx, ny, nw, nh);
    SetWindowPos(p->hwnd, nullptr, nx, ny, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
    PinShowHud(p, cw ? L"顺时针旋转 90°" : L"逆时针旋转 90°");
}

static void PinFlip(PinWin* p, bool horiz) {
    if (horiz) ImgFlipH(p->img);
    else ImgFlipV(p->img);
    p->RebuildBitmap();
    PinShowHud(p, horiz ? L"水平翻转" : L"垂直翻转");
}

static void PinToggleTopmost(PinWin* p) {
    p->topmost = !p->topmost;
    SetWindowPos(p->hwnd, p->topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    PinShowHud(p, p->topmost ? L"已置顶" : L"取消置顶");
}

static void PinRenderContent(Graphics& gr, const PinWin& p, int w, int h, float s, bool forceHud = false) {
    gr.SetCompositingQuality(CompositingQualityHighSpeed);
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    gr.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    if (p.bmp) {
        bool exact1to1 = (w == p.img.w && h == p.img.h);
        gr.SetInterpolationMode(exact1to1 ? InterpolationModeNearestNeighbor : InterpolationModeHighQualityBicubic);
        gr.DrawImage(p.bmp.get(), Rect(0, 0, w, h), 0, 0, p.img.w, p.img.h, UnitPixel);
    } else {
        gr.Clear(Color(255, 240, 240, 242));
    }

    // Crisp outer border so light pins over white windows remain clearly framed
    if (p.hovered || p.focused) {
        Pen accent(gfx::C(gfx::ACCENT, 225), std::max(1.5f, 1.5f * s));
        accent.SetAlignment(PenAlignmentInset);
        gr.DrawRectangle(&accent, 0, 0, w, h);
    } else {
        Pen outer(Color(96, 0, 0, 0), 1.f);
        outer.SetAlignment(PenAlignmentInset);
        gr.DrawRectangle(&outer, 0, 0, w, h);
        if (w > 4 && h > 4) {
            Pen inner(Color(52, 255, 255, 255), 1.f);
            inner.SetAlignment(PenAlignmentInset);
            gr.DrawRectangle(&inner, 1, 1, w - 2, h - 2);
        }
    }

    // Transient frosted HUD badge (zoom %, opacity %, rotate/flip feedback)
    bool showHud = forceHud || (!p.hudText.empty() && GetTickCount64() < p.hudUntil);
    if (showHud && !p.hudText.empty() && w >= 48 && h >= 28) {
        float px = 12.f * s;
        float tw = gfx::TextWidth(gr, p.hudText, px, 600);
        float bw = std::min((float)w - 12 * s, tw + 18 * s);
        float bh = 24.f * s;
        float x = 8.f * s, y = 8.f * s;
        RectF pill(x, y, bw, bh);
        gfx::FillRound(gr, pill, 7 * s, gfx::C(gfx::INK, 216));
        GraphicsPath rim;
        gfx::RoundRectPath(rim, pill, 7 * s);
        Pen rimPen(Color(48, 255, 255, 255), 1.f);
        gr.DrawPath(&rimPen, &rim);
        gfx::Text(gr, p.hudText, x + bw / 2.f, y + (bh - px * 1.32f) / 2.f, px, 600,
                  gfx::C(gfx::SURFACE), 1, 0.f, bw - 8 * s);
    }
}

enum PinMenuCmd {
    PM_COPY = 1,
    PM_SAVEAS,
    PM_ROT_CW,
    PM_ROT_CCW,
    PM_FLIP_H,
    PM_FLIP_V,
    PM_Z50, PM_Z75, PM_Z100, PM_Z150, PM_Z200,
    PM_A100, PM_A80, PM_A60, PM_A40, PM_A20,
    PM_TOPMOST,
    PM_DESTROY,
    PM_DESTROY_ALL
};

static void PinShowContextMenu(PinWin* p, POINT screenPt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, PM_COPY, L"复制\tCtrl+C");
    AppendMenuW(m, MF_STRING, PM_SAVEAS, L"另存为...\tCtrl+S");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, PM_ROT_CW, L"向右旋转 90°\tR");
    AppendMenuW(m, MF_STRING, PM_ROT_CCW, L"向左旋转 90°\tShift+R");
    AppendMenuW(m, MF_STRING, PM_FLIP_H, L"水平翻转\tH");
    AppendMenuW(m, MF_STRING, PM_FLIP_V, L"垂直翻转\tV");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);

    int curPct = (int)std::lround(p->scale * 100.f);
    HMENU zSub = CreatePopupMenu();
    AppendMenuW(zSub, MF_STRING | (curPct == 50 ? MF_CHECKED : 0), PM_Z50, L"50%");
    AppendMenuW(zSub, MF_STRING | (curPct == 75 ? MF_CHECKED : 0), PM_Z75, L"75%");
    AppendMenuW(zSub, MF_STRING | (curPct == 100 ? MF_CHECKED : 0), PM_Z100, L"100%（原始尺寸）\t0");
    AppendMenuW(zSub, MF_STRING | (curPct == 150 ? MF_CHECKED : 0), PM_Z150, L"150%");
    AppendMenuW(zSub, MF_STRING | (curPct == 200 ? MF_CHECKED : 0), PM_Z200, L"200%");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)zSub, Fmt(L"缩放（当前 %d%%）", curPct).c_str());

    int curAlphaPct = (int)std::lround(p->alpha * 100.0 / 255.0);
    HMENU aSub = CreatePopupMenu();
    AppendMenuW(aSub, MF_STRING | (curAlphaPct >= 95 ? MF_CHECKED : 0), PM_A100, L"100%");
    AppendMenuW(aSub, MF_STRING | (curAlphaPct >= 75 && curAlphaPct < 95 ? MF_CHECKED : 0), PM_A80, L"80%");
    AppendMenuW(aSub, MF_STRING | (curAlphaPct >= 55 && curAlphaPct < 75 ? MF_CHECKED : 0), PM_A60, L"60%");
    AppendMenuW(aSub, MF_STRING | (curAlphaPct >= 35 && curAlphaPct < 55 ? MF_CHECKED : 0), PM_A40, L"40%");
    AppendMenuW(aSub, MF_STRING | (curAlphaPct < 35 ? MF_CHECKED : 0), PM_A20, L"20%");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)aSub, Fmt(L"不透明度（当前 %d%%）", curAlphaPct).c_str());

    AppendMenuW(m, MF_STRING | (p->topmost ? MF_CHECKED : 0), PM_TOPMOST, L"置顶显示");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, PM_DESTROY, L"销毁\tEsc");
    if (g_pins.size() > 1) {
        AppendMenuW(m, MF_STRING, PM_DESTROY_ALL, Fmt(L"销毁全部贴图 (%zu)", g_pins.size()).c_str());
    }

    SetForegroundWindow(p->hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screenPt.x, screenPt.y, 0, p->hwnd, nullptr);
    DestroyMenu(m);

    switch (cmd) {
    case PM_COPY:        PinCopy(p); break;
    case PM_SAVEAS:      PinSaveAs(p); break;
    case PM_ROT_CW:      PinRotate(p, true); break;
    case PM_ROT_CCW:     PinRotate(p, false); break;
    case PM_FLIP_H:      PinFlip(p, true); break;
    case PM_FLIP_V:      PinFlip(p, false); break;
    case PM_Z50:         PinApplyScale(p, 0.50f, nullptr, true); break;
    case PM_Z75:         PinApplyScale(p, 0.75f, nullptr, true); break;
    case PM_Z100:        PinApplyScale(p, 1.00f, nullptr, true); break;
    case PM_Z150:        PinApplyScale(p, 1.50f, nullptr, true); break;
    case PM_Z200:        PinApplyScale(p, 2.00f, nullptr, true); break;
    case PM_A100:        PinApplyAlpha(p, 255, true); break;
    case PM_A80:         PinApplyAlpha(p, 204, true); break;
    case PM_A60:         PinApplyAlpha(p, 153, true); break;
    case PM_A40:         PinApplyAlpha(p, 102, true); break;
    case PM_A20:         PinApplyAlpha(p, 51, true); break;
    case PM_TOPMOST:     PinToggleTopmost(p); break;
    case PM_DESTROY:     DestroyWindow(p->hwnd); break;
    case PM_DESTROY_ALL: PinDestroyAll(); break;
    default: break;
    }
}

static LRESULT CALLBACK PinProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* p = reinterpret_cast<PinWin*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(l);
        p = reinterpret_cast<PinWin*>(cs->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
        if (p) p->hwnd = h;
        return TRUE;
    }
    if (!p) return DefWindowProcW(h, m, w, l);

    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc{};
        GetClientRect(h, &rc);
        int W = std::max(1, (int)(rc.right - rc.left));
        int H = std::max(1, (int)(rc.bottom - rc.top));
        p->EnsureBuf(dc, W, H);
        RECT wr{};
        GetWindowRect(h, &wr);
        float s = std::max(1.f, DpiForRect(wr) / 96.f);
        Graphics gr(p->memDc);
        PinRenderContent(gr, *p, W, H, s);
        BitBlt(dc, 0, 0, W, H, p->memDc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED:
        return 0;  // keep physical-pixel size consistent across mixed-DPI monitors
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, p->dragging ? IDC_SIZEALL : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_SETFOCUS:
        p->focused = true;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_KILLFOCUS:
        p->focused = false;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        p->dragging = true;
        GetCursorPos(&p->dragCursor);
        GetWindowRect(h, &p->dragStartRc);
        SetCapture(h);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (p->dragging) {
            POINT cp;
            GetCursorPos(&cp);
            int dx = cp.x - p->dragCursor.x;
            int dy = cp.y - p->dragCursor.y;
            int nx = p->dragStartRc.left + dx;
            int ny = p->dragStartRc.top + dy;
            int ww = p->dragStartRc.right - p->dragStartRc.left;
            int hh = p->dragStartRc.bottom - p->dragStartRc.top;
            ClampPinPos(nx, ny, ww, hh);
            SetWindowPos(h, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (!p->hovered) {
            p->hovered = true;
            InvalidateRect(h, nullptr, FALSE);
        }
        if (!p->mouseTracked) {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
            p->mouseTracked = TrackMouseEvent(&tme) != FALSE;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        p->mouseTracked = false;
        if (p->hovered) {
            p->hovered = false;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (p->dragging) {
            p->dragging = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        p->dragging = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        PinApplyScale(p, 1.0f, nullptr, true);
        return 0;
    case WM_RBUTTONUP: {
        POINT pt;
        GetCursorPos(&pt);
        PinShowContextMenu(p, pt);
        return 0;
    }
    case WM_CONTEXTMENU:
        if (GET_X_LPARAM(l) == -1 && GET_Y_LPARAM(l) == -1) {
            RECT wr{};
            GetWindowRect(h, &wr);
            PinShowContextMenu(p, {(wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2});
            return 0;
        }
        return 0;
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if (delta == 0) return 0;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl) {
            int step = (delta > 0) ? 26 : -26;
            int nextA = std::clamp((int)p->alpha + step, 51, 255);
            PinApplyAlpha(p, (BYTE)nextA, true);
            return 0;
        }
        float factor = (delta > 0) ? 1.10f : (1.0f / 1.10f);
        float next = p->scale * factor;
        if (std::fabs(next - 1.0f) < 0.035f) next = 1.0f;
        POINT cp = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        PinApplyScale(p, next, &cp, true);
        return 0;
    }
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (w == VK_ESCAPE || w == VK_DELETE) { DestroyWindow(h); return 0; }
        if (ctrl && w == 'C') { PinCopy(p); return 0; }
        if (ctrl && w == 'S') { PinSaveAs(p); return 0; }
        if (w == 'R') { PinRotate(p, !shift); return 0; }
        if (w == '1') { PinRotate(p, false); return 0; }
        if (w == '2') { PinRotate(p, true); return 0; }
        if (w == 'H' || w == '3') { PinFlip(p, true); return 0; }
        if (w == 'V' || w == '4') { PinFlip(p, false); return 0; }
        if (w == VK_OEM_PLUS || w == VK_ADD) { PinApplyScale(p, p->scale * 1.10f, nullptr, true); return 0; }
        if (w == VK_OEM_MINUS || w == VK_SUBTRACT) { PinApplyScale(p, p->scale / 1.10f, nullptr, true); return 0; }
        if (w == '0' || w == VK_NUMPAD0) { PinApplyScale(p, 1.0f, nullptr, true); return 0; }
        if (w == VK_LEFT || w == VK_RIGHT || w == VK_UP || w == VK_DOWN) {
            int step = shift ? 10 : 1;
            int dx = (w == VK_LEFT ? -step : w == VK_RIGHT ? step : 0);
            int dy = (w == VK_UP ? -step : w == VK_DOWN ? step : 0);
            RECT wr{};
            GetWindowRect(h, &wr);
            int nx = wr.left + dx, ny = wr.top + dy;
            ClampPinPos(nx, ny, wr.right - wr.left, wr.bottom - wr.top);
            SetWindowPos(h, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        return 0;
    }
    case WM_TIMER:
        if (w == kPinHudTimer) {
            KillTimer(h, kPinHudTimer);
            p->hudUntil = 0;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_NCDESTROY: {
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        auto it = std::find(g_pins.begin(), g_pins.end(), p);
        if (it != g_pins.end()) g_pins.erase(it);
        delete p;
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static void EnsurePinClass() {
    static bool reg = false;
    if (reg) return;
    WNDCLASSW wc = {};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = PinProc;
    wc.hInstance = g.hinst;
    wc.lpszClassName = L"LuminaPin";
    wc.hbrBackground = nullptr;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    reg = true;
}

HWND PinCreate(const ::Image& img, RECT screenRc) {
    if (img.empty()) return nullptr;
    EnsurePinClass();
    auto* p = new PinWin();
    p->img = img;
    p->RebuildBitmap();

    int w = std::max(24, img.w);
    int h = std::max(24, img.h);
    int x = screenRc.left;
    int y = screenRc.top;
    if (IsRectEmpty(&screenRc)) {
        POINT cp;
        GetCursorPos(&cp);
        RECT mon = MonitorRectFromPoint(cp, true);
        x = mon.left + ((mon.right - mon.left) - w) / 2;
        y = mon.top + ((mon.bottom - mon.top) - h) / 2;
    }
    ClampPinPos(x, y, w, h);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        L"LuminaPin", L"Lumina 贴图", WS_POPUP,
        x, y, w, h, nullptr, nullptr, g.hinst, p);
    if (!hwnd) {
        delete p;
        return nullptr;
    }
    DisableTransitions(hwnd);
    SetLayeredWindowAttributes(hwnd, 0, p->alpha, LWA_ALPHA);
    g_pins.push_back(p);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    return hwnd;
}

int PinCount() { return (int)g_pins.size(); }

void PinDestroyAll() {
    auto copy = g_pins;
    for (PinWin* p : copy) {
        if (p && p->hwnd && IsWindow(p->hwnd)) DestroyWindow(p->hwnd);
    }
    g_pins.clear();
}

// =====================================================================================
// Self-test & Visual preview
// =====================================================================================
#ifdef LUMINA_TEST
bool SelfTestPin(std::wstring& log) {
    // 1. Lossless pixel-exact transform verification (non-square 5x3)
    ::Image orig;
    orig.w = 5; orig.h = 3;
    orig.px.resize(15);
    for (int i = 0; i < 15; i++) orig.px[i] = 0xFF000000u | (uint32_t)(i * 17 + 1);

    ::Image img = orig;
    // CW x4 == identity
    ImgRotateCW(img);
    if (img.w != 3 || img.h != 5 || img.px[0 * 3 + 2] != orig.px[0] || img.px[4 * 3 + 0] != orig.px[2 * 5 + 4]) {
        log += L"[FAIL] Pin ImgRotateCW pixel mapping mismatch\n";
        return false;
    }
    ImgRotateCW(img); ImgRotateCW(img); ImgRotateCW(img);
    if (img.w != orig.w || img.h != orig.h || img.px != orig.px) {
        log += L"[FAIL] Pin ImgRotateCW x4 did not restore original\n";
        return false;
    }

    // CCW x4 == identity and CW + CCW == identity
    ImgRotateCCW(img);
    if (img.w != 3 || img.h != 5 || img.px[4 * 3 + 0] != orig.px[0]) {
        log += L"[FAIL] Pin ImgRotateCCW pixel mapping mismatch\n";
        return false;
    }
    ImgRotateCW(img);
    if (img.w != orig.w || img.h != orig.h || img.px != orig.px) {
        log += L"[FAIL] Pin CCW+CW did not restore original\n";
        return false;
    }

    // FlipH x2 == identity
    ImgFlipH(img);
    if (img.px[0] != orig.px[4] || img.px[10] != orig.px[14]) {
        log += L"[FAIL] Pin ImgFlipH pixel mapping mismatch\n";
        return false;
    }
    ImgFlipH(img);
    if (img.px != orig.px) {
        log += L"[FAIL] Pin ImgFlipH x2 did not restore original\n";
        return false;
    }

    // FlipV x2 == identity
    ImgFlipV(img);
    if (img.px[0] != orig.px[10] || img.px[10] != orig.px[0]) {
        log += L"[FAIL] Pin ImgFlipV pixel mapping mismatch\n";
        return false;
    }
    ImgFlipV(img);
    if (img.px != orig.px) {
        log += L"[FAIL] Pin ImgFlipV x2 did not restore original\n";
        return false;
    }

    // 2. Live multi-pin lifecycle + zoom + rotate + destroy
    ::Image sample;
    sample.w = 120; sample.h = 80;
    sample.px.assign((size_t)sample.w * sample.h, 0xFF3478F6u);
    HWND h1 = PinCreate(sample, {100, 100, 220, 180});
    HWND h2 = PinCreate(sample, {260, 140, 380, 220});
    if (!h1 || !h2 || PinCount() != 2) {
        PinDestroyAll();
        log += Fmt(L"[FAIL] PinCreate multi-pin failed (count=%d)\n", PinCount());
        return false;
    }
    // Zoom pin 1 to 150% and rotate CW
    auto* p1 = reinterpret_cast<PinWin*>(GetWindowLongPtrW(h1, GWLP_USERDATA));
    PinApplyScale(p1, 1.5f, nullptr, true);
    RECT r1{};
    GetWindowRect(h1, &r1);
    bool zoomOk = (r1.right - r1.left == 180 && r1.bottom - r1.top == 120);
    PinRotate(p1, true);
    GetWindowRect(h1, &r1);
    bool rotOk = (r1.right - r1.left == 120 && r1.bottom - r1.top == 180);
    PinDestroyAll();
    bool cleanOk = (PinCount() == 0);
    if (!zoomOk || !rotOk || !cleanOk) {
        log += Fmt(L"[FAIL] Pin live zoom/rotate/destroy failed (zoom=%d rot=%d clean=%d)\n",
                   (int)zoomOk, (int)rotOk, (int)cleanOk);
        return false;
    }

    log += L"[PASS] Pin lossless transforms (CW/CCW/FlipH/FlipV) & multi-pin zoom/rotate/destroy verified\n";
    return true;
}

void PinRenderPreview(const std::wstring& outPath) {
    PinWin p;
    p.img.w = 340;
    p.img.h = 200;
    p.img.px.resize((size_t)p.img.w * p.img.h);
    for (int y = 0; y < p.img.h; y++) {
        for (int x = 0; x < p.img.w; x++) {
            uint8_t r = (uint8_t)(244 - y / 10);
            uint8_t gg = (uint8_t)(247 - x / 18);
            uint8_t b = 252;
            p.img.px[(size_t)y * p.img.w + x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)gg << 8) | b;
        }
    }
    p.RebuildBitmap();
    p.hovered = true;
    p.hudText = L"125%";

    Bitmap outBmp(420, 260, PixelFormat32bppARGB);
    Graphics gr(&outBmp);
    gr.Clear(gfx::C(gfx::PAPER));
    RectF card(40.f, 30.f, 340.f, 200.f);
    gfx::ShadowSmall(gr, card, 2.f, 1.f);
    gr.TranslateTransform(40.f, 30.f);
    PinRenderContent(gr, p, 340, 200, 1.0f, true);
    gfx::Text(gr, L"Lumina 悬浮贴图 · 滚轮缩放 / 右键菜单", 170.f, 92.f, 14.f, 600, gfx::C(gfx::INK), 1);

    BitmapData bd{};
    Rect rc(0, 0, 420, 260);
    if (outBmp.LockBits(&rc, ImageLockModeRead, PixelFormat32bppARGB, &bd) == Ok) {
        ::Image out;
        out.w = 420; out.h = 260;
        out.px.resize((size_t)420 * 260);
        for (int y = 0; y < 260; y++) {
            const uint32_t* s = (const uint32_t*)((const BYTE*)bd.Scan0 + y * bd.Stride);
            for (int x = 0; x < 420; x++) out.px[(size_t)y * 420 + x] = s[x] | 0xFF000000u;
        }
        outBmp.UnlockBits(&bd);
        std::wstring err;
        WritePngFile(out, outPath, err);
    }
}
#endif
