#include "typeset/dl/item_index.hpp"

#include <algorithm>
#include <cmath>

namespace typeset::dl {

namespace {

/// min / max で広げる外接矩形（幅・高さ 0 の線も落とさない）
struct Acc {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    bool any() const { return x0 <= x1 && y0 <= y1; }
    void add(Point p) {
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
    }
    void add(const Rect& r) {
        add(Point{r.x, r.y});
        add(Point{r.right(), r.bottom()});
    }
    /// m で写した矩形 r の 4 隅
    void addTransformed(const Rect& r, const Matrix& m) {
        add(m.apply(Point{r.x, r.y}));
        add(m.apply(Point{r.right(), r.y}));
        add(m.apply(Point{r.right(), r.bottom()}));
        add(m.apply(Point{r.x, r.bottom()}));
    }
    Rect rect(float pad = 0.0f) const {
        if (!any()) return Rect{};
        return Rect{x0 - pad, y0 - pad, (x1 - x0) + 2.0f * pad, (y1 - y0) + 2.0f * pad};
    }
};

/// m の拡大率の上限（線幅・ぼかしを写すため）
float maxScale(const Matrix& m) {
    const float a = std::sqrt(m.xx * m.xx + m.yx * m.yx);
    const float b = std::sqrt(m.xy * m.xy + m.yy * m.yy);
    return std::max(a, b);
}

void accumulate(const Item& item, const Matrix& ctm, Acc& acc);

void accumulateGroup(const Group& g, const Matrix& ctm, Acc& acc) {
    Acc inner;
    const Matrix m = multiply(ctm, g.xform);
    for (const Item& c : g.children) accumulate(c, m, inner);
    if (!inner.any()) return;
    Rect r = inner.rect();
    if (g.clip) {
        Acc clip;
        clip.addTransformed(*g.clip, ctm);
        const Rect c = clip.rect();
        const float x0 = std::max(r.x, c.x), y0 = std::max(r.y, c.y);
        const float x1 = std::min(r.right(), c.right()), y1 = std::min(r.bottom(), c.bottom());
        if (x0 > x1 || y0 > y1) return;
        r = Rect{x0, y0, x1 - x0, y1 - y0};
    }
    acc.add(r);
}

void accumulate(const Item& item, const Matrix& ctm, Acc& acc) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
        if (run->glyphs.empty()) return;
        // グリフ 1 つの箱（ペン位置から）: 横 −1em〜+2em、縦 −1.5em〜+1em（y-down）。字形・長いダッシュ・合字・
        // 上付きを大きめに含む
        const float s = run->size;
        const Rect box{-1.0f * s, -1.5f * s, 3.0f * s, 2.5f * s};
        float pad = run->embolden + run->blur * 3.0f;
        if (run->stroke) pad += run->stroke->width;
        Acc a;
        for (const Glyph& g : run->glyphs) {
            Matrix m = Matrix::fromMat2(g.xform);
            m.dx = g.pos.x;
            m.dy = g.pos.y;
            a.addTransformed(box, multiply(ctm, m));
        }
        acc.add(a.rect(pad * maxScale(ctm) + 1.0f));
    } else if (const auto* path = std::get_if<PathItem>(&item)) {
        if (path->path.empty()) return;
        Acc a;
        a.addTransformed(path->path.controlBounds(), ctm);
        float pad = 0.5f;
        if (path->stroke) {
            const Stroke& st = *path->stroke;
            const float miter = st.join == StrokeJoin::Miter ? std::max(1.0f, st.miterLimit) : 1.0f;
            pad += st.width * 0.5f * std::max(miter, 1.5f) * maxScale(ctm);
        }
        acc.add(a.rect(pad));
    } else if (const auto* rect = std::get_if<RectItem>(&item)) {
        Acc a;
        a.addTransformed(rect->rect, ctm);
        acc.add(a.rect(0.5f));
    } else if (const auto* img = std::get_if<ImageItem>(&item)) {
        if (!img->image) return;
        Acc a;
        a.addTransformed(Rect{0.0f, 0.0f, static_cast<float>(img->image->width), static_cast<float>(img->image->height)},
                         multiply(ctm, img->xform));
        acc.add(a.rect(0.5f));
    } else if (const auto* g = std::get_if<Group>(&item)) {
        accumulateGroup(*g, ctm, acc);
    }
    // Bookmark は描かない
}

} // namespace

Rect conservativeBounds(const Item& item, const Matrix& ctm) {
    Acc acc;
    accumulate(item, ctm, acc);
    return acc.rect();
}

BandIndex::BandIndex(const DisplayList& list, Pt band, bool alongX) : band_(std::max(1.0f, band)), alongX_(alongX) {
    bounds_.reserve(list.items.size());
    Acc all;
    for (const Item& item : list.items) {
        bounds_.push_back(conservativeBounds(item));
        if (bounds_.back().w > 0.0f || bounds_.back().h > 0.0f) all.add(bounds_.back());
    }
    ink_ = all.rect();
    if (!all.any()) return;
    // 帯を切る軸の範囲 [lo, hi)
    const auto lo = [this](const Rect& r) { return alongX_ ? r.x : r.y; };
    const auto hi = [this](const Rect& r) { return alongX_ ? r.right() : r.bottom(); };
    top_ = std::floor(lo(ink_) / band_) * band_;
    const size_t n = static_cast<size_t>(std::floor((hi(ink_) - top_) / band_)) + 1;
    bands_.resize(n);
    for (size_t i = 0; i < bounds_.size(); ++i) {
        const Rect& r = bounds_[i];
        if (r.w <= 0.0f && r.h <= 0.0f) continue;
        const size_t b0 = static_cast<size_t>(std::max(0.0f, std::floor((lo(r) - top_) / band_)));
        const size_t b1 = std::min(n - 1, static_cast<size_t>(std::max(0.0f, std::floor((hi(r) - top_) / band_))));
        for (size_t b = b0; b <= b1; ++b) bands_[b].push_back(static_cast<uint32_t>(i));
    }
}

void BandIndex::query(Pt y0, Pt y1, std::vector<uint32_t>& out) const {
    out.clear();
    const auto lo = [this](const Rect& r) { return alongX_ ? r.x : r.y; };
    const auto hi = [this](const Rect& r) { return alongX_ ? r.right() : r.bottom(); };
    if (bands_.empty() || y1 < lo(ink_) || y0 > hi(ink_)) return;
    const long b0 = std::max(0L, static_cast<long>(std::floor((y0 - top_) / band_)));
    const long b1 = std::min(static_cast<long>(bands_.size()) - 1, static_cast<long>(std::floor((y1 - top_) / band_)));
    for (long b = b0; b <= b1; ++b) {
        for (uint32_t i : bands_[static_cast<size_t>(b)]) {
            const Rect& r = bounds_[i];
            if (hi(r) < y0 || lo(r) >= y1) continue;
            out.push_back(i);
        }
    }
    if (b1 > b0) {
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }
}

} // namespace typeset::dl
