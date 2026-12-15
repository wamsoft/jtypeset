// 幅を変えての組み直し（ビューワーの段 5）: シェイピングのキャッシュと、範囲だけの組み直し
#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "typeset/block/block.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/image/image.hpp"
#include "typeset/page/flow_layouter.hpp"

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

/// 採番（見出し・図・脚注・{ref:}）と目次・リスト・表・色違いの run を含む Flow
block::Flow sampleFlow(const Fixture& fx) {
    block::Flow flow;
    block::TocBlock toc;
    toc.style = fx.style();
    flow.addToc(toc);
    std::u16string body;
    for (int i = 0; i < 6; ++i) body += u"幅を変えて組み直すときは、行長に依存しないシェイピングを使い回す。Reflow keeps shaping. ";
    std::vector<uint8_t> px(16 * 16 * 4, 128);
    const auto image = image::fromRgba(16, 16, px.data());
    for (int sec = 1; sec <= 4; ++sec) {
        block::BlockStyle hs;
        hs.keepWithNext = true;
        hs.spaceBefore = 12.0f;
        hs.spaceAfter = 6.0f;
        hs.label = "sec" + std::to_string(sec);
        flow.addHeading(inl::Paragraph::plain(u"節の見出し", fx.style(14.0f)), 1, hs, true);
        flow.addParagraph(inl::Paragraph::plain(u"次の節は{ref:sec" + std::u16string(1, static_cast<char16_t>(u'1' + sec % 4)) +
                                                    u"}、図は{ref:fig" + std::u16string(1, static_cast<char16_t>(u'0' + sec)) + u"}。",
                                                fx.style()));
        for (int k = 0; k < 3; ++k) {
            inl::Paragraph p = inl::Paragraph::plain(body, fx.style());
            inl::InlineRun red{u"色の違う run（形は同じ）", fx.style()};
            red.style.fill = Color{200, 0, 0, 255};
            p.runs.push_back(red);
            p.addFootnote(inl::Paragraph::plain(u"注の本文。", fx.style(8.0f)), inl::superscriptStyle(fx.style()));
            p.runs.push_back(inl::InlineRun{u"続き。", fx.style()});
            flow.addParagraph(p);
        }
        block::ListBlock list;
        for (int k = 0; k < 3; ++k) list.items.push_back(inl::Paragraph::plain(u"項目。" + body.substr(0, 50), fx.style()));
        flow.addList(list);
        block::ImageBlock img;
        img.image = image;
        img.size = Size{80, 40};
        img.caption = inl::Paragraph::plain(u"{fig} 図の説明", fx.style(9.0f));
        img.block.label = "fig" + std::to_string(sec);
        flow.addImage(img);
        block::TableBlock t;
        for (int r = 0; r < 2; ++r) {
            block::TableRow row;
            for (int c = 0; c < 3; ++c) {
                block::TableCell cell;
                cell.paras.push_back(inl::Paragraph::plain(body.substr(static_cast<size_t>(c) * 7, 20), fx.style()));
                row.cells.push_back(cell);
            }
            t.rows.push_back(row);
        }
        flow.addTable(t);
    }
    return flow;
}

page::PageMaster master(Pt width) {
    page::PageMaster m;
    m.size = Size{width, 600};
    m.margin = page::Margins{30, 40, 25, 25};
    m.writingMode = WritingMode::HorizontalTb;
    return m;
}

/// 2 つのブロックの表示リストと段落が同じか（グリフの gid・位置、要素の数、段落のテキストと行の範囲）
void checkSameBlock(const page::BlockResult& a, const page::BlockResult& b) {
    CHECK(a.kind == b.kind);
    CHECK(a.blockIndex == b.blockIndex);
    CHECK(a.height == doctest::Approx(b.height));
    REQUIRE(a.dl.items.size() == b.dl.items.size());
    for (size_t i = 0; i < a.dl.items.size(); ++i) {
        REQUIRE(a.dl.items[i].index() == b.dl.items[i].index());
        const auto* ga = std::get_if<dl::GlyphRun>(&a.dl.items[i]);
        const auto* gb = std::get_if<dl::GlyphRun>(&b.dl.items[i]);
        if (!ga) continue;
        REQUIRE(ga->glyphs.size() == gb->glyphs.size());
        for (size_t k = 0; k < ga->glyphs.size(); ++k) {
            CHECK(ga->glyphs[k].gid == gb->glyphs[k].gid);
            CHECK(ga->glyphs[k].pos.x == doctest::Approx(gb->glyphs[k].pos.x));
            CHECK(ga->glyphs[k].pos.y == doctest::Approx(gb->glyphs[k].pos.y));
        }
    }
    REQUIRE(a.paragraphs.size() == b.paragraphs.size());
    for (size_t i = 0; i < a.paragraphs.size(); ++i) {
        CHECK(*a.paragraphs[i].frag.text == *b.paragraphs[i].frag.text);
        CHECK(a.paragraphs[i].frag.lines.size() == b.paragraphs[i].frag.lines.size());
    }
    REQUIRE(a.anchors.size() == b.anchors.size());
    for (size_t i = 0; i < a.anchors.size(); ++i) {
        CHECK(a.anchors[i].name == b.anchors[i].name);
        CHECK(a.anchors[i].pos == doctest::Approx(b.anchors[i].pos));
    }
}

void checkSameDocument(const page::ContinuousDocument& a, const page::ContinuousDocument& b) {
    CHECK(a.height == doctest::Approx(b.height));
    REQUIRE(a.blocks.size() == b.blocks.size());
    for (size_t i = 0; i < a.blocks.size(); ++i) {
        CHECK(a.blocks[i].top == doctest::Approx(b.blocks[i].top));
        checkSameBlock(a.blocks[i], b.blocks[i]);
    }
}

} // namespace

TEST_CASE("組み直し: シェイピングのキャッシュあり・なしで組んだ結果が同じで、幅を変えるとキャッシュが当たる") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter plain(fx.fonts);
    page::FlowLayouter cached(fx.fonts);
    auto cache = std::make_shared<inl::ShapeCache>();
    cached.setShapeCache(cache);

    for (Pt w : {420.0f, 330.0f, 500.0f}) {
        const page::ContinuousDocument a = plain.layoutContinuous(flow, master(w));
        const size_t missesBefore = cache->misses();
        const page::ContinuousDocument b = cached.layoutContinuous(flow, master(w));
        checkSameDocument(a, b);
        if (w != 420.0f) {
            // 2 つ目の幅からは、注記の無い段落のシェイピングを全部使い回す（新しく作るのは行長で変わる物だけ）
            CHECK(cache->misses() - missesBefore == 0);
        }
    }
    CHECK(cache->hits() > 0);
    CHECK(cache->entries() > 0);
    CHECK(cache->bytes() > 0);
    // ページモードでも同じ
    page::PageSequence seq;
    seq.master = master(420.0f);
    const std::vector<page::Page> pa = plain.layout(flow, seq);
    const std::vector<page::Page> pb = cached.layout(flow, seq);
    REQUIRE(pa.size() == pb.size());
    for (size_t i = 0; i < pa.size(); ++i) CHECK(pa[i].dl.items.size() == pb[i].dl.items.size());
}

TEST_CASE("組み直し: 範囲だけを前の結果の再開点から組むと、全文を組んだときの同じブロックと一致する") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    layouter.setShapeCache(std::make_shared<inl::ShapeCache>());
    const page::ContinuousDocument wide = layouter.layoutContinuous(flow, master(460.0f));
    const page::ContinuousDocument narrow = layouter.layoutContinuous(flow, master(320.0f));
    for (const page::BlockResult& b : wide.blocks)
        if (b.kind == page::BlockResult::Kind::Block) CHECK(static_cast<bool>(b.resume));

    // 範囲の始まりは採番の途中（見出し・図・脚注の番号が進んだ所）
    const size_t n = flow.blocks.size();
    for (auto [first, end] : {std::pair<size_t, size_t>{0, 5}, {9, 14}, {17, 23}, {n - 6, n}}) {
        page::ContinuousOptions co;
        co.firstBlock = first;
        co.endBlock = end;
        co.resumeFrom = &wide;
        const page::ContinuousDocument part = layouter.layoutContinuous(flow, master(320.0f), {}, co);
        REQUIRE(part.blocks.size() == end - first);
        for (size_t i = 0; i < part.blocks.size(); ++i) {
            const page::BlockResult& p = part.blocks[i];
            // 全文の結果の同じ Flow のブロック
            const page::BlockResult* full = nullptr;
            for (const page::BlockResult& b : narrow.blocks)
                if (b.kind == page::BlockResult::Kind::Block && b.blockIndex == p.blockIndex) full = &b;
            REQUIRE(full);
            CHECK(p.blockIndex == first + i);
            checkSameBlock(p, *full);
        }
    }

    // 再開点が無い（resumeFrom なし）ときは先頭から組んで範囲の分だけ返す（結果は同じ）
    page::ContinuousOptions co;
    co.firstBlock = 9;
    co.endBlock = 12;
    const page::ContinuousDocument part = layouter.layoutContinuous(flow, master(320.0f), {}, co);
    REQUIRE(part.blocks.size() == 3);
    for (const page::BlockResult& p : part.blocks)
        for (const page::BlockResult& b : narrow.blocks)
            if (b.kind == page::BlockResult::Kind::Block && b.blockIndex == p.blockIndex) checkSameBlock(p, b);
}
