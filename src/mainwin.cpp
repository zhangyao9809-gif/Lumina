// Lumina — main window, 400px recording settings drawer, library, settings, system tray
#include "app.h"
#include <map>

using namespace Gdiplus;

static constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
static constexpr DWORD kDwmwaCaptionColor = 35;

enum Page { PAGE_HOME = 0, PAGE_LIB, PAGE_SETTINGS };

enum CtrlId {
    ID_NONE = 0,
    ID_NAV_HOME, ID_NAV_LIB, ID_NAV_SET,
    ID_TAB_SHOT, ID_TAB_REC,
    ID_CARD_REGION, ID_CARD_WINDOW, ID_CARD_FULL, ID_CARD_SCROLL,
    ID_CARD_REC_FULL, ID_CARD_REC_WIN, ID_CARD_REC_REG,
    ID_QUICK_SYSAUDIO, ID_QUICK_MIC, ID_OPEN_DRAWER,
    ID_LINK_ALL, ID_EMPTY_ACTION,
    // Drawer controls (200..219)
    ID_DRW_CLOSE = 200, ID_DRW_MODE_FULL, ID_DRW_MODE_WIN, ID_DRW_MODE_REG,
    ID_DRW_SYSAUDIO, ID_DRW_MIC,
    ID_DRW_QUALITY, ID_DRW_RES, ID_DRW_FPS, ID_DRW_START,
    ID_DRW_BACKDROP, ID_DRW_PANEL,
    // Library view (300..319)
    ID_LIB_BACK = 300, ID_LIB_DESKTOP,
    // Settings view (400..499)
    ID_SET_BACK = 400, ID_SET_PRESET_UI, ID_SET_PRESET_CLASSIC,
    ID_SET_HK0 = 410, // +0..+15 hotkey edit
    ID_SET_HK_CLR0 = 430, // +0..+15 hotkey clear
    ID_SET_Q0 = 450, ID_SET_Q1,
    ID_SET_R0, ID_SET_R1, ID_SET_R2,
    ID_SET_F30, ID_SET_F60,
    ID_SET_OPEN_DESK, ID_SET_PICK_DIR, ID_SET_TRAY, ID_SET_AUTOSTART, ID_SET_AUTOSAVE,
    // Recent / library tiles (1000..1999, strictly disjoint from all other IDs)
    ID_REC_0 = 1000,
    ID_REC_MAX = 1999,
};

struct Hit {
    int id = ID_NONE;
    RectF rc;
    std::wstring tip;
    bool focusable = true;
};

struct MainWin {
    HWND hwnd = nullptr;
    float s = 1.f;
    int cw = 1280, ch = 800;

    // navigation & state
    Page page = PAGE_HOME;
    int tab = 0;            // 0 = 截图, 1 = 录屏
    bool drawer = false;
    int hoverId = ID_NONE;
    int pressId = ID_NONE;
    int focusId = ID_NONE;
    bool focusVisible = false;
    int scrollY = 0, maxScroll = 0;

    // hotkey capture in settings
    int capHk = -1;
    std::wstring hkMsg;

    // mic meter
    int micLevel = 0;
    bool micMeterRunning = false;

    // animations (0..1)
    float tabAnim = 0.f;      // 0 = shot, 1 = rec
    float drawerAnim = 0.f;   // 0 = closed, 1 = open
    float drwModeAnim = 0.f;  // 0..2
    float swSysAnim = 1.f, swMicAnim = 0.f, swTrayAnim = 1.f, swAutoAnim = 0.f, swSaveAnim = 0.f;
    uint64_t lastQpc = 0;
    bool animTimer = false;

    // data & cached bitmaps
    std::vector<LibItem> recent;
    std::vector<LibItem> libAll;
    std::map<std::wstring, std::unique_ptr<Bitmap>> thumbCache;
    std::vector<Hit> hits;
    std::vector<Hit> baseHits;

    // backbuffer + cached base layer behind drawer
    HDC memDc = nullptr;
    HBITMAP memBmp = nullptr;
    HGDIOBJ memOld = nullptr;
    int bw = 0, bh = 0;

    HDC bgDc = nullptr;
    HBITMAP bgBmp = nullptr;
    HGDIOBJ bgOld = nullptr;
    int bgW = 0, bgH = 0;
    bool bgValid = false;

    // cached layout bounds for partial fast-path repaints
    RECT segRc{};
    RECT quickBarRc{};
    RECT genCardRc{};
    bool hasClipDirty = false;
    RECT clipDirty{};

    // tray & paint caching
    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    bool needRefresh = true;
    bool dirty = true;
    bool mouseTracked = false;
};

static MainWin g_mw;

static void SyncAnimTargets(bool snap = false) {
    if (snap) {
        g_mw.tabAnim = (float)g_mw.tab;
        g_mw.drawerAnim = g_mw.drawer ? 1.f : 0.f;
        g_mw.drwModeAnim = (float)g.s.recMode;
        g_mw.swSysAnim = g.s.sysAudio ? 1.f : 0.f;
        g_mw.swMicAnim = g.s.mic ? 1.f : 0.f;
        g_mw.swTrayAnim = g.s.closeToTray ? 1.f : 0.f;
        g_mw.swAutoAnim = g.s.autoStart ? 1.f : 0.f;
        g_mw.swSaveAnim = g.s.autoSave ? 1.f : 0.f;
        return;
    }
    if (!g_mw.animTimer && g_mw.hwnd) {
        g_mw.lastQpc = NowQpc100ns();
        SetTimer(g_mw.hwnd, 1, 10, nullptr);
        g_mw.animTimer = true;
    }
}

static bool StepVal(float& v, float target, float dt) {
    float diff = target - v;
    if (fabsf(diff) < 0.003f) { v = target; return false; }
    float rate = 1.f - expf(-dt / 0.042f); // smooth ~160ms ease-out
    v += diff * rate;
    if (fabsf(target - v) < 0.003f) { v = target; return false; }
    return true;
}

static void UpdateMicMeter() {
    bool want = g.s.mic && GetRecState() == RecState::Idle &&
                ((g_mw.page == PAGE_HOME && g_mw.tab == 1) || g_mw.drawer);
    if (want != g_mw.micMeterRunning) {
        g_mw.micMeterRunning = want;
        MicMeterEnable(want);
        if (!want) g_mw.micLevel = 0;
    }
}

static void ReloadLibrary() {
    g_mw.recent = LibList(4);
    g_mw.libAll = LibList(100);
    // Prune stale cache entries so memory stays bounded
    if (g_mw.thumbCache.size() > 140) g_mw.thumbCache.clear();
    g_mw.needRefresh = false;
}

static Bitmap* GetThumbBitmap(const LibItem& it) {
    std::wstring key = !it.thumb.empty() ? it.thumb : (it.type == 0 ? it.path : L"");
    if (key.empty()) return nullptr;
    auto found = g_mw.thumbCache.find(key);
    if (found != g_mw.thumbCache.end()) return found->second.get();
    ::Image img;
    Bitmap* bmp = nullptr;
    if (LoadImageFile(key, img, 480)) bmp = ImageToBitmap(img);
    g_mw.thumbCache[key].reset(bmp);
    return bmp;
}

static void AddHit(int id, RectF rc, const std::wstring& tip = L"", bool focusable = true) {
    g_mw.hits.push_back({id, rc, tip, focusable});
}

// =====================================================================================
// Drawing primitives for controls
// =====================================================================================
static Color Mix(uint32_t a, uint32_t b, float t) {
    auto ch = [&](int sh) { int x = a >> sh & 255, y = b >> sh & 255; return (BYTE)std::lround(x + (y - x) * t); };
    return Color(ch(16), ch(8), ch(0));
}

static void DrawSwitch(Graphics& gr, float x, float y, float s, float anim, bool enabled) {
    float w = 44 * s, h = 26 * s, r = h / 2;
    gfx::FillRound(gr, RectF(x, y, w, h), r, Mix(enabled ? 0xCFC6B4 : 0xE2DBCD, gfx::LEAF, anim));
    float pad = 2.5f * s, d = h - pad * 2;
    float kx = x + pad + (w - pad * 2 - d) * anim;
    float ky = y + pad;
        gfx::FillRound(gr, RectF(kx, ky, d, d), d / 2, gfx::C(gfx::SURFACE, enabled ? 255 : 220));
}

static void DrawMicBars(Graphics& gr, float x, float y, float s, int level, bool active) {
    float bw = 3 * s, gap = 2.5f * s;
    float heights[3] = {6 * s, 10 * s, 14 * s};
    int thresh[3] = {5, 25, 60};
    for (int i = 0; i < 3; i++) {
        bool lit = active && level >= thresh[i];
        Color c = lit ? gfx::C(gfx::LEAF) : gfx::C(gfx::INK, 48);
        float by = y + (14 * s - heights[i]);
        gfx::FillRound(gr, RectF(x + i * (bw + gap), by, bw, heights[i]), bw / 2, c);
    }
}

static void DrawThumbCard(Graphics& gr, const LibItem& it, RectF imgRc, float s, bool hover, bool focused) {
    gfx::FillRound(gr, imgRc, 16 * s, gfx::C(gfx::TRACK));

    GraphicsPath clip;
    gfx::RoundRectPath(clip, imgRc, 16 * s);
    GraphicsState st = gr.Save();
    gr.SetClip(&clip);

    Bitmap* bmp = GetThumbBitmap(it);
    if (bmp && bmp->GetWidth() > 0 && bmp->GetHeight() > 0) {
        float bw = (float)bmp->GetWidth(), bh = (float)bmp->GetHeight();
        float sc = std::max(imgRc.Width / bw, imgRc.Height / bh);
        float dw = bw * sc, dh = bh * sc;
        float dx = imgRc.X + (imgRc.Width - dw) / 2.f;
        float dy = imgRc.Y + (imgRc.Height - dh) / 2.f;
        gr.SetInterpolationMode(g_mw.animTimer ? InterpolationModeBilinear : InterpolationModeHighQualityBicubic);
        gr.DrawImage(bmp, RectF(dx, dy, dw, dh));
    } else {
        SolidBrush ground(gfx::C(it.type == 1 ? gfx::G_BLUSH : gfx::G_SAGE));
        gr.FillRectangle(&ground, imgRc);
        float in = 10 * s;
        gfx::DrawArt(gr, it.type == 1 ? gfx::A_REC_WINDOW : gfx::A_WINDOW,
                     RectF(imgRc.X + in, imgRc.Y + in, imgRc.Width - in * 2, imgRc.Height - in * 2));
    }

    if (it.type == 1 && bmp) {
        float pw = 28 * s;
        RectF pb(imgRc.X + (imgRc.Width - pw) / 2, imgRc.Y + (imgRc.Height - pw) / 2, pw, pw);
        gfx::FillRound(gr, pb, pw / 2, gfx::C(gfx::INK, 195));
        gfx::DrawIcon(gr, gfx::I_PLAY, pb.X + 5 * s, pb.Y + 4 * s, 18 * s, gfx::C(gfx::SURFACE));
    }
    gr.Restore(st);

    Color rim = focused ? gfx::C(gfx::ACCENT) : hover ? gfx::C(gfx::INK) : gfx::C(gfx::INK, 34);
    gfx::StrokeRound(gr, imgRc, 16 * s, rim, focused ? 2.f * s : hover ? 1.6f * s : 1.f);

    std::wstring meta;
    if (it.type == 1) {
        int m = it.duration / 60, sec = it.duration % 60;
        meta = Fmt(L"录屏 · %02d:%02d", m, sec);
    } else {
        meta = L"截图 · " + FormatClock(it.time, false);
    }
    gfx::Text(gr, meta, imgRc.X + 2 * s, imgRc.Y + imgRc.Height + 8 * s, 12.f * s, 500, gfx::C(gfx::MUTED), 0, 0,
              imgRc.Width);
}

static RECT ToClipRect(RectF r, float pad = 0.f) {
    return {(LONG)floorf(r.X - pad), (LONG)floorf(r.Y - pad),
            (LONG)ceilf(r.X + r.Width + pad), (LONG)ceilf(r.Y + r.Height + pad)};
}

 
static void DrawActionCard(Graphics& gr, int id, RectF r, gfx::Art art, uint32_t ground, const std::wstring& title,
                           const std::wstring& sub, bool subWarn, float s, bool recActive = false) {
    AddHit(id, r, title + L" · " + sub);
    if (!gr.IsVisible(r)) return;
    bool hov = g_mw.hoverId == id && !g_mw.drawer;
    bool foc = g_mw.focusVisible && g_mw.focusId == id;
    float rad = 20 * s;
    gfx::FillRound(gr, r, rad, gfx::C(recActive ? gfx::CLAY : ground));
    if (foc || hov || recActive) {
        float w = (foc ? 2.4f : 1.8f) * s;
        gfx::StrokeRound(gr, RectF(r.X + w / 2, r.Y + w / 2, r.Width - w, r.Height - w), rad - w / 2,
                         gfx::C(foc ? gfx::ACCENT : gfx::INK), w);
    }
    float textH = 62 * s;
    gfx::DrawArt(gr, art, RectF(r.X + 10 * s, r.Y + 12 * s, r.Width - 20 * s, r.Height - textH - 12 * s));
    gfx::Text(gr, title, r.X + 18 * s, r.Y + r.Height - textH + 5 * s, 17 * s, 600, gfx::C(gfx::INK));
    gfx::Text(gr, sub, r.X + 18 * s, r.Y + r.Height - textH + 31 * s, 12 * s, 400,
              subWarn ? gfx::C(gfx::DANGER) : gfx::C(recActive ? gfx::INK : 0x504C43), 0, 0, r.Width - 32 * s);
}

// =====================================================================================
// Layout + Painting
// =====================================================================================
static std::wstring QualityShortText() {
    std::wstring q = g.s.quality == 1 ? L"无损 AVI" : L"高清 MP4";
    std::wstring res = g.s.resolution == 0 ? L"原画" : (g.s.resolution == 1 ? L"1080p" : L"720p");
    return Fmt(L"%s · %s · %d fps", q.c_str(), res.c_str(), g.s.fps);
}

static void PaintTopNav(Graphics& gr, float W, float s) {
    float navH = 48 * s;
    SolidBrush bg(gfx::C(gfx::PAPER));
    gr.FillRectangle(&bg, 0.f, 0.f, W, navH);
    if (g_mw.scrollY > 0) {
        Pen hair(gfx::C(gfx::LINE), 1.f);
        gr.DrawLine(&hair, 0.f, navH - 0.5f, W, navH - 0.5f);
    }

    float padX = 24 * s;
    float brandW = gfx::TextWidth(gr, TT(L"Lumina"), 22 * s, gfx::SERIF) + 16 * s;
    RectF brandRc(padX - 8 * s, 8 * s, brandW, 32 * s);
    if (g_mw.hoverId == ID_NAV_HOME) gfx::FillRound(gr, brandRc, 8 * s, gfx::C(gfx::INK, 16));
    gfx::Text(gr, TT(L"Lumina"), padX, 7 * s, 22 * s, gfx::SERIF, gfx::C(gfx::INK));
    AddHit(ID_NAV_HOME, brandRc, L"返回首页");

    std::wstring sLib = L"素材库", sSet = L"设置";
    float wSet = gfx::TextWidth(gr, sSet, 14 * s, 500) + 20 * s;
    float wLib = gfx::TextWidth(gr, sLib, 14 * s, 500) + 20 * s;
    RectF setRc(W - padX - wSet, 9 * s, wSet, 30 * s);
    RectF libRc(setRc.X - 6 * s - wLib, 9 * s, wLib, 30 * s);

    auto drawNavBtn = [&](int id, RectF rc, const std::wstring& txt, bool active, const std::wstring& tip) {
        if (g_mw.hoverId == id && !active) gfx::FillRound(gr, rc, 8 * s, gfx::C(gfx::INK, 16));
        if (g_mw.focusVisible && g_mw.focusId == id) gfx::StrokeRound(gr, rc, 8 * s, gfx::C(gfx::ACCENT), 1.5f * s);
        if (active) gfx::Squiggle(gr, rc.X + 9 * s, rc.Y + rc.Height - 1 * s, rc.Width - 18 * s, s, gfx::C(gfx::CLAY));
        gfx::Text(gr, txt, rc.X + rc.Width / 2, rc.Y + (rc.Height - 14 * s * 1.32f) / 2, 14 * s,
                  active ? 600 : 500, gfx::C(gfx::INK), 1);
        AddHit(id, rc, tip);
    };
    drawNavBtn(ID_NAV_LIB, libRc, sLib, g_mw.page == PAGE_LIB, L"打开已保存的素材库");
    drawNavBtn(ID_NAV_SET, setRc, sSet, g_mw.page == PAGE_SETTINGS, L"打开快捷键与录屏设置");
}

static void PaintHome(Graphics& gr, float W, float H, float s) {
    float navH = 48 * s;
    float cw = std::min(880 * s, W - 64 * s);
    float x0 = (W - cw) / 2.f;

    // Hero: serif headline and mode switch on the left, illustration on the right. Shrinks with the window
    // (in steps, so the cached picture is not redrawn for every pixel of a resize)
    const float below = 440 * s;
    float room = H - navH - below;
    float heroH = std::clamp(floorf(room * 0.86f / (22 * s)) * 22 * s, 150 * s, 228 * s);
    float y = navH + std::max(6 * s, (room - heroH) * 0.4f);
    float heroPx = std::min(heroH * 0.235f, cw * 0.056f), lineH = heroPx * 1.3f;
    float segW = 200 * s, segH = 42 * s, pad = 4 * s;
    float textY = y + (heroH - lineH * 2 - 22 * s - segH) / 2;
    if (gr.IsVisible(RectF(0, y, W, heroH))) {
        gfx::Text(gr, TT(L"捕获屏幕上的一切，"), x0, textY, heroPx, gfx::SERIF, gfx::C(gfx::INK));
        gfx::Text(gr, TT(L"轻点一下就好。"), x0, textY + lineH, heroPx, gfx::SERIF, gfx::C(gfx::INK));
        float artW = heroH * 1.5f;
        gfx::DrawArt(gr, gfx::A_HERO, RectF(x0 + cw - artW, y, artW, heroH));
    }

    // Segmented control: 截图 | 录屏
    RectF segRc(x0, textY + lineH * 2 + 22 * s, segW, segH);
    g_mw.segRc = ToClipRect(segRc, 10 * s);
    if (gr.IsVisible(segRc)) {
        gfx::FillRound(gr, segRc, segH / 2, gfx::C(gfx::TRACK));
        float half = (segW - pad * 2) / 2.f, ph = segH - pad * 2, ty = segRc.Y + (segH - 15 * s * 1.32f) / 2;
        gfx::FillRound(gr, RectF(segRc.X + pad + half * g_mw.tabAnim, segRc.Y + pad, half, ph), ph / 2, gfx::C(gfx::INK));
        gfx::Text(gr, L"截图", segRc.X + pad + half / 2, ty, 15 * s, 600, Mix(gfx::SURFACE, gfx::MUTED, g_mw.tabAnim), 1);
        gfx::Text(gr, L"录屏", segRc.X + pad + half * 1.5f, ty, 15 * s, 600, Mix(gfx::MUTED, gfx::SURFACE, g_mw.tabAnim), 1);
    }
    {
        float half = (segW - pad * 2) / 2.f;
        AddHit(ID_TAB_SHOT, RectF(segRc.X + pad, segRc.Y + pad, half, segH - pad * 2), L"切换到截图模式");
        AddHit(ID_TAB_REC, RectF(segRc.X + pad + half, segRc.Y + pad, half, segH - pad * 2), L"切换到录屏模式");
    }
    y += heroH + 18 * s;

    // Cards
    if (g_mw.tab == 0) {
        g_mw.quickBarRc = {};
        float gap = 18 * s;
        float cardW = (cw - gap * 3) / 4.f;
        float cardH = 182 * s;
        struct CardDef { int id; gfx::Art art; uint32_t ground; const wchar_t* name; int hk; };
        const CardDef defs[4] = {
            {ID_CARD_REGION, gfx::A_REGION, gfx::G_SAGE, L"区域", HK_REGION},
            {ID_CARD_WINDOW, gfx::A_WINDOW, gfx::G_SKY, L"窗口", HK_WINDOW},
            {ID_CARD_FULL, gfx::A_FULL, gfx::G_BUTTER, L"全屏", HK_FULL},
            {ID_CARD_SCROLL, gfx::A_SCROLL, gfx::G_BLUSH, L"长截图", HK_SCROLL},
        };
        for (int i = 0; i < 4; i++) {
            bool warn = g.s.hk[defs[i].hk].vk != 0 && !g.hkOk[defs[i].hk];
            DrawActionCard(gr, defs[i].id, RectF(x0 + i * (cardW + gap), y, cardW, cardH), defs[i].art, defs[i].ground,
                           defs[i].name, HotkeyStatusText(defs[i].hk), warn, s);
        }
        y += cardH + 32 * s;
    } else {
        float gap = 18 * s;
        float cardW = (cw - gap * 2) / 3.f;
        float cardH = 168 * s;
        bool rec = GetRecState() != RecState::Idle;
        struct RecCard { int id; gfx::Art art; uint32_t ground; const wchar_t* name; int hk; };
        const RecCard cards[3] = {
            {ID_CARD_REC_FULL, gfx::A_REC_FULL, gfx::G_BLUSH, L"全屏录制", HK_RECORD},
            {ID_CARD_REC_WIN, gfx::A_REC_WINDOW, gfx::G_LILAC, L"窗口录制", HK_REC_WIN},
            {ID_CARD_REC_REG, gfx::A_REC_REGION, gfx::G_SAGE, L"区域录制", HK_REC_REG},
        };
        for (int i = 0; i < 3; i++) {
            bool active = rec && g.s.recMode == i;
            bool warn = !rec && g.s.hk[cards[i].hk].vk != 0 && !g.hkOk[cards[i].hk];
            DrawActionCard(gr, cards[i].id, RectF(x0 + i * (cardW + gap), y, cardW, cardH), cards[i].art, cards[i].ground,
                           active ? L"停止录制" : cards[i].name,
                           rec ? L"正在录制 · 点击停止" : HotkeyStatusText(cards[i].hk), warn, s, active);
        }
        y += cardH + 14 * s;

        // Synced quick settings strip
        float barH = 54 * s;
        RectF barRc(x0, y, cw, barH);
        g_mw.quickBarRc = ToClipRect(barRc, 14 * s);
        if (gr.IsVisible(RectF(barRc.X - 14 * s, barRc.Y - 10 * s, barRc.Width + 28 * s, barRc.Height + 24 * s))) {
            gfx::Panel(gr, barRc, 16 * s);

            float sx = x0 + 20 * s;
            float cy = y + barH / 2.f;

            // Sys audio toggle
            gfx::DrawIcon(gr, gfx::I_SPEAKER, sx, cy - 10 * s, 20 * s, gfx::C(gfx::INK));
            gfx::Text(gr, L"系统声音", sx + 26 * s, cy - 9 * s, 13 * s, 500, gfx::C(gfx::INK));
            float swX = sx + 86 * s;
            DrawSwitch(gr, swX, cy - 13 * s, s, g_mw.swSysAnim, true);
            sx = swX + 64 * s;

            // Mic toggle + level meter
            gfx::DrawIcon(gr, g.s.mic ? gfx::I_MIC : gfx::I_MIC_OFF, sx, cy - 10 * s, 20 * s,
                          g.s.mic ? gfx::C(gfx::INK) : gfx::C(gfx::MUTED));
            gfx::Text(gr, L"麦克风", sx + 26 * s, cy - 9 * s, 13 * s, 500, gfx::C(gfx::INK));
            DrawMicBars(gr, sx + 74 * s, cy - 7 * s, s, g_mw.micLevel, g.s.mic);
            float mSwX = sx + 98 * s;
            DrawSwitch(gr, mSwX, cy - 13 * s, s, g_mw.swMicAnim, true);

            // Open 400px recording settings drawer
            std::wstring qLbl = QualityShortText() + L"  ·  详细设置";
            float qw = gfx::TextWidth(gr, qLbl, 13 * s, 500) + 28 * s;
            RectF dRc(x0 + cw - qw - 14 * s, y + 10 * s, qw, barH - 20 * s);
            if (g_mw.hoverId == ID_OPEN_DRAWER) gfx::FillRound(gr, dRc, 10 * s, gfx::C(gfx::ACCENT, 18));
            gfx::Text(gr, qLbl, dRc.X + 10 * s, dRc.Y + (dRc.Height - 13 * s * 1.32f) / 2, 13 * s, 500, gfx::C(gfx::ACCENT));
            gfx::DrawIcon(gr, gfx::I_CHEVRON, dRc.X + dRc.Width - 18 * s, dRc.Y + (dRc.Height - 14 * s) / 2, 14 * s,
                          gfx::C(gfx::ACCENT), 1.6f);
        }
        {
            float sx = x0 + 20 * s;
            float swX = sx + 86 * s;
            AddHit(ID_QUICK_SYSAUDIO, RectF(sx - 6 * s, y + 6 * s, 140 * s, barH - 12 * s), L"切换系统声音采集");
            sx = swX + 64 * s;
            AddHit(ID_QUICK_MIC, RectF(sx - 6 * s, y + 6 * s, 152 * s, barH - 12 * s), L"切换麦克风采集");
            std::wstring qLbl = QualityShortText() + L"  ·  详细设置";
            float qw = gfx::TextWidth(gr, qLbl, 13 * s, 500) + 28 * s;
            RectF dRc(x0 + cw - qw - 14 * s, y + 10 * s, qw, barH - 20 * s);
            AddHit(ID_OPEN_DRAWER, dRc, L"展开 400px 录屏参数设置面板");
        }

        y += barH + 28 * s;
    }

    // Recent section
    if (gr.IsVisible(RectF(0, y - 8, W, H - y + 16))) {
        gfx::Text(gr, TT(L"最近"), x0, y - 3 * s, 23 * s, gfx::SERIF, gfx::C(gfx::INK));
        std::wstring allLbl = L"查看全部";
        float allW = gfx::TextWidth(gr, allLbl, 14 * s, 500) + 16 * s;
        RectF allRc(x0 + cw - allW, y + 2 * s, allW, 26 * s);
        if (g_mw.hoverId == ID_LINK_ALL) gfx::FillRound(gr, allRc, 8 * s, gfx::C(gfx::ACCENT, 16));
        gfx::Text(gr, allLbl, allRc.X + allRc.Width / 2, allRc.Y + 3 * s, 14 * s, 500, gfx::C(gfx::ACCENT), 1);
        AddHit(ID_LINK_ALL, allRc, L"进入素材库查看全部已保存截图和录屏");
        y += 38 * s;

        if (g_mw.recent.empty()) {
            float eh = 112 * s;
            RectF er(x0, y, cw, eh);
            gfx::Panel(gr, er, 20 * s);
            gfx::DrawArt(gr, gfx::A_EMPTY, RectF(x0 + 26 * s, y + 8 * s, 128 * s, eh - 16 * s));
            float tx = x0 + 178 * s;
            gfx::Text(gr, L"还没有保存过截图或录屏", tx, y + 32 * s, 15 * s, 600, gfx::C(gfx::INK));
            gfx::Text(gr, L"截图默认只复制到剪贴板。点「保存」，或在设置里打开「截图同时保存」，就会出现在这里。", tx,
                      y + 58 * s, 13 * s, 400, gfx::C(gfx::MUTED), 0, 0, x0 + cw - tx - 20 * s);
        } else {
            float tGap = 18 * s;
            float tw = (cw - tGap * 3) / 4.f;
            float th = tw * 0.62f;
            for (size_t i = 0; i < g_mw.recent.size() && i < 4; i++) {
                RectF tr(x0 + i * (tw + tGap), y, tw, th);
                int id = ID_REC_0 + (int)i;
                DrawThumbCard(gr, g_mw.recent[i], tr, s, g_mw.hoverId == id && !g_mw.drawer,
                              g_mw.focusVisible && g_mw.focusId == id);
                AddHit(id, RectF(tr.X, tr.Y, tr.Width, tr.Height + 28 * s),
                       L"左键打开，右键在文件夹中定位 · " + g_mw.recent[i].path);
            }
        }
    }
}

static void PaintDrawer(Graphics& gr, float W, float H, float s) {
    if (g_mw.drawerAnim <= 0.005f) return;
    float p = g_mw.drawerAnim;
    // Backdrop dim
    SolidBrush dim(gfx::C(gfx::INK, (int)std::lround(70 * p)));
    gr.FillRectangle(&dim, 0.f, 0.f, W, H);

    float dw = 400 * s;
    float dx = -dw * (1.f - p);
    RectF panel(dx, 0, dw, H);

    // Fast single-pass soft right-edge drop shadow (20x faster than 4 full-height GraphicsPaths)
    float shW = 24 * s;
    RectF shRc(dx + dw, 0.f, shW, H);
    LinearGradientBrush shBr(PointF(shRc.X, 0.f), PointF(shRc.X + shW, 0.f),
                             gfx::C(gfx::INK, (int)std::lround(44 * p)), Color(0, 0, 0, 0));
    gr.FillRectangle(&shBr, shRc);

    SolidBrush sheet(gfx::C(gfx::PAPER));
    gr.FillRectangle(&sheet, panel);
    Pen edge(gfx::C(gfx::LINE), 1.f);
    gr.DrawLine(&edge, dx + dw - 0.5f, 0.f, dx + dw - 0.5f, H);

    if (g_mw.drawer) {
        AddHit(ID_DRW_BACKDROP, RectF(dx + dw, 0, std::max(0.f, W - (dx + dw)), H), L"关闭面板", false);
        AddHit(ID_DRW_PANEL, panel, L"", false);
    }

    float pad = 28 * s;
    float x = dx + pad, iw = dw - pad * 2;
    float y = 32 * s;

    // Header: 录屏 34px/700 + close button
    gfx::Text(gr, TT(L"录屏"), x, y - 4 * s, 34 * s, gfx::SERIF, gfx::C(gfx::INK));
    RectF clRc(dx + dw - pad - 32 * s, y + 6 * s, 32 * s, 32 * s);
    if (g_mw.hoverId == ID_DRW_CLOSE) gfx::FillRound(gr, clRc, 16 * s, gfx::C(gfx::INK, 16));
    gfx::DrawIcon(gr, gfx::I_CLOSE, clRc.X + 7 * s, clRc.Y + 7 * s, 18 * s, gfx::C(gfx::MUTED), 1.7f);
    AddHit(ID_DRW_CLOSE, clRc, L"收起录屏面板");
    y += 58 * s;

    // Segmented mode: 全屏 | 窗口 | 区域
    float segH = 40 * s, sp = 4 * s;
    RectF segRc(x, y, iw, segH);
    gfx::FillRound(gr, segRc, segH / 2, gfx::C(gfx::TRACK));
    float mw = (iw - sp * 2) / 3.f;
    RectF mPill(x + sp + mw * g_mw.drwModeAnim, y + sp, mw, segH - sp * 2);
    gfx::FillRound(gr, mPill, mPill.Height / 2, gfx::C(gfx::INK));
    const wchar_t* modes[3] = {L"全屏", L"窗口", L"区域"};
    int modeIds[3] = {ID_DRW_MODE_FULL, ID_DRW_MODE_WIN, ID_DRW_MODE_REG};
    for (int i = 0; i < 3; i++) {
        RectF mr(x + sp + mw * i, y + sp, mw, segH - sp * 2);
        gfx::Text(gr, modes[i], mr.X + mw / 2, mr.Y + (mr.Height - 14 * s * 1.32f) / 2, 14 * s,
                  600, Mix(gfx::MUTED, gfx::SURFACE, std::max(0.f, 1 - fabsf(g_mw.drwModeAnim - i))), 1);
        AddHit(modeIds[i], mr, std::wstring(modes[i]) + L"录制");
    }
    y += segH + 24 * s;

    // Grouped options
    float rowH = 54 * s;
    int numRows = 4;
    RectF listRc(x, y, iw, rowH * numRows);
    gfx::Panel(gr, listRc, 16 * s);

    auto sep = [&](int idx) {
        Pen p(gfx::C(gfx::LINE), 1.f);
        gr.DrawLine(&p, x + 18 * s, y + idx * rowH, x + iw - 18 * s, y + idx * rowH);
    };

    // Row 0: 系统声音
    float ry = y;
    gfx::Text(gr, L"系统声音", x + 18 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    DrawSwitch(gr, x + iw - 18 * s - 44 * s, ry + (rowH - 26 * s) / 2, s, g_mw.swSysAnim, true);
    AddHit(ID_DRW_SYSAUDIO, RectF(x, ry, iw, rowH), L"录制电脑扬声器输出声音");
    sep(1);

    // Row 1: 麦克风 + level meter
    ry += rowH;
    gfx::Text(gr, L"麦克风", x + 18 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    float swX = x + iw - 18 * s - 44 * s;
    DrawMicBars(gr, swX - 28 * s, ry + (rowH - 14 * s) / 2, s, g_mw.micLevel, g.s.mic);
    DrawSwitch(gr, swX, ry + (rowH - 26 * s) / 2, s, g_mw.swMicAnim, true);
    AddHit(ID_DRW_MIC, RectF(x, ry, iw, rowH), L"录制默认麦克风输入");
    sep(2);

    // Row 2: 画质 (高清 MP4 / 无损 AVI)
    ry += rowH;
    gfx::Text(gr, L"画质", x + 18 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    std::wstring qVal = g.s.quality == 1 ? L"无损 (RGB24 AVI)" : L"高清 (MP4)";
    gfx::Text(gr, qVal, x + iw - 34 * s, ry + (rowH - 14 * s * 1.32f) / 2, 14 * s, 500, gfx::C(gfx::MUTED), 2);
    gfx::DrawIcon(gr, gfx::I_CHEVRON, x + iw - 28 * s, ry + (rowH - 14 * s) / 2, 14 * s, gfx::C(gfx::MUTED), 1.6f);
    AddHit(ID_DRW_QUALITY, RectF(x, ry, iw, rowH), L"点击切换：高清 (H.264 MP4) / 无损 (RGB24 AVI)");
    sep(3);

    // Row 3: 分辨率 · 帧率 (separate clickable halves so both are 1-click adjustable)
    ry += rowH;
    gfx::Text(gr, L"分辨率", x + 18 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    std::wstring resLbl = g.s.resolution == 0 ? L"原画" : (g.s.resolution == 1 ? L"1080p" : L"720p");
    std::wstring fpsLbl = Fmt(L"%d fps", g.s.fps);
    float fpsW = gfx::TextWidth(gr, fpsLbl, 14 * s, 500) + 18 * s;
    RectF fpsRc(x + iw - 14 * s - fpsW, ry + 11 * s, fpsW, 32 * s);
    gfx::FillRound(gr, fpsRc, 8 * s, gfx::C(gfx::INK, 16));
    gfx::Text(gr, fpsLbl, fpsRc.X + fpsRc.Width / 2, fpsRc.Y + (fpsRc.Height - 14 * s * 1.32f) / 2, 14 * s, 500,
              gfx::C(gfx::INK), 1);

    float resW = gfx::TextWidth(gr, resLbl, 14 * s, 500) + 20 * s;
    RectF resRc(fpsRc.X - 8 * s - resW, ry + 11 * s, resW, 32 * s);
    gfx::FillRound(gr, resRc, 8 * s, gfx::C(gfx::INK, 16));
    gfx::Text(gr, resLbl, resRc.X + resRc.Width / 2, resRc.Y + (resRc.Height - 14 * s * 1.32f) / 2, 14 * s, 500,
              gfx::C(gfx::INK), 1);
    AddHit(ID_DRW_RES, resRc, L"切换输出分辨率：原画 / 1080p / 720p（小区域不放大）");
    AddHit(ID_DRW_FPS, fpsRc, L"切换帧率：30 fps / 60 fps");

    y += rowH * numRows + 12 * s;
    std::wstring note = g.s.quality == 1
        ? L"无损：画面静止时占用很小，1080p 连续变化约 180 MB/秒"
        : L"Windows 原生 H.264 + AAC 编码，小区域不放大";
    gfx::Text(gr, note, x + 4 * s, y, 12 * s, 400, gfx::C(gfx::MUTED), 0, 0, iw - 8 * s);

    // Bottom primary button + hotkey label
    float btnH = 48 * s;
    float by = H - 36 * s - 24 * s - btnH;
    if (by < y + 36 * s) by = y + 36 * s;

    // Picture of the chosen mode, when the window is tall enough
    float picH = std::min(floorf((by - y - 62 * s) / (20 * s)) * 20 * s, 250 * s);
    if (picH >= 120 * s) {
        const gfx::Art arts[3] = {gfx::A_REC_FULL, gfx::A_REC_WINDOW, gfx::A_REC_REGION};
        const uint32_t grounds[3] = {gfx::G_BLUSH, gfx::G_LILAC, gfx::G_SAGE};
        int m = std::clamp(g.s.recMode, 0, 2);
        RectF pic(x, y + 34 * s, iw, picH);
        gfx::FillRound(gr, pic, 20 * s, gfx::C(grounds[m]));
        gfx::DrawArt(gr, arts[m], RectF(pic.X, pic.Y + 12 * s, pic.Width, pic.Height - 24 * s));
    }
    RectF btnRc(x, by, iw, btnH);
    bool hov = g_mw.hoverId == ID_DRW_START;
    bool rec = GetRecState() != RecState::Idle;
    uint32_t col = rec ? (hov ? 0x3A3833 : gfx::INK) : (hov ? gfx::ACCENT_HI : gfx::ACCENT);
    gfx::FillRound(gr, btnRc, btnH / 2, gfx::C(col));
    gfx::Text(gr, rec ? L"停止录制" : L"开始录制", btnRc.X + iw / 2,
              btnRc.Y + (btnH - 16 * s * 1.32f) / 2, 16 * s, 600, gfx::C(gfx::SURFACE), 1);
    AddHit(ID_DRW_START, btnRc, rec ? L"结束录制并保存" : L"按当前参数开始录制");

    int drwHk = (g.s.recMode == 1) ? HK_REC_WIN : (g.s.recMode == 2 ? HK_REC_REG : HK_RECORD);
    gfx::Text(gr, HotkeyStatusText(drwHk), x + iw / 2, by + btnH + 14 * s, 13 * s, 400,
              (!g.hkOk[drwHk] && g.s.hk[drwHk].vk) ? gfx::C(gfx::LIVE) : gfx::C(gfx::MUTED), 1);
}

static void PaintLibrary(Graphics& gr, float W, float H, float s) {
    float navH = 48 * s;
    float cw = std::min(960 * s, W - 64 * s);
    float x0 = W / 2 - cw / 2;

    GraphicsState st = gr.Save();
    gr.SetClip(RectF(0, navH, W, H - navH));
    float y = navH + 28 * s - (float)g_mw.scrollY;

    RectF backRc(x0 - 8 * s, y, 76 * s, 28 * s);
    if (g_mw.hoverId == ID_LIB_BACK) gfx::FillRound(gr, backRc, 8 * s, gfx::C(gfx::ACCENT, 14));
    gfx::Text(gr, L"‹ 返回", backRc.X + 8 * s, backRc.Y + 4 * s, 14 * s, 500, gfx::C(gfx::ACCENT));
    AddHit(ID_LIB_BACK, backRc, L"返回首页");

    y += 38 * s;
    gfx::Text(gr, g_mw.libAll.empty() ? TT(L"素材库") : Fmt(TT(L"素材库（%d）"), (int)g_mw.libAll.size()), x0, y - 6 * s, 34 * s, gfx::SERIF, gfx::C(gfx::INK));

    std::wstring openTxt = L"打开保存目录";
    float ow = gfx::TextWidth(gr, openTxt, 14 * s, 500) + 20 * s;
    RectF openRc(x0 + cw - ow, y + 6 * s, ow, 32 * s);
    if (g_mw.hoverId == ID_LIB_DESKTOP) gfx::FillRound(gr, openRc, 8 * s, gfx::C(gfx::ACCENT, 14));
    gfx::Text(gr, openTxt, openRc.X + openRc.Width / 2, openRc.Y + 6 * s, 14 * s, 500, gfx::C(gfx::ACCENT), 1);
    AddHit(ID_LIB_DESKTOP, openRc, L"在文件资源管理器中打开");

    y += 56 * s;
    if (g_mw.libAll.empty()) {
        RectF er(x0, y, cw, 330 * s);
        gfx::FillRound(gr, er, 24 * s, gfx::C(gfx::G_SAGE));
        gfx::DrawArt(gr, gfx::A_EMPTY, RectF(x0, y + 26 * s, cw, 186 * s));
        gfx::Text(gr, TT(L"素材库还是空的"), W / 2, y + 222 * s, 24 * s, gfx::SERIF, gfx::C(gfx::INK), 1);
        gfx::Text(gr, L"保存过的截图和录屏会记录在这里。", W / 2, y + 266 * s, 14 * s, 400, gfx::C(0x504C43), 1);
        g_mw.maxScroll = 0;
    } else {
        float gap = 18 * s;
        float tw = (cw - gap * 3) / 4.f;
        float th = tw * 0.62f;
        float rowH = th + 42 * s;
        for (size_t i = 0; i < g_mw.libAll.size(); i++) {
            int col = (int)(i % 4), row = (int)(i / 4);
            RectF tr(x0 + col * (tw + gap), y + row * rowH, tw, th);
            int id = ID_REC_0 + (int)i;
            if (tr.Y + rowH >= navH && tr.Y <= H) {
                DrawThumbCard(gr, g_mw.libAll[i], tr, s, g_mw.hoverId == id,
                              g_mw.focusVisible && g_mw.focusId == id);
                AddHit(id, RectF(tr.X, tr.Y, tr.Width, tr.Height + 28 * s),
                       L"左键打开，右键在文件夹中定位 · " + g_mw.libAll[i].path);
            }
        }
        int rows = ((int)g_mw.libAll.size() + 3) / 4;
        float contentEnd = y + g_mw.scrollY + rows * rowH + 40 * s;
        g_mw.maxScroll = std::max(0, (int)(contentEnd - H));
    }
    gr.Restore(st);
}

static void PaintSettings(Graphics& gr, float W, float H, float s) {
    float navH = 48 * s;
    float cw = std::min(760 * s, W - 64 * s);
    float x0 = W / 2 - cw / 2;

    GraphicsState st = gr.Save();
    gr.SetClip(RectF(0, navH, W, H - navH));
    float y = navH + 28 * s - (float)g_mw.scrollY;

    RectF backRc(x0 - 8 * s, y, 76 * s, 28 * s);
    if (g_mw.hoverId == ID_SET_BACK) gfx::FillRound(gr, backRc, 8 * s, gfx::C(gfx::ACCENT, 14));
    gfx::Text(gr, L"‹ 返回", backRc.X + 8 * s, backRc.Y + 4 * s, 14 * s, 500, gfx::C(gfx::ACCENT));
    AddHit(ID_SET_BACK, backRc, L"返回首页");
    y += 38 * s;

    gfx::Text(gr, TT(L"设置"), x0, y - 6 * s, 34 * s, gfx::SERIF, gfx::C(gfx::INK));
    y += 66 * s;

    // ---- Section 1: Hotkeys ----
    gfx::Text(gr, TT(L"全局快捷键"), x0, y - 3 * s, 20 * s, gfx::SERIF, gfx::C(gfx::INK));
    float p2W = 196 * s, p1W = 136 * s;
    RectF p2Rc(x0 + cw - p2W, y - 4 * s, p2W, 30 * s);
    RectF p1Rc(p2Rc.X - 8 * s - p1W, y - 4 * s, p1W, 30 * s);
    bool isClassic = (g.s.hk[HK_REGION].mods == (MOD_CONTROL | MOD_ALT) && g.s.hk[HK_REGION].vk == 'S' &&
                      g.s.hk[HK_FULL].mods == (MOD_CONTROL | MOD_ALT) && g.s.hk[HK_FULL].vk == 'F' &&
                      g.s.hk[HK_RECORD].mods == (MOD_CONTROL | MOD_ALT) && g.s.hk[HK_RECORD].vk == 'R');
    auto drawChip = [&](int id, RectF rc, const std::wstring& txt, bool act, const std::wstring& tip) {
        gfx::FillRound(gr, rc, 15 * s, gfx::C(act ? gfx::INK : gfx::SURFACE));
        if (!act) gfx::StrokeRound(gr, rc, 15 * s, gfx::C(g_mw.hoverId == id ? gfx::INK : 0xCFC6B4), 1.f);
        gfx::Text(gr, txt, rc.X + rc.Width / 2, rc.Y + (rc.Height - 12 * s * 1.32f) / 2, 12 * s, 500,
                  act ? gfx::C(gfx::SURFACE) : gfx::C(gfx::INK), 1);
        AddHit(id, rc, tip);
    };
    drawChip(ID_SET_PRESET_UI, p1Rc, L"UI 预设快捷键", !isClassic, L"恢复默认预设：Ctrl+Shift+A/W/F/L/R");
    drawChip(ID_SET_PRESET_CLASSIC, p2Rc, L"经典快捷键 (Ctrl+Alt+S/F/R)", isClassic,
             L"一键切换经典快捷键：Ctrl+Alt+S/F/R/P");
    y += 38 * s;

    if (!g_mw.hkMsg.empty()) {
        gfx::Text(gr, g_mw.hkMsg, x0, y - 4 * s, 12 * s, 500, gfx::C(gfx::DANGER));
        y += 22 * s;
    }

    float rowH = 52 * s;
    RectF hkCard(x0, y, cw, rowH * (int)HK_COUNT);
    gfx::Panel(gr, hkCard, 20 * s);
    const wchar_t* hkNames[HK_COUNT] = {
        L"区域截图", L"窗口截图", L"全屏截图", L"滚动长截图 / 完成",
        L"全屏录屏 / 停止", L"窗口录屏", L"区域录屏", L"暂停 / 继续录屏"
    };
    for (int i = 0; i < HK_COUNT; i++) {
        float ry = y + i * rowH;
        if (i > 0) {
            Pen p(gfx::C(gfx::LINE), 1.f);
            gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry);
        }
        gfx::Text(gr, hkNames[i], x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500,
                  gfx::C(gfx::INK));

        bool editing = g_mw.capHk == i;
        std::wstring val = editing ? L"请按下组合键 (Esc 取消)" : HotkeyText(g.s.hk[i]);
        bool conflict = !editing && i != HK_PAUSE && g.s.hk[i].vk != 0 && !g.hkOk[i];
        if (conflict) val += L" · 被占用";

        float bw = std::max(140 * s, gfx::TextWidth(gr, val, 13 * s, 500) + 28 * s);
        RectF clrRc(x0 + cw - 20 * s - 46 * s, ry + 11 * s, 46 * s, 30 * s);
        RectF btnRc(clrRc.X - 8 * s - bw, ry + 10 * s, bw, 32 * s);
        Color bg = editing ? gfx::C(gfx::ACCENT)
                 : conflict ? gfx::C(gfx::LIVE, 28)
                            : gfx::C(0xF3ECDF);
        gfx::FillRound(gr, btnRc, 10 * s, bg);
        gfx::Text(gr, val, btnRc.X + btnRc.Width / 2, btnRc.Y + (btnRc.Height - 13 * s * 1.32f) / 2, 13 * s, 500,
                  editing ? gfx::C(gfx::SURFACE) : (conflict ? gfx::C(gfx::DANGER) : gfx::C(gfx::INK)), 1);
        AddHit(ID_SET_HK0 + i, btnRc, L"点击后按下新组合键");

        if (g.s.hk[i].vk != 0 && !editing) {
            if (g_mw.hoverId == ID_SET_HK_CLR0 + i) gfx::FillRound(gr, clrRc, 8 * s, gfx::C(gfx::INK, 16));
            gfx::Text(gr, L"清除", clrRc.X + clrRc.Width / 2, clrRc.Y + (clrRc.Height - 12 * s * 1.32f) / 2, 12 * s, 500,
                      gfx::C(gfx::MUTED), 1);
            AddHit(ID_SET_HK_CLR0 + i, clrRc, L"取消此快捷键");
        }
    }
    y += rowH * (int)HK_COUNT + 32 * s;

    // ---- Section 2: Recording defaults ----
    gfx::Text(gr, TT(L"默认录屏规格"), x0, y - 3 * s, 20 * s, gfx::SERIF, gfx::C(gfx::INK));
    y += 34 * s;
    RectF recCard(x0, y, cw, rowH * 3 + 28 * s);
    gfx::Panel(gr, recCard, 20 * s);

    // Quality
    float ry = y;
    gfx::Text(gr, L"画质模式", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    drawChip(ID_SET_Q1, RectF(x0 + cw - 20 * s - 130 * s, ry + 11 * s, 130 * s, 30 * s), L"无损 (RGB24 AVI)",
             g.s.quality == 1, L"未压缩 RGB24 AVI + PCM 音轨，体积很大");
    drawChip(ID_SET_Q0, RectF(x0 + cw - 20 * s - 130 * s - 8 * s - 156 * s, ry + 11 * s, 156 * s, 30 * s),
             L"高清 (MP4)", g.s.quality == 0, L"使用 Windows 原生 H.264 + AAC 编码");

    // Resolution
    ry += rowH;
    { Pen p(gfx::C(gfx::LINE), 1.f); gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry); }
    gfx::Text(gr, L"分辨率", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    drawChip(ID_SET_R2, RectF(x0 + cw - 20 * s - 76 * s, ry + 11 * s, 76 * s, 30 * s), L"720p", g.s.resolution == 2, L"上限 1280×720，不放大");
    drawChip(ID_SET_R1, RectF(x0 + cw - 20 * s - 76 * s * 2 - 8 * s, ry + 11 * s, 76 * s, 30 * s), L"1080p", g.s.resolution == 1, L"上限 1920×1080，不放大");
    drawChip(ID_SET_R0, RectF(x0 + cw - 20 * s - 76 * s * 3 - 16 * s, ry + 11 * s, 76 * s, 30 * s), L"原画", g.s.resolution == 0, L"保持物理像素原分辨率");

    // FPS
    ry += rowH;
    { Pen p(gfx::C(gfx::LINE), 1.f); gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry); }
    gfx::Text(gr, L"帧率", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    drawChip(ID_SET_F60, RectF(x0 + cw - 20 * s - 80 * s, ry + 11 * s, 80 * s, 30 * s), L"60 fps", g.s.fps == 60, L"高流畅度 60 帧");
    drawChip(ID_SET_F30, RectF(x0 + cw - 20 * s - 168 * s, ry + 11 * s, 80 * s, 30 * s), L"30 fps", g.s.fps == 30, L"标准 30 帧");

    ry += rowH;
    std::wstring mfNote = MediaFoundationOk()
        ? L"系统 H.264 编码器可用。无损 AVI 每段最大 3.6 GB，超出后自动分段。"
        : L"当前系统没有可用的 H.264 编码器，请改用「无损 (RGB24 AVI)」录制。";
    gfx::Text(gr, mfNote, x0 + 20 * s, ry + 2 * s, 12 * s, 400, gfx::C(gfx::MUTED), 0, 0, cw - 40 * s);
    y += recCard.Height + 32 * s;

    // ---- Section 3: Storage & Behavior ----
    gfx::Text(gr, TT(L"存储与行为"), x0, y - 3 * s, 20 * s, gfx::SERIF, gfx::C(gfx::INK));
    y += 34 * s;
    RectF genCard(x0, y, cw, rowH * 4);
    g_mw.genCardRc = ToClipRect(genCard, 20 * s);
    gfx::Panel(gr, genCard, 20 * s);

    ry = y;
    gfx::Text(gr, L"保存目录", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    RectF openDir(x0 + cw - 20 * s - 64 * s, ry + 11 * s, 64 * s, 30 * s);
    RectF pickDir(openDir.X - 8 * s - 64 * s, ry + 11 * s, 64 * s, 30 * s);
    drawChip(ID_SET_OPEN_DESK, openDir, L"打开", false, L"打开保存目录");
    drawChip(ID_SET_PICK_DIR, pickDir, L"更改", false, L"选择截图和录屏的保存目录");
    gfx::Text(gr, SaveDir(), x0 + 104 * s, ry + (rowH - 13 * s * 1.32f) / 2, 13 * s, 400, gfx::C(gfx::MUTED), 0, 0,
              pickDir.X - (x0 + 114 * s));

    ry += rowH;
    { Pen p(gfx::C(gfx::LINE), 1.f); gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry); }
    gfx::Text(gr, L"截图同时保存", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    gfx::Text(gr, L"复制到剪贴板的同时，存一份 PNG 到保存目录", x0 + 132 * s, ry + (rowH - 12 * s * 1.32f) / 2, 12 * s, 400,
              gfx::C(gfx::MUTED), 0, 0, cw - 210 * s);
    DrawSwitch(gr, x0 + cw - 20 * s - 44 * s, ry + (rowH - 26 * s) / 2, s, g_mw.swSaveAnim, true);
    AddHit(ID_SET_AUTOSAVE, RectF(x0, ry, cw, rowH), L"截图完成后自动保存文件");

    ry += rowH;
    { Pen p(gfx::C(gfx::LINE), 1.f); gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry); }
    gfx::Text(gr, L"关闭窗口时隐藏到系统托盘", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    DrawSwitch(gr, x0 + cw - 20 * s - 44 * s, ry + (rowH - 26 * s) / 2, s, g_mw.swTrayAnim, true);
    AddHit(ID_SET_TRAY, RectF(x0, ry, cw, rowH), L"关闭主窗口时保持后台快捷键有效");

    ry += rowH;
    { Pen p(gfx::C(gfx::LINE), 1.f); gr.DrawLine(&p, x0 + 20 * s, ry, x0 + cw - 20 * s, ry); }
    gfx::Text(gr, L"开机自动启动", x0 + 20 * s, ry + (rowH - 15 * s * 1.32f) / 2, 15 * s, 500, gfx::C(gfx::INK));
    gfx::Text(gr, L"开机后静默驻留托盘，快捷键随时可用", x0 + 132 * s, ry + (rowH - 12 * s * 1.32f) / 2, 12 * s, 400,
              gfx::C(gfx::MUTED), 0, 0, cw - 210 * s);
    DrawSwitch(gr, x0 + cw - 20 * s - 44 * s, ry + (rowH - 26 * s) / 2, s, g_mw.swAutoAnim, true);
    AddHit(ID_SET_AUTOSTART, RectF(x0, ry, cw, rowH), L"开机后自动在系统托盘静默运行 Lumina");

    y += genCard.Height + 24 * s;
    gfx::Text(gr, L"Lumina v" APP_VERSION L" · 纯本地运行 · 无登录 / 无广告 / 无遥测 · 开机自启默认关闭",
              W / 2, y, 12 * s, 400, gfx::C(gfx::MUTED), 1);

    float contentEnd = y + g_mw.scrollY + 48 * s;
    g_mw.maxScroll = std::max(0, (int)(contentEnd - H));
    gr.Restore(st);
}

static void EnsureDib(HDC targetDc, HDC& dc, HBITMAP& bmp, HGDIOBJ& old, int& bw, int& bh, int W, int H) {
    if (dc && bw == W && bh == H) return;
    if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC(targetDc);
    bmp = CreateDIBSection(targetDc, &bi, DIB_RGB_COLORS, nullptr, nullptr, 0);
    old = SelectObject(dc, bmp);
    bw = W; bh = H;
}

static void FreeBackBuffers() {
    if (g_mw.memDc) { SelectObject(g_mw.memDc, g_mw.memOld); DeleteObject(g_mw.memBmp); DeleteDC(g_mw.memDc); g_mw.memDc = nullptr; }
    if (g_mw.bgDc) { SelectObject(g_mw.bgDc, g_mw.bgOld); DeleteObject(g_mw.bgBmp); DeleteDC(g_mw.bgDc); g_mw.bgDc = nullptr; }
    g_mw.bw = g_mw.bh = g_mw.bgW = g_mw.bgH = 0;
    g_mw.bgValid = false;
}

static void SetupGraphics(Graphics& gr) {
    gr.SetCompositingQuality(CompositingQualityHighSpeed);
    gr.SetSmoothingMode(SmoothingModeAntiAlias);
    gr.SetPixelOffsetMode(PixelOffsetModeHalf);
    gr.SetTextRenderingHint(gfx::TextHint(g_mw.s));
}

static void RenderToBuffer(HDC targetDc, int W, int H, float s, const RECT* clipRc = nullptr) {
    bool sizeChanged = (!g_mw.memDc || g_mw.bw != W || g_mw.bh != H);
    if (g_mw.needRefresh) { ReloadLibrary(); g_mw.bgValid = false; clipRc = nullptr; }
    if (sizeChanged) { g_mw.bgValid = false; clipRc = nullptr; }
    EnsureDib(targetDc, g_mw.memDc, g_mw.memBmp, g_mw.memOld, g_mw.bw, g_mw.bh, W, H);

    if (clipRc && !IsRectEmpty(clipRc)) {
        RECT c = {std::clamp<LONG>(clipRc->left, 0, W), std::clamp<LONG>(clipRc->top, 0, H),
                  std::clamp<LONG>(clipRc->right, 0, W), std::clamp<LONG>(clipRc->bottom, 0, H)};
        if (c.right > c.left && c.bottom > c.top) {
            std::vector<Hit> savedHits = std::move(g_mw.hits);
            g_mw.hits.clear();
            if (g_mw.page == PAGE_HOME && g_mw.drawerAnim > 0.005f && g_mw.bgValid && g_mw.bgDc) {
                BitBlt(g_mw.memDc, c.left, c.top, c.right - c.left, c.bottom - c.top,
                       g_mw.bgDc, c.left, c.top, SRCCOPY);
                Graphics gr(g_mw.memDc);
                SetupGraphics(gr);
                gr.SetClip(Rect(c.left, c.top, c.right - c.left, c.bottom - c.top));
                PaintDrawer(gr, (float)W, (float)H, s);
            } else {
                Graphics gr(g_mw.memDc);
                SetupGraphics(gr);
                gr.SetClip(Rect(c.left, c.top, c.right - c.left, c.bottom - c.top));
                SolidBrush bg(gfx::C(gfx::PAPER));
                gr.FillRectangle(&bg, (INT)c.left, (INT)c.top, (INT)(c.right - c.left), (INT)(c.bottom - c.top));
                if (g_mw.page == PAGE_HOME) PaintHome(gr, (float)W, (float)H, s);
                else if (g_mw.page == PAGE_LIB) PaintLibrary(gr, (float)W, (float)H, s);
                else PaintSettings(gr, (float)W, (float)H, s);
                if (c.top < (LONG)ceilf(50 * s)) PaintTopNav(gr, (float)W, s);
                if (g_mw.page == PAGE_HOME && g_mw.drawerAnim > 0.005f) PaintDrawer(gr, (float)W, (float)H, s);
            }
            g_mw.hits = std::move(savedHits);
            g_mw.dirty = false;
            g_mw.hasClipDirty = false;
            return;
        }
    }

    // Fast base-layer composition when drawer is visible/animating on Home
    if (g_mw.page == PAGE_HOME && g_mw.drawerAnim > 0.005f) {
        if (!g_mw.bgValid || !g_mw.bgDc || g_mw.bgW != W || g_mw.bgH != H) {
            EnsureDib(targetDc, g_mw.bgDc, g_mw.bgBmp, g_mw.bgOld, g_mw.bgW, g_mw.bgH, W, H);
            g_mw.hits.clear();
            Graphics bgr(g_mw.bgDc);
            SetupGraphics(bgr);
            bgr.Clear(gfx::C(gfx::PAPER));
            PaintHome(bgr, (float)W, (float)H, s);
            PaintTopNav(bgr, (float)W, s);
            g_mw.baseHits = g_mw.hits;
            g_mw.bgValid = true;
        }
        BitBlt(g_mw.memDc, 0, 0, W, H, g_mw.bgDc, 0, 0, SRCCOPY);
        g_mw.hits = g_mw.baseHits;
        Graphics gr(g_mw.memDc);
        SetupGraphics(gr);
        PaintDrawer(gr, (float)W, (float)H, s);
        g_mw.dirty = false;
        g_mw.hasClipDirty = false;
        return;
    }

    g_mw.bgValid = false;
    g_mw.hits.clear();
    Graphics gr(g_mw.memDc);
    SetupGraphics(gr);
    gr.Clear(gfx::C(gfx::PAPER));

    if (g_mw.page == PAGE_HOME) PaintHome(gr, (float)W, (float)H, s);
    else if (g_mw.page == PAGE_LIB) PaintLibrary(gr, (float)W, (float)H, s);
    else PaintSettings(gr, (float)W, (float)H, s);

    PaintTopNav(gr, (float)W, s);
    g_mw.dirty = false;
    g_mw.hasClipDirty = false;
}

static void RepaintNow(bool keepBg = false) {
    g_mw.dirty = true;
    g_mw.hasClipDirty = false;
    if (!keepBg) g_mw.bgValid = false;
    if (!g_mw.hwnd) return;
    InvalidateRect(g_mw.hwnd, nullptr, FALSE);
}

static void RepaintClip(const RECT& rc) {
    if (IsRectEmpty(&rc)) return;
    if (g_mw.dirty && !g_mw.hasClipDirty) {
        if (g_mw.hwnd) InvalidateRect(g_mw.hwnd, nullptr, FALSE);
        return;
    }
    if (g_mw.hasClipDirty) {
        UnionRect(&g_mw.clipDirty, &g_mw.clipDirty, &rc);
    } else {
        g_mw.clipDirty = rc;
        g_mw.hasClipDirty = true;
    }
    g_mw.dirty = true;
    if (g_mw.hwnd) InvalidateRect(g_mw.hwnd, &g_mw.clipDirty, FALSE);
}

// =====================================================================================
// Tray & Actions
// =====================================================================================
static void EnsureTrayIcon() {
    if (g_mw.trayAdded || !g_mw.hwnd) return;
    g_mw.nid = {};  // also re-run when Explorer restarts (TaskbarCreated)
    g_mw.nid.cbSize = sizeof(g_mw.nid);
    g_mw.nid.hWnd = g_mw.hwnd;
    g_mw.nid.uID = 1;
    g_mw.nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_mw.nid.uCallbackMessage = WM_APP_TRAY;
    g_mw.nid.hIcon = g.iconSmall ? g.iconSmall : LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_mw.nid.szTip, L"Lumina — 截图与录屏");
    g_mw.trayAdded = Shell_NotifyIconW(NIM_ADD, &g_mw.nid) != FALSE;
}

static void RemoveTrayIcon() {
    if (!g_mw.trayAdded) return;
    Shell_NotifyIconW(NIM_DELETE, &g_mw.nid);
    g_mw.trayAdded = false;
}

static void ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"显示 Lumina 主窗口");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 2, (L"区域截图\t" + HotkeyText(g.s.hk[HK_REGION])).c_str());
    AppendMenuW(m, MF_STRING, 3, (L"窗口截图\t" + HotkeyText(g.s.hk[HK_WINDOW])).c_str());
    AppendMenuW(m, MF_STRING, 4, (L"全屏截图\t" + HotkeyText(g.s.hk[HK_FULL])).c_str());
    AppendMenuW(m, MF_STRING, 11, (L"长截图\t" + HotkeyText(g.s.hk[HK_SCROLL])).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    bool rec = GetRecState() != RecState::Idle;
    if (rec) {
        AppendMenuW(m, MF_STRING, 5, (L"停止录屏\t" + HotkeyText(g.s.hk[HK_RECORD])).c_str());
        AppendMenuW(m, MF_STRING, 6, ((GetRecState() == RecState::Paused ? L"继续录屏\t" : L"暂停录屏\t") +
                                      HotkeyText(g.s.hk[HK_PAUSE])).c_str());
    } else {
        AppendMenuW(m, MF_STRING, 5, (L"全屏录屏\t" + HotkeyText(g.s.hk[HK_RECORD])).c_str());
        AppendMenuW(m, MF_STRING, 7, (L"窗口录屏\t" + HotkeyText(g.s.hk[HK_REC_WIN])).c_str());
        AppendMenuW(m, MF_STRING, 8, (L"区域录屏\t" + HotkeyText(g.s.hk[HK_REC_REG])).c_str());
    }
    int pins = PinCount();
    if (pins > 0) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 10, Fmt(L"销毁全部贴图 (%d)", pins).c_str());
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 9, L"退出 Lumina");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_mw.hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_mw.hwnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case 1: ShowMainWindow(); break;
    case 2: StartScreenshot(CapMode::Region, CapSource::Tray); break;
    case 3: StartScreenshot(CapMode::Window, CapSource::Tray); break;
    case 4: StartScreenshot(CapMode::Full, CapSource::Tray); break;
    case 5: RecordToggle(CapSource::Tray); break;
    case 6: RecordPauseToggle(); break;
    case 7: g.s.recMode = 1; RecordStart(1, CapSource::Tray); break;
    case 8: g.s.recMode = 2; RecordStart(2, CapSource::Tray); break;
    case 9:
        g.quitting = true;
        if (GetRecState() != RecState::Idle) RecordStop(0);
        DestroyWindow(g_mw.hwnd);
        break;
    case 10:
        PinDestroyAll();
        break;
    case 11: ScrollShotToggle(CapSource::Tray); break;
    }
}

static void ApplyAndSaveHotkeys() {
    SaveSettings();
    RegisterHotkeys(GetRecState() != RecState::Idle);
    RepaintNow();
}

static void PickSaveDir() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"选择保存目录");
    IShellItem* it = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(SaveDir().c_str(), nullptr, IID_PPV_ARGS(&it)))) {
        dlg->SetFolder(it);
        it->Release();
    }
    it = nullptr;
    PWSTR p = nullptr;
    if (SUCCEEDED(dlg->Show(g_mw.hwnd)) && SUCCEEDED(dlg->GetResult(&it)) &&
        SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
        g.s.saveDir = (DesktopDir() == p) ? L"" : p;
        CoTaskMemFree(p);
        SaveSettings();
        RepaintNow();
    }
    if (it) it->Release();
    dlg->Release();
}

static void ActivateControl(int id, bool rightClick) {
    if (id >= ID_REC_0 && id <= ID_REC_MAX) {
        int idx = id - ID_REC_0;
        const auto& vec = (g_mw.page == PAGE_LIB) ? g_mw.libAll : g_mw.recent;
        if (idx >= 0 && idx < (int)vec.size()) OpenInExplorer(vec[idx].path, rightClick);
        return;
    }
    if (rightClick) return;
    switch (id) {
    case ID_NAV_HOME: case ID_LIB_BACK: case ID_SET_BACK:
        g_mw.page = PAGE_HOME; g_mw.drawer = false; g_mw.capHk = -1; g_mw.scrollY = 0;
        SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); break;
    case ID_NAV_LIB: case ID_LINK_ALL:
        g_mw.page = PAGE_LIB; g_mw.drawer = false; g_mw.capHk = -1; g_mw.scrollY = 0;
        g_mw.needRefresh = true; SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); break;
    case ID_NAV_SET:
        g_mw.page = PAGE_SETTINGS; g_mw.drawer = false; g_mw.capHk = -1; g_mw.scrollY = 0; g_mw.hkMsg.clear();
        g.s.autoStart = GetAutoStartEnabled();
        SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); break;

    case ID_TAB_SHOT:
        if (g_mw.tab != 0) { g_mw.tab = 0; SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); }
        break;
    case ID_TAB_REC:
        if (g_mw.tab != 1) { g_mw.tab = 1; SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); }
        break;

    case ID_CARD_REGION: StartScreenshot(CapMode::Region, CapSource::Button); break;
    case ID_CARD_WINDOW: StartScreenshot(CapMode::Window, CapSource::Button); break;
    case ID_CARD_FULL:   StartScreenshot(CapMode::Full, CapSource::Button); break;
    case ID_CARD_SCROLL: ScrollShotToggle(CapSource::Button); break;

    case ID_CARD_REC_FULL:
        if (GetRecState() != RecState::Idle) RecordStop(0);
        else { g.s.recMode = 0; SaveSettings(); RecordStart(0, CapSource::Button); }
        break;
    case ID_CARD_REC_WIN:
        if (GetRecState() != RecState::Idle) RecordStop(0);
        else { g.s.recMode = 1; SaveSettings(); RecordStart(1, CapSource::Button); }
        break;
    case ID_CARD_REC_REG:
        if (GetRecState() != RecState::Idle) RecordStop(0);
        else { g.s.recMode = 2; SaveSettings(); RecordStart(2, CapSource::Button); }
        break;

    case ID_QUICK_SYSAUDIO: case ID_DRW_SYSAUDIO:
        g.s.sysAudio = !g.s.sysAudio; SaveSettings(); SyncAnimTargets(); RepaintNow(); break;
    case ID_QUICK_MIC: case ID_DRW_MIC:
        g.s.mic = !g.s.mic; SaveSettings(); SyncAnimTargets(); UpdateMicMeter(); RepaintNow(); break;
    case ID_OPEN_DRAWER:
        g_mw.drawer = true; SyncAnimTargets(); UpdateMicMeter(); RepaintNow(true); break;
    case ID_DRW_CLOSE: case ID_DRW_BACKDROP:
        g_mw.drawer = false; SyncAnimTargets(); UpdateMicMeter(); RepaintNow(true); break;
    case ID_DRW_PANEL:
        break; // absorb clicks on drawer whitespace
    case ID_DRW_MODE_FULL: g.s.recMode = 0; SaveSettings(); SyncAnimTargets(); RepaintNow(true); break;
    case ID_DRW_MODE_WIN:  g.s.recMode = 1; SaveSettings(); SyncAnimTargets(); RepaintNow(true); break;
    case ID_DRW_MODE_REG:  g.s.recMode = 2; SaveSettings(); SyncAnimTargets(); RepaintNow(true); break;
    case ID_DRW_QUALITY:
        g.s.quality = (g.s.quality + 1) % 2; SaveSettings(); RepaintNow(); break;
    case ID_DRW_RES:
        g.s.resolution = (g.s.resolution + 1) % 3; SaveSettings(); RepaintNow(); break;
    case ID_DRW_FPS:
        g.s.fps = (g.s.fps == 30) ? 60 : 30; SaveSettings(); RepaintNow(); break;
    case ID_DRW_START:
        if (GetRecState() != RecState::Idle) { RecordStop(0); }
        else { g_mw.drawer = false; SyncAnimTargets(true); UpdateMicMeter(); RecordStart(g.s.recMode, CapSource::Button); }
        break;

    case ID_LIB_DESKTOP: case ID_SET_OPEN_DESK:
        OpenInExplorer(SaveDir(), false); break;
    case ID_SET_PICK_DIR: PickSaveDir(); break;
    case ID_SET_AUTOSAVE:
        g.s.autoSave = !g.s.autoSave; SaveSettings(); SyncAnimTargets(); RepaintNow(); break;
    case ID_SET_PRESET_UI:
        PresetHotkeys(false); g_mw.capHk = -1; g_mw.hkMsg.clear(); ApplyAndSaveHotkeys();
        ShowToast(L"已恢复 UI 默认快捷键"); break;
    case ID_SET_PRESET_CLASSIC:
        PresetHotkeys(true); g_mw.capHk = -1; g_mw.hkMsg.clear(); ApplyAndSaveHotkeys();
        ShowToast(L"已切换经典快捷键 (Ctrl+Alt+S/F/R/P)"); break;
    case ID_SET_Q0: g.s.quality = 0; SaveSettings(); RepaintNow(); break;
    case ID_SET_Q1: g.s.quality = 1; SaveSettings(); RepaintNow(); break;
    case ID_SET_R0: g.s.resolution = 0; SaveSettings(); RepaintNow(); break;
    case ID_SET_R1: g.s.resolution = 1; SaveSettings(); RepaintNow(); break;
    case ID_SET_R2: g.s.resolution = 2; SaveSettings(); RepaintNow(); break;
    case ID_SET_F30: g.s.fps = 30; SaveSettings(); RepaintNow(); break;
    case ID_SET_F60: g.s.fps = 60; SaveSettings(); RepaintNow(); break;
    case ID_SET_TRAY:
        g.s.closeToTray = !g.s.closeToTray; SaveSettings(); SyncAnimTargets(); RepaintNow(); break;
    case ID_SET_AUTOSTART: {
        bool target = !g.s.autoStart;
        std::wstring err;
        if (SetAutoStartEnabled(target, &err)) {
            g.s.autoStart = target;
            SyncAnimTargets();
            RepaintNow();
            ShowToast(target ? L"已开启开机自动启动（开机后静默驻留托盘）" : L"已关闭开机自动启动");
        } else {
            ShowToast(L"设置开机自启失败：" + err, true);
        }
        break;
    }
    default:
        if (id >= ID_SET_HK0 && id < ID_SET_HK0 + (int)HK_COUNT) {
            g_mw.capHk = (g_mw.capHk == id - ID_SET_HK0) ? -1 : (id - ID_SET_HK0);
            g_mw.hkMsg.clear();
            RepaintNow();
        } else if (id >= ID_SET_HK_CLR0 && id < ID_SET_HK_CLR0 + (int)HK_COUNT) {
            int idx = id - ID_SET_HK_CLR0;
            g.s.hk[idx] = {0, 0};
            g_mw.capHk = -1;
            g_mw.hkMsg.clear();
            ApplyAndSaveHotkeys();
        }
        break;
    }
}

static int HitTest(POINT p) {
    // Search in reverse draw order so drawer controls sit above home controls
    for (auto it = g_mw.hits.rbegin(); it != g_mw.hits.rend(); ++it) {
        if (it->rc.Contains((REAL)p.x, (REAL)p.y)) return it->id;
    }
    return ID_NONE;
}

static bool FindHitRect(int id, RECT& out, float pad) {
    if (id == ID_NONE) return false;
    for (auto it = g_mw.hits.rbegin(); it != g_mw.hits.rend(); ++it) {
        if (it->id == id) {
            out = ToClipRect(it->rc, pad);
            return true;
        }
    }
    return false;
}

static bool HandleHotkeyCaptureKey(WPARAM vk) {
    if (g_mw.capHk < 0) return false;
    if (vk == VK_ESCAPE) { g_mw.capHk = -1; g_mw.hkMsg.clear(); RepaintNow(); return true; }
    if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return true;
    UINT mods = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
    if (mods == 0 && !(vk >= VK_F1 && vk <= VK_F24) && vk != VK_SNAPSHOT) {
        g_mw.hkMsg = L"请至少搭配 Ctrl、Alt 或 Shift 修饰键（或使用 F1–F24 / PrtSc）";
        RepaintNow();
        return true;
    }
    HotkeyDef cand{mods, (UINT)vk};
    for (int i = 0; i < HK_COUNT; i++) {
        if (i != g_mw.capHk && g.s.hk[i].vk == cand.vk && g.s.hk[i].mods == cand.mods) {
            g_mw.hkMsg = L"组合键与已有快捷键冲突：" + HotkeyText(cand);
            RepaintNow();
            return true;
        }
    }
    int idx = g_mw.capHk;
    g.s.hk[idx] = cand;
    g_mw.capHk = -1;
    g_mw.hkMsg.clear();
    ApplyAndSaveHotkeys();
    if (idx != HK_PAUSE && !g.hkOk[idx]) {
        g_mw.hkMsg = HotkeyText(cand) + L" 已被系统或其他应用占用，未能全局生效";
        RepaintNow();
    }
    return true;
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbarCreated && g_mw.trayAdded) {
        g_mw.trayAdded = false;
        EnsureTrayIcon();
        return 0;
    }
    switch (m) {
    case WM_RENDERFORMAT: ClipboardRenderPng((UINT)w); return 0;
    case WM_RENDERALLFORMATS: ClipboardRenderAll(h); return 0;
    case WM_ENDSESSION:  // shutdown / sign-out: finish the video file before the process is killed
        if (w) {
            g.quitting = true;
            if (GetRecState() != RecState::Idle) RecordStop(0);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        int W = std::max(1, (int)(rc.right - rc.left));
        int H = std::max(1, (int)(rc.bottom - rc.top));
        if (g_mw.dirty || g_mw.needRefresh || !g_mw.memDc || g_mw.bw != W || g_mw.bh != H) {
            const RECT* clip = (g_mw.hasClipDirty && !g_mw.needRefresh && g_mw.memDc && g_mw.bw == W && g_mw.bh == H)
                                   ? &g_mw.clipDirty : nullptr;
            RenderToBuffer(dc, W, H, g_mw.s, clip);
        }
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top,
               ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top,
               g_mw.memDc, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SHOWWINDOW:
        if (w) { RepaintNow(); }
        break;
    case WM_ACTIVATE:
        if (LOWORD(w) != WA_INACTIVE) InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_SIZE:
        g_mw.cw = LOWORD(l); g_mw.ch = HIWORD(l);
        RepaintNow();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = (LONG)(900 * g_mw.s);
        mm->ptMinTrackSize.y = (LONG)(620 * g_mw.s);
        return 0;
    }
    case WM_DPICHANGED: {
        UINT dpi = HIWORD(w);
        g_mw.s = std::max(1.f, dpi / 96.f);
        RECT* nr = (RECT*)l;
        SetWindowPos(h, nullptr, nr->left, nr->top, nr->right - nr->left, nr->bottom - nr->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        RepaintNow();
        return 0;
    }
    case WM_TIMER:
        if (w == 1) {
            uint64_t now = NowQpc100ns();
            float dt = (g_mw.lastQpc && now > g_mw.lastQpc)
                           ? std::clamp((now - g_mw.lastQpc) / 10000000.f, 0.001f, 0.05f)
                           : 0.016f;
            g_mw.lastQpc = now;
            float pTab = g_mw.tabAnim, pDrw = g_mw.drawerAnim, pMode = g_mw.drwModeAnim;
            float pSys = g_mw.swSysAnim, pMic = g_mw.swMicAnim, pTray = g_mw.swTrayAnim, pAuto = g_mw.swAutoAnim, pSave = g_mw.swSaveAnim;
            bool more = false;
            more |= StepVal(g_mw.tabAnim, (float)g_mw.tab, dt);
            more |= StepVal(g_mw.drawerAnim, g_mw.drawer ? 1.f : 0.f, dt);
            more |= StepVal(g_mw.drwModeAnim, (float)g.s.recMode, dt);
            more |= StepVal(g_mw.swSysAnim, g.s.sysAudio ? 1.f : 0.f, dt);
            more |= StepVal(g_mw.swMicAnim, g.s.mic ? 1.f : 0.f, dt);
            more |= StepVal(g_mw.swTrayAnim, g.s.closeToTray ? 1.f : 0.f, dt);
            more |= StepVal(g_mw.swAutoAnim, g.s.autoStart ? 1.f : 0.f, dt);
            more |= StepVal(g_mw.swSaveAnim, g.s.autoSave ? 1.f : 0.f, dt);
            if (!more) { KillTimer(h, 1); g_mw.animTimer = false; }

            bool chTab = (g_mw.tabAnim != pTab), chDrw = (g_mw.drawerAnim != pDrw),
                 chMode = (g_mw.drwModeAnim != pMode), chSys = (g_mw.swSysAnim != pSys),
                 chMic = (g_mw.swMicAnim != pMic), chTray = (g_mw.swTrayAnim != pTray),
                 chAuto = (g_mw.swAutoAnim != pAuto) || (g_mw.swSaveAnim != pSave);

            if (chDrw) {
                // Uses cached base layer (bgDc): ~1.5ms per frame for silky 60fps drawer slide
                RepaintNow(g_mw.drawerAnim > 0.005f);
            } else if (g_mw.page == PAGE_HOME && g_mw.drawerAnim > 0.005f && (chMode || chSys || chMic)) {
                RECT dr = {0, 0, (LONG)ceilf(410 * g_mw.s), g_mw.ch};
                RepaintClip(dr);
            } else if (g_mw.page == PAGE_HOME && g_mw.drawerAnim <= 0.005f && (chTab || chSys || chMic)) {
                RECT u{};
                if (chTab && !IsRectEmpty(&g_mw.segRc)) UnionRect(&u, &u, &g_mw.segRc);
                if ((chSys || chMic) && !IsRectEmpty(&g_mw.quickBarRc)) UnionRect(&u, &u, &g_mw.quickBarRc);
                if (!IsRectEmpty(&u)) RepaintClip(u);
                else RepaintNow();
            } else if (g_mw.page == PAGE_SETTINGS && (chTray || chAuto) && !IsRectEmpty(&g_mw.genCardRc)) {
                RepaintClip(g_mw.genCardRc);
            } else {
                RepaintNow(g_mw.drawerAnim > 0.005f);
            }
            UpdateWindow(h);
        }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int id = HitTest(p);
        if (id != g_mw.hoverId) {
            int oldId = g_mw.hoverId;
            g_mw.hoverId = id;
            RECT r1{}, r2{}, u{};
            float pad = 22 * g_mw.s;
            bool h1 = FindHitRect(oldId, r1, pad);
            bool h2 = FindHitRect(id, r2, pad);
            if (h1 && h2) UnionRect(&u, &r1, &r2);
            else if (h1) u = r1;
            else if (h2) u = r2;
            if (!IsRectEmpty(&u)) RepaintClip(u);
            else RepaintNow(g_mw.drawerAnim > 0.005f);
        }
        if (!g_mw.mouseTracked) {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
            g_mw.mouseTracked = TrackMouseEvent(&tme) != FALSE;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_mw.mouseTracked = false;
        if (g_mw.hoverId != ID_NONE) {
            RECT r1{};
            int oldId = g_mw.hoverId;
            g_mw.hoverId = ID_NONE;
            if (FindHitRect(oldId, r1, 22 * g_mw.s)) RepaintClip(r1);
            else RepaintNow(g_mw.drawerAnim > 0.005f);
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            bool hand = (g_mw.hoverId != ID_NONE && g_mw.hoverId != ID_DRW_BACKDROP && g_mw.hoverId != ID_DRW_PANEL);
            SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        g_mw.focusVisible = false;
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        g_mw.pressId = HitTest(p);
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONUP: {
        ReleaseCapture();
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int upId = HitTest(p);
        int pid = g_mw.pressId;
        g_mw.pressId = ID_NONE;
        if (upId != ID_NONE && upId == pid) ActivateControl(upId, false);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int id = HitTest(p);
        if (id >= ID_REC_0 && id <= ID_REC_MAX) ActivateControl(id, true);
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (g_mw.page == PAGE_LIB || g_mw.page == PAGE_SETTINGS) {
            int delta = GET_WHEEL_DELTA_WPARAM(w);
            int next = std::clamp(g_mw.scrollY - delta / 2, 0, g_mw.maxScroll);
            if (next != g_mw.scrollY) { g_mw.scrollY = next; RepaintNow(); }
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (HandleHotkeyCaptureKey(w)) return 0;
        if (w == VK_ESCAPE) {
            if (g_mw.drawer) { ActivateControl(ID_DRW_CLOSE, false); return 0; }
            if (g_mw.page != PAGE_HOME) { ActivateControl(ID_NAV_HOME, false); return 0; }
        }
        if (w == VK_TAB) {
            std::vector<int> fids;
            for (auto& hit : g_mw.hits) if (hit.focusable) fids.push_back(hit.id);
            if (!fids.empty()) {
                bool back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                int cur = -1;
                for (size_t i = 0; i < fids.size(); i++) if (fids[i] == g_mw.focusId) { cur = (int)i; break; }
                int next = (cur < 0) ? (back ? (int)fids.size() - 1 : 0)
                                     : (cur + (back ? -1 : 1) + (int)fids.size()) % (int)fids.size();
                g_mw.focusId = fids[next];
                g_mw.focusVisible = true;
                RepaintNow();
            }
            return 0;
        }
        if ((w == VK_RETURN || w == VK_SPACE) && g_mw.focusVisible && g_mw.focusId != ID_NONE) {
            ActivateControl(g_mw.focusId, false);
            return 0;
        }
        break;
    case WM_HOTKEY:
        switch ((int)w - 100) {
        case HK_REGION:  StartScreenshot(CapMode::Region, CapSource::Hotkey); break;
        case HK_WINDOW:  StartScreenshot(CapMode::Window, CapSource::Hotkey); break;
        case HK_FULL:    StartScreenshot(CapMode::Full, CapSource::Hotkey); break;
        case HK_SCROLL:  ScrollShotToggle(CapSource::Hotkey); break;
        case HK_RECORD:  RecordToggle(CapSource::Hotkey); break;
        case HK_REC_WIN:
            if (GetRecState() != RecState::Idle) RecordStop(0);
            else { g.s.recMode = 1; RecordStart(1, CapSource::Hotkey); }
            break;
        case HK_REC_REG:
            if (GetRecState() != RecState::Idle) RecordStop(0);
            else { g.s.recMode = 2; RecordStart(2, CapSource::Hotkey); }
            break;
        case HK_PAUSE:   RecordPauseToggle(); break;
        }
        return 0;
    case WM_APP_TRAY:
        if (l == WM_LBUTTONDBLCLK || l == WM_LBUTTONUP) ShowMainWindow();
        else if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) ShowTrayMenu();
        return 0;
    case WM_APP_SHOW:
        ShowMainWindow();
        return 0;
    case WM_APP_REC_DONE:
        OnRecDone(l);
        return 0;
    case WM_APP_REC_STOPREQ:
        RecordStop((int)w);
        return 0;
    case WM_APP_REFRESH:
        MainRefresh();
        return 0;
    case WM_APP_MICLEVEL:
        MainNotifyMicLevel((int)w);
        return 0;
    case WM_APP_TOAST: {
        auto* p = (std::wstring*)l;
        if (p) {
            if (!p->empty()) ShowToast(p->substr(1), (*p)[0] == L'!');
            delete p;
        }
        return 0;
    }
    case WM_CLOSE:
        if (g.s.closeToTray && !g.quitting) {
            ShowWindow(h, SW_HIDE);
            if (!g.s.trayHintShown) {
                g.s.trayHintShown = true;
                SaveSettings();
                ShowToast(L"Lumina 已最小化到系统托盘，全局快捷键继续生效");
            }
            return 0;
        }
        g.quitting = true;
        if (GetRecState() != RecState::Idle) RecordStop(0);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PinDestroyAll();
        MicMeterEnable(false);
        UnregisterHotkeys();
        RemoveTrayIcon();
        FreeBackBuffers();
        g.main = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

bool CreateMainWindow(int nShow) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainProc;
    wc.hInstance = g.hinst;
    wc.lpszClassName = L"ShiPingMain";
    wc.hIcon = g.iconBig;
    wc.hIconSm = g.iconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(0xF6, 0xF1, 0xE6));
    RegisterClassExW(&wc);

    POINT cp;
    GetCursorPos(&cp);
    RECT work = MonitorRectFromPoint(cp, true);
    float s = std::max(1.f, DpiForPoint(cp) / 96.f);
    g_mw.s = s;
    int ww = std::min((int)std::lround(1280 * s), (int)(work.right - work.left - 32));
    int wh = std::min((int)std::lround(800 * s), (int)(work.bottom - work.top - 32));
    RECT wr = {0, 0, ww, wh};
    AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
    int winW = wr.right - wr.left, winH = wr.bottom - wr.top;
    int x = work.left + ((work.right - work.left) - winW) / 2;
    int y = work.top + ((work.bottom - work.top) - winH) / 2;

    g.main = CreateWindowExW(0, wc.lpszClassName, L"Lumina", WS_OVERLAPPEDWINDOW,
                             x, y, winW, winH, nullptr, nullptr, g.hinst, nullptr);
    if (!g.main) return false;
    g_mw.hwnd = g.main;
    g_mw.cw = ww; g_mw.ch = wh;

    BOOL dark = FALSE;
    DwmSetWindowAttribute(g.main, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
    COLORREF capCol = RGB(0xF6, 0xF1, 0xE6);
    DwmSetWindowAttribute(g.main, kDwmwaCaptionColor, &capCol, sizeof(capCol));

    SyncAnimTargets(true);
    EnsureTrayIcon();
    ShowWindow(g.main, nShow);
    UpdateWindow(g.main);
    return true;
}

void MainRefresh() {
    g_mw.needRefresh = true;
    UpdateMicMeter();
    RepaintNow();
}

void MainNotifyMicLevel(int level) {
    if (level != g_mw.micLevel) {
        g_mw.micLevel = level;
        if (g_mw.page == PAGE_HOME && g_mw.drawerAnim > 0.005f) {
            RECT dr = {0, 0, (LONG)ceilf(410 * g_mw.s), g_mw.ch};
            RepaintClip(dr);
        } else if (g_mw.page == PAGE_HOME && g_mw.tab == 1 && !IsRectEmpty(&g_mw.quickBarRc)) {
            RepaintClip(g_mw.quickBarRc);
        }
    }
}

void MainReleaseCaches() { g_mw.thumbCache.clear(); }

bool MainIsCapturingHotkey() { return g_mw.capHk >= 0; }

void ShowMainWindow() {
    if (!g.main) return;
    SetCloak(g.main, false);
    g_mw.dirty = true;
    g_mw.hasClipDirty = false;
    g_mw.bgValid = false;
    if (IsIconic(g.main)) ShowWindow(g.main, SW_RESTORE);
    else ShowWindow(g.main, SW_SHOW);
    RedrawWindow(g.main, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_FRAME | RDW_ALLCHILDREN);
    SetForegroundWindow(g.main);
}

// Verify drawer controls (ID_DRW_CLOSE / BACKDROP / QUALITY / RES / FPS / MODE) and HKCU auto-start round-trip
#ifdef LUMINA_TEST
bool SelfTestMainUiControls(std::wstring& log) {
    Settings saved = g.s;
    bool prevAuto = GetAutoStartEnabled();
    bool ok = true;

    g_mw.page = PAGE_HOME;
    g_mw.tab = 1;
    g_mw.drawer = false;
    ActivateControl(ID_OPEN_DRAWER, false);
    if (!g_mw.drawer) { log += L"[FAIL] ID_OPEN_DRAWER failed to open drawer\n"; ok = false; }

    int q0 = g.s.quality, r0 = g.s.resolution, f0 = g.s.fps;
    bool sys0 = g.s.sysAudio;
    ActivateControl(ID_DRW_MODE_REG, false);
    ActivateControl(ID_DRW_SYSAUDIO, false);
    ActivateControl(ID_DRW_QUALITY, false);
    ActivateControl(ID_DRW_RES, false);
    ActivateControl(ID_DRW_FPS, false);
    if (g.s.recMode != 2 || g.s.sysAudio == sys0 || g.s.quality == q0 || g.s.resolution == r0 || g.s.fps == f0) {
        log += L"[FAIL] Drawer setting controls did not mutate state\n";
        ok = false;
    }

    ActivateControl(ID_DRW_CLOSE, false);
    if (g_mw.drawer) { log += L"[FAIL] ID_DRW_CLOSE failed to close drawer\n"; ok = false; }

    ActivateControl(ID_OPEN_DRAWER, false);
    ActivateControl(ID_DRW_BACKDROP, false);
    if (g_mw.drawer) { log += L"[FAIL] ID_DRW_BACKDROP failed to close drawer\n"; ok = false; }

    if (ok) log += L"[PASS] Recording drawer open, all controls, and close (X / backdrop) verified\n";

    std::wstring err;
    bool a1 = SetAutoStartEnabled(true, &err) && GetAutoStartEnabled();
    bool a2 = SetAutoStartEnabled(false, &err) && !GetAutoStartEnabled();
    SetAutoStartEnabled(prevAuto, nullptr);
    if (!a1 || !a2) {
        log += L"[FAIL] Auto-start registry HKCU Run round-trip failed: " + err + L"\n";
        ok = false;
    } else {
        log += L"[PASS] Auto-start HKCU Run registry enable/disable round-trip verified\n";
    }

    g.s = saved;
    SaveSettings();
    return ok;
}
#endif

// Render key screens offscreen for automated UI visual verification
#ifdef LUMINA_TEST
void MainRenderViewsForTest(const std::wstring& outDir) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    HDC sdc = GetDC(nullptr);
    const float S = 1.5f;
    bool prevHk[HK_COUNT];
    for (int i = 0; i < HK_COUNT; i++) {
        prevHk[i] = g.hkOk[i];
        g.hkOk[i] = true;
    }
    PresetHotkeys(false);

    auto saveCur = [&](const std::wstring& name, int W = 1920, int H = 1200, float S = 1.5f) {
        g_mw.bgValid = false;
        g_mw.s = S;
        RenderToBuffer(sdc, W, H, S);
        GdiFlush();
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        ::Image img;
        img.w = W; img.h = H;
        img.px.resize((size_t)W * H);
        GetDIBits(g_mw.memDc, g_mw.memBmp, 0, H, img.px.data(), &bi, DIB_RGB_COLORS);
        for (auto& px : img.px) px |= 0xFF000000u;
        std::wstring err;
        WritePngFile(img, outDir + L"\\" + name, err);
    };

    g_mw.needRefresh = false;
    g_mw.recent.clear();
    g_mw.libAll.clear();

    g_mw.page = PAGE_HOME; g_mw.tab = 0; g_mw.drawer = false; g_mw.scrollY = 0;
    SyncAnimTargets(true);
    saveCur(L"ui_home_shot.png");
    saveCur(L"ui_home_min.png", 900, 620, 1.f);
    saveCur(L"ui_home_100.png", 1280, 800, 1.f);

    g_mw.tab = 1; g_mw.micLevel = 45;
    SyncAnimTargets(true);
    saveCur(L"ui_home_record.png");
    saveCur(L"ui_record_min.png", 900, 620, 1.f);
    for (int i = 0; i < 4; i++) g_mw.recent.push_back({});
    g_mw.recent[1].type = g_mw.recent[2].type = 1;
    g_mw.hoverId = ID_CARD_REC_WIN;
    saveCur(L"ui_home_items.png");
    g_mw.recent.clear();
    g_mw.hoverId = ID_NONE;

    g_mw.drawer = true;
    SyncAnimTargets(true);
    saveCur(L"ui_record_drawer.png");

    g_mw.drawer = false; g_mw.page = PAGE_LIB;
    SyncAnimTargets(true);
    saveCur(L"ui_library_empty.png");

    g_mw.page = PAGE_SETTINGS; g_mw.scrollY = 0;
    SyncAnimTargets(true);
    saveCur(L"ui_settings.png");

    g_mw.scrollY = (int)(400 * S);
    saveCur(L"ui_settings_bottom.png");
    g_mw.scrollY = 0;

    for (bool small : {false, true}) {  // source pictures for res/gen_icon.py: 512 x 512 raw BGRA
        const int N = 512;
        Bitmap bmp(N, N, PixelFormat32bppPARGB);
        Graphics gr(&bmp);
        gfx::DrawArt(gr, small ? gfx::A_ICON_SMALL : gfx::A_ICON, RectF(0, 0, (float)N, (float)N));
        std::vector<uint32_t> px((size_t)N * N);
        BitmapData bd;
        bd.Scan0 = px.data(); bd.Stride = N * 4;
        Rect all(0, 0, N, N);
        bmp.LockBits(&all, ImageLockModeRead | ImageLockModeUserInputBuf, PixelFormat32bppARGB, &bd);
        bmp.UnlockBits(&bd);
        if (FILE* f = _wfopen((outDir + (small ? L"\\icon_small.bgra" : L"\\icon_master.bgra")).c_str(), L"wb")) {
            fwrite(px.data(), 4, px.size(), f);
            fclose(f);
        }
    }

    ScrollRenderBarPreview(outDir + L"\\ui_scroll_bar.png");
    RecRenderBarPreview(outDir + L"\\ui_rec_bar.png");
    OverlayRenderToolbarPreview(outDir + L"\\ui_overlay_toolbar.png");
    PinRenderPreview(outDir + L"\\ui_pin_preview.png");

    for (int i = 0; i < HK_COUNT; i++) g.hkOk[i] = prevHk[i];

    FreeBackBuffers();
    ReleaseDC(nullptr, sdc);
}
#endif
