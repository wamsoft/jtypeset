#include "typeset/text/encoding.hpp"

#include <algorithm>
#include <cstdint>

namespace typeset::text {

namespace {

#include "cp932_table.inc"

constexpr char32_t kReplacement = 0xFFFD;

void appendUtf8(std::string& out, char32_t cp) {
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

/// i から 1 文字読む。不正なら len = 1 で false
bool decodeUtf8At(std::string_view s, size_t i, char32_t& cp, size_t& len) {
    const auto b = [&](size_t k) { return static_cast<uint8_t>(s[k]); };
    const uint8_t c = b(i);
    len = 1;
    if (c < 0x80) {
        cp = c;
        return true;
    }
    size_t n = 0;
    char32_t v = 0, min = 0;
    if (c >= 0xC2 && c <= 0xDF) { n = 2; v = c & 0x1F; min = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; v = c & 0x0F; min = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; v = c & 0x07; min = 0x10000; }
    else return false;
    if (i + n > s.size()) return false;
    for (size_t k = 1; k < n; ++k) {
        if ((b(i + k) & 0xC0) != 0x80) return false;
        v = (v << 6) | (b(i + k) & 0x3F);
    }
    if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return false;
    cp = v;
    len = n;
    return true;
}

int leadIndex(uint8_t c) {
    if (c >= 0x81 && c <= 0x9F) return c - 0x81;
    if (c >= 0xE0 && c <= 0xFC) return c - 0xE0 + 31;
    return -1;
}

DecodedText decodeShiftJis(std::string_view s) {
    DecodedText d;
    d.encoding = TextEncoding::ShiftJis;
    d.utf8.reserve(s.size() * 3 / 2);
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x80) {
            d.utf8 += static_cast<char>(c);
            ++i;
        } else if (c == 0x80) {
            appendUtf8(d.utf8, 0x80);
            ++i;
        } else if (c >= 0xA1 && c <= 0xDF) {   // 半角カナ
            appendUtf8(d.utf8, 0xFF61 + (c - 0xA1));
            ++i;
        } else if (const int li = leadIndex(c); li >= 0 && i + 1 < s.size()) {
            const uint8_t t = static_cast<uint8_t>(s[i + 1]);
            const uint16_t u = (t >= kCp932TrailFirst && t <= kCp932TrailLast) ? kCp932Decode[li][t - kCp932TrailFirst] : 0;
            if (u) {
                appendUtf8(d.utf8, u);
                i += 2;
            } else {
                appendUtf8(d.utf8, kReplacement);
                ++d.invalid;
                // 2 バイト目が ASCII なら、それは次の文字として読む（WHATWG と同じ）
                i += (t < 0x80) ? 1 : 2;
            }
        } else {
            appendUtf8(d.utf8, kReplacement);
            ++d.invalid;
            ++i;
        }
    }
    return d;
}

DecodedText decodeUtf16(std::string_view s, bool little) {
    DecodedText d;
    d.encoding = little ? TextEncoding::Utf16LE : TextEncoding::Utf16BE;
    const auto unit = [&](size_t k) -> char32_t {
        const uint8_t a = static_cast<uint8_t>(s[k]), b = static_cast<uint8_t>(s[k + 1]);
        return little ? (char32_t(b) << 8 | a) : (char32_t(a) << 8 | b);
    };
    size_t i = 2;   // BOM
    for (; i + 1 < s.size(); i += 2) {
        const char32_t u = unit(i);
        if (u >= 0xD800 && u <= 0xDBFF && i + 3 < s.size()) {
            const char32_t u2 = unit(i + 2);
            if (u2 >= 0xDC00 && u2 <= 0xDFFF) {
                appendUtf8(d.utf8, 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00));
                i += 2;
                continue;
            }
        }
        if (u >= 0xD800 && u <= 0xDFFF) {
            appendUtf8(d.utf8, kReplacement);
            ++d.invalid;
        } else {
            appendUtf8(d.utf8, u);
        }
    }
    if (i < s.size()) {   // 奇数長の残り
        appendUtf8(d.utf8, kReplacement);
        ++d.invalid;
    }
    return d;
}

DecodedText decodeUtf8(std::string_view s, TextEncoding enc) {
    DecodedText d;
    d.encoding = enc;
    if (isValidUtf8(s)) {
        d.utf8.assign(s.data(), s.size());
        return d;
    }
    d.utf8.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        char32_t cp = 0;
        size_t len = 1;
        if (decodeUtf8At(s, i, cp, len)) {
            d.utf8.append(s.data() + i, len);
        } else {
            appendUtf8(d.utf8, kReplacement);
            ++d.invalid;
        }
        i += len;
    }
    return d;
}

bool startsWith(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }

const std::string_view kBomUtf8("\xEF\xBB\xBF", 3), kBomLE("\xFF\xFE", 2), kBomBE("\xFE\xFF", 2);

} // namespace

const char* encodingName(TextEncoding e) {
    switch (e) {
    case TextEncoding::Utf8: return "UTF-8";
    case TextEncoding::Utf8Bom: return "UTF-8 (BOM)";
    case TextEncoding::Utf16LE: return "UTF-16 LE";
    case TextEncoding::Utf16BE: return "UTF-16 BE";
    case TextEncoding::ShiftJis: return "Shift_JIS";
    }
    return "UTF-8";
}

bool isValidUtf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        if (static_cast<uint8_t>(s[i]) < 0x80) {
            ++i;
            continue;
        }
        char32_t cp = 0;
        size_t len = 1;
        if (!decodeUtf8At(s, i, cp, len)) return false;
        i += len;
    }
    return true;
}

TextEncoding detectEncoding(std::string_view bytes) {
    if (startsWith(bytes, kBomUtf8)) return TextEncoding::Utf8Bom;
    if (startsWith(bytes, kBomLE)) return TextEncoding::Utf16LE;
    if (startsWith(bytes, kBomBE)) return TextEncoding::Utf16BE;
    if (isValidUtf8(bytes)) return TextEncoding::Utf8;
    return TextEncoding::ShiftJis;
}

DecodedText decodeText(std::string_view bytes, std::optional<TextEncoding> force) {
    const TextEncoding e = force ? *force : detectEncoding(bytes);
    switch (e) {
    case TextEncoding::Utf8Bom:
        return decodeUtf8(startsWith(bytes, kBomUtf8) ? bytes.substr(3) : bytes, e);
    case TextEncoding::Utf16LE:
    case TextEncoding::Utf16BE: {
        const bool little = e == TextEncoding::Utf16LE;
        // BOM が無いものを指定で読むときも、先頭 2 バイトを BOM として飛ばさないよう前に足す
        if (!startsWith(bytes, little ? kBomLE : kBomBE)) {
            std::string withBom(little ? kBomLE : kBomBE);
            withBom.append(bytes.data(), bytes.size());
            return decodeUtf16(withBom, little);
        }
        return decodeUtf16(bytes, little);
    }
    case TextEncoding::ShiftJis:
        return decodeShiftJis(bytes);
    case TextEncoding::Utf8:
    default:
        return decodeUtf8(bytes, TextEncoding::Utf8);
    }
}

std::string encodeText(std::string_view utf8, TextEncoding encoding, size_t* unmappable) {
    std::string out;
    auto each = [&](auto&& fn) {
        for (size_t i = 0; i < utf8.size();) {
            char32_t cp = 0;
            size_t len = 1;
            if (!decodeUtf8At(utf8, i, cp, len)) cp = kReplacement;
            fn(cp);
            i += len;
        }
    };
    switch (encoding) {
    case TextEncoding::Utf8:
    case TextEncoding::Utf8Bom:
        if (encoding == TextEncoding::Utf8Bom) out.assign(kBomUtf8);
        if (isValidUtf8(utf8)) {
            out.append(utf8.data(), utf8.size());
        } else {
            each([&](char32_t cp) { appendUtf8(out, cp); });
        }
        return out;
    case TextEncoding::Utf16LE:
    case TextEncoding::Utf16BE: {
        const bool little = encoding == TextEncoding::Utf16LE;
        out.assign(little ? kBomLE : kBomBE);
        auto put = [&](char32_t u) {
            const char hi = static_cast<char>(u >> 8), lo = static_cast<char>(u & 0xFF);
            out += little ? lo : hi;
            out += little ? hi : lo;
        };
        each([&](char32_t cp) {
            if (cp >= 0x10000) {
                const char32_t v = cp - 0x10000;
                put(0xD800 | (v >> 10));
                put(0xDC00 | (v & 0x3FF));
            } else {
                put(cp);
            }
        });
        return out;
    }
    case TextEncoding::ShiftJis: {
        const size_t n = sizeof(kCp932Encode) / sizeof(kCp932Encode[0]);
        each([&](char32_t cp) {
            if (cp < 0x80) {
                out += static_cast<char>(cp);
            } else if (cp == 0x80) {
                out += static_cast<char>(0x80);
            } else if (cp >= 0xFF61 && cp <= 0xFF9F) {
                out += static_cast<char>(0xA1 + (cp - 0xFF61));
            } else {
                const auto* begin = kCp932Encode;
                const auto* end = kCp932Encode + n;
                const auto* it = std::lower_bound(begin, end, cp, [](const uint16_t (&e)[2], char32_t c) { return e[0] < c; });
                if (cp <= 0xFFFF && it != end && (*it)[0] == cp) {
                    out += static_cast<char>((*it)[1] >> 8);
                    out += static_cast<char>((*it)[1] & 0xFF);
                } else {
                    out += '?';
                    if (unmappable) ++*unmappable;
                }
            }
        });
        return out;
    }
    }
    return out;
}

} // namespace typeset::text
