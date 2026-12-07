// 拾屏 — drawing helpers: rounded shapes, fast soft shadows, cached 24×24 line icons, text
#include "app.h"

namespace gfx {

Color C(uint32_t rgb, int a) { return Color((BYTE)a, (BYTE)(rgb >> 16), (BYTE)(rgb >> 8), (BYTE)rgb); }

void RoundRectPath(GraphicsPath& p, RectF r, float rad) {
    rad = std::min(rad, std::min(r.Width, r.Height) / 2.f);
    if (rad <= 0.1f) { p.AddRectangle(r); return; }
    float d = rad * 2;
    p.StartFigure();
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}

void FillRound(Graphics& g, RectF r, float rad, const Color& c) {
    GraphicsPath p;
    RoundRectPath(p, r, rad);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

// Fast 3-layer soft shadow matching Apple's layered elevation with minimal CPU overdraw
void Shadow(Graphics& g, RectF r, float rad, float scale) {
    float s = std::max(0.75f, scale);
    struct Layer { float dy, spread; BYTE a; };
    static const Layer layers[3] = {
        {13.f, 11.f, 6},
        {6.f,  4.f,  9},
        {1.f,  0.5f, 11},
    };
    for (const auto& l : layers) {
        float sp = l.spread * s;
        RectF q(r.X - sp, r.Y + l.dy * s - sp * 0.45f, r.Width + sp * 2, r.Height + sp * 1.45f);
        FillRound(g, q, rad + sp * 0.6f, Color(l.a, 0, 0, 0));
    }
    GraphicsPath p;
    RectF q(r.X - 0.5f, r.Y - 0.5f, r.Width + 1, r.Height + 1);
    RoundRectPath(p, q, rad + 0.5f);
    Pen pen(Color(10, 0, 0, 0), 1.f);
    g.DrawPath(&pen, &p);
}

void ShadowSmall(Graphics& g, RectF r, float rad, float scale) {
    float s = std::max(0.75f, scale);
    struct Layer { float dy, spread; BYTE a; };
    static const Layer layers[2] = {
        {6.f, 5.f, 9},
        {1.f, 0.5f, 13},
    };
    for (const auto& l : layers) {
        float sp = l.spread * s;
        RectF q(r.X - sp, r.Y + l.dy * s - sp * 0.4f, r.Width + sp * 2, r.Height + sp * 1.3f);
        FillRound(g, q, rad + sp * 0.5f, Color(l.a, 0, 0, 0));
    }
}

// ---- icon mini path language (24×24 grid) ----
static const wchar_t* IconSrc(Icon id) {
    switch (id) {
    case I_REGION: return L"M4 8 L4 5.5 C4 4.7 4.7 4 5.5 4 L8 4 M16 4 L18.5 4 C19.3 4 20 4.7 20 5.5 L20 8 "
                          L"M20 16 L20 18.5 C20 19.3 19.3 20 18.5 20 L16 20 M8 20 L5.5 20 C4.7 20 4 19.3 4 18.5 L4 16";
    case I_WINDOW: return L"R3 5 18 14 2.5 M3 9.5 L21 9.5";
    case I_MONITOR: return L"R3 4 18 12.5 2 M9 20 L15 20 M12 16.5 L12 20";
    case I_SCROLL: return L"R7 3 10 18 2.5 M10 8 L14 8 M10 12 L14 12 M10 16 L14 16";
    case I_RECT: return L"R4 6 16 12 2";
    case I_ARROW: return L"M6 18 L18 6 M10 6 L18 6 L18 14";
    case I_PEN: return L"M4.5 19.5 L5.5 15.5 L16 5 C16.8 4.2 18.1 4.2 18.9 5 L19 5.1 C19.8 5.9 19.8 7.2 19 8 L8.5 18.5 Z M14 7 L17 10";
    case I_TEXT: return L"M6 6 L18 6 M12 6 L12 19";
    case I_MOSAIC: return L"R4 4 7 7 1.5 FR13 4 7 7 1.5 FR4 13 7 7 1.5 R13 13 7 7 1.5";
    case I_UNDO: return L"M9 6.5 L5 10.5 L9 14.5 M5 10.5 L14.5 10.5 C17.5 10.5 20 13 20 16 L20 17.5";
    case I_PIN: return L"M14.5 4.5 L19.5 9.5 L17.5 11.5 L14.5 10.5 L11.5 13.5 L12.5 16.5 L10.5 18.5 L5.5 13.5 L7.5 11.5 L10.5 12.5 L13.5 9.5 L12.5 6.5 Z M8 16 L4 20";
    case I_COPY: return L"R8.5 8.5 11.5 11.5 2 M15.5 8.5 L15.5 6 C15.5 4.9 14.6 4 13.5 4 L6 4 C4.9 4 4 4.9 4 6 L4 13.5 C4 14.6 4.9 15.5 6 15.5 L8.5 15.5";
    case I_SAVE: return L"M12 4 L12 15 M7.5 10.5 L12 15 L16.5 10.5 M5 19.5 L19 19.5";
    case I_MIC: return L"R9 3 6 11 3 M5.5 11 C5.5 14.6 8.4 17.5 12 17.5 C15.6 17.5 18.5 14.6 18.5 11 M12 17.5 L12 21";
    case I_MIC_OFF: return L"R9 3 6 11 3 M5.5 11 C5.5 14.6 8.4 17.5 12 17.5 C15.6 17.5 18.5 14.6 18.5 11 M12 17.5 L12 21 M4 4 L20 20";
    case I_CAMERA: return L"R3 6.5 13 11 2.5 M16 10.5 L21 7.5 L21 16.5 L16 13.5";
    case I_PAUSE: return L"M9 6 L9 18 M15 6 L15 18";
    case I_PLAY: return L"FM8 5.5 L18.5 12 L8 18.5 Z";
    case I_STOP: return L"FR7 7 10 10 2";
    case I_SPEAKER: return L"M4 9.5 L7.5 9.5 L12 5.5 L12 18.5 L7.5 14.5 L4 14.5 Z M15.5 9 C16.6 10.6 16.6 13.4 15.5 15 M18 6.5 C20.4 9.6 20.4 14.4 18 17.5";
    case I_CLOSE: return L"M6.5 6.5 L17.5 17.5 M17.5 6.5 L6.5 17.5";
    case I_CHEVRON: return L"M9.5 6 L15.5 12 L9.5 18";
    case I_FOLDER: return L"M3 7 C3 5.9 3.9 5 5 5 L9.5 5 L11.5 7 L19 7 C20.1 7 21 7.9 21 9 L21 17 C21 18.1 20.1 19 19 19 L5 19 C3.9 19 3 18.1 3 17 Z";
    case I_GEAR: return L"O12 12 3 O12 12 8.5";
    case I_CHECK: return L"M5 12.5 L10 17 L19 7";
    }
    return L"";
}

struct CachedIcon {
    std::unique_ptr<GraphicsPath> sp, fp;
    bool hasSp = false, hasFp = false;
};
static std::map<Icon, CachedIcon> g_iconCache;

static const CachedIcon& GetCachedIcon(Icon id) {
    auto it = g_iconCache.find(id);
    if (it != g_iconCache.end()) return it->second;
    CachedIcon ci;
    ci.sp.reset(new GraphicsPath());
    ci.fp.reset(new GraphicsPath());
    const wchar_t* s = IconSrc(id);
    GraphicsPath* tgt = ci.sp.get();
    bool fillNext = false;
    PointF cur(0, 0), start(0, 0);
    wchar_t cmd = 0;
    auto num = [&](float& v) {
        while (*s == L' ') s++;
        wchar_t* e;
        v = (float)wcstod(s, &e);
        s = e;
    };
    while (*s) {
        while (*s == L' ') s++;
        if (!*s) break;
        if (iswalpha(*s)) { cmd = *s++; }
        if (cmd == L'F') { fillNext = true; continue; }
        if (cmd == L'M') {
            tgt = fillNext ? ci.fp.get() : ci.sp.get();
            if (fillNext) ci.hasFp = true; else ci.hasSp = true;
            fillNext = false;
            float a, b; num(a); num(b);
            tgt->StartFigure();
            cur = start = PointF(a, b);
            cmd = L'L';
        } else if (cmd == L'L') {
            float a, b; num(a); num(b);
            tgt->AddLine(cur, PointF(a, b));
            cur = PointF(a, b);
        } else if (cmd == L'C') {
            float a, b, c2, d, e, f; num(a); num(b); num(c2); num(d); num(e); num(f);
            tgt->AddBezier(cur, PointF(a, b), PointF(c2, d), PointF(e, f));
            cur = PointF(e, f);
        } else if (cmd == L'Z') {
            tgt->CloseFigure();
            cur = start;
            cmd = 0;
        } else if (cmd == L'R') {
            float a, b, w, h, r; num(a); num(b); num(w); num(h); num(r);
            GraphicsPath* t = fillNext ? ci.fp.get() : ci.sp.get();
            if (fillNext) ci.hasFp = true; else ci.hasSp = true;
            fillNext = false;
            RoundRectPath(*t, RectF(a, b, w, h), r);
            cmd = 0;
        } else if (cmd == L'O') {
            float a, b, r; num(a); num(b); num(r);
            GraphicsPath* t = fillNext ? ci.fp.get() : ci.sp.get();
            if (fillNext) ci.hasFp = true; else ci.hasSp = true;
            fillNext = false;
            t->StartFigure();
            t->AddEllipse(a - r, b - r, r * 2, r * 2);
            cmd = 0;
        } else {
            s++;
        }
    }
    auto res = g_iconCache.emplace(id, std::move(ci));
    return res.first->second;
}

void DrawIcon(Graphics& g, Icon id, float x, float y, float size, const Color& c, float stroke) {
    const CachedIcon& ci = GetCachedIcon(id);
    float k = size / 24.f;
    GraphicsState st = g.Save();
    g.TranslateTransform(x, y);
    g.ScaleTransform(k, k);
    Pen pen(c, stroke);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    if (ci.hasSp) g.DrawPath(&pen, ci.sp.get());
    if (ci.hasFp) {
        SolidBrush br(c);
        g.FillPath(&br, ci.fp.get());
        g.DrawPath(&pen, ci.fp.get());
    }
    g.Restore(st);
}

// ---- text ----
struct FontKey { int px10; bool bold; bool operator<(const FontKey& o) const { return px10 != o.px10 ? px10 < o.px10 : bold < o.bold; } };
static std::map<FontKey, std::unique_ptr<Font>> g_fonts;
static std::unique_ptr<FontFamily> g_family;
static Font* GetFont(float px, int weight) {
    if (!g_family) {
        g_family.reset(new FontFamily(g.fontFamily.c_str()));
        if (g_family->GetLastStatus() != Ok) g_family.reset(FontFamily::GenericSansSerif()->Clone());
    }
    FontKey k{(int)std::lround(px * 10), weight >= 600};
    auto it = g_fonts.find(k);
    if (it != g_fonts.end()) return it->second.get();
    Font* f = new Font(g_family.get(), k.px10 / 10.f, k.bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    g_fonts[k].reset(f);
    return f;
}
static StringFormat* Typo() {
    static StringFormat* sf = nullptr;
    if (!sf) {
        sf = StringFormat::GenericTypographic()->Clone();
        sf->SetFormatFlags(sf->GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);
        sf->SetTrimming(StringTrimmingEllipsisCharacter);
    }
    return sf;
}

struct TwKey {
    int px10;
    bool bold;
    std::wstring s;
    bool operator<(const TwKey& o) const {
        if (px10 != o.px10) return px10 < o.px10;
        if (bold != o.bold) return bold < o.bold;
        return s < o.s;
    }
};
static std::map<TwKey, float> g_twCache;
static std::map<TwKey, std::vector<float>> g_advCache;

static float BaseTextWidth(Graphics& g, const std::wstring& s, float px, int weight) {
    TwKey k{(int)std::lround(px * 10), weight >= 600, s};
    auto it = g_twCache.find(k);
    if (it != g_twCache.end()) return it->second;
    if (g_twCache.size() > 512) g_twCache.clear();
    Font* f = GetFont(px, weight);
    RectF out;
    g.MeasureString(s.c_str(), (INT)s.size(), f, PointF(0, 0), Typo(), &out);
    g_twCache.emplace(std::move(k), out.Width);
    return out.Width;
}

static const std::vector<float>& CharAdvances(Graphics& g, const std::wstring& s, float px, int weight) {
    TwKey k{(int)std::lround(px * 10), weight >= 600, s};
    auto it = g_advCache.find(k);
    if (it != g_advCache.end()) return it->second;
    if (g_advCache.size() > 64) g_advCache.clear();
    Font* f = GetFont(px, weight);
    std::vector<float> adv(s.size(), 0.f);
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t ch[2] = {s[i], 0};
        RectF out;
        g.MeasureString(ch, 1, f, PointF(0, 0), Typo(), &out);
        adv[i] = out.Width;
    }
    auto res = g_advCache.emplace(std::move(k), std::move(adv));
    return res.first->second;
}

float TextWidth(Graphics& g, const std::wstring& s, float px, int weight, float tracking) {
    if (s.empty()) return 0;
    return BaseTextWidth(g, s, px, weight) + tracking * px * (float)(s.size() - 1);
}

void Text(Graphics& g, const std::wstring& s, float x, float y, float px, int weight, const Color& c, int align,
          float tracking, float boxW) {
    if (s.empty()) return;
    Font* f = GetFont(px, weight);
    SolidBrush b(c);
    if (align == 0 && tracking == 0.f && boxW <= 0.f) {
        g.DrawString(s.c_str(), (INT)s.size(), f, PointF(x, y), Typo(), &b);
        return;
    }
    float w = TextWidth(g, s, px, weight, tracking);
    if (boxW > 0 && align == 0 && w > boxW) {
        RectF r(x, y, boxW, px * 1.6f);
        g.DrawString(s.c_str(), (INT)s.size(), f, r, Typo(), &b);
        return;
    }
    if (align == 1) x -= w / 2;
    else if (align == 2) x -= w;
    if (tracking == 0.f) {
        g.DrawString(s.c_str(), (INT)s.size(), f, PointF(x, y), Typo(), &b);
        return;
    }
    const auto& adv = CharAdvances(g, s, px, weight);
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t ch[2] = {s[i], 0};
        g.DrawString(ch, 1, f, PointF(x, y), Typo(), &b);
        x += adv[i] + tracking * px;
    }
}

}  // namespace gfx
