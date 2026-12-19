#ifndef TYPESET_DL_ITEM_INDEX_HPP
#define TYPESET_DL_ITEM_INDEX_HPP

#include <cstdint>
#include <vector>

#include "typeset/dl/display_list.hpp"

/**
 * dl/item_index — 表示リストの要素を「縦の範囲」で引く索引（ビューワーの間引き描画用）
 *
 *  - conservativeBounds: 描くインクを必ず含む外接矩形（大きめ）。dl::bounds（em box の概算）と違い、
 *    回転・斜体・縁取り・太らせ・ぼかし・線の突き出し・Group の clip を見る
 *  - BandIndex: 要素を固定の高さの帯に分け、帯ごとに「掛かる要素の添字」を昇順に持つ。
 *    query(y0, y1) は範囲に掛かる要素の添字を描画順（昇順・重複なし）で返す。Group は中に降りず 1 要素。
 *    alongX なら横の範囲で引く（縦組みの文書を横へ送って見せるとき）
 */
namespace typeset::dl {

/// 要素のインクを含む外接矩形（ctm を掛けた座標系で）。描かない要素（しおり）は空
Rect conservativeBounds(const Item& item, const Matrix& ctm = Matrix::identity());

class BandIndex {
public:
    BandIndex() = default;
    /// @param band 帯の高さ（alongX なら幅。list の座標で）
    /// @param alongX 横の範囲で引く（帯を縦に切る）
    explicit BandIndex(const DisplayList& list, Pt band = 256.0f, bool alongX = false);

    /// [y0, y1) に縦の範囲（alongX なら横の範囲）が掛かる要素の添字（昇順）を out に入れる（out は先に空にする）
    void query(Pt y0, Pt y1, std::vector<uint32_t>& out) const;
    bool alongX() const { return alongX_; }

    /// 全要素のインクの範囲（要素が無ければ空）
    const Rect& inkBounds() const { return ink_; }
    /// 要素の外接矩形（list.items と同じ添字。描かない要素は空）
    const std::vector<Rect>& itemBounds() const { return bounds_; }
    size_t bandCount() const { return bands_.size(); }

private:
    std::vector<Rect> bounds_;
    Rect ink_;
    Pt band_ = 256.0f;
    Pt top_ = 0.0f;                               ///< 帯 0 の上端（alongX なら左端）
    bool alongX_ = false;
    std::vector<std::vector<uint32_t>> bands_;
};

} // namespace typeset::dl

#endif // TYPESET_DL_ITEM_INDEX_HPP
