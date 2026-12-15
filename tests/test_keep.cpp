/**
 * test_keep.cpp — 見出しの keepWithNext が、次に来る図・式・表・見出しにも効くこと
 *
 * 埋め草の量を変えて見出しをページのあらゆる位置に置き、見出しと次のブロックが同じページの
 * 同じ段に載ることを確かめる（1 段・2 段（最終ページの段揃え = 試行モードの組み直し）・縦組み）。
 */

#include <doctest/doctest.h>

#include <cmath>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "typeset/block/block.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/image/image.hpp"
#include "typeset/obj/object.hpp"
#include "typeset/page/flow_layouter.hpp"

using namespace typeset;

namespace {

constexpr Pt kFill = 10.0f;    // 埋め草
constexpr Pt kH1 = 14.0f;      // 見出し 1
constexpr Pt kH2 = 12.0f;      // 見出し 2
constexpr Pt kCell = 9.0f;     // 表のセル

struct Fixture {
    font::FontSet fonts;
    std::shared_ptr<glyphware::Face> jp;
    Fixture() { jp = fonts.loadFile("data/NotoSerifJP-Regular.otf", "serif-ja"); }
    bool ok() const { return static_cast<bool>(jp); }
    TextStyle style(Pt size) const {
        TextStyle s;
        s.font.family = {"serif-ja"};
        s.size = size;
        return s;
    }
};

enum class Next { Image, Object, Table };

/// ページ上の位置（ページ番号は 0 始まり）
struct Where {
    int page = -1;
    Point pos;
};

std::optional<Where> findGlyphs(const std::vector<page::Page>& pages, Pt size) {
    for (size_t i = 0; i < pages.size(); ++i) {
        for (const dl::Item& item : pages[i].dl.items) {
            const auto* run = std::get_if<dl::GlyphRun>(&item);
            if (run && !run->glyphs.empty() && std::abs(run->size - size) < 0.01f) {
                return Where{static_cast<int>(i), run->glyphs.front().pos};
            }
        }
    }
    return std::nullopt;
}

std::optional<Where> findNext(const std::vector<page::Page>& pages, Next kind) {
    if (kind == Next::Table) return findGlyphs(pages, kCell);
    for (size_t i = 0; i < pages.size(); ++i) {
        for (const dl::Item& item : pages[i].dl.items) {
            if (kind == Next::Image) {
                if (const auto* im = std::get_if<dl::ImageItem>(&item)) {
                    return Where{static_cast<int>(i), Point{im->xform.dx, im->xform.dy}};
                }
            } else if (const auto* g = std::get_if<dl::Group>(&item)) {
                return Where{static_cast<int>(i), Point{g->xform.dx, g->xform.dy}};
            }
        }
    }
    return std::nullopt;
}

/// 段の番号（横組みは左右、縦組みは上下に並ぶ）
int columnOf(const page::PageMaster& m, const Point& p) {
    const std::vector<Rect> cols = m.columnRects(m.bodyRect(1), m.columns, m.columnGap);
    for (size_t i = 0; i < cols.size(); ++i) {
        const Rect& c = cols[i];
        if (m.writingMode == WritingMode::HorizontalTb ? (p.x >= c.x - 1 && p.x <= c.right() + 1)
                                                       : (p.y >= c.y - 1 && p.y <= c.bottom() + 1)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<page::Page> layoutCase(Fixture& fx, const page::PageSequence& seq, int fill,
                                   bool twoHeadings, Next kind, obj::ObjectRegistry& reg) {
    block::Flow flow;
    for (int i = 0; i < fill; ++i) {
        inl::Paragraph p = inl::Paragraph::plain(u"埋め草の段落。", fx.style(kFill));
        p.style.firstLineIndent = 0.0f;
        flow.addParagraph(p);
    }
    flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(kH1)), 1);
    if (twoHeadings) flow.addHeading(inl::Paragraph::plain(u"小見出し", fx.style(kH2)), 2);

    switch (kind) {
    case Next::Image: {
        block::ImageBlock img;
        std::vector<uint8_t> px(60 * 60 * 4, 200);
        img.image = image::fromRgba(60, 60, px.data());
        img.size = Size{60, 60};
        img.block.keepTogether = true;
        flow.addImage(img);
        break;
    }
    case Next::Object: {
        block::BlockStyle st;
        st.keepTogether = true;
        flow.addObject("box", u"x", fx.style(kFill), {}, false, st);
        break;
    }
    case Next::Table: {
        block::TableBlock t;
        for (int r = 0; r < 4; ++r) {
            block::TableRow row;
            for (int c = 0; c < 2; ++c) {
                block::TableCell cell;
                cell.paras.push_back(inl::Paragraph::plain(u"セル", fx.style(kCell)));
                row.cells.push_back(cell);
            }
            row.header = (r == 0);
            t.rows.push_back(row);
        }
        flow.addTable(t);
        break;
    }
    }
    flow.addParagraph(inl::Paragraph::plain(u"後の段落。", fx.style(kFill)));

    page::FlowLayoutOptions opts;
    opts.objects = &reg;
    page::FlowLayouter layouter(fx.fonts);
    return layouter.layout(flow, seq, opts);
}

void registerBox(obj::ObjectRegistry& reg) {
    reg.add("box", [](const obj::ObjectRequest&) {
        Path p;
        p.addRect(Rect{0, 0, 60, 50});
        dl::PathItem item;
        item.path = p;
        item.fill = Color::rgb(0, 0, 0);
        return obj::makeResult(Size{60, 50}, 40.0f, {item});
    });
}

/// 埋め草の量を掃いて、見出しと次のブロックが同じページの同じ段にあることを確かめる
void sweep(Fixture& fx, const page::PageSequence& seq, bool twoHeadings, Next kind) {
    obj::ObjectRegistry reg;
    registerBox(reg);
    for (int fill = 0; fill < 40; ++fill) {
        CAPTURE(fill);
        const auto pages = layoutCase(fx, seq, fill, twoHeadings, kind, reg);
        const auto h1 = findGlyphs(pages, kH1);
        const auto nx = findNext(pages, kind);
        REQUIRE(h1.has_value());
        REQUIRE(nx.has_value());
        CHECK(h1->page == nx->page);
        CHECK(columnOf(seq.master, h1->pos) == columnOf(seq.master, nx->pos));
        if (seq.master.writingMode == WritingMode::HorizontalTb) CHECK(h1->pos.y < nx->pos.y);
        if (twoHeadings) {
            const auto h2 = findGlyphs(pages, kH2);
            REQUIRE(h2.has_value());
            CHECK(h2->page == nx->page);
            CHECK(columnOf(seq.master, h2->pos) == columnOf(seq.master, nx->pos));
        }
    }
}

page::PageSequence horizontal(int columns) {
    page::PageSequence seq;
    seq.master.size = Size{columns > 1 ? 340.0f : 220.0f, 220};
    seq.master.margin = page::Margins{20, 20, 20, 20};
    seq.master.writingMode = WritingMode::HorizontalTb;
    seq.master.columns = columns;
    seq.master.columnGap = 20;
    return seq;
}

} // namespace

TEST_CASE("keepWithNext: heading stays with the following image / object / table (one column)") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const page::PageSequence seq = horizontal(1);
    for (Next kind : {Next::Image, Next::Object, Next::Table}) {
        CAPTURE(static_cast<int>(kind));
        sweep(fx, seq, false, kind);
    }
}

TEST_CASE("keepWithNext: consecutive headings stay with the following block") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const page::PageSequence seq = horizontal(1);
    for (Next kind : {Next::Image, Next::Object, Next::Table}) {
        CAPTURE(static_cast<int>(kind));
        sweep(fx, seq, true, kind);
    }
}

TEST_CASE("keepWithNext: two columns with last-page balancing (trial relayout)") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const page::PageSequence seq = horizontal(2);
    for (Next kind : {Next::Image, Next::Object, Next::Table}) {
        for (bool two : {false, true}) {
            CAPTURE(static_cast<int>(kind));
            CAPTURE(two);
            sweep(fx, seq, two, kind);
        }
    }
}

TEST_CASE("keepWithNext: vertical writing, heading stays with the following image") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    page::PageSequence seq;
    seq.master.size = Size{220, 220};
    seq.master.margin = page::Margins{20, 20, 20, 20};
    seq.master.writingMode = WritingMode::VerticalRl;
    for (bool two : {false, true}) {
        CAPTURE(two);
        sweep(fx, seq, two, Next::Image);
        sweep(fx, seq, two, Next::Object);
    }
}

TEST_CASE("keepWithNext: carrying a heading keeps figure numbers consecutive") {
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    const page::PageSequence seq = horizontal(1);
    constexpr Pt kCaption = 8.0f;
    for (int fill = 0; fill < 30; ++fill) {
        CAPTURE(fill);
        block::Flow flow;
        for (int f = 0; f < 3; ++f) {
            for (int i = 0; i < fill; ++i) {
                flow.addParagraph(inl::Paragraph::plain(u"埋め草の段落。", fx.style(kFill)));
            }
            flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(kH1)), 1);
            block::ImageBlock img;
            std::vector<uint8_t> px(60 * 60 * 4, 200);
            img.image = image::fromRgba(60, 60, px.data());
            img.size = Size{60, 60};
            img.caption = inl::Paragraph::plain(u"{fig}", fx.style(kCaption));
            flow.addImage(img);
        }
        page::FlowLayouter layouter(fx.fonts);
        const auto pages = layouter.layout(flow, seq);
        // キャプションは「図 1」「図 2」「図 3」: 最後のグリフ（番号）がすべて異なる
        std::vector<uint32_t> last;
        for (const page::Page& pg : pages) {
            for (const dl::Item& item : pg.dl.items) {
                const auto* run = std::get_if<dl::GlyphRun>(&item);
                if (run && !run->glyphs.empty() && std::abs(run->size - kCaption) < 0.01f) {
                    last.push_back(run->glyphs.back().gid);
                }
            }
        }
        REQUIRE(last.size() == 3);
        CHECK(last[0] != last[1]);
        CHECK(last[1] != last[2]);
        CHECK(last[0] != last[2]);
    }
}

TEST_CASE("keepWithNext: heading + figure taller than the region does not create blank pages") {
    // 段いっぱいに縮めた図＋キャプションは見出しと一緒には入らない。巻き戻しで見出しの PDF しおりが
    // 残ると pageEmpty() が偽のままになり、見出しを送るたびに白紙のページが増えていた
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    constexpr Pt kCaption = 8.0f;
    for (WritingMode wm : {WritingMode::HorizontalTb, WritingMode::VerticalRl}) {
        page::PageSequence seq;
        seq.master.size = Size{220, 220};
        seq.master.margin = page::Margins{20, 20, 20, 20};
        seq.master.writingMode = wm;
        for (int fill = 0; fill < 12; ++fill) {
            CAPTURE(static_cast<int>(wm));
            CAPTURE(fill);
            block::Flow flow;
            for (int i = 0; i < fill; ++i) {
                flow.addParagraph(inl::Paragraph::plain(u"埋め草の段落。", fx.style(kFill)));
            }
            flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(kH1)), 1);
            block::ImageBlock img;
            std::vector<uint8_t> px(40 * 40 * 4, 200);
            img.image = image::fromRgba(40, 40, px.data());
            img.size = Size{400, 400};   // 段に合わせて縮む（段いっぱい）
            img.caption = inl::Paragraph::plain(u"{fig}", fx.style(kCaption));
            flow.addImage(img);
            flow.addParagraph(inl::Paragraph::plain(u"後の段落。", fx.style(kFill)));

            page::FlowLayouter layouter(fx.fonts);
            const auto pages = layouter.layout(flow, seq);
            CHECK(pages.size() <= 5);   // 埋め草 2 ページ＋見出し＋図＋後の段落。直す前は 1000 ページを超えた
            int bookmarks = 0;
            for (const page::Page& pg : pages) {
                bool content = false;
                for (const dl::Item& item : pg.dl.items) {
                    if (std::holds_alternative<dl::Bookmark>(item)) ++bookmarks;
                    const auto* run = std::get_if<dl::GlyphRun>(&item);
                    if ((run && !run->glyphs.empty()) || std::holds_alternative<dl::ImageItem>(item)) {
                        content = true;
                    }
                }
                CHECK(content);   // 白紙のページが無い
            }
            CHECK(bookmarks == 1);   // 巻き戻した見出しのしおりが残らない
        }
    }
}

TEST_CASE("image: a figure larger than the region shrinks to fit with its caption and heading") {
    // 段に合わせて縮めるとき、キャプションと保留中の見出しの分も除く。見出しだけのページを作らず、
    // キャプションが段からはみ出さない
    Fixture fx;
    if (!fx.ok()) { MESSAGE("fonts not found; skipping"); return; }
    constexpr Pt kCaption = 8.0f;
    for (WritingMode wm : {WritingMode::HorizontalTb, WritingMode::VerticalRl}) {
        page::PageSequence seq;
        seq.master.size = Size{220, 220};
        seq.master.margin = page::Margins{20, 20, 20, 20};
        seq.master.writingMode = wm;
        const Rect body = seq.master.bodyRect(1);
        for (int fill = 0; fill < 12; ++fill) {
            CAPTURE(static_cast<int>(wm));
            CAPTURE(fill);
            block::Flow flow;
            for (int i = 0; i < fill; ++i) {
                flow.addParagraph(inl::Paragraph::plain(u"埋め草の段落。", fx.style(kFill)));
            }
            flow.addHeading(inl::Paragraph::plain(u"見出し", fx.style(kH1)), 1);
            block::ImageBlock img;
            std::vector<uint8_t> px(40 * 40 * 4, 200);
            img.image = image::fromRgba(40, 40, px.data());
            img.size = Size{400, 400};
            img.caption = inl::Paragraph::plain(u"図のキャプション", fx.style(kCaption));
            flow.addImage(img);

            page::FlowLayouter layouter(fx.fonts);
            const auto pages = layouter.layout(flow, seq);
            const auto h1 = findGlyphs(pages, kH1);
            const auto cap = findGlyphs(pages, kCaption);
            const auto im = findNext(pages, Next::Image);
            REQUIRE(h1.has_value());
            REQUIRE(cap.has_value());
            REQUIRE(im.has_value());
            CHECK(h1->page == im->page);
            CHECK(cap->page == im->page);
            // キャプションのグリフが版面の中
            for (const dl::Item& item : pages[cap->page].dl.items) {
                const auto* run = std::get_if<dl::GlyphRun>(&item);
                if (!run || std::abs(run->size - kCaption) > 0.01f) continue;
                for (const auto& g : run->glyphs) {
                    CHECK(g.pos.x >= body.x - kCaption);
                    CHECK(g.pos.x <= body.right() + kCaption);
                    CHECK(g.pos.y >= body.y - kCaption);
                    CHECK(g.pos.y <= body.bottom() + kCaption);
                }
            }
        }
    }
}
