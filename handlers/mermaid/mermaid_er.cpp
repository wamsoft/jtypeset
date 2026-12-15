/**
 * mermaid_er.cpp — erDiagram の解析・Flowchart への写し・描画
 *
 *   erDiagram
 *       顧客 ||--o{ 注文 : する
 *       注文 ||--|{ 明細 : 含む
 *       顧客 {
 *           string 名前 PK "主キー"
 *           string 住所
 *       }
 *
 * 関係は「左の多重度（|o || }o }|）+ 線（-- 識別 / .. 非識別）+ 右の多重度（o| || o{ |{）」。
 * 端は鶏の足記法で描く。エンティティは見出しと属性の表（型・名前・キー・注釈）の箱。
 */

#include "mermaid_diagrams.hpp"
#include "mermaid_draw.hpp"
#include "mermaid_text.hpp"

namespace typeset::handlers::mermaid {

namespace {

bool leftCard(const std::u16string& t, ErCard& c) {
    if (t == u"|o") c = ErCard::ZeroOrOne;
    else if (t == u"||") c = ErCard::ExactlyOne;
    else if (t == u"}o") c = ErCard::ZeroOrMore;
    else if (t == u"}|") c = ErCard::OneOrMore;
    else return false;
    return true;
}

bool rightCard(const std::u16string& t, ErCard& c) {
    if (t == u"o|") c = ErCard::ZeroOrOne;
    else if (t == u"||") c = ErCard::ExactlyOne;
    else if (t == u"o{") c = ErCard::ZeroOrMore;
    else if (t == u"|{") c = ErCard::OneOrMore;
    else return false;
    return true;
}

class ErParser {
public:
    explicit ErParser(ErDiagram& d) : d_(d) {}

    int entity(std::u16string id) {
        id = trim(id);
        std::u16string alias;
        const size_t br = id.find(u'[');
        if (br != std::u16string::npos && !id.empty() && id.back() == u']') {
            alias = cleanLabel(id.substr(br + 1, id.size() - br - 2));
            id = trim(id.substr(0, br));
        }
        std::vector<std::u16string> classes;
        const size_t cc = id.find(u":::");
        if (cc != std::u16string::npos) {
            classes.push_back(trim(id.substr(cc + 3)));
            id = trim(id.substr(0, cc));
        }
        if (id.size() >= 2 && id.front() == u'"' && id.back() == u'"') id = id.substr(1, id.size() - 2);
        int k = -1;
        for (size_t i = 0; i < d_.entities.size(); ++i)
            if (d_.entities[i].id == id) k = static_cast<int>(i);
        if (k < 0) {
            ErEntity e;
            e.id = id;
            e.label = decodeEntities(id);
            d_.entities.push_back(e);
            k = static_cast<int>(d_.entities.size()) - 1;
        }
        if (!alias.empty()) d_.entities[k].label = alias;
        for (auto& c : classes) d_.entities[k].classes.push_back(c);
        return k;
    }

    bool line(const std::u16string& raw, size_t ln, std::string& error) {
        const std::u16string s = trim(raw);
        if (s.empty() || s.compare(0, 2, u"%%") == 0) return true;
        if (body_ >= 0) {
            if (s == u"}") {
                body_ = -1;
                return true;
            }
            return attribute(s, ln, error);
        }
        const std::u16string w = firstWord(s);
        if (w == u"direction") {
            std::u16string dd = restAfterWord(s);
            for (char16_t& c : dd) c = static_cast<char16_t>(c >= u'a' && c <= u'z' ? c - u'a' + u'A' : c);
            d_.dir = dd == u"LR" ? FlowDir::LR : dd == u"RL" ? FlowDir::RL : dd == u"BT" ? FlowDir::BT : FlowDir::TB;
            return true;
        }
        if (w == u"classdef") {
            const std::u16string rest = restAfterWord(s);
            const StyleProps sp = parseStyleProps(restAfterWord(rest));
            for (const std::u16string& n : splitComma(firstWordRaw(rest))) d_.classDefs[n].merge(sp);
            return true;
        }
        if (w == u"class") {
            const std::u16string rest = restAfterWord(s);
            const std::u16string name = trim(restAfterWord(rest));
            for (const std::u16string& id : splitComma(firstWordRaw(rest))) d_.entities[entity(id)].classes.push_back(name);
            return true;
        }
        if (w == u"style") {
            const std::u16string rest = restAfterWord(s);
            d_.styles[firstWordRaw(rest)].merge(parseStyleProps(restAfterWord(rest)));
            return true;
        }
        if (w.compare(0, 3, u"acc") == 0 || w == u"title") return true;
        // 関係: 多重度 2 字 + 線 2 字 + 多重度 2 字
        for (size_t i = 2; i + 4 <= s.size(); ++i) {
            const bool solid = s.compare(i, 2, u"--") == 0, dotted = s.compare(i, 2, u"..") == 0;
            if (!solid && !dotted) continue;
            ErCard a, b;
            if (!leftCard(s.substr(i - 2, 2), a) || !rightCard(s.substr(i + 2, 2), b)) continue;
            ErRelation r;
            r.cardFrom = a;
            r.cardTo = b;
            r.identifying = solid;
            const std::u16string lhs = trim(s.substr(0, i - 2));
            std::u16string rhs = trim(s.substr(i + 4));
            const size_t colon = rhs.find(u':');
            if (colon != std::u16string::npos) {
                r.label = cleanLabel(rhs.substr(colon + 1));
                rhs = trim(rhs.substr(0, colon));
            }
            if (lhs.empty() || rhs.empty()) {
                error = lineError(ln, "entity expected around relationship");
                return false;
            }
            r.from = entity(lhs);
            r.to = entity(rhs);
            d_.relations.push_back(r);
            return true;
        }
        // エンティティ（本体つき）
        std::u16string rest = s;
        bool opens = false;
        if (!rest.empty() && rest.back() == u'{') {
            opens = true;
            rest = trim(rest.substr(0, rest.size() - 1));
        }
        if (rest.empty()) {
            error = lineError(ln, "entity name expected");
            return false;
        }
        const int k = entity(rest);
        if (opens) body_ = k;
        return true;
    }

    bool open() const { return body_ >= 0; }

private:
    bool attribute(const std::u16string& s, size_t ln, std::string& error) {
        ErAttribute a;
        std::u16string rest = s;
        // 注釈（引用符）
        const size_t q = rest.find(u'"');
        if (q != std::u16string::npos) {
            const size_t q2 = rest.find(u'"', q + 1);
            if (q2 == std::u16string::npos) {
                error = lineError(ln, "unterminated comment");
                return false;
            }
            a.comment = decodeEntities(rest.substr(q + 1, q2 - q - 1));
            rest = trim(rest.substr(0, q));
        }
        a.type = decodeEntities(firstWordRaw(rest));
        rest = restAfterWord(rest);
        a.name = decodeEntities(firstWordRaw(rest));
        a.keys = trim(restAfterWord(rest));
        if (a.type.empty() || a.name.empty()) {
            error = lineError(ln, "attribute 'type name' expected");
            return false;
        }
        d_.entities[body_].attributes.push_back(a);
        return true;
    }

    ErDiagram& d_;
    int body_ = -1;
};

} // namespace

bool parseEr(const std::u16string& src, ErDiagram& out, std::string& error) {
    out = ErDiagram{};
    ErParser p(out);
    bool header = false;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        const std::u16string s = trim(lines[ln]);
        if (!header) {
            if (s.empty() || s.compare(0, 2, u"%%") == 0) continue;
            if (firstWord(s) != u"erdiagram") {
                error = lineError(ln, "erDiagram expected");
                return false;
            }
            header = true;
            continue;
        }
        if (!p.line(lines[ln], ln, error)) return false;
    }
    if (!header) {
        error = "empty diagram";
        return false;
    }
    if (p.open()) {
        error = "unclosed {";
        return false;
    }
    return true;
}

ErBoxMetrics erBoxMetrics(const ErEntity& e, const MeasureFn& measure, const MeasureFn& measureBold, float fs) {
    ErBoxMetrics m;
    m.padX = fs * 0.5f;
    const Size ns = measureBold(e.label);
    m.headerH = ns.h + fs * 0.7f;
    for (const ErAttribute& a : e.attributes) {
        const std::u16string* cols[4] = {&a.type, &a.name, &a.keys, &a.comment};
        float h = 0.0f;
        for (int c = 0; c < 4; ++c) {
            if (cols[c]->empty()) continue;
            const Size s = measure(*cols[c]);
            m.colW[c] = std::max(m.colW[c], s.w);
            h = std::max(h, s.h);
        }
        m.rowH.push_back(h + fs * 0.4f);
    }
    float tableW = 0.0f;
    for (float w : m.colW)
        if (w > 0.0f) tableW += w + 2 * m.padX;
    float h = m.headerH;
    for (float r : m.rowH) h += r;
    m.size = Size{std::max({ns.w + fs * 2.0f, tableW, fs * 5.0f}), std::max(h, fs * 2.5f)};
    // 余った幅は最後に使う列へ足す（表を箱の幅にそろえる）
    if (tableW > 0.0f && m.size.w > tableW) {
        for (int c = 3; c >= 0; --c)
            if (m.colW[c] > 0.0f) {
                m.colW[c] += m.size.w - tableW;
                break;
            }
    }
    return m;
}

Flowchart erToFlowchart(const ErDiagram& d, const MeasureFn& measure, const MeasureFn& measureBold, float fs) {
    Flowchart f;
    f.dir = d.dir;
    f.classDefs = d.classDefs;
    for (const ErEntity& e : d.entities) {
        FlowNode n;
        n.id = e.id;
        n.label = e.label;
        n.shaped = true;
        n.shape = NodeShape::Rect;
        n.fixedSize = erBoxMetrics(e, measure, measureBold, fs).size;
        StyleProps p;
        if (auto it = d.classDefs.find(u"default"); it != d.classDefs.end()) p.merge(it->second);
        for (const auto& c : e.classes)
            if (auto it = d.classDefs.find(c); it != d.classDefs.end()) p.merge(it->second);
        if (auto it = d.styles.find(e.id); it != d.styles.end()) p.merge(it->second);
        n.paint = p;
        f.nodes.push_back(n);
    }
    for (const ErRelation& r : d.relations) {
        FlowEdge e;
        e.from = r.from;
        e.to = r.to;
        e.style = r.identifying ? LineStyle::Solid : LineStyle::Dotted;
        e.headStart = e.headEnd = EdgeHead::None;
        e.label = r.label;
        f.edges.push_back(e);
    }
    return f;
}

namespace {

/// 鶏の足記法の端（tip は箱の縁、dir は箱へ向かう向き）
void drawCrowFoot(Canvas& cv, ErCard card, Point tip, Point dir, float fs, Color color, float lw) {
    const Point n{-dir.y, dir.x};
    const float u = fs * 0.5f;
    auto at = [&](float k) { return Point{tip.x - dir.x * k, tip.y - dir.y * k}; };
    Path lines;
    auto bar = [&](float k) {
        const Point c = at(k);
        lines.addLine({c.x + n.x * u * 0.8f, c.y + n.y * u * 0.8f}, {c.x - n.x * u * 0.8f, c.y - n.y * u * 0.8f});
    };
    auto foot = [&]() {
        const Point o = at(u * 1.8f);
        lines.addLine(o, {tip.x + n.x * u, tip.y + n.y * u});
        lines.addLine(o, {tip.x - n.x * u, tip.y - n.y * u});
    };
    float circleAt = -1.0f;
    switch (card) {
    case ErCard::ExactlyOne: bar(u * 0.9f); bar(u * 1.6f); break;
    case ErCard::ZeroOrOne: bar(u * 0.9f); circleAt = u * 2.1f; break;
    case ErCard::OneOrMore: foot(); bar(u * 2.3f); break;
    case ErCard::ZeroOrMore: foot(); circleAt = u * 2.7f; break;
    }
    cv.fillStroke(lines, std::nullopt, color, lw);
    if (circleAt > 0.0f) {
        const Point c = at(circleAt);
        const float r = u * 0.45f;
        Path p;
        p.addEllipse(Rect{c.x - r, c.y - r, 2 * r, 2 * r});
        cv.fillStroke(p, hex(0xFFFFFF), color, lw);
    }
}

} // namespace

obj::ObjectResult renderEr(Canvas& cv, const ErDiagram& d, const Theme& th) {
    const float fs = cv.fontSize();
    const MeasureFn measure = [&](const std::u16string& s) { return cv.measure(s); };
    const MeasureFn measureBold = [&](const std::u16string& s) { return cv.measure(s, true); };
    const Flowchart f = erToFlowchart(d, measure, measureBold, fs);
    const float lw = std::max(0.5f, fs * 0.08f);
    GraphHooks hooks;
    hooks.layout.rankSep = fs * 4.5f;   // 両端の鶏の足とラベルが入るように
    hooks.node = [&](size_t i, const PlacedNode& pn) {
        const ErEntity& e = d.entities[i];
        const Rect& b = pn.box;
        const StyleProps& sp = f.nodes[i].paint;
        const Color fill = sp.fill.value_or(th.nodeFill), stroke = sp.stroke.value_or(th.nodeStroke);
        const Color tc = sp.color.value_or(th.text);
        const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth : lw;
        const ErBoxMetrics m = erBoxMetrics(e, measure, measureBold, fs);
        Path head;
        head.addRect(Rect{b.x, b.y, b.w, e.attributes.empty() ? b.h : m.headerH});
        cv.fillStroke(head, fill, std::nullopt, 0.0f);
        cv.text(e.label, Point{b.x + b.w * 0.5f, b.y + (e.attributes.empty() ? b.h : m.headerH) * 0.5f}, tc, true);
        // 属性の表（行は交互の色）
        float y = b.y + m.headerH;
        Path grid;
        for (size_t r = 0; r < e.attributes.size(); ++r) {
            const ErAttribute& a = e.attributes[r];
            cv.rect(Rect{b.x, y, b.w, m.rowH[r]}, r % 2 == 0 ? hex(0xFFFFFF) : hex(0xF4F4F8));
            const std::u16string* cols[4] = {&a.type, &a.name, &a.keys, &a.comment};
            float x = b.x;
            for (int c = 0; c < 4; ++c) {
                if (m.colW[c] <= 0.0f) continue;
                if (!cols[c]->empty()) {
                    const Size s = cv.measure(*cols[c]);
                    cv.text(*cols[c], Point{x + m.padX + s.w * 0.5f, y + m.rowH[r] * 0.5f}, th.text);
                }
                x += m.colW[c] + 2 * m.padX;
                if (x < b.right() - 0.5f) grid.addLine({x, y}, {x, y + m.rowH[r]});
            }
            grid.addLine({b.x, y}, {b.right(), y});
            y += m.rowH[r];
        }
        if (!grid.empty()) cv.fillStroke(grid, std::nullopt, stroke, lw * 0.6f);
        Path frame;
        frame.addRect(b);
        cv.fillStroke(frame, std::nullopt, stroke, w);
        return true;
    };
    hooks.edgeEnds = [&](size_t e, Point tipStart, Point dirStart, Point tipEnd, Point dirEnd, Color color,
                         float width) {
        const ErRelation& r = d.relations[e];
        drawCrowFoot(cv, r.cardFrom, tipStart, dirStart, fs, color, width);
        drawCrowFoot(cv, r.cardTo, tipEnd, dirEnd, fs, color, width);
        return std::make_pair(0.0f, 0.0f);
    };
    const FlowLayout lay = drawGraph(cv, f, th, hooks);
    return obj::makeResult(lay.size, 0.0f, std::move(cv.items));
}

} // namespace typeset::handlers::mermaid
