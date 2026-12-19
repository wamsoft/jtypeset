// tools/md（Markdown → Flow の変換器）のテスト。フォントは data/ から読む（無ければ組版を伴うテストは飛ばす）
#include <doctest/doctest.h>

#include <filesystem>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <variant>

#include "md_convert.hpp"
#include "md_highlight.hpp"
#include "md_tree.hpp"
#include "md_yaml.hpp"
#include "typeset/text/utf.hpp"

using namespace typeset;
using namespace typeset::md;
namespace fs = std::filesystem;

namespace {

bool haveFonts() { return fileExists("data/NotoSerifJP-Regular.otf") && fileExists("data/NotoSansJP-Regular.otf"); }

template <class T>
std::vector<const T*> blocksOf(const block::Flow& flow) {
    std::vector<const T*> out;
    for (const auto& b : flow.blocks)
        if (const T* p = std::get_if<T>(&b)) out.push_back(p);
    return out;
}

std::string text8(const inl::Paragraph& p) { return text::utf16ToUtf8(p.text()); }

} // namespace

TEST_CASE("md: YAML の部分集合") {
    const Value v = parseYaml(
        "title: \"題名: 副題\"   # コメント\n"
        "size: 10.5\n"
        "toc: yes\n"
        "header: ~\n"
        "font-body: [serif, 'han, sans']\n"
        "margin:\n"
        "  top: 15\n"
        "  inner: 12\n"
        "fonts:\n"
        "  - data/a.otf\n"
        "  - {path: b.ttf, key: hebrew, languages: [he]}\n"
        "  - path: c.ttf\n"
        "    weight: 700\n"
        "note: |\n"
        "  1 行目\n"
        "  2 行目\n"
        "folded: >\n"
        "  a\n"
        "  b\n");
    REQUIRE(v.isMap());
    CHECK(v.get("title")->asString() == "題名: 副題");
    CHECK(v.get("size")->asNumber() == doctest::Approx(10.5));
    CHECK(v.get("toc")->isBool());
    CHECK(v.get("toc")->boolean);
    CHECK(v.get("header")->isNull());
    CHECK(v.get("font-body")->asStringList() == std::vector<std::string>{"serif", "han, sans"});
    CHECK(v.get("margin")->get("top")->asNumber() == 15);
    CHECK(v.get("margin")->get("inner")->asNumber() == 12);
    const Value* fonts = v.get("fonts");
    REQUIRE(fonts->isList());
    REQUIRE(fonts->list.size() == 3);
    CHECK(fonts->list[0].asString() == "data/a.otf");
    CHECK(fonts->list[1].get("key")->asString() == "hebrew");
    CHECK(fonts->list[1].get("languages")->asStringList() == std::vector<std::string>{"he"});
    CHECK(fonts->list[2].get("path")->asString() == "c.ttf");
    CHECK(fonts->list[2].get("weight")->asNumber() == 700);
    CHECK(v.get("note")->asString() == "1 行目\n2 行目\n");
    CHECK(v.get("folded")->asString() == "a b\n");
}

TEST_CASE("md: 前処理（front matter・脚注の定義・$$ の数式）") {
    const ParsedDocument d = parseMarkdown(
        "---\n"
        "title: t\n"
        "---\n"
        "本文[^1]と[^x]。\n"
        "\n"
        "$$\n"
        "- a\n"
        "$$ (eq1)\n"
        "\n"
        "```\n"
        "[^2]: fence の中は定義ではない\n"
        "```\n"
        "\n"
        "[^1]: 注の本文\n"
        "    続き。\n"
        "\n"
        "    二段落目\n");
    CHECK(d.hasFrontMatter);
    CHECK(d.frontMatter == "title: t\n");
    REQUIRE(d.footnotes.count("1") == 1);
    CHECK(d.footnotes.count("2") == 0);
    CHECK(d.footnotes.at("1").children.size() == 2);   // 二段落
    // 本文: 段落、数式の fence、コード
    const auto& ch = d.root.children;
    REQUIRE(ch.size() == 3);
    CHECK(ch[0].kind == NodeKind::Paragraph);
    CHECK(ch[1].kind == NodeKind::CodeBlock);
    CHECK(ch[1].info == "$$math eq1");
    CHECK(ch[1].text == "- a\n");
    CHECK(ch[2].kind == NodeKind::CodeBlock);
    CHECK(ch[2].text.find("[^2]:") != std::string::npos);
}

TEST_CASE("md: 文字参照") {
    CHECK(decodeEntity("&amp;") == "&");
    CHECK(decodeEntity("&#12354;") == "あ");
    CHECK(decodeEntity("&#x1F600;") == "\xF0\x9F\x98\x80");
    CHECK(decodeEntity("&nosuch;") == "&nosuch;");
}

TEST_CASE("md: Flow への変換") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    Converter conv;
    const block::Flow& flow = conv.convert(
        "---\n"
        "toc: TOC\n"            // Python 版と同じく空でない文字列は真
        "links: footnote\n"
        "mermaid: {handler: none}\n"
        "---\n"
        "# 見出し {#sec}\n"
        "\n"
        "｜組版《くみはん》と漢字《かんじ》と{振仮名|ふりがな}。脚注[^n]と[リンク](https://example.com)と[内部](#sec)。\n"
        "お金 $5 and $10。行内 $x^2$。\n"
        "\n"
        "- a\n"
        "  - b\n"
        "- c\n"
        "\n"
        "| 左 | 右 |\n"
        "|:--|--:|\n"
        "| `\\|x\\|` | 1 |\n"
        "\n"
        "表: 表の題 {#tab}\n"
        "\n"
        "$$ a+b $$ (eq)\n"
        "\n"
        "```\n"
        "{literal}\n"
        "```\n"
        "\n"
        "<!-- pagebreak -->\n"
        "\n"
        "[^n]: 注。\n");

    // 目次
    CHECK(blocksOf<block::TocBlock>(flow).size() == 1);
    // 見出しとラベル
    const auto heads = blocksOf<block::HeadingBlock>(flow);
    REQUIRE(heads.size() == 1);
    CHECK(text8(heads[0]->para) == "見出し");
    CHECK(heads[0]->block.label == "sec");
    CHECK(heads[0]->numbered);

    // 本文の段落: ルビ 3 つ、脚注 2 つ（[^n] とリンク）、内部リンクは脚注にしない、$5 and $10 は数式にしない
    const auto paras = blocksOf<block::ParagraphBlock>(flow);
    const inl::Paragraph* body = nullptr;
    for (const auto* p : paras)
        if (text8(p->para).find("組版") != std::string::npos) body = &p->para;
    REQUIRE(body);
    CHECK(body->annotations.size() == 3);
    const std::u16string bt = body->text();
    for (const auto& a : body->annotations) {
        REQUIRE(a.end <= bt.size());
        const std::string base = text::utf16ToUtf8(bt.substr(a.start, a.end - a.start));
        const std::string ruby = text::utf16ToUtf8(a.text);
        CHECK(((base == "組版" && ruby == "くみはん") || (base == "漢字" && ruby == "かんじ") ||
               (base == "振仮名" && ruby == "ふりがな")));
    }
    int footnotes = 0, objects = 0;
    for (const auto& r : body->runs) {
        if (r.footnote) ++footnotes;
        if (r.objectRef) ++objects;
    }
    CHECK(footnotes == 2);
    CHECK(objects == 1);   // $x^2$ だけ
    CHECK(text8(*body).find("$5 and $10") != std::string::npos);

    // 入れ子の箇条書きは 3 ブロックに分かれる（a / 入れ子 b / c）
    const auto lists = blocksOf<block::ListBlock>(flow);
    REQUIRE(lists.size() == 3);
    CHECK(lists[0]->items.size() == 1);
    CHECK(lists[1]->bullet.find(u"◦") != std::u16string::npos);
    CHECK(text8(lists[2]->items[0]) == "c");

    // 表: 揃え、セルの \| はコードの中でも |、キャプションとラベル
    const auto tables = blocksOf<block::TableBlock>(flow);
    REQUIRE(tables.size() == 1);
    REQUIRE(tables[0]->columns.size() == 2);
    CHECK(tables[0]->columns[0].align == Align::Start);
    CHECK(tables[0]->columns[1].align == Align::End);
    CHECK(text8(tables[0]->rows[1].cells[0].paras[0]) == "|x|");
    REQUIRE(tables[0]->caption);
    CHECK(text8(*tables[0]->caption) == "{table}　表の題");
    CHECK(tables[0]->block.label == "tab");

    // 別行立ての数式（番号付き）
    const auto objs = blocksOf<block::ObjectBlock>(flow);
    REQUIRE(objs.size() == 1);
    CHECK(objs[0]->handler == "tex");
    CHECK(objs[0]->numbered);
    CHECK(objs[0]->block.label == "eq");
    CHECK(text::utf16ToUtf8(objs[0]->source) == "a+b");

    // コードは literal（{literal} を置換しない）
    bool sawCode = false;
    for (const auto* p : paras) {
        if (text8(p->para) == "{literal}") {
            sawCode = true;
            CHECK(p->para.runs[0].literal);
            CHECK(p->block.background.has_value());
        }
    }
    CHECK(sawCode);

    // 改ページ
    bool sawBreak = false;
    for (const auto* s : blocksOf<block::SpacerBlock>(flow))
        if (s->block.breakBefore == block::BreakKind::Page) sawBreak = true;
    CHECK(sawBreak);

    // 組める（相互参照を含む）
    const auto pages = conv.layout();
    CHECK(pages.size() >= 2);
}

TEST_CASE("md: 箇条書きの項目の中のブロック（コード・引用・表・続きの段落）") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    const std::string md =
        "---\nindent: true\n---\n"
        "本文。\n"
        "\n"
        "1. 一つ目\n"
        "\n"
        "   ```ks\n"
        "   *start\n"
        "   [jump storage=hoge.ks]\n"
        "   ```\n"
        "\n"
        "   続きの段落。\n"
        "\n"
        "       indented code\n"
        "\n"
        "2. 二つ目\n"
        "\n"
        "   > 引用の中\n"
        "\n"
        "   | a | b |\n"
        "   |---|---|\n"
        "   | 1 | 2 |\n"
        "\n"
        "   - 入れ子\n"
        "\n"
        "3. 三つ目\n";
    Converter conv;
    const block::Flow& flow = conv.convert(md);

    // 並び: 本文 / 列(1) / コード / 段落 / コード / 列(2) / 引用 / 表 / 入れ子の列 / 列(3)
    std::vector<std::string> kinds;
    for (const auto& b : flow.blocks) {
        if (const auto* l = std::get_if<block::ListBlock>(&b)) kinds.push_back("list" + std::to_string(l->items.size()));
        else if (const auto* p = std::get_if<block::ParagraphBlock>(&b))
            kinds.push_back(p->block.background ? "box" : !p->block.startBars.empty() ? "quote" : "para");
        else if (std::holds_alternative<block::TableBlock>(b)) kinds.push_back("table");
        else kinds.push_back("other");
    }
    const std::vector<std::string> expected = {"para", "list1", "box", "para", "box", "list1", "quote", "table", "list1", "list1"};
    CHECK(kinds == expected);

    // 項目の中のブロックは本文の位置まで下げる。入れ子の列と、項目の外のブロックは下げない
    const auto lists = blocksOf<block::ListBlock>(flow);
    REQUIRE(lists.size() == 4);
    const Pt bodyIndent = lists[0]->labelWidth + lists[0]->gap;
    CHECK(bodyIndent > 0.0f);
    const auto paras = blocksOf<block::ParagraphBlock>(flow);
    REQUIRE(paras.size() == 5);
    CHECK(paras[0]->block.startIndent == 0.0f);
    for (size_t i = 1; i < 4; ++i) CHECK(paras[i]->block.startIndent == doctest::Approx(bodyIndent));
    // 引用は項目の本文の位置からさらに 1 字下げ、線はその手前（項目の本文の位置から）
    const Pt quoteIndent = paras[4]->block.startIndent - bodyIndent;
    CHECK(quoteIndent > 0.0f);
    REQUIRE(paras[4]->block.startBars.size() == 1);
    CHECK(paras[4]->block.startBars[0].offset >= bodyIndent);
    CHECK(paras[4]->block.startBars[0].offset < paras[4]->block.startIndent);
    CHECK(text8(paras[1]->para) == "*start\n[jump storage=hoge.ks]");
    CHECK(text8(paras[2]->para) == "続きの段落。");
    CHECK(paras[2]->para.style.firstLineIndent == 0.0f);   // 項目の続きの段落は字下げしない
    CHECK(text8(paras[3]->para) == "indented code");
    CHECK(text8(paras[4]->para) == "引用の中");
    const auto tables = blocksOf<block::TableBlock>(flow);
    REQUIRE(tables.size() == 1);
    CHECK(tables[0]->block.startIndent == doctest::Approx(bodyIndent));
    CHECK(lists[2]->block.startIndent == 0.0f);
    CHECK(lists[2]->bullet.find(u"◦") != std::u16string::npos);

    // 番号付きの列は分けても番号が続く
    CHECK(lists[0]->startNumber == 1);
    CHECK(lists[1]->startNumber == 2);
    CHECK(lists[3]->startNumber == 3);

    // 組むと、コード・引用・表は項目の本文と同じ位置から始まる
    const auto pages = conv.layout();
    REQUIRE(!pages.empty());
    auto originOf = [&](const block::Block* blk, page::PlacedParagraph::Role role) -> std::optional<Point> {
        for (size_t bi = 0; bi < flow.blocks.size(); ++bi) {
            if (&flow.blocks[bi] != blk) continue;
            for (const auto& pg : pages)
                for (const auto& pp : pg.paragraphs)
                    if (pp.blockIndex == bi && pp.role == role) return pp.origin;
        }
        return std::nullopt;
    };
    auto blockOf = [&](const void* inner) -> const block::Block* {
        for (const auto& b : flow.blocks)
            if (std::visit([&](const auto& x) { return static_cast<const void*>(&x) == inner; }, b)) return &b;
        return nullptr;
    };
    const auto item = originOf(blockOf(lists[0]), page::PlacedParagraph::Role::Body);
    const auto code = originOf(blockOf(paras[1]), page::PlacedParagraph::Role::Body);
    const auto quote = originOf(blockOf(paras[4]), page::PlacedParagraph::Role::Body);
    const auto cell = originOf(blockOf(tables[0]), page::PlacedParagraph::Role::Body);
    const auto top = originOf(blockOf(paras[0]), page::PlacedParagraph::Role::Body);
    REQUIRE(item);
    REQUIRE(code);
    REQUIRE(quote);
    REQUIRE(cell);
    REQUIRE(top);
    // 項目の origin はラベル欄を含む行頭（本文はそこから bodyIndent 先）。コード・引用はその本文の位置から
    CHECK(top->x == doctest::Approx(item->x));
    CHECK(code->x == doctest::Approx(item->x + bodyIndent));
    CHECK(quote->x == doctest::Approx(item->x + bodyIndent + quoteIndent));
    CHECK(cell->x >= item->x + bodyIndent - 0.01f);   // セルは中の余白ぶん右
}

TEST_CASE("md: 引用の中のブロック（リスト・コード・入れ子の引用）と線") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    const std::string md =
        "前の段落。\n"
        "\n"
        "> 地の文。\n"
        ">\n"
        ">     [msgmode mode=true]\n"
        ">\n"
        ">1. 一つ目\n"
        ">2. 二つ目\n"
        ">    + 入れ子\n"
        ">3. 三つ目\n"
        ">\n"
        "> > 入れ子の引用\n"
        "\n"
        "後ろの段落。\n";
    Converter conv;
    const block::Flow& flow = conv.convert(md);
    auto styleOf = [](const block::Block& b) -> const block::BlockStyle* {
        return std::visit([](const auto& x) -> const block::BlockStyle* {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, block::SectionBlock>) return nullptr;
            else return &x.block;
        }, b);
    };
    // 前後の段落以外は、全部引用の線を 1 本以上持つ
    REQUIRE(flow.blocks.size() >= 7);
    const block::BlockStyle* first = styleOf(flow.blocks.front());
    const block::BlockStyle* last = styleOf(flow.blocks.back());
    REQUIRE(first);
    REQUIRE(last);
    CHECK(first->startBars.empty());
    CHECK(last->startBars.empty());
    CHECK(first->startIndent == 0.0f);
    for (size_t i = 1; i + 1 < flow.blocks.size(); ++i) {
        const block::BlockStyle* s = styleOf(flow.blocks[i]);
        REQUIRE(s);
        CHECK(!s->startBars.empty());
        CHECK(s->startIndent > 0.0f);
    }
    // 字下げのコード
    bool sawCode = false;
    for (const auto* p : blocksOf<block::ParagraphBlock>(flow))
        if (text8(p->para) == "[msgmode mode=true]") {
            sawCode = true;
            CHECK(p->block.background.has_value());
            CHECK(p->block.startBars.size() == 1);
        }
    CHECK(sawCode);
    // 番号付きの列: 番号が続き、記号・番号は本文の書式。入れ子は ◦
    const auto lists = blocksOf<block::ListBlock>(flow);
    REQUIRE(lists.size() == 3);
    CHECK(lists[0]->marker == block::ListBlock::Marker::Numbered);
    CHECK(lists[0]->items.size() == 2);
    CHECK(lists[1]->bullet.find(u"◦") != std::u16string::npos);
    CHECK(lists[2]->startNumber == 3);
    CHECK(lists[0]->labelStyle.has_value());
    // 入れ子の引用は線が 2 本で、さらに下がる
    const auto paras = blocksOf<block::ParagraphBlock>(flow);
    const block::ParagraphBlock* inner = nullptr;
    const block::ParagraphBlock* outer = nullptr;
    for (const auto* p : paras) {
        if (text8(p->para) == "入れ子の引用") inner = p;
        if (text8(p->para) == "地の文。") outer = p;
    }
    REQUIRE(inner);
    REQUIRE(outer);
    CHECK(inner->block.startBars.size() == 2);
    CHECK(inner->block.startIndent > outer->block.startIndent);
    CHECK(outer->para.style.firstLineIndent == 0.0f);

    // 組むと線が描かれる（線の太さの縦長の矩形）
    const auto pages = conv.layout();
    REQUIRE(!pages.empty());
    const Pt barWidth = outer->block.startBars[0].width;
    int bars = 0;
    for (const auto& item : pages[0].dl.items)
        if (const auto* r = std::get_if<dl::RectItem>(&item))
            if (std::abs(r->rect.w - barWidth) < 0.01f && r->rect.h > barWidth) ++bars;
    CHECK(bars >= 2);
}

TEST_CASE("md: 3 段目の記号は同梱のフォントにある字・太字で始まる項目の番号は太字にしない") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    Converter conv;
    const block::Flow& flow = conv.convert("- a\n  - b\n    - c\n\n1. 地の文\n2. **太字**で始まる\n");
    const auto lists = blocksOf<block::ListBlock>(flow);
    REQUIRE(lists.size() >= 4);
    CHECK(lists[2]->bullet.find(u"▪") != std::u16string::npos);
    const block::ListBlock* numbered = lists.back();
    REQUIRE(numbered->items.size() == 2);
    REQUIRE(numbered->labelStyle.has_value());
    CHECK(numbered->labelStyle->font.weight == numbered->items[0].baseStyle().font.weight);
    CHECK(numbered->items[1].baseStyle().font.weight > numbered->labelStyle->font.weight);
}

TEST_CASE("md: 和文の中で閉じなかった ** を太字にする（cjk-emphasis）") {
    auto strongText = [](const Node& root) {
        std::vector<std::string> out;
        std::vector<const Node*> stack{&root};
        while (!stack.empty()) {
            const Node* n = stack.back();
            stack.pop_back();
            if (n->kind == NodeKind::Strong) out.push_back(n->plainText());
            for (const Node& c : n->children) stack.push_back(&c);
        }
        return out;
    };
    auto relaxed = [](const std::string& md) {
        ParsedDocument d = parseMarkdown(md);
        closeCjkEmphasis(d.root);
        return d.root;
    };
    // 閉じの ** が「」」の直後で、次が和字
    {
        const Node r = relaxed("ツールバー **「選択範囲」＞「すべて選択」**を選択\n");
        const auto s = strongText(r);
        REQUIRE(s.size() == 1);
        CHECK(s[0] == "「選択範囲」＞「すべて選択」");
        CHECK(r.plainText().find("**") == std::string::npos);
    }
    // 同じ段落に 2 つ、間にコードが入っても
    {
        const auto s = strongText(relaxed("**「a」**を押し、`x` の**「b」**を選ぶ\n"));
        CHECK(s.size() == 2);
    }
    // CommonMark で閉じるものはそのまま（md4c が既に Strong にしている）
    CHECK(strongText(relaxed("これは **太字** です\n")).size() == 1);
    // 欧文だけ・空白の隣・* 1 つは変えない
    CHECK(strongText(relaxed("a ** b ** c\n")).empty());
    CHECK(strongText(relaxed("*start と *label\n")).empty());
    CHECK(strongText(relaxed("「a」** と **「b」\n")).empty());

    if (!haveFonts()) return;
    // 既定でオン。front matter で切れる
    {
        Converter conv;
        const auto paras = blocksOf<block::ParagraphBlock>(conv.convert("**「選択」**を押す\n"));
        REQUIRE(!paras.empty());
        CHECK(text8(paras[0]->para) == "「選択」を押す");
    }
    {
        Converter conv;
        const auto paras = blocksOf<block::ParagraphBlock>(conv.convert("---\ncjk-emphasis: false\n---\n**「選択」**を押す\n"));
        REQUIRE(!paras.empty());
        CHECK(text8(paras[0]->para) == "**「選択」**を押す");
    }
}

TEST_CASE("md: 短い表の見出しを折り返さない") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    Converter conv;
    conv.convert("| 列A | 列B |\n|---|---|\n| 一 | 二 |\n");
    const auto pages = conv.layout();
    REQUIRE(!pages.empty());
    int cells = 0;
    for (const auto& pp : pages[0].paragraphs)
        if (pp.row >= 0) {
            ++cells;
            CHECK(pp.frag.lines.size() == 1);
        }
    CHECK(cells == 4);
}

TEST_CASE("md: 項目の中の長いコードはページをまたいでも下げたまま") {
    if (!haveFonts()) {
        MESSAGE("data/ のフォントが無いので飛ばす（make fontdata）");
        return;
    }
    std::string md = "- 項目\n\n  ```\n";
    for (int i = 0; i < 120; ++i) md += "  line " + std::to_string(i) + "\n";
    md += "  ```\n\n脚注のある本文[^a]。\n\n[^a]: 注。\n";
    Converter conv;
    const block::Flow& flow = conv.convert(md);
    const auto pages = conv.layout();
    REQUIRE(pages.size() >= 2);
    size_t codeBlock = SIZE_MAX, after = SIZE_MAX;
    for (size_t i = 0; i < flow.blocks.size(); ++i) {
        if (const auto* p = std::get_if<block::ParagraphBlock>(&flow.blocks[i])) {
            if (p->block.background && codeBlock == SIZE_MAX) codeBlock = i;
            else if (!p->block.background && codeBlock != SIZE_MAX) after = i;
        }
    }
    REQUIRE(codeBlock != SIZE_MAX);
    REQUIRE(after != SIZE_MAX);
    std::vector<float> codeX;
    float afterX = -1.0f;
    for (const auto& pg : pages)
        for (const auto& pp : pg.paragraphs) {
            if (pp.blockIndex == codeBlock) codeX.push_back(pp.origin.x);
            if (pp.blockIndex == after && pp.role == page::PlacedParagraph::Role::Body) afterX = pp.origin.x;
        }
    REQUIRE(codeX.size() >= 2);   // ページをまたいだ
    for (float x : codeX) CHECK(x == doctest::Approx(codeX[0]));
    REQUIRE(afterX >= 0.0f);
    CHECK(afterX < codeX[0]);    // 項目の後ろの本文は下げない（ページを移っても字下げが残らない）
}

TEST_CASE("md: 設定の上書き（コマンドライン）は front matter より優先") {
    if (!haveFonts()) return;
    Value ov = Value::makeMap();
    ov.set("paper", Value::makeString("A5"));
    ov.set("numbering", parseYamlScalar("false"));
    Converter conv(Options{}, ".", ov);
    conv.convert("---\npaper: B5\nnumbering: true\n---\n# 見出し\n");
    CHECK(conv.options().paper == "A5");
    CHECK_FALSE(conv.options().numbering);
    const auto seq = conv.pageSequence();
    CHECK(seq.master.size.w == doctest::Approx(page::paper::A5.w));
    CHECK(conv.warnings().empty());
}

TEST_CASE("md: 段間は 0 なら 2 字で、組んだ段が重ならない") {
    if (!haveFonts()) return;
    for (const char* writing : {"horizontal", "vertical"}) {
        Converter conv(Options{}, ".", Value::makeMap());
        std::string src = std::string("---\npaper: A5\ncolumns: 2\nsize: 10\nwriting: ") + writing + "\n---\n";
        for (int i = 0; i < 30; ++i) src += "段組の本文の段落。段と段の間が空いて、行が隣の段へはみ出さないことを確かめる長い文。\n\n";
        conv.convert(src);
        const auto seq = conv.pageSequence();
        CHECK(seq.master.columnGap == doctest::Approx(20.0f));
        const bool vertical = seq.master.writingMode != WritingMode::HorizontalTb;
        const std::vector<page::Page> pages = conv.layout(seq);
        REQUIRE(!pages.empty());
        const Rect body = seq.master.bodyRect(1);
        const auto cols = seq.master.columnRects(body, 2, seq.master.columnGap);
        // 1 ページ目の本文のグリフのペン位置は、どちらかの段の中。段の間には無い
        size_t inGap = 0, total = 0;
        for (const dl::Item& it : pages[0].dl.items) {
            const auto* run = std::get_if<dl::GlyphRun>(&it);
            if (!run) continue;
            for (const dl::Glyph& g : run->glyphs) {
                const float p = vertical ? g.pos.y : g.pos.x;
                const float gap0 = vertical ? cols[0].bottom() : cols[0].right();
                const float gap1 = vertical ? cols[1].y : cols[1].x;
                if (!body.contains(g.pos)) continue;   // 柱・ノンブル
                if (p > gap0 + 0.5f && p < gap1 - 0.5f) ++inGap;
                ++total;
            }
        }
        CHECK(total > 100);
        CHECK(inGap == 0);
    }
    // 決めた段間はそのまま
    Converter conv(Options{}, ".", Value::makeMap());
    conv.convert("---\ncolumns: 2\ncolumn-gap: 12\n---\n本文\n");
    CHECK(conv.pageSequence().master.columnGap == doctest::Approx(12.0f));
}

TEST_CASE("md: コードの色付け（Lexilla）") {
    if (!highlightAvailable()) return;
    CHECK(highlightSupports("CPP"));
    CHECK(highlightSupports("py"));
    CHECK_FALSE(highlightSupports("text"));

    const std::string code = "// note\nint main() { return \"s\\n\"; }";
    std::vector<HighlightSpan> spans;
    REQUIRE(highlightCode(code, "cpp", spans));
    // 区間はコード全体を隙間なく覆う
    REQUIRE_FALSE(spans.empty());
    CHECK(spans.front().begin == 0);
    CHECK(spans.back().end == code.size());
    for (size_t i = 1; i < spans.size(); ++i) {
        CHECK(spans[i].begin == spans[i - 1].end);
        CHECK(spans[i].cls != spans[i - 1].cls);
    }
    auto classAt = [&](const std::string& word) {
        const size_t at = code.find(word);
        for (const auto& s : spans)
            if (s.begin <= at && at < s.end) return s.cls;
        return TokenClass::Text;
    };
    CHECK(classAt("// note") == TokenClass::Comment);
    CHECK(classAt("int") == TokenClass::KeywordType);
    CHECK(classAt("return") == TokenClass::Keyword);
    CHECK(classAt("\"s") == TokenClass::String);
    CHECK(classAt("\\n") == TokenClass::StringEscape);

    // 日本語（UTF-8 の多バイト）を含んでも終わる
    REQUIRE(highlightCode("x = \"日本語\"  # 注釈\n", "python", spans));
    CHECK(spans.back().end == std::string("x = \"日本語\"  # 注釈\n").size());

    CHECK_FALSE(highlightCode("x", "no-such-language", spans));
    CHECK(tokenAppearance(TokenClass::Keyword).bold);
    CHECK(tokenAppearance(TokenClass::Comment).italic);
    CHECK_FALSE(tokenAppearance(TokenClass::Text).hasColor);
}

TEST_CASE("md: コードブロックの色付けは highlight で切り替える") {
    if (!haveFonts() || !highlightAvailable()) return;
    const std::string md = "```cpp\nint x = 1; // c\n```\n";
    {
        Converter conv;
        const auto paras = blocksOf<block::ParagraphBlock>(conv.convert(md));
        REQUIRE(paras.size() == 1);
        CHECK(paras[0]->para.runs.size() > 1);
        bool colored = false;
        for (const auto& r : paras[0]->para.runs) {
            CHECK(r.literal);
            const Color& c = r.style.fill.color;
            if (c.r + c.g + c.b > 0) colored = true;
        }
        CHECK(colored);
        CHECK(text8(paras[0]->para) == "int x = 1; // c");
    }
    {
        Converter conv;
        const auto paras = blocksOf<block::ParagraphBlock>(conv.convert("---\nhighlight: false\n---\n" + md));
        REQUIRE(paras.size() == 1);
        CHECK(paras[0]->para.runs.size() == 1);
    }
}

TEST_CASE("md: ブロックと入力の行範囲") {
    // 行 0〜2: front matter、4: 見出し、6〜7: 段落、9〜12: コード、14: 罫線、16〜18: $$ の数式、20〜21: 表、22: キャプション
    const std::string md =
        "---\n"              // 0
        "toc: false\n"       // 1
        "---\n"              // 2
        "\n"                 // 3
        "# 見出し\n"         // 4
        "\n"                 // 5
        "一行目\n"           // 6
        "二行目\n"           // 7
        "\n"                 // 8
        "```cpp\n"           // 9
        "int a;\n"           // 10
        "int b;\n"           // 11
        "```\n"              // 12
        "\n"                 // 13
        "---\n"              // 14
        "\n"                 // 15
        "$$\n"               // 16
        "a+b\n"              // 17
        "$$\n"               // 18
        "\n"                 // 19
        "| a | b |\n"        // 20
        "|---|---|\n"        // 21
        "| 1 | 2 |\n"        // 22
        "\n"                 // 23
        "表: キャプション\n" // 24
        "\n"                 // 25
        "末尾[^1]\n"         // 26
        "\n"                 // 27
        "[^1]: 注\n";        // 28

    // 木の行範囲
    const ParsedDocument doc = parseMarkdown(md);
    // 見出し・段落・コード・罫線・数式（fence にしたもの）・表・キャプションの段落・末尾の段落
    REQUIRE(doc.root.children.size() == 8);
    const std::vector<std::pair<int, int>> want = {{4, 5}, {6, 8}, {10, 12}, {-1, -1}, {17, 18}, {20, 23}, {24, 25}, {26, 27}};
    for (size_t i = 0; i < want.size(); ++i) {
        CAPTURE(i);
        CHECK(doc.root.children[i].lineBegin == want[i].first);
        CHECK(doc.root.children[i].lineEnd == want[i].second);
    }
    CHECK_FALSE(doc.footnotes.at("1").hasLines());

    if (!haveFonts()) return;
    Converter conv;
    const block::Flow& flow = conv.convert(md);
    const auto& src = conv.sourceRanges();
    REQUIRE(src.size() == flow.blocks.size());
    // 単調（前のブロックの始め <= 次の始め）、どれも有効
    for (size_t i = 0; i < src.size(); ++i) {
        CHECK(src[i].valid());
        CHECK(src[i].begin <= src[i].end);
        if (i) CHECK(src[i - 1].begin <= src[i].begin);
    }
    auto rangeOf = [&](auto pred) -> SourceRange {
        for (size_t i = 0; i < flow.blocks.size(); ++i)
            if (pred(flow.blocks[i])) return src[i];
        return {};
    };
    const SourceRange h = rangeOf([](const block::Block& b) { return std::holds_alternative<block::HeadingBlock>(b); });
    CHECK(h.begin == 4);
    CHECK(h.end == 5);
    const SourceRange para = rangeOf([](const block::Block& b) {
        const auto* p = std::get_if<block::ParagraphBlock>(&b);
        return p && text8(p->para).rfind("一行目", 0) == 0;
    });
    CHECK(para.begin == 6);
    CHECK(para.end == 8);
    const SourceRange code = rangeOf([](const block::Block& b) {
        const auto* p = std::get_if<block::ParagraphBlock>(&b);
        return p && text8(p->para).rfind("int a;", 0) == 0;
    });
    CHECK(code.begin == 10);
    CHECK(code.end == 12);
    const SourceRange rule = rangeOf([](const block::Block& b) { return std::holds_alternative<block::RuleBlock>(b); });
    CHECK(rule.begin <= 14);
    CHECK(rule.end > 14);
    const SourceRange math = rangeOf([](const block::Block& b) { return std::holds_alternative<block::ObjectBlock>(b); });
    if (math.valid()) {   // 数式のハンドラがあるビルドだけ
        CHECK(math.begin >= 16);
        CHECK(math.end <= 19);
    }
    const SourceRange table = rangeOf([](const block::Block& b) { return std::holds_alternative<block::TableBlock>(b); });
    CHECK(table.begin == 20);
    CHECK(table.end == 25);   // キャプションの段落まで
    const SourceRange last = rangeOf([](const block::Block& b) {
        const auto* p = std::get_if<block::ParagraphBlock>(&b);
        return p && text8(p->para).rfind("末尾", 0) == 0;
    });
    CHECK(last.begin == 26);
    CHECK(last.end == 27);
}

TEST_CASE("md: 同じ Converter で何度も変換する（前の結果を残さず、フォントは開き直さない）") {
    if (!haveFonts()) return;
    Converter conv;
    const std::string a = "---\ntitle: 題\n---\n\n# 見出し\n\n本文[^1]\n\n[^1]: 注\n";
    const std::string b = "# 別の見出し\n\n段落一\n\n段落二\n";
    conv.convert(a);
    const size_t blocksA = conv.flow().blocks.size();
    const size_t fontsA = conv.fonts().size();
    CHECK(conv.options().title == "題");
    const auto contA = conv.layoutContinuous(conv.pageSequence().master);
    CHECK(contA.blocks.size() > 0);

    // 別の文書: 前のブロック・行範囲・front matter の設定が残らない
    conv.convert(b);
    CHECK(conv.flow().blocks.size() == 3);
    CHECK(conv.sourceRanges().size() == conv.flow().blocks.size());
    CHECK(conv.options().title.empty());
    CHECK(conv.fonts().size() == fontsA);
    for (const std::string& w : conv.warnings()) CHECK_MESSAGE(w.find("font") == std::string::npos, w);

    // 元の文書に戻すと同じ結果
    conv.convert(a);
    CHECK(conv.flow().blocks.size() == blocksA);
    CHECK(conv.options().title == "題");
    const auto contA2 = conv.layoutContinuous(conv.pageSequence().master);
    REQUIRE(contA2.blocks.size() == contA.blocks.size());
    for (size_t i = 0; i < contA.blocks.size(); ++i) {
        CAPTURE(i);
        CHECK(contA2.blocks[i].top == doctest::Approx(contA.blocks[i].top));
        CHECK(contA2.blocks[i].height == doctest::Approx(contA.blocks[i].height));
    }
    // 見出しの slug の重複の数えも持ち越さない（同じ見出しの文書を 2 回変換しても -1 が付かない）
    conv.convert("# 同じ\n");
    conv.convert("# 同じ\n");
    const auto anchors = conv.layoutContinuous(conv.pageSequence().master);
    size_t count = 0;
    for (const auto& blk : anchors.blocks)
        for (const auto& an : blk.anchors) {
            ++count;
            const bool suffixed = an.name.size() >= 2 && an.name.compare(an.name.size() - 2, 2, "-1") == 0;
            CHECK_MESSAGE(!suffixed, an.name);
        }
    CHECK(count > 0);
}

TEST_CASE("md: 信頼できない文書の制限（Safety::untrusted）") {
    if (!haveFonts()) return;
    auto has = [](const std::vector<std::string>& ws, const std::string& s) {
        for (const std::string& w : ws)
            if (w.find(s) != std::string::npos) return true;
        return false;
    };
    // 外部コマンドのハンドラは使わない（front matter で指定しても）
    {
        Converter conv(Options{}, ".", Value::makeMap(), Safety::untrusted());
        conv.convert("---\nmath:\n  handler: command\n  command: echo x\n---\n$$x$$\n");
        CHECK(has(conv.warnings(), "disabled"));
        CHECK((conv.registry() == nullptr || !conv.registry()->has("tex")));
    }
    // 既定（制限なし）は従来どおり使える
    {
        Converter conv;
        conv.convert("---\nmath:\n  handler: command\n  command: echo x\n---\n# a\n");
        REQUIRE(conv.registry() != nullptr);
        CHECK(conv.registry()->has("tex"));
    }
    // 文書のフォルダの外の UNC の画像は開かない（ファイルシステムに触れる前に弾く）
    {
        Converter conv(Options{}, ".", Value::makeMap(), Safety::untrusted());
        conv.convert("---\nfonts: ['\\\\example.invalid\\share\\f.otf']\n---\n![a](//example.invalid/share/a.png)\n");
        CHECK(has(conv.warnings(), "image not found: //example.invalid/share/a.png"));
        CHECK(has(conv.warnings(), "font not loaded: \\\\example.invalid\\share\\f.otf"));
    }
    // フォルダは開けない（通常のファイルだけ）
    {
        Converter conv(Options{}, ".", Value::makeMap(), Safety::untrusted());
        conv.convert("![a](data)\n");
        CHECK(has(conv.warnings(), "image not found: data"));
    }
    // 文書のフォルダの中のシンボリックリンクがネットワークの書き方の行き先を指すなら開かない（字面の確認をリンクで
    // すり抜けさせない）。行き先は実在するローカルの画像をネットワークの書き方（Windows は \\?\C:\…、POSIX は //…）で
    // 指したもので、確認が無ければ読めてしまう。リンクを作れない（Windows で権限が無い）ときは確かめない
    {
        const fs::path dir = fs::absolute(fs::temp_directory_path() / "typeset_md_symlink_test");
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "real", ec);
        static const unsigned char png[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137, 0, 0, 0, 13, 73, 68, 65, 84, 120, 218, 99, 100, 96, 248, 95, 15, 0, 2, 135, 1, 128, 235, 71, 186, 146, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
        {
            std::ofstream f(dir / "real" / "b.png", std::ios::binary);
            f.write(reinterpret_cast<const char*>(png), sizeof(png));
        }
#ifdef _WIN32
        const std::string netDir = "\\\\?\\" + (dir / "real").string();
#else
        const std::string netDir = "/" + (dir / "real").string();
#endif
        fs::create_symlink(netDir + "/b.png", dir / "a.png", ec);
        const bool fileLink = !ec;
        fs::create_directory_symlink(netDir, dir / "net", ec);
        const bool dirLink = !ec;
        {
            Converter conv(Options{}, dir.u8string(), Value::makeMap(), Safety::untrusted());
            conv.convert("![a](a.png)\n\n![b](net/b.png)\n\n![c](real/b.png)\n");
            if (fileLink) CHECK(has(conv.warnings(), "image not found: a.png"));
            if (dirLink) CHECK(has(conv.warnings(), "image not found: net/b.png"));
            CHECK_FALSE(has(conv.warnings(), "image not found: real/b.png"));
        }
        {
            Converter conv(Options{}, dir.u8string());   // 既定（制限なし）ならリンクを辿って読める
            conv.convert("![a](a.png)\n");
            if (fileLink) CHECK_FALSE(has(conv.warnings(), "image not found: a.png"));
        }
        fs::remove_all(dir, ec);
    }
    // 既定（制限なし）でもフォルダは読まない（libstdc++ はフォルダを開けて、読むと例外を投げる）
    {
        Converter conv;
        CHECK_NOTHROW(conv.convert("---\nfonts: [[a]]\n---\n![a](data)\n"));
        CHECK(has(conv.warnings(), "image not found: data"));
    }
}

TEST_CASE("md: 深い入れ子でスタックを溢れさせない") {
    if (!haveFonts()) return;
    auto has = [](const std::vector<std::string>& ws, const std::string& s) {
        for (const std::string& w : ws)
            if (w.find(s) != std::string::npos) return true;
        return false;
    };
    // 引用を 2 万重ね（木は上限の深さで平らになる）
    {
        std::string md(20000, '>');
        md += " 深い\n";
        Converter conv;
        conv.convert(md);
        CHECK(conv.flow().blocks.size() >= 1);
    }
    // front matter の [ を 5 万重ね
    {
        std::string md = "---\nfonts: " + std::string(50000, '[') + "\n---\n# a\n";
        Converter conv;
        conv.convert(md);
        CHECK(conv.flow().blocks.size() >= 1);
    }
    // front matter のブロックの列（"- - - …"）を 2 万重ね、字下げの key: を 5 千重ね
    {
        std::string md = "---\nfonts:\n  ";
        for (int i = 0; i < 20000; ++i) md += "- ";
        md += "a\n---\n# a\n";
        Converter conv;
        conv.convert(md);
        CHECK(conv.flow().blocks.size() >= 1);
        CHECK(has(conv.warnings(), "front matter: nesting too deep"));
    }
    {
        std::string md = "---\n";
        for (int i = 0; i < 5000; ++i) md += std::string(static_cast<size_t>(i), ' ') + "k:\n";
        md += "---\n# a\n";
        Converter conv;
        conv.convert(md);
        CHECK(conv.flow().blocks.size() >= 1);
        CHECK(has(conv.warnings(), "front matter: nesting too deep"));
    }
    // 脚注の展開が指数的に増えない（同じ脚注を大量に参照し、脚注の中でさらに脚注を参照する）
    {
        std::string md = "# fn\n\n";
        for (int i = 0; i < 200; ++i) md += "[^a] ";
        md += "\n\n[^a]: ";
        for (int i = 0; i < 50; ++i) md += "[^b] ";
        md += "\n[^b]: ";
        for (int i = 0; i < 50; ++i) md += "[^c] ";
        md += "\n[^c]: x\n";
        Converter conv;
        conv.convert(md);
        CHECK(has(conv.warnings(), "too many footnote references (the rest are dropped)"));
    }
}

TEST_CASE("md: 数式のハンドラは、別の Converter が消えたあとも自分のフォントを使う") {
    // MicroTeX の状態は共有（static）。後から作った Converter の FontSet を指したまま、それが消えると、
    // 先の Converter で数式を組むときに消えた FontSet を使っていた
    auto errors = [](const Converter& c) {
        int n = 0;
        for (const std::string& w : c.warnings()) n += w.find("MicroTeX") != std::string::npos;
        return n;
    };
    Converter a;
    a.convert("$$x^2$$\n");
    if (!a.registry()) return;   // 数式のハンドラが無いビルド
    a.layout();
    {
        Converter b;
        b.convert("$$y^2 + \\text{b}$$\n");
        b.layout();
    }
    a.convert("$$\\frac{a}{b} + \\text{after}$$\n");
    const auto pages = a.layout();
    CHECK(!pages.empty());
    CHECK(errors(a) == 0);
}

TEST_CASE("md: reachesNetwork") {
    CHECK(reachesNetwork("\\\\host\\share\\a.md"));
    CHECK(reachesNetwork("//host/share/a.md"));
    CHECK(reachesNetwork("\\??\\UNC\\host\\share"));
    CHECK_FALSE(reachesNetwork("tests/test_md.cpp"));
    CHECK_FALSE(reachesNetwork("no/such/file.md"));
    CHECK_FALSE(reachesNetwork(""));
}

TEST_CASE("md: テキスト（format: text / plain）") {
    if (!haveFonts()) return;
    // 青空文庫の形の Shift_JIS のファイル: 先頭の題名・著者名と記号の説明は本文に出さない
    const std::string utf8 =
        "題名\r\n著者\r\n\r\n-------------------------------------------------------\r\n"
        "【テキスト中に現れる記号について】\r\n\r\n《》：ルビ\r\n"
        "-------------------------------------------------------\r\n\r\n"
        "第一章［＃「第一章」は大見出し］\r\n"   // 9: 見出し
        "\r\n"                                     // 10: 空行
        "　｜吾輩《わがはい》は猫である。{name} は置き換えない\r\n"   // 11
        "［＃改ページ］\r\n"                        // 12: 注記だけの行
        "［＃地から２字上げ］署名\r\n";             // 13
    Value ov = Value::makeMap();
    ov.set("format", Value::makeString("text"));
    ov.set("writing", Value::makeString("vertical"));
    Converter conv({}, ".", ov);
    conv.convert(text::encodeText(utf8, text::TextEncoding::ShiftJis));
    REQUIRE(conv.sourceEncoding().has_value());
    CHECK(*conv.sourceEncoding() == text::TextEncoding::ShiftJis);
    CHECK(conv.options().title == "題名");
    CHECK(conv.options().author == "著者");

    const auto heads = blocksOf<block::HeadingBlock>(conv.flow());
    REQUIRE(heads.size() == 1);
    CHECK(text8(heads[0]->para) == "第一章");
    CHECK(heads[0]->level == 1);
    const auto spacers = blocksOf<block::SpacerBlock>(conv.flow());
    CHECK(spacers.size() == 1);
    const auto paras = blocksOf<block::ParagraphBlock>(conv.flow());
    // 題（題名・著者）の 2 段落＋本文 2 段落
    REQUIRE(paras.size() == 4);
    const block::ParagraphBlock& body = *paras[2];
    CHECK(text8(body.para) == "　吾輩は猫である。{name} は置き換えない");
    CHECK(body.para.annotations.size() >= 1);
    const block::ParagraphBlock& sign = *paras[3];
    CHECK(sign.block.breakBefore == block::BreakKind::Page);
    CHECK(sign.para.style.align == Align::End);
    CHECK(sign.block.endIndent == doctest::Approx(2 * conv.options().size));

    // 行範囲: ブロックごとに元の行
    REQUIRE(conv.sourceRanges().size() == conv.flow().blocks.size());
    const auto& src = conv.sourceRanges();
    CHECK(src[src.size() - 1].begin == 13);
    CHECK(src[src.size() - 2].begin == 11);

    const std::vector<page::Page> pages = conv.layout();
    CHECK(pages.size() == 2);
    for (const auto& w : conv.warnings()) CHECK_MESSAGE(w.find("name") == std::string::npos, w);

    // plain: 記法を読まない
    Value pov = Value::makeMap();
    pov.set("format", Value::makeString("plain"));
    Converter plain({}, ".", pov);
    plain.convert("｜吾輩《わがはい》\n\n［＃改ページ］\n");
    const auto pp = blocksOf<block::ParagraphBlock>(plain.flow());
    REQUIRE(pp.size() == 2);
    CHECK(text8(pp[0]->para) == "｜吾輩《わがはい》");
    CHECK(pp[0]->para.annotations.empty());
    CHECK(*plain.sourceEncoding() == text::TextEncoding::Utf8);
    plain.convert("一\r二\r\n三\n");   // 改行は CR・CR LF・LF のどれでも
    CHECK(blocksOf<block::ParagraphBlock>(plain.flow()).size() == 3);

    // 文書全体の言語
    Converter lang({}, ".", ov);
    lang.convert("\n［＃言語 en］\nHello\n");
    CHECK(lang.options().lang == "en");
    CHECK(blocksOf<block::ParagraphBlock>(lang.flow()).size() == 1);
}

TEST_CASE("md: ルビ・傍点の記法はテキストの記法と同じ規則") {
    if (!haveFonts()) return;
    Converter conv;
    conv.convert("｜《ではない》と《《傍点》》と漢字《かんじ》と｜ひら《ルビ》と{親|おや}\n\n"
                 "一二三四五六七八九十一二三四五六七八九十一二《ながい》\n");
    const auto paras = blocksOf<block::ParagraphBlock>(conv.flow());
    REQUIRE(paras.size() == 2);
    CHECK(text8(paras[0]->para) == "《ではない》と傍点と漢字とひらと親");
    int ruby = 0, emph = 0;
    for (const auto& a : paras[0]->para.annotations) {
        if (a.type == inl::AnnotationType::Ruby) ++ruby;
        if (a.type == inl::AnnotationType::Emphasis) ++emph;
    }
    CHECK(ruby == 3);
    CHECK(emph == 1);
    // 22 字の漢字の続き: ルビは末尾の 20 字に付く
    REQUIRE(paras[1]->para.annotations.size() == 1);
    CHECK(paras[1]->para.annotations[0].start == 2);
    CHECK(paras[1]->para.annotations[0].end == 22);
}
