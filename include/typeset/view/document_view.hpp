#ifndef TYPESET_VIEW_DOCUMENT_VIEW_HPP
#define TYPESET_VIEW_DOCUMENT_VIEW_HPP

#include <cstdint>
#include <vector>

#include "typeset/backend/raster.hpp"
#include "typeset/dl/item_index.hpp"
#include "typeset/page/flow_layouter.hpp"

/**
 * view/document_view — 連続モードの文書（page::ContinuousDocument）を場所で引き、見えている所だけ描く
 * （ビューワー化検討.md §4・§5）。窓の仕組みには依存しない
 *
 *  - DocumentIndex: 2 段の索引。ブロックは文書の行送り方向の位置で二分探索し、ブロックの中は dl::BandIndex の帯で引く
 *  - renderRows: 文書を scale 倍したデバイス座標の行の範囲を描く。ブロックの原点は整数ピクセル
 *    （llround(top × scale)）に置くので、同じ倍率なら行をどう分けて描いても（タイル）結果のピクセルは同じ
 *  - renderColumns: 縦組みの文書（右から左へ並ぶ）の列の範囲を描く（renderRows の縦組み版）
 *
 * 「位置」は行送り方向の位置（横組みは y、縦組みは右端からの距離 = −x。page::BlockResult::top と同じ向き）
 */
namespace typeset::view {

class DocumentIndex {
public:
    struct Entry {
        size_t block = 0;           ///< ContinuousDocument::blocks の添字
        double top = 0.0;           ///< ブロックの原点（行送り方向の位置）
        double inkTop = 0.0;        ///< 描くものの行送り方向の範囲（回り込みの図などはブロックの外に出る）
        double inkBottom = 0.0;
        dl::BandIndex items;        ///< ブロックの局所座標の索引（縦組みは x で引く）
    };

    DocumentIndex() = default;
    /// @param band ブロックの中の帯の高さ（縦組みは幅。pt）
    explicit DocumentIndex(const page::ContinuousDocument& doc, Pt band = 256.0f);

    /// 行送り方向の位置 [y0, y1) にインクが掛かるブロック（entries() の添字、文書の順）
    void entriesIn(double y0, double y1, std::vector<size_t>& out) const;

    const page::ContinuousDocument* document() const { return doc_; }
    const std::vector<Entry>& entries() const { return entries_; }

private:
    const page::ContinuousDocument* doc_ = nullptr;
    std::vector<Entry> entries_;          ///< 描くものがあるブロックだけ
    std::vector<double> maxInkBottom_;    ///< entries_[0..i] の inkBottom の最大（二分探索用）
    double maxRise_ = 0.0;                ///< top − inkTop の最大（始端側へのはみ出し）
};

struct RenderStats {
    size_t blocks = 0;
    size_t items = 0;
};

/**
 * 文書を scale 倍（pt → px）したデバイス座標で、行 [devTop, devTop + height) を pixels に描く。
 * 横は dx（ピクセル）ずらす。背景は塗らない（先に塗っておく）
 */
void renderRows(backend::RasterRenderer& renderer, const DocumentIndex& index, float scale, float dx,
                int64_t devTop, uint32_t* pixels, int width, int height, int stridePixels,
                RenderStats* stats = nullptr);

/**
 * 縦組みの文書（文書座標の x は右端が 0 で左へ負）を scale 倍したデバイス座標で、列 [devLeft, devLeft + width) を
 * pixels に描く（devLeft は負）。縦は dy（ピクセル）ずらす。ブロックの右端は整数ピクセル（−llround(top × scale)）に
 * 置くので、列をどう分けて描いても（タイル）結果のピクセルは同じ。背景は塗らない
 */
void renderColumns(backend::RasterRenderer& renderer, const DocumentIndex& index, float scale, float dy,
                   int64_t devLeft, uint32_t* pixels, int width, int height, int stridePixels,
                   RenderStats* stats = nullptr);

} // namespace typeset::view

#endif // TYPESET_VIEW_DOCUMENT_VIEW_HPP
