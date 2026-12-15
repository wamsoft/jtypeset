/**
 * mermaid_class.cpp — classDiagram の解析・Flowchart への写し・描画
 *
 *   classDiagram
 *       class 動物 {
 *           <<abstract>>
 *           +String 名前
 *           +鳴く() void
 *       }
 *       動物 <|-- 犬
 *       犬 "1" *-- "4" 脚 : 持つ
 *       note for 犬 "注記"
 *
 * 関係の書き方は「左端の印 + 線（-- / ..）+ 右端の印」。印は <| |>（継承・実現）、*（コンポジション）、
 * o（集約）、< >（関連・依存）。左に書いた方を層の上（線の元）にする（`親 <|-- 子` で親が上）。
 * 箱は名前・属性・操作の 3 区画。namespace は subgraph として組む。
 */

#include "mermaid_diagrams.hpp"
#include "mermaid_draw.hpp"
#include "mermaid_text.hpp"

namespace typeset::handlers::mermaid {

namespace {

/// ~T~ を <T> に
std::u16string generics(std::u16string s) {
    bool open = true;
    for (char16_t& c : s)
        if (c == u'~') {
            c = open ? u'<' : u'>';
            open = !open;
        }
    return s;
}

/// メンバーの表記を整える（$ 静的・* 抽象の印を外す）
std::u16string memberText(std::u16string s) {
    s = trim(s);
    while (!s.empty() && (s.back() == u'$' || s.back() == u'*')) s = trim(s.substr(0, s.size() - 1));
    const size_t close = s.find(u')');
    if (close != std::u16string::npos && close + 1 < s.size() && (s[close + 1] == u'$' || s[close + 1] == u'*'))
        s.erase(close + 1, 1);
    return decodeEntities(generics(s));
}

class ClassParser {
public:
    explicit ClassParser(ClassDiagram& d) : d_(d) {}

    int node(std::u16string id) {
        id = trim(id);
        std::u16string label;
        // A["表示名"]
        const size_t br = id.find(u'[');
        if (br != std::u16string::npos && id.back() == u']') {
            label = cleanLabel(id.substr(br + 1, id.size() - br - 2));
            id = trim(id.substr(0, br));
        }
        std::vector<std::u16string> classes;
        const size_t cc = id.find(u":::");
        if (cc != std::u16string::npos) {
            classes.push_back(trim(id.substr(cc + 3)));
            id = trim(id.substr(0, cc));
        }
        // ジェネリクスは表示名に残し、id からは外す
        std::u16string shown = generics(id);
        const size_t tl = id.find(u'~');
        if (tl != std::u16string::npos) id = trim(id.substr(0, tl));
        int k = -1;
        for (size_t i = 0; i < d_.nodes.size(); ++i)
            if (!d_.nodes[i].note && d_.nodes[i].id == id) k = static_cast<int>(i);
        if (k < 0) {
            ClassNode n;
            n.id = id;
            n.label = decodeEntities(shown);
            n.ns = ns_.empty() ? -1 : ns_.back();
            d_.nodes.push_back(n);
            k = static_cast<int>(d_.nodes.size()) - 1;
        }
        ClassNode& n = d_.nodes[k];
        if (!label.empty()) n.label = label;
        else if (shown != id) n.label = decodeEntities(shown);
        for (auto& c : classes) n.classes.push_back(c);
        if (!ns_.empty() && n.ns < 0) n.ns = ns_.back();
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
            if (s.compare(0, 2, u"<<") == 0) {
                d_.nodes[body_].annotations.push_back(annotation(s));
                return true;
            }
            addMember(body_, s);
            return true;
        }
        if (s == u"}") {
            if (ns_.empty()) {
                error = lineError(ln, "unmatched }");
                return false;
            }
            ns_.pop_back();
            return true;
        }
        const std::u16string w = firstWord(s);
        if (w == u"direction") {
            std::u16string dd = restAfterWord(s);
            for (char16_t& c : dd) c = static_cast<char16_t>(c >= u'a' && c <= u'z' ? c - u'a' + u'A' : c);
            d_.dir = dd == u"LR" ? FlowDir::LR : dd == u"RL" ? FlowDir::RL : dd == u"BT" ? FlowDir::BT : FlowDir::TB;
            return true;
        }
        if (w == u"namespace") {
            std::u16string rest = restAfterWord(s);
            if (!rest.empty() && rest.back() == u'{') rest = trim(rest.substr(0, rest.size() - 1));
            ClassNamespace n;
            n.id = rest;
            d_.namespaces.push_back(n);
            ns_.push_back(static_cast<int>(d_.namespaces.size()) - 1);
            return true;
        }
        if (w == u"classdef") {
            const std::u16string rest = restAfterWord(s);
            const StyleProps sp = parseStyleProps(restAfterWord(rest));
            for (const std::u16string& n : splitComma(firstWordRaw(rest))) d_.classDefs[n].merge(sp);
            return true;
        }
        if (w == u"cssclass") {
            // cssClass "A,B" name
            std::u16string rest = restAfterWord(s);
            const size_t q1 = rest.find(u'"'), q2 = q1 == std::u16string::npos ? q1 : rest.find(u'"', q1 + 1);
            if (q2 == std::u16string::npos) return true;
            const std::u16string name = trim(rest.substr(q2 + 1));
            for (const std::u16string& id : splitComma(rest.substr(q1 + 1, q2 - q1 - 1)))
                d_.nodes[node(id)].classes.push_back(name);
            return true;
        }
        if (w == u"style") {
            const std::u16string rest = restAfterWord(s);
            d_.styles[firstWordRaw(rest)].merge(parseStyleProps(restAfterWord(rest)));
            return true;
        }
        if (w == u"click" || w == u"link" || w == u"callback" || w.compare(0, 3, u"acc") == 0) return true;
        if (w == u"note") return note(restAfterWord(s), ln, error);
        if (w == u"class") {
            std::u16string rest = restAfterWord(s);
            bool opens = false;
            if (!rest.empty() && rest.back() == u'{') {
                opens = true;
                rest = trim(rest.substr(0, rest.size() - 1));
            }
            // class A { … } を 1 行で書いたとき
            if (!rest.empty() && rest.back() == u'}' && rest.find(u'{') != std::u16string::npos) {
                const size_t ob = rest.find(u'{');
                const int k = node(rest.substr(0, ob));
                const std::u16string inner = rest.substr(ob + 1, rest.size() - ob - 2);
                for (const std::u16string& m : splitStatements(inner))
                    if (!trim(m).empty()) addMember(k, m);
                return true;
            }
            if (rest.empty()) {
                error = lineError(ln, "class name expected");
                return false;
            }
            const int k = node(rest);
            if (opens) body_ = k;
            return true;
        }
        if (s.compare(0, 2, u"<<") == 0) {
            // <<interface>> A
            const size_t e = s.find(u">>");
            if (e == std::u16string::npos) {
                error = lineError(ln, "unterminated <<");
                return false;
            }
            d_.nodes[node(s.substr(e + 2))].annotations.push_back(annotation(s.substr(0, e + 2)));
            return true;
        }
        if (relation(s, ln, error)) return true;
        if (!error.empty()) return false;
        // A : メンバー
        const size_t colon = s.find(u':');
        if (colon != std::u16string::npos) {
            addMember(node(s.substr(0, colon)), s.substr(colon + 1));
            return true;
        }
        node(s);
        return true;
    }

    bool open() const { return body_ >= 0 || !ns_.empty(); }

private:
    static std::u16string annotation(const std::u16string& s) {
        std::u16string t = trim(s);
        if (t.compare(0, 2, u"<<") == 0) t = t.substr(2);
        if (t.size() >= 2 && t.compare(t.size() - 2, 2, u">>") == 0) t = t.substr(0, t.size() - 2);
        return trim(t);
    }

    void addMember(int k, const std::u16string& raw) {
        const std::u16string m = memberText(raw);
        if (m.empty()) return;
        if (m.find(u'(') != std::u16string::npos) d_.nodes[k].methods.push_back(m);
        else d_.nodes[k].attributes.push_back(m);
    }

    bool note(std::u16string rest, size_t ln, std::string& error) {
        // note "本文" / note for A "本文"
        int target = -1;
        if (startsWithNoCase(rest, 0, u"for ")) {
            rest = trim(rest.substr(4));
            const size_t q = rest.find(u'"');
            if (q == std::u16string::npos) {
                error = lineError(ln, "note text expected");
                return false;
            }
            target = node(rest.substr(0, q));
            rest = rest.substr(q);
        }
        ClassNode n;
        n.note = true;
        n.id = u"[note]";
        std::u16string text = cleanLabel(rest);
        // \n は改行
        for (size_t p = text.find(u"\\n"); p != std::u16string::npos; p = text.find(u"\\n", p)) text.replace(p, 2, u"\n");
        n.label = text;
        n.ns = target >= 0 ? d_.nodes[target].ns : (ns_.empty() ? -1 : ns_.back());
        d_.nodes.push_back(n);
        if (target >= 0) {
            ClassRelation r;
            r.from = target;
            r.to = static_cast<int>(d_.nodes.size()) - 1;
            r.dashed = true;
            d_.relations.push_back(r);
        }
        return true;
    }

    /// 関係の行なら読んで true。関係の形だが壊れていれば error を入れて false
    bool relation(const std::u16string& s, size_t ln, std::string& error) {
        // 線（-- / ..）を引用符の外で探す
        size_t pos = std::u16string::npos;
        bool quote = false;
        for (size_t i = 0; i + 1 < s.size(); ++i) {
            if (s[i] == u'"') quote = !quote;
            if (quote) continue;
            if ((s[i] == u'-' && s[i + 1] == u'-') || (s[i] == u'.' && s[i + 1] == u'.')) {
                pos = i;
                break;
            }
            if (s[i] == u':') break;    // ラベルの後ろは見ない
        }
        if (pos == std::u16string::npos) return false;
        ClassRelation r;
        r.dashed = s[pos] == u'.';
        size_t a = pos, b = pos + 2;
        // 左端の印
        if (a >= 2 && s.compare(a - 2, 2, u"<|") == 0) { r.endFrom = RelEnd::Triangle; a -= 2; }
        else if (a >= 1 && s[a - 1] == u'*') { r.endFrom = RelEnd::DiamondFilled; a -= 1; }
        else if (a >= 1 && s[a - 1] == u'<') { r.endFrom = RelEnd::Arrow; a -= 1; }
        else if (a >= 1 && s[a - 1] == u'o' && (a == 1 || isSpace(s[a - 2]) || s[a - 2] == u'"')) {
            r.endFrom = RelEnd::DiamondOpen;
            a -= 1;
        }
        // 右端の印
        if (s.compare(b, 2, u"|>") == 0) { r.endTo = RelEnd::Triangle; b += 2; }
        else if (b < s.size() && s[b] == u'*') { r.endTo = RelEnd::DiamondFilled; b += 1; }
        else if (b < s.size() && s[b] == u'>') { r.endTo = RelEnd::Arrow; b += 1; }
        else if (b < s.size() && s[b] == u'o' && (b + 1 == s.size() || isSpace(s[b + 1]) || s[b + 1] == u'"')) {
            r.endTo = RelEnd::DiamondOpen;
            b += 1;
        }
        std::u16string lhs = trim(s.substr(0, a)), rhs = trim(s.substr(b));
        // ラベル
        const size_t colon = rhs.find(u':');
        if (colon != std::u16string::npos) {
            r.label = decodeEntities(generics(trim(rhs.substr(colon + 1))));
            rhs = trim(rhs.substr(0, colon));
        }
        // 多重度（"1" A / B "*"）
        if (!lhs.empty() && lhs.back() == u'"') {
            const size_t q = lhs.rfind(u'"', lhs.size() - 2);
            if (q != std::u16string::npos) {
                r.cardFrom = decodeEntities(lhs.substr(q + 1, lhs.size() - q - 2));
                lhs = trim(lhs.substr(0, q));
            }
        }
        if (!rhs.empty() && rhs[0] == u'"') {
            const size_t q = rhs.find(u'"', 1);
            if (q != std::u16string::npos) {
                r.cardTo = decodeEntities(rhs.substr(1, q - 1));
                rhs = trim(rhs.substr(q + 1));
            }
        }
        if (lhs.empty() || rhs.empty()) {
            error = lineError(ln, "class expected around relation");
            return false;
        }
        r.from = node(lhs);
        r.to = node(rhs);
        d_.relations.push_back(r);
        return true;
    }

    ClassDiagram& d_;
    int body_ = -1;
    std::vector<int> ns_;
};

} // namespace

bool parseClass(const std::u16string& src, ClassDiagram& out, std::string& error) {
    out = ClassDiagram{};
    ClassParser p(out);
    bool header = false;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        const std::u16string s = trim(lines[ln]);
        if (!header) {
            if (s.empty() || s.compare(0, 2, u"%%") == 0) continue;
            const std::u16string w = firstWord(s);
            if (w != u"classdiagram" && w != u"classdiagram-v2") {
                error = lineError(ln, "classDiagram expected");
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

ClassBoxMetrics classBoxMetrics(const ClassNode& n, const MeasureFn& measure, const MeasureFn& measureBold, float fs) {
    ClassBoxMetrics m;
    const float padX = fs * 0.8f, padY = fs * 0.35f;
    if (n.note) {
        const Size ts = measure(n.label);
        m.size = Size{ts.w + fs * 1.2f, ts.h + fs * 0.8f};
        m.headerH = m.size.h;
        return m;
    }
    float w = measureBold(n.label).w;
    float h = measureBold(n.label).h;
    for (const auto& a : n.annotations) {
        const Size s = measure(u"«" + a + u"»");
        w = std::max(w, s.w);
        h += s.h;
    }
    m.headerH = h + 2 * padY;
    auto section = [&](const std::vector<std::u16string>& lines) {
        float sh = 0.0f;
        for (const auto& l : lines) {
            const Size s = measure(l);
            w = std::max(w, s.w);
            sh += s.h;
        }
        return lines.empty() ? fs * 0.7f : sh + 2 * padY;
    };
    m.attrH = section(n.attributes);
    m.methodH = section(n.methods);
    m.size = Size{std::max(w + 2 * padX, fs * 5.0f), m.headerH + m.attrH + m.methodH};
    return m;
}

Flowchart classToFlowchart(const ClassDiagram& d, const MeasureFn& measure, const MeasureFn& measureBold, float fs) {
    Flowchart f;
    f.dir = d.dir;
    f.classDefs = d.classDefs;
    std::vector<int> clusterOf(d.namespaces.size(), -1);
    for (size_t k = 0; k < d.namespaces.size(); ++k) {
        bool any = false;
        for (const ClassNode& n : d.nodes)
            if (n.ns == static_cast<int>(k)) any = true;
        if (!any) continue;
        FlowCluster c;
        c.id = d.namespaces[k].id;
        c.label = d.namespaces[k].id;
        clusterOf[k] = static_cast<int>(f.clusters.size());
        f.clusters.push_back(c);
    }
    for (const ClassNode& n : d.nodes) {
        FlowNode fn;
        fn.id = n.id;
        fn.label = n.label;
        fn.shaped = true;
        fn.shape = NodeShape::Rect;
        fn.cluster = n.ns >= 0 ? clusterOf[n.ns] : -1;
        fn.fixedSize = classBoxMetrics(n, measure, measureBold, fs).size;
        StyleProps p;
        if (auto it = d.classDefs.find(u"default"); it != d.classDefs.end() && !n.note) p.merge(it->second);
        for (const auto& c : n.classes)
            if (auto it = d.classDefs.find(c); it != d.classDefs.end()) p.merge(it->second);
        if (auto it = d.styles.find(n.id); it != d.styles.end() && !n.note) p.merge(it->second);
        fn.paint = p;
        f.nodes.push_back(fn);
    }
    for (const ClassRelation& r : d.relations) {
        FlowEdge e;
        e.from = r.from;
        e.to = r.to;
        e.style = r.dashed ? LineStyle::Dotted : LineStyle::Solid;
        e.headStart = EdgeHead::None;
        e.headEnd = EdgeHead::None;
        e.label = r.label;
        f.edges.push_back(e);
    }
    return f;
}

namespace {

/// 関係の端の印を描き、線を縮める距離を返す（tip は箱の縁、dir は箱へ向かう向き）
float drawRelEnd(Canvas& cv, RelEnd end, Point tip, Point dir, float fs, Color color, float lw) {
    const Point n{-dir.y, dir.x};
    switch (end) {
    case RelEnd::Triangle: {
        const float len = fs * 1.0f, hw = fs * 0.5f;
        const Point b{tip.x - dir.x * len, tip.y - dir.y * len};
        Path p;
        p.moveTo(tip.x, tip.y);
        p.lineTo(b.x + n.x * hw, b.y + n.y * hw);
        p.lineTo(b.x - n.x * hw, b.y - n.y * hw);
        p.close();
        cv.fillStroke(p, hex(0xFFFFFF), color, lw);
        return len;
    }
    case RelEnd::DiamondFilled:
    case RelEnd::DiamondOpen: {
        const float len = fs * 1.3f, hw = fs * 0.42f;
        const Point m{tip.x - dir.x * len * 0.5f, tip.y - dir.y * len * 0.5f};
        const Point e{tip.x - dir.x * len, tip.y - dir.y * len};
        Path p;
        p.moveTo(tip.x, tip.y);
        p.lineTo(m.x + n.x * hw, m.y + n.y * hw);
        p.lineTo(e.x, e.y);
        p.lineTo(m.x - n.x * hw, m.y - n.y * hw);
        p.close();
        cv.fillStroke(p, end == RelEnd::DiamondFilled ? color : hex(0xFFFFFF), color, lw);
        return len;
    }
    case RelEnd::Arrow: {
        const float len = fs * 0.8f, hw = fs * 0.4f;
        const Point b{tip.x - dir.x * len, tip.y - dir.y * len};
        Path p;
        p.moveTo(b.x + n.x * hw, b.y + n.y * hw);
        p.lineTo(tip.x, tip.y);
        p.lineTo(b.x - n.x * hw, b.y - n.y * hw);
        cv.fillStroke(p, std::nullopt, color, lw * 1.2f);
        return 0.0f;
    }
    case RelEnd::None:
        break;
    }
    return 0.0f;
}

} // namespace

obj::ObjectResult renderClass(Canvas& cv, const ClassDiagram& d, const Theme& th) {
    const float fs = cv.fontSize();
    const MeasureFn measure = [&](const std::u16string& s) { return cv.measure(s); };
    const MeasureFn measureBold = [&](const std::u16string& s) { return cv.measure(s, true); };
    const Flowchart f = classToFlowchart(d, measure, measureBold, fs);
    const float lw = std::max(0.5f, fs * 0.08f);
    GraphHooks hooks;
    hooks.layout.rankSep = fs * 3.5f;   // 端の印と多重度が入るように
    hooks.node = [&](size_t i, const PlacedNode& pn) {
        const ClassNode& n = d.nodes[i];
        const Rect& b = pn.box;
        if (n.note) {
            Path p;
            p.addRect(b);
            cv.fillStroke(p, th.noteFill, th.noteStroke, lw);
            cv.text(n.label, Point{b.x + b.w * 0.5f, b.y + b.h * 0.5f}, th.text);
            return true;
        }
        const StyleProps& sp = f.nodes[i].paint;
        const Color fill = sp.fill.value_or(th.nodeFill), stroke = sp.stroke.value_or(th.nodeStroke);
        const Color tc = sp.color.value_or(th.text);
        const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth : lw;
        const ClassBoxMetrics m = classBoxMetrics(n, measure, measureBold, fs);
        Path box;
        box.addRect(b);
        cv.fillStroke(box, fill, stroke, w);
        // 見出し（注釈・名前）
        float y = b.y + fs * 0.35f;
        for (const auto& a : n.annotations) {
            const std::u16string t = u"«" + a + u"»";
            const Size s = cv.measure(t);
            cv.text(t, Point{b.x + b.w * 0.5f, y + s.h * 0.5f}, tc);
            y += s.h;
        }
        const Size ns = cv.measure(n.label, true);
        cv.text(n.label, Point{b.x + b.w * 0.5f, y + ns.h * 0.5f}, tc, true);
        Path sep;
        sep.addLine({b.x, b.y + m.headerH}, {b.right(), b.y + m.headerH});
        sep.addLine({b.x, b.y + m.headerH + m.attrH}, {b.right(), b.y + m.headerH + m.attrH});
        cv.fillStroke(sep, std::nullopt, stroke, w);
        auto members = [&](const std::vector<std::u16string>& lines, float top) {
            float yy = top + fs * 0.35f;
            for (const auto& l : lines) {
                const Size s = cv.measure(l);
                cv.text(l, Point{b.x + fs * 0.8f + s.w * 0.5f, yy + s.h * 0.5f}, tc);
                yy += s.h;
            }
        };
        members(n.attributes, b.y + m.headerH);
        members(n.methods, b.y + m.headerH + m.attrH);
        return true;
    };
    hooks.edgeEnds = [&](size_t e, Point tipStart, Point dirStart, Point tipEnd, Point dirEnd, Color color,
                         float width) {
        const ClassRelation& r = d.relations[e];
        const float a = drawRelEnd(cv, r.endFrom, tipStart, dirStart, fs, color, width);
        const float b = drawRelEnd(cv, r.endTo, tipEnd, dirEnd, fs, color, width);
        // 多重度は端の少し手前、線の横
        auto card = [&](const std::u16string& t, Point tip, Point dir) {
            if (t.empty()) return;
            const Size s = cv.measure(t);
            const Point nrm{-dir.y, dir.x};
            const float back = fs * 0.2f + s.h * 0.5f * std::fabs(dir.y) + s.w * 0.5f * std::fabs(dir.x);
            const float side = fs * 0.55f + s.w * 0.5f * std::fabs(nrm.x) + s.h * 0.5f * std::fabs(nrm.y);
            cv.text(t, Point{tip.x - dir.x * back + nrm.x * side, tip.y - dir.y * back + nrm.y * side}, th.text);
        };
        card(r.cardFrom, tipStart, dirStart);
        card(r.cardTo, tipEnd, dirEnd);
        return std::make_pair(a, b);
    };
    const FlowLayout lay = drawGraph(cv, f, th, hooks);
    return obj::makeResult(lay.size, 0.0f, std::move(cv.items));
}

} // namespace typeset::handlers::mermaid
