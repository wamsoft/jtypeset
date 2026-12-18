#include "md_tree.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <regex>

#include <md4c.h>

namespace typeset::md {

// ------------------------------------------------------------------------------
// 文字参照
// ------------------------------------------------------------------------------

namespace {

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

struct NamedEntity {
    const char* name;
    uint32_t cp;
};

// よく使う名前付き参照（HTML5 の全 2000 余りは持たない。知らない名前はそのまま出す）
const NamedEntity kEntities[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xA0},
    {"copy", 0xA9}, {"reg", 0xAE}, {"trade", 0x2122}, {"hellip", 0x2026}, {"mdash", 0x2014},
    {"ndash", 0x2013}, {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201C}, {"rdquo", 0x201D},
    {"laquo", 0xAB}, {"raquo", 0xBB}, {"times", 0xD7}, {"divide", 0xF7}, {"plusmn", 0xB1},
    {"deg", 0xB0}, {"micro", 0xB5}, {"para", 0xB6}, {"sect", 0xA7}, {"middot", 0xB7},
    {"bull", 0x2022}, {"dagger", 0x2020}, {"Dagger", 0x2021}, {"permil", 0x2030}, {"prime", 0x2032},
    {"Prime", 0x2033}, {"larr", 0x2190}, {"uarr", 0x2191}, {"rarr", 0x2192}, {"darr", 0x2193},
    {"harr", 0x2194}, {"lArr", 0x21D0}, {"rArr", 0x21D2}, {"hArr", 0x21D4}, {"le", 0x2264},
    {"ge", 0x2265}, {"ne", 0x2260}, {"asymp", 0x2248}, {"equiv", 0x2261}, {"infin", 0x221E},
    {"minus", 0x2212}, {"sum", 0x2211}, {"prod", 0x220F}, {"radic", 0x221A}, {"part", 0x2202},
    {"nabla", 0x2207}, {"isin", 0x2208}, {"notin", 0x2209}, {"cap", 0x2229}, {"cup", 0x222A},
    {"sub", 0x2282}, {"sup", 0x2283}, {"and", 0x2227}, {"or", 0x2228}, {"not", 0xAC},
    {"forall", 0x2200}, {"exist", 0x2203}, {"empty", 0x2205}, {"int", 0x222B}, {"there4", 0x2234},
    {"alpha", 0x3B1}, {"beta", 0x3B2}, {"gamma", 0x3B3}, {"delta", 0x3B4}, {"epsilon", 0x3B5},
    {"zeta", 0x3B6}, {"eta", 0x3B7}, {"theta", 0x3B8}, {"iota", 0x3B9}, {"kappa", 0x3BA},
    {"lambda", 0x3BB}, {"mu", 0x3BC}, {"nu", 0x3BD}, {"xi", 0x3BE}, {"omicron", 0x3BF}, {"pi", 0x3C0},
    {"rho", 0x3C1}, {"sigma", 0x3C3}, {"tau", 0x3C4}, {"upsilon", 0x3C5}, {"phi", 0x3C6},
    {"chi", 0x3C7}, {"psi", 0x3C8}, {"omega", 0x3C9}, {"Alpha", 0x391}, {"Beta", 0x392},
    {"Gamma", 0x393}, {"Delta", 0x394}, {"Theta", 0x398}, {"Lambda", 0x39B}, {"Pi", 0x3A0},
    {"Sigma", 0x3A3}, {"Phi", 0x3A6}, {"Psi", 0x3A8}, {"Omega", 0x3A9}, {"yen", 0xA5},
    {"euro", 0x20AC}, {"pound", 0xA3}, {"cent", 0xA2}, {"iexcl", 0xA1}, {"iquest", 0xBF},
    {"shy", 0xAD}, {"zwj", 0x200D}, {"zwnj", 0x200C}, {"ensp", 0x2002}, {"emsp", 0x2003},
    {"thinsp", 0x2009}, {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE}, {"sup2", 0xB2},
    {"sup3", 0xB3}, {"auml", 0xE4}, {"ouml", 0xF6}, {"uuml", 0xFC}, {"Auml", 0xC4}, {"Ouml", 0xD6},
    {"Uuml", 0xDC}, {"szlig", 0xDF}, {"eacute", 0xE9}, {"egrave", 0xE8}, {"agrave", 0xE0},
    {"aacute", 0xE1}, {"ccedil", 0xE7}, {"ntilde", 0xF1}, {"oacute", 0xF3}, {"iacute", 0xED},
    {"uacute", 0xFA}, {"Eacute", 0xC9}, {"check", 0x2713}, {"star", 0x2606}, {"hearts", 0x2665},
};

} // namespace

std::string decodeEntity(const std::string& e) {
    if (e.size() < 3 || e.front() != '&' || e.back() != ';') return e;
    const std::string body = e.substr(1, e.size() - 2);
    std::string out;
    if (!body.empty() && body[0] == '#') {
        const bool hex = body.size() > 1 && (body[1] == 'x' || body[1] == 'X');
        const std::string digits = body.substr(hex ? 2 : 1);
        if (digits.empty()) return e;
        char* end = nullptr;
        const unsigned long cp = std::strtoul(digits.c_str(), &end, hex ? 16 : 10);
        if (!end || *end != '\0') return e;
        appendUtf8(out, static_cast<uint32_t>(cp));
        return out;
    }
    for (const NamedEntity& ne : kEntities) {
        if (body == ne.name) {
            appendUtf8(out, ne.cp);
            return out;
        }
    }
    return e;
}

std::string Node::plainText() const {
    std::string s;
    switch (kind) {
    case NodeKind::Text:
    case NodeKind::CodeSpan:
    case NodeKind::Math:
    case NodeKind::MathDisplay: s += text; break;
    case NodeKind::SoftBreak:
    case NodeKind::HardBreak: s += ' '; break;
    default: break;
    }
    for (const Node& c : children) s += c.plainText();
    return s;
}

// ------------------------------------------------------------------------------
// md4c → 木
// ------------------------------------------------------------------------------

namespace {

std::string attr(const MD_ATTRIBUTE& a) {
    std::string out;
    if (!a.text || a.size == 0) return out;
    if (!a.substr_offsets || !a.substr_types) return std::string(a.text, a.size);
    for (int i = 0; a.substr_offsets[i] < a.size; ++i) {
        const MD_OFFSET b = a.substr_offsets[i];
        const MD_OFFSET e = a.substr_offsets[i + 1];
        const std::string piece(a.text + b, e - b);
        switch (a.substr_types[i]) {
        case MD_TEXT_ENTITY: out += decodeEntity(piece); break;
        case MD_TEXT_NULLCHAR: out += "\xEF\xBF\xBD"; break;
        default: out += piece; break;
        }
    }
    return out;
}

struct TreeBuilder {
    Node root;
    std::vector<Node*> stack;
    bool inHead = false;
    // 行範囲の記録（base が null なら記録しない）
    const char* base = nullptr;
    size_t baseSize = 0;
    std::vector<size_t> lineStarts;          ///< 解析するテキストの各行の先頭のオフセット
    const std::vector<int>* origin = nullptr; ///< 解析するテキストの行 → 元の入力の行（null なら同じ）

    void track(const std::string& text, const std::vector<int>* lineOrigin) {
        base = text.data();
        baseSize = text.size();
        origin = lineOrigin;
        lineStarts.assign(1, 0);
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') lineStarts.push_back(i + 1);
    }
    int lineOf(size_t offset) const {
        auto it = std::upper_bound(lineStarts.begin(), lineStarts.end(), offset);
        const size_t l = static_cast<size_t>(it - lineStarts.begin()) - 1;
        if (origin) return l < origin->size() ? (*origin)[l] : -1;
        return static_cast<int>(l);
    }
    /// テキストが入力のバッファの中なら、その行を今のノードの範囲に入れる
    void note(const char* s, size_t size) {
        if (!base || size == 0 || s < base || s + size > base + baseSize) return;
        const size_t b = static_cast<size_t>(s - base);
        const int lb = lineOf(b);
        const int le = lineOf(b + size - 1);
        if (lb < 0 || le < 0) return;
        top()->extendLines(std::min(lb, le), std::max(lb, le) + 1);
    }

    TreeBuilder() { stack.push_back(&root); }
    Node* top() { return stack.back(); }

    /// 入れ子の深さの上限。越えた分は今のノードに平らに入れる（`>` を 2 万重ねた文書などで、木をたどる再帰が
    /// スタックを溢れさせないように。ふつうの文書はここまで深くならない）
    static constexpr size_t kMaxDepth = 256;

    Node* push(NodeKind k) {
        Node* t = top();
        if (stack.size() > kMaxDepth) {   // 同じノードをもう一度積む（pop と対にするため）
            stack.push_back(t);
            return t;
        }
        t->children.emplace_back();
        Node* n = &t->children.back();
        n->kind = k;
        stack.push_back(n);
        return n;
    }
    void pop() {
        if (stack.size() <= 1) return;
        const Node* child = stack.back();
        stack.pop_back();
        if (stack.back() != child) stack.back()->extendLines(child->lineBegin, child->lineEnd);
    }

    void appendText(const std::string& s) {
        Node* t = top();
        if (!t->children.empty() && t->children.back().kind == NodeKind::Text) {
            t->children.back().text += s;
            return;
        }
        Node n;
        n.kind = NodeKind::Text;
        n.text = s;
        t->children.push_back(std::move(n));
    }
    void addLeaf(NodeKind k, const std::string& s = std::string()) {
        Node n;
        n.kind = k;
        n.text = s;
        top()->children.push_back(std::move(n));
    }
    bool collecting() const {
        const NodeKind k = stack.back()->kind;
        return k == NodeKind::CodeSpan || k == NodeKind::Math || k == NodeKind::MathDisplay ||
               k == NodeKind::CodeBlock || k == NodeKind::HtmlBlock;
    }

    static int enterBlock(MD_BLOCKTYPE type, void* detail, void* ud) {
        auto* b = static_cast<TreeBuilder*>(ud);
        switch (type) {
        case MD_BLOCK_DOC: break;
        case MD_BLOCK_QUOTE: b->push(NodeKind::Blockquote); break;
        case MD_BLOCK_UL: {
            Node* n = b->push(NodeKind::BulletList);
            n->tight = static_cast<MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0;
            break;
        }
        case MD_BLOCK_OL: {
            Node* n = b->push(NodeKind::OrderedList);
            auto* d = static_cast<MD_BLOCK_OL_DETAIL*>(detail);
            n->tight = d->is_tight != 0;
            n->start = d->start;
            break;
        }
        case MD_BLOCK_LI: b->push(NodeKind::ListItem); break;
        case MD_BLOCK_HR: b->push(NodeKind::Rule); break;
        case MD_BLOCK_H: {
            Node* n = b->push(NodeKind::Heading);
            n->level = static_cast<int>(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
            break;
        }
        case MD_BLOCK_CODE: {
            Node* n = b->push(NodeKind::CodeBlock);
            n->info = attr(static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->info);
            break;
        }
        case MD_BLOCK_HTML: b->push(NodeKind::HtmlBlock); break;
        case MD_BLOCK_P: b->push(NodeKind::Paragraph); break;
        case MD_BLOCK_TABLE: b->push(NodeKind::Table); break;
        case MD_BLOCK_THEAD: b->push(NodeKind::TableHead); b->inHead = true; break;
        case MD_BLOCK_TBODY: b->push(NodeKind::TableBody); break;
        case MD_BLOCK_TR: b->push(NodeKind::TableRow); break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            Node* n = b->push(NodeKind::TableCell);
            n->align = static_cast<int>(static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align);
            n->header = type == MD_BLOCK_TH || b->inHead;
            break;
        }
        }
        return 0;
    }
    static int leaveBlock(MD_BLOCKTYPE type, void*, void* ud) {
        auto* b = static_cast<TreeBuilder*>(ud);
        if (type == MD_BLOCK_DOC) return 0;
        if (type == MD_BLOCK_THEAD) b->inHead = false;
        b->pop();
        return 0;
    }
    static int enterSpan(MD_SPANTYPE type, void* detail, void* ud) {
        auto* b = static_cast<TreeBuilder*>(ud);
        switch (type) {
        case MD_SPAN_EM: b->push(NodeKind::Emphasis); break;
        case MD_SPAN_STRONG: b->push(NodeKind::Strong); break;
        case MD_SPAN_A: {
            Node* n = b->push(NodeKind::Link);
            auto* d = static_cast<MD_SPAN_A_DETAIL*>(detail);
            n->href = attr(d->href);
            n->title = attr(d->title);
            break;
        }
        case MD_SPAN_IMG: {
            Node* n = b->push(NodeKind::Image);
            auto* d = static_cast<MD_SPAN_IMG_DETAIL*>(detail);
            n->href = attr(d->src);
            n->title = attr(d->title);
            break;
        }
        case MD_SPAN_CODE: b->push(NodeKind::CodeSpan); break;
        case MD_SPAN_DEL: b->push(NodeKind::Strike); break;
        case MD_SPAN_LATEXMATH: b->push(NodeKind::Math); break;
        case MD_SPAN_LATEXMATH_DISPLAY: b->push(NodeKind::MathDisplay); break;
        case MD_SPAN_WIKILINK: b->push(NodeKind::Link); break;
        case MD_SPAN_U: b->push(NodeKind::Underline); break;
        }
        return 0;
    }
    static int leaveSpan(MD_SPANTYPE, void*, void* ud) {
        static_cast<TreeBuilder*>(ud)->pop();
        return 0;
    }
    static int text(MD_TEXTTYPE type, const MD_CHAR* s, MD_SIZE size, void* ud) {
        auto* b = static_cast<TreeBuilder*>(ud);
        const std::string str(s, size);
        b->note(s, size);
        if (b->collecting()) {
            switch (type) {
            case MD_TEXT_SOFTBR:
            case MD_TEXT_BR: b->top()->text += (b->top()->kind == NodeKind::CodeBlock ? "\n" : " "); break;
            case MD_TEXT_ENTITY: b->top()->text += decodeEntity(str); break;
            case MD_TEXT_NULLCHAR: b->top()->text += "\xEF\xBF\xBD"; break;
            default: b->top()->text += str; break;
            }
            return 0;
        }
        switch (type) {
        case MD_TEXT_NORMAL: b->appendText(str); break;
        case MD_TEXT_NULLCHAR: b->appendText("\xEF\xBF\xBD"); break;
        case MD_TEXT_ENTITY: b->appendText(decodeEntity(str)); break;
        case MD_TEXT_BR: b->addLeaf(NodeKind::HardBreak); break;
        case MD_TEXT_SOFTBR: b->addLeaf(NodeKind::SoftBreak); break;
        case MD_TEXT_HTML: b->addLeaf(NodeKind::HtmlInline, str); break;
        case MD_TEXT_CODE:
        case MD_TEXT_LATEXMATH: b->appendText(str); break;
        }
        return 0;
    }
};

// ---- 前処理 ----

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string l = text.substr(start, end - start);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(std::move(l));
        if (end == text.size()) break;
        start = end + 1;
    }
    return lines;
}

bool isBlank(const std::string& l) { return l.find_first_not_of(" \t") == std::string::npos; }

int indentOf(const std::string& l) {
    int n = 0;
    for (char c : l) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4 - (n % 4);
        else break;
    }
    return n;
}

/// 字下げを最大 n 桁ぶん外す
std::string dedent(const std::string& l, int n) {
    int col = 0;
    size_t i = 0;
    while (i < l.size() && col < n) {
        if (l[i] == ' ') ++col;
        else if (l[i] == '\t') col += 4 - (col % 4);
        else break;
        ++i;
    }
    return l.substr(i);
}

/// fence の開き／閉じ（``` / ~~~）なら記号と長さ
bool fenceOf(const std::string& l, char& ch, size_t& len) {
    if (indentOf(l) >= 4) return false;
    const size_t i = l.find_first_not_of(' ');
    if (i == std::string::npos) return false;
    const char c = l[i];
    if (c != '`' && c != '~') return false;
    size_t n = 0;
    while (i + n < l.size() && l[i + n] == c) ++n;
    if (n < 3) return false;
    ch = c;
    len = n;
    return true;
}

const std::regex& footnoteDefRe() {
    static const std::regex re(R"(^ {0,3}\[\^([^\]\s]+)\]:[ \t]?(.*)$)");
    return re;
}

/// "$$" の後ろが空か "(label)" なら true（label を返す）
bool mathCloseTail(const std::string& tail, std::string& label) {
    static const std::regex re(R"(^\s*(?:\((\S+)\))?\s*$)");
    std::smatch m;
    if (!std::regex_match(tail, m, re)) return false;
    label = m[1].str();
    return true;
}

/**
 * 行頭の `$$` で始まる別行立ての数式（markdown-it の dollarmath と同じ: 閉じの `$$` の後ろに `(label)` を書ける）を
 * fence（info が "$$math <label>"）に置き換える。md4c の $$ は行内の span なので、中に `- ` などの行があると
 * 箇条書きとして切られる。fence にすれば中身はそのまま変換器に届く
 */
std::vector<std::string> mathBlocksToFences(const std::vector<std::string>& lines, std::vector<int>& origin) {
    static const std::string kFence = "~~~~~~~~~~";
    std::vector<std::string> out;
    origin.clear();
    // out へ足す行と、その元の行を一緒に記録する
    struct Out {
        std::vector<std::string>& lines;
        std::vector<int>& origin;
        void push_back(const std::string& l, size_t from) {
            lines.push_back(l);
            origin.push_back(static_cast<int>(from));
        }
    } o{out, origin};
    char fenceCh = 0;
    size_t fenceLen = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        char ch;
        size_t len;
        if (fenceCh) {
            if (fenceOf(l, ch, len) && ch == fenceCh && len >= fenceLen &&
                l.find_first_not_of(std::string(1, ch) + " \t") == std::string::npos)
                fenceCh = 0;
            o.push_back(l, i);
            continue;
        }
        if (fenceOf(l, ch, len)) {
            fenceCh = ch;
            fenceLen = len;
            o.push_back(l, i);
            continue;
        }
        const size_t s = l.find_first_not_of(' ');
        if (s == std::string::npos || s > 3 || l.compare(s, 2, "$$") != 0) {
            o.push_back(l, i);
            continue;
        }
        const std::string after = l.substr(s + 2);
        std::string label;
        // 1 行で閉じる: $$ x $$ (label)
        const size_t q = after.find("$$");
        if (q != std::string::npos) {
            if (!mathCloseTail(after.substr(q + 2), label)) {
                o.push_back(l, i);
                continue;
            }
            o.push_back(kFence + "$$math " + label, i);
            o.push_back(after.substr(0, q), i);
            o.push_back(kFence, i);
            continue;
        }
        // 複数行: 閉じの $$ がある行を探す
        size_t j = i + 1;
        size_t closeAt = std::string::npos;
        for (; j < lines.size(); ++j) {
            const size_t c = lines[j].rfind("$$");
            if (c != std::string::npos && mathCloseTail(lines[j].substr(c + 2), label)) {
                closeAt = c;
                break;
            }
        }
        if (closeAt == std::string::npos) {
            o.push_back(l, i);
            continue;
        }
        o.push_back(kFence + "$$math " + label, i);
        if (!isBlank(after)) o.push_back(after, i);
        for (size_t k = i + 1; k < j; ++k) o.push_back(lines[k], k);
        const std::string last = lines[j].substr(0, closeAt);
        if (!isBlank(last)) o.push_back(last, j);
        o.push_back(kFence, j);
        i = j;
    }
    return out;
}

} // namespace

unsigned markdownFlags() { return MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_LATEXMATHSPANS; }

namespace {

/// md4c で木にする。track なら行範囲を記録する（origin は解析するテキストの行 → 元の入力の行）
Node parseTree(const std::string& text, bool track, const std::vector<int>* origin) {
    TreeBuilder b;
    if (track) b.track(text, origin);
    MD_PARSER p{};
    p.abi_version = 0;
    p.flags = markdownFlags();
    p.enter_block = &TreeBuilder::enterBlock;
    p.leave_block = &TreeBuilder::leaveBlock;
    p.enter_span = &TreeBuilder::enterSpan;
    p.leave_span = &TreeBuilder::leaveSpan;
    p.text = &TreeBuilder::text;
    md_parse(text.data(), static_cast<MD_SIZE>(text.size()), &p, &b);
    b.root.kind = NodeKind::Document;
    return std::move(b.root);
}

} // namespace

Node parseBlocks(const std::string& text) { return parseTree(text, true, nullptr); }

namespace {

bool isCjk(char32_t c) {
    return (c >= 0x1100 && c <= 0x11FF) || (c >= 0x2E80 && c <= 0x2FFF) || (c >= 0x3000 && c <= 0x303F) ||
           (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3100 && c <= 0x31FF) || (c >= 0x3200 && c <= 0x9FFF) ||
           (c >= 0xA960 && c <= 0xA97F) || (c >= 0xAC00 && c <= 0xD7FF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF);
}

bool isSpace(char32_t c) { return c == 0 || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x3000; }

/// s の i から始まる 1 文字
char32_t cpAt(const std::string& s, size_t i) {
    if (i >= s.size()) return 0;
    const auto b = static_cast<unsigned char>(s[i]);
    const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
    char32_t c = n == 1 ? b : n == 2 ? (b & 0x1F) : n == 3 ? (b & 0x0F) : (b & 0x07);
    for (int k = 1; k < n && i + k < s.size(); ++k) c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    return c;
}

/// s の i の直前の 1 文字
char32_t cpBefore(const std::string& s, size_t i) {
    if (i == 0 || i > s.size()) return 0;
    size_t k = i - 1;
    while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
    return cpAt(s, k);
}

/// 兄弟の境の向こうの文字: 文字列ならその端、改行は空白、ほかの行内要素（コード・リンクなど）は空白でない文字
constexpr char32_t kOther = 0xFFFC;
char32_t edgeOf(const Node& n, bool last) {
    if (n.kind == NodeKind::Text) return n.text.empty() ? 0 : (last ? cpBefore(n.text, n.text.size()) : cpAt(n.text, 0));
    if (n.kind == NodeKind::SoftBreak || n.kind == NodeKind::HardBreak) return ' ';
    return kOther;
}

struct Mark {
    size_t node;
    size_t off;
    char32_t before, after;
};

Node textNode(const Node& like, std::string text) {
    Node t;
    t.kind = NodeKind::Text;
    t.text = std::move(text);
    t.lineBegin = like.lineBegin;
    t.lineEnd = like.lineEnd;
    return t;
}

void closeIn(std::vector<Node>& ch) {
    for (Node& c : ch) closeIn(c.children);
    // 文字のまま残った "**"（ちょうど 2 つの * の並び）
    std::vector<Mark> marks;
    for (size_t i = 0; i < ch.size(); ++i) {
        if (ch[i].kind != NodeKind::Text) continue;
        const std::string& t = ch[i].text;
        for (size_t k = 0; k + 1 < t.size();) {
            if (t[k] != '*') { ++k; continue; }
            size_t e = k;
            while (e < t.size() && t[e] == '*') ++e;
            if (e - k == 2) {
                const char32_t before = k > 0 ? cpBefore(t, k) : (i > 0 ? edgeOf(ch[i - 1], true) : 0);
                const char32_t after = e < t.size() ? cpAt(t, e) : (i + 1 < ch.size() ? edgeOf(ch[i + 1], false) : 0);
                marks.push_back(Mark{i, k, before, after});
            }
            k = e;
        }
    }
    if (marks.size() < 2) return;
    std::vector<std::pair<Mark, Mark>> pairs;
    for (size_t a = 0; a + 1 < marks.size(); ++a) {
        const Mark& open = marks[a];
        if (isSpace(open.after)) continue;
        for (size_t b = a + 1; b < marks.size(); ++b) {
            const Mark& close = marks[b];
            if (isSpace(close.before)) continue;
            if (close.node == open.node && close.off == open.off + 2) continue;   // 中が空
            if (isCjk(open.before) || isCjk(open.after) || isCjk(close.before) || isCjk(close.after)) {
                pairs.emplace_back(open, close);
                a = b;
            }
            break;
        }
    }
    // 後ろの組から置き換える（前の組の位置が動かない）
    for (auto it = pairs.rbegin(); it != pairs.rend(); ++it) {
        const Mark& o = it->first;
        const Mark& c = it->second;
        Node strong;
        strong.kind = NodeKind::Strong;
        strong.lineBegin = ch[o.node].lineBegin;
        strong.lineEnd = ch[c.node].lineEnd;
        std::vector<Node> repl;
        const std::string& ot = ch[o.node].text;
        const std::string& ct = ch[c.node].text;
        if (o.off > 0) repl.push_back(textNode(ch[o.node], ot.substr(0, o.off)));
        if (o.node == c.node) {
            strong.children.push_back(textNode(ch[o.node], ot.substr(o.off + 2, c.off - o.off - 2)));
        } else {
            if (o.off + 2 < ot.size()) strong.children.push_back(textNode(ch[o.node], ot.substr(o.off + 2)));
            for (size_t k = o.node + 1; k < c.node; ++k) strong.children.push_back(std::move(ch[k]));
            if (c.off > 0) strong.children.push_back(textNode(ch[c.node], ct.substr(0, c.off)));
        }
        std::string tail = ct.substr(c.off + 2);
        const Node closeNode = ch[c.node];
        repl.push_back(std::move(strong));
        if (!tail.empty()) repl.push_back(textNode(closeNode, std::move(tail)));
        ch.erase(ch.begin() + static_cast<std::ptrdiff_t>(o.node), ch.begin() + static_cast<std::ptrdiff_t>(c.node) + 1);
        ch.insert(ch.begin() + static_cast<std::ptrdiff_t>(o.node), std::make_move_iterator(repl.begin()),
                  std::make_move_iterator(repl.end()));
    }
}

} // namespace

void closeCjkEmphasis(Node& root) { closeIn(root.children); }



ParsedDocument parseMarkdown(const std::string& input) {
    ParsedDocument doc;
    std::string text = input;
    // BOM
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    std::vector<std::string> lines = splitLines(text);

    // front matter
    if (!lines.empty() && lines[0].find_last_not_of(" \t") == 2 && lines[0].compare(0, 3, "---") == 0) {
        for (size_t i = 1; i < lines.size(); ++i) {
            const std::string t = lines[i].substr(0, lines[i].find_last_not_of(" \t") + 1);
            if (t == "---" || t == "...") {
                std::string fm;
                for (size_t j = 1; j < i; ++j) {
                    fm += lines[j];
                    fm += '\n';
                }
                doc.frontMatter = fm;
                doc.hasFrontMatter = true;
                for (size_t j = 0; j <= i; ++j) lines[j].clear();
                break;
            }
        }
    }

    // 脚注の定義を外す（fence の中は見ない）
    char fenceCh = 0;
    size_t fenceLen = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        char ch;
        size_t len;
        if (fenceCh) {
            if (fenceOf(lines[i], ch, len) && ch == fenceCh && len >= fenceLen &&
                lines[i].find_first_not_of(std::string(1, ch) + " \t") == std::string::npos)
                fenceCh = 0;
            continue;
        }
        if (fenceOf(lines[i], ch, len)) {
            fenceCh = ch;
            fenceLen = len;
            continue;
        }
        std::smatch m;
        if (!std::regex_match(lines[i], m, footnoteDefRe())) continue;
        const std::string id = m[1].str();
        std::string body = m[2].str();
        body += '\n';
        lines[i].clear();
        size_t j = i + 1;
        bool prevBlank = false;
        while (j < lines.size()) {
            const std::string& l = lines[j];
            if (isBlank(l)) {
                // 空行の後に字下げした行が続けば、まだ定義の中
                size_t k = j + 1;
                while (k < lines.size() && isBlank(lines[k])) ++k;
                if (k < lines.size() && indentOf(lines[k]) >= 4) {
                    body += '\n';
                    lines[j].clear();
                    prevBlank = true;
                    ++j;
                    continue;
                }
                break;
            }
            if (indentOf(l) >= 4) {
                body += dedent(l, 4);
                body += '\n';
            } else if (!prevBlank && !std::regex_match(l, footnoteDefRe()) && l.compare(0, 1, "#") != 0 &&
                       !fenceOf(l, ch, len)) {
                body += l;   // 段落の続き（lazy continuation）
                body += '\n';
            } else {
                break;
            }
            lines[j].clear();
            prevBlank = false;
            ++j;
        }
        if (!doc.footnotes.count(id)) {
            doc.footnotes[id] = parseTree(body, false, nullptr);   // 別のテキストなので行範囲は持たない
            doc.footnoteOrder.push_back(id);
        }
        i = j - 1;
    }

    std::vector<int> origin;
    lines = mathBlocksToFences(lines, origin);

    std::string body;
    for (size_t i = 0; i < lines.size(); ++i) {
        body += lines[i];
        if (i + 1 < lines.size()) body += '\n';
    }
    doc.root = parseTree(body, true, &origin);
    return doc;
}

} // namespace typeset::md
