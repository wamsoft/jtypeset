/**
 * orientation.cpp — UAX #50 Vertical_Orientation の判定（表は vertical_orientation_data.inc）
 */

#include "typeset/text/orientation.hpp"

#include <algorithm>
#include <iterator>

namespace typeset::text {

namespace {

struct Range {
    char32_t first;
    char32_t last;
    CharOrientation orientation;
};

/// UAX #50 で R 以外の範囲（昇順）
constexpr Range kRanges[] = {
#include "vertical_orientation_data.inc"
};

/// UAX #50 では R だが、フォントが縦組み用の字形を持てば正立にする文字
bool prefersVerticalForm(char32_t cp) {
    switch (cp) {
    case 0x2014:   // — EM DASH
    case 0x2015:   // ― HORIZONTAL BAR
    case 0x2025:   // ‥ TWO DOT LEADER
    case 0x2026:   // … HORIZONTAL ELLIPSIS
    case 0x2E3A:   // ⸺ TWO-EM DASH
    case 0x2E3B:   // ⸻ THREE-EM DASH
    case 0xFF0D:   // － FULLWIDTH HYPHEN-MINUS
    case 0xFF1C:   // ＜ FULLWIDTH LESS-THAN SIGN
    case 0xFF1D:   // ＝ FULLWIDTH EQUALS SIGN
    case 0xFF1E:   // ＞ FULLWIDTH GREATER-THAN SIGN
        return true;
    default:
        return false;
    }
}

} // namespace

CharOrientation getCharOrientation(char32_t cp) {
    const auto* begin = std::begin(kRanges);
    const auto* end = std::end(kRanges);
    const auto* it = std::upper_bound(begin, end, cp, [](char32_t v, const Range& r) { return v < r.first; });
    if (it != begin && cp <= (it - 1)->last) return (it - 1)->orientation;
    return prefersVerticalForm(cp) ? CharOrientation::UprightIfVerticalForm : CharOrientation::Rotated;
}

char32_t quotePartner(char32_t cp) {
    switch (cp) {
    case 0x2018: return 0x2019;
    case 0x2019: return 0x2018;
    case 0x201C: return 0x201D;
    case 0x201D: return 0x201C;
    default: return 0;
    }
}

} // namespace typeset::text
