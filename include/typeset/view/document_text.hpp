#ifndef TYPESET_VIEW_DOCUMENT_TEXT_HPP
#define TYPESET_VIEW_DOCUMENT_TEXT_HPP

#include <optional>
#include <string>
#include <vector>

#include "typeset/page/flow_layouter.hpp"

/**
 * view/document_text — 連続モードの文書（page::ContinuousDocument）の中のテキストとのやりとり
 * （ビューワー化検討.md §6）。点 → 文字、選択範囲の矩形とテキスト、リンクの当たり判定、文書内リンクの行き先、
 * 検索、組み直しの前後で同じ所を見せるための位置の控え。点と矩形は文書座標（pt）。
 *
 * ブロックは行送り方向に隙間なく並ぶ。「位置」（y と書いた引数・戻り値）は行送り方向の位置で、横組みは y、
 * 縦組み（右から左）は右端からの距離（文書座標の x は右端が 0 で左へ負なので −x。positionOf）。
 * 柱・ノンブル（Role::Running）とリストのラベル（Role::Label）は選択・検索の対象にしない
 */
namespace typeset::view {

/// 文書の中の文字の位置（キャレットの位置。ch の文字の前）
struct TextPos {
    size_t block = 0;           ///< ContinuousDocument::blocks の添字
    size_t para = 0;            ///< BlockResult::paragraphs の添字
    size_t ch = 0;              ///< 段落のテキストでの位置（UTF-16）

    bool operator==(const TextPos& o) const { return block == o.block && para == o.para && ch == o.ch; }
    bool operator!=(const TextPos& o) const { return !(*this == o); }
    bool operator<(const TextPos& o) const {
        if (block != o.block) return block < o.block;
        if (para != o.para) return para < o.para;
        return ch < o.ch;
    }
};

struct TextRange {
    TextPos start;
    TextPos end;
};

/// 文書座標の点の行送り方向の位置（横組みは y、縦組みは −x）
double positionOf(const page::ContinuousDocument& doc, Point p);

/// 位置 y を含むブロック（文書の外は最初・最後のブロック）。ブロックが無ければ 0
size_t blockAt(const page::ContinuousDocument& doc, double y);

/**
 * 点 → 文字（文書座標）。文字の後半ならその次の位置。段落の外（段落間・図・表の罫）は最も近い段落の
 * 最も近い文字に丸める。選択できる段落が文書に無ければ nullopt
 */
std::optional<TextPos> hitText(const page::ContinuousDocument& doc, Point p);

/// 選択範囲 [a, b)（順不同）の矩形（文書座標。行ごと）。位置 y0..y1 に掛かるブロックの分だけ出す
void selectionRects(const page::ContinuousDocument& doc, TextPos a, TextPos b, double y0, double y1,
                    std::vector<Rect>& out);

/**
 * 選択範囲 [a, b)（順不同）のテキスト。段落の境は改行。表は同じ行のセルをタブ、行を改行で区切る（TSV）。
 * テキストは組んだ段落のもの（置換後: 見出し番号・図番号を含む）
 */
std::u16string selectedText(const page::ContinuousDocument& doc, TextPos a, TextPos b);

/// 文書の先頭と末尾の位置（全選択用）
TextPos documentStart(const page::ContinuousDocument& doc);
TextPos documentEnd(const page::ContinuousDocument& doc);

/// リンク（文書座標の矩形。行をまたぐリンクは行ごと）
struct LinkHit {
    std::string href;
    std::vector<Rect> rects;
};

/// 点にあるリンク
std::optional<LinkHit> linkAt(const page::ContinuousDocument& doc, Point p);

/// ブロックの中のリンク（段落の順）
std::vector<LinkHit> linksIn(const page::ContinuousDocument& doc, size_t block);

/// 文書内リンクの名前（先頭の # は除く）→ 位置。無ければ nullopt
std::optional<double> anchorPosition(const page::ContinuousDocument& doc, const std::string& name);

/// 検索（UTF-16 の部分一致。ignoreCase なら ASCII と全角英字の大文字小文字を区別しない）。文書の順
std::vector<TextRange> findText(const page::ContinuousDocument& doc, const std::u16string& query,
                                bool ignoreCase = true);

/**
 * 組み直しの前後で同じ所を見せるための位置の控え（ビューワー化検討.md §6.4）。
 * 「表示の始端の位置 y 以降で最初の行」を (ブロック, 段落の通し番号, 行頭の文字, 始端から行までの距離) で覚える
 * （縦組みなら表示の右端から左へ）。
 * 段落の無いブロック（画像・図）ではブロックの中の比率で覚える
 */
struct ScrollAnchor {
    bool valid = false;
    page::BlockResult::Kind kind = page::BlockResult::Kind::Block;
    size_t blockIndex = 0;      ///< Flow のブロック（BlockResult::blockIndex）
    size_t para = static_cast<size_t>(-1);   ///< BlockResult::paragraphs の添字（無ければ比率）
    size_t ch = 0;              ///< 行頭の文字
    double offset = 0.0;        ///< 行の中心線の位置 − 表示の始端の位置（pt）
    double ratio = 0.0;         ///< 段落の無いブロックでの (y − top) / height
};

ScrollAnchor scrollAnchorAt(const page::ContinuousDocument& doc, double y);

/// 控えた位置が同じ距離に来る表示の始端の位置（組み直した文書で）。見つからなければ nullopt
std::optional<double> resolveScrollAnchor(const page::ContinuousDocument& doc, const ScrollAnchor& a);

} // namespace typeset::view

#endif // TYPESET_VIEW_DOCUMENT_TEXT_HPP
