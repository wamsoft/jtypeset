#include "md_yaml.hpp"

#include <cctype>
#include <cstdlib>

namespace typeset::md {

// ------------------------------------------------------------------------------
// Value
// ------------------------------------------------------------------------------

const Value* Value::get(const std::string& key) const {
    if (type != Type::Map) return nullptr;
    for (const auto& kv : map)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

void Value::set(const std::string& key, Value v) {
    if (type != Type::Map) {
        *this = makeMap();
    }
    for (auto& kv : map) {
        if (kv.first == key) {
            kv.second = std::move(v);
            return;
        }
    }
    map.emplace_back(key, std::move(v));
}

std::string Value::asString() const {
    switch (type) {
    case Type::Null: return std::string();
    case Type::Bool:
    case Type::Number:
    case Type::String: return string;
    case Type::List: {
        std::string s;
        for (size_t i = 0; i < list.size(); ++i) {
            if (i) s += ", ";
            s += list[i].asString();
        }
        return s;
    }
    case Type::Map: return std::string();
    }
    return std::string();
}

double Value::asNumber(double fallback) const {
    if (type == Type::Number) return number;
    if (type == Type::Bool) return boolean ? 1.0 : 0.0;
    if (type == Type::String) {
        char* end = nullptr;
        const double d = std::strtod(string.c_str(), &end);
        if (end && end != string.c_str() && *end == '\0') return d;
    }
    return fallback;
}

bool Value::asBool(bool fallback) const {
    if (type == Type::Bool) return boolean;
    if (type == Type::Number) return number != 0.0;
    if (type == Type::String) {
        std::string s;
        for (char c : string) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s == "true" || s == "yes" || s == "on" || s == "1") return true;
        if (s == "false" || s == "no" || s == "off" || s == "0" || s.empty()) return false;
    }
    if (type == Type::Null) return fallback;
    return fallback;
}

std::vector<std::string> Value::asStringList() const {
    std::vector<std::string> out;
    if (type == Type::List) {
        for (const Value& v : list) out.push_back(v.asString());
    } else if (type != Type::Null && type != Type::Map) {
        out.push_back(asString());
    }
    return out;
}

// ------------------------------------------------------------------------------
// 字句
// ------------------------------------------------------------------------------

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

/// 行末のコメント（引用符の外で、行頭か空白の直後の #）を落とす
std::string stripComment(const std::string& s) {
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == quote) {
                if (quote == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { ++i; continue; }
                quote = 0;
            } else if (quote == '"' && c == '\\') {
                ++i;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            // 語の途中の ' は引用符ではない（it's など）
            if (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '[' || s[i - 1] == '{' ||
                s[i - 1] == ',' || s[i - 1] == ':')
                quote = c;
            continue;
        }
        if (c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) return s.substr(0, i);
    }
    return s;
}

std::string unquote(const std::string& s, bool* quoted = nullptr) {
    if (quoted) *quoted = false;
    if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
        if (quoted) *quoted = true;
        std::string out;
        for (size_t i = 1; i + 1 < s.size(); ++i) {
            if (s[i] == '\'' && i + 2 < s.size() && s[i + 1] == '\'') { out += '\''; ++i; }
            else out += s[i];
        }
        return out;
    }
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        if (quoted) *quoted = true;
        std::string out;
        for (size_t i = 1; i + 1 < s.size(); ++i) {
            if (s[i] == '\\' && i + 2 < s.size()) {
                const char e = s[++i];
                switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                default: out += '\\'; out += e; break;
                }
            } else {
                out += s[i];
            }
        }
        return out;
    }
    return s;
}

bool looksNumber(const std::string& s) {
    if (s.empty()) return false;
    size_t i = 0;
    if (s[i] == '+' || s[i] == '-') ++i;
    bool digits = false;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) { ++i; digits = true; }
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) { ++i; digits = true; }
    }
    if (!digits) return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        bool ed = false;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) { ++i; ed = true; }
        if (!ed) return false;
    }
    return i == s.size();
}

Value scalar(const std::string& raw) {
    const std::string s = trim(raw);
    bool quoted = false;
    const std::string u = unquote(s, &quoted);
    if (quoted) return Value::makeString(u);
    std::string low;
    for (char c : s) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.empty() || low == "~" || low == "null") return Value();
    if (low == "true" || low == "yes" || low == "on") { Value v = Value::makeBool(true); return v; }
    if (low == "false" || low == "no" || low == "off") { Value v = Value::makeBool(false); return v; }
    if (looksNumber(s)) {
        Value v = Value::makeNumber(std::strtod(s.c_str(), nullptr));
        v.string = s;
        return v;
    }
    return Value::makeString(s);
}

// ---- flow（[..] / {..}）----

struct FlowParser {
    const std::string& s;
    size_t i = 0;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }

    /// 区切り（, ] } :）まで、または引用符の文字列
    std::string token(bool stopAtColon) {
        ws();
        if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
            const char q = s[i];
            const size_t start = i++;
            while (i < s.size()) {
                if (s[i] == '\\' && q == '"') { i += 2; continue; }
                if (s[i] == q) {
                    if (q == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { i += 2; continue; }
                    ++i;
                    break;
                }
                ++i;
            }
            return s.substr(start, i - start);
        }
        const size_t start = i;
        while (i < s.size()) {
            const char c = s[i];
            if (c == ',' || c == ']' || c == '}') break;
            if (stopAtColon && c == ':' && (i + 1 >= s.size() || s[i + 1] == ' ' || s[i + 1] == ',' ||
                                            s[i + 1] == '}' || s[i + 1] == ']'))
                break;
            ++i;
        }
        return trim(s.substr(start, i - start));
    }

    int depth = 0;   ///< [ { の入れ子（深すぎる入力でスタックを溢れさせない）

    Value value(bool inMap) {
        ws();
        if (i < s.size() && (s[i] == '[' || s[i] == '{')) {
            if (depth >= 64) {   // それより深いものは読み飛ばす（設定にそこまでの入れ子は無い）
                i = s.size();
                return Value();
            }
            ++depth;
            Value v = s[i] == '[' ? seq() : mapping();
            --depth;
            return v;
        }
        (void)inMap;
        return scalar(token(false));
    }

    Value seq() {
        Value v = Value::makeList();
        ++i;   // [
        for (;;) {
            ws();
            if (i >= s.size()) break;
            if (s[i] == ']') { ++i; break; }
            if (s[i] == ',') { ++i; continue; }
            const size_t before = i;
            // [a: 1] の形（単一キーの mapping）も読む
            Value item;
            if (s[i] == '[' || s[i] == '{') {
                item = value(false);
            } else {
                const std::string t = token(true);
                ws();
                if (i < s.size() && s[i] == ':') {
                    ++i;
                    Value m = Value::makeMap();
                    m.set(unquote(t), value(true));
                    item = m;
                } else {
                    item = scalar(t);
                }
            }
            v.list.push_back(std::move(item));
            if (i == before) ++i;   // 進まなければ 1 文字捨てる
        }
        return v;
    }

    Value mapping() {
        Value v = Value::makeMap();
        ++i;   // {
        for (;;) {
            ws();
            if (i >= s.size()) break;
            if (s[i] == '}') { ++i; break; }
            if (s[i] == ',') { ++i; continue; }
            const size_t before = i;
            const std::string k = unquote(token(true));
            ws();
            Value val;
            if (i < s.size() && s[i] == ':') {
                ++i;
                val = value(true);
            }
            if (!k.empty()) v.set(k, std::move(val));
            if (i == before) ++i;
        }
        return v;
    }
};

Value inlineValue(const std::string& raw) {
    const std::string s = trim(raw);
    if (!s.empty() && (s[0] == '[' || s[0] == '{')) {
        FlowParser fp{s};
        return fp.value(false);
    }
    return scalar(s);
}

// ---- ブロック ----

struct Line {
    int indent = 0;
    std::string text;       ///< 字下げとコメントを除いた中身
    std::string raw;        ///< 元の行（ブロックスカラー用）
    bool blank = false;
};

/// "key: rest" の key の終わり（コロンの位置）。mapping の行でなければ npos
size_t findKeyColon(const std::string& t) {
    char quote = 0;
    int depth = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (quote) {
            if (c == quote) quote = 0;
            continue;
        }
        if ((c == '"' || c == '\'') && i == 0) { quote = c; continue; }
        if (c == '[' || c == '{') { if (i == 0) return std::string::npos; ++depth; }
        if (c == ']' || c == '}') --depth;
        if (c == ':' && depth == 0 && (i + 1 == t.size() || t[i + 1] == ' ' || t[i + 1] == '\t')) return i;
    }
    return std::string::npos;
}

bool isSeqItem(const std::string& t) { return t == "-" || (t.size() >= 2 && t[0] == '-' && t[1] == ' '); }

struct BlockParser {
    std::vector<Line> lines;
    size_t pos = 0;
    std::vector<std::string>* errors = nullptr;
    int depth = 0;   ///< 列・対応の入れ子（"- - - …" や字下げの深い key: でスタックを溢れさせない）
    static constexpr int kMaxDepth = 64;

    struct DepthGuard {
        int& d;
        explicit DepthGuard(int& d) : d(d) { ++d; }
        ~DepthGuard() { --d; }
    };

    /// 深すぎる入れ子: 字下げ ind 以上の行を読み飛ばす（設定にそこまでの入れ子は無い）
    Value tooDeep(int ind) {
        if (errors) errors->push_back("front matter: nesting too deep");
        ++pos;
        while (pos < lines.size() && (lines[pos].blank || lines[pos].indent >= ind)) ++pos;
        return Value();
    }

    void skipBlank() { while (pos < lines.size() && lines[pos].blank) ++pos; }

    Value node(int minIndent) {
        skipBlank();
        if (pos >= lines.size() || lines[pos].indent < minIndent) return Value();
        const Line& l = lines[pos];
        if (isSeqItem(l.text)) return seq(l.indent);
        if (findKeyColon(l.text) != std::string::npos) return mapping(l.indent);
        // 字下げした単独の値（複数行のプレーンスカラーは空白でつなぐ）
        std::string s = l.text;
        const int ind = l.indent;
        ++pos;
        while (pos < lines.size() && !lines[pos].blank && lines[pos].indent >= ind && !isSeqItem(lines[pos].text) &&
               findKeyColon(lines[pos].text) == std::string::npos) {
            s += " " + lines[pos].text;
            ++pos;
        }
        return inlineValue(s);
    }

    std::string blockScalar(int parentIndent, bool literal) {
        std::vector<std::string> body;
        int common = -1;
        while (pos < lines.size()) {
            const Line& l = lines[pos];
            if (!l.blank) {
                // 元の行で字下げを数える（コメント扱いしない）
                int ind = 0;
                while (ind < static_cast<int>(l.raw.size()) && l.raw[ind] == ' ') ++ind;
                if (ind <= parentIndent) break;
                if (common < 0 || ind < common) common = ind;
            }
            body.push_back(l.raw);
            ++pos;
        }
        while (!body.empty() && trim(body.back()).empty()) body.pop_back();
        std::string out;
        for (size_t i = 0; i < body.size(); ++i) {
            std::string ln = body[i];
            if (common > 0 && static_cast<int>(ln.size()) >= common) ln = ln.substr(static_cast<size_t>(common));
            else if (trim(ln).empty()) ln.clear();
            if (i) out += literal ? "\n" : (ln.empty() ? "\n" : " ");
            out += ln;
        }
        if (!out.empty()) out += "\n";
        return out;
    }

    Value mapping(int ind) {
        DepthGuard guard(depth);
        if (depth > kMaxDepth) return tooDeep(ind);
        Value v = Value::makeMap();
        for (;;) {
            skipBlank();
            if (pos >= lines.size()) break;
            const Line& l = lines[pos];
            if (l.indent < ind) break;
            if (l.indent > ind) {
                if (errors) errors->push_back("front matter: unexpected indentation: " + trim(l.raw));
                ++pos;
                continue;
            }
            if (isSeqItem(l.text)) break;
            const size_t c = findKeyColon(l.text);
            if (c == std::string::npos) {
                if (errors) errors->push_back("front matter: not a 'key: value' line: " + trim(l.raw));
                ++pos;
                continue;
            }
            const std::string key = unquote(trim(l.text.substr(0, c)));
            const std::string rest = trim(l.text.substr(c + 1));
            ++pos;
            Value val;
            if (rest.empty()) {
                skipBlank();
                if (pos < lines.size() &&
                    (lines[pos].indent > ind || (lines[pos].indent == ind && isSeqItem(lines[pos].text))))
                    val = node(lines[pos].indent);
            } else if (rest[0] == '|' || rest[0] == '>') {
                val = Value::makeString(blockScalar(ind, rest[0] == '|'));
            } else {
                // 値が次の行に続くプレーンスカラー
                std::string s = rest;
                if (rest[0] != '[' && rest[0] != '{' && rest[0] != '"' && rest[0] != '\'') {
                    while (pos < lines.size() && !lines[pos].blank && lines[pos].indent > ind &&
                           findKeyColon(lines[pos].text) == std::string::npos && !isSeqItem(lines[pos].text)) {
                        s += " " + lines[pos].text;
                        ++pos;
                    }
                } else if ((rest[0] == '[' || rest[0] == '{')) {
                    // flow が複数行にまたがる
                    int depth = 0;
                    auto count = [&](const std::string& t) {
                        for (char ch : t) {
                            if (ch == '[' || ch == '{') ++depth;
                            if (ch == ']' || ch == '}') --depth;
                        }
                    };
                    count(rest);
                    while (depth > 0 && pos < lines.size()) {
                        s += " " + lines[pos].text;
                        count(lines[pos].text);
                        ++pos;
                    }
                }
                val = inlineValue(s);
            }
            v.set(key, std::move(val));
        }
        return v;
    }

    Value seq(int ind) {
        DepthGuard guard(depth);
        if (depth > kMaxDepth) return tooDeep(ind);
        Value v = Value::makeList();
        for (;;) {
            skipBlank();
            if (pos >= lines.size()) break;
            Line& l = lines[pos];
            if (l.indent != ind || !isSeqItem(l.text)) break;
            if (l.text == "-") {
                ++pos;
                v.list.push_back(node(ind + 1));
                continue;
            }
            // "- " の後ろ
            size_t off = 1;
            while (off < l.text.size() && l.text[off] == ' ') ++off;
            const std::string rest = l.text.substr(off);
            if (findKeyColon(rest) != std::string::npos || isSeqItem(rest)) {
                // "- key: v" は字下げ ind+off の mapping（"- - a" は入れ子の列）として読み直す
                l.indent = ind + static_cast<int>(off);
                l.text = rest;
                v.list.push_back(isSeqItem(rest) ? seq(l.indent) : mapping(l.indent));
            } else {
                ++pos;
                std::string s = rest;
                if (!rest.empty() && (rest[0] == '[' || rest[0] == '{')) {
                    int depth = 0;
                    auto count = [&](const std::string& t) {
                        for (char ch : t) {
                            if (ch == '[' || ch == '{') ++depth;
                            if (ch == ']' || ch == '}') --depth;
                        }
                    };
                    count(rest);
                    while (depth > 0 && pos < lines.size()) {
                        s += " " + lines[pos].text;
                        count(lines[pos].text);
                        ++pos;
                    }
                }
                v.list.push_back(inlineValue(s));
            }
        }
        return v;
    }
};

} // namespace

Value parseYaml(const std::string& text, std::vector<std::string>* errors) {
    BlockParser bp;
    bp.errors = errors;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string raw = text.substr(start, end - start);
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        Line l;
        l.raw = raw;
        int ind = 0;
        while (ind < static_cast<int>(raw.size()) && (raw[ind] == ' ' || raw[ind] == '\t')) ++ind;
        l.indent = ind;
        l.text = trim(stripComment(raw.substr(static_cast<size_t>(ind))));
        l.blank = l.text.empty();
        if (l.text == "---" || l.text == "...") l.blank = true;
        bp.lines.push_back(std::move(l));
        if (end == text.size()) break;
        start = end + 1;
    }
    Value v = bp.node(0);
    return v;
}

Value parseYamlScalar(const std::string& text) { return inlineValue(text); }

} // namespace typeset::md
