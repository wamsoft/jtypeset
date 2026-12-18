#ifndef TYPESET_TEXT_ORIENTATION_HPP
#define TYPESET_TEXT_ORIENTATION_HPP

#include <cstdint>

/**
 * text/orientation — UAX #50 Vertical_Orientation 相当の判定
 */
namespace typeset::text {

/// 縦組み中の 1 文字の向き（UAX #50 の Vertical_Orientation）
enum class CharOrientation : uint8_t {
    Upright,                ///< U / Tu: 正立（縦組み用の字形への置換は HarfBuzz の vert / vrt2 が行う）
    Rotated,                ///< R: 横倒し（時計回りに 90 度）
    UprightIfVerticalForm,  ///< Tr: フォントが縦組み用の字形を持てば正立、無ければ横倒し
};

/**
 * UAX #50 の値を返す（表は scripts/gen_vertical_orientation.py が VerticalOrientation.txt から作る）。
 * 次の R の文字は UprightIfVerticalForm として返す（和文のフォントは縦組み用の字形を持つことが多く、
 * 横倒しだと欧文の字形・欧文の高さで倒れて列の中心から外れる）:
 * ダーシ（— ― ⸺ ⸻）、リーダー（‥ …）、全角の － ＜ ＝ ＞
 */
CharOrientation getCharOrientation(char32_t cp);

/// 対になる引用符の相方（‘ ↔ ’、“ ↔ ”）。それ以外は 0
char32_t quotePartner(char32_t cp);

} // namespace typeset::text

#endif // TYPESET_TEXT_ORIENTATION_HPP
