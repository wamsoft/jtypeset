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
 *  3. それ以外 → ShiftJis（Windows の CP932）。Shift_JIS のほかの版は判定しない（読み直すときに指定する）
 *
 * Shift_JIS の版:
 *  - ShiftJis       Windows の CP932（Windows-31J）。NEC 特殊文字・IBM 拡張・外字領域を含む。書きの選び方も Windows と同じ
 *  - ShiftJisX0208  JIS X 0208 の Shift_JIS（macOS・Java・iconv の「Shift_JIS」）。CP932 と 6 字の読みが違う
 *                   （0x8160 が 〜 U+301C、0x8161 ‖ U+2016、0x817C − U+2212、0x8191 ¢ 0x8192 £ 0x81CA ¬ が U+00A2 U+00A3 U+00AC）
 *  - ShiftJis2004   JIS X 0213 の Shift_JIS-2004。第 3・第 4 水準を含む（U+10000 以上の字、2 文字の並びになる字がある）
 * どの版も 0x5C・0x7E は ASCII の \ ~ として読む。書きでは、上の 6 組は版の読みに無い方の字も同じ符号へ書く
 *（Windows で書いた ～ U+FF5E を JIS X 0208 の版で書き出しても ? にしない）。
 *
 * 表は scripts/gen_sjis.py が作る src/text/sjis_tables.inc。ICU は使わない。
 */
namespace typeset::text {

enum class TextEncoding { Utf8, Utf8Bom, Utf16LE, Utf16BE, ShiftJis, ShiftJisX0208, ShiftJis2004 };

/// 表示用の名前（"UTF-8" "UTF-8 (BOM)" "UTF-16 LE" "UTF-16 BE" "Shift_JIS" "Shift_JIS (JIS X 0208)" "Shift_JIS-2004"）
const char* encodingName(TextEncoding e);

/// 設定・コマンドラインで使う名前（"utf-8" "utf-8-bom" "utf-16le" "utf-16be" "shift_jis" "shift_jis_x0208" "shift_jis_2004"）
const char* encodingKey(TextEncoding e);

/// 名前から文字コードを引く。大文字小文字と - _ 空白は区別しない。"auto" や知らない名前は nullopt。
/// 別名: utf8 / utf16（LE）/ sjis・cp932・windows-31j（CP932）/ jis_x0208・sjis_x0208（JIS X 0208）/
/// sjis_2004・shift_jis_x0213・shift_jisx0213（Shift_JIS-2004）
std::optional<TextEncoding> encodingFromName(std::string_view name);

/// Shift_JIS のどれかの版か
bool isShiftJis(TextEncoding e);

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
