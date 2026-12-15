#include "typeset/view/document_view.hpp"

#include <algorithm>
#include <cmath>

namespace typeset::view {

DocumentIndex::DocumentIndex(const page::ContinuousDocument& doc, Pt band) : doc_(&doc) {
    for (size_t i = 0; i < doc.blocks.size(); ++i) {
        const page::BlockResult& b = doc.blocks[i];
        if (b.dl.items.empty()) continue;
        Entry e;
        e.block = i;
        e.top = b.top;
        e.items = dl::BandIndex(b.dl, band);
        const Rect& ink = e.items.inkBounds();
        if (ink.w <= 0.0f && ink.h <= 0.0f) continue;   // 描くものが無い（しおりだけ）
        e.inkTop = b.top + ink.y;
        e.inkBottom = b.top + ink.bottom();
        maxRise_ = std::max(maxRise_, e.top - e.inkTop);
        maxInkBottom_.push_back(std::max(maxInkBottom_.empty() ? e.inkBottom : maxInkBottom_.back(), e.inkBottom));
        entries_.push_back(std::move(e));
    }
}

void DocumentIndex::entriesIn(double y0, double y1, std::vector<size_t>& out) const {
    out.clear();
    // inkBottom の累積最大が y0 を越える最初のブロックから、top が y1 + 上へのはみ出し を越えるまで
    const auto first = std::upper_bound(maxInkBottom_.begin(), maxInkBottom_.end(), y0);
    for (size_t i = static_cast<size_t>(first - maxInkBottom_.begin()); i < entries_.size(); ++i) {
        const Entry& e = entries_[i];
        if (e.top > y1 + maxRise_) break;
        if (e.inkBottom <= y0 || e.inkTop >= y1) continue;
        out.push_back(i);
    }
}

void renderRows(backend::RasterRenderer& renderer, const DocumentIndex& index, float scale, float dx,
                int64_t devTop, uint32_t* pixels, int width, int height, int stridePixels, RenderStats* stats) {
    if (!index.document() || width <= 0 || height <= 0 || scale <= 0.0f) return;
    // 1px の余裕をとって文書座標の範囲に直す（AA の縁）
    const double y0 = (static_cast<double>(devTop) - 1.0) / scale;
    const double y1 = (static_cast<double>(devTop) + height + 1.0) / scale;
    std::vector<size_t> blocks;
    index.entriesIn(y0, y1, blocks);
    std::vector<uint32_t> items;
    for (size_t k : blocks) {
        const DocumentIndex::Entry& e = index.entries()[k];
        const page::BlockResult& b = index.document()->blocks[e.block];
        e.items.query(static_cast<Pt>(y0 - e.top), static_cast<Pt>(y1 - e.top), items);
        if (items.empty()) continue;
        // ブロックは自分の上端を 0 行目とするデバイス座標で描き、バッファの 0 行目がその何行目かを渡す
        // （どのタイルでも同じ変換になるので、ピクセルが一致する）
        Matrix m = Matrix::scaling(scale, scale);
        m.dx = dx;
        const int64_t blockTop = std::llround(e.top * scale);
        renderer.render(b.dl, items.data(), items.size(), pixels, width, height, stridePixels, m,
                        static_cast<int>(devTop - blockTop));
        if (stats) {
            ++stats->blocks;
            stats->items += items.size();
        }
    }
}

} // namespace typeset::view
