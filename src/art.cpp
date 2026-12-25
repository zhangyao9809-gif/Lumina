// Lumina — hand-drawn illustrations. Every picture is a few vector strokes in code: colour goes down first,
// slightly out of register, then an uneven ink line on top. Rendered once per size and cached.
#include "app.h"

namespace gfx {

struct Layer { uint32_t fill /*ARGB, 0 = none*/; float ink /*line width, 0 = none*/; const wchar_t* path; };
struct Picture { float w, h; std::vector<Layer> layers; };

static constexpr uint32_t CREAM = 0xFFFDFAF3, CLAY_ = 0xFFD97757, SAGE = 0xFF9DB29A, SKY_ = 0xFFA9C2D3, BUTTER = 0xFFE8BC68,
                          BLUSH = 0xFFEBC4B0, INK_ = 0xFF1F1E1B, HAZE = 0x66FFFFFF;
static const wchar_t* kBlob = L"M26 62 C18 32 50 10 82 15 C118 6 148 30 142 62 C142 94 106 106 78 101 C48 108 30 90 26 62 Z";

static Picture Make(Art a) {
    switch (a) {
    case A_REGION: return {160, 120, {
        {HAZE, 0, kBlob},
        {0, 2.4f, L"M80 66 C82 76 78 84 80 95"},
        {SAGE, 2.2f, L"M80 86 C88 74 98 74 104 76 C100 86 90 90 80 86 Z"},
        {CLAY_, 2.2f, L"O80 34 9.5"}, {CLAY_, 2.2f, L"O93 44 9.5"}, {CLAY_, 2.2f, L"O88 59 9.5"},
        {CLAY_, 2.2f, L"O72 59 9.5"}, {CLAY_, 2.2f, L"O67 44 9.5"}, {BUTTER, 2.2f, L"O80 48 7.5"},
        {0, 3.4f, L"M36 34 L36 18 L52 18"}, {0, 3.4f, L"M108 18 L124 18 L124 34"},
        {0, 3.4f, L"M52 102 L36 102 L36 86"},
        {CREAM, 2.4f, L"M118 90 L119 114 L125 108 L130 117 L135 114 L130 106 L138 104 Z"}}};
    case A_WINDOW: return {160, 120, {
        {HAZE, 0, kBlob},
        {BLUSH, 2.4f, L"M30 24 L104 21 L106 76 L32 78 Z"}, {0, 2, L"M31 35 L104 32"},
        {CREAM, 2.6f, L"M52 41 L132 38 L134 99 L54 101 Z"}, {0, 2.2f, L"M53 54 L132 51"},
        {INK_, 0, L"O61 47.5 2"}, {INK_, 0, L"O68 47 2"}, {INK_, 0, L"O75 46.7 2"},
        {BUTTER, 2, L"O114 65 6"}, {SAGE, 2.2f, L"M62 93 L79 70 L90 83 L100 72 L122 91 Z"}}};
    case A_FULL: return {160, 120, {
        {HAZE, 0, kBlob},
        {CREAM, 2.4f, L"M72 88 L67 107 L93 107 L88 88 Z"}, {0, 2.8f, L"M56 108 L105 107"},
        {CREAM, 2.8f, L"M28 20 L132 17 L134 88 L30 91 Z"}, {SKY_, 0, L"M36 27 L125 25 L126 80 L37 82 Z"},
        {BUTTER, 2.2f, L"O101 43 9"},
        {SAGE, 2.2f, L"M37 82 L37 67 C50 52 64 56 76 68 C92 50 112 53 126 64 L126 80 Z"}}};
    case A_SCROLL: return {160, 120, {
        {HAZE, 0, kBlob},
        {CREAM, 2.6f, L"M54 12 L104 10 L106 98 C106 107 100 111 93 111 L46 112 C56 109 55 101 55 94 Z"},
        {0, 2.2f, L"M65 25 L94 24"}, {0, 2.2f, L"M65 34 L86 33"},
        {CLAY_, 2.2f, L"M65 44 L95 43 L95 62 L66 63 Z"}, {0, 2.2f, L"M66 74 L95 73"}, {0, 2.2f, L"M66 84 L95 83"},
        {0, 2.2f, L"M66 94 L82 94"}, {0, 3.2f, L"M126 32 C128 50 125 66 126 86"}, {0, 3.2f, L"M117 77 L126 88 L135 76"}}};
    case A_REC_FULL: return {160, 120, {
        {HAZE, 0, kBlob},
        {CREAM, 2.4f, L"M72 88 L67 107 L93 107 L88 88 Z"}, {0, 2.8f, L"M56 108 L105 107"},
        {CREAM, 2.8f, L"M28 20 L132 17 L134 88 L30 91 Z"}, {CLAY_, 2.6f, L"O80 54 16"},
        {0, 2.4f, L"M104 43 C109 50 109 58 105 65"}, {0, 2.4f, L"M113 36 C120 48 120 61 114 72"},
        {0, 2.4f, L"M56 43 C51 50 51 58 55 65"}, {0, 2.4f, L"M47 36 C40 48 40 61 46 72"}}};
    case A_REC_WINDOW: return {160, 120, {
        {HAZE, 0, kBlob},
        {CREAM, 2.7f, L"M50 25 L132 22 L135 92 L52 95 Z"}, {0, 2.2f, L"M51 39 L133 36"},
        {INK_, 0, L"O59 32 2"}, {INK_, 0, L"O66 31.6 2"}, {INK_, 0, L"O73 31.3 2"},
        {CLAY_, 2.5f, L"M81 49 L82 80 L109 64 Z"},
        {0, 2.8f, L"M18 48 L38 47"}, {0, 2.8f, L"M10 62 L36 61"}, {0, 2.8f, L"M20 76 L38 75"}}};
    case A_REC_REGION: return {160, 120, {
        {HAZE, 0, kBlob},
        {SKY_, 2.4f, L"M102 62 L125 50 L126 92 L103 80 Z"}, {BUTTER, 2.4f, L"O53 36 12"}, {CLAY_, 2.4f, L"O82 33 15"},
        {INK_, 0, L"O53 36 2.4"}, {INK_, 0, L"O82 33 2.8"},
        {CREAM, 2.7f, L"M36 50 L101 48 L103 91 L38 93 Z"}, {CLAY_, 2, L"O49 62 4.5"}, {0, 2.2f, L"M60 62 L78 61"},
        {0, 2.2f, L"M48 80 L90 79"}, {0, 3.2f, L"M22 26 L22 12 L36 12"}, {0, 3.2f, L"M124 12 L138 12 L138 26"},
        {0, 3.2f, L"M36 108 L22 108 L22 94"}, {0, 3.2f, L"M138 94 L138 108 L124 108"}}};
    case A_EMPTY: return {160, 120, {
        {BUTTER, 2.5f, L"M28 36 L58 34 L67 43 L128 41 L130 98 L30 100 Z"},
        {CREAM, 2.3f, L"M46 27 L106 20 L111 62 L50 68 Z"}, {CLAY_, 2, L"O65 41 5"},
        {SAGE, 2, L"M56 61 L72 47 L82 55 L92 42 L106 57 Z"},
        {BLUSH, 2.6f, L"M20 58 L140 55 L129 102 L31 104 Z"}, {0, 2.2f, L"M66 82 C74 88 84 88 92 81"},
        {INK_, 0, L"O69 72 1.9"}, {INK_, 0, L"O89 71 1.9"}}};
    case A_HERO: return {420, 280, {
        {CLAY_, 0, L"M56 142 C34 66 112 12 196 28 C282 2 388 40 380 128 C394 204 312 240 230 226 C138 246 74 216 56 142 Z"},
        {CREAM, 3.4f, L"M104 62 L300 50 L309 186 L111 196 Z"}, {0, 2.8f, L"M106 86 L301 74"},
        {INK_, 0, L"O119 74 3"}, {INK_, 0, L"O130 73.4 3"}, {INK_, 0, L"O141 72.8 3"},
        {0, 2.6f, L"M122 179 L296 170"},
        {0, 2.6f, L"M206 140 C205 126 198 118 190 112"}, {0, 2.6f, L"M211 140 C212 124 214 112 214 98"},
        {0, 2.6f, L"M216 140 C220 128 228 122 236 118"},
        {SAGE, 2.4f, L"M213 124 C222 110 232 106 240 106 C238 118 226 126 213 124 Z"},
        {BUTTER, 2.6f, L"O188 108 9"}, {BLUSH, 2.6f, L"O214 96 12"}, {INK_, 0, L"O214 96 3"}, {CLAY_, 2.6f, L"O240 120 9"},
        {SKY_, 2.8f, L"M196 138 L227 136 C240 146 240 164 230 174 L195 176 C184 166 184 148 196 138 Z"},
        {0, 4.6f, L"M160 106 L159 86 L180 85"}, {0, 4.6f, L"M250 81 L271 80 L272 100"}, {0, 4.6f, L"M184 188 L164 189 L163 169"},
        {SKY_, 3.2f, L"M353 262 L396 230 C404 236 410 244 414 252 L412 270 L376 276 C366 274 358 268 353 262 Z"},
        {CREAM, 3.2f, L"M270 183 C276 175 286 178 291 186 L311 206 C314 197 325 196 329 204 C335 196 346 198 349 207 "
                      L"C357 202 367 207 368 217 C370 230 380 236 394 240 L360 270 C346 268 330 266 316 256 "
                      L"C304 250 296 244 291 236 C288 228 297 222 305 227 L311 231 L272 196 C268 192 268 187 270 183 Z"},
        {0, 2.6f, L"M311 206 L319 217"}, {0, 2.6f, L"M329 204 L336 215"}, {0, 2.6f, L"M349 207 L354 217"},
        {0, 3.2f, L"M38 60 L52 70"}, {0, 3.2f, L"M58 36 L66 50"}, {0, 3.2f, L"M26 88 L42 90"}}};
#ifdef LUMINA_TEST
    case A_ICON: return {256, 256, {
        {BUTTER, 0, L"M70 8 L186 8 C230 8 248 26 248 70 L248 186 C248 230 230 248 186 248 L70 248 C26 248 8 230 8 186 L8 70 C8 26 26 8 70 8 Z"},
        {CLAY_, 9, L"M128 56 C150 56 158 78 150 96 C168 86 190 94 192 114 C194 134 174 144 156 142 C170 156 170 180 152 188 "
                   L"C134 196 122 180 122 162 C112 178 92 186 78 174 C64 160 74 142 92 136 C72 134 58 120 66 102 C74 86 94 86 108 98 C100 78 108 56 128 56 Z"},
        {CREAM, 8, L"O126 122 18"},
        {0, 14, L"M38 78 L38 38 L78 38"}, {0, 14, L"M178 38 L218 38 L218 78"},
        {0, 14, L"M78 218 L38 218 L38 178"}, {0, 14, L"M218 178 L218 218 L178 218"}}};
    case A_ICON_SMALL: return {256, 256, {  // 16-24 px: just the flower
        {BUTTER, 0, L"M70 8 L186 8 C230 8 248 26 248 70 L248 186 C248 230 230 248 186 248 L70 248 C26 248 8 230 8 186 L8 70 C8 26 26 8 70 8 Z"},
        {CLAY_, 17, L"M131 29 C164 29 176 62 164 89 C191 74 224 86 227 116 C230 146 200 161 173 158 C194 179 194 215 167 227 "
                    L"C140 239 122 215 122 188 C107 212 77 224 56 206 C35 185 50 158 77 149 C47 146 26 125 38 98 C50 74 80 74 101 92 C89 62 101 29 131 29 Z"},
        {CREAM, 12, L"O128 128 27"}}};
#endif
    default: break;
    }
    return {1, 1, {}};
}

// Slow, repeatable jitter along the stroke: looks drawn, never flickers between repaints
static float Noise(float t, uint32_t seed) {
    auto h = [&](int i) {
        uint32_t v = (uint32_t)i * 374761393u + seed * 668265263u;
        v = (v ^ (v >> 13)) * 1274126177u;
        return ((v ^ (v >> 16)) & 0xFFFF) / 32767.5f - 1.f;
    };
    int i = (int)floorf(t);
    float f = t - i;
    f = f * f * (3 - 2 * f);
    return h(i) * (1 - f) + h(i + 1) * f;
}

static void DrawLayer(Graphics& g, const Layer& l, uint32_t seed) {
    GraphicsPath p;
    ParsePath(l.path, p);
    p.Flatten(nullptr, 0.15f);
    PathData d;
    if (p.GetPathData(&d) != Ok) return;
    for (int i = 0; i < d.Count;) {
        int j = i + 1;
        while (j < d.Count && (d.Types[j] & PathPointTypePathTypeMask) != PathPointTypeStart) j++;
        bool closed = d.Types[j - 1] & PathPointTypeCloseSubpath;
        std::vector<PointF> src(d.Points + i, d.Points + j), out;
        std::vector<float> at;
        if (closed) src.push_back(src[0]);
        float len = 0;
        for (size_t k = 0; k + 1 < src.size(); k++) {
            float dx = src[k + 1].X - src[k].X, dy = src[k + 1].Y - src[k].Y, L = sqrtf(dx * dx + dy * dy);
            int n = std::max(1, (int)(L / 2.5f));
            for (int q = 0; q < n; q++) { out.push_back(PointF(src[k].X + dx * q / n, src[k].Y + dy * q / n)); at.push_back(len + L * q / n); }
            len += L;
        }
        out.push_back(src.back());
        at.push_back(len);
        for (size_t k = 0; k < out.size(); k++) {
            float amp = 0.85f;
            if (closed) amp *= std::min({1.f, at[k] / 6, (len - at[k]) / 6});  // meet up exactly
            out[k].X += Noise(at[k] / 13, seed) * amp;
            out[k].Y += Noise(at[k] / 13, seed + 77) * amp;
        }
        if (l.fill) {
            SolidBrush b((Color((ARGB)l.fill)));
            std::vector<PointF> f = out;
            if (l.ink > 0) for (auto& q : f) { q.X += 1.6f; q.Y += 1.3f; }
            g.FillPolygon(&b, f.data(), (INT)f.size());
        }
        if (l.ink > 0)
            for (size_t k = 0; k + 1 < out.size(); k++) {
                Pen pen(Color((ARGB)INK_), l.ink * (1 + 0.24f * Noise(at[k] / 9, seed + 31)));
                pen.SetStartCap(LineCapRound);
                pen.SetEndCap(LineCapRound);
                g.DrawLine(&pen, out[k], out[k + 1]);
            }
        i = j;
    }
}

static std::map<std::pair<int, int>, std::unique_ptr<Bitmap>> g_art;
void ReleaseArt() { g_art.clear(); }

void DrawArt(Graphics& g, Art a, RectF box) {
    static std::map<int, Picture> pics;
    auto it = pics.find(a);
    if (it == pics.end()) it = pics.emplace(a, Make(a)).first;
    const Picture& pic = it->second;
    float k = std::min(box.Width / pic.w, box.Height / pic.h);
    int w = (int)ceilf(pic.w * k), h = (int)ceilf(pic.h * k);
    if (w < 8 || h < 8) return;
    if (g_art.size() > 40) g_art.clear();  // left over from resizing
    auto& bmp = g_art[{a, w}];
    if (!bmp) {
        bmp.reset(new Bitmap(w, h, PixelFormat32bppPARGB));
        Graphics b(bmp.get());
        b.SetSmoothingMode(SmoothingModeAntiAlias);
        b.SetPixelOffsetMode(PixelOffsetModeHalf);
        b.ScaleTransform(k, k);
        uint32_t seed = (uint32_t)a * 100 + 7;
        for (auto& l : pic.layers) DrawLayer(b, l, seed++);
    }
    g.DrawImage(bmp.get(), Rect((int)std::lround(box.X + (box.Width - w) / 2), (int)std::lround(box.Y + (box.Height - h) / 2), w, h),
                0, 0, w, h, UnitPixel);
}

void Squiggle(Graphics& g, float x, float y, float w, float s, const Color& c) {
    std::vector<PointF> p;
    int n = std::max(8, (int)(w / (2 * s)));
    for (int i = 0; i <= n; i++) p.push_back(PointF(x + w * i / n, y + Noise(i * 0.32f, 5) * 1.7f * s));
    Pen pen(c, 2.2f * s);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawCurve(&pen, p.data(), (INT)p.size());
}

}  // namespace gfx
