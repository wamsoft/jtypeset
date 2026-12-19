// テキストの記法（notation）: ルビ・傍点・青空文庫の注記・行をまたぐ状態（仕様は docs/text-notation.md）
#include <doctest/doctest.h>

#include <string>

#include "typeset/notation/notation.hpp"
#include "typeset/text/utf.hpp"

using namespace typeset;
using namespace typeset::notation;

namespace {
std::u16string U(const std::string& s) { return text::utf8ToUtf16(s); }

Line parse(const std::string& s, Options o = {}) {
    State st;
    return parseLine(s, st, o, true);
}

const inl::Annotation* find(const Line& l, inl::AnnotationType t, size_t i = 0) {
    for (const auto& a : l.annotations)
        if (a.type == t && i-- == 0) return &a;
    return nullptr;
}
size_t count(const Line& l, inl::AnnotationType t) {
    size_t n = 0;
    for (const auto& a : l.annotations) n += a.type == t;
    return n;
}
} // namespace

TEST_CASE("記法: ルビ（｜あり・なし・半角・エスケープ）") {
    {
        const Line l = parse("｜青い空《あおいそら》と漢字《かんじ》と|ABC《えーびーしー》");
        CHECK(l.text == U("青い空と漢字とABC"));
        REQUIRE(count(l, inl::AnnotationType::Ruby) == 3);
        const auto* r0 = find(l, inl::AnnotationType::Ruby, 0);
        CHECK(r0->start == 0);
        CHECK(r0->end == 3);
        CHECK(r0->text == U("あおいそら"));
        const auto* r1 = find(l, inl::AnnotationType::Ruby, 1);
        CHECK(r1->start == 4);   // 「と」の後の漢字だけ
        CHECK(r1->end == 6);
        const auto* r2 = find(l, inl::AnnotationType::Ruby, 2);
        CHECK(r2->start == 7);
        CHECK(r2->end == 10);
    }
    // 々〆〇ヶ仝〻 も漢字の続き。かなの後ろには付かない
    {
        const Line l = parse("時々《ときどき》と仝《どう》とかな《かな》");
        CHECK(l.text == U("時々と仝とかな《かな》"));
        CHECK(count(l, inl::AnnotationType::Ruby) == 2);
    }
    // ｜《 は 《 をそのまま。｜ の親文字が 20 字を超えるとルビにせず ｜ を残す。漢字の続きは末尾 20 字に付ける
    {
        const Line l = parse("｜《書名》と｜一二三四五六七八九十一二三四五六七八九十一《ながい》");
        CHECK(l.text.substr(0, 6) == U("《書名》と｜"));
        const auto* r = find(l, inl::AnnotationType::Ruby);
        REQUIRE(r);
        CHECK(r->end - r->start == 20);
        CHECK(r->end == l.text.size());
    }
    {
        const Line l = parse("｜ひらがな二十一字をこえるとながすぎるのでルビにならない《るび》");
        CHECK(count(l, inl::AnnotationType::Ruby) == 0);
    }
}

TEST_CASE("記法: 《《傍点》》") {
    const Line l = parse("これは《《大事》》です");
    CHECK(l.text == U("これは大事です"));
    const auto* e = find(l, inl::AnnotationType::Emphasis);
    REQUIRE(e);
    CHECK(e->start == 3);
    CHECK(e->end == 5);
    CHECK(e->mark == inl::EmphasisMark::Sesame);
}

TEST_CASE("記法: 元の位置と色付けの範囲") {
    const std::string src = "｜空《そら》だ";
    const Line l = parse(src);
    CHECK(l.text == U("空だ"));
    REQUIRE(l.sourceOfUnit.size() == 3);
    CHECK(l.sourceOfUnit[0] == 3);           // ｜ の後ろ（3 バイト）
    CHECK(l.sourceOfUnit[1] == 3 + 3 + 3 + 6 + 3);   // 空《そら》の後ろ
    CHECK(l.sourceOfUnit[2] == src.size());
    CHECK(l.unitOfSource(0) == 0);           // ｜ の上は次の本文の字
    CHECK(l.unitOfSource(static_cast<uint32_t>(src.size())) == 2);
    bool ruby = false;
    for (const auto& m : l.markup)
        if (m.kind == MarkupKind::Ruby) ruby = (m.begin == 9 && m.end == 15);
    CHECK(ruby);
}

TEST_CASE("記法: 言語（範囲・文書全体・英字の自動）") {
    const Line l = parse("日本語で［＃言語 zh］汉语［＃言語終わり］と English words.");
    CHECK(l.text == U("日本語で汉语と English words."));
    REQUIRE(l.languages.size() == 1);
    CHECK(l.languages[0].language == "zh");
    CHECK(l.languages[0].start == 4);
    CHECK(l.languages[0].end == 6);
    const auto runs = languageRuns(l, "en");
    bool en = false;
    for (const auto& r : runs)
        if (r.language == "en") en = l.text.substr(r.start, r.end - r.start) == U("English words.");
    CHECK(en);

    CHECK(documentLanguage("［＃言語 en-US］") == std::optional<std::string>("en-US"));
    CHECK(documentLanguage("　［＃言語：fr］ ") == std::optional<std::string>("fr"));
    CHECK_FALSE(documentLanguage("［＃言語 en］本文").has_value());
    CHECK_FALSE(documentLanguage("本文").has_value());
    // 文書の言語の行は表示しない
    CHECK(parse("［＃言語 en］").role == LineRole::Hidden);
}

TEST_CASE("記法: 縦中横（自動・注記）") {
    Options v;
    v.vertical = true;
    {
        const Line l = parse("12月25日、2026年と!?と!!!", v);
        CHECK(count(l, inl::AnnotationType::TateChuYoko) == 3);   // 12・25・!?（2026 と !!! は付けない）
    }
    {
        const Line l = parse("第123［＃「123」は縦中横］話", v);
        REQUIRE(count(l, inl::AnnotationType::TateChuYoko) == 1);
        CHECK(find(l, inl::AnnotationType::TateChuYoko)->end - find(l, inl::AnnotationType::TateChuYoko)->start == 3);
    }
    // 横書きでは縦中横を付けない
    CHECK(count(parse("12月［＃「12」は縦中横］"), inl::AnnotationType::TateChuYoko) == 0);
}

TEST_CASE("記法: 青空文庫の傍点・傍線・太字・ルビの注記") {
    {
        const Line l = parse("責任［＃「責任」に白丸傍点］と義務［＃「義務」の左に傍点］");
        CHECK(l.text == U("責任と義務"));
        REQUIRE(count(l, inl::AnnotationType::Emphasis) == 2);
        CHECK(find(l, inl::AnnotationType::Emphasis, 0)->mark == inl::EmphasisMark::OpenCircle);
        CHECK(find(l, inl::AnnotationType::Emphasis, 1)->oppositeSide);
    }
    {
        // 同じ文字列が前にもあるときは、注記に最も近いもの
        const Line l = parse("あいうあい［＃「あい」にばつ傍点］");
        const auto* e = find(l, inl::AnnotationType::Emphasis);
        REQUIRE(e);
        CHECK(e->start == 3);
        CHECK(e->mark == inl::EmphasisMark::Cross);
    }
    {
        const Line l = parse("［＃傍点］大事［＃傍点終わり］と［＃太字］強く［＃太字終わり］と［＃波線］線");
        CHECK(l.text == U("大事と強くと線"));
        CHECK(count(l, inl::AnnotationType::Emphasis) == 1);
        REQUIRE(l.styles.size() == 2);
        CHECK(l.styles[0].style == SpanStyle::Bold);
        CHECK(l.styles[1].style == SpanStyle::Sideline);
        CHECK(l.styles[1].end == l.text.size());   // 終わりが無ければ行末まで
    }
    {
        const Line l = parse("武蔵［＃「武蔵」に「むさし」のルビ］");
        const auto* r = find(l, inl::AnnotationType::Ruby);
        REQUIRE(r);
        CHECK(r->text == U("むさし"));
    }
    // 指す文字列が無い注記・読めない注記は表示しないだけ
    {
        const Line l = parse("本文［＃「無い」に傍点］［＃知らない注記］です");
        CHECK(l.text == U("本文です"));
        CHECK(l.annotations.empty());
    }
    // aozora = false なら ［＃…］ はそのまま（言語は読む）
    {
        Options o;
        o.aozora = false;
        const Line l = parse("［＃改ページ］", o);
        CHECK(l.text == U("［＃改ページ］"));
        CHECK_FALSE(l.pageBreakBefore);
    }
}

TEST_CASE("記法: 見出し・改ページ・外字") {
    {
        const Line l = parse("第一章［＃「第一章」は大見出し］");
        CHECK(l.role == LineRole::Heading);
        CHECK(l.headingLevel == 1);
        CHECK(l.text == U("第一章"));
    }
    {
        const Line l = parse("［＃中見出し］二［＃中見出し終わり］");
        CHECK(l.role == LineRole::Heading);
        CHECK(l.headingLevel == 2);
    }
    {
        const Line l = parse("［＃改ページ］");
        CHECK(l.role == LineRole::Hidden);
        CHECK(l.pageBreakBefore);
    }
    {
        const Line l = parse("※［＃「口＋世」、U+546D、123-4］と※［＃「てへん＋劣」、第3水準1-84-77］");
        CHECK(l.text == U("\xE5\x91\xAD" "と※"));   // 呭 と、符号位置の無いものは ※
    }
    CHECK(parse("").role == LineRole::Blank);
    CHECK(parse("　 ").role == LineRole::Blank);
}

TEST_CASE("記法: 字下げ・地付きは行をまたぐ") {
    State st;
    const Line a = parseLine("［＃ここから２字下げ、折り返して３字下げ］", st, {});
    CHECK(a.role == LineRole::Hidden);
    CHECK(st.indent);
    const Line b = parseLine("本文", st, {});
    CHECK(b.indentEm == 2.0f);
    CHECK(b.wrapIndentEm == 3.0f);
    const Line c = parseLine("［＃５字下げ］その行だけ", st, {});
    CHECK(c.indentEm == 5.0f);
    const Line d = parseLine("［＃ここで字下げ終わり］", st, {});
    CHECK(d.role == LineRole::Hidden);
    CHECK_FALSE(st.indent);
    const Line e = parseLine("戻る", st, {});
    CHECK(e.indentEm == 0.0f);

    const Line f = parseLine("［＃地付き］署名", st, {});
    CHECK(f.endAlignEm == std::optional<float>(0.0f));
    const Line g = parseLine("［＃地から２字上げ］日付", st, {});
    CHECK(g.endAlignEm == std::optional<float>(2.0f));

    State s2;
    parseLine("［＃ここから太字］", s2, {});
    const Line h = parseLine("太い", s2, {});
    REQUIRE(h.styles.size() == 1);
    CHECK(h.styles[0].style == SpanStyle::Bold);
    State before = s2;
    parseLine("［＃ここで太字終わり］", s2, {});
    CHECK(s2 != before);
    CHECK(s2 == State{});
}
