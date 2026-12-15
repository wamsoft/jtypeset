// 間引き描画の索引（dl::BandIndex・view::DocumentIndex）とタイル描画のテスト
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "typeset/backend/raster.hpp"
#include "typeset/block/block.hpp"
#include "typeset/dl/item_index.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/image/image.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/view/document_view.hpp"

using namespace typeset;

namespace {

struct Fixture {
    font::FontSet fonts;
    std::shared_ptr<glyphware::Face> jp;
    Fixture() { jp = fonts.loadFile("data/NotoSerifJP-Regular.otf", "serif-ja"); }
    bool ok() const { return static_cast<bool>(jp); }
    TextStyle style(Pt size = 10.0f) const {
        TextStyle s;
        s.font.family = {"serif-ja"};
        s.size = size;
        return s;
    }
};

/// グラデーションの画像（拡大で標本の位置が少しでもずれると色が変わる）
std::shared_ptr<dl::Image> gradientImage(int w, int h) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &px[(static_cast<size_t>(y) * w + x) * 4];
            p[0] = static_cast<uint8_t>(x * 255 / std::max(1, w - 1));
            p[1] = static_cast<uint8_t>(y * 255 / std::max(1, h - 1));
            p[2] = static_cast<uint8_t>((x * 7 + y * 13) & 255);
            p[3] = 255;
        }
    return image::fromRgba(w, h, px.data());
}

/// 見出し・段落（ルビ・脚注）・リスト・図・罫線の Flow（ブロックがいくつも画面をまたぐ長さ）
block::Flow sampleFlow(const Fixture& fx) {
    block::Flow flow;
    std::u16string body;
    for (int i = 0; i < 10; ++i) body += u"見えている所だけを描き、帯のタイルを使い回す。「括弧」や（丸括弧）も入れる。";
    for (int sec = 1; sec <= 6; ++sec) {
        flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(16.0f)), 1, std::nullopt, true);
        for (int k = 0; k < 3; ++k) {
            inl::Paragraph p = inl::Paragraph::plain(body, fx.style());
            p.annotations.push_back(inl::Annotation::ruby(0, 2, u"みえて"));
            p.addFootnote(inl::Paragraph::plain(u"注。", fx.style(8.0f)), inl::superscriptStyle(fx.style()));
            flow.addParagraph(p);
        }
        block::ListBlock list;
        for (int k = 0; k < 3; ++k) list.items.push_back(inl::Paragraph::plain(body.substr(0, 60), fx.style()));
        flow.addList(list);
        if (sec % 2 == 0) {
            block::ImageBlock img;
            img.image = gradientImage(40, 20);
            img.size = Size{160, 80};
            img.caption = inl::Paragraph::plain(u"{fig} 図", fx.style(9.0f));
            flow.addImage(img);
        }
        flow.addRule(1.0f);
    }
    return flow;
}

page::PageMaster sampleMaster() {
    page::PageMaster m;
    m.size = Size{420, 600};
    m.margin = page::Margins{30, 40, 25, 25};
    m.writingMode = WritingMode::HorizontalTb;
    return m;
}

/// 非白のピクセルの外接矩形（無ければ空）
Rect inkOf(const std::vector<uint32_t>& px, int w, int h) {
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (px[static_cast<size_t>(y) * w + x] != 0xFFFFFFFFu) {
                x0 = std::min(x0, x); y0 = std::min(y0, y);
                x1 = std::max(x1, x); y1 = std::max(y1, y);
            }
    if (x1 < 0) return Rect{};
    return Rect{float(x0), float(y0), float(x1 - x0 + 1), float(y1 - y0 + 1)};
}

/// 回転・斜体・縁取り・太らせのグリフ、miter の線、clip 付きの Group を含む表示リスト
dl::DisplayList trickyList(const Fixture& fx) {
    dl::DisplayList l;
    l.page = Size{300, 300};
    auto run = [&](Point pos, Mat2 xf) {
        dl::GlyphRun r;
        r.face = fx.jp;
        r.size = 24.0f;
        for (uint32_t gid : {1000u, 2000u, 3000u}) {
            dl::Glyph g;
            g.gid = gid;
            g.pos = pos;
            g.xform = xf;
            r.glyphs.push_back(g);
            pos.x += 24.0f;
        }
        r.fill = Paint(Color{0, 0, 0, 255});
        return r;
    };
    l.items.push_back(run({30, 60}, Mat2{}));
    Mat2 rot{0.0f, -1.0f, 1.0f, 0.0f};   // 90° 回転
    l.items.push_back(run({150, 60}, rot));
    Mat2 ital{1.0f, -0.3f, 0.0f, 1.0f};
    dl::GlyphRun stroked = run({30, 140}, ital);
    stroked.stroke = Stroke{Color{200, 0, 0, 255}, 3.0f};
    stroked.embolden = 1.0f;
    l.items.push_back(stroked);
    dl::PathItem p;
    p.path.moveTo(160, 120);
    p.path.lineTo(260, 125);
    p.path.lineTo(165, 135);   // 鋭い角（miter が突き出す）
    p.stroke = Stroke{Color{0, 0, 200, 255}, 4.0f};
    l.items.push_back(p);
    dl::Group g;
    g.xform = Matrix::translation(20, 180);
    g.clip = Rect{20, 180, 100, 40};
    g.children.push_back(run({0, 30}, Mat2{}));
    l.items.push_back(g);
    return l;
}

} // namespace

TEST_CASE("索引: 保守的な外接矩形は描いたインクを含む") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(sampleFlow(fx), sampleMaster());
    std::vector<const dl::DisplayList*> lists;
    for (const page::BlockResult& b : doc.blocks) lists.push_back(&b.dl);
    const dl::DisplayList tricky = trickyList(fx);
    lists.push_back(&tricky);

    backend::RasterRenderer r;
    const float s = 2.0f;
    const float pad = 60.0f;   // ブロックの外へのはみ出しも写るように
    size_t checked = 0;
    for (const dl::DisplayList* list : lists) {
        const Rect ink = dl::bounds(*list);
        const int w = static_cast<int>(std::ceil((std::max(list->page.w, ink.right()) + 2 * pad) * s));
        const int h = static_cast<int>(std::ceil((std::max(list->page.h, ink.bottom()) + 2 * pad) * s));
        Matrix m = Matrix::scaling(s, s);
        m.dx = pad * s;
        m.dy = pad * s;
        std::vector<uint32_t> px;
        for (const dl::Item& item : list->items) {
            if (std::get_if<dl::Bookmark>(&item)) continue;
            dl::DisplayList one;
            one.items.push_back(item);
            px.assign(static_cast<size_t>(w) * h, 0xFFFFFFFFu);
            r.render(one, px.data(), w, h, w, m);
            const Rect got = inkOf(px, w, h);
            if (got.empty()) continue;
            const Rect b = dl::conservativeBounds(item, m);
            CHECK(got.x >= b.x - 1.0f);
            CHECK(got.y >= b.y - 1.0f);
            CHECK(got.right() <= b.right() + 1.0f);
            CHECK(got.bottom() <= b.bottom() + 1.0f);
            ++checked;
        }
    }
    CHECK(checked > 100);
}

TEST_CASE("索引: DocumentIndex と BandIndex は総当たりと同じ要素を返す") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(sampleFlow(fx), sampleMaster());
    const view::DocumentIndex index(doc, 64.0f);   // 帯を細かくして帯をまたぐ要素を増やす
    REQUIRE(!index.entries().empty());

    std::vector<size_t> got;
    std::vector<uint32_t> items;
    for (double y0 = -50.0; y0 < doc.height + 50.0; y0 += 37.0) {
        const double y1 = y0 + 123.0;
        index.entriesIn(y0, y1, got);
        std::vector<size_t> expect;
        for (size_t i = 0; i < index.entries().size(); ++i) {
            const auto& e = index.entries()[i];
            if (e.inkBottom > y0 && e.inkTop < y1) expect.push_back(i);
        }
        CHECK(got == expect);
        for (size_t i : got) {
            const auto& e = index.entries()[i];
            const Pt ly0 = static_cast<Pt>(y0 - e.top), ly1 = static_cast<Pt>(y1 - e.top);
            e.items.query(ly0, ly1, items);
            std::vector<uint32_t> brute;
            const auto& bs = e.items.itemBounds();
            for (uint32_t k = 0; k < bs.size(); ++k) {
                if ((bs[k].w > 0.0f || bs[k].h > 0.0f) && !(bs[k].bottom() < ly0 || bs[k].y >= ly1)) brute.push_back(k);
            }
            CHECK(items == brute);
        }
    }
}

TEST_CASE("タイル: 帯に分けて描いても 1 回で描いた画面とピクセルが一致し、間引き無しとも一致する") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(sampleFlow(fx), sampleMaster());
    const view::DocumentIndex index(doc, 128.0f);
    backend::RasterRenderer r;

    const int W = 600, H = 700, T = 160;   // タイルは 160 行（画面の途中で切れる）
    for (float s : {1.3333f, 2.0f}) {
        const int64_t maxTop = static_cast<int64_t>(doc.height * s) - H;
        for (int64_t top : {int64_t(0), int64_t(517), maxTop / 2 + 3, maxTop}) {
            const float dx = 31.0f;
            // 1 回で描く
            std::vector<uint32_t> full(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
            view::renderRows(r, index, s, dx, top, full.data(), W, H, W);
            // タイル: 文書のデバイス座標で T 行ごとの帯を描いて貼る
            std::vector<uint32_t> tiled(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
            std::vector<uint32_t> tile(static_cast<size_t>(W) * T);
            for (int64_t n = top / T; n * T < top + H; ++n) {
                std::fill(tile.begin(), tile.end(), 0xFFFFFFFFu);
                view::renderRows(r, index, s, dx, n * T, tile.data(), W, T, W);
                for (int y = 0; y < T; ++y) {
                    const int64_t row = n * T + y - top;
                    if (row < 0 || row >= H) continue;
                    std::copy_n(tile.begin() + static_cast<ptrdiff_t>(y) * W, W,
                                tiled.begin() + static_cast<ptrdiff_t>(row) * W);
                }
            }
            // 間引き無し: 全ブロックの全要素を同じ変換で描く
            std::vector<uint32_t> all(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
            for (const page::BlockResult& b : doc.blocks) {
                Matrix m = Matrix::scaling(s, s);
                m.dx = dx;
                std::vector<uint32_t> every(b.dl.items.size());
                for (uint32_t k = 0; k < every.size(); ++k) every[k] = k;
                r.render(b.dl, every.data(), every.size(), all.data(), W, H, W, m,
                         static_cast<int>(top - std::llround(b.top * s)));
            }
            size_t diffTile = 0, diffAll = 0;
            for (size_t i = 0; i < full.size(); ++i) {
                diffTile += full[i] != tiled[i];
                diffAll += full[i] != all[i];
            }
            if (diffTile) {
                int x0 = W, y0 = H, x1 = -1, y1 = -1;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x)
                        if (full[size_t(y) * W + x] != tiled[size_t(y) * W + x]) {
                            x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
                        }
                MESSAGE("s=" << s << " top=" << top << " diff box " << x0 << "," << y0 << " - " << x1 << "," << y1
                        << " tile rows " << ((top + y0) % T) << ".." << ((top + y1) % T));
            }
            CHECK(diffTile == 0);
            CHECK(diffAll == 0);
            CHECK(inkOf(full, W, H).w > 0.0f);
        }
    }
}
