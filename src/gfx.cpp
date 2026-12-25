// Lumina — drawing helpers: rounded shapes, fast soft shadows, cached 24×24 line icons, text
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

// Real blurred shadow: alpha is computed once from the rounded-box distance field into a small
// 9-slice tile, then stretched. Smoother than stacked translucent rectangles, and cheaper to draw.
struct ShadowTile { std::unique_ptr<Bitmap> bmp; int c; };
static std::map<std::pair<int, int>, ShadowTile> g_shadows;  // (radius, blur) px

static const ShadowTile& GetShadow(int rad, int blur) {
    ShadowTile& t = g_shadows[{rad, blur}];
    if (t.bmp) return t;
    t.c = rad + blur * 2;  // corner size: outside margin (blur) + curved part fading inwards
    int n = t.c * 2 + 2;
    t.bmp.reset(new Bitmap(n, n, PixelFormat32bppPARGB));
    BitmapData bd;
    Rect all(0, 0, n, n);
    if (t.bmp->LockBits(&all, ImageLockModeWrite, PixelFormat32bppPARGB, &bd) != Ok) return t;
    float half = n / 2.f - blur;
    for (int y = 0; y < n; y++) {
        auto* row = (uint32_t*)((BYTE*)bd.Scan0 + (ptrdiff_t)y * bd.Stride);
        for (int x = 0; x < n; x++) {
            float qx = fabsf(x + 0.5f - n / 2.f) - half + rad, qy = fabsf(y + 0.5f - n / 2.f) - half + rad;
            float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
            float d = sqrtf(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - rad;
            float v = std::clamp(0.5f - d / (2.f * blur), 0.f, 1.f);
            v = v * v * (3 - 2 * v);
            row[x] = (uint32_t)std::lround(v * 255) << 24;
        }
    }
    t.bmp->UnlockBits(&bd);
    return t;
}

static void SoftShadow(Graphics& g, RectF r, float rad, float blurF, float dy, float alpha) {
    int blur = std::max(1, (int)std::lround(blurF));
    int x = (int)std::lround(r.X) - blur, y = (int)std::lround(r.Y + dy) - blur;
    int w = (int)std::lround(r.Width) + blur * 2, h = (int)std::lround(r.Height) + blur * 2;
    int ri = std::min((int)std::lround(rad), std::min(w, h) / 2 - blur * 2);
    if (ri < 0) { blur = std::max(1, std::min(w, h) / 6); ri = 0; }
    const ShadowTile& t = GetShadow(ri, blur);
    int c = std::min(t.c, std::min(w, h) / 2);
    ColorMatrix cm = {{{1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, alpha, 0}, {0, 0, 0, 0, 1}}};
    ImageAttributes ia;
    ia.SetColorMatrix(&cm);
    GraphicsState st = g.Save();
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    int n = t.c * 2 + 2;
    int dx[4] = {x, x + c, x + w - c, x + w}, dy4[4] = {y, y + c, y + h - c, y + h};
    int s0[3] = {0, t.c, n - c}, sl[3] = {c, 2, c};
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++) {
            Rect dst(dx[i], dy4[j], dx[i + 1] - dx[i], dy4[j + 1] - dy4[j]);
            if (dst.Width > 0 && dst.Height > 0)
                g.DrawImage(t.bmp.get(), dst, s0[i], s0[j], sl[i], sl[j], UnitPixel, &ia);
        }
    g.Restore(st);
}

static void Hairline(Graphics& g, RectF r, float rad, int a) {
    GraphicsPath p;
    RoundRectPath(p, RectF(r.X - 0.5f, r.Y - 0.5f, r.Width + 1, r.Height + 1), rad + 0.5f);
    Pen pen(Color((BYTE)a, 0, 0, 0), 1.f);
    g.DrawPath(&pen, &p);
}

void StrokeRound(Graphics& g, RectF r, float rad, const Color& c, float width) {
    GraphicsPath p;
    RoundRectPath(p, r, rad);
    Pen pen(c, width);
    g.DrawPath(&pen, &p);
}

void Panel(Graphics& g, RectF r, float rad, uint32_t fill) {
    FillRound(g, r, rad, C(fill));
    StrokeRound(g, r, rad, C(LINE), 1.f);
}

void ShadowSmall(Graphics& g, RectF r, float rad, float scale) {
    float s = std::max(0.75f, scale);
    SoftShadow(g, r, rad, 9 * s, 3 * s, 0.12f);
    Hairline(g, r, rad, 26);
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

void ParsePath(const wchar_t* s, GraphicsPath& stroke, GraphicsPath* fill) {
    GraphicsPath* tgt = &stroke;
    bool fillNext = false;
    PointF cur(0, 0), start(0, 0);
    wchar_t cmd = 0;
    auto num = [&]() {
        while (*s == L' ') s++;
        wchar_t* e;
        float v = (float)wcstod(s, &e);
        s = e;
        return v;
    };
    auto pick = [&] { tgt = fillNext && fill ? fill : &stroke; fillNext = false; };
    while (*s) {
        while (*s == L' ') s++;
        if (!*s) break;
        if (iswalpha(*s)) cmd = *s++;
        if (cmd == L'F') { fillNext = true; continue; }
        if (cmd == L'M') {
            pick();
            float a = num(), b = num();
            tgt->StartFigure();
            cur = start = PointF(a, b);
            cmd = L'L';
        } else if (cmd == L'L') {
            float a = num(), b = num();
            tgt->AddLine(cur, PointF(a, b));
            cur = PointF(a, b);
        } else if (cmd == L'C') {
            float a = num(), b = num(), c = num(), d = num(), e = num(), f = num();
            tgt->AddBezier(cur, PointF(a, b), PointF(c, d), PointF(e, f));
            cur = PointF(e, f);
        } else if (cmd == L'Z') {
            tgt->CloseFigure();
            cur = start;
            cmd = 0;
        } else if (cmd == L'R') {
            float a = num(), b = num(), w = num(), h = num(), r = num();
            pick();
            RoundRectPath(*tgt, RectF(a, b, w, h), r);
            cmd = 0;
        } else if (cmd == L'O') {
            float a = num(), b = num(), r = num();
            pick();
            tgt->StartFigure();
            tgt->AddEllipse(a - r, b - r, r * 2, r * 2);
            tgt->CloseFigure();
            cmd = 0;
        } else {
            s++;
        }
    }
}

struct CachedIcon { GraphicsPath sp, fp; };
static std::map<Icon, std::unique_ptr<CachedIcon>> g_iconCache;

static CachedIcon& GetCachedIcon(Icon id) {
    auto& ci = g_iconCache[id];
    if (!ci) {
        ci.reset(new CachedIcon);
        ParsePath(IconSrc(id), ci->sp, &ci->fp);
    }
    return *ci;
}

void DrawIcon(Graphics& g, Icon id, float x, float y, float size, const Color& c, float stroke) {
    CachedIcon& ci = GetCachedIcon(id);
    float k = size / 24.f;
    GraphicsState st = g.Save();
    g.TranslateTransform(x, y);
    g.ScaleTransform(k, k);
    Pen pen(c, stroke);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    if (ci.sp.GetPointCount() > 0) g.DrawPath(&pen, &ci.sp);
    if (ci.fp.GetPointCount() > 0) {
        SolidBrush br(c);
        g.FillPath(&br, &ci.fp);
        g.DrawPath(&pen, &ci.fp);
    }
    g.Restore(st);
}

// ---- text ----
enum Face { REGULAR, BOLD, HEADING };
static int FaceOf(int weight) { return weight == SERIF ? HEADING : weight >= 600 ? BOLD : REGULAR; }
static std::map<std::pair<int, int>, std::unique_ptr<Font>> g_fonts;  // (px * 10, face)
static std::unique_ptr<FontFamily> g_family, g_serif;
static std::unique_ptr<PrivateFontCollection> g_embedded;

static void LoadFamilies() {
    g_family.reset(new FontFamily(g.fontFamily.c_str()));
    if (g_family->GetLastStatus() != Ok) g_family.reset(FontFamily::GenericSansSerif()->Clone());
    HRSRC r = FindResourceW(g.hinst, MAKEINTRESOURCEW(201), RT_RCDATA);
    HGLOBAL mem = r ? LoadResource(g.hinst, r) : nullptr;
    if (!mem) return;
    g_embedded.reset(new PrivateFontCollection);
    g_serif.reset(new FontFamily);
    int found = 0;
    if (g_embedded->AddMemoryFont(LockResource(mem), (INT)SizeofResource(g.hinst, r)) != Ok ||
        g_embedded->GetFamilies(1, g_serif.get(), &found) != Ok || found != 1)
        g_serif.reset();
}

static Font* GetFont(float px, int weight) {
    if (!g_family) LoadFamilies();
    int px10 = (int)std::lround(px * 10), face = FaceOf(weight);
    auto& f = g_fonts[{px10, face}];
    if (!f) {
        bool serif = face == HEADING && g_serif;
        f.reset(new Font(serif ? g_serif.get() : g_family.get(), px10 / 10.f,
                         face == REGULAR || serif ? FontStyleRegular : FontStyleBold, UnitPixel));
    }
    return f.get();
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
    int face;
    std::wstring s;
    bool operator<(const TwKey& o) const {
        if (px10 != o.px10) return px10 < o.px10;
        if (face != o.face) return face < o.face;
        return s < o.s;
    }
};
static std::map<TwKey, float> g_twCache;
static std::map<TwKey, std::vector<float>> g_advCache;

static float BaseTextWidth(Graphics& g, const std::wstring& s, float px, int weight) {
    TwKey k{(int)std::lround(px * 10), FaceOf(weight), s};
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
    TwKey k{(int)std::lround(px * 10), FaceOf(weight), s};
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

// Grid-fitting keeps text crisp at 100 %, but distorts stroke weights once the display is scaled
TextRenderingHint TextHint(float scale) {
    return scale >= 1.2f ? TextRenderingHintAntiAlias : TextRenderingHintAntiAliasGridFit;
}

void ReleaseCaches() {
    g_shadows.clear();
    g_iconCache.clear();
    g_fonts.clear();
    g_family.reset();
    g_serif.reset();
    g_embedded.reset();
    ReleaseArt();
}

}  // namespace gfx
