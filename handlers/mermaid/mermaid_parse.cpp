/**
 * mermaid_parse.cpp — mermaid の flowchart / sequenceDiagram のサブセットを解析する
 *
 * 字句解析器を別に持たず、文（行または `;` 区切り）ごとにカーソルで読む。対応しない文
 * （classDef / style / click など）は読み飛ばす。subgraph は入れ子の枠（FlowCluster）にする。
 */

#include "mermaid_model.hpp"
#include "mermaid_text.hpp"

#include <algorithm>
#include <cctype>
#include <map>

#include "typeset/text/utf.hpp"

namespace typeset::handlers::mermaid {

namespace {

//------------------------------------------------------------------------------
// flowchart
//------------------------------------------------------------------------------

class FlowParser {
public:
    /// cluster: 今いる subgraph（-1 = 最上位）。その中で初めて触れたノードはそこに属する
    FlowParser(Flowchart& chart, const std::u16string& s, int cluster) : chart_(chart), s_(s), cluster_(cluster) {}

    bool parseStatement(std::string& err) {
        std::vector<int> group;
        if (!parseNodeGroup(group, err)) return false;
        for (;;) {
            skipWs();
            if (eof()) break;
            FlowEdge proto;
            if (!parseLink(proto, err)) return false;
            skipWs();
            std::vector<int> next;
            if (!parseNodeGroup(next, err)) return false;
            for (int a : group)
                for (int b : next) {
                    FlowEdge e = proto;
                    e.from = a;
                    e.to = b;
                    chart_.edges.push_back(e);
                }
            group = std::move(next);
        }
        return true;
    }

private:
    bool eof() const { return i_ >= s_.size(); }
    char16_t peek(size_t k = 0) const { return i_ + k < s_.size() ? s_[i_ + k] : 0; }
    void skipWs() { while (!eof() && isSpace(s_[i_])) ++i_; }
    bool at(const char16_t* w) const {
        const std::u16string ws(w);
        return s_.compare(i_, ws.size(), ws) == 0;
    }

    bool isIdChar(size_t k) const {
        const char16_t c = s_[k];
        if (isSpace(c)) return false;
        switch (c) {
        case u'[': case u']': case u'(': case u')': case u'{': case u'}': case u'<': case u'>':
        case u'|': case u';': case u'&': case u'"': case u'=': case u',':
            return false;
        default: break;
        }
        const char16_t n = k + 1 < s_.size() ? s_[k + 1] : 0;
        if (c == u'-' && (n == u'-' || n == u'.' || n == u'>' || n == u'=' || n == 0 || isSpace(n))) return false;
        if (c == u'~' && n == u'~') return false;
        if (c == u'.' && n == u'-') return false;
        if (c == u':' && n == u':') return false;
        return true;
    }

    bool parseNodeGroup(std::vector<int>& out, std::string& err) {
        for (;;) {
            skipWs();
            int idx = -1;
            if (!parseNodeRef(idx, err)) return false;
            out.push_back(idx);
            skipWs();
            if (peek() == u'&') { ++i_; continue; }
            return true;
        }
    }

    bool readUntil(const std::vector<std::u16string>& closers, std::u16string& text, size_t& which) {
        skipWs();
        if (peek() == u'"') {
            const size_t q = s_.find(u'"', i_ + 1);
            if (q == std::u16string::npos) return false;
            text = s_.substr(i_ + 1, q - i_ - 1);
            i_ = q + 1;
            skipWs();
            for (size_t k = 0; k < closers.size(); ++k) {
                if (s_.compare(i_, closers[k].size(), closers[k]) == 0) {
                    i_ += closers[k].size();
                    which = k;
                    text = decodeEntities(text);
                    return true;
                }
            }
            return false;
        }
        size_t best = std::u16string::npos;
        for (size_t k = 0; k < closers.size(); ++k) {
            const size_t p = s_.find(closers[k], i_);
            if (p != std::u16string::npos && (best == std::u16string::npos || p < best)) {
                best = p;
                which = k;
            }
        }
        if (best == std::u16string::npos) return false;
        text = cleanLabel(s_.substr(i_, best - i_));
        i_ = best + closers[which].size();
        return true;
    }

    bool parseNodeRef(int& idx, std::string& err) {
        const size_t start = i_;
        while (!eof() && isIdChar(i_)) ++i_;
        if (i_ == start) {
            err = "node id expected";
            return false;
        }
        std::u16string id = s_.substr(start, i_ - start);

        struct Opener { const char16_t* open; std::vector<std::u16string> close; std::vector<NodeShape> shape; };
        static const Opener openers[] = {
            {u"(((", {u")))"}, {NodeShape::DoubleCircle}},
            {u"((", {u"))"}, {NodeShape::Circle}},
            {u"([", {u"])"}, {NodeShape::Stadium}},
            {u"[[", {u"]]"}, {NodeShape::Subroutine}},
            {u"[(", {u")]"}, {NodeShape::Cylinder}},
            {u"{{", {u"}}"}, {NodeShape::Hexagon}},
            {u"[/", {u"/]", u"\\]"}, {NodeShape::Parallelogram, NodeShape::Trapezoid}},
            {u"[\\", {u"\\]", u"/]"}, {NodeShape::ParallelogramAlt, NodeShape::TrapezoidAlt}},
            {u"(", {u")"}, {NodeShape::Round}},
            {u"[", {u"]"}, {NodeShape::Rect}},
            {u"{", {u"}"}, {NodeShape::Diamond}},
            {u">", {u"]"}, {NodeShape::Flag}},
        };
        bool hasShape = false;
        NodeShape shape = NodeShape::Rect;
        std::u16string label;
        for (const Opener& o : openers) {
            if (at(o.open)) {
                i_ += std::u16string(o.open).size();
                size_t which = 0;
                if (!readUntil(o.close, label, which)) {
                    err = "unterminated node text";
                    return false;
                }
                shape = o.shape[which];
                hasShape = true;
                break;
            }
        }
        // :::class（複数は ::: を重ねる）
        std::vector<std::u16string> classes;
        while (at(u":::")) {
            i_ += 3;
            const size_t a = i_;
            while (!eof() && isIdChar(i_)) ++i_;
            if (i_ > a) classes.push_back(s_.substr(a, i_ - a));
        }

        for (size_t k = 0; k < chart_.nodes.size(); ++k) {
            if (chart_.nodes[k].id == id) {
                if (hasShape) {
                    chart_.nodes[k].shape = shape;
                    chart_.nodes[k].label = label;
                    chart_.nodes[k].shaped = true;
                }
                for (auto& c : classes) chart_.nodes[k].classes.push_back(c);
                // 最上位で先に出たノードも、subgraph の中で触れればそこへ移る（mermaid と同じ）
                if (chart_.nodes[k].cluster < 0) chart_.nodes[k].cluster = cluster_;
                idx = static_cast<int>(k);
                return true;
            }
        }
        FlowNode n;
        n.id = id;
        n.label = hasShape ? label : decodeEntities(id);
        n.shape = shape;
        n.shaped = hasShape;
        n.cluster = cluster_;
        n.classes = std::move(classes);
        chart_.nodes.push_back(std::move(n));
        idx = static_cast<int>(chart_.nodes.size()) - 1;
        return true;
    }

    EdgeHead readHead() {
        const char16_t c = peek();
        if (c == u'>') { ++i_; return EdgeHead::Arrow; }
        if (c == u'o' || c == u'x') {
            // 次が識別子の続きでなければ端の印（A--oB のような詰め書きも印とみなす）
            ++i_;
            return c == u'o' ? EdgeHead::Circle : EdgeHead::Cross;
        }
        return EdgeHead::None;
    }

    /// 閉じ側の記号（-->, ---, ==>, .-> など）を読む。style ごと
    bool readCloser(LineStyle style, FlowEdge& e) {
        if (style == LineStyle::Dotted) {
            int dots = 0;
            while (peek() == u'.') { ++i_; ++dots; }
            if (dots == 0 || peek() != u'-') return false;
            ++i_;
            e.length = dots;
            e.headEnd = readHead();
            return true;
        }
        const char16_t ch = style == LineStyle::Thick ? u'=' : u'-';
        int n = 0;
        while (peek() == ch) { ++i_; ++n; }
        if (n < 2) return false;
        e.headEnd = readHead();
        e.length = std::max(1, e.headEnd != EdgeHead::None ? n - 1 : n - 2);
        return true;
    }

    bool parseLink(FlowEdge& e, std::string& err) {
        err = "link expected";
        e.headStart = EdgeHead::None;
        if (peek() == u'<' && (peek(1) == u'-' || peek(1) == u'=')) {
            e.headStart = EdgeHead::Arrow;
            ++i_;
        }
        const char16_t c = peek();
        if (c == u'~') {
            int n = 0;
            while (peek() == u'~') { ++i_; ++n; }
            if (n < 3) return false;
            e.style = LineStyle::Invisible;
            e.headStart = e.headEnd = EdgeHead::None;
            e.length = n - 2;
        } else if (c == u'-' && peek(1) == u'.') {
            e.style = LineStyle::Dotted;
            ++i_;
            const size_t save = i_;
            if (!readCloser(LineStyle::Dotted, e)) {
                // -. text .->
                i_ = save;
                while (peek() == u'.') ++i_;
                const size_t close = s_.find(u".-", i_);
                if (close == std::u16string::npos) return false;
                size_t textEnd = close;
                while (textEnd > i_ && s_[textEnd - 1] == u'.') --textEnd;
                e.label = cleanLabel(s_.substr(i_, textEnd - i_));
                i_ = textEnd;
                if (!readCloser(LineStyle::Dotted, e)) return false;
            }
        } else if (c == u'-' || c == u'=') {
            const LineStyle style = c == u'=' ? LineStyle::Thick : LineStyle::Solid;
            e.style = style;
            int n = 0;
            while (peek() == c) { ++i_; ++n; }
            if (n < 2) return false;
            const EdgeHead h = readHead();
            if (h == EdgeHead::None && n == 2) {
                // -- text --> / == text ==>
                const std::u16string pat(2, c);
                const size_t close = s_.find(pat, i_);
                if (close == std::u16string::npos) return false;
                e.label = cleanLabel(s_.substr(i_, close - i_));
                i_ = close;
                if (!readCloser(style, e)) return false;
            } else {
                e.headEnd = h;
                e.length = std::max(1, h != EdgeHead::None ? n - 1 : n - 2);
            }
        } else {
            return false;
        }
        if (e.headStart == EdgeHead::Arrow && e.headEnd == EdgeHead::None) e.headEnd = EdgeHead::None;
        skipWs();
        if (peek() == u'|') {
            const size_t q = s_.find(u'|', i_ + 1);
            if (q == std::u16string::npos) {
                err = "unterminated |label|";
                return false;
            }
            e.label = cleanLabel(s_.substr(i_ + 1, q - i_ - 1));
            i_ = q + 1;
        }
        err.clear();
        return true;
    }

    Flowchart& chart_;
    const std::u16string& s_;
    int cluster_ = -1;
    size_t i_ = 0;
};

} // namespace

std::optional<Color> parseCssColor(const std::u16string& textIn) {
    std::u16string t = trim(textIn);
    for (char16_t& c : t) c = lower(c);
    if (t == u"none" || t == u"transparent") return Color{0, 0, 0, 0};
    auto hexv = [](char16_t c) -> int {
        if (c >= u'0' && c <= u'9') return c - u'0';
        if (c >= u'a' && c <= u'f') return c - u'a' + 10;
        return -1;
    };
    if (!t.empty() && t[0] == u'#') {
        std::vector<int> v;
        for (size_t k = 1; k < t.size(); ++k) {
            const int h = hexv(t[k]);
            if (h < 0) return std::nullopt;
            v.push_back(h);
        }
        auto u8 = [](int x) { return static_cast<uint8_t>(x); };
        if (v.size() == 3 || v.size() == 4) {
            Color c{u8(v[0] * 17), u8(v[1] * 17), u8(v[2] * 17), 255};
            if (v.size() == 4) c.a = u8(v[3] * 17);
            return c;
        }
        if (v.size() == 6 || v.size() == 8) {
            Color c{u8(v[0] * 16 + v[1]), u8(v[2] * 16 + v[3]), u8(v[4] * 16 + v[5]), 255};
            if (v.size() == 8) c.a = u8(v[6] * 16 + v[7]);
            return c;
        }
        return std::nullopt;
    }
    if (t.compare(0, 4, u"rgb(") == 0 || t.compare(0, 5, u"rgba(") == 0) {
        const size_t a = t.find(u'('), b = t.find(u')');
        if (b == std::u16string::npos) return std::nullopt;
        std::vector<float> v;
        std::u16string cur;
        for (size_t k = a + 1; k <= b; ++k) {
            const char16_t c = t[k];
            if (c == u',' || c == u')' || c == u' ' || c == u'/') {
                if (!cur.empty()) {
                    try {
                        v.push_back(std::stof(text::utf16ToUtf8(cur)) * (cur.back() == u'%' ? 2.55f : 1.0f));
                    } catch (...) {
                        return std::nullopt;
                    }
                    cur.clear();
                }
            } else if ((c >= u'0' && c <= u'9') || c == u'.' || c == u'%') {
                cur.push_back(c);
            } else {
                return std::nullopt;
            }
        }
        if (v.size() < 3) return std::nullopt;
        auto cl = [](float x) { return static_cast<uint8_t>(std::max(0.0f, std::min(255.0f, x + 0.5f))); };
        Color c{cl(v[0]), cl(v[1]), cl(v[2]), 255};
        if (v.size() >= 4) c.a = cl(v[3] <= 1.0f ? v[3] * 255.0f : v[3]);
        return c;
    }
    static const std::pair<const char16_t*, uint32_t> named[] = {
        {u"black", 0x000000}, {u"white", 0xFFFFFF}, {u"red", 0xFF0000}, {u"green", 0x008000}, {u"blue", 0x0000FF},
        {u"yellow", 0xFFFF00}, {u"orange", 0xFFA500}, {u"purple", 0x800080}, {u"pink", 0xFFC0CB}, {u"gray", 0x808080},
        {u"grey", 0x808080}, {u"silver", 0xC0C0C0}, {u"maroon", 0x800000}, {u"navy", 0x000080}, {u"teal", 0x008080},
        {u"olive", 0x808000}, {u"lime", 0x00FF00}, {u"aqua", 0x00FFFF}, {u"cyan", 0x00FFFF}, {u"fuchsia", 0xFF00FF},
        {u"magenta", 0xFF00FF}, {u"brown", 0xA52A2A}, {u"gold", 0xFFD700}, {u"violet", 0xEE82EE}, {u"indigo", 0x4B0082},
        {u"coral", 0xFF7F50}, {u"salmon", 0xFA8072}, {u"tomato", 0xFF6347}, {u"khaki", 0xF0E68C}, {u"beige", 0xF5F5DC},
        {u"ivory", 0xFFFFF0}, {u"lavender", 0xE6E6FA}, {u"tan", 0xD2B48C}, {u"crimson", 0xDC143C},
        {u"darkgray", 0xA9A9A9}, {u"darkgrey", 0xA9A9A9}, {u"lightgray", 0xD3D3D3}, {u"lightgrey", 0xD3D3D3},
        {u"darkred", 0x8B0000}, {u"darkgreen", 0x006400}, {u"darkblue", 0x00008B}, {u"darkorange", 0xFF8C00},
        {u"lightblue", 0xADD8E6}, {u"lightgreen", 0x90EE90}, {u"lightyellow", 0xFFFFE0}, {u"lightpink", 0xFFB6C1},
        {u"skyblue", 0x87CEEB}, {u"steelblue", 0x4682B4}, {u"royalblue", 0x4169E1}, {u"dodgerblue", 0x1E90FF},
        {u"forestgreen", 0x228B22}, {u"seagreen", 0x2E8B57}, {u"limegreen", 0x32CD32}, {u"orchid", 0xDA70D6},
        {u"plum", 0xDDA0DD}, {u"chocolate", 0xD2691E}, {u"firebrick", 0xB22222}, {u"wheat", 0xF5DEB3},
        {u"whitesmoke", 0xF5F5F5}, {u"gainsboro", 0xDCDCDC}, {u"slategray", 0x708090}, {u"slategrey", 0x708090},
    };
    for (const auto& [name, v] : named)
        if (t == name) return Color{static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255};
    return std::nullopt;
}

StyleProps parseStyleProps(const std::u16string& text) {
    StyleProps sp;
    // `,` で分ける（rgb( , , ) の中は分けない）。`;` も区切りとして受ける
    std::vector<std::u16string> items;
    std::u16string cur;
    int depth = 0;
    for (char16_t c : text) {
        if (c == u'(') ++depth;
        else if (c == u')' && depth > 0) --depth;
        if ((c == u',' || c == u';') && depth == 0) {
            items.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    items.push_back(cur);
    for (const std::u16string& raw : items) {
        const size_t colon = raw.find(u':');
        if (colon == std::u16string::npos) continue;
        std::u16string key = trim(raw.substr(0, colon));
        for (char16_t& c : key) c = lower(c);
        std::u16string val = trim(raw.substr(colon + 1));
        const size_t imp = val.find(u'!');
        if (imp != std::u16string::npos) val = trim(val.substr(0, imp));
        if (key == u"fill" || key == u"background" || key == u"background-color") sp.fill = parseCssColor(val);
        else if (key == u"stroke" || key == u"border-color") sp.stroke = parseCssColor(val);
        else if (key == u"color") sp.color = parseCssColor(val);
        else if (key == u"stroke-width") {
            std::string v = text::utf16ToUtf8(val);
            try { sp.strokeWidth = std::max(0.0f, std::stof(v)); } catch (...) {}
        } else if (key == u"stroke-dasharray") {
            std::string v = text::utf16ToUtf8(val);
            float a = 0.0f;
            try { a = std::stof(v); } catch (...) {}
            sp.dash = (val == u"none" || a <= 0.0f) ? 0 : 1;
        } else if (key == u"font-weight") {
            sp.bold = val == u"bold" || val == u"bolder" || (!val.empty() && val[0] >= u'6' && val[0] <= u'9');
        }
    }
    return sp;
}

std::vector<std::u16string> splitLines(const std::u16string& text) {
    std::vector<std::u16string> out;
    std::u16string cur;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == u'\n') {
            out.push_back(trim(cur));
            cur.clear();
            ++i;
            continue;
        }
        if (text[i] == u'<' && startsWithNoCase(text, i, u"<br")) {
            const size_t gt = text.find(u'>', i);
            if (gt != std::u16string::npos) {
                out.push_back(trim(cur));
                cur.clear();
                i = gt + 1;
                continue;
            }
        }
        cur.push_back(text[i]);
        ++i;
    }
    out.push_back(trim(cur));
    return out;
}

std::string diagramKind(const std::u16string& src) {
    for (const std::u16string& raw : splitRawLines(src)) {
        const std::u16string line = trim(raw);
        if (line.empty() || line.compare(0, 2, u"%%") == 0) continue;
        const std::u16string w = firstWord(line);
        if (w == u"graph" || w == u"flowchart" || w == u"graph;" || w == u"flowchart;" ||
            w.compare(0, 6, u"graph;") == 0)
            return "flowchart";
        if (w == u"sequencediagram") return "sequence";
        if (w == u"pie") return "pie";
        if (w == u"statediagram" || w == u"statediagram-v2") return "state";
        if (w == u"classdiagram" || w == u"classdiagram-v2") return "class";
        if (w == u"erdiagram") return "er";
        if (w == u"gantt") return "gantt";
        return std::string();
    }
    return std::string();
}

namespace {

/// c が anc の子孫（または同じ）か
bool inCluster(const Flowchart& f, int c, int anc) {
    for (; c >= 0; c = f.clusters[c].parent)
        if (c == anc) return true;
    return false;
}

/**
 * subgraph の id を指す線（`A --> sub1`）を subgraph への線にする。id だけで参照されたノード（形を書いていない）が
 * subgraph と同じ id なら、そのノードを消し、線の端を subgraph の代表のノード（中の最初のノード）に付け替える
 */
void resolveClusterEdges(Flowchart& f) {
    for (int c = 0; c < static_cast<int>(f.clusters.size()); ++c) {
        int victim = -1;
        for (int n = 0; n < static_cast<int>(f.nodes.size()); ++n)
            if (f.nodes[n].id == f.clusters[c].id && !f.nodes[n].shaped) { victim = n; break; }
        if (victim < 0) continue;
        // 代表: 入る線は中の最初のノード、出る線は中の最後のノード（層の上端・下端に来やすい）
        // 入れ子の subgraph の名前で作られた仮のノード（後で消える）は代表にしない
        auto placeholder = [&](int n) {
            if (f.nodes[n].shaped) return false;
            for (const FlowCluster& k : f.clusters)
                if (k.id == f.nodes[n].id) return true;
            return false;
        };
        int first = -1, last = -1;
        for (int n = 0; n < static_cast<int>(f.nodes.size()); ++n)
            if (n != victim && f.nodes[n].cluster >= 0 && inCluster(f, f.nodes[n].cluster, c) && !placeholder(n)) {
                if (first < 0) first = n;
                last = n;
            }
        if (first < 0) continue;    // 中身の無い subgraph: ノードのまま残す
        for (FlowEdge& e : f.edges) {
            if (e.from == victim) { e.from = last; e.fromCluster = c; }
            if (e.to == victim) { e.to = first; e.toCluster = c; }
        }
        f.nodes.erase(f.nodes.begin() + victim);
        for (FlowEdge& e : f.edges) {
            if (e.from > victim) --e.from;
            if (e.to > victim) --e.to;
        }
    }
    // 自分の中のノードとの線（subgraph → 中のノード）は意味を持たないので落とす
    f.edges.erase(std::remove_if(f.edges.begin(), f.edges.end(),
                                 [&](const FlowEdge& e) {
                                     return (e.fromCluster >= 0 && f.nodes[e.to].cluster >= 0 &&
                                             inCluster(f, f.nodes[e.to].cluster, e.fromCluster)) ||
                                            (e.toCluster >= 0 && f.nodes[e.from].cluster >= 0 &&
                                             inCluster(f, f.nodes[e.from].cluster, e.toCluster));
                                 }),
                  f.edges.end());
}

} // namespace

/// subgraph の入れ子の上限（配置が入れ子をたどる再帰なので、深すぎる入力でスタックを溢れさせない）
constexpr size_t kMaxClusterDepth = 32;

bool parseFlowchart(const std::u16string& src, Flowchart& out, std::string& error) {
    out = Flowchart{};
    bool header = false;
    std::vector<int> clusterStack;
    std::map<std::u16string, std::vector<std::u16string>> idClasses;
    std::map<std::u16string, StyleProps> idStyles;
    std::map<int, StyleProps> linkStyles;
    StyleProps linkDefault;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        std::u16string line = trim(lines[ln]);
        if (line.empty() || line.compare(0, 2, u"%%") == 0) continue;
        for (std::u16string st : splitStatements(line)) {
            st = trim(st);
            if (st.empty()) continue;
            if (!header) {
                const std::u16string w = firstWord(st);
                if (w != u"graph" && w != u"flowchart") {
                    error = lineError(ln, "flowchart / graph expected");
                    return false;
                }
                std::u16string d = restAfterWord(st);
                for (char16_t& c : d) if (c >= u'a' && c <= u'z') c = static_cast<char16_t>(c - u'a' + u'A');
                if (d == u"LR") out.dir = FlowDir::LR;
                else if (d == u"RL") out.dir = FlowDir::RL;
                else if (d == u"BT") out.dir = FlowDir::BT;
                else out.dir = FlowDir::TB;     // TB / TD / 省略
                header = true;
                continue;
            }
            const std::u16string w = firstWord(st);
            if (w == u"subgraph") {
                // subgraph id / subgraph id[見出し] / subgraph 見出し（空白を含む）
                FlowCluster c;
                const std::u16string rest = restAfterWord(st);
                const size_t br = rest.find(u'[');
                if (br != std::u16string::npos && !rest.empty() && rest.back() == u']') {
                    c.id = trim(rest.substr(0, br));
                    c.label = cleanLabel(rest.substr(br + 1, rest.size() - br - 2));
                } else {
                    c.id = trim(rest);
                    c.label = cleanLabel(rest);
                }
                if (c.id.empty()) c.id = u"subgraph" + std::u16string(1, static_cast<char16_t>(u'0' + out.clusters.size() % 10));
                c.parent = clusterStack.empty() ? -1 : clusterStack.back();
                if (clusterStack.size() >= kMaxClusterDepth) {
                    error = lineError(ln, "subgraph nests too deeply");
                    return false;
                }
                out.clusters.push_back(c);
                clusterStack.push_back(static_cast<int>(out.clusters.size()) - 1);
                continue;
            }
            if (w == u"end") {
                if (clusterStack.empty()) {
                    error = lineError(ln, "unmatched end");
                    return false;
                }
                clusterStack.pop_back();
                continue;
            }
            if (w == u"direction") {
                if (!clusterStack.empty()) {
                    std::u16string d = restAfterWord(st);
                    for (char16_t& ch : d) ch = static_cast<char16_t>(ch >= u'a' && ch <= u'z' ? ch - u'a' + u'A' : ch);
                    FlowCluster& c = out.clusters[clusterStack.back()];
                    if (d == u"LR") c.dir = FlowDir::LR;
                    else if (d == u"RL") c.dir = FlowDir::RL;
                    else if (d == u"BT") c.dir = FlowDir::BT;
                    else if (d == u"TB" || d == u"TD") c.dir = FlowDir::TB;
                }
                continue;
            }
            if (w == u"classdef") {
                // classDef a,b fill:…
                const std::u16string rest = restAfterWord(st);
                const std::u16string names = firstWordRaw(rest);
                const StyleProps sp = parseStyleProps(restAfterWord(rest));
                for (const std::u16string& n : splitComma(names)) out.classDefs[n].merge(sp);
                continue;
            }
            if (w == u"class") {
                // class A,B name
                const std::u16string rest = restAfterWord(st);
                const std::u16string ids = firstWordRaw(rest);
                const std::u16string name = trim(restAfterWord(rest));
                for (const std::u16string& id : splitComma(ids)) idClasses[id].push_back(name);
                continue;
            }
            if (w == u"style") {
                const std::u16string rest = restAfterWord(st);
                idStyles[firstWordRaw(rest)].merge(parseStyleProps(restAfterWord(rest)));
                continue;
            }
            if (w == u"linkstyle") {
                const std::u16string rest = restAfterWord(st);
                const std::u16string which = firstWordRaw(rest);
                const StyleProps sp = parseStyleProps(restAfterWord(rest));
                if (startsWithNoCase(which, 0, u"default") && which.size() == 7) {
                    linkDefault.merge(sp);
                } else {
                    for (const std::u16string& n : splitComma(which)) {
                        int v = 0;
                        bool ok = !n.empty();
                        for (char16_t ch : n) {
                            if (ch < u'0' || ch > u'9') { ok = false; break; }
                            v = v * 10 + (ch - u'0');
                        }
                        if (ok) linkStyles[v].merge(sp);
                    }
                }
                continue;
            }
            if (w == u"click" || w == u"acctitle" || w == u"accdescr" ||
                w == u"accTitle:" || w.compare(0, 8, u"acctitle") == 0 || w.compare(0, 8, u"accdescr") == 0)
                continue;   // click とアクセシビリティの記述は読み飛ばす
            FlowParser p(out, st, clusterStack.empty() ? -1 : clusterStack.back());
            std::string err;
            if (!p.parseStatement(err)) {
                error = lineError(ln, err + " in \"" + text::utf16ToUtf8(st) + "\"");
                return false;
            }
        }
    }
    if (!header) {
        error = "empty diagram";
        return false;
    }
    // 見た目を解決する（classDef は使う所より後に書いてもよいので最後に）
    auto resolve = [&](const std::u16string& id, std::vector<std::u16string>& classes, StyleProps& paint, bool node) {
        auto ic = idClasses.find(id);
        if (ic != idClasses.end()) classes.insert(classes.end(), ic->second.begin(), ic->second.end());
        StyleProps p;
        if (node) {
            auto d = out.classDefs.find(u"default");
            if (d != out.classDefs.end()) p.merge(d->second);
        }
        for (const std::u16string& c : classes) {
            auto d = out.classDefs.find(c);
            if (d != out.classDefs.end()) p.merge(d->second);
        }
        auto is = idStyles.find(id);
        if (is != idStyles.end()) p.merge(is->second);
        paint = p;
    };
    for (FlowNode& n : out.nodes) resolve(n.id, n.classes, n.paint, true);
    for (FlowCluster& c : out.clusters) resolve(c.id, c.classes, c.paint, false);
    for (size_t e = 0; e < out.edges.size(); ++e) {
        StyleProps p = linkDefault;
        auto it = linkStyles.find(static_cast<int>(e));
        if (it != linkStyles.end()) p.merge(it->second);
        out.edges[e].paint = p;
    }
    resolveClusterEdges(out);
    return true;
}

//------------------------------------------------------------------------------
// sequenceDiagram
//------------------------------------------------------------------------------

namespace {

int seqParticipant(SequenceDiagram& d, const std::u16string& rawId) {
    const std::u16string id = trim(rawId);
    for (size_t k = 0; k < d.participants.size(); ++k)
        if (d.participants[k].id == id) return static_cast<int>(k);
    SeqParticipant p;
    p.id = id;
    p.label = decodeEntities(id);
    d.participants.push_back(p);
    return static_cast<int>(d.participants.size()) - 1;
}

struct ArrowPat { const char16_t* pat; SeqLine line; SeqHead head; };
const ArrowPat kArrows[] = {
    {u"<<-->>", SeqLine::Dotted, SeqHead::BothArrow},
    {u"<<->>", SeqLine::Solid, SeqHead::BothArrow},
    {u"-->>", SeqLine::Dotted, SeqHead::Arrow},
    {u"->>", SeqLine::Solid, SeqHead::Arrow},
    {u"--x", SeqLine::Dotted, SeqHead::Cross},
    {u"-x", SeqLine::Solid, SeqHead::Cross},
    {u"--)", SeqLine::Dotted, SeqHead::Open},
    {u"-)", SeqLine::Solid, SeqHead::Open},
    {u"-->", SeqLine::Dotted, SeqHead::None},
    {u"->", SeqLine::Solid, SeqHead::None},
};

} // namespace

bool parseSequence(const std::u16string& src, SequenceDiagram& out, std::string& error) {
    out = SequenceDiagram{};
    bool header = false;
    std::vector<bool> frameStack;   // true = 描く枠（box は false）
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        const std::u16string line = trim(lines[ln]);
        if (line.empty() || line.compare(0, 2, u"%%") == 0) continue;
        const std::u16string w = firstWord(line);
        if (!header) {
            if (w != u"sequencediagram") {
                error = lineError(ln, "sequenceDiagram expected");
                return false;
            }
            header = true;
            continue;
        }
        const std::u16string rest = restAfterWord(line);
        if (w == u"participant" || w == u"actor") {
            std::u16string id = rest, label;
            const size_t as = rest.find(u" as ");
            if (as != std::u16string::npos) {
                id = trim(rest.substr(0, as));
                label = cleanLabel(rest.substr(as + 4));
            }
            const int k = seqParticipant(out, id);
            if (!label.empty()) out.participants[k].label = label;
            out.participants[k].actor = (w == u"actor");
            continue;
        }
        if (w == u"autonumber") { out.autonumber = true; continue; }
        if (w == u"title" || w.compare(0, 6, u"title:") == 0 || w.compare(0, 3, u"acc") == 0 ||
            w == u"create" || w == u"destroy" || w == u"link" || w == u"links" || w == u"properties")
            continue;
        if (w == u"activate" || w == u"deactivate") {
            SeqEvent e;
            e.kind = w == u"activate" ? SeqEventKind::Activate : SeqEventKind::Deactivate;
            e.from = seqParticipant(out, rest);
            out.events.push_back(e);
            continue;
        }
        if (w == u"note") {
            SeqEvent e;
            e.kind = SeqEventKind::Note;
            const size_t colon = rest.find(u':');
            if (colon == std::u16string::npos) {
                error = lineError(ln, "note needs ':'");
                return false;
            }
            std::u16string where = trim(rest.substr(0, colon));
            e.text = cleanLabel(rest.substr(colon + 1));
            std::u16string targets;
            if (startsWithNoCase(where, 0, u"left of")) { e.placement = 0; targets = where.substr(7); }
            else if (startsWithNoCase(where, 0, u"right of")) { e.placement = 1; targets = where.substr(8); }
            else if (startsWithNoCase(where, 0, u"over")) { e.placement = 2; targets = where.substr(4); }
            else {
                error = lineError(ln, "note: left of / right of / over expected");
                return false;
            }
            const size_t comma = targets.find(u',');
            if (comma != std::u16string::npos) {
                e.from = seqParticipant(out, targets.substr(0, comma));
                e.to = seqParticipant(out, targets.substr(comma + 1));
            } else {
                e.from = e.to = seqParticipant(out, targets);
            }
            out.events.push_back(e);
            continue;
        }
        if (w == u"box") { frameStack.push_back(false); continue; }
        if (w == u"loop" || w == u"alt" || w == u"opt" || w == u"par" || w == u"critical" ||
            w == u"break" || w == u"rect") {
            SeqEvent e;
            e.kind = SeqEventKind::FrameStart;
            e.keyword = w;
            e.text = w == u"rect" ? std::u16string() : cleanLabel(rest);
            out.events.push_back(e);
            frameStack.push_back(true);
            continue;
        }
        if (w == u"else" || w == u"and" || w == u"option") {
            SeqEvent e;
            e.kind = SeqEventKind::FrameElse;
            e.keyword = w;
            e.text = cleanLabel(rest);
            out.events.push_back(e);
            continue;
        }
        if (w == u"end") {
            if (frameStack.empty()) {
                error = lineError(ln, "unmatched end");
                return false;
            }
            const bool draw = frameStack.back();
            frameStack.pop_back();
            if (draw) {
                SeqEvent e;
                e.kind = SeqEventKind::FrameEnd;
                out.events.push_back(e);
            }
            continue;
        }
        // メッセージ: A->>B: text
        size_t best = std::u16string::npos;
        const ArrowPat* pat = nullptr;
        for (const ArrowPat& a : kArrows) {
            const size_t p = line.find(a.pat);
            if (p != std::u16string::npos && (best == std::u16string::npos || p < best)) {
                best = p;
                pat = &a;
            }
        }
        if (!pat) {
            error = lineError(ln, "unknown statement \"" + text::utf16ToUtf8(line) + "\"");
            return false;
        }
        SeqEvent e;
        e.kind = SeqEventKind::Message;
        e.line = pat->line;
        e.head = pat->head;
        const std::u16string lhs = trim(line.substr(0, best));
        std::u16string rhs = trim(line.substr(best + std::u16string(pat->pat).size()));
        if (!rhs.empty() && (rhs[0] == u'+' || rhs[0] == u'-')) {
            e.activate = rhs[0] == u'+' ? 1 : -1;
            rhs = trim(rhs.substr(1));
        }
        const size_t colon = rhs.find(u':');
        const std::u16string to = colon == std::u16string::npos ? rhs : trim(rhs.substr(0, colon));
        if (lhs.empty() || to.empty()) {
            error = lineError(ln, "message needs sender and receiver");
            return false;
        }
        e.from = seqParticipant(out, lhs);
        e.to = seqParticipant(out, to);
        if (colon != std::u16string::npos) e.text = cleanLabel(rhs.substr(colon + 1));
        out.events.push_back(e);
    }
    if (!header) {
        error = "empty diagram";
        return false;
    }
    while (!frameStack.empty()) {   // 閉じ忘れは閉じる
        if (frameStack.back()) {
            SeqEvent e;
            e.kind = SeqEventKind::FrameEnd;
            out.events.push_back(e);
        }
        frameStack.pop_back();
    }
    if (out.participants.empty()) {
        error = "no participants";
        return false;
    }
    return true;
}

} // namespace typeset::handlers::mermaid
