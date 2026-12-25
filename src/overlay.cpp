// Lumina — screenshot overlay: freeze, snapping (HWND + UI Automation), selection, annotation, output
#include "app.h"
#include <uiautomationclient.h>
#include <imm.h>
#include <set>

using namespace Gdiplus;

// GUIDs (defined locally so we do not depend on libuuid coverage)
static const GUID kCLSID_CUIAutomation = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
static const GUID kIID_IUIAutomation = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};

static inline int RW(const RECT& r) { return r.right - r.left; }
static inline int RH(const RECT& r) { return r.bottom - r.top; }
static inline long long RArea(const RECT& r) { return (long long)std::max(0, RW(r)) * std::max(0, RH(r)); }
static RECT Norm(POINT a, POINT b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)}; }
static RECT Offset(RECT r, int dx, int dy) { OffsetRect(&r, dx, dy); return r; }
static RECT Inter(const RECT& a, const RECT& b) { RECT r; if (!IntersectRect(&r, &a, &b)) r = {0, 0, 0, 0}; return r; }
static RECT Union(const RECT& a, const RECT& b) {
    if (IsRectEmpty(&a)) return b;
    if (IsRectEmpty(&b)) return a;
    RECT r; UnionRect(&r, &a, &b); return r;
}
static RECT Inflate(RECT r, int d) { InflateRect(&r, d, d); return r; }

// =====================================================================================
// UI Automation worker: collects stable content panels per top-level window (frozen state)
// =====================================================================================
struct UiaShared {
    std::mutex m;
    std::condition_variable cv;
    std::deque<HWND> q;
    std::map<HWND, std::vector<RECT>> res;
    std::set<HWND> requested;
    bool stop = false;
    HWND notify = nullptr;
    int minW = 40, minH = 24;
};

static bool StableControlType(CONTROLTYPEID t) {
    switch (t) {
    case 50033: /*Pane*/ case 50030: /*Document*/ case 50008: /*List*/ case 50023: /*Tree*/
    case 50036: /*Table*/ case 50028: /*DataGrid*/ case 50026: /*Group*/ case 50018: /*Tab*/
    case 50021: /*ToolBar*/ case 50032: /*Window*/ case 50025: /*Custom*/ case 50004: /*Edit*/
    case 50007: /*ListItem*/ case 50006: /*Image*/ case 50010: /*MenuBar*/ case 50017: /*StatusBar*/
    case 50037: /*TitleBar*/ case 50034: /*Header*/ case 50009: /*Menu*/ case 50024: /*TreeItem*/
        return true;
    default:  // Text, Button, Hyperlink, CheckBox, MenuItem, ScrollBar, Thumb ... -> too small / jumpy
        return false;
    }
}

static void UiaWorker(std::shared_ptr<UiaShared> sh) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* a = nullptr;
    IUIAutomationCacheRequest* cr = nullptr;
    IUIAutomationCondition* cond = nullptr;
    if (SUCCEEDED(CoCreateInstance(kCLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, kIID_IUIAutomation, (void**)&a)) && a) {
        a->CreateCacheRequest(&cr);
        if (cr) {
            cr->AddProperty(UIA_BoundingRectanglePropertyId);
            cr->AddProperty(30003 /*UIA_ControlTypePropertyId*/);
        }
        a->get_ControlViewCondition(&cond);
    }
    while (a && cr && cond) {
        HWND h;
        int minW, minH;
        {
            std::unique_lock<std::mutex> lk(sh->m);
            sh->cv.wait(lk, [&] { return sh->stop || !sh->q.empty(); });
            if (sh->stop) break;
            h = sh->q.front();
            sh->q.pop_front();
            minW = sh->minW; minH = sh->minH;
        }
        std::vector<RECT> out;
        IUIAutomationElement* root = nullptr;
        if (SUCCEEDED(a->ElementFromHandle(h, &root)) && root) {
            IUIAutomationElementArray* arr = nullptr;
            if (SUCCEEDED(root->FindAllBuildCache(TreeScope_Descendants, cond, cr, &arr)) && arr) {
                int n = 0;
                arr->get_Length(&n);
                n = std::min(n, 6000);
                for (int i = 0; i < n; i++) {
                    IUIAutomationElement* e = nullptr;
                    if (FAILED(arr->GetElement(i, &e)) || !e) continue;
                    RECT rc = {};
                    CONTROLTYPEID ct = 0;
                    e->get_CachedBoundingRectangle(&rc);
                    e->get_CachedControlType(&ct);
                    e->Release();
                    if (StableControlType(ct) && RW(rc) >= minW && RH(rc) >= minH) out.push_back(rc);
                }
                arr->Release();
            }
            root->Release();
        }
        std::lock_guard<std::mutex> lk(sh->m);
        if (sh->stop) break;
        sh->res[h] = std::move(out);
        if (sh->notify) PostMessageW(sh->notify, WM_APP_UIA, 0, 0);
    }
    if (cond) cond->Release();
    if (cr) cr->Release();
    if (a) a->Release();
    CoUninitialize();
}

// =====================================================================================
// Snapper: top-level windows in z-order (frozen at capture time) + child HWNDs + UIA panels
// =====================================================================================
struct SnapWin { HWND h; RECT r; bool kidsDone = false; std::vector<RECT> kids; };

class Snapper {
public:
    void Init(HWND notify, bool windowOnly, RECT virt, float scale) {
        windowOnly_ = windowOnly;
        virt_ = virt;
        minW_ = (int)(40 * scale); minH_ = (int)(24 * scale);
        EnumWindows(EnumProc, (LPARAM)this);
        if (!windowOnly) {
            sh_ = std::make_shared<UiaShared>();
            sh_->notify = notify;
            sh_->minW = minW_; sh_->minH = minH_;
            std::thread(UiaWorker, sh_).detach();
        }
    }
    ~Snapper() {
        if (sh_) {
            std::lock_guard<std::mutex> lk(sh_->m);
            sh_->stop = true;
            sh_->notify = nullptr;
            sh_->cv.notify_all();
        }
    }
    // candidates containing p (screen coords), ascending area
    std::vector<RECT> Candidates(POINT p) {
        std::vector<RECT> c;
        RECT mon = MonitorRectFromPoint(p);
        SnapWin* w = nullptr;
        for (auto& sw : wins_) if (PtInRect(&sw.r, p)) { w = &sw; break; }
        if (w) {
            if (!windowOnly_) {
                if (!w->kidsDone) {
                    w->kidsDone = true;
                    EnumChildWindows(w->h, KidProc, (LPARAM)this);
                    w->kids.swap(tmpKids_);
                    tmpKids_.clear();
                }
                for (auto& k : w->kids) if (PtInRect(&k, p)) c.push_back(Inter(k, w->r));
                if (sh_) {
                    std::lock_guard<std::mutex> lk(sh_->m);
                    if (!sh_->requested.count(w->h)) {
                        sh_->requested.insert(w->h);
                        sh_->q.push_front(w->h);
                        sh_->cv.notify_all();
                    }
                    auto it = sh_->res.find(w->h);
                    if (it != sh_->res.end())
                        for (auto& r : it->second) if (PtInRect(&r, p)) c.push_back(Inter(r, w->r));
                }
            }
            c.push_back(w->r);
        }
        c.push_back(mon);
        for (auto& r : c) r = Inter(r, virt_);
        // de-duplicate near-identical rects and drop tiny ones
        std::sort(c.begin(), c.end(), [](const RECT& a, const RECT& b) { return RArea(a) < RArea(b); });
        std::vector<RECT> out;
        for (auto& r : c) {
            if (RW(r) < minW_ || RH(r) < minH_) continue;
            bool dup = false;
            for (auto& o : out)
                if (abs(o.left - r.left) <= 3 && abs(o.top - r.top) <= 3 && abs(o.right - r.right) <= 3 && abs(o.bottom - r.bottom) <= 3) { dup = true; break; }
            if (!dup) out.push_back(r);
        }
        if (out.empty()) out.push_back(mon);
        return out;
    }

private:
    static BOOL CALLBACK EnumProc(HWND h, LPARAM lp) {
        auto* self = (Snapper*)lp;
        if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId()) return TRUE;
        int cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) return TRUE;
        LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
        if ((ex & WS_EX_LAYERED) && (ex & WS_EX_TRANSPARENT)) return TRUE;  // click-through overlays
        if (ex & WS_EX_LAYERED) {
            BYTE alpha = 255; DWORD flags = 0;
            if (GetLayeredWindowAttributes(h, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0) return TRUE;
        }
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return TRUE;
        RECT r;
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) GetWindowRect(h, &r);
        r = Inter(r, self->virt_);
        if (RW(r) < 8 || RH(r) < 8) return TRUE;
        self->wins_.push_back({h, r, false, {}});
        return TRUE;
    }
    static BOOL CALLBACK KidProc(HWND h, LPARAM lp) {
        auto* self = (Snapper*)lp;
        if (!IsWindowVisible(h)) return TRUE;
        RECT r;
        GetWindowRect(h, &r);
        if (RW(r) >= self->minW_ && RH(r) >= self->minH_) self->tmpKids_.push_back(r);
        return TRUE;
    }
    std::vector<SnapWin> wins_;
    std::vector<RECT> tmpKids_;
    std::shared_ptr<UiaShared> sh_;
    bool windowOnly_ = false;
    RECT virt_{};
    int minW_ = 40, minH_ = 24;
};

// =====================================================================================
// Main window handling around a capture session (no flash, focus restore)
// =====================================================================================
struct MainState {
    HWND prevFg = nullptr;
    bool mainShown = false, excluded = false, cloaked = false, hidWindow = false;
    CapSource src = CapSource::Button;
};

static MainState BeginHideMain(CapSource src, bool forPick = false) {
    MainState m;
    m.src = src;
    m.prevFg = GetForegroundWindow();
    m.mainShown = g.main && IsWindowVisible(g.main) && !IsIconic(g.main);
    if (m.mainShown) {
        if (forPick) {
            // Recording picker transitions straight into hidden-main recording:
            // use clean SW_HIDE without touching SetWindowDisplayAffinity or DWMWA_CLOAK.
            ShowWindow(g.main, SW_HIDE);
            m.hidWindow = true;
            DwmFlush();
            DwmFlush();
            return m;
        }
        // Preferred (Win10 2004+): exclude the main window from capture so it never needs to vanish
        // before the frozen frame is taken -> one single visual transition, no intermediate frame.
        if (IsWin10_2004OrLater()) m.excluded = ExcludeFromCapture(g.main, true);
        if (!m.excluded) {
            m.cloaked = SetCloak(g.main, true);
            if (!m.cloaked) {
                ShowWindow(g.main, SW_HIDE);
                m.hidWindow = true;
            }
        }
        DwmFlush();          // make sure DWM composed a frame with the new state
        if (m.cloaked || m.hidWindow) DwmFlush();
    }
    return m;
}
static void AfterOverlayShown(MainState& m) {
    if (m.mainShown && !m.cloaked && !m.hidWindow) {
        m.cloaked = SetCloak(g.main, true);
        if (!m.cloaked) {
            ShowWindow(g.main, SW_HIDE);
            m.hidWindow = true;
        }
    }
}
static void RestoreMain(MainState& m, bool keepHidden) {
    if (keepHidden) return;
    if (m.cloaked) { SetCloak(g.main, false); DwmFlush(); }
    if (m.hidWindow) { ShowWindow(g.main, SW_SHOWNOACTIVATE); }
    if (m.excluded && GetRecState() == RecState::Idle && IsWindowVisible(g.main)) {
        ExcludeFromCapture(g.main, false);
    }
    if (m.mainShown && g.main) {
        RedrawWindow(g.main, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_UPDATENOW | RDW_FRAME | RDW_ALLCHILDREN);
    }
    if ((m.src == CapSource::Hotkey || !m.mainShown) && m.prevFg && m.prevFg != g.main && IsWindow(m.prevFg))
        SetForegroundWindow(m.prevFg);
    else if (m.mainShown)
        SetForegroundWindow(g.main);
}

// =====================================================================================
// Overlay
// =====================================================================================
enum Tool { TOOL_NONE = -1, TOOL_RECT = 0, TOOL_ARROW, TOOL_PEN, TOOL_TEXT, TOOL_MOSAIC };
enum BtnId { B_RECT = 0, B_ARROW, B_PEN, B_TEXT, B_MOSAIC, B_UNDO, B_PIN, B_COPY, B_SAVE, B_DONE,
             B_C0, B_C1, B_C2, B_C3, B_C4, B_CANCEL, B_START };
static const uint32_t kColors[5] = {gfx::LIVE, 0xE9922B, 0x4F9260, 0x3478B4, gfx::INK};
static const wchar_t* kColorNames[5] = {L"红色", L"橙色", L"绿色", L"蓝色", L"黑色"};

struct Shape {
    int tool = TOOL_RECT;
    uint32_t color = gfx::LIVE;
    float width = 3;
    std::vector<PointF> pts;  // client coords
    std::wstring text;
    float fontPx = 20;
};

struct Dib {
    HDC dc = nullptr; HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; uint32_t* bits = nullptr; int w = 0, h = 0;
    bool Create(int W, int H) {
        Free();
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        HDC s = GetDC(nullptr);
        dc = CreateCompatibleDC(s);
        bmp = CreateDIBSection(s, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
        ReleaseDC(nullptr, s);
        if (!bmp) { DeleteDC(dc); dc = nullptr; return false; }
        old = SelectObject(dc, bmp);
        w = W; h = H;
        return true;
    }
    void Free() {
        if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
        dc = nullptr; bmp = nullptr; bits = nullptr; w = h = 0;
    }
    ~Dib() { Free(); }
};

enum class OvState { Hover, Press, Drag, Edit };
enum DragKind { DK_NONE, DK_NEWSEL, DK_MOVE, DK_RESIZE, DK_DRAW, DK_BTN };

struct Overlay {
    HWND hwnd = nullptr;
    bool pick = false, windowOnly = false;
    const wchar_t* startLabel = L"";
    CapSource src = CapSource::Button;
    std::function<void(bool, RECT)> pickCb;
    MainState ms;
    RECT virt{};
    int vw = 0, vh = 0;
    Dib mem, orig, dim, selc;
    Snapper snap;
    OvState st = OvState::Hover;
    bool hasHover = false;
    RECT hoverRc{};
    int level = 0;
    std::vector<RECT> cands;
    POINT downPt{}, lastPt{};
    RECT sel{}, selStart{};
    DragKind dk = DK_NONE;
    int edges = 0;
    int tool = TOOL_NONE, colorIdx = 0;
    std::vector<Shape> shapes;
    Shape cur;
    bool editingText = false;
    Shape textShape;
    bool selDirty = true;
    struct Btn { int id; RECT rc; };
    std::vector<Btn> btns;
    RECT tbRc{}, colRc{};
    int hoverBtn = -1, pressBtn = -1;
    RECT lastVisual{};
    RECT lastSel{};         // selection painted by the previous drag/resize step, else empty
    RECT lastDraw{};        // area of the shape being drawn on the previous step
    float s = 1.f;  // UI scale near the selection
    bool shiftAtDown = false;
    bool done = false;
};
static Overlay* g_ov = nullptr;

bool OverlayActive() { return g_ov != nullptr || ScrollShotActive(); }

static POINT ToClient(POINT sp) { return {sp.x - g_ov->virt.left, sp.y - g_ov->virt.top}; }
static RECT ToClient(RECT r) { return Offset(r, -g_ov->virt.left, -g_ov->virt.top); }
static RECT ToScreen(RECT r) { return Offset(r, g_ov->virt.left, g_ov->virt.top); }

static void UpdateScale(Overlay* o, const RECT& clientRc) {
    o->s = DpiForRect(ToScreen(clientRc)) / 96.f;
}

// ---- mosaic ----
static void Pixelate(uint32_t* dst, int dstStride, POINT dstOrg, const uint32_t* src, int srcStride, POINT srcOrg,
                     int srcW, int srcH, RECT area, int block) {
    // area & grid are in client coords; dst pixel (x,y) = dst[(y-dstOrg.y)*stride + x-dstOrg.x]
    int bx0 = (int)std::floor((double)area.left / block), by0 = (int)std::floor((double)area.top / block);
    for (int by = by0; by * block < area.bottom; by++) {
        for (int bx = bx0; bx * block < area.right; bx++) {
            RECT b = {bx * block, by * block, bx * block + block, by * block + block};
            RECT sb = Inter(b, {srcOrg.x, srcOrg.y, srcOrg.x + srcW, srcOrg.y + srcH});
            if (IsRectEmpty(&sb)) continue;
            uint64_t r = 0, gg = 0, bl = 0, n = 0;
            for (int y = sb.top; y < sb.bottom; y++) {
                const uint32_t* row = src + (size_t)(y - srcOrg.y) * srcStride;
                for (int x = sb.left; x < sb.right; x++) {
                    uint32_t c = row[x - srcOrg.x];
                    bl += c & 255; gg += (c >> 8) & 255; r += (c >> 16) & 255; n++;
                }
            }
            uint32_t avg = 0xFF000000u | (uint32_t)((r / n) << 16) | (uint32_t)((gg / n) << 8) | (uint32_t)(bl / n);
            RECT fb = Inter(b, area);
            for (int y = fb.top; y < fb.bottom; y++) {
                uint32_t* row = dst + (size_t)(y - dstOrg.y) * dstStride;
                for (int x = fb.left; x < fb.right; x++) row[x - dstOrg.x] = avg;
            }
        }
    }
}

static RECT ShapeRect(const Shape& sh) {
    if (sh.pts.empty()) return {};
    float x0 = sh.pts[0].X, y0 = sh.pts[0].Y, x1 = x0, y1 = y0;
    for (auto& p : sh.pts) { x0 = std::min(x0, p.X); y0 = std::min(y0, p.Y); x1 = std::max(x1, p.X); y1 = std::max(y1, p.Y); }
    return {(LONG)std::floor(x0), (LONG)std::floor(y0), (LONG)std::ceil(x1), (LONG)std::ceil(y1)};
}

static std::map<int, std::unique_ptr<Font>> g_annoFonts;
void OverlayReleaseCaches() { g_annoFonts.clear(); }
static Font* AnnoFont(float px) {
    int k = (int)std::lround(px);
    auto& f = g_annoFonts[k];
    if (!f) {
        FontFamily ff(g.fontFamily.c_str());
        if (ff.GetLastStatus() == Ok && ff.IsAvailable())
            f.reset(new Font(&ff, (REAL)k, FontStyleRegular, UnitPixel));
        else
            f.reset(new Font(FontFamily::GenericSansSerif(), (REAL)k, FontStyleRegular, UnitPixel));
    }
    return f.get();
}

static RectF TextBounds(Graphics& gr, const Shape& sh) {
    std::wstring t = sh.text.empty() ? L" " : sh.text;
    RectF out;
    StringFormat sf(StringFormat::GenericTypographic());
    sf.SetFormatFlags(sf.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
    gr.MeasureString(t.c_str(), (INT)t.size(), AnnoFont(sh.fontPx), PointF(sh.pts[0].X, sh.pts[0].Y), &sf, &out);
    if (out.Height < sh.fontPx * 1.2f) out.Height = sh.fontPx * 1.3f;
    return out;
}

// Draws a vector shape (not mosaic). offset translates client coords to target coords.
static void DrawShape(Graphics& gr, const Shape& sh, float ox, float oy) {
    if (sh.pts.empty()) return;
    Color col = gfx::C(sh.color);
    Pen pen(col, sh.width);
    pen.SetLineJoin(LineJoinRound);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    auto P = [&](const PointF& p) { return PointF(p.X + ox, p.Y + oy); };
    if (sh.tool == TOOL_RECT && sh.pts.size() >= 2) {
        PointF a = P(sh.pts[0]), b = P(sh.pts.back());
        RectF r(std::min(a.X, b.X), std::min(a.Y, b.Y), fabsf(a.X - b.X), fabsf(a.Y - b.Y));
        GraphicsPath path;
        gfx::RoundRectPath(path, r, sh.width);
        gr.DrawPath(&pen, &path);
    } else if (sh.tool == TOOL_ARROW && sh.pts.size() >= 2) {
        PointF a = P(sh.pts[0]), b = P(sh.pts.back());
        float dx = b.X - a.X, dy = b.Y - a.Y, len = sqrtf(dx * dx + dy * dy);
        if (len < 1) return;
        float ux = dx / len, uy = dy / len;
        float head = std::min(len, std::max(12.f, sh.width * 5.f)), hw = head * 0.42f;
        PointF base(b.X - ux * head * 0.8f, b.Y - uy * head * 0.8f);
        gr.DrawLine(&pen, a, base);
        PointF tri[3] = {b, PointF(b.X - ux * head - uy * hw, b.Y - uy * head + ux * hw),
                         PointF(b.X - ux * head + uy * hw, b.Y - uy * head - ux * hw)};
        SolidBrush br(col);
        gr.FillPolygon(&br, tri, 3);
        Pen edge(col, 1.f);
        edge.SetLineJoin(LineJoinRound);
        gr.DrawPolygon(&edge, tri, 3);
    } else if (sh.tool == TOOL_PEN) {
        if (sh.pts.size() == 1) {
            SolidBrush br(col);
            PointF a = P(sh.pts[0]);
            gr.FillEllipse(&br, a.X - sh.width / 2, a.Y - sh.width / 2, sh.width, sh.width);
        } else {
            std::vector<PointF> v;
            v.reserve(sh.pts.size());
            for (auto& p : sh.pts) v.push_back(P(p));
            gr.DrawLines(&pen, v.data(), (INT)v.size());
        }
    } else if (sh.tool == TOOL_TEXT) {
        SolidBrush br(col);
        StringFormat sf(StringFormat::GenericTypographic());
        sf.SetFormatFlags(sf.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
        gr.DrawString(sh.text.c_str(), (INT)sh.text.size(), AnnoFont(sh.fontPx), P(sh.pts[0]), &sf, &br);
    }
}

static int MosaicBlock(float s) { return std::max(6, (int)std::lround(10 * s)); }

// Rebuild the composited selection (original pixels + committed annotations)
static void BuildSelCache(Overlay* o) {
    if (!o->selDirty && o->selc.w == RW(o->sel) && o->selc.h == RH(o->sel)) return;
    int w = std::max(1, RW(o->sel)), h = std::max(1, RH(o->sel));
    if (o->selc.w != w || o->selc.h != h) o->selc.Create(w, h);
    for (int y = 0; y < h; y++)
        memcpy(o->selc.bits + (size_t)y * w, o->orig.bits + (size_t)(o->sel.top + y) * o->vw + o->sel.left, (size_t)w * 4);
    POINT org = {o->sel.left, o->sel.top};
    std::unique_ptr<Bitmap> bmp;
    std::unique_ptr<Graphics> gr;
    for (auto& sh : o->shapes) {
        if (sh.tool == TOOL_MOSAIC) {
            gr.reset(); bmp.reset();  // flush GDI+ before touching raw bits
            RECT a = Inter(ShapeRect(sh), o->sel);
            if (!IsRectEmpty(&a)) Pixelate(o->selc.bits, w, org, o->selc.bits, w, org, w, h, a, MosaicBlock(sh.width / 3.f));
        } else {
            if (!gr) {
                bmp.reset(new Bitmap(w, h, w * 4, PixelFormat32bppRGB, (BYTE*)o->selc.bits));
                gr.reset(new Graphics(bmp.get()));
                gr->SetSmoothingMode(SmoothingModeAntiAlias);
                gr->SetPixelOffsetMode(PixelOffsetModeHalf);
                gr->SetTextRenderingHint(TextRenderingHintAntiAlias);
            }
            DrawShape(*gr, sh, (float)-o->sel.left, (float)-o->sel.top);
        }
    }
    gr.reset(); bmp.reset();
    o->selDirty = false;
}

// ---- toolbar layout ----
static void LayoutToolbar(Overlay* o) {
    o->btns.clear();
    o->tbRc = o->colRc = {};
    if (o->st != OvState::Edit) return;
    float s = o->s;
    int bs = (int)(36 * s), gap = (int)(2 * s), pad = (int)(6 * s), sepw = (int)(13 * s);
    int tbH = (int)(48 * s);
    std::vector<std::pair<int, int>> items;  // id, width (-1 sep)
    if (o->pick) {
        items = {{B_CANCEL, (int)(64 * s)}, {B_START, (int)(96 * s)}};
    } else {
        items = {{B_RECT, bs}, {B_ARROW, bs}, {B_PEN, bs}, {B_TEXT, bs}, {B_MOSAIC, bs}, {-1, sepw},
                 {B_UNDO, bs}, {B_PIN, bs}, {B_SAVE, bs}, {-1, (int)(8 * s)},
                 {B_CANCEL, (int)(54 * s)}, {B_DONE, (int)(64 * s)}};
    }
    int tbW = pad * 2;
    for (auto& it : items) tbW += it.second + gap;
    tbW -= gap;
    if (o->pick) tbW += (int)(4 * s);
    int dot = (int)(20 * s), dgap = (int)(10 * s), cpad = (int)(10 * s), colH = (int)(36 * s);
    int colW = o->pick ? 0 : cpad * 2 + dot * 5 + dgap * 4;
    int vgap = (int)(8 * s), total = tbH + (o->pick ? 0 : vgap + colH);
    RECT mon = ToClient(MonitorRectFromRect(ToScreen(o->sel)));
    int margin = (int)(10 * s);
    int y;
    if (o->sel.bottom + margin + total <= mon.bottom - 4) y = o->sel.bottom + margin;
    else if (o->sel.top - margin - total >= mon.top + 4) y = o->sel.top - margin - total;
    else y = std::max<int>(mon.top + 4, o->sel.bottom - margin - total);  // inside the selection
    int cx = (o->sel.left + o->sel.right) / 2;
    int x = std::clamp<int>(cx - tbW / 2, mon.left + 4, std::max<int>(mon.left + 4, mon.right - 4 - tbW));
    o->tbRc = {x, y, x + tbW, y + tbH};
    int bx = x + pad, by = y + (tbH - bs) / 2;
    for (auto& it : items) {
        if (it.first < 0) { bx += it.second + gap; continue; }
        int h = (it.first == B_DONE || it.first == B_CANCEL || it.first == B_START) ? (int)(32 * s) : bs;
        int yy = y + (tbH - h) / 2;
        o->btns.push_back({it.first, {bx, yy, bx + it.second, yy + h}});
        bx += it.second + gap;
    }
    (void)by;
    if (!o->pick) {
        int cxx = std::clamp<int>(cx - colW / 2, mon.left + 4, std::max<int>(mon.left + 4, mon.right - 4 - colW));
        int cy = y + tbH + vgap;
        o->colRc = {cxx, cy, cxx + colW, cy + colH};
        int dx = cxx + cpad;
        for (int i = 0; i < 5; i++) {
            int dy = cy + (colH - dot) / 2;
            o->btns.push_back({B_C0 + i, {dx, dy, dx + dot, dy + dot}});
            dx += dot + dgap;
        }
    }
}

static int HitBtn(Overlay* o, POINT p) {
    for (auto& b : o->btns) {
        RECT r = b.rc;
        if (b.id >= B_C0 && b.id <= B_C4) r = Inflate(r, (int)(4 * o->s));
        if (PtInRect(&r, p)) return b.id;
    }
    return -1;
}

static const wchar_t* BtnTip(int id) {
    switch (id) {
    case B_RECT: return L"矩形";
    case B_ARROW: return L"箭头";
    case B_PEN: return L"画笔";
    case B_TEXT: return L"文字";
    case B_MOSAIC: return L"马赛克";
    case B_UNDO: return L"撤销  Ctrl+Z";
    case B_PIN: return L"贴到屏幕  F3";
    case B_COPY: return L"复制到剪贴板  Ctrl+C";
    case B_SAVE: return L"保存为文件  Ctrl+S";
    case B_DONE: return L"复制到剪贴板  Enter";
    case B_CANCEL: return L"取消  Esc";
    case B_START: return g_ov ? g_ov->startLabel : L"";
    default: if (id >= B_C0 && id <= B_C4) return kColorNames[id - B_C0];
    }
    return L"";
}

static RECT TipRect(Overlay* o, Graphics* gr) {
    if (o->hoverBtn < 0 || o->dk != DK_NONE) return {};
    RECT br{};
    for (auto& b : o->btns) if (b.id == o->hoverBtn) br = b.rc;
    float s = o->s;
    std::wstring t = BtnTip(o->hoverBtn);
    float tw;
    if (gr) tw = gfx::TextWidth(*gr, t, 12 * s, 500);
    else { Bitmap tmp(1, 1); Graphics g2(&tmp); tw = gfx::TextWidth(g2, t, 12 * s, 500); }
    int w = (int)(tw + 20 * s), h = (int)(26 * s);
    int cx = (br.left + br.right) / 2;
    bool above = o->tbRc.top - h - 8 * s >= 0 && !(o->colRc.top && o->hoverBtn >= B_C0);
    int y = above ? o->tbRc.top - h - (int)(8 * s) : (o->colRc.bottom ? o->colRc.bottom : o->tbRc.bottom) + (int)(8 * s);
    if (o->hoverBtn >= B_C0 && o->hoverBtn <= B_C4) y = o->colRc.bottom + (int)(8 * s);
    int x = std::clamp(cx - w / 2, 0, std::max(0, o->vw - w));
    return {x, y, x + w, y + h};
}

static RECT VisualBounds(Overlay* o) {
    RECT r{};
    int m = (int)(40 * o->s);
    if (o->st == OvState::Edit || o->st == OvState::Drag) r = Inflate(o->sel, m);
    else if (o->hasHover) r = Inflate(o->hoverRc, m);
    r.top -= (int)(44 * o->s);
    r.right += (int)(140 * o->s);
    r = Union(r, Inflate(o->tbRc, (int)(30 * o->s)));
    r = Union(r, Inflate(o->colRc, (int)(30 * o->s)));
    r = Union(r, Inflate(TipRect(o, nullptr), 4));
    if (o->editingText) {
        Bitmap tmp(1, 1);
        Graphics g2(&tmp);
        RectF b = TextBounds(g2, o->textShape);
        RECT tr = {(LONG)b.X - 20, (LONG)b.Y - 20, (LONG)(b.X + b.Width) + 40, (LONG)(b.Y + b.Height) + 20};
        r = Union(r, tr);
    }
    return Inter(r, {0, 0, o->vw, o->vh});
}

static void DrawSizeLabel(Graphics& gr, Overlay* o, const RECT& rc) {
    float s = o->s;
    std::wstring t = Fmt(L"%d × %d", RW(rc), RH(rc));
    float fontPx = 12.5f * s;
    float tw = gfx::TextWidth(gr, t, fontPx, 600);
    float w = tw + 18 * s, h = 24 * s;
    RECT mon = ToClient(MonitorRectFromRect(ToScreen(rc)));
    float minX = (float)mon.left + 4 * s;
    float maxX = std::max(minX, (float)mon.right - w - 4 * s);
    float x = std::clamp((float)rc.left, minX, maxX);
    float y = (float)rc.top - h - 6 * s;
    if (y < mon.top + 4 * s) {
        y = (float)rc.top + 6 * s;
        x = std::clamp((float)rc.left + 6 * s, minX, maxX);
    }
    RectF pill(x, y, w, h);
    gfx::FillRound(gr, pill, 7 * s, gfx::C(gfx::INK, 224));
    GraphicsPath rim;
    gfx::RoundRectPath(rim, pill, 7 * s);
    Pen rimPen(Color(48, 255, 255, 255), 1.f);
    gr.DrawPath(&rimPen, &rim);
    gfx::Text(gr, t, x + w / 2.f, y + (h - fontPx * 1.32f) / 2.f, fontPx, 600, gfx::C(gfx::SURFACE), 1);
}

static void DrawToolbar(Graphics& gr, Overlay* o) {
    if (IsRectEmpty(&o->tbRc)) return;
    float s = o->s;
    RectF tb((REAL)o->tbRc.left, (REAL)o->tbRc.top, (REAL)RW(o->tbRc), (REAL)RH(o->tbRc));
    gfx::ShadowSmall(gr, tb, 16 * s, s);
    gfx::FillRound(gr, tb, 16 * s, gfx::C(gfx::SURFACE, 248));
    if (!o->pick) {
        // separator
        RECT ub{};
        for (auto& b : o->btns) if (b.id == B_UNDO) ub = b.rc;
        float sx = ub.left - 7.5f * s;
        Pen sp(gfx::C(gfx::INK, 40), 1.f);
        gr.DrawLine(&sp, sx, tb.Y + 14 * s, sx, tb.Y + tb.Height - 14 * s);
    }
    for (auto& b : o->btns) {
        RectF r((REAL)b.rc.left, (REAL)b.rc.top, (REAL)RW(b.rc), (REAL)RH(b.rc));
        bool hov = o->hoverBtn == b.id;
        if (b.id <= B_MOSAIC) {
            bool act = o->tool == b.id;
            if (act) gfx::FillRound(gr, r, 10 * s, gfx::C(gfx::INK));
            else if (hov) gfx::FillRound(gr, r, 10 * s, gfx::C(gfx::INK, 20));
            gfx::Icon ic[] = {gfx::I_RECT, gfx::I_ARROW, gfx::I_PEN, gfx::I_TEXT, gfx::I_MOSAIC};
            float is = 20 * s;
            gfx::DrawIcon(gr, ic[b.id], r.X + (r.Width - is) / 2, r.Y + (r.Height - is) / 2, is,
                          act ? gfx::C(gfx::SURFACE) : gfx::C(gfx::INK));
        } else if (b.id == B_UNDO || b.id == B_PIN || b.id == B_COPY || b.id == B_SAVE) {
            bool en = b.id != B_UNDO || !o->shapes.empty() || o->editingText;
            if (hov && en) gfx::FillRound(gr, r, 10 * s, gfx::C(gfx::INK, 20));
            gfx::Icon ic = b.id == B_UNDO ? gfx::I_UNDO
                         : b.id == B_PIN  ? gfx::I_PIN
                         : b.id == B_COPY ? gfx::I_COPY
                                          : gfx::I_SAVE;
            float is = 20 * s;
            gfx::DrawIcon(gr, ic, r.X + (r.Width - is) / 2, r.Y + (r.Height - is) / 2, is,
                          en ? gfx::C(gfx::INK) : gfx::C(gfx::INK, 70));
        } else if (b.id == B_DONE || b.id == B_START) {
            uint32_t c = b.id == B_DONE ? (hov ? gfx::ACCENT_HI : gfx::ACCENT) : (hov ? gfx::DANGER_HI : gfx::DANGER);
            gfx::FillRound(gr, r, r.Height / 2, gfx::C(c));
            gfx::Text(gr, b.id == B_DONE ? L"完成" : o->startLabel, r.X + r.Width / 2, r.Y + (r.Height - 14 * s * 1.32f) / 2,
                      14 * s, 600, gfx::C(gfx::SURFACE), 1);
        } else if (b.id == B_CANCEL) {
            gfx::FillRound(gr, r, r.Height / 2,
                           hov ? gfx::C(gfx::LIVE, 28) : gfx::C(gfx::INK, 16));
            gfx::Text(gr, L"取消", r.X + r.Width / 2, r.Y + (r.Height - 14 * s * 1.32f) / 2, 14 * s, 500,
                      hov ? gfx::C(gfx::DANGER) : gfx::C(gfx::INK), 1);
        }
    }
    if (!IsRectEmpty(&o->colRc)) {
        RectF cr((REAL)o->colRc.left, (REAL)o->colRc.top, (REAL)RW(o->colRc), (REAL)RH(o->colRc));
        gfx::ShadowSmall(gr, cr, cr.Height / 2, s);
        gfx::FillRound(gr, cr, cr.Height / 2, gfx::C(gfx::SURFACE, 248));
        for (auto& b : o->btns) {
            if (b.id < B_C0 || b.id > B_C4) continue;
            int i = b.id - B_C0;
            RectF r((REAL)b.rc.left, (REAL)b.rc.top, (REAL)RW(b.rc), (REAL)RH(b.rc));
            if (i == o->colorIdx) {
                Pen ring(gfx::C(kColors[i]), 1.5f * s);
                gr.DrawEllipse(&ring, r.X - 3 * s, r.Y - 3 * s, r.Width + 6 * s, r.Height + 6 * s);
            }
            SolidBrush br(gfx::C(kColors[i]));
            float k = (o->hoverBtn == b.id) ? 1.5f * s : 0;
            gr.FillEllipse(&br, r.X - k / 2, r.Y - k / 2, r.Width + k, r.Height + k);
        }
    }
    RECT tr = TipRect(o, &gr);
    if (!IsRectEmpty(&tr)) {
        RectF r((REAL)tr.left, (REAL)tr.top, (REAL)RW(tr), (REAL)RH(tr));
        gfx::FillRound(gr, r, 6 * s, gfx::C(gfx::INK, 230));
        gfx::Text(gr, BtnTip(o->hoverBtn), r.X + r.Width / 2, r.Y + (r.Height - 12 * s * 1.32f) / 2, 12 * s, 500,
                  gfx::C(gfx::SURFACE), 1);
    }
}

static void Render(Overlay* o, RECT clip) {
    clip = Inter(clip, {0, 0, o->vw, o->vh});
    if (IsRectEmpty(&clip)) return;
    BitBlt(o->mem.dc, clip.left, clip.top, RW(clip), RH(clip), o->dim.dc, clip.left, clip.top, SRCCOPY);
    bool editLike = o->st == OvState::Edit || o->st == OvState::Drag;
    RECT show = editLike ? o->sel : (o->hasHover ? o->hoverRc : RECT{});
    if (!IsRectEmpty(&show)) {
        RECT r = Inter(show, clip);
        if (!IsRectEmpty(&r)) {
            if (o->st == OvState::Edit && !o->shapes.empty()) {
                BuildSelCache(o);
                BitBlt(o->mem.dc, r.left, r.top, RW(r), RH(r), o->selc.dc, r.left - o->sel.left, r.top - o->sel.top, SRCCOPY);
                if (o->dk == DK_DRAW && o->cur.tool == TOOL_MOSAIC) {
                    GdiFlush();
                    RECT a = Inter(Inter(ShapeRect(o->cur), o->sel), r);
                    if (!IsRectEmpty(&a))
                        Pixelate(o->mem.bits, o->vw, {0, 0}, o->selc.bits, o->selc.w, {o->sel.left, o->sel.top}, o->selc.w,
                                 o->selc.h, a, MosaicBlock(o->s));
                }
            } else {
                BitBlt(o->mem.dc, r.left, r.top, RW(r), RH(r), o->orig.dc, r.left, r.top, SRCCOPY);
                if (o->st == OvState::Edit && o->dk == DK_DRAW && o->cur.tool == TOOL_MOSAIC) {
                    GdiFlush();
                    RECT a = Inter(Inter(ShapeRect(o->cur), o->sel), r);
                    if (!IsRectEmpty(&a))
                        Pixelate(o->mem.bits, o->vw, {0, 0}, o->orig.bits, o->vw, {0, 0}, o->vw, o->vh, a, MosaicBlock(o->s));
                }
            }
        }
    }
    Graphics gr(o->mem.dc);
    gr.SetCompositingQuality(CompositingQualityHighSpeed);
    gr.SetClip(Rect(clip.left, clip.top, RW(clip), RH(clip)));
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    gr.SetTextRenderingHint(gfx::TextHint(o->s));
    float s = o->s;
    if (o->st == OvState::Edit) {
        Region rg(Rect(o->sel.left, o->sel.top, RW(o->sel), RH(o->sel)));
        gr.SetClip(&rg, CombineModeIntersect);
        if (o->dk == DK_DRAW && o->cur.tool != TOOL_MOSAIC) DrawShape(gr, o->cur, 0, 0);
        if (o->editingText) {
            gr.SetTextRenderingHint(TextRenderingHintAntiAlias);
            DrawShape(gr, o->textShape, 0, 0);
            RectF b = TextBounds(gr, o->textShape);
            Pen dash(Color(200, 255, 255, 255), 1.f);
            dash.SetDashStyle(DashStyleDash);
            gr.DrawRectangle(&dash, b.X - 4 * s, b.Y - 3 * s, b.Width + 8 * s, b.Height + 6 * s);
            // caret at end of last line
            std::wstring last = o->textShape.text;
            size_t nl = last.rfind(L'\n');
            int lines = 1;
            for (wchar_t c : o->textShape.text) if (c == L'\n') lines++;
            std::wstring tail = nl == std::wstring::npos ? last : last.substr(nl + 1);
            StringFormat sf(StringFormat::GenericTypographic());
            sf.SetFormatFlags(sf.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
            RectF tb;
            if (!tail.empty()) gr.MeasureString(tail.c_str(), (INT)tail.size(), AnnoFont(o->textShape.fontPx), PointF(0, 0), &sf, &tb);
            float lh = AnnoFont(o->textShape.fontPx)->GetHeight(&gr);
            float cx = o->textShape.pts[0].X + tb.Width + 1, cy = o->textShape.pts[0].Y + lh * (lines - 1);
            Pen cp(gfx::C(o->textShape.color), std::max(1.f, 1.5f * s));
            gr.DrawLine(&cp, cx, cy, cx, cy + lh);
            gr.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        }
        gr.SetClip(Rect(clip.left, clip.top, RW(clip), RH(clip)));
    }
    if (!IsRectEmpty(&show)) {
        RectF r((REAL)show.left, (REAL)show.top, (REAL)RW(show), (REAL)RH(show));
        if (!editLike) {
            Pen p(gfx::C(gfx::CLAY), 2.f * s);
            p.SetAlignment(PenAlignmentInset);
            gr.DrawRectangle(&p, r);
        } else {
            Pen p(Color(255, 255, 255, 255), 1.5f * s);
            gr.DrawRectangle(&p, r.X - 0.75f * s, r.Y - 0.75f * s, r.Width + 1.5f * s, r.Height + 1.5f * s);
            float hr = 4.5f * s;
            PointF cs[4] = {PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), PointF(r.X, r.Y + r.Height),
                            PointF(r.X + r.Width, r.Y + r.Height)};
            SolidBrush wb(Color(255, 255, 255, 255));
            Pen ring(Color(60, 0, 0, 0), 1.f);
            for (auto& c : cs) {
                gr.FillEllipse(&wb, c.X - hr, c.Y - hr, hr * 2, hr * 2);
                gr.DrawEllipse(&ring, c.X - hr, c.Y - hr, hr * 2, hr * 2);
            }
        }
        DrawSizeLabel(gr, o, show);
    }
    if (o->st == OvState::Edit && o->dk != DK_RESIZE && o->dk != DK_MOVE) {
        RECT uiArea = Union(Inflate(o->tbRc, (int)(24 * s)), Inflate(o->colRc, (int)(24 * s)));
        RECT inter = Inter(clip, uiArea);
        if (!IsRectEmpty(&inter)) DrawToolbar(gr, o);
    }
}

static void Repaint(Overlay* o, const RECT& dirty) {
    Render(o, dirty);
    if (o->hwnd) InvalidateRect(o->hwnd, &dirty, FALSE);
}

static void Refresh(Overlay* o, bool full = false) {
    const RECT screen = {0, 0, o->vw, o->vh};
    if (o->st == OvState::Edit && o->dk == DK_DRAW && !full) {
        int pad = (int)(o->cur.width * 5 + 16 * o->s);  // covers arrow heads
        RECT now;
        if (o->cur.tool == TOOL_PEN && o->cur.pts.size() > 4 && !IsRectEmpty(&o->lastDraw)) {
            Shape tail;  // earlier parts of the stroke are already painted
            tail.pts.assign(o->cur.pts.end() - 4, o->cur.pts.end());
            now = ShapeRect(tail);
        } else now = ShapeRect(o->cur);
        now = Inter(Inflate(now, pad), Inter(Inflate(o->sel, (int)(8 * o->s)), screen));
        RECT dirty = IsRectEmpty(&o->lastDraw) ? Inter(Inflate(o->sel, (int)(8 * o->s)), screen) : Union(now, o->lastDraw);
        o->lastDraw = now;
        Repaint(o, dirty);
        return;
    }
    o->lastDraw = {};
    bool sizing = o->st == OvState::Drag || (o->st == OvState::Edit && o->dk == DK_RESIZE);
    if (o->st == OvState::Edit && o->dk != DK_RESIZE && o->dk != DK_MOVE) LayoutToolbar(o);
    else { o->btns.clear(); o->tbRc = o->colRc = {}; }
    RECT nb = VisualBounds(o);
    RECT d = full ? screen : Union(o->lastVisual, nb);
    // While sizing, the middle of the selection stays the same: repaint only the ring around it
    RECT keep = {};
    if (sizing && !full) keep = Inter(Inflate(Inter(o->lastSel, o->sel), -(int)(40 * o->s)), d);
    o->lastSel = sizing ? o->sel : RECT{};
    o->lastVisual = nb;
    if (IsRectEmpty(&keep)) { Repaint(o, d); return; }
    for (const RECT& r : {RECT{d.left, d.top, d.right, keep.top}, RECT{d.left, keep.bottom, d.right, d.bottom},
                          RECT{d.left, keep.top, keep.left, keep.bottom}, RECT{keep.right, keep.top, d.right, keep.bottom}})
        if (!IsRectEmpty(&r)) Repaint(o, r);
}

static bool UpdateHover(Overlay* o, POINT cp) {
    bool prevHas = o->hasHover;
    RECT prevRc = o->hoverRc;
    POINT sp = {cp.x + o->virt.left, cp.y + o->virt.top};
    auto c = o->snap.Candidates(sp);
    for (auto& r : c) r = ToClient(r);
    o->cands = c;
    if (o->hasHover && o->level > 0 && PtInRect(&o->hoverRc, cp)) {
        // keep the user's wheel-chosen level while the cursor stays inside it
        return false;
    }
    o->level = 0;
    o->hasHover = !c.empty();
    if (o->hasHover) {
        RECT nr = c[0];
        o->hoverRc = nr;
        UpdateScale(o, nr);
    }
    return prevHas != o->hasHover || (o->hasHover && !EqualRect(&prevRc, &o->hoverRc));
}

static void Wheel(Overlay* o, int dir) {
    if (o->cands.empty()) return;
    int idx = 0;
    for (size_t i = 0; i < o->cands.size(); i++) if (EqualRect(&o->cands[i], &o->hoverRc)) { idx = (int)i; break; }
    idx = std::clamp(idx + dir, 0, (int)o->cands.size() - 1);
    o->hoverRc = o->cands[idx];
    o->level = idx;
    o->hasHover = true;
    UpdateScale(o, o->hoverRc);
}

static void EnterEdit(Overlay* o, RECT r) {
    o->sel = Inter(r, {0, 0, o->vw, o->vh});
    if (RW(o->sel) < 1) o->sel.right = o->sel.left + 1;
    if (RH(o->sel) < 1) o->sel.bottom = o->sel.top + 1;
    o->st = OvState::Edit;
    o->selDirty = true;
    UpdateScale(o, o->sel);
}

static ::Image BuildOutput(Overlay* o, RECT r, bool withShapes) {
    ::Image img;
    r = Inter(r, {0, 0, o->vw, o->vh});
    img.w = RW(r); img.h = RH(r);
    img.px.resize((size_t)img.w * img.h);
    if (withShapes) {
        BuildSelCache(o);
        for (int y = 0; y < img.h; y++) {
            const uint32_t* s = o->selc.bits + (size_t)y * o->selc.w;
            uint32_t* d = &img.px[(size_t)y * img.w];
            for (int x = 0; x < img.w; x++) d[x] = s[x] | 0xFF000000u;
        }
    } else {
        for (int y = 0; y < img.h; y++) {
            const uint32_t* s = o->orig.bits + (size_t)(r.top + y) * o->vw + r.left;
            uint32_t* d = &img.px[(size_t)y * img.w];
            for (int x = 0; x < img.w; x++) d[x] = s[x] | 0xFF000000u;
        }
    }
    return img;
}

void OutputImage(const ::Image& img, int action, RECT screenRc, std::wstring* savedPathOut) {
    if (action == 1 && g.s.autoSave) action = 0;
    bool wantCopy = action == 0 || action == 1, wantSave = action == 0 || action == 2;
    std::wstring cerr, serr, path;
    ClipErr ce = ClipErr::Ok;
    bool saved = false;
    if (wantCopy) ce = CopyImageToClipboard(img, cerr);
    if (wantSave) saved = SaveImagePng(img, path, serr);
    if (savedPathOut) *savedPathOut = path;
    size_t sl = path.find_last_of(L'\\');
    std::wstring name = (sl == std::wstring::npos) ? path : path.substr(sl + 1);
    std::wstring dims = Fmt(L"%d×%d", img.w, img.h);
    if (wantCopy && wantSave) {
        if (ce == ClipErr::Ok && saved) ShowToast(L"已复制并保存 · " + name, false, &screenRc);
        else if (saved) ShowToast(L"已保存文件，但复制失败：" + cerr, true, &screenRc);
        else if (ce == ClipErr::Ok) ShowToast(L"已复制到剪贴板，但保存失败：" + serr, true, &screenRc);
        else ShowToast(L"截图未能输出：复制失败（" + cerr + L"），保存失败（" + serr + L"）", true, &screenRc);
    } else if (wantCopy) {
        if (ce == ClipErr::Ok) ShowToast(L"已复制到剪贴板 · " + dims + L"，可在目标应用中按 Ctrl+V 粘贴", false, &screenRc);
        else ShowToast(L"复制失败：" + cerr, true, &screenRc);
    } else {
        if (saved) ShowToast(L"已保存 · " + name, false, &screenRc);
        else ShowToast(L"保存失败：" + serr, true, &screenRc);
    }
    if (saved) {
        LibItem it;
        it.type = 0;
        it.path = path;
        it.time = FileTimeNow();
        SaveThumb(img, it);
        LibAdd(it);
        MainRefresh();
    }
}

static void CloseOverlay(Overlay* o, bool keepMainHidden) {
    if (o->done) return;
    o->done = true;
    HWND h = o->hwnd;
    // restore focus first (we are foreground, so this is allowed), then remove the overlay
    RestoreMain(o->ms, keepMainHidden);
    ShowWindow(h, SW_HIDE);
    o->hwnd = nullptr;
    DestroyWindow(h);
    g_ov = nullptr;
    g.captureActive = false;
    delete o;
}

static void Finish(Overlay* o, int action, bool quick) {
    if (o->pick) {
        RECT r = ToScreen(quick ? o->hoverRc : o->sel);
        auto cb = o->pickCb;
        // Pick results go to the recorder; main window stays hidden (recorder minimizes it)
        CloseOverlay(o, true);
        if (cb) cb(true, r);
        return;
    }
    if (o->editingText) {
        if (!o->textShape.text.empty()) o->shapes.push_back(o->textShape);
        o->editingText = false;
        o->selDirty = true;
    }
    RECT r = quick ? o->hoverRc : o->sel;
    ::Image img = BuildOutput(o, r, !quick);
    RECT scr = ToScreen(r);
    CloseOverlay(o, false);
    if (action == 3) {
        PinCreate(img, scr);
        return;
    }
    OutputImage(img, action, scr);
}

static void Cancel(Overlay* o) {
    auto cb = o->pickCb;
    bool pick = o->pick;
    CloseOverlay(o, false);
    if (pick && cb) cb(false, {});
}

static void CommitText(Overlay* o) {
    if (!o->editingText) return;
    if (!o->textShape.text.empty()) { o->shapes.push_back(o->textShape); o->selDirty = true; }
    o->editingText = false;
}

static void Undo(Overlay* o) {
    if (o->editingText) { o->editingText = false; }
    else if (!o->shapes.empty()) { o->shapes.pop_back(); o->selDirty = true; }
    Refresh(o);
}

static void PressButton(Overlay* o, int id) {
    if (id >= B_RECT && id <= B_MOSAIC) {
        CommitText(o);
        o->tool = (o->tool == id) ? TOOL_NONE : id;
        Refresh(o);
    } else if (id >= B_C0 && id <= B_C4) {
        o->colorIdx = id - B_C0;
        if (o->editingText) o->textShape.color = kColors[o->colorIdx];
        Refresh(o);
    } else if (id == B_UNDO) Undo(o);
    else if (id == B_PIN) Finish(o, 3, false);
    else if (id == B_COPY || id == B_DONE) Finish(o, 1, false);
    else if (id == B_SAVE) Finish(o, 2, false);
    else if (id == B_START) Finish(o, 0, false);
    else if (id == B_CANCEL) Cancel(o);
}

static int HitEdges(Overlay* o, POINT p) {
    int cr = (int)(10 * o->s), e = (int)(6 * o->s);
    RECT s = o->sel;
    auto isNear = [&](int a, int b, int d) { return abs(a - b) <= d; };
    // corners first
    if (isNear(p.x, s.left, cr) && isNear(p.y, s.top, cr)) return 1 | 2;
    if (isNear(p.x, s.right, cr) && isNear(p.y, s.top, cr)) return 4 | 2;
    if (isNear(p.x, s.left, cr) && isNear(p.y, s.bottom, cr)) return 1 | 8;
    if (isNear(p.x, s.right, cr) && isNear(p.y, s.bottom, cr)) return 4 | 8;
    bool inY = p.y > s.top && p.y < s.bottom, inX = p.x > s.left && p.x < s.right;
    if (inY && isNear(p.x, s.left, e)) return 1;
    if (inY && isNear(p.x, s.right, e)) return 4;
    if (inX && isNear(p.y, s.top, e)) return 2;
    if (inX && isNear(p.y, s.bottom, e)) return 8;
    return 0;
}

static void PlaceIme(Overlay* o) {
    HIMC imc = ImmGetContext(o->hwnd);
    if (!imc) return;
    COMPOSITIONFORM cf = {};
    cf.dwStyle = CFS_POINT;
    cf.ptCurrentPos.x = (LONG)o->textShape.pts[0].X;
    cf.ptCurrentPos.y = (LONG)(o->textShape.pts[0].Y + o->textShape.fontPx * 1.4f);
    ImmSetCompositionWindow(imc, &cf);
    ImmReleaseContext(o->hwnd, imc);
}

static LRESULT CALLBACK OverlayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Overlay* o = g_ov;
    if (!o || o->hwnd != h) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, RW(ps.rcPaint), RH(ps.rcPaint), o->mem.dc, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED: return 0;  // keep physical-pixel geometry across mixed-DPI monitors
    case WM_SETCURSOR: {
        POINT p = o->lastPt;
        LPCWSTR cur = IDC_CROSS;
        if (o->st == OvState::Edit) {
            int hb = HitBtn(o, p);
            int ed = HitEdges(o, p);
            if (o->dk == DK_RESIZE) ed = o->edges;
            bool isCorner = (ed & 5) && (ed & 10);
            if (hb >= 0) cur = IDC_HAND;
            else if (ed && (isCorner || o->tool == TOOL_NONE || !PtInRect(&o->sel, p) || o->dk == DK_RESIZE)) {
                if (ed == 3 || ed == 12) cur = IDC_SIZENWSE;
                else if (ed == 6 || ed == 9) cur = IDC_SIZENESW;
                else if (ed == 1 || ed == 4) cur = IDC_SIZEWE;
                else cur = IDC_SIZENS;
            } else if (PtInRect(&o->sel, p)) {
                if (o->tool == TOOL_TEXT) cur = IDC_IBEAM;
                else if (o->tool == TOOL_NONE && !o->pick) cur = IDC_SIZEALL;
                else if (o->tool == TOOL_NONE) cur = IDC_SIZEALL;
            }
        }
        SetCursor(LoadCursorW(nullptr, cur));
        return TRUE;
    }
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        o->lastPt = p;
        switch (o->st) {
        case OvState::Hover:
            if (UpdateHover(o, p)) Refresh(o);
            break;
        case OvState::Press: {
            int th = std::max(4, (int)(5 * o->s));
            if (abs(p.x - o->downPt.x) > th || abs(p.y - o->downPt.y) > th) {
                o->st = OvState::Drag;
                o->sel = Norm(o->downPt, p);
                UpdateScale(o, o->sel);
                Refresh(o);
            }
            break;
        }
        case OvState::Drag:
            o->sel = Norm(o->downPt, {std::clamp<LONG>(p.x, 0, o->vw), std::clamp<LONG>(p.y, 0, o->vh)});
            Refresh(o);
            break;
        case OvState::Edit:
            if (o->dk == DK_MOVE) {
                int dx = p.x - o->downPt.x, dy = p.y - o->downPt.y;
                RECT r = Offset(o->selStart, dx, dy);
                if (r.left < 0) OffsetRect(&r, -r.left, 0);
                if (r.top < 0) OffsetRect(&r, 0, -r.top);
                if (r.right > o->vw) OffsetRect(&r, o->vw - r.right, 0);
                if (r.bottom > o->vh) OffsetRect(&r, 0, o->vh - r.bottom);
                o->sel = r;
                o->selDirty = true;
                Refresh(o);
            } else if (o->dk == DK_RESIZE) {
                RECT r = o->selStart;
                LONG px = std::clamp<LONG>(p.x, 0, o->vw), py = std::clamp<LONG>(p.y, 0, o->vh);
                if (o->edges & 1) r.left = px;
                if (o->edges & 4) r.right = px;
                if (o->edges & 2) r.top = py;
                if (o->edges & 8) r.bottom = py;
                RECT n = {std::min(r.left, r.right), std::min(r.top, r.bottom), std::max(r.left, r.right), std::max(r.top, r.bottom)};
                if (RW(n) < 1) n.right = n.left + 1;
                if (RH(n) < 1) n.bottom = n.top + 1;
                o->sel = n;
                o->selDirty = true;
                Refresh(o);
            } else if (o->dk == DK_DRAW) {
                PointF pf((REAL)p.x, (REAL)p.y);
                if (o->cur.tool == TOOL_PEN) o->cur.pts.push_back(pf);
                else { if (o->cur.pts.size() < 2) o->cur.pts.push_back(pf); else o->cur.pts[1] = pf; }
                Refresh(o);
            } else {
                int hb = HitBtn(o, p);
                if (hb != o->hoverBtn) { o->hoverBtn = hb; Refresh(o); }
            }
            break;
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        o->lastPt = p;
        o->downPt = p;
        o->shiftAtDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        SetCapture(h);
        if (o->st == OvState::Hover) {
            o->st = OvState::Press;
            return 0;
        }
        if (o->st != OvState::Edit) return 0;
        int hb = HitBtn(o, p);
        if (hb >= 0) { o->dk = DK_BTN; o->pressBtn = hb; return 0; }
        if (o->editingText) {
            Bitmap tmp(1, 1);
            Graphics g2(&tmp);
            RectF b = TextBounds(g2, o->textShape);
            if (o->tool == TOOL_TEXT && b.Contains((REAL)p.x, (REAL)p.y)) return 0;
            CommitText(o);
        }
        int ed = HitEdges(o, p);
        bool isCorner = (ed & 5) && (ed & 10);
        if (ed && (isCorner || o->tool == TOOL_NONE || !PtInRect(&o->sel, p))) {
            o->dk = DK_RESIZE; o->edges = ed; o->selStart = o->sel;
        } else if (PtInRect(&o->sel, p) && o->tool != TOOL_NONE) {
            if (o->tool == TOOL_TEXT) {
                o->textShape = Shape();
                o->textShape.tool = TOOL_TEXT;
                o->textShape.color = kColors[o->colorIdx];
                o->textShape.fontPx = std::lround(18 * o->s);
                o->textShape.pts = {PointF((REAL)p.x, (REAL)(p.y - o->textShape.fontPx * 0.65f))};
                o->editingText = true;
                PlaceIme(o);
                ReleaseCapture();
            } else {
                o->cur = Shape();
                o->cur.tool = o->tool;
                o->cur.color = kColors[o->colorIdx];
                o->cur.width = o->tool == TOOL_PEN ? std::max(2.f, 3.f * o->s) : std::max(2.f, 3.f * o->s);
                o->cur.pts = {PointF((REAL)p.x, (REAL)p.y)};
                o->dk = DK_DRAW;
            }
        } else if (PtInRect(&o->sel, p) && o->tool == TOOL_NONE) {
            o->dk = DK_MOVE; o->selStart = o->sel;
        }
        Refresh(o);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ReleaseCapture();
        if (o->st == OvState::Press) {
            // a click (below drag threshold)
            if (!o->hasHover) { o->st = OvState::Hover; return 0; }
            if (o->pick) {
                if (o->windowOnly) { Finish(o, 0, true); return 0; }
                EnterEdit(o, o->hoverRc);
                Refresh(o);
                return 0;
            }
            // Snipaste-style: clicking a hovered window/region locks it into Edit mode
            // and displays the floating action & annotation toolbar instead of auto-saving.
            EnterEdit(o, o->hoverRc);
            Refresh(o);
            return 0;
        }
        if (o->st == OvState::Drag) {
            EnterEdit(o, o->sel);
            Refresh(o);
            return 0;
        }
        if (o->st == OvState::Edit) {
            DragKind dk = o->dk;
            o->dk = DK_NONE;
            if (dk == DK_BTN) {
                int hb = HitBtn(o, p);
                int pb = o->pressBtn;
                o->pressBtn = -1;
                if (hb == pb && hb >= 0) { PressButton(o, hb); return 0; }
            } else if (dk == DK_DRAW) {
                Shape sh = o->cur;
                RECT br = ShapeRect(sh);
                bool ok = sh.tool == TOOL_PEN || RW(br) >= 3 || RH(br) >= 3;
                if (sh.tool == TOOL_MOSAIC) sh.width = 3.f * o->s;  // store scale for block size
                if (ok) { o->shapes.push_back(sh); o->selDirty = true; }
            }
            if (g_ov == o) Refresh(o);
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (o->st == OvState::Edit && !o->pick && o->tool == TOOL_NONE && !o->editingText &&
            HitBtn(o, p) < 0 && PtInRect(&o->sel, p)) {
            Finish(o, 1, false);
        }
        return 0;
    }
    case WM_RBUTTONUP:
        if (o->st == OvState::Edit && o->shapes.empty() && !o->editingText) {
            o->st = OvState::Hover;
            o->tool = TOOL_NONE;
            o->btns.clear();
            UpdateHover(o, o->lastPt);
            Refresh(o, true);
        } else if (o->st == OvState::Hover) {
            Cancel(o);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (o->st == OvState::Hover) {
            Wheel(o, GET_WHEEL_DELTA_WPARAM(w) > 0 ? 1 : -1);
            Refresh(o);
        }
        return 0;
    case WM_APP_UIA:
        if (o->st == OvState::Hover && UpdateHover(o, o->lastPt)) Refresh(o);
        return 0;
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (o->editingText) {
            if (w == VK_ESCAPE) { CommitText(o); Refresh(o); return 0; }
            if (w == VK_RETURN && !shift) { CommitText(o); Refresh(o); return 0; }
            if (w == VK_BACK) { if (!o->textShape.text.empty()) o->textShape.text.pop_back(); Refresh(o); return 0; }
            if (ctrl && w == 'Z') { Undo(o); return 0; }
            return 0;
        }
        if (w == VK_ESCAPE) { Cancel(o); return 0; }
        if (w == VK_RETURN) {
            int defAct = o->pick ? 0 : 1;  // screenshot defaults to clipboard
            if (o->st == OvState::Edit) Finish(o, defAct, false);
            else if (o->st == OvState::Hover && o->hasHover) {
                if (o->pick && !o->windowOnly) { EnterEdit(o, o->hoverRc); Refresh(o); }
                else Finish(o, defAct, true);
            }
            return 0;
        }
        if (!o->pick && (w == VK_F3 || (ctrl && w == 'T'))) {
            if (o->st == OvState::Edit) { Finish(o, 3, false); return 0; }
            if (o->st == OvState::Hover && o->hasHover) { Finish(o, 3, true); return 0; }
        }
        if (o->st == OvState::Edit && !o->pick) {
            if (ctrl && w == 'Z') { Undo(o); return 0; }
            if (ctrl && w == 'C') { Finish(o, 1, false); return 0; }
            if (ctrl && w == 'S') { Finish(o, shift ? 0 : 2, false); return 0; }
        }
        if (o->st == OvState::Edit && (w == VK_LEFT || w == VK_RIGHT || w == VK_UP || w == VK_DOWN)) {
            int dx = w == VK_LEFT ? -1 : w == VK_RIGHT ? 1 : 0, dy = w == VK_UP ? -1 : w == VK_DOWN ? 1 : 0;
            RECT r = Offset(o->sel, dx, dy);
            if (r.left >= 0 && r.top >= 0 && r.right <= o->vw && r.bottom <= o->vh) { o->sel = r; o->selDirty = true; Refresh(o); }
            return 0;
        }
        return 0;
    }
    case WM_CHAR:
        if (o->editingText) {
            wchar_t c = (wchar_t)w;
            if (c == L'\r') { o->textShape.text += L'\n'; }  // Shift+Enter
            else if (c >= 32 || c == L'\t') o->textShape.text += c;
            Refresh(o);
        }
        return 0;
    case WM_CLOSE:
        Cancel(o);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool StartOverlay(bool pick, bool windowOnly, CapSource src, std::function<void(bool, RECT)> cb,
                         const wchar_t* startLabel = L"") {
    if (g_ov || g.captureActive) return false;
    g.captureActive = true;
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc = {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = OverlayProc;
        wc.hInstance = g.hinst;
        wc.lpszClassName = L"ShiPingOverlay";
        wc.hbrBackground = nullptr;  // never paint a background: no white/black flash
        RegisterClassW(&wc);
        reg = true;
    }
    auto* o = new Overlay();
    o->pick = pick; o->windowOnly = windowOnly; o->src = src; o->pickCb = cb; o->startLabel = startLabel;
    o->ms = BeginHideMain(src, pick);
    o->virt = VirtualScreenRect();
    o->vw = RW(o->virt); o->vh = RH(o->virt);
    bool ok = o->orig.Create(o->vw, o->vh) && o->dim.Create(o->vw, o->vh) && o->mem.Create(o->vw, o->vh);
    if (ok) {
        ok = GrabDesktop(o->virt, o->orig.bits);
    }
    if (!ok) {
        RestoreMain(o->ms, false);
        delete o;
        g.captureActive = false;
        ShowToast(L"无法抓取屏幕画面（内存不足或桌面不可用）", true);
        if (cb) cb(false, {});
        return false;
    }
    ParallelRows(o->vh, [&](int y0, int y1) {
    for (size_t i = (size_t)y0 * o->vw; i < (size_t)y1 * o->vw; i++) {
        uint32_t c = o->orig.bits[i];
        // rgba(0,0,0,.38) over the frozen frame -> multiply by 0.62
        uint32_t r = ((c >> 16) & 255) * 159 >> 8, gg = ((c >> 8) & 255) * 159 >> 8, b = (c & 255) * 159 >> 8;
        o->dim.bits[i] = 0xFF000000u | (r << 16) | (gg << 8) | b;
    }
    });
    g_ov = o;
    POINT cp;
    GetCursorPos(&cp);
    o->s = DpiForPoint(cp) / 96.f;
    o->hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ShiPingOverlay", L"Lumina 截图", WS_POPUP,
                              o->virt.left, o->virt.top, o->vw, o->vh, nullptr, nullptr, g.hinst, nullptr);
    DisableTransitions(o->hwnd);
    o->snap.Init(o->hwnd, windowOnly, o->virt, o->s);
    o->lastPt = ToClient(cp);
    UpdateHover(o, o->lastPt);
    LayoutToolbar(o);
    Render(o, {0, 0, o->vw, o->vh});  // first frame fully composed before the window is shown
    o->lastVisual = VisualBounds(o);
    bool cloaked = SetCloak(o->hwnd, true);
    ShowWindow(o->hwnd, SW_SHOW);
    UpdateWindow(o->hwnd);  // synchronous WM_PAINT into the (cloaked) redirection surface
    if (cloaked) SetCloak(o->hwnd, false);  // appears in one DWM frame, already complete
    ExcludeFromCapture(o->hwnd, true);  // applied once visible so never triggers hidden-window DWM white box
    SetForegroundWindow(o->hwnd);
    SetFocus(o->hwnd);
    AfterOverlayShown(o->ms);
    SetCursor(LoadCursorW(nullptr, IDC_CROSS));
    return true;
}

void StartScreenshot(CapMode mode, CapSource src) {
    if (g_ov || g.captureActive) return;
    if (mode == CapMode::Full) {
        g.captureActive = true;
        MainState ms = BeginHideMain(src);
        POINT cp;
        GetCursorPos(&cp);
        RECT mon = MonitorRectFromPoint(cp);
        ::Image img;
        bool ok = CaptureScreenRect(mon, img);
        RestoreMain(ms, false);
        g.captureActive = false;
        if (!ok) { ShowToast(L"全屏截图失败：无法抓取屏幕", true); return; }
        OutputImage(img, 1, mon);
        return;
    }
    StartOverlay(false, mode == CapMode::Window, src, nullptr);
}

void StartPick(bool windowOnly, CapSource src, std::function<void(bool, RECT)> cb, const wchar_t* startLabel) {
    StartOverlay(true, windowOnly, src, cb, startLabel);
}

// =====================================================================================
// Self-test for screenshot compositing, mosaic occlusion, lossless PNG, and Copy/Save/Done isolation
// =====================================================================================
#ifdef LUMINA_TEST
static int CountPngInDir(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE fh = FindFirstFileW((dir + L"\\*.png").c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) n++;
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    return n;
}

static bool SetClipText(HWND owner, const std::wstring& txt) {
    size_t bytes = (txt.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hg) return false;
    memcpy(GlobalLock(hg), txt.c_str(), bytes);
    GlobalUnlock(hg);
    for (int i = 0; i < 15; i++) {
        if (OpenClipboard(owner)) {
            EmptyClipboard();
            bool ok = SetClipboardData(CF_UNICODETEXT, hg) != nullptr;
            CloseClipboard();
            if (!ok) GlobalFree(hg);
            return ok;
        }
        Sleep(20);
    }
    GlobalFree(hg);
    return false;
}

static bool ReadClipText(HWND owner, std::wstring& out) {
    out.clear();
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
    if (!OpenClipboard(owner)) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    bool ok = false;
    if (h) {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p) { out = p; ok = true; GlobalUnlock(h); }
    }
    CloseClipboard();
    return ok;
}

static bool ReadClipDibDims(HWND owner, int& w, int& h) {
    w = h = 0;
    if (!IsClipboardFormatAvailable(CF_DIB)) return false;
    if (!OpenClipboard(owner)) return false;
    HANDLE hd = GetClipboardData(CF_DIB);
    bool ok = false;
    if (hd) {
        const BITMAPINFOHEADER* bi = (const BITMAPINFOHEADER*)GlobalLock(hd);
        if (bi && bi->biSize >= sizeof(BITMAPINFOHEADER)) {
            w = bi->biWidth;
            h = abs(bi->biHeight);
            ok = true;
        }
        if (bi) GlobalUnlock(hd);
    }
    CloseClipboard();
    return ok;
}

bool OverlaySelfTest(const std::wstring& outDir, std::wstring& log) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    HWND prevMain = g.main;
    HWND tempMain = nullptr;
    if (!g.main) {
        tempMain = CreateWindowExW(0, L"STATIC", L"ShiPingTestOwner", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g.hinst, nullptr);
        g.main = tempMain;
    }

    auto cleanup = [&]() {
        if (tempMain) {
            DestroyWindow(tempMain);
            g.main = prevMain;
        }
    };

    // 1. Annotation + Mosaic compositing test
    Overlay o;
    o.vw = 640; o.vh = 480;
    if (!o.orig.Create(o.vw, o.vh)) { log += L"[FAIL] Dib::Create failed\n"; cleanup(); return false; }
    for (int y = 0; y < o.vh; y++) {
        for (int x = 0; x < o.vw; x++) {
            uint32_t bg = 0xFF000000u | ((uint32_t)(220 - x / 8) << 16) | ((uint32_t)(220 - y / 6) << 8) | 235u;
            if (x >= 20 && x < 80 && y >= 20 && y < 80) bg = 0xFF00FF00u; // solid green probe outside annotations
            if (x >= 100 && x < 160 && y >= 100 && y < 160) bg = ((x + y) & 1) ? 0xFFFF00FFu : 0xFF00FFFFu; // high-contrast checkerboard for mosaic
            o.orig.bits[(size_t)y * o.vw + x] = bg;
        }
    }
    o.sel = {10, 10, 610, 450};
    o.st = OvState::Edit;
    o.s = 1.0f;
    o.selDirty = true;

    Shape sMosaic;
    sMosaic.tool = TOOL_MOSAIC; sMosaic.width = 3.0f;
    sMosaic.pts = {PointF(100, 100), PointF(160, 160)};
    o.shapes.push_back(sMosaic);

    Shape sRect;
    sRect.tool = TOOL_RECT; sRect.color = gfx::LIVE; sRect.width = 3.0f;
    sRect.pts = {PointF(200, 100), PointF(340, 220)};
    o.shapes.push_back(sRect);

    Shape sArrow;
    sArrow.tool = TOOL_ARROW; sArrow.color = gfx::ACCENT; sArrow.width = 3.0f;
    sArrow.pts = {PointF(360, 200), PointF(500, 120)};
    o.shapes.push_back(sArrow);

    Shape sPen;
    sPen.tool = TOOL_PEN; sPen.color = gfx::LEAF; sPen.width = 3.0f;
    sPen.pts = {PointF(200, 270), PointF(260, 310), PointF(330, 270), PointF(400, 310)};
    o.shapes.push_back(sPen);

    Shape sText;
    sText.tool = TOOL_TEXT; sText.color = gfx::INK; sText.fontPx = 22.0f;
    sText.pts = {PointF(200, 340)};
    sText.text = L"Lumina 100%";
    o.shapes.push_back(sText);

    ::Image out = BuildOutput(&o, o.sel, true);
    if (out.w != 600 || out.h != 440) { log += L"[FAIL] BuildOutput dimensions mismatch\n"; cleanup(); return false; }

    // Probe untouched region (orig (50,50) -> out (40,40))
    if (out.px[(size_t)40 * out.w + 40] != 0xFF00FF00u) {
        log += Fmt(L"[FAIL] Outside pixel altered: 0x%08X\n", out.px[(size_t)40 * out.w + 40]);
        cleanup(); return false;
    }
    // Probe mosaic region (orig (112,112) & (113,112) -> out (102,102) & (103,102))
    uint32_t m0 = out.px[(size_t)102 * out.w + 102];
    uint32_t m1 = out.px[(size_t)102 * out.w + 103];
    if (m0 != m1 || m0 == 0xFFFF00FFu || m0 == 0xFF00FFFFu) {
        log += Fmt(L"[FAIL] Mosaic did not average/obscure checkerboard: m0=0x%08X m1=0x%08X\n", m0, m1);
        cleanup(); return false;
    }
    // Probe red rectangle top border at orig (270,100) -> out (260,90)
    uint32_t rPx = out.px[(size_t)90 * out.w + 260];
    int rr = (rPx >> 16) & 255, rg = (rPx >> 8) & 255, rb = rPx & 255;
    if (!(rr > 200 && rg < 100 && rb < 100)) {
        log += Fmt(L"[FAIL] Rectangle stroke not composited at border: 0x%08X\n", rPx);
        cleanup(); return false;
    }
    // Probe text annotation pixels around orig (200..310, 340..370) -> out (190..300, 330..360)
    int darkTextPx = 0;
    for (int y = 330; y < 362; y++) {
        for (int x = 190; x < 305; x++) {
            uint32_t px = out.px[(size_t)y * out.w + x];
            int lum = (((px >> 16) & 255) + ((px >> 8) & 255) + (px & 255)) / 3;
            if (lum < 90) darkTextPx++;
        }
    }
    if (darkTextPx < 20) {
        log += Fmt(L"[FAIL] Text annotation did not render enough dark pixels: %d\n", darkTextPx);
        cleanup(); return false;
    }
    log += Fmt(L"[PASS] Annotation (Rect/Arrow/Pen/Text %d px) + Mosaic pixel compositing verified\n", darkTextPx);

    // 2. Lossless PNG round-trip
    std::wstring pngPath = outDir + L"\\selftest_annotated.png", err;
    if (!WritePngFile(out, pngPath, err)) {
        log += L"[FAIL] WritePngFile: " + err + L"\n"; cleanup(); return false;
    }
    ::Image loaded;
    if (!LoadImageFile(pngPath, loaded, 0)) {
        log += L"[FAIL] LoadImageFile failed\n"; cleanup(); return false;
    }
    if (loaded.w != out.w || loaded.h != out.h || memcmp(loaded.px.data(), out.px.data(), out.px.size() * 4) != 0) {
        log += L"[FAIL] PNG lossless round-trip mismatch\n"; cleanup(); return false;
    }
    log += Fmt(L"[PASS] Lossless PNG 24bpp round-trip bit-exact (%dx%d)\n", loaded.w, loaded.h);

    // 3. Strict Copy / Save / Done isolation
    std::wstring deskErr;
    std::wstring desk = SaveDir(&deskErr);
    if (desk.empty()) { log += L"[FAIL] DesktopDir: " + deskErr + L"\n"; cleanup(); return false; }
    CreateDirectoryW(desk.c_str(), nullptr);

    // 3a. Copy only
    if (!SetClipText(g.main, L"ORIG_SENTINEL")) { log += L"[FAIL] SetClipText failed\n"; cleanup(); return false; }
    int deskBefore = CountPngInDir(desk);
    if (CopyImageToClipboard(out, err) != ClipErr::Ok) { log += L"[FAIL] CopyImageToClipboard: " + err + L"\n"; cleanup(); return false; }
    int cw = 0, ch = 0;
    UINT cfPng = RegisterClipboardFormatW(L"PNG");
    if (!ReadClipDibDims(g.main, cw, ch) || cw != out.w || ch != out.h || !IsClipboardFormatAvailable(cfPng)) {
        log += Fmt(L"[FAIL] Clipboard missing CF_DIB/PNG (%dx%d)\n", cw, ch); cleanup(); return false;
    }
    if (CountPngInDir(desk) != deskBefore) {
        log += L"[FAIL] Copy-only created a file on Desktop!\n"; cleanup(); return false;
    }
    log += L"[PASS] Copy-only updated clipboard (CF_DIB+PNG) with 0 Desktop files created\n";

    // 3b. Save only
    if (!SetClipText(g.main, L"KEEP_CLIPBOARD_INTACT")) { log += L"[FAIL] SetClipText failed\n"; cleanup(); return false; }
    deskBefore = CountPngInDir(desk);
    std::wstring saved1;
    if (!SaveImagePng(out, saved1, err)) { log += L"[FAIL] SaveImagePng: " + err + L"\n"; cleanup(); return false; }
    int deskAfterSave = CountPngInDir(desk);
    std::wstring clipNow;
    bool clipOk = ReadClipText(g.main, clipNow) && clipNow == L"KEEP_CLIPBOARD_INTACT" && !IsClipboardFormatAvailable(cfPng);
    ::Image savedCheck;
    bool loadSavedOk = LoadImageFile(saved1, savedCheck, 0) && savedCheck.w == out.w && savedCheck.h == out.h &&
                       memcmp(savedCheck.px.data(), out.px.data(), out.px.size() * 4) == 0;
    DeleteFileW(saved1.c_str());
    if (deskAfterSave != deskBefore + 1 || !clipOk || !loadSavedOk) {
        log += Fmt(L"[FAIL] Save-only isolation failed (delta=%d clipOk=%d loadOk=%d)\n",
                   deskAfterSave - deskBefore, (int)clipOk, (int)loadSavedOk);
        cleanup(); return false;
    }
    log += L"[PASS] Save-only wrote lossless Desktop PNG and preserved clipboard unchanged\n";

    // 3c. Done (Copy + Save via DoOutput) with library.tsv backup
    std::wstring libFile = AppDataDir() + L"\\library.tsv";
    std::wstring libBak = AppDataDir() + L"\\library.tsv.selftest_bak";
    bool hadLib = CopyFileW(libFile.c_str(), libBak.c_str(), FALSE) != FALSE;
    SetClipText(g.main, L"BEFORE_DONE");
    deskBefore = CountPngInDir(desk);
    std::wstring donePath;
    OutputImage(out, 0, {0, 0, out.w, out.h}, &donePath);
    int deskAfterDone = CountPngInDir(desk);
    bool doneClip = ReadClipDibDims(g.main, cw, ch) && cw == out.w && ch == out.h && IsClipboardFormatAvailable(cfPng);
    auto recent = LibList(1);
    bool libUpdated = !recent.empty() && recent[0].path == donePath;
    if (!recent.empty() && !recent[0].thumb.empty()) DeleteFileW(recent[0].thumb.c_str());
    if (!donePath.empty()) DeleteFileW(donePath.c_str());
    if (hadLib) { MoveFileExW(libBak.c_str(), libFile.c_str(), MOVEFILE_REPLACE_EXISTING); }
    else { DeleteFileW(libFile.c_str()); }
    if (deskAfterDone != deskBefore + 1 || !doneClip || !libUpdated) {
        log += Fmt(L"[FAIL] Done isolation failed (delta=%d clip=%d lib=%d)\n",
                   deskAfterDone - deskBefore, (int)doneClip, (int)libUpdated);
        cleanup(); return false;
    }
    log += L"[PASS] Done updated both clipboard and Desktop PNG + library\n";

    // 3d. Filename collision avoidance
    std::wstring u1, u2;
    HANDLE h1 = INVALID_HANDLE_VALUE, h2 = INVALID_HANDLE_VALUE;
    bool uok = CreateUniqueFile(outDir, L"collision_test", L".png", u1, h1, err);
    if (h1 != INVALID_HANDLE_VALUE) CloseHandle(h1);
    uok = uok && CreateUniqueFile(outDir, L"collision_test", L".png", u2, h2, err);
    if (h2 != INVALID_HANDLE_VALUE) CloseHandle(h2);
    DeleteFileW(u1.c_str());
    DeleteFileW(u2.c_str());
    if (!uok || u1 == u2 || u2.find(L"(2)") == std::wstring::npos) {
        log += L"[FAIL] CreateUniqueFile collision avoidance failed\n"; cleanup(); return false;
    }
    log += L"[PASS] Filename collision avoidance verified\n";

    // Clear clipboard sentinel
    if (OpenClipboard(g.main)) { EmptyClipboard(); CloseClipboard(); }
    cleanup();
    return true;
}

void OverlayRenderToolbarPreview(const std::wstring& outPath) {
    Overlay o;
    o.vw = 680; o.vh = 260;
    o.virt = {0, 0, o.vw, o.vh};
    o.s = 1.0f;
    if (!o.orig.Create(o.vw, o.vh) || !o.dim.Create(o.vw, o.vh) || !o.mem.Create(o.vw, o.vh)) return;
    for (int y = 0; y < o.vh; y++) {
        for (int x = 0; x < o.vw; x++) {
            uint8_t r = (uint8_t)(232 - y / 8);
            uint8_t gg = (uint8_t)(236 - x / 20);
            uint8_t b = 244;
            uint32_t c = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)gg << 8) | b;
            o.orig.bits[(size_t)y * o.vw + x] = c;
            uint32_t dr = (r * 159) >> 8, dg = (gg * 159) >> 8, db = (b * 159) >> 8;
            o.dim.bits[(size_t)y * o.vw + x] = 0xFF000000u | (dr << 16) | (dg << 8) | db;
        }
    }
    g_ov = &o;
    o.st = OvState::Edit;
    o.sel = {90, 38, 590, 140};
    o.tool = TOOL_ARROW;
    o.selDirty = true;
    LayoutToolbar(&o);
    Render(&o, {0, 0, o.vw, o.vh});
    g_ov = nullptr;

    ::Image img;
    img.w = o.vw; img.h = o.vh;
    img.px.resize((size_t)o.vw * o.vh);
    for (size_t i = 0; i < img.px.size(); i++) img.px[i] = o.mem.bits[i] | 0xFF000000u;
    std::wstring err;
    WritePngFile(img, outPath, err);
}
#endif

#ifdef LUMINA_TEST
bool BenchShot(std::wstring& log) {
    if (!CreateMainWindow(SW_HIDE)) return false;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    auto now = [&] { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; };
    auto pump = [] { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } };
    auto mem = [] {
        struct { DWORD cb, faults; SIZE_T a[8], priv; } c{};  // PROCESS_MEMORY_COUNTERS_EX
        c.cb = sizeof(c);
        auto fn = reinterpret_cast<BOOL(WINAPI*)(HANDLE, void*, DWORD)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo")));
        fn(GetCurrentProcess(), &c, sizeof(c));
        return Fmt(L"private %d MB, working set %d MB", (int)(c.priv >> 20), (int)(c.a[1] >> 20));
    };
    log += L"before warm-up: " + mem() + L"\n";
    std::thread(WarmUpCapture).join();
    log += L"after warm-up: " + mem() + L"\n";
    RECT mon = MonitorRectFromPoint({400, 300});
    ::Image im;
    double t = 0;
    for (int k = 0; k < 4; k++) { t = now(); CaptureScreenRect(mon, im); log += Fmt(L"capture %dx%d: %.1f ms\n", im.w, im.h, now() - t); }
    for (int round = 0; round < 2; round++) {
        t = now(); StartOverlay(false, false, CapSource::Hotkey, nullptr); pump();
        log += Fmt(L"open overlay #%d: %.1f ms\n", round + 1, now() - t);
        if (!g_ov) return false;
        if (!round) Cancel(g_ov);
    }
    HWND h = g_ov->hwnd;
    auto run = [&](const wchar_t* name, POINT a, POINT b, int n) {
        double sum = 0, mx = 0;
        SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(a.x, a.y)); pump();
        for (int i = 1; i <= n; i++) {
            double q = now();
            SendMessageW(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(a.x + (b.x - a.x) * i / n, a.y + (b.y - a.y) * i / n));
            UpdateWindow(h); GdiFlush();
            q = now() - q; sum += q; mx = std::max(mx, q);
        }
        GdiFlush();  // partial repaints must leave exactly what one full repaint would
        size_t px = (size_t)g_ov->vw * g_ov->vh, diff = 0;
        std::vector<uint32_t> was(g_ov->mem.bits, g_ov->mem.bits + px);
        Render(g_ov, {0, 0, g_ov->vw, g_ov->vh}); GdiFlush();
        for (size_t i = 0; i < px; i++) diff += (was[i] ^ g_ov->mem.bits[i]) << 8 != 0;
        log += Fmt(L"[%d px differ from a full repaint] ", (int)diff);
        SendMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(b.x, b.y)); pump();
        log += Fmt(L"%s: avg %.1f ms, max %.1f ms\n", name, sum / n, mx);
    };
    run(L"drag selection", {100, 100}, {im.w - 200, im.h - 300}, 60);
    run(L"resize", {im.w - 200, im.h - 300}, {im.w - 100, im.h - 250}, 60);
    g_ov->tool = TOOL_PEN; Refresh(g_ov);
    run(L"pen", {300, 300}, {1200, 900}, 60);
    g_ov->tool = TOOL_ARROW; Refresh(g_ov);
    run(L"arrow", {1500, 900}, {700, 400}, 60);
    g_ov->tool = TOOL_MOSAIC; Refresh(g_ov);
    run(L"mosaic", {500, 1000}, {1400, 1500}, 60);
    GdiFlush();  // partial repaints must leave exactly what one full repaint would
    size_t n = (size_t)g_ov->vw * g_ov->vh, diff = 0;
    std::vector<uint32_t> a(g_ov->mem.bits, g_ov->mem.bits + n);
    Render(g_ov, {0, 0, g_ov->vw, g_ov->vh}); GdiFlush();
    for (size_t i = 0; i < n; i++) diff += (a[i] ^ g_ov->mem.bits[i]) << 8 != 0;
    log += Fmt(L"partial vs full repaint: %d different pixels\n", (int)diff);
    t = now(); Finish(g_ov, 1, false); log += Fmt(L"finish + copy: %.1f ms\n", now() - t);
    BenchHdrColor(log);
    g.quitting = true;
    DestroyWindow(g.main);
    return true;
}
#endif
