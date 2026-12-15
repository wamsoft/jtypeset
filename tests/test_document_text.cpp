// 連続モードの文書の中のテキストとのやりとり（view/document_text）のテスト: リンク・アンカー・選択とコピー・
// 検索・組み直しの前後の位置の保持
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "typeset/block/block.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/view/document_text.hpp"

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

const Color kLinkColor{10, 80, 200, 255};
const std::u16string kBody = u"文書の中のテキストを選んで写し、検索し、リンクをたどる。Search ABC と abc を探す。";

/// 見出し（アンカー付き）・リンクのある段落・脚注・表・長い段落の Flow
block::Flow sampleFlow(const Fixture& fx) {
    block::Flow flow;
    block::BlockStyle hs;
    hs.keepWithNext = true;
    hs.spaceBefore = 12.0f;
    hs.spaceAfter = 6.0f;
    hs.label = "intro";
    hs.anchors = {"hajime-ni"};
    flow.addHeading(inl::Paragraph::plain(u"はじめに", fx.style(14.0f)), 1, hs, false);

    // リンク: 外部（行をまたぐ長さ）と文書内
    {
        inl::Paragraph p = inl::Paragraph::plain(u"本文の途中に", fx.style());
        inl::InlineRun ext{u"行をまたいで長く続く外部へのリンクの文字列で、二行目にも掛かるようにしておく", fx.style()};
        ext.style.fill = kLinkColor;
        ext.link = "https://example.com/a";
        p.runs.push_back(ext);
        p.runs.push_back(inl::InlineRun{u"があり、さらに", fx.style()});
        inl::InlineRun in{u"第二節へのリンク", fx.style()};
        in.style.fill = kLinkColor;
        in.link = "#sec2";
        p.runs.push_back(in);
        p.runs.push_back(inl::InlineRun{u"もある。", fx.style()});
        p.addFootnote(inl::Paragraph::plain(u"注の本文。", fx.style(8.0f)), inl::superscriptStyle(fx.style()));
        p.runs.push_back(inl::InlineRun{u"終わり。", fx.style()});
        flow.addParagraph(p);
    }
    for (int k = 0; k < 2; ++k) {
        std::u16string body;
        for (int i = 0; i < 4; ++i) body += kBody;
        flow.addParagraph(inl::Paragraph::plain(body, fx.style()));
    }
    // 表（2 行 × 3 列）
    {
        block::TableBlock t;
        const char16_t* cells[2][3] = {{u"甲", u"乙", u"丙"}, {u"一", u"二", u"三"}};
        for (int r = 0; r < 2; ++r) {
            block::TableRow row;
            for (int c = 0; c < 3; ++c) {
                block::TableCell cell;
                cell.paras.push_back(inl::Paragraph::plain(cells[r][c], fx.style()));
                row.cells.push_back(cell);
            }
            t.rows.push_back(row);
        }
        flow.addTable(t);
    }
    block::BlockStyle h2 = hs;
    h2.label.clear();
    h2.anchors = {"sec2"};
    flow.addHeading(inl::Paragraph::plain(u"第二節", fx.style(14.0f)), 1, h2, false);
    for (int k = 0; k < 6; ++k) {
        std::u16string body;
        for (int i = 0; i < 5; ++i) body += kBody;
        flow.addParagraph(inl::Paragraph::plain(body, fx.style()));
    }
    return flow;
}

page::PageMaster sampleMaster(Pt width = 420.0f) {
    page::PageMaster m;
    m.size = Size{width, 600};
    m.margin = page::Margins{30, 40, 25, 25};
    m.writingMode = WritingMode::HorizontalTb;
    return m;
}

/// 段落の文字 ch の箱の中心（文書座標）
Point charCenter(const page::ContinuousDocument& doc, size_t bi, size_t pi, size_t ch) {
    const page::PlacedParagraph& pp = doc.blocks[bi].paragraphs[pi];
    for (size_t li = 0; li < pp.frag.lines.size(); ++li) {
        const Point lo = inl::lineOriginOf(pp.frag, pp.writingMode, pp.origin, li);
        for (const inl::CharBox& b : inl::charBoxes(pp.frag, pp.writingMode, li)) {
            if (b.charIndex != ch) continue;
            const Rect r = b.rect(pp.writingMode, lo);
            return Point{r.x + r.w * 0.25f, static_cast<Pt>(r.y + r.h * 0.5f + doc.blocks[bi].top)};
        }
    }
    FAIL("char not found");
    return {};
}

/// 本文の段落（Body）を文書の順に (block, para)
std::vector<std::pair<size_t, size_t>> bodyParagraphs(const page::ContinuousDocument& doc) {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t bi = 0; bi < doc.blocks.size(); ++bi)
        for (size_t i = 0; i < doc.blocks[bi].paragraphs.size(); ++i)
            if (doc.blocks[bi].paragraphs[i].role == page::PlacedParagraph::Role::Body) out.emplace_back(bi, i);
    return out;
}

const std::u16string& textOf(const page::ContinuousDocument& doc, size_t bi, size_t pi) {
    return *doc.blocks[bi].paragraphs[pi].frag.text;
}

} // namespace

TEST_CASE("文書のテキスト: リンクの矩形がリンクの文字のグリフを含み、文書内リンクと脚注がアンカーへ飛ぶ") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, sampleMaster());

    // リンクのある段落のブロック（1 番目）
    const size_t bi = 1;
    const std::vector<view::LinkHit> links = view::linksIn(doc, bi);
    REQUIRE(links.size() == 3);   // 外部・文書内・脚注の記号
    CHECK(links[0].href == "https://example.com/a");
    CHECK(links[0].rects.size() >= 2);   // 行をまたぐ
    CHECK(links[1].href == "#sec2");
    CHECK(links[2].href == "#fn:1");

    // リンクの色で描いたグリフのペン位置は、どれかのリンクの矩形（横は送り、縦は em box）に入る
    int linkGlyphs = 0;
    for (const dl::Item& item : doc.blocks[bi].dl.items) {
        const auto* run = std::get_if<dl::GlyphRun>(&item);
        if (!run || !run->fill || run->fill->color.toArgb() != kLinkColor.toArgb()) continue;
        for (const dl::Glyph& g : run->glyphs) {
            const Point p{g.pos.x + 0.5f, static_cast<Pt>(g.pos.y + doc.blocks[bi].top - 1.0f)};
            bool inside = false;
            for (size_t k = 0; k < 2; ++k)
                for (const Rect& r : links[k].rects)
                    if (p.x >= r.x && p.x <= r.right() && p.y >= r.y && p.y <= r.bottom()) inside = true;
            CHECK(inside);
            ++linkGlyphs;
            // 当たり判定もそのリンクを返す
            const auto hit = view::linkAt(doc, p);
            REQUIRE(hit);
            CHECK((hit->href == links[0].href || hit->href == links[1].href));
        }
    }
    CHECK(linkGlyphs >= 40);
    // リンクの外は当たらない
    CHECK_FALSE(view::linkAt(doc, Point{sampleMaster().margin.inner + 2.0f, static_cast<Pt>(doc.blocks[bi].top + 2.0f)}));

    // 文書内リンクの行き先: 見出しの label と anchors、"#" 付きでも引ける
    const auto intro = view::anchorPosition(doc, "intro");
    const auto hajime = view::anchorPosition(doc, "#hajime-ni");
    REQUIRE(intro);
    REQUIRE(hajime);
    CHECK(*intro == doctest::Approx(doc.blocks[0].top));
    CHECK(*hajime == doctest::Approx(*intro));
    const auto sec2 = view::anchorPosition(doc, links[1].href);
    REQUIRE(sec2);
    size_t h2 = 0;
    for (size_t i = 0; i < doc.blocks.size(); ++i)
        if (!doc.blocks[i].paragraphs.empty() && *doc.blocks[i].paragraphs[0].frag.text == u"第二節") h2 = i;
    REQUIRE(h2 > 0);
    CHECK(*sec2 >= doc.blocks[h2].top - 0.01);
    CHECK(*sec2 < doc.blocks[h2].top + doc.blocks[h2].height);
    CHECK_FALSE(view::anchorPosition(doc, "nothing"));
    // 見出しの通し番号（目次の項目のリンク先）
    const auto heading1 = view::anchorPosition(doc, "heading:1");
    REQUIRE(heading1);
    CHECK(*heading1 == doctest::Approx(*sec2));
    // 見出しの一覧（目次用）: 文書の順、"heading:N" の N が添字、ブロックは見出しのブロック
    REQUIRE(doc.headings.size() >= 2);
    CHECK(doc.headings[1].blockIndex == doc.blocks[h2].blockIndex);
    CHECK(doc.headings[1].title.find(u"第二節") != std::u16string::npos);
    for (size_t i = 0; i < doc.headings.size(); ++i) {
        const auto y = view::anchorPosition(doc, "heading:" + std::to_string(i));
        REQUIRE(y);
        CHECK(doc.blocks[view::blockAt(doc, *y)].blockIndex == doc.headings[i].blockIndex);
    }

    // 脚注: 記号 → 文末注（注のブロック）、注の番号 → 本文の記号のある行
    const auto fn = view::anchorPosition(doc, "fn:1");
    REQUIRE(fn);
    CHECK(doc.blocks[view::blockAt(doc, *fn)].kind == page::BlockResult::Kind::Notes);
    const std::vector<view::LinkHit> noteLinks = view::linksIn(doc, view::blockAt(doc, *fn));
    REQUIRE(noteLinks.size() == 1);
    CHECK(noteLinks[0].href == "#fnref:1");
    const auto ref = view::anchorPosition(doc, "fnref:1");
    REQUIRE(ref);
    CHECK(*ref >= links[2].rects[0].y - 12.0f);
    CHECK(*ref <= links[2].rects[0].bottom());
}

TEST_CASE("文書のテキスト: 点から文字を引き、選択範囲のコピーが段落の部分文字列になる（表は TSV）") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, sampleMaster());
    const auto paras = bodyParagraphs(doc);
    REQUIRE(paras.size() >= 10);

    // 1 つの段落の中: 文字の箱の左寄りを指すとその文字の前
    const auto [b2, p2] = paras[2];   // 長い段落（1 つ目）
    for (size_t ch : {size_t{0}, size_t{5}, size_t{37}, size_t{60}, size_t{100}}) {
        const auto pos = view::hitText(doc, charCenter(doc, b2, p2, ch));
        REQUIRE(pos);
        CHECK(pos->block == b2);
        CHECK(pos->para == p2);
        CHECK(pos->ch == ch);
    }
    const auto a = view::hitText(doc, charCenter(doc, b2, p2, 5));
    const auto b = view::hitText(doc, charCenter(doc, b2, p2, 100));
    REQUIRE(a);
    REQUIRE(b);
    CHECK(view::selectedText(doc, *a, *b) == textOf(doc, b2, p2).substr(5, 95));
    CHECK(view::selectedText(doc, *b, *a) == textOf(doc, b2, p2).substr(5, 95));   // 逆向きも同じ
    std::vector<Rect> rects;
    view::selectionRects(doc, *a, *b, 0.0, doc.height, rects);
    CHECK(rects.size() >= 2);   // 行ごと
    for (const Rect& r : rects) {
        CHECK(r.y >= doc.blocks[b2].top - 1.0);
        CHECK(r.bottom() <= doc.blocks[b2].top + doc.blocks[b2].height + 1.0);
    }
    // 見える範囲の外のブロックは出さない
    view::selectionRects(doc, *a, *b, doc.height - 10.0, doc.height, rects);
    CHECK(rects.empty());

    // 段落をまたぐ: 段落の境は改行
    const auto [b3, p3] = paras[3];
    const auto c = view::hitText(doc, charCenter(doc, b3, p3, 10));
    REQUIRE(c);
    CHECK(view::selectedText(doc, *a, *c) == textOf(doc, b2, p2).substr(5) + u"\n" + textOf(doc, b3, p3).substr(0, 10));

    // 表: 先頭のセルから最後のセルまで → TSV
    size_t tb = doc.blocks.size();
    for (size_t i = 0; i < doc.blocks.size(); ++i)
        if (!doc.blocks[i].paragraphs.empty() && doc.blocks[i].paragraphs[0].row == 0) tb = i;
    REQUIRE(tb < doc.blocks.size());
    const page::BlockResult& table = doc.blocks[tb];
    REQUIRE(table.paragraphs.size() == 6);
    CHECK(table.paragraphs[5].row == 1);
    CHECK(table.paragraphs[5].col == 2);
    const view::TextPos t0{tb, 0, 0}, t1{tb, 5, 1};
    CHECK(view::selectedText(doc, t0, t1) == u"甲\t乙\t丙\n一\t二\t三");
    // 点から: 表の左上のセルの文字 → 右下のセルの文字の後ろ
    const auto ta = view::hitText(doc, charCenter(doc, tb, 0, 0));
    REQUIRE(ta);
    CHECK(*ta == t0);

    // 段落の外の点（ページの左の余白・ブロックの間）は最も近い段落に丸める
    const auto left = view::hitText(doc, Point{2.0f, charCenter(doc, b2, p2, 0).y});
    REQUIRE(left);
    CHECK(left->block == b2);
    CHECK(left->ch == 0);
    const auto top = view::hitText(doc, Point{100.0f, 1.0f});
    REQUIRE(top);
    CHECK(top->block == 0);
    CHECK(top->ch == 0);
    const auto end = view::hitText(doc, Point{100.0f, static_cast<Pt>(doc.height - 1.0)});
    REQUIRE(end);
    CHECK(*end == view::documentEnd(doc));

    // 全選択: 全段落が改行（表はタブ）でつながる
    const std::u16string all = view::selectedText(doc, view::documentStart(doc), view::documentEnd(doc));
    CHECK(all.rfind(u"はじめに\n本文の途中に", 0) == 0);
    CHECK(all.find(u"甲\t乙\t丙\n一\t二\t三\n第二節\n") != std::u16string::npos);
}

TEST_CASE("文書のテキスト: 検索の当たりが文書の順に並び、大文字小文字を区別しない") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, sampleMaster());
    // kBody は 2 段落 × 4 回 ＋ 6 段落 × 5 回 = 38 回出る。"abc" は 1 回につき 2 か所（ABC と abc）
    const auto hits = view::findText(doc, u"abc");
    CHECK(hits.size() == 76);
    CHECK(view::findText(doc, u"ABC", false).size() == 38);
    CHECK(view::findText(doc, u"ＡＢＣ").empty());
    for (size_t i = 0; i < hits.size(); ++i) {
        const std::u16string t = view::selectedText(doc, hits[i].start, hits[i].end);
        CHECK((t == u"ABC" || t == u"abc"));
        if (i) CHECK(hits[i - 1].start < hits[i].start);
    }
    CHECK(view::findText(doc, u"第二節").size() == 2);   // 見出しとリンクの文字列
    std::vector<Rect> rects;
    view::selectionRects(doc, hits[0].start, hits[0].end, 0.0, doc.height, rects);
    CHECK(rects.size() == 1);
}

TEST_CASE("文書のテキスト: 幅を変えて組み直した後、控えた行が画面上の同じ位置に来る") {
    Fixture fx;
    if (!fx.ok()) return;
    const block::Flow flow = sampleFlow(fx);
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument wide = layouter.layoutContinuous(flow, sampleMaster(420.0f));
    const page::ContinuousDocument narrow = layouter.layoutContinuous(flow, sampleMaster(300.0f));
    REQUIRE(narrow.height > wide.height);

    int checked = 0;
    for (double frac : {0.05, 0.2, 0.37, 0.5, 0.71, 0.9}) {
        const double y = wide.height * frac;
        const view::ScrollAnchor a = view::scrollAnchorAt(wide, y);
        REQUIRE(a.valid);
        const auto y2 = view::resolveScrollAnchor(narrow, a);
        REQUIRE(y2);
        if (a.para == static_cast<size_t>(-1)) continue;
        // 組み直した文書で、控えた文字の行の中心が表示の上端から同じ距離にある
        size_t bi = narrow.blocks.size();
        for (size_t i = 0; i < narrow.blocks.size(); ++i)
            if (narrow.blocks[i].kind == a.kind && narrow.blocks[i].blockIndex == a.blockIndex) bi = i;
        REQUIRE(bi < narrow.blocks.size());
        const Point c = charCenter(narrow, bi, a.para, a.ch);
        CHECK(std::abs(c.y - *y2 - a.offset) < 1.0);
        // その位置の文字は控えた文字（行頭）
        const auto pos = view::hitText(narrow, c);
        REQUIRE(pos);
        CHECK(pos->ch == a.ch);
        // 同じ文書に戻すと元の位置
        const auto back = view::resolveScrollAnchor(wide, a);
        REQUIRE(back);
        CHECK(*back == doctest::Approx(y));
        ++checked;
    }
    CHECK(checked >= 4);
}

TEST_CASE("文書のテキスト: 目次の項目が見出しへのリンクになる") {
    Fixture fx;
    if (!fx.ok()) return;
    block::Flow flow;
    block::TocBlock toc;
    toc.style = fx.style();
    flow.addToc(toc);
    for (int i = 0; i < 3; ++i) {
        block::BlockStyle hs;
        hs.keepWithNext = true;
        flow.addHeading(inl::Paragraph::plain(u"見出し" + std::u16string(1, static_cast<char16_t>(u'一' + i)), fx.style(14.0f)),
                        i == 1 ? 2 : 1, hs, true);
        flow.addParagraph(inl::Paragraph::plain(kBody + kBody, fx.style()));
    }
    page::FlowLayouter layouter(fx.fonts);
    const page::ContinuousDocument doc = layouter.layoutContinuous(flow, sampleMaster());
    const std::vector<view::LinkHit> links = view::linksIn(doc, 0);
    REQUIRE(links.size() == 3);
    for (size_t i = 0; i < links.size(); ++i) {
        CHECK(links[i].href == "#heading:" + std::to_string(i));
        const auto y = view::anchorPosition(doc, links[i].href);
        REQUIRE(y);
        const size_t bi = view::blockAt(doc, *y);
        REQUIRE(!doc.blocks[bi].paragraphs.empty());
        // 行き先のブロックはその見出し（番号付き）
        CHECK(doc.blocks[bi].paragraphs[0].frag.text->find(u"見出し" + std::u16string(1, static_cast<char16_t>(u'一' + i))) !=
              std::u16string::npos);
    }
}
