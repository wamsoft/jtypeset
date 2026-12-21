#include "typeset/text/encoding.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <utility>
#include <vector>

namespace typeset::text {

namespace {

struct SjisEncodeEntry {
    uint32_t cp1, cp2;   ///< 2 文字の並びでなければ cp2 = 0
    uint16_t code;
};

#include "sjis_tables.inc"

struct SjisVariant {
    const uint32_t (*decode)[kSjisTrailLast - kSjisTrailFirst + 1];
    const SjisEncodeEntry* encode;
    size_t encodeCount;
    bool byte80;   ///< 0x80 を U+0080 として読み書きする（CP932）
};

template <size_t N>
constexpr SjisVariant variantOf(const uint32_t (*decode)[kSjisTrailLast - kSjisTrailFirst + 1],
                                const SjisEncodeEntry (&encode)[N], bool byte80) {
    return SjisVariant{decode, encode, N, byte80};
}

SjisVariant sjisVariant(TextEncoding e) {
    switch (e) {
    case TextEncoding::ShiftJisX0208: return variantOf(kJisDecode, kJisEncode, false);
    case TextEncoding::ShiftJis2004: return variantOf(kSjis2004Decode, kSjis2004Encode, false);
    default: return variantOf(kCp932Decode, kCp932Encode, true);
    }
}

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

DecodedText decodeShiftJis(std::string_view s, TextEncoding enc) {
    const SjisVariant v = sjisVariant(enc);
    DecodedText d;
    d.encoding = enc;
    d.utf8.reserve(s.size() * 3 / 2);
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        if (c < 0x80) {
            d.utf8 += static_cast<char>(c);
            ++i;
        } else if (c == 0x80 && v.byte80) {
            appendUtf8(d.utf8, 0x80);
            ++i;
        } else if (c >= 0xA1 && c <= 0xDF) {   // 半角カナ
            appendUtf8(d.utf8, 0xFF61 + (c - 0xA1));
            ++i;
        } else if (const int li = leadIndex(c); li >= 0 && i + 1 < s.size()) {
            const uint8_t t = static_cast<uint8_t>(s[i + 1]);
            const uint32_t u = (t >= kSjisTrailFirst && t <= kSjisTrailLast) ? v.decode[li][t - kSjisTrailFirst] : 0;
            if (u >= kSjisSeqBase) {
                appendUtf8(d.utf8, kSjis2004Seq[u - kSjisSeqBase][0]);
                appendUtf8(d.utf8, kSjis2004Seq[u - kSjisSeqBase][1]);
                i += 2;
            } else if (u) {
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
    case TextEncoding::ShiftJisX0208: return "Shift_JIS (JIS X 0208)";
    case TextEncoding::ShiftJis2004: return "Shift_JIS-2004";
    }
    return "UTF-8";
}

const char* encodingKey(TextEncoding e) {
    switch (e) {
    case TextEncoding::Utf8: return "utf-8";
    case TextEncoding::Utf8Bom: return "utf-8-bom";
    case TextEncoding::Utf16LE: return "utf-16le";
    case TextEncoding::Utf16BE: return "utf-16be";
    case TextEncoding::ShiftJis: return "shift_jis";
    case TextEncoding::ShiftJisX0208: return "shift_jis_x0208";
    case TextEncoding::ShiftJis2004: return "shift_jis_2004";
    }
    return "utf-8";
}

std::optional<TextEncoding> encodingFromName(std::string_view name) {
    std::string n;
    for (char c : name) {
        if (c == '-' || c == '_' || c == ' ') continue;
        n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (n == "utf8") return TextEncoding::Utf8;
    if (n == "utf8bom") return TextEncoding::Utf8Bom;
    if (n == "utf16le" || n == "utf16") return TextEncoding::Utf16LE;
    if (n == "utf16be") return TextEncoding::Utf16BE;
    if (n == "shiftjis" || n == "sjis" || n == "cp932" || n == "windows31j" || n == "mskanji") return TextEncoding::ShiftJis;
    if (n == "shiftjisx0208" || n == "sjisx0208" || n == "jisx0208") return TextEncoding::ShiftJisX0208;
    if (n == "shiftjis2004" || n == "sjis2004" || n == "shiftjisx0213" || n == "sjisx0213") return TextEncoding::ShiftJis2004;
    return std::nullopt;
}

bool isShiftJis(TextEncoding e) {
    return e == TextEncoding::ShiftJis || e == TextEncoding::ShiftJisX0208 || e == TextEncoding::ShiftJis2004;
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
    case TextEncoding::ShiftJisX0208:
    case TextEncoding::ShiftJis2004:
        return decodeShiftJis(bytes, e);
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
    case TextEncoding::ShiftJis:
    case TextEncoding::ShiftJisX0208:
    case TextEncoding::ShiftJis2004: {
        const SjisVariant v = sjisVariant(encoding);
        const SjisEncodeEntry* begin = v.encode;
        const SjisEncodeEntry* end = v.encode + v.encodeCount;
        auto find = [&](char32_t a, char32_t b) -> const SjisEncodeEntry* {
            const SjisEncodeEntry* it = std::lower_bound(begin, end, std::make_pair(a, b), [](const SjisEncodeEntry& e, const std::pair<char32_t, char32_t>& k) {
                return e.cp1 < k.first || (e.cp1 == k.first && e.cp2 < k.second);
            });
            return (it != end && it->cp1 == a && it->cp2 == b) ? it : nullptr;
        };
        // 2 文字の並びで 1 つの符号になるもの（Shift_JIS-2004 の か + 半濁点など）を先に見るので、1 文字先まで読む
        std::vector<char32_t> cps;
        each([&](char32_t cp) { cps.push_back(cp); });
        for (size_t i = 0; i < cps.size(); ++i) {
            const char32_t cp = cps[i];
            if (cp < 0x80) {
                out += static_cast<char>(cp);
                continue;
            }
            if (cp == 0x80 && v.byte80) {
                out += static_cast<char>(0x80);
                continue;
            }
            if (cp >= 0xFF61 && cp <= 0xFF9F) {
                out += static_cast<char>(0xA1 + (cp - 0xFF61));
                continue;
            }
            const SjisEncodeEntry* e = nullptr;
            if (i + 1 < cps.size() && (e = find(cp, cps[i + 1]))) {
                ++i;
            } else {
                e = find(cp, 0);
            }
            if (e) {
                out += static_cast<char>(e->code >> 8);
                out += static_cast<char>(e->code & 0xFF);
            } else {
                out += '?';
                if (unmappable) ++*unmappable;
            }
        }
        return out;
    }
    }
    return out;
}

} // namespace typeset::text
