#ifndef TYPESET_HANDLERS_MERMAID_TEXT_HPP
#define TYPESET_HANDLERS_MERMAID_TEXT_HPP

/**
 * mermaid_text.hpp — 解析で使う文字列の小道具（ハンドラの内部用）
 */

#include <algorithm>
#include <string>
#include <vector>

namespace typeset::handlers::mermaid {

inline bool isSpace(char16_t c) { return c == u' ' || c == u'\t' || c == u'\r' || c == 0x3000; }

inline std::u16string trim(const std::u16string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline char16_t lower(char16_t c) { return (c >= u'A' && c <= u'Z') ? static_cast<char16_t>(c - u'A' + u'a') : c; }

inline bool startsWithNoCase(const std::u16string& s, size_t pos, const std::u16string& w) {
    if (pos + w.size() > s.size()) return false;
    for (size_t k = 0; k < w.size(); ++k)
        if (lower(s[pos + k]) != lower(w[k])) return false;
    return true;
}

/// 先頭の語（空白まで）を小文字で
inline std::u16string firstWord(const std::u16string& s) {
    size_t e = 0;
    while (e < s.size() && !isSpace(s[e])) ++e;
    std::u16string w = s.substr(0, e);
    for (char16_t& c : w) c = lower(c);
    return w;
}

inline std::u16string restAfterWord(const std::u16string& s) {
    size_t e = 0;
    while (e < s.size() && !isSpace(s[e])) ++e;
    return trim(s.substr(e));
}

/// 先頭の語（空白まで）をそのまま
inline std::u16string firstWordRaw(const std::u16string& s) {
    size_t e = 0;
    while (e < s.size() && !isSpace(s[e])) ++e;
    return s.substr(0, e);
}

/// `,` で分けて前後の空白を落とす（空は捨てる）
inline std::vector<std::u16string> splitComma(const std::u16string& s) {
    std::vector<std::u16string> out;
    size_t a = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == u',') {
            std::u16string t = trim(s.substr(a, i - a));
            if (!t.empty()) out.push_back(t);
            a = i + 1;
        }
    }
    return out;
}

inline std::vector<std::u16string> splitRawLines(const std::u16string& src) {
    std::vector<std::u16string> out;
    std::u16string cur;
    for (char16_t c : src) {
        if (c == u'\n') { out.push_back(cur); cur.clear(); }
        else if (c != u'\r') cur.push_back(c);
    }
    out.push_back(cur);
    return out;
}

/// mermaid のエンティティ（#quot; #35; など）と最小限の HTML 実体参照を戻す
inline std::u16string decodeEntities(const std::u16string& s) {
    std::u16string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char16_t c = s[i];
        if ((c == u'#' || c == u'&') && i + 1 < s.size()) {
            const size_t semi = s.find(u';', i + 1);
            if (semi != std::u16string::npos && semi - i <= 8) {
                const std::u16string name = s.substr(i + 1, semi - i - 1);
                char32_t cp = 0;
                if (name == u"quot") cp = u'"';
                else if (name == u"amp") cp = u'&';
                else if (name == u"lt") cp = u'<';
                else if (name == u"gt") cp = u'>';
                else if (name == u"nbsp") cp = 0xA0;
                else if (!name.empty() && std::all_of(name.begin(), name.end(),
                                                      [](char16_t d) { return d >= u'0' && d <= u'9'; })) {
                    for (char16_t d : name) cp = cp * 10 + (d - u'0');
                } else if (name.size() > 1 && (name[0] == u'x' || name[0] == u'X')) {
                    for (size_t k = 1; k < name.size(); ++k) {
                        const char16_t d = name[k];
                        int v = (d >= u'0' && d <= u'9') ? d - u'0'
                              : (d >= u'a' && d <= u'f') ? d - u'a' + 10
                              : (d >= u'A' && d <= u'F') ? d - u'A' + 10 : -1;
                        if (v < 0) { cp = 0; break; }
                        cp = cp * 16 + static_cast<char32_t>(v);
                    }
                }
                if (cp != 0) {
                    if (cp >= 0x10000) {
                        cp -= 0x10000;
                        out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
                        out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
                    } else {
                        out.push_back(static_cast<char16_t>(cp));
                    }
                    i = semi;
                    continue;
                }
            }
        }
        out.push_back(c);
    }
    return out;
}

/// 引用符を外し、エンティティを戻す
inline std::u16string cleanLabel(std::u16string s) {
    s = trim(s);
    if (s.size() >= 2 && s.front() == u'"' && s.back() == u'"') s = s.substr(1, s.size() - 2);
    if (s.size() >= 2 && s.front() == u'`' && s.back() == u'`') s = s.substr(1, s.size() - 2);
    return decodeEntities(s);
}

inline std::string lineError(size_t lineNo, const std::string& msg) {
    return "line " + std::to_string(lineNo + 1) + ": " + msg;
}

/// `;` で文に分ける（引用符・括弧・|…| の中は分けない）
inline std::vector<std::u16string> splitStatements(const std::u16string& line) {
    std::vector<std::u16string> out;
    std::u16string cur;
    int depth = 0;
    bool quote = false, pipe = false;
    for (char16_t c : line) {
        if (c == u'"') quote = !quote;
        else if (!quote) {
            if (c == u'|') pipe = !pipe;
            else if (c == u'[' || c == u'(' || c == u'{') ++depth;
            else if ((c == u']' || c == u')' || c == u'}') && depth > 0) --depth;
            else if (c == u';' && depth == 0 && !pipe) {
                out.push_back(cur);
                cur.clear();
                continue;
            }
        }
        cur.push_back(c);
    }
    out.push_back(cur);
    return out;
}

} // namespace typeset::handlers::mermaid

#endif
