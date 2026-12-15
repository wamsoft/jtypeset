// 連続モード（FlowLayouter::layoutContinuous）と段落の置き場所の記録（Page::paragraphs）のテスト
#include <doctest/doctest.h>

#include <algorithm>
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

std::shared_ptr<dl::Image> solidImage(int w, int h) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4, 200);
    return image::fromRgba(w, h, px.data());
}

struct GlyphAt {
    uint32_t gid;
    double x, y;
};

/// dl のグリフを (gid, 位置) の列に（Group の中も平行移動を足して見る）
void collectGlyphs(const dl::DisplayList& list, double dy, std::vector<GlyphAt>& out) {
    for (const dl::Item& item : list.items) {
        if (const auto* run = std::get_if<dl::GlyphRun>(&item)) {
            for (const dl::Glyph& g : run->glyphs) out.push_back(GlyphAt{g.gid, g.pos.x, g.pos.y + dy});
        }
    }
}

/// 見出し・段落（前方参照・脚注付き）・リスト・図・罫線の Flow
block::Flow sampleFlow(const Fixture& fx, bool withToc, bool withBreak) {
    block::Flow flow;
    if (withToc) {
        block::TocBlock toc;
        toc.style = fx.style(10.0f);
        flow.addToc(toc);
    }
    std::u16string body;
    for (int i = 0; i < 12; ++i) body += u"連続モードでは文書を一本の長い帯として組み、ブロックごとに切って返す。";
    for (int sec = 1; sec <= 3; ++sec) {
        block::BlockStyle hs;
        hs.keepWithNext = true;
        hs.spaceBefore = 12.0f;
        hs.spaceAfter = 6.0f;
        hs.label = "sec" + std::to_string(sec);
        flow.addHeading(inl::Paragraph::plain(u"節の見出し", fx.style(14.0f)), 1, hs, true);
        if (sec == 1) {
            // 前方参照（3 節と図 1）
            flow.addParagraph(inl::Paragraph::plain(u"前方参照は{ref:sec3}節と図{ref:fig}。", fx.style()));
        }
        for (int k = 0; k < 3; ++k) {
            inl::Paragraph p = inl::Paragraph::plain(body, fx.style());
            p.addFootnote(inl::Paragraph::plain(u"注の本文。", fx.style(8.0f)), inl::superscriptStyle(fx.style()));
            p.runs.push_back(inl::InlineRun{u"続き。", fx.style()});
            block::BlockStyle ps;
            ps.spaceAfter = 4.0f;
            flow.addParagraph(p, ps);
        }
        if (sec == 2) {
            block::ListBlock list;
            for (int k = 0; k < 4; ++k) list.items.push_back(inl::Paragraph::plain(u"項目の文。" + body.substr(0, 40), fx.style()));
            flow.addList(list);
            block::ImageBlock img;
            img.image = solidImage(50, 30);
            img.size = Size{100, 60};
            img.caption = inl::Paragraph::plain(u"{fig} 図の説明", fx.style(9.0f));
            img.block.label = "fig";
            flow.addImage(img);
            flow.addRule();
            if (withBreak) flow.addPageBreak();
        }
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

bool hasText(const std::vector<page::PlacedParagraph>& ps, const std::u16string& s) {
    for (const page::PlacedParagraph& p : ps)
        if (p.frag.text && p.frag.text->find(s) != std::u16string::npos) return true;
    return false;
}

} // namespace

TEST_CASE("連続モード: ブロックは隙間なく続き、局所座標に収まる") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const block::Flow flow = sampleFlow(fx, true, true);
    const page::PageMaster master = sampleMaster();
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, master);

    REQUIRE(!doc.blocks.empty());
    CHECK(doc.pageSize.w == doctest::Approx(master.size.w));
    // Flow のブロックが全部、順に並ぶ（注のブロックは最後）
    size_t next = 0;
    for (const page::BlockResult& b : doc.blocks) {
        if (b.kind == page::BlockResult::Kind::Block) CHECK(b.blockIndex == next++);
    }
    CHECK(next == flow.blocks.size());
    CHECK(doc.blocks.back().kind == page::BlockResult::Kind::Notes);

    double expect = master.margin.top;
    for (const page::BlockResult& b : doc.blocks) {
        CHECK(b.top == doctest::Approx(expect));
        expect += b.height;
        CHECK(b.height >= 0.0f);
        CHECK(b.dl.page.h == doctest::Approx(b.height));
        // グリフ（ベースライン上の点）はブロックの中。x はページ座標のまま（左右の余白の内側。行頭の括弧は
        // 二分アキを詰めるのでペン位置が半角ぶん外に出る）
        std::vector<GlyphAt> gs;
        collectGlyphs(b.dl, 0.0, gs);
        for (const GlyphAt& g : gs) {
            CHECK(g.y >= -0.01);
            CHECK(g.y <= b.height + 0.01);
            CHECK(g.x >= master.margin.inner - 5.01);
            CHECK(g.x <= master.size.w - master.margin.outer + 0.01);
        }
        for (const page::PlacedParagraph& p : b.paragraphs) {
            CHECK(p.item <= b.dl.items.size());
            CHECK(p.origin.y >= -0.01f);
            CHECK(p.origin.y <= b.height + 0.01f);
        }
    }
    CHECK(doc.height == doctest::Approx(expect + master.margin.bottom));

    // 改ページはアキ（breakSpace）になる: ページを分けない
    // 1 パスで前方参照が解ける（3 節、図 1）
    bool found = false;
    for (const page::BlockResult& b : doc.blocks) found = found || hasText(b.paragraphs, u"前方参照は3節と図1。");
    CHECK(found);

    // 目次: 番号付きの見出しが並び、ページ番号は書かない
    const page::BlockResult& toc = doc.blocks[0];
    CHECK(hasText(toc.paragraphs, u"1. 節の見出し"));
    CHECK(hasText(toc.paragraphs, u"3. 節の見出し"));
    for (const page::PlacedParagraph& p : toc.paragraphs) CHECK(*p.frag.text != u"1");

    // 文末注: 9 個の注が文書を通した番号で最後のブロックに
    const page::BlockResult& notes = doc.blocks.back();
    int noteCount = 0;
    for (const page::PlacedParagraph& p : notes.paragraphs) {
        if (p.role == page::PlacedParagraph::Role::Footnote) ++noteCount;
    }
    CHECK(noteCount == 9);
    CHECK(hasText(notes.paragraphs, u"9 注の本文。"));
}

TEST_CASE("連続モード: ブロックを top だけずらすと縦長 1 ページの組版とグリフが一致する") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    // 目次（ページ番号が入る）と改ページ（ページが分かれる）は除く。注は比べない
    const block::Flow flow = sampleFlow(fx, false, false);
    page::PageMaster master = sampleMaster();
    page::FlowLayouter layouter(fx.fonts);

    page::ContinuousOptions co;
    co.notes = page::NotePlacement::None;
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, master, {}, co);
    std::vector<GlyphAt> cont;
    for (const page::BlockResult& b : doc.blocks) collectGlyphs(b.dl, b.top, cont);

    page::PageSequence seq;
    seq.master = master;
    seq.master.size.h = 100000.0f;
    const std::vector<page::Page> pages = layouter.layout(flow, seq);
    REQUIRE(pages.size() == 1);
    std::vector<GlyphAt> tall;
    collectGlyphs(pages[0].dl, 0.0, tall);
    // ページの底の脚注を除く
    const double bodyBottom = seq.master.size.h - seq.master.margin.bottom;
    double contentBottom = 0.0;
    for (const page::PlacedParagraph& p : pages[0].paragraphs) {
        if (p.role == page::PlacedParagraph::Role::Body) contentBottom = std::max(contentBottom, double(p.origin.y));
    }
    tall.erase(std::remove_if(tall.begin(), tall.end(),
                              [&](const GlyphAt& g) { return g.y > contentBottom + 200.0 && g.y < bodyBottom + 1.0; }),
               tall.end());

    REQUIRE(cont.size() == tall.size());
    double maxDiff = 0.0;
    size_t mismatched = 0;
    for (size_t i = 0; i < cont.size(); ++i) {
        if (cont[i].gid != tall[i].gid) ++mismatched;
        maxDiff = std::max(maxDiff, std::abs(cont[i].x - tall[i].x));
        maxDiff = std::max(maxDiff, std::abs(cont[i].y - tall[i].y));
    }
    CHECK(mismatched == 0);
    CHECK(maxDiff < 0.02);
}

TEST_CASE("連続モード: 節末注は次の節の見出しの前に、置かない設定なら注のブロックを作らない") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const block::Flow flow = sampleFlow(fx, false, false);
    page::FlowLayouter layouter(fx.fonts);

    page::ContinuousOptions co;
    co.notes = page::NotePlacement::Section;
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, sampleMaster(), {}, co);
    std::vector<size_t> notesBefore;
    for (const page::BlockResult& b : doc.blocks) {
        if (b.kind == page::BlockResult::Kind::Notes) {
            notesBefore.push_back(b.blockIndex);
            int n = 0;
            for (const page::PlacedParagraph& p : b.paragraphs) n += p.role == page::PlacedParagraph::Role::Footnote;
            CHECK(n == 3);
        }
    }
    REQUIRE(notesBefore.size() == 3);
    CHECK(std::holds_alternative<block::HeadingBlock>(flow.blocks[notesBefore[0]]));
    CHECK(std::holds_alternative<block::HeadingBlock>(flow.blocks[notesBefore[1]]));
    CHECK(notesBefore[2] == flow.blocks.size());

    co.notes = page::NotePlacement::None;
    const page::ContinuousDocument none = layouter.layoutContinuous(flow, sampleMaster(), {}, co);
    for (const page::BlockResult& b : none.blocks) CHECK(b.kind == page::BlockResult::Kind::Block);
}

TEST_CASE("ページモード: 段落の置き場所の記録（巻き戻し・柱を含む）") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const block::Flow flow = sampleFlow(fx, true, true);
    page::PageSequence seq;
    seq.master = sampleMaster();
    seq.master.size.h = 300.0f;   // 小さいページで見出しの送り（keepWithNext の巻き戻し）を起こす
    seq.master.columns = 2;
    seq.master.columnGap = 12.0f;
    page::RunningText rt;
    rt.para = inl::Paragraph::plain(u"{page}", fx.style(8.0f));
    rt.para.style.align = Align::Center;
    rt.offset = 15.0f;
    seq.master.footer = rt;
    page::FlowLayouter layouter(fx.fonts);
    const std::vector<page::Page> pages = layouter.layout(flow, seq);
    REQUIRE(pages.size() > 3);

    for (const page::Page& pg : pages) {
        int running = 0;
        size_t prevItem = 0;
        std::vector<GlyphAt> all;
        collectGlyphs(pg.dl, 0.0, all);
        size_t recorded = 0;
        for (const page::PlacedParagraph& p : pg.paragraphs) {
            CHECK(p.item < pg.dl.items.size());
            CHECK(p.item >= prevItem);   // 描いた順
            prevItem = p.item;
            if (p.role == page::PlacedParagraph::Role::Running) ++running;
            for (const inl::LineBox& l : p.frag.lines) recorded += l.glyphs.size();
        }
        CHECK(running == 1);
        // 記録した段落のグリフ数 = ページのグリフ数（巻き戻した段落が残っていない・漏れがない）
        CHECK(recorded == all.size());
    }
}
