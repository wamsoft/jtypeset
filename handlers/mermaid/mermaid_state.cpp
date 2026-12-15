/**
 * mermaid_state.cpp — stateDiagram（-v2）の解析・Flowchart への写し・描画
 *
 *   stateDiagram-v2
 *       [*] --> 待機
 *       待機 --> 実行 : 開始
 *       state 実行 {
 *           [*] --> 読む --> 書く --> [*]
 *       }
 *       state 分岐 <<choice>>
 *       note right of 待機 : 注記
 *
 * `[*]` は範囲（最上位・複合状態）ごとに開始（線の元）と終了（線の先）を 1 つずつ作る（mermaid と同じ）。
 * 複合状態は subgraph として組む。注記は破線でつないだノードとして層状配置に入れる（状態の真横には置かない）。
 * 並行区画の区切り `--` は読み飛ばす（区画を分けずに組む）。
 */

#include "mermaid_diagrams.hpp"
#include "mermaid_draw.hpp"
#include "mermaid_text.hpp"

namespace typeset::handlers::mermaid {

namespace {

bool isIdChar16(char16_t c) {
    return !(c == u' ' || c == u'\t' || c == u':' || c == u'{' || c == u'}' || c == u'"' || c == u',');
}

FlowDir parseDir(std::u16string d) {
    for (char16_t& c : d) c = static_cast<char16_t>(c >= u'a' && c <= u'z' ? c - u'a' + u'A' : c);
    if (d == u"LR") return FlowDir::LR;
    if (d == u"RL") return FlowDir::RL;
    if (d == u"BT") return FlowDir::BT;
    return FlowDir::TB;
}

class StateParser {
public:
    explicit StateParser(StateDiagram& d) : d_(d) {}

    int scope() const { return stack_.empty() ? -1 : stack_.back(); }

    /// 識別子（`:::cls` を外す）を状態の番号にする。[*] は範囲の開始／終了
    int ref(std::u16string token, bool asSource) {
        token = trim(token);
        std::vector<std::u16string> classes;
        for (size_t p = token.find(u":::"); p != std::u16string::npos; p = token.find(u":::")) {
            const std::u16string rest = token.substr(p + 3);
            token = trim(token.substr(0, p));
            for (const std::u16string& c : splitTriple(rest)) classes.push_back(c);
        }
        if (token == u"[*]") {
            const int sc = scope();
            const std::u16string id = std::u16string(asSource ? u"[*]start" : u"[*]end") + u"@" +
                                      std::u16string(1, static_cast<char16_t>(u'0' + (sc + 1) % 64));
            for (size_t k = 0; k < d_.nodes.size(); ++k)
                if (d_.nodes[k].id == id && d_.nodes[k].parent == sc) return static_cast<int>(k);
            StateNode n;
            n.id = id;
            n.kind = asSource ? StateKind::Start : StateKind::End;
            n.parent = sc;
            d_.nodes.push_back(n);
            return static_cast<int>(d_.nodes.size()) - 1;
        }
        const int k = node(token);
        for (auto& c : classes) d_.nodes[k].classes.push_back(c);
        return k;
    }

    int node(const std::u16string& id) {
        for (size_t k = 0; k < d_.nodes.size(); ++k)
            if (d_.nodes[k].id == id && d_.nodes[k].kind != StateKind::Start && d_.nodes[k].kind != StateKind::End)
                return static_cast<int>(k);
        StateNode n;
        n.id = id;
        n.label = decodeEntities(id);
        n.parent = scope();
        d_.nodes.push_back(n);
        return static_cast<int>(d_.nodes.size()) - 1;
    }

    static std::vector<std::u16string> splitTriple(const std::u16string& s) {
        std::vector<std::u16string> out;
        size_t a = 0;
        for (;;) {
            const size_t p = s.find(u":::", a);
            const std::u16string t = trim(s.substr(a, p == std::u16string::npos ? std::u16string::npos : p - a));
            if (!t.empty()) out.push_back(t);
            if (p == std::u16string::npos) break;
            a = p + 3;
        }
        return out;
    }

    bool line(const std::u16string& raw, size_t ln, std::string& error) {
        std::u16string s = trim(raw);
        if (inNote_ >= 0) {
            if (startsWithNoCase(s, 0, u"end note")) {
                inNote_ = -1;
                return true;
            }
            StateNode& n = d_.nodes[inNote_];
            n.label += (n.label.empty() ? u"" : u"\n") + decodeEntities(s);
            return true;
        }
        if (s.empty() || s.compare(0, 2, u"%%") == 0) return true;
        if (s == u"}") {
            if (stack_.empty()) {
                error = lineError(ln, "unmatched }");
                return false;
            }
            stack_.pop_back();
            return true;
        }
        if (s == u"--") return true;     // 並行区画の区切り（区画は分けない）
        const std::u16string w = firstWord(s);
        if (w == u"direction") {
            const FlowDir dir = parseDir(restAfterWord(s));
            if (stack_.empty()) d_.dir = dir;
            else d_.composites[stack_.back()].dir = dir;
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
            for (const std::u16string& id : splitComma(firstWordRaw(rest))) pendingClasses_.push_back({id, name});
            return true;
        }
        if (w == u"hide" || w == u"scale" || w == u"style" || w.compare(0, 3, u"acc") == 0 || w == u"click")
            return true;
        if (w == u"note") return note(s, ln, error);
        if (w == u"state") return state(restAfterWord(s), ln, error);
        // 遷移
        const size_t arrow = s.find(u"-->");
        if (arrow != std::u16string::npos) {
            std::u16string rhs = s.substr(arrow + 3);
            std::u16string label;
            const size_t colon = findColon(rhs);
            if (colon != std::u16string::npos) {
                label = decodeEntities(trim(rhs.substr(colon + 1)));
                rhs = rhs.substr(0, colon);
            }
            const std::u16string lhs = trim(s.substr(0, arrow));
            rhs = trim(rhs);
            if (lhs.empty() || rhs.empty()) {
                error = lineError(ln, "state expected around -->");
                return false;
            }
            StateTransition t;
            t.from = ref(lhs, true);
            t.to = ref(rhs, false);
            t.label = label;
            d_.transitions.push_back(t);
            return true;
        }
        // id : 説明
        const size_t colon = findColon(s);
        if (colon != std::u16string::npos) {
            const int k = ref(s.substr(0, colon), true);
            d_.nodes[k].desc.push_back(decodeEntities(trim(s.substr(colon + 1))));
            return true;
        }
        // 状態の宣言だけ
        for (char16_t c : s)
            if (!isIdChar16(c) && c != u':') {
                error = lineError(ln, "unexpected text");
                return false;
            }
        ref(s, true);
        return true;
    }

    void finish() {
        for (const auto& [id, name] : pendingClasses_) {
            for (StateNode& n : d_.nodes)
                if (n.id == id) n.classes.push_back(name);
            for (StateComposite& c : d_.composites)
                if (c.id == id) c.classes.push_back(name);
        }
    }

    bool open() const { return !stack_.empty() || inNote_ >= 0; }

private:
    /// `:::` を除いた最初の `:`
    static size_t findColon(const std::u16string& s) {
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != u':') continue;
            if (s.compare(i, 3, u":::") == 0) {
                i += 2;
                continue;
            }
            return i;
        }
        return std::u16string::npos;
    }

    bool state(std::u16string rest, size_t ln, std::string& error) {
        rest = trim(rest);
        bool opens = false;
        if (!rest.empty() && rest.back() == u'{') {
            opens = true;
            rest = trim(rest.substr(0, rest.size() - 1));
        }
        std::u16string id, label;
        bool hasLabel = false;
        if (!rest.empty() && rest[0] == u'"') {
            // state "名前" as id
            const size_t q = rest.find(u'"', 1);
            if (q == std::u16string::npos) {
                error = lineError(ln, "unterminated string");
                return false;
            }
            label = decodeEntities(rest.substr(1, q - 1));
            hasLabel = true;
            std::u16string after = trim(rest.substr(q + 1));
            if (!startsWithNoCase(after, 0, u"as ")) {
                error = lineError(ln, "'as' expected");
                return false;
            }
            id = trim(after.substr(3));
        } else {
            const size_t as = rest.find(u" as ");
            if (as != std::u16string::npos) {
                // state id as "名前"
                id = trim(rest.substr(0, as));
                label = cleanLabel(rest.substr(as + 4));
                hasLabel = true;
            } else {
                id = rest;
            }
        }
        // <<fork>> / <<join>> / <<choice>>
        StateKind kind = StateKind::Normal;
        const size_t lt = id.find(u"<<");
        if (lt != std::u16string::npos) {
            std::u16string tag = id.substr(lt);
            id = trim(id.substr(0, lt));
            for (char16_t& c : tag) c = lower(c);
            if (tag.find(u"fork") != std::u16string::npos) kind = StateKind::Fork;
            else if (tag.find(u"join") != std::u16string::npos) kind = StateKind::Join;
            else if (tag.find(u"choice") != std::u16string::npos) kind = StateKind::Choice;
        }
        // state id : 説明
        std::u16string desc;
        const size_t colon = findColon(id);
        if (colon != std::u16string::npos) {
            desc = decodeEntities(trim(id.substr(colon + 1)));
            id = trim(id.substr(0, colon));
        }
        std::vector<std::u16string> classes;
        const size_t cc = id.find(u":::");
        if (cc != std::u16string::npos) {
            classes = splitTriple(id.substr(cc + 3));
            id = trim(id.substr(0, cc));
        }
        if (id.empty()) {
            error = lineError(ln, "state id expected");
            return false;
        }
        if (opens) {
            StateComposite c;
            c.id = id;
            c.label = hasLabel ? label : decodeEntities(id);
            c.parent = scope();
            c.classes = classes;
            d_.composites.push_back(c);
            stack_.push_back(static_cast<int>(d_.composites.size()) - 1);
            return true;
        }
        const int k = node(id);
        StateNode& n = d_.nodes[k];
        if (hasLabel) n.label = label;
        if (kind != StateKind::Normal) n.kind = kind;
        if (!desc.empty()) n.desc.push_back(desc);
        for (auto& c : classes) n.classes.push_back(c);
        return true;
    }

    bool note(const std::u16string& s, size_t ln, std::string& error) {
        // note left of A : text / note right of A（複数行は end note まで）
        std::u16string rest = restAfterWord(s);
        if (!startsWithNoCase(rest, 0, u"left of ") && !startsWithNoCase(rest, 0, u"right of ")) {
            error = lineError(ln, "note left of / right of expected");
            return false;
        }
        rest = trim(rest.substr(rest.find(u" of ") + 4));
        std::u16string target = rest, text;
        const size_t colon = findColon(rest);
        if (colon != std::u16string::npos) {
            target = trim(rest.substr(0, colon));
            text = decodeEntities(trim(rest.substr(colon + 1)));
        }
        const int t = ref(target, true);
        StateNode n;
        n.id = u"[note]" + std::u16string(1, static_cast<char16_t>(u'0' + d_.nodes.size() % 64));
        n.kind = StateKind::Note;
        n.label = text;
        n.parent = d_.nodes[t].parent;
        d_.nodes.push_back(n);
        const int k = static_cast<int>(d_.nodes.size()) - 1;
        StateTransition tr;
        tr.from = t;
        tr.to = k;
        tr.noteLink = true;
        d_.transitions.push_back(tr);
        if (colon == std::u16string::npos) inNote_ = k;
        return true;
    }

    StateDiagram& d_;
    std::vector<int> stack_;
    int inNote_ = -1;
    std::vector<std::pair<std::u16string, std::u16string>> pendingClasses_;
};

bool inComposite(const StateDiagram& d, int c, int anc) {
    for (; c >= 0; c = d.composites[c].parent)
        if (c == anc) return true;
    return false;
}

} // namespace

bool parseState(const std::u16string& src, StateDiagram& out, std::string& error) {
    out = StateDiagram{};
    StateParser p(out);
    bool header = false;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        const std::u16string s = trim(lines[ln]);
        if (!header) {
            if (s.empty() || s.compare(0, 2, u"%%") == 0) continue;
            const std::u16string w = firstWord(s);
            if (w != u"statediagram" && w != u"statediagram-v2") {
                error = lineError(ln, "stateDiagram expected");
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
        error = "unclosed state { or note";
        return false;
    }
    p.finish();
    // 複合状態と同じ id の状態（先に線で参照されたもの）は複合状態への線にする
    for (int c = 0; c < static_cast<int>(out.composites.size()); ++c) {
        for (int n = 0; n < static_cast<int>(out.nodes.size()); ++n) {
            if (out.nodes[n].id != out.composites[c].id || out.nodes[n].kind != StateKind::Normal) continue;
            for (StateTransition& t : out.transitions) {
                if (t.from == n) { t.from = -1; t.fromComposite = c; }
                if (t.to == n) { t.to = -1; t.toComposite = c; }
            }
            out.nodes.erase(out.nodes.begin() + n);
            for (StateTransition& t : out.transitions) {
                if (t.from > n) --t.from;
                if (t.to > n) --t.to;
            }
            --n;
        }
    }
    // 中身の無い複合状態は普通の状態にする
    for (int c = 0; c < static_cast<int>(out.composites.size()); ++c) {
        bool any = false;
        for (const StateNode& n : out.nodes)
            if (n.parent >= 0 && inComposite(out, n.parent, c)) any = true;
        if (any) continue;
        StateNode n;
        n.id = out.composites[c].id;
        n.label = out.composites[c].label;
        n.parent = out.composites[c].parent;
        n.classes = out.composites[c].classes;
        out.nodes.push_back(n);
        const int k = static_cast<int>(out.nodes.size()) - 1;
        for (StateTransition& t : out.transitions) {
            if (t.fromComposite == c) { t.fromComposite = -1; t.from = k; }
            if (t.toComposite == c) { t.toComposite = -1; t.to = k; }
        }
    }
    return true;
}

Flowchart stateToFlowchart(const StateDiagram& d, const MeasureFn& measure, float fs) {
    Flowchart f;
    f.dir = d.dir;
    f.classDefs = d.classDefs;
    const bool horizontal = d.dir == FlowDir::LR || d.dir == FlowDir::RL;
    // 中身の無い複合状態は parseState が普通の状態にしたので、ここでは中身のあるものだけを subgraph にする
    std::vector<int> clusterOf(d.composites.size(), -1);
    for (size_t c = 0; c < d.composites.size(); ++c) {
        bool any = false;
        for (const StateNode& n : d.nodes)
            if (n.parent >= 0 && inComposite(d, n.parent, static_cast<int>(c))) any = true;
        if (!any) continue;
        FlowCluster fc;
        fc.id = d.composites[c].id;
        fc.label = d.composites[c].label;
        fc.dir = d.composites[c].dir;
        fc.classes = d.composites[c].classes;
        clusterOf[c] = static_cast<int>(f.clusters.size());
        f.clusters.push_back(fc);
    }
    for (size_t c = 0; c < d.composites.size(); ++c)
        if (clusterOf[c] >= 0 && d.composites[c].parent >= 0) f.clusters[clusterOf[c]].parent = clusterOf[d.composites[c].parent];
    for (const StateNode& n : d.nodes) {
        FlowNode fn;
        fn.id = n.id;
        fn.label = n.label;
        fn.shaped = true;
        fn.cluster = n.parent >= 0 ? clusterOf[n.parent] : -1;
        fn.classes = n.classes;
        switch (n.kind) {
        case StateKind::Start:
            fn.shape = NodeShape::Circle;
            fn.fixedSize = Size{fs * 1.1f, fs * 1.1f};
            break;
        case StateKind::End:
            fn.shape = NodeShape::Circle;
            fn.fixedSize = Size{fs * 1.3f, fs * 1.3f};
            break;
        case StateKind::Fork:
        case StateKind::Join:
            fn.shape = NodeShape::Rect;
            fn.fixedSize = horizontal ? Size{fs * 0.55f, fs * 5.0f} : Size{fs * 5.0f, fs * 0.55f};
            break;
        case StateKind::Choice:
            fn.shape = NodeShape::Diamond;
            fn.fixedSize = Size{fs * 1.9f, fs * 1.9f};
            break;
        case StateKind::Note: {
            fn.shape = NodeShape::Rect;
            const Size ts = measure(n.label);
            fn.fixedSize = Size{ts.w + fs * 1.2f, ts.h + fs * 0.8f};
            break;
        }
        case StateKind::Normal: {
            fn.shape = NodeShape::Round;
            Size ts = measure(n.label);
            if (!n.desc.empty()) {
                std::u16string all;
                for (const auto& l : n.desc) all += (all.empty() ? u"" : u"\n") + l;
                const Size ds = measure(all);
                ts = Size{std::max(ts.w, ds.w), ts.h + ds.h + fs * 0.6f};
            }
            fn.fixedSize = Size{std::max(ts.w + fs * 1.6f, fs * 3.0f), ts.h + fs * 1.0f};
            break;
        }
        }
        f.nodes.push_back(fn);
    }
    // 見た目（classDef default → class）
    for (FlowNode& n : f.nodes) {
        StyleProps p;
        if (auto it = d.classDefs.find(u"default"); it != d.classDefs.end()) p.merge(it->second);
        for (const auto& c : n.classes)
            if (auto it = d.classDefs.find(c); it != d.classDefs.end()) p.merge(it->second);
        n.paint = p;
    }
    for (FlowCluster& c : f.clusters)
        for (const auto& cn : c.classes)
            if (auto it = d.classDefs.find(cn); it != d.classDefs.end()) c.paint.merge(it->second);
    // 複合状態への線の端: 入る線は中の最初の状態、出る線は中の最後の状態
    auto rep = [&](int comp, bool last) {
        int r = 0;
        bool found = false;
        for (size_t k = 0; k < d.nodes.size(); ++k)
            if (d.nodes[k].parent >= 0 && inComposite(d, d.nodes[k].parent, comp)) {
                if (!found || last) r = static_cast<int>(k);
                found = true;
                if (!last) break;
            }
        return r;
    };
    for (const StateTransition& t : d.transitions) {
        FlowEdge e;
        e.from = t.fromComposite >= 0 ? rep(t.fromComposite, true) : t.from;
        e.to = t.toComposite >= 0 ? rep(t.toComposite, false) : t.to;
        e.fromCluster = t.fromComposite >= 0 ? clusterOf[t.fromComposite] : -1;
        e.toCluster = t.toComposite >= 0 ? clusterOf[t.toComposite] : -1;
        e.label = t.label;
        if (t.noteLink) {
            e.style = LineStyle::Dotted;
            e.headEnd = EdgeHead::None;
        }
        // 自分の中の状態への線は描かない（flowchart と同じ）
        if ((e.fromCluster >= 0 && f.nodes[e.to].cluster >= 0 && [&] {
                for (int k = f.nodes[e.to].cluster; k >= 0; k = f.clusters[k].parent)
                    if (k == e.fromCluster) return true;
                return false;
            }()) ||
            (e.toCluster >= 0 && f.nodes[e.from].cluster >= 0 && [&] {
                for (int k = f.nodes[e.from].cluster; k >= 0; k = f.clusters[k].parent)
                    if (k == e.toCluster) return true;
                return false;
            }()))
            continue;
        f.edges.push_back(e);
    }
    return f;
}

obj::ObjectResult renderState(Canvas& cv, const StateDiagram& d, const Theme& th) {
    const float fs = cv.fontSize();
    const Flowchart f = stateToFlowchart(d, [&](const std::u16string& s) { return cv.measure(s); }, fs);
    const float lw = std::max(0.5f, fs * 0.08f);
    GraphHooks hooks;
    hooks.node = [&](size_t i, const PlacedNode& pn) {
        const StateNode& n = d.nodes[i];
        const StyleProps& sp = f.nodes[i].paint;
        const Rect& b = pn.box;
        const Color fill = sp.fill.value_or(th.nodeFill), stroke = sp.stroke.value_or(th.nodeStroke);
        const Color textColor = sp.color.value_or(th.text);
        const float w = sp.strokeWidth >= 0.0f ? lw * sp.strokeWidth : lw;
        Path p;
        switch (n.kind) {
        case StateKind::Start:
            p.addEllipse(b);
            cv.fillStroke(p, th.edge, std::nullopt, 0.0f);
            return true;
        case StateKind::End: {
            p.addEllipse(b);
            cv.fillStroke(p, hex(0xFFFFFF), th.edge, lw * 1.2f);
            Path q;
            const float g = b.w * 0.22f;
            q.addEllipse(Rect{b.x + g, b.y + g, b.w - 2 * g, b.h - 2 * g});
            cv.fillStroke(q, th.edge, std::nullopt, 0.0f);
            return true;
        }
        case StateKind::Fork:
        case StateKind::Join:
            roundRectPath(p, b, std::min(b.w, b.h) * 0.3f);
            cv.fillStroke(p, th.edge, std::nullopt, 0.0f);
            return true;
        case StateKind::Choice: {
            const std::vector<Point> poly = nodeOutline(NodeShape::Diamond, b);
            p.moveTo(poly[0].x, poly[0].y);
            for (size_t k = 1; k < poly.size(); ++k) p.lineTo(poly[k].x, poly[k].y);
            p.close();
            cv.fillStroke(p, fill, stroke, w);
            return true;
        }
        case StateKind::Note:
            p.addRect(b);
            cv.fillStroke(p, th.noteFill, th.noteStroke, lw);
            cv.text(n.label, Point{b.x + b.w * 0.5f, b.y + b.h * 0.5f}, th.text);
            return true;
        case StateKind::Normal:
            break;
        }
        roundRectPath(p, b, fs * 0.45f);
        cv.fillStroke(p, fill, stroke, w);
        const bool bold = sp.bold.value_or(false);
        if (n.desc.empty()) {
            cv.text(n.label, Point{b.x + b.w * 0.5f, b.y + b.h * 0.5f}, textColor, bold);
            return true;
        }
        // 名前 / 区切り線 / 説明
        std::u16string all;
        for (const auto& l : n.desc) all += (all.empty() ? u"" : u"\n") + l;
        const Size ns = cv.measure(n.label, bold), ds = cv.measure(all);
        const float top = b.y + (b.h - (ns.h + ds.h + fs * 0.6f)) * 0.5f;
        cv.text(n.label, Point{b.x + b.w * 0.5f, top + ns.h * 0.5f}, textColor, bold);
        Path sep;
        sep.addLine({b.x, top + ns.h + fs * 0.3f}, {b.right(), top + ns.h + fs * 0.3f});
        cv.fillStroke(sep, std::nullopt, stroke, w);
        cv.text(all, Point{b.x + b.w * 0.5f, top + ns.h + fs * 0.6f + ds.h * 0.5f}, textColor);
        return true;
    };
    hooks.cluster = [&](size_t c, const PlacedCluster& pc) {
        const StyleProps& sp = f.clusters[c].paint;
        Path p;
        roundRectPath(p, pc.box, fs * 0.45f);
        cv.fillStroke(p, sp.fill.value_or(hex(0xFFFFFF)), sp.stroke.value_or(th.nodeStroke), lw);
        // 見出しの帯
        const float band = pc.labelBox.bottom() - pc.box.y + fs * 0.1f;
        Path head;
        roundRectPath(head, Rect{pc.box.x, pc.box.y, pc.box.w, band}, fs * 0.45f);
        cv.fillStroke(head, sp.fill.value_or(th.nodeFill), std::nullopt, 0.0f);
        Path sep;
        sep.addLine({pc.box.x, pc.box.y + band}, {pc.box.right(), pc.box.y + band});
        cv.fillStroke(sep, std::nullopt, sp.stroke.value_or(th.nodeStroke), lw);
        Path frame;
        roundRectPath(frame, pc.box, fs * 0.45f);
        cv.fillStroke(frame, std::nullopt, sp.stroke.value_or(th.nodeStroke), lw);
        cv.text(f.clusters[c].label, Point{pc.labelBox.x + pc.labelBox.w * 0.5f, pc.labelBox.y + pc.labelBox.h * 0.5f},
                sp.color.value_or(th.text));
        return true;
    };
    const FlowLayout lay = drawGraph(cv, f, th, hooks);
    return obj::makeResult(lay.size, 0.0f, std::move(cv.items));
}

} // namespace typeset::handlers::mermaid
