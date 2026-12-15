#ifndef TYPESET_HANDLERS_MERMAID_DRAW_HPP
#define TYPESET_HANDLERS_MERMAID_DRAW_HPP

/**
 * mermaid_draw.hpp — 図を表示リストに描く部品（ハンドラの内部用）
 *
 * Canvas は文字をシェイパで測って GlyphRun に置き、図形を Path / RectItem にする。テーマの色、
 * d3 の curveBasis 相当の曲線、線の端の印など、図の種類をまたいで使うものをここに置く。
 */

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "mermaid_diagrams.hpp"
#include "mermaid_model.hpp"
#include "typeset/dl/display_list.hpp"
#include "typeset/obj/object.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/inl/shaper.hpp"

namespace typeset::handlers::mermaid {

struct Theme {
    Color nodeFill, nodeStroke, text, edge, labelBg;
    Color noteFill, noteStroke, lifeline, activationFill, activationStroke, frameStroke, frameFill;
    Color clusterFill, clusterStroke;
    std::vector<Color> palette;     ///< pie の扇・gantt の区分などの色（順に回す）
};

inline Color hex(uint32_t rgb, uint8_t a = 255) {
    return Color{static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb), a};
}

inline Theme makeTheme(const std::string& name) {
    Theme t;
    if (name == "neutral") {
        t.nodeFill = hex(0xEEEEEE);
        t.nodeStroke = hex(0x999999);
        t.text = hex(0x333333);
        t.edge = hex(0x666666);
        t.labelBg = hex(0xFFFFFF);
        t.frameStroke = hex(0x999999);
        t.frameFill = hex(0xEEEEEE);
        t.clusterFill = hex(0xF7F7F7);
        t.clusterStroke = hex(0xBBBBBB);
    } else {
        t.nodeFill = hex(0xECECFF);
        t.nodeStroke = hex(0x9370DB);
        t.text = hex(0x333333);
        t.edge = hex(0x333333);
        t.labelBg = hex(0xE8E8E8);
        t.frameStroke = hex(0x9370DB);
        t.frameFill = hex(0xECECFF);
        t.clusterFill = hex(0xFFFFDE);
        t.clusterStroke = hex(0xAAAA33);
    }
    t.noteFill = hex(0xFFF5AD);
    t.noteStroke = hex(0xAAAA33);
    t.lifeline = hex(0x999999);
    t.activationFill = hex(0xF4F4F4);
    t.activationStroke = hex(0x666666);
    if (name == "neutral") {
        for (uint32_t v : {0xDDDDDDu, 0xBBBBBBu, 0xEEEEEEu, 0x999999u, 0xCCCCCCu, 0xAAAAAAu, 0xF4F4F4u, 0x888888u})
            t.palette.push_back(hex(v));
    } else {
        for (uint32_t v : {0xA0CBE8u, 0xFFBE7Du, 0x8CD17Du, 0xF1CE63u, 0xFF9D9Au, 0xD4A6C8u, 0x86BCB6u, 0xFABFD2u,
                           0xC9B8A8u, 0xB6D7A8u, 0xC6B5E0u, 0xE8D3A2u})
            t.palette.push_back(hex(v));
    }
    return t;
}

inline Point norm(Point v) {
    const float l = std::sqrt(v.x * v.x + v.y * v.y);
    return l > 1e-6f ? Point{v.x / l, v.y / l} : Point{1.0f, 0.0f};
}

/// 図を描く先（文字の測り・置きと、図形の出力）
class Canvas {
public:
    Canvas(font::FontSet& fonts, const std::vector<std::string>& family, float fs)
        : fonts_(fonts), fs_(fs) {
        style_.font.family = family;
        style_.size = fs;
    }

    float fontSize() const { return fs_; }
    float lineHeight() const { return fs_ * 1.25f; }

    Size measure(const std::u16string& text, bool bold = false) {
        float w = 0.0f;
        const std::vector<std::u16string> lines = splitLines(text);
        for (const std::u16string& l : lines) w = std::max(w, shape(l, bold).advance);
        return Size{w, lineHeight() * static_cast<float>(lines.size())};
    }

    void text(const std::u16string& s, Point center, Color color, bool bold = false) {
        const std::vector<std::u16string> lines = splitLines(s);
        const float total = lineHeight() * static_cast<float>(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            if (lines[i].empty()) continue;
            const inl::ShapedText& st = shape(lines[i], bold);
            const float yc = center.y - total * 0.5f + lineHeight() * (static_cast<float>(i) + 0.5f);
            const float x0 = center.x - st.advance * 0.5f;
            auto txt = std::make_shared<const std::u16string>(lines[i]);
            dl::GlyphRun run;
            bool open = false;
            for (const inl::PlacedGlyph& g : st.glyphs) {
                if (!g.face || g.image || g.placeholder) continue;
                if (!open || run.face != g.face || run.size != g.size || run.embolden != g.embolden) {
                    if (open && !run.glyphs.empty()) items.push_back(run);
                    run = dl::GlyphRun{};
                    run.face = g.face;
                    run.size = g.size;
                    run.embolden = g.embolden;
                    run.fill = Paint(color);
                    run.text = txt;
                    open = true;
                    if (std::find(faces.begin(), faces.end(), g.face) == faces.end()) faces.push_back(g.face);
                }
                dl::Glyph gl;
                gl.gid = g.gid;
                gl.pos = Point{x0 + g.inline_, yc + g.block};
                gl.xform = g.xform;
                gl.charIndex = g.charIndex;
                run.glyphs.push_back(gl);
            }
            if (open && !run.glyphs.empty()) items.push_back(run);
        }
    }

    void fillStroke(const Path& p, std::optional<Color> fill, std::optional<Color> stroke, float width) {
        dl::PathItem it;
        it.path = p;
        if (fill) it.fill = Paint(*fill);
        if (stroke) {
            Stroke s;
            s.color = Paint(*stroke);
            s.width = width;
            s.join = StrokeJoin::Round;
            s.cap = StrokeCap::Butt;
            it.stroke = s;
        }
        items.push_back(std::move(it));
    }

    /// 破線（dash / gap は pt）。曲線は平坦化して区切る
    void dashed(const Path& p, Color color, float width, float dash, float gap) {
        Path out;
        for (const std::vector<Point>& poly : flattenPath(p, 0.1f)) {
            float phase = 0.0f;     // 0..dash は線、dash..dash+gap は空き
            bool pen = false;
            for (size_t k = 1; k < poly.size(); ++k) {
                Point a = poly[k - 1];
                const Point b = poly[k];
                float len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
                const Point d = len > 0.0f ? Point{(b.x - a.x) / len, (b.y - a.y) / len} : Point{0, 0};
                while (len > 1e-6f) {
                    const bool on = phase < dash;
                    const float left = on ? dash - phase : dash + gap - phase;
                    const float step = std::min(left, len);
                    const Point e{a.x + d.x * step, a.y + d.y * step};
                    if (on) {
                        if (!pen) { out.moveTo(a.x, a.y); pen = true; }
                        out.lineTo(e.x, e.y);
                    } else {
                        pen = false;
                    }
                    phase += step;
                    if (phase >= dash + gap - 1e-6f) phase = 0.0f;
                    if (phase >= dash - 1e-6f && on) pen = false;
                    a = e;
                    len -= step;
                }
            }
        }
        if (!out.empty()) fillStroke(out, std::nullopt, color, width);
    }

    void line(const Path& p, Color color, float width, bool dottedLine) {
        if (dottedLine) dashed(p, color, width, fs_ * 0.3f, fs_ * 0.22f);
        else fillStroke(p, std::nullopt, color, width);
    }

    void rect(const Rect& r, Color fill) { items.push_back(dl::RectItem{r, Paint(fill)}); }

    std::vector<dl::Item> items;
    std::vector<std::shared_ptr<glyphware::Face>> faces;

private:
    const inl::ShapedText& shape(const std::u16string& s, bool bold) {
        const std::u16string key = (bold ? u"B" : u"R") + s;
        auto it = cache_.find(key);
        if (it != cache_.end()) return it->second;
        TextStyle st = style_;
        if (bold) st.font.weight = 700;
        return cache_.emplace(key, inl::shapeText(s, st, fonts_, WritingMode::HorizontalTb)).first->second;
    }

    font::FontSet& fonts_;
    float fs_;
    TextStyle style_;
    std::map<std::u16string, inl::ShapedText> cache_;
};

/// d3.curveBasis と同じ B スプライン（両端は通る）
inline Path basisCurve(const std::vector<Point>& p) {
    Path out;
    if (p.empty()) return out;
    out.moveTo(p[0].x, p[0].y);
    if (p.size() == 1) return out;
    if (p.size() == 2) {
        out.lineTo(p[1].x, p[1].y);
        return out;
    }
    out.lineTo((5 * p[0].x + p[1].x) / 6, (5 * p[0].y + p[1].y) / 6);
    auto seg = [&](Point x0, Point x1, Point x) {
        out.cubicTo((2 * x0.x + x1.x) / 3, (2 * x0.y + x1.y) / 3, (x0.x + 2 * x1.x) / 3, (x0.y + 2 * x1.y) / 3,
                    (x0.x + 4 * x1.x + x.x) / 6, (x0.y + 4 * x1.y + x.y) / 6);
    };
    for (size_t k = 2; k < p.size(); ++k) seg(p[k - 2], p[k - 1], p[k]);
    const size_t n = p.size();
    seg(p[n - 2], p[n - 1], p[n - 1]);
    out.lineTo(p[n - 1].x, p[n - 1].y);
    return out;
}

/// 矢じりなどの端の印。tip が先端、dir は線の進む向き（先端へ向かう）
inline void drawHead(Canvas& cv, EdgeHead head, Point tip, Point dir, float size, Color color, float width) {
    const Point n{-dir.y, dir.x};
    switch (head) {
    case EdgeHead::Arrow: {
        Path p;
        const Point b{tip.x - dir.x * size, tip.y - dir.y * size};
        const float hw = size * 0.45f;
        p.moveTo(tip.x, tip.y);
        p.lineTo(b.x + n.x * hw, b.y + n.y * hw);
        p.lineTo(b.x - n.x * hw, b.y - n.y * hw);
        p.close();
        cv.fillStroke(p, color, color, width * 0.5f);
        break;
    }
    case EdgeHead::Circle: {
        const float r = size * 0.38f;
        Path p;
        p.addEllipse(Rect{tip.x - dir.x * r - r, tip.y - dir.y * r - r, 2 * r, 2 * r});
        cv.fillStroke(p, color, color, width);
        break;
    }
    case EdgeHead::Cross: {
        const float r = size * 0.38f;
        const Point c{tip.x - dir.x * r, tip.y - dir.y * r};
        const Point a{(dir.x + n.x) * 0.7071f * r, (dir.y + n.y) * 0.7071f * r};
        const Point b{(dir.x - n.x) * 0.7071f * r, (dir.y - n.y) * 0.7071f * r};
        Path p;
        p.addLine({c.x - a.x, c.y - a.y}, {c.x + a.x, c.y + a.y});
        p.addLine({c.x - b.x, c.y - b.y}, {c.x + b.x, c.y + b.y});
        cv.fillStroke(p, std::nullopt, color, width * 1.5f);
        break;
    }
    case EdgeHead::None:
        break;
    }
}

/// 線を端の印の分だけ縮める距離
inline float headInset(EdgeHead head, float size) {
    switch (head) {
    case EdgeHead::Arrow: return size * 0.85f;
    case EdgeHead::Circle: return size * 0.76f;
    case EdgeHead::Cross: return size * 0.38f;
    case EdgeHead::None: return 0.0f;
    }
    return 0.0f;
}

inline void roundRectPath(Path& p, const Rect& r, float rad) {
    rad = std::min({rad, r.w * 0.5f, r.h * 0.5f});
    if (rad <= 0.0f) {
        p.addRect(r);
        return;
    }
    const float k = 0.5522847f * rad;
    const float x = r.x, y = r.y, w = r.w, h = r.h;
    p.moveTo(x + rad, y);
    p.lineTo(x + w - rad, y);
    p.cubicTo(x + w - rad + k, y, x + w, y + rad - k, x + w, y + rad);
    p.lineTo(x + w, y + h - rad);
    p.cubicTo(x + w, y + h - rad + k, x + w - rad + k, y + h, x + w - rad, y + h);
    p.lineTo(x + rad, y + h);
    p.cubicTo(x + rad - k, y + h, x, y + h - rad + k, x, y + h - rad);
    p.lineTo(x, y + rad);
    p.cubicTo(x, y + rad - k, x + rad - k, y, x + rad, y);
    p.close();
}

/// 楕円の半分（upper なら上半分を左 → 右、そうでなければ下半分を右 → 左）。現在点は始点にあること
inline void halfEllipse(Path& p, float cx, float cy, float rx, float ry, bool upper) {
    const float k = 0.5522847f;
    if (upper) {
        p.cubicTo(cx - rx, cy - ry * k, cx - rx * k, cy - ry, cx, cy - ry);
        p.cubicTo(cx + rx * k, cy - ry, cx + rx, cy - ry * k, cx + rx, cy);
    } else {
        p.cubicTo(cx + rx, cy + ry * k, cx + rx * k, cy + ry, cx, cy + ry);
        p.cubicTo(cx - rx * k, cy + ry, cx - rx, cy + ry * k, cx - rx, cy);
    }
}

/// drawGraph の差し替え口（どれも省略可。node / cluster は true を返すと既定の描画をしない）
struct GraphHooks {
    FlowLayoutOptions layout;   ///< fontSize は Canvas から入れる
    std::function<bool(size_t index, const PlacedNode&)> node;
    std::function<bool(size_t index, const PlacedCluster&)> cluster;
    /// 線の端の印を描き、線を縮める距離 {始点側, 終点側} を返す。tip は枠の上の端点、dir は端へ向かう向き
    std::function<std::pair<float, float>(size_t edge, Point tipStart, Point dirStart, Point tipEnd, Point dirEnd,
                                          Color color, float lineWidth)>
        edgeEnds;
};

/// flowchart の形の図（ノード・subgraph・線）を層状配置で組んで描く。state / class / er 図も使う
FlowLayout drawGraph(Canvas& cv, const Flowchart& chart, const Theme& th, const GraphHooks& hooks);

obj::ObjectResult renderPie(Canvas& cv, const PieChart& pie, const Theme& th);
obj::ObjectResult renderState(Canvas& cv, const StateDiagram& d, const Theme& th);
obj::ObjectResult renderClass(Canvas& cv, const ClassDiagram& d, const Theme& th);
obj::ObjectResult renderEr(Canvas& cv, const ErDiagram& d, const Theme& th);
obj::ObjectResult renderGantt(Canvas& cv, const GanttChart& g, const Theme& th);

} // namespace typeset::handlers::mermaid

#endif
