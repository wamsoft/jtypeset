#ifndef TYPESET_TEXT_ENCODING_HPP
#define TYPESET_TEXT_ENCODING_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

/**
 * text/encoding — テキストファイルの文字コードの判定と変換（UTF-8 / UTF-16 / Shift_JIS）
 *
 * 判定（detectEncoding）:
 *  1. 先頭の BOM: EF BB BF → Utf8Bom、FF FE → Utf16LE、FE FF → Utf16BE
 *  2. 全体が UTF-8 として正しい（ASCII だけのものも）→ Utf8
 *  3. それ以外 → ShiftJis（Windows の CP932。NEC 特殊文字・IBM 拡張・外字領域を含む）
 *
 * 表は scripts/gen_cp932.py が作る src/text/cp932_table.inc。ICU は使わない。
 */
namespace typeset::text {

enum class TextEncoding { Utf8, Utf8Bom, Utf16LE, Utf16BE, ShiftJis };

/// 表示用の名前（"UTF-8" "UTF-8 (BOM)" "UTF-16 LE" "UTF-16 BE" "Shift_JIS"）
const char* encodingName(TextEncoding e);

/// バイト列の文字コードを判定する
TextEncoding detectEncoding(std::string_view bytes);

struct DecodedText {
    std::string utf8;                 ///< BOM を除いた UTF-8
    TextEncoding encoding = TextEncoding::Utf8;
    size_t invalid = 0;               ///< その文字コードとして読めず U+FFFD にした数
};

/// バイト列を UTF-8 にする。force を渡せば判定せずにその文字コードで読む
DecodedText decodeText(std::string_view bytes, std::optional<TextEncoding> force = std::nullopt);

/// UTF-8 を指定の文字コードのバイト列にする（Utf8Bom・Utf16 は BOM を付ける）。
/// Shift_JIS に無い文字は '?' にし、その数を unmappable に足す。不正な UTF-8 は U+FFFD として扱う
std::string encodeText(std::string_view utf8, TextEncoding encoding, size_t* unmappable = nullptr);

/// 全体が UTF-8 として正しいか（過長な符号化・サロゲート・U+10FFFF 超えは不正）
bool isValidUtf8(std::string_view bytes);

} // namespace typeset::text

#endif // TYPESET_TEXT_ENCODING_HPP
