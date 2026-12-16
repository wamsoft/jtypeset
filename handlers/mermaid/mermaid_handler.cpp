/**
 * mermaid_handler.cpp — 解析・レイアウトの結果を表示リスト（Path / RectItem / GlyphRun）に描く
 *
 * 文字はシェイパで測り（ノードの大きさが決まる）、同じシェイプ結果を GlyphRun にして置く。
 * 線は d3 の curveBasis と同じ B スプラインを 3 次ベジェで描く（端はノードの枠の上）。
 * 破線は backend に破線が無いので、平坦化した折れ線を区切って開いたパスの列にする。
 */

#include "mermaid_handler.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>

#include "mermaid_draw.hpp"
#include "mermaid_model.hpp"
#include "typeset/inl/shaper.hpp"

namespace typeset::handlers {

using namespace mermaid;

namespace {

void drawNode(Canvas& cv, const FlowNode& node, const PlacedNode& pn, const Theme& th, float lw, float fs) {
    const Rect& b = pn.box;
    const StyleProps& sp = node.paint;
    const Color fill = sp.fill.value_or(th.nodeFill);
    const Color stroke = sp.stroke.value_or(th.nodeStroke);
    const Color textColor = sp.color.value_or(th.text);
    const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth : lw;
    const bool dash = sp.dash == 1;
    // 塗りと線（破線の指定があれば塗りの上に破線）
    auto out = [&](const Path& path, std::optional<Color> f, std::optional<Color> st, float width) {
        if (st && st->a == 0) st.reset();
        if (f && f->a == 0) f.reset();
        if (dash && st) {
            if (f) cv.fillStroke(path, f, std::nullopt, width);
            if (width > 0.0f) cv.dashed(path, *st, width, fs * 0.3f, fs * 0.2f);
        } else {
            cv.fillStroke(path, f, width > 0.0f ? st : std::nullopt, width);
        }
    };
    Point textCenter{b.x + b.w * 0.5f, b.y + b.h * 0.5f};
    Path p;
    switch (node.shape) {
    case NodeShape::Rect:
        p.addRect(b);
        out(p, fill, stroke, w);
        break;
    case NodeShape::Round:
        roundRectPath(p, b, fs * 0.45f);
        out(p, fill, stroke, w);
        break;
    case NodeShape::Stadium:
        roundRectPath(p, b, b.h * 0.5f);
        out(p, fill, stroke, w);
        break;
    case NodeShape::Subroutine: {
        p.addRect(b);
        out(p, fill, stroke, w);
        const float in = fs * 0.5f;
        Path q;
        q.addLine({b.x + in, b.y}, {b.x + in, b.bottom()});
        q.addLine({b.right() - in, b.y}, {b.right() - in, b.bottom()});
        out(q, std::nullopt, stroke, w);
        break;
    }
    case NodeShape::Cylinder: {
        const float rx = b.w * 0.5f, ry = std::min(b.w * 0.1f, fs * 0.6f * 1.2f);
        const float cx = b.x + rx;
        p.moveTo(b.x, b.y + ry);
        halfEllipse(p, cx, b.y + ry, rx, ry, true);
        p.lineTo(b.right(), b.bottom() - ry);
        halfEllipse(p, cx, b.bottom() - ry, rx, ry, false);
        p.close();
        out(p, fill, stroke, w);
        Path rim;
        rim.moveTo(b.right(), b.y + ry);
        halfEllipse(rim, cx, b.y + ry, rx, ry, false);
        out(rim, std::nullopt, stroke, w);
        textCenter.y += ry * 0.5f;
        break;
    }
    case NodeShape::Circle:
        p.addEllipse(b);
        out(p, fill, stroke, w);
        break;
    case NodeShape::DoubleCircle: {
        p.addEllipse(b);
        out(p, fill, stroke, w);
        const float g = fs * 0.3f;
        Path q;
        q.addEllipse(Rect{b.x + g, b.y + g, b.w - 2 * g, b.h - 2 * g});
        out(q, std::nullopt, stroke, w);
        break;
    }
    default: {
        const std::vector<Point> poly = nodeOutline(node.shape, b);
        p.moveTo(poly[0].x, poly[0].y);
        for (size_t k = 1; k < poly.size(); ++k) p.lineTo(poly[k].x, poly[k].y);
        p.close();
        out(p, fill, stroke, w);
        if (node.shape == NodeShape::Flag) textCenter.x += b.h * 0.15f;
        break;
    }
    }
    cv.text(node.label, textCenter, textColor, sp.bold.value_or(false));
}

} // namespace

FlowLayout mermaid::drawGraph(Canvas& cv, const Flowchart& chart, const Theme& th, const GraphHooks& hooks) {
    const float fs = cv.fontSize();
    FlowLayoutOptions lo = hooks.layout;
    lo.fontSize = fs;
    // font-weight: bold のラベルは太字で測る（測る関数は文字列しか受け取らないので、文字列で引く）
    std::vector<std::u16string> boldLabels;
    for (const FlowNode& n : chart.nodes)
        if (n.paint.bold.value_or(false)) boldLabels.push_back(n.label);
    for (const FlowCluster& c : chart.clusters)
        if (c.paint.bold.value_or(false)) boldLabels.push_back(c.label);
    const FlowLayout lay = layoutFlowchart(
        chart,
        [&](const std::u16string& s) {
            return cv.measure(s, std::find(boldLabels.begin(), boldLabels.end(), s) != boldLabels.end());
        },
        lo);
    const float lw = std::max(0.5f, fs * 0.08f);
    auto visible = [](std::optional<Color> c) { return c && c->a == 0 ? std::optional<Color>() : c; };

    // subgraph の枠（親から先に描くので、子は親の上に重なる）
    for (size_t c = 0; c < chart.clusters.size(); ++c) {
        const PlacedCluster& pc = lay.clusters[c];
        if (pc.empty) continue;
        if (hooks.cluster && hooks.cluster(c, pc)) continue;
        const StyleProps& sp = chart.clusters[c].paint;
        const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth : lw;
        const std::optional<Color> fill = visible(sp.fill.value_or(th.clusterFill));
        const std::optional<Color> stroke = visible(sp.stroke.value_or(th.clusterStroke));
        Path p;
        p.addRect(pc.box);
        if (sp.dash == 1 && stroke) {
            if (fill) cv.fillStroke(p, fill, std::nullopt, w);
            if (w > 0.0f) cv.dashed(p, *stroke, w, fs * 0.3f, fs * 0.2f);
        } else {
            cv.fillStroke(p, fill, w > 0.0f ? stroke : std::nullopt, w);
        }
        if (!chart.clusters[c].label.empty())
            cv.text(chart.clusters[c].label,
                    Point{pc.labelBox.x + pc.labelBox.w * 0.5f, pc.labelBox.y + pc.labelBox.h * 0.5f},
                    sp.color.value_or(th.text), sp.bold.value_or(false));
    }
    for (size_t i = 0; i < chart.nodes.size(); ++i) {
        if (hooks.node && hooks.node(i, lay.nodes[i])) continue;
        drawNode(cv, chart.nodes[i], lay.nodes[i], th, lw, fs);
    }

    const float headSize = fs * 0.7f;
    for (size_t e = 0; e < chart.edges.size(); ++e) {
        const FlowEdge& ed = chart.edges[e];
        const PlacedEdge& pe = lay.edges[e];
        if (ed.style == LineStyle::Invisible || pe.points.size() < 2) continue;
        const StyleProps& sp = ed.paint;
        const Color color = sp.stroke.value_or(th.edge);
        if (color.a == 0) continue;
        const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth
                                               : (ed.style == LineStyle::Thick ? lw * 2.5f : lw * 1.2f);
        const bool dotted = sp.dash >= 0 ? sp.dash == 1 : ed.style == LineStyle::Dotted;
        const float hs = ed.style == LineStyle::Thick ? headSize * 1.2f : headSize;
        std::vector<Point> pts = pe.points;
        const size_t n = pts.size();
        const Point tipEnd = pts[n - 1], tipStart = pts[0];
        const Point dirEnd = norm(Point{pts[n - 1].x - pts[n - 2].x, pts[n - 1].y - pts[n - 2].y});
        const Point dirStart = norm(Point{pts[0].x - pts[1].x, pts[0].y - pts[1].y});
        auto pull = [&](Point& p, Point other, Point dir, float d) {
            const float segLen = std::hypot(p.x - other.x, p.y - other.y);
            d = std::min(d, segLen * 0.5f);
            p.x -= dir.x * d;
            p.y -= dir.y * d;
        };
        if (hooks.edgeEnds) {
            // 端の印は呼び出し側が描く（戻り値は線を縮める距離 {始点側, 終点側}）
            // 印は線の上に重ねる（白抜きの印が線を隠すように）
            const size_t mark = cv.items.size();
            const std::pair<float, float> inset = hooks.edgeEnds(e, tipStart, dirStart, tipEnd, dirEnd, color, lw);
            std::vector<dl::Item> marks(cv.items.begin() + static_cast<std::ptrdiff_t>(mark), cv.items.end());
            cv.items.resize(mark);
            pull(pts[n - 1], pts[n - 2], dirEnd, inset.second);
            pull(pts[0], pts[1], dirStart, inset.first);
            cv.line(basisCurve(pts), color, w, dotted);
            cv.items.insert(cv.items.end(), marks.begin(), marks.end());
            continue;
        }
        pull(pts[n - 1], pts[n - 2], dirEnd, headInset(ed.headEnd, hs));
        pull(pts[0], pts[1], dirStart, headInset(ed.headStart, hs));
        cv.line(basisCurve(pts), color, w, dotted);
        drawHead(cv, ed.headEnd, tipEnd, dirEnd, hs, color, lw);
        drawHead(cv, ed.headStart, tipStart, dirStart, hs, color, lw);
    }
    for (size_t e = 0; e < chart.edges.size(); ++e) {
        const PlacedEdge& pe = lay.edges[e];
        if (!pe.hasLabel) continue;
        cv.rect(pe.labelBox, th.labelBg);
        cv.text(chart.edges[e].label, Point{pe.labelBox.x + pe.labelBox.w * 0.5f, pe.labelBox.y + pe.labelBox.h * 0.5f},
                chart.edges[e].paint.color.value_or(th.text));
    }
    return lay;
}

namespace {

obj::ObjectResult renderFlowchart(Canvas& cv, const Flowchart& chart, const Theme& th) {
    const FlowLayout lay = drawGraph(cv, chart, th, GraphHooks{});
    return obj::makeResult(lay.size, 0.0f, std::move(cv.items));
}

void drawActor(Canvas& cv, const Rect& r, const SeqParticipant& p, Size textSize, const Theme& th, float lw,
               float fs, bool top) {
    if (!p.actor) {
        Path b;
        roundRectPath(b, r, fs * 0.2f);
        cv.fillStroke(b, th.nodeFill, th.nodeStroke, lw);
        cv.text(p.label, Point{r.x + r.w * 0.5f, r.y + r.h * 0.5f}, th.text);
        return;
    }
    // 人形（上の箱は下寄せ、下の箱は上寄せ）
    const float fig = fs * 2.6f;
    const float y0 = top ? r.bottom() - fig - textSize.h - fs * 0.3f : r.y;
    const float cx = r.x + r.w * 0.5f;
    const float hr = fs * 0.38f;
    Path head;
    head.addEllipse(Rect{cx - hr, y0 + fs * 0.1f, 2 * hr, 2 * hr});
    cv.fillStroke(head, th.nodeFill, th.nodeStroke, lw);
    Path body;
    const float neck = y0 + fs * 0.1f + 2 * hr;
    const float hip = neck + fs * 1.0f;
    body.addLine({cx, neck}, {cx, hip});
    body.addLine({cx - fs * 0.7f, neck + fs * 0.35f}, {cx + fs * 0.7f, neck + fs * 0.35f});
    body.moveTo(cx - fs * 0.6f, y0 + fig - fs * 0.1f);
    body.lineTo(cx, hip);
    body.lineTo(cx + fs * 0.6f, y0 + fig - fs * 0.1f);
    cv.fillStroke(body, std::nullopt, th.nodeStroke, lw * 1.3f);
    cv.text(p.label, Point{cx, y0 + fig + fs * 0.15f + textSize.h * 0.5f}, th.text);
}

obj::ObjectResult renderSequence(Canvas& cv, const SequenceDiagram& d, const Theme& th) {
    const float fs = cv.fontSize();
    SeqLayoutOptions lo;
    lo.fontSize = fs;
    const SequenceLayout lay = layoutSequence(d, [&](const std::u16string& s) { return cv.measure(s); }, lo);
    const float lw = std::max(0.5f, fs * 0.08f);

    // 枠の線（下に敷く）。札と見出しは最後に重ねる
    for (const SeqPlacedFrame& f : lay.frames) {
        const SeqEvent& start = d.events[f.start];
        if (start.keyword == u"rect") {
            cv.rect(f.box, Color{200, 200, 200, 60});
            continue;
        }
        Path box;
        box.addRect(f.box);
        cv.dashed(box, th.frameStroke, lw, fs * 0.2f, fs * 0.2f);
        for (size_t s = 0; s < f.sections.size(); ++s) {
            Path sep;
            sep.addLine({f.box.x, f.sectionY[s]}, {f.box.right(), f.sectionY[s]});
            cv.dashed(sep, th.frameStroke, lw, fs * 0.2f, fs * 0.2f);
        }
    }
    // 生命線と参加者
    for (size_t i = 0; i < d.participants.size(); ++i) {
        const SeqPlacedParticipant& p = lay.participants[i];
        Path l;
        l.addLine({p.x, p.top.bottom()}, {p.x, p.bottom.y});
        cv.fillStroke(l, std::nullopt, th.lifeline, lw);
        drawActor(cv, p.top, d.participants[i], p.textSize, th, lw, fs, true);
        drawActor(cv, p.bottom, d.participants[i], p.textSize, th, lw, fs, false);
    }
    for (const SeqActivation& a : lay.activations) {
        Path r;
        r.addRect(a.box);
        cv.fillStroke(r, th.activationFill, th.activationStroke, lw);
    }
    for (const SeqPlacedNote& n : lay.notes) {
        Path r;
        r.addRect(n.box);
        cv.fillStroke(r, th.noteFill, th.noteStroke, lw);
        cv.text(d.events[n.event].text, Point{n.box.x + n.box.w * 0.5f, n.box.y + n.box.h * 0.5f}, th.text);
    }
    const float hs = fs * 0.7f;
    for (const SeqPlacedMessage& m : lay.messages) {
        const SeqEvent& e = d.events[m.event];
        const bool dotted = e.line == SeqLine::Dotted;
        const EdgeHead head = e.head == SeqHead::Arrow || e.head == SeqHead::BothArrow ? EdgeHead::Arrow
                            : e.head == SeqHead::Cross ? EdgeHead::Cross : EdgeHead::None;
        Point dirEnd, end = m.end;
        Path path;
        if (m.self) {
            const float reach = fs * 2.0f;
            dirEnd = Point{-1.0f, 0.0f};
            const float inset = headInset(head, hs);
            path.moveTo(m.start.x, m.start.y);
            path.cubicTo(m.start.x + reach * 1.3f, m.start.y, m.end.x + reach * 1.3f, m.end.y, m.end.x + inset, m.end.y);
        } else {
            dirEnd = norm(Point{m.end.x - m.start.x, 0.0f});
            Point s = m.start, t = m.end;
            const float inset = headInset(head, hs);
            t.x -= dirEnd.x * inset;
            if (e.head == SeqHead::BothArrow) s.x += dirEnd.x * inset;
            path.addLine(s, t);
        }
        cv.line(path, th.edge, lw * 1.2f, dotted);
        drawHead(cv, head, end, dirEnd, hs, th.edge, lw);
        if (e.head == SeqHead::BothArrow)
            drawHead(cv, EdgeHead::Arrow, m.start, Point{-dirEnd.x, -dirEnd.y}, hs, th.edge, lw);
        if (e.head == SeqHead::Open) {
            const Point n{-dirEnd.y, dirEnd.x};
            Path v;
            v.moveTo(end.x - dirEnd.x * hs + n.x * hs * 0.45f, end.y - dirEnd.y * hs + n.y * hs * 0.45f);
            v.lineTo(end.x, end.y);
            v.lineTo(end.x - dirEnd.x * hs - n.x * hs * 0.45f, end.y - dirEnd.y * hs - n.y * hs * 0.45f);
            cv.fillStroke(v, std::nullopt, th.edge, lw * 1.2f);
        }
        if (!e.text.empty()) cv.text(e.text, m.textCenter, th.text);
        if (m.number > 0) {
            const float r = fs * 0.5f;
            Path c;
            c.addEllipse(Rect{m.start.x - r, m.start.y - r, 2 * r, 2 * r});
            cv.fillStroke(c, th.edge, std::nullopt, 0.0f);
            cv.text(std::u16string(u"") + [&] {
                        std::u16string s;
                        for (char ch : std::to_string(m.number)) s.push_back(static_cast<char16_t>(ch));
                        return s;
                    }(),
                    m.start, Color{255, 255, 255, 255});
        }
    }
    // 枠の札と見出し
    for (const SeqPlacedFrame& f : lay.frames) {
        const SeqEvent& start = d.events[f.start];
        if (start.keyword == u"rect") continue;
        const Rect& t = f.labelTab;
        Path tab;
        const float cut = std::min(t.h * 0.4f, fs * 0.4f);
        tab.moveTo(t.x, t.y);
        tab.lineTo(t.right(), t.y);
        tab.lineTo(t.right(), t.bottom() - cut);
        tab.lineTo(t.right() - cut, t.bottom());
        tab.lineTo(t.x, t.bottom());
        tab.close();
        cv.fillStroke(tab, th.frameFill, th.frameStroke, lw);
        cv.text(start.keyword, Point{t.x + (t.w - cut * 0.5f) * 0.5f, t.y + t.h * 0.5f}, th.text);
        if (!start.text.empty())
            cv.text(u"[" + start.text + u"]",
                    Point{t.right() + fs * 0.5f + (f.labelSize.w + fs) * 0.5f, t.y + t.h * 0.5f}, th.text);
        for (size_t s = 0; s < f.sections.size(); ++s) {
            const SeqEvent& ev = d.events[f.sections[s]];
            if (!ev.text.empty())
                cv.text(u"[" + ev.text + u"]",
                        Point{f.box.x + f.box.w * 0.5f, f.sectionY[s] + fs * 0.2f + f.sectionLabelSize[s].h * 0.5f},
                        th.text);
        }
    }
    return obj::makeResult(lay.size, 0.0f, std::move(cv.items));
}

} // namespace

namespace {

/// flowchart の大きさの上限
constexpr size_t kMaxNodes = 300, kMaxEdges = 600;

/// 解析して描く（canvas が null なら解析だけ）。失敗なら error に理由
obj::ObjectResult parseAndRender(const std::u16string& source, Canvas* cv, const Theme* th, std::string& error) {
    obj::ObjectResult res;
    const std::string kind = diagramKind(source);
    auto run = [&](auto& diagram, auto parse, auto render) {
        if (!parse(source, diagram, error)) return;
        if (cv) res = render(*cv, diagram, *th);
    };
    if (kind == "flowchart") {
        Flowchart d;
        // 配置（交差を減らす並べ替え）は線の数に対して重いので、大きすぎる図は描かずに断る（UI が止まらないように）
        auto parseLimited = [](const std::u16string& s, Flowchart& f, std::string& e) {
            if (!parseFlowchart(s, f, e)) return false;
            if (f.nodes.size() > kMaxNodes || f.edges.size() > kMaxEdges) {
                e = "diagram too large (" + std::to_string(f.nodes.size()) + " nodes, " +
                    std::to_string(f.edges.size()) + " edges)";
                return false;
            }
            return true;
        };
        run(d, parseLimited, renderFlowchart);
        if (error.empty() && d.nodes.empty()) error = "no nodes";
    } else if (kind == "sequence") {
        SequenceDiagram d;
        run(d, parseSequence, renderSequence);
    } else if (kind == "pie") {
        PieChart d;
        run(d, parsePie, renderPie);
    } else if (kind == "state") {
        StateDiagram d;
        run(d, parseState, renderState);
        if (error.empty() && d.nodes.empty()) error = "no states";
    } else if (kind == "class") {
        ClassDiagram d;
        run(d, parseClass, renderClass);
        if (error.empty() && d.nodes.empty()) error = "no classes";
    } else if (kind == "er") {
        ErDiagram d;
        run(d, parseEr, renderEr);
        if (error.empty() && d.entities.empty()) error = "no entities";
    } else if (kind == "gantt") {
        GanttChart g;
        run(g, parseGantt, renderGantt);
        if (error.empty() && g.tasks.empty()) error = "no tasks";
    } else {
        error = "unsupported diagram type";
    }
    return res;
}

} // namespace

std::string checkMermaid(const std::u16string& source) {
    std::string err;
    parseAndRender(source, nullptr, nullptr, err);
    return err;
}

obj::ObjectResult renderMermaid(font::FontSet& fonts, const std::u16string& source, float fontSize,
                                const MermaidOptions& options) {
    const Theme th = makeTheme(options.theme);
    Canvas cv(fonts, options.family, fontSize);
    std::string err;
    obj::ObjectResult res = parseAndRender(source, &cv, &th, err);
    if (!err.empty()) {
        obj::ObjectResult bad;
        bad.error = "mermaid: " + err;
        return bad;
    }
    res.fonts = cv.faces;
    return res;
}

obj::ObjectHandler makeMermaidHandler(font::FontSet& fonts, MermaidOptions options) {
    return [&fonts, options](const obj::ObjectRequest& req) -> obj::ObjectResult {
        MermaidOptions o = options;
        float fs = req.fontSize * options.fontScale;
        auto it = req.params.find("font_size");
        if (it != req.params.end()) {
            try {
                const float v = std::stof(it->second);
                if (v > 0.0f) fs = v;
            } catch (...) {
            }
        }
        it = req.params.find("theme");
        if (it != req.params.end()) o.theme = it->second;
        return renderMermaid(fonts, req.source, fs, o);
    };
}

} // namespace typeset::handlers
