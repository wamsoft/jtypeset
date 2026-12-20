// 文字コードの判定と変換（text/encoding）
#include <doctest/doctest.h>

#include <string>

#include "typeset/text/encoding.hpp"

using namespace typeset::text;

namespace {
// 「日本語ｶﾅ①～∥￢髙﨑①Ⅰ」。書きの選び方は Windows と同じ（髙 﨑 は IBM 拡張の 0xFBFC 0xFAB1。Python の cp932 は NEC 選定 IBM 拡張の 0xEEE0 0xED95 を選ぶ）
const std::string kUtf8 =
    "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xEF\xBD\xB6\xEF\xBE\x85\xE2\x91\xA0\xEF\xBD\x9E\xE2\x88\xA5\xEF\xBF\xA2"
    "\xE9\xAB\x99\xEF\xA8\x91\xE2\x91\xA0\xE2\x85\xA0";
const std::string kSjis = "\x93\xFA\x96\x7B\x8C\xEA\xB6\xC5\x87\x40\x81\x60\x81\x61\x81\xCA\xFB\xFC\xFA\xB1\x87\x40\x87\x54";
} // namespace

TEST_CASE("文字コード: 判定") {
    CHECK(detectEncoding("") == TextEncoding::Utf8);
    CHECK(detectEncoding("abc\r\n") == TextEncoding::Utf8);
    CHECK(detectEncoding(kUtf8) == TextEncoding::Utf8);
    CHECK(detectEncoding("\xEF\xBB\xBF" "abc") == TextEncoding::Utf8Bom);
    CHECK(detectEncoding(std::string("\xFF\xFE" "a\0", 4)) == TextEncoding::Utf16LE);
    CHECK(detectEncoding(std::string("\xFE\xFF\0a", 4)) == TextEncoding::Utf16BE);
    CHECK(detectEncoding(kSjis) == TextEncoding::ShiftJis);
    // 過長な符号化・サロゲートは UTF-8 として正しくない
    CHECK_FALSE(isValidUtf8("\xC0\xAF"));
    CHECK_FALSE(isValidUtf8("\xED\xA0\x80"));
    CHECK_FALSE(isValidUtf8("\xE6\x97"));
    CHECK(isValidUtf8("\xF0\x9F\x98\x80"));
}

TEST_CASE("文字コード: Shift_JIS（CP932）を読む・書く") {
    const DecodedText d = decodeText(kSjis);
    CHECK(d.encoding == TextEncoding::ShiftJis);
    CHECK(d.invalid == 0);
    CHECK(d.utf8 == kUtf8);

    size_t bad = 0;
    CHECK(encodeText(kUtf8, TextEncoding::ShiftJis, &bad) == kSjis);
    CHECK(bad == 0);

    // 読みの表に無い字も、CP932 に書けるものは書く（¬ U+00AC → ￢ と同じ 0x81CA）
    CHECK(encodeText("\xC2\xAC", TextEncoding::ShiftJis) == "\x81\xCA");

    // Shift_JIS に無い字は '?'
    bad = 0;
    CHECK(encodeText("a\xF0\x9F\x98\x80" "b", TextEncoding::ShiftJis, &bad) == "a?b");
    CHECK(bad == 1);

    // 不正なバイトは U+FFFD。2 バイト目が ASCII ならそれは次の字として読む
    const DecodedText bad1 = decodeText("\x85\x41" "x", TextEncoding::ShiftJis);
    CHECK(bad1.invalid == 1);
    CHECK(bad1.utf8 == "\xEF\xBF\xBD" "Ax");
    const DecodedText bad2 = decodeText("\x93", TextEncoding::ShiftJis);   // 途中で切れた
    CHECK(bad2.invalid == 1);
    CHECK(bad2.utf8 == "\xEF\xBF\xBD");
}

TEST_CASE("文字コード: UTF-8 の BOM と UTF-16") {
    const DecodedText b = decodeText("\xEF\xBB\xBF" "abc");
    CHECK(b.encoding == TextEncoding::Utf8Bom);
    CHECK(b.utf8 == "abc");
    CHECK(encodeText("abc", TextEncoding::Utf8Bom) == "\xEF\xBB\xBF" "abc");

    for (TextEncoding e : {TextEncoding::Utf16LE, TextEncoding::Utf16BE}) {
        const std::string s = kUtf8 + "\xF0\x9F\x98\x80";   // サロゲートペアも
        const std::string bytes = encodeText(s, e);
        CHECK(detectEncoding(bytes) == e);
        const DecodedText d = decodeText(bytes);
        CHECK(d.encoding == e);
        CHECK(d.invalid == 0);
        CHECK(d.utf8 == s);
    }

    // 不正な UTF-8 は U+FFFD にして数える
    const DecodedText u = decodeText("a\xFF" "b", TextEncoding::Utf8);
    CHECK(u.invalid == 1);
    CHECK(u.utf8 == "a\xEF\xBF\xBD" "b");
}
