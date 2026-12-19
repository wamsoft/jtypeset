// 縦組み（右から左）の連続モードのテスト: ブロックの局所座標、列のタイル描画、文書の中のテキスト（点 → 文字・選択・
// アンカー・組み直しの前後の位置）
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "typeset/backend/raster.hpp"
#include "typeset/block/block.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/view/document_text.hpp"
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

const std::u16string kBody = u"縦に組んだ文書を横へ送って読む。「括弧」や（丸括弧）、ルビも入れて、行をまたいで長く続ける。";

/// 見出し（アンカー付き）・ルビのある段落・罫線の Flow（ブロックがいくつも画面をまたぐ長さ）
block::Flow sampleFlow(const Fixture& fx) {
    block::Flow flow;
    for (int sec = 1; sec <= 4; ++sec) {
        block::BlockStyle hs;
        hs.keepWithNext = true;
        hs.spaceBefore = 12.0f;
        hs.spaceAfter = 6.0f;
        hs.anchors = {"sec" + std::to_string(sec)};
        flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(14.0f)), 1, hs, false);
        for (int k = 0; k < 4; ++k) {
            std::u16string body;
            for (int i = 0; i < 4; ++i) body += kBody;
            inl::Paragraph p = inl::Paragraph::plain(body, fx.style());
            p.annotations.push_back(inl::Annotation::ruby(0, 2, u"たて"));
            flow.addParagraph(p);
        }
        flow.addRule(1.0f);
    }
    return flow;
}

page::PageMaster verticalMaster(Pt height = 400.0f) {
    page::PageMaster m;
    m.size = Size{600, height};
    m.margin = page::Margins{30, 40, 25, 35};   // 上・下・内（右）・外（左）
    m.writingMode = WritingMode::VerticalRl;
    return m;
}

/// 段落の文字 ch の箱の中（文書座標。縦組みは箱の上寄り）
Point charPoint(const page::ContinuousDocument& doc, size_t bi, size_t pi, size_t ch) {
    const page::PlacedParagraph& pp = doc.blocks[bi].paragraphs[pi];
    for (size_t li = 0; li < pp.frag.lines.size(); ++li) {
        const Point lo = inl::lineOriginOf(pp.frag, pp.writingMode, pp.origin, li);
        for (const inl::CharBox& b : inl::charBoxes(pp.frag, pp.writingMode, li)) {
            if (b.charIndex != ch) continue;
            const Rect r = b.rect(pp.writingMode, lo);
            return Point{static_cast<Pt>(r.x + r.w * 0.5f - doc.blocks[bi].top), r.y + r.h * 0.25f};
        }
    }
    FAIL("char not found");
    return {};
}

std::vector<std::pair<size_t, size_t>> bodyParagraphs(const page::ContinuousDocument& doc) {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t bi = 0; bi < doc.blocks.size(); ++bi)
        for (size_t i = 0; i < doc.blocks[bi].paragraphs.size(); ++i)
            if (doc.blocks[bi].paragraphs[i].role == page::PlacedParagraph::Role::Body) out.emplace_back(bi, i);
    return out;
}

} // namespace

TEST_CASE("縦組みの連続モード: ブロックは右から左へ隙間なく続き、局所座標 x ∈ [−height, 0] に収まる") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::FlowLayouter layouter(fx.fonts);
    const page::PageMaster master = verticalMaster();
    const page::ContinuousDocument doc = layouter.layoutContinuous(sampleFlow(fx), master);
    REQUIRE(doc.writingMode == WritingMode::VerticalRl);
    REQUIRE(doc.blocks.size() > 8);
    CHECK(doc.pageSize.h == master.size.h);
    CHECK(doc.pageSize.w == doctest::Approx(doc.height));
    CHECK(doc.blocks.front().top == doctest::Approx(master.margin.inner));   // 右の余白から
    const Rect body = master.bodyRect(1);
    for (size_t i = 0; i < doc.blocks.size(); ++i) {
        const page::BlockResult& b = doc.blocks[i];
        if (i + 1 < doc.blocks.size()) CHECK(doc.blocks[i + 1].top == doctest::Approx(b.top + b.height));
        CHECK(b.dl.page.w == doctest::Approx(b.height));
        CHECK(b.dl.page.h == master.size.h);
        for (const dl::Item& it : b.dl.items) {
            const auto* run = std::get_if<dl::GlyphRun>(&it);
            if (!run) continue;
            for (const dl::Glyph& g : run->glyphs) {
                // ペン位置は行の中心線の上（ルビは行の右に出るので少し余裕を見る）。縦は版面の中
                CHECK(g.pos.x <= 1.0f);
                CHECK(g.pos.x >= -b.height - 1.0f);
                CHECK(g.pos.y >= body.y - 1.0f);
                CHECK(g.pos.y <= body.bottom() + 1.0f);
            }
        }
    }
    // 行の長さは版面の高さ（行の始まりは版面の上端）
    for (const auto& [bi, pi] : bodyParagraphs(doc)) {
        const page::PlacedParagraph& pp = doc.blocks[bi].paragraphs[pi];
        CHECK(pp.writingMode == WritingMode::VerticalRl);
        for (const inl::LineBox& l : pp.frag.lines) CHECK(l.length <= body.h + 0.5f);
    }
    // 高さを変えると行が増えて文書が横に長くなる
    const page::ContinuousDocument narrow = layouter.layoutContinuous(sampleFlow(fx), verticalMaster(300.0f));
    CHECK(narrow.height > doc.height);
    // VerticalLr は横組みで組む
    page::PageMaster lr = master;
    lr.writingMode = WritingMode::VerticalLr;
    CHECK(layouter.layoutContinuous(sampleFlow(fx), lr).writingMode == WritingMode::HorizontalTb);
}

TEST_CASE("縦組みの連続モード: 索引は総当たりと同じ要素を返し、列のタイルに分けて描いても 1 回で描いたものと一致する") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(sampleFlow(fx), verticalMaster());
    const view::DocumentIndex index(doc, 64.0f);
    REQUIRE(!index.entries().empty());

    // 索引: 位置（右端からの距離）の範囲で引く
    std::vector<size_t> got;
    std::vector<uint32_t> items;
    for (double s0 = -50.0; s0 < doc.height + 50.0; s0 += 41.0) {
        const double s1 = s0 + 97.0;
        index.entriesIn(s0, s1, got);
        std::vector<size_t> expect;
        for (size_t i = 0; i < index.entries().size(); ++i) {
            const auto& e = index.entries()[i];
            if (e.inkBottom > s0 && e.inkTop < s1) expect.push_back(i);
        }
        CHECK(got == expect);
        for (size_t i : got) {
            const auto& e = index.entries()[i];
            // 局所座標の x の範囲 [top − s1, top − s0)
            const Pt lx0 = static_cast<Pt>(e.top - s1), lx1 = static_cast<Pt>(e.top - s0);
            e.items.query(lx0, lx1, items);
            std::vector<uint32_t> brute;
            const auto& bs = e.items.itemBounds();
            for (uint32_t k = 0; k < bs.size(); ++k) {
                if ((bs[k].w > 0.0f || bs[k].h > 0.0f) && !(bs[k].right() < lx0 || bs[k].x >= lx1)) brute.push_back(k);
            }
            CHECK(items == brute);
        }
    }

    backend::RasterRenderer r;
    const int W = 700, H = 560, T = 170;   // タイルは 170 列（画面の途中で切れる）
    for (float s : {1.3333f, 2.0f}) {
        const int64_t minLeft = -static_cast<int64_t>(std::ceil(doc.height * s));
        for (int64_t left : {int64_t(-W), minLeft, minLeft / 2 - 7}) {
            const float dy = 13.0f;
            std::vector<uint32_t> full(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
            view::renderColumns(r, index, s, dy, left, full.data(), W, H, W);
            // タイル: 文書のデバイス座標で T 列ごとに描いて貼る
            std::vector<uint32_t> tiled(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
            std::vector<uint32_t> tile(static_cast<size_t>(T) * H);
            for (int64_t n = static_cast<int64_t>(std::floor(static_cast<double>(left) / T)); n * T < left + W; ++n) {
                std::fill(tile.begin(), tile.end(), 0xFFFFFFFFu);
                view::renderColumns(r, index, s, dy, n * T, tile.data(), T, H, T);
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < T; ++x) {
                        const int64_t col = n * T + x - left;
                        if (col < 0 || col >= W) continue;
                        tiled[static_cast<size_t>(y) * W + static_cast<size_t>(col)] = tile[static_cast<size_t>(y) * T + x];
                    }
            }
            size_t diff = 0, ink = 0;
            for (size_t i = 0; i < full.size(); ++i) {
                diff += full[i] != tiled[i];
                ink += full[i] != 0xFFFFFFFFu;
            }
            CHECK(diff == 0);
            CHECK(ink > 0);
        }
    }
}

TEST_CASE("縦組みの連続モード: 点から文字を引き、選択・アンカー・組み直しの前後の位置が右から左の向きで働く") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, verticalMaster());
    const auto paras = bodyParagraphs(doc);
    REQUIRE(paras.size() >= 8);

    const auto [b2, p2] = paras[2];
    for (size_t ch : {size_t{0}, size_t{7}, size_t{40}, size_t{90}}) {
        const Point pt = charPoint(doc, b2, p2, ch);
        CHECK(pt.x < 0.0f);
        CHECK(view::positionOf(doc, pt) == doctest::Approx(-pt.x));
        CHECK(view::blockAt(doc, view::positionOf(doc, pt)) == b2);
        const auto pos = view::hitText(doc, pt);
        REQUIRE(pos);
        CHECK(pos->block == b2);
        CHECK(pos->para == p2);
        CHECK(pos->ch == ch);
    }
    const auto a = view::hitText(doc, charPoint(doc, b2, p2, 7));
    const auto b = view::hitText(doc, charPoint(doc, b2, p2, 90));
    REQUIRE(a);
    REQUIRE(b);
    const std::u16string& text = *doc.blocks[b2].paragraphs[p2].frag.text;
    CHECK(view::selectedText(doc, *a, *b) == text.substr(7, 83));
    std::vector<Rect> rects;
    view::selectionRects(doc, *a, *b, 0.0, doc.height, rects);
    CHECK(rects.size() >= 2);   // 行ごと
    const page::BlockResult& blk = doc.blocks[b2];
    for (const Rect& r : rects) {
        // 文書座標で、ブロックの範囲（右端 −top、左端 −top−height）の中。縦長の矩形
        CHECK(r.right() <= -blk.top + 1.0);
        CHECK(r.x >= -blk.top - blk.height - 1.0);
        CHECK(r.h > r.w);
    }
    // 見える範囲（位置）の外のブロックは出さない
    view::selectionRects(doc, *a, *b, doc.height - 5.0, doc.height, rects);
    CHECK(rects.empty());
    // 段落の右（前）を指すと先頭、左（後）を指すと末尾
    const Point first = charPoint(doc, b2, p2, 0);
    // 右の行間を指す
    CHECK(view::hitText(doc, Point{first.x + 0.1f, first.y})->ch <= 1);

    // 文書内のアンカーの位置は見出しのブロックの中
    for (int sec = 1; sec <= 4; ++sec) {
        const auto pos = view::anchorPosition(doc, "sec" + std::to_string(sec));
        REQUIRE(pos);
        const size_t hb = view::blockAt(doc, *pos);
        CHECK(*pos >= doc.blocks[hb].top);
        CHECK(*pos <= doc.blocks[hb].top + doc.blocks[hb].height);
    }

    // 検索の当たりの選択矩形は文書座標（x は負）
    const auto hits = view::findText(doc, u"括弧");
    REQUIRE(!hits.empty());
    view::selectionRects(doc, hits.front().start, hits.front().end, 0.0, doc.height, rects);
    REQUIRE(!rects.empty());
    CHECK(rects.front().right() <= 0.5f);

    // 高さを変えて組み直した後、控えた行が表示の右端から同じ距離に来る
    const page::ContinuousDocument shorter = layouter.layoutContinuous(flow, verticalMaster(300.0f));
    int checked = 0;
    for (double frac : {0.1, 0.33, 0.5, 0.77}) {
        const double s = doc.height * frac;
        const view::ScrollAnchor anc = view::scrollAnchorAt(doc, s);
        REQUIRE(anc.valid);
        const auto s2 = view::resolveScrollAnchor(shorter, anc);
        REQUIRE(s2);
        if (anc.para == static_cast<size_t>(-1)) continue;
        size_t bi = shorter.blocks.size();
        for (size_t i = 0; i < shorter.blocks.size(); ++i)
            if (shorter.blocks[i].kind == anc.kind && shorter.blocks[i].blockIndex == anc.blockIndex) bi = i;
        REQUIRE(bi < shorter.blocks.size());
        const Point c = charPoint(shorter, bi, anc.para, anc.ch);
        // 行の中心線の位置（−x）が表示の始端から offset の所
        CHECK(std::abs(view::positionOf(shorter, c) - *s2 - anc.offset) < 3.0);
        const auto pos = view::hitText(shorter, c);
        REQUIRE(pos);
        CHECK(pos->ch == anc.ch);
        const auto back = view::resolveScrollAnchor(doc, anc);
        REQUIRE(back);
        CHECK(*back == doctest::Approx(s));
        ++checked;
    }
    CHECK(checked >= 3);
}
