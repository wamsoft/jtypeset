/**
 * test_mermaid.cpp — mermaid ハンドラ（解析・層状配置・シーケンス図・描画）
 *
 * レイアウトはフォントを使わない固定幅の測りで検算する（ノードが重ならない、線の端がノードの枠に乗る、
 * 層の順序が流れの向きに並ぶ、ラベルがノードに重ならない）。描画はフォントがあるときだけ。
 */

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <variant>

#include "mermaid_handler.hpp"
#include "mermaid_diagrams.hpp"
#include "mermaid_model.hpp"
#include "typeset/backend/raster.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/page/page.hpp"

using namespace typeset;
using namespace typeset::handlers::mermaid;

namespace {

/// 1 字 6pt、1 行 12pt の固定幅
Size fixedMeasure(const std::u16string& s) {
    float w = 0.0f;
    const auto lines = splitLines(s);
    for (const auto& l : lines) w = std::max(w, 6.0f * static_cast<float>(l.size()));
    return Size{w, 12.0f * static_cast<float>(lines.size())};
}

bool overlaps(const Rect& a, const Rect& b, float eps = 0.01f) {
    return a.x + eps < b.right() && b.x + eps < a.right() && a.y + eps < b.bottom() && b.y + eps < a.bottom();
}

float distToSegment(Point p, Point a, Point b) {
    const float vx = b.x - a.x, vy = b.y - a.y;
    const float l2 = vx * vx + vy * vy;
    float t = l2 > 0.0f ? ((p.x - a.x) * vx + (p.y - a.y) * vy) / l2 : 0.0f;
    t = std::max(0.0f, std::min(1.0f, t));
    const float dx = a.x + vx * t - p.x, dy = a.y + vy * t - p.y;
    return std::sqrt(dx * dx + dy * dy);
}

float distToOutline(NodeShape shape, const Rect& box, Point p) {
    const auto poly = nodeOutline(shape, box, 256);
    float best = 1e9f;
    for (size_t k = 0; k < poly.size(); ++k) best = std::min(best, distToSegment(p, poly[k], poly[(k + 1) % poly.size()]));
    return best;
}

Point center(const Rect& r) { return Point{r.x + r.w * 0.5f, r.y + r.h * 0.5f}; }

float distToRect(const Rect& r, Point p) {
    const Point a{r.x, r.y}, b{r.right(), r.y}, c{r.right(), r.bottom()}, d{r.x, r.bottom()};
    return std::min({distToSegment(p, a, b), distToSegment(p, b, c), distToSegment(p, c, d), distToSegment(p, d, a)});
}

bool contains(const Rect& outer, const Rect& inner, float eps = 0.01f) {
    return inner.x >= outer.x - eps && inner.y >= outer.y - eps && inner.right() <= outer.right() + eps &&
           inner.bottom() <= outer.bottom() + eps;
}

/// node / cluster k が cluster anc の中か
bool inside(const Flowchart& c, int k, int anc) {
    for (; k >= 0; k = c.clusters[k].parent)
        if (k == anc) return true;
    return false;
}

/// subgraph の枠の検算: 中のノード・子の枠・見出しは枠の中、外のノードと兄弟の枠は重ならない
void checkClusters(const Flowchart& c, const FlowLayout& lay) {
    REQUIRE(lay.clusters.size() == c.clusters.size());
    for (size_t k = 0; k < c.clusters.size(); ++k) {
        const PlacedCluster& pc = lay.clusters[k];
        if (pc.empty) continue;
        INFO("cluster " << k);
        CHECK(contains(pc.box, pc.labelBox));
        for (size_t i = 0; i < c.nodes.size(); ++i) {
            INFO("node " << i);
            if (inside(c, c.nodes[i].cluster, static_cast<int>(k))) {
                CHECK(contains(pc.box, lay.nodes[i].box));
                CHECK_FALSE(overlaps(pc.labelBox, lay.nodes[i].box));
            } else {
                CHECK_FALSE(overlaps(pc.box, lay.nodes[i].box));
            }
        }
        for (size_t j = 0; j < c.clusters.size(); ++j) {
            if (j == k || lay.clusters[j].empty) continue;
            INFO("vs cluster " << j);
            if (inside(c, static_cast<int>(j), static_cast<int>(k))) CHECK(contains(pc.box, lay.clusters[j].box));
            else if (!inside(c, static_cast<int>(k), static_cast<int>(j))) CHECK_FALSE(overlaps(pc.box, lay.clusters[j].box));
        }
    }
}

/// レイアウトの共通の検算
void checkFlowLayout(const Flowchart& c, const FlowLayout& lay) {
    REQUIRE(lay.nodes.size() == c.nodes.size());
    REQUIRE(lay.edges.size() == c.edges.size());
    // ノードどうしが重ならない
    for (size_t i = 0; i < lay.nodes.size(); ++i)
        for (size_t j = i + 1; j < lay.nodes.size(); ++j) {
            INFO("nodes " << i << " / " << j);
            CHECK_FALSE(overlaps(lay.nodes[i].box, lay.nodes[j].box));
        }
    for (size_t e = 0; e < c.edges.size(); ++e) {
        const PlacedEdge& pe = lay.edges[e];
        const FlowEdge& ed = c.edges[e];
        REQUIRE(pe.points.size() >= 2);
        INFO("edge " << e);
        // 線の端がノードの枠に乗る（subgraph への線は subgraph の枠に）
        if (ed.fromCluster >= 0)
            CHECK(distToRect(lay.clusters[ed.fromCluster].box, pe.points.front()) < 0.05f);
        else
            CHECK(distToOutline(c.nodes[ed.from].shape, lay.nodes[ed.from].box, pe.points.front()) < 0.05f);
        if (ed.toCluster >= 0)
            CHECK(distToRect(lay.clusters[ed.toCluster].box, pe.points.back()) < 0.05f);
        else
            CHECK(distToOutline(c.nodes[ed.to].shape, lay.nodes[ed.to].box, pe.points.back()) < 0.05f);
        // ラベルはどのノードにも重ならない
        if (pe.hasLabel)
            for (const PlacedNode& n : lay.nodes) CHECK_FALSE(overlaps(pe.labelBox, n.box));
    }
    // 全体の箱に収まる
    for (const PlacedNode& n : lay.nodes) {
        CHECK(n.box.x >= 0.0f);
        CHECK(n.box.y >= 0.0f);
        CHECK(n.box.right() <= lay.size.w + 0.01f);
        CHECK(n.box.bottom() <= lay.size.h + 0.01f);
    }
}

} // namespace

TEST_CASE("mermaid: diagramKind") {
    CHECK(diagramKind(u"%% c\n\ngraph TD\nA-->B") == "flowchart");
    CHECK(diagramKind(u"flowchart LR\n") == "flowchart");
    CHECK(diagramKind(u"sequenceDiagram\nA->>B: hi") == "sequence");
    CHECK(diagramKind(u"classDiagram\n") == "class");
    CHECK(diagramKind(u"journey\n") == "");
}

TEST_CASE("mermaid: flowchart の解析") {
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"flowchart LR\n"
                           u"  %% コメント\n"
                           u"  A[四角] --> B(角丸) --- C([競技場])\n"
                           u"  C -.-> D((円)); D ==> E{菱形}\n"
                           u"  E -->|はい| F[[副処理]]\n"
                           u"  E -- いいえ --> G[(DB)]\n"
                           u"  G -. 点線 .-> H{{六角}}\n"
                           u"  H & F ---> I>旗]:::warn\n"
                           u"  I --o J[/平行/] --x K[\\逆\\]\n"
                           u"  K <--> L[\"引用 [括弧] も\"]\n"
                           u"  L ~~~ A\n"
                           u"  classDef warn fill:#f96\n",
                           c, err));
    CHECK(err.empty());
    CHECK(c.dir == FlowDir::LR);
    REQUIRE(c.nodes.size() == 12);
    CHECK(c.nodes[0].label == u"四角");
    CHECK(c.nodes[1].shape == NodeShape::Round);
    CHECK(c.nodes[2].shape == NodeShape::Stadium);
    CHECK(c.nodes[3].shape == NodeShape::Circle);
    CHECK(c.nodes[4].shape == NodeShape::Diamond);
    CHECK(c.nodes[5].shape == NodeShape::Subroutine);
    CHECK(c.nodes[6].shape == NodeShape::Cylinder);
    CHECK(c.nodes[7].shape == NodeShape::Hexagon);
    CHECK(c.nodes[8].shape == NodeShape::Flag);
    CHECK(c.nodes[9].shape == NodeShape::Parallelogram);
    CHECK(c.nodes[10].shape == NodeShape::ParallelogramAlt);
    CHECK(c.nodes[11].label == u"引用 [括弧] も");

    REQUIRE(c.edges.size() == 13);
    CHECK(c.edges[0].headEnd == EdgeHead::Arrow);
    CHECK(c.edges[1].headEnd == EdgeHead::None);
    CHECK(c.edges[2].style == LineStyle::Dotted);
    CHECK(c.edges[3].style == LineStyle::Thick);
    CHECK(c.edges[4].label == u"はい");
    CHECK(c.edges[5].label == u"いいえ");
    CHECK(c.edges[5].headEnd == EdgeHead::Arrow);
    CHECK(c.edges[6].label == u"点線");
    CHECK(c.edges[6].style == LineStyle::Dotted);
    // H & F ---> I は 2 本、長さ 2
    CHECK(c.edges[7].from == 7);
    CHECK(c.edges[8].from == 5);
    CHECK(c.edges[7].length == 2);
    CHECK(c.edges[9].headEnd == EdgeHead::Circle);
    CHECK(c.edges[10].headEnd == EdgeHead::Cross);
    CHECK(c.edges[11].headStart == EdgeHead::Arrow);
    CHECK(c.edges[11].headEnd == EdgeHead::Arrow);
    CHECK(c.edges[12].style == LineStyle::Invisible);

    Flowchart bad;
    CHECK_FALSE(parseFlowchart(u"graph TD\nA[開いたまま --> B", bad, err));
    CHECK(err.find("line 2") != std::string::npos);
}

TEST_CASE("mermaid: 層状配置（TB）— 重ならない・端が枠の上・層の順") {
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"graph TD\n"
                           u"A[開始] --> B{判定}\n"
                           u"B -->|はい| C[処理 1]\n"
                           u"B -->|いいえ| D((円))\n"
                           u"C --> E([終了])\n"
                           u"D --> E\n"
                           u"A --> E\n",
                           c, err));
    const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(c, lay);
    // 辺の向きに上から下へ（閉路が無いので反転なし）
    for (size_t e = 0; e < c.edges.size(); ++e) {
        CHECK_FALSE(lay.edges[e].reversed);
        CHECK(lay.nodes[c.edges[e].from].box.bottom() < lay.nodes[c.edges[e].to].box.y);
        CHECK(lay.nodes[c.edges[e].from].rank < lay.nodes[c.edges[e].to].rank);
    }
    // C と D は同じ層で、左右に並ぶ
    CHECK(lay.nodes[2].rank == lay.nodes[3].rank);
    CHECK(lay.crossings == 0);
    // ラベルは辺の中ほど（両端のノードの間）にある
    const PlacedEdge& yes = lay.edges[1];
    REQUIRE(yes.hasLabel);
    CHECK(yes.labelBox.y > lay.nodes[1].box.bottom());
    CHECK(yes.labelBox.bottom() < lay.nodes[2].box.y);
}

TEST_CASE("mermaid: 向き LR / RL / BT") {
    const char16_t* body = u"A[一] --> B[二] --> C[三]\nA --> C\n";
    struct Case { const char16_t* head; FlowDir dir; };
    for (const Case& k : {Case{u"graph LR\n", FlowDir::LR}, Case{u"graph RL\n", FlowDir::RL},
                          Case{u"graph BT\n", FlowDir::BT}, Case{u"graph TB\n", FlowDir::TB}}) {
        Flowchart c;
        std::string err;
        REQUIRE(parseFlowchart(std::u16string(k.head) + body, c, err));
        CHECK(c.dir == k.dir);
        const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
        checkFlowLayout(c, lay);
        const Point a = center(lay.nodes[0].box), b = center(lay.nodes[1].box), cc = center(lay.nodes[2].box);
        switch (k.dir) {
        case FlowDir::LR: CHECK(a.x < b.x); CHECK(b.x < cc.x); break;
        case FlowDir::RL: CHECK(a.x > b.x); CHECK(b.x > cc.x); break;
        case FlowDir::BT: CHECK(a.y > b.y); CHECK(b.y > cc.y); break;
        case FlowDir::TB: CHECK(a.y < b.y); CHECK(b.y < cc.y); break;
        }
    }
}

TEST_CASE("mermaid: 閉路と自己ループ") {
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"graph TD\nA --> B --> C --> A\nB --> B\nC -->|戻る| C\n", c, err));
    const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(c, lay);
    int reversed = 0;
    for (const PlacedEdge& e : lay.edges) reversed += e.reversed ? 1 : 0;
    CHECK(reversed == 1);
    CHECK(lay.edges[3].selfLoop);
    CHECK(lay.edges[4].selfLoop);
    // 3 つとも別の層
    CHECK(lay.nodes[0].rank != lay.nodes[1].rank);
    CHECK(lay.nodes[1].rank != lay.nodes[2].rank);
    CHECK(lay.nodes[0].rank != lay.nodes[2].rank);
}

TEST_CASE("mermaid: 交差削減（交差のない二部グラフは 0）") {
    // 定義順のままだと交差する並べ方
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"graph TD\n"
                           u"A --> X\nB --> Y\nC --> Z\n"
                           u"A --> P\nB --> Q\nC --> R\n"
                           u"Z --> S\nX --> T\nY --> U\nT --> V\nS --> V\n",
                           c, err));
    const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(c, lay);
    CHECK(lay.crossings == 0);
}

TEST_CASE("mermaid: sequenceDiagram の解析と配置") {
    SequenceDiagram d;
    std::string err;
    REQUIRE(parseSequence(u"sequenceDiagram\n"
                          u"  autonumber\n"
                          u"  participant A as アリス\n"
                          u"  actor B as ボブ\n"
                          u"  A->>+B: こんにちは、長めのメッセージ\n"
                          u"  B-->>-A: どうも\n"
                          u"  loop 毎分\n"
                          u"    A->>A: 自分宛て\n"
                          u"  end\n"
                          u"  Note right of B: 右の注記\n"
                          u"  Note over A,B: 両方にまたがる\n"
                          u"  alt 成功\n"
                          u"    A-xC: 新しい参加者\n"
                          u"  else 失敗\n"
                          u"    C--)A: 非同期\n"
                          u"  end\n",
                          d, err));
    REQUIRE(d.participants.size() == 3);
    CHECK(d.participants[0].label == u"アリス");
    CHECK(d.participants[1].actor);
    CHECK(d.autonumber);
    CHECK(d.events[0].activate == 1);
    CHECK(d.events[1].line == SeqLine::Dotted);
    CHECK(d.events[1].activate == -1);

    const SequenceLayout lay = layoutSequence(d, fixedMeasure, SeqLayoutOptions{10.0f});
    // 参加者は左から順、箱は重ならない
    for (size_t i = 1; i < lay.participants.size(); ++i) {
        CHECK(lay.participants[i - 1].x < lay.participants[i].x);
        CHECK(lay.participants[i - 1].top.right() < lay.participants[i].top.x);
    }
    // メッセージは上から順に、生命線の間に収まる
    REQUIRE(lay.messages.size() == 5);
    for (size_t k = 1; k < lay.messages.size(); ++k) CHECK(lay.messages[k - 1].end.y < lay.messages[k].start.y);
    for (const SeqPlacedMessage& m : lay.messages) {
        CHECK(m.start.y > lay.lifelineTop);
        CHECK(m.end.y < lay.lifelineBottom);
        if (!m.self) CHECK(m.textSize.w < std::fabs(m.end.x - m.start.x));
        CHECK(m.number > 0);
    }
    // 活性化の箱が 1 つ（A->>+B … B-->>-A）
    REQUIRE(lay.activations.size() == 1);
    CHECK(lay.activations[0].participant == 1);
    // 枠は中のメッセージを含む
    REQUIRE(lay.frames.size() == 2);
    for (const SeqPlacedFrame& f : lay.frames) {
        for (const SeqPlacedMessage& m : lay.messages) {
            if (m.event > f.start && m.start.y > f.box.y && m.start.y < f.box.bottom()) {
                CHECK(m.start.x >= f.box.x);
                CHECK(m.end.x <= f.box.right());
            }
        }
    }
    CHECK(lay.frames[1].sections.size() == 1);
    // 注記は重ならない
    REQUIRE(lay.notes.size() == 2);
    CHECK_FALSE(overlaps(lay.notes[0].box, lay.notes[1].box));
    CHECK(lay.size.w > 0.0f);
    CHECK(lay.size.h > 0.0f);
}

TEST_CASE("mermaid: ハンドラで描く（フォントがあれば）") {
    font::FontSet fonts;
    if (!fonts.loadFile("data/NotoSansJP-Regular.otf", "sans-ja")) {
        MESSAGE("font not found; skipped");
        return;
    }
    handlers::MermaidOptions mo;
    mo.family = {"sans-ja"};
    for (const char16_t* src : {u"graph LR\nA[入力] -->|測る| B{層状配置} -.-> C((出力))\nB ==> D[(保存)]\n",
                                u"sequenceDiagram\nA->>B: やあ\nNote over A,B: 注記\nB-->>A: 返事\n"}) {
        const obj::ObjectResult r = handlers::renderMermaid(fonts, src, 10.0f, mo);
        REQUIRE(r.ok());
        int glyphs = 0, paths = 0;
        for (const dl::Item& it : r.items) {
            if (const auto* g = std::get_if<dl::GlyphRun>(&it)) {
                glyphs += static_cast<int>(g->glyphs.size());
                for (const dl::Glyph& gl : g->glyphs) {
                    CHECK(gl.pos.x >= 0.0f);
                    CHECK(gl.pos.x <= r.size.w);
                    CHECK(gl.pos.y >= 0.0f);
                    CHECK(gl.pos.y <= r.size.h);
                }
            } else if (const auto* p = std::get_if<dl::PathItem>(&it)) {
                ++paths;
                for (const Point& q : p->path.pts) {
                    CHECK(q.x >= -0.01f);
                    CHECK(q.x <= r.size.w + 0.01f);
                    CHECK(q.y >= -0.01f);
                    CHECK(q.y <= r.size.h + 0.01f);
                }
            }
        }
        CHECK(glyphs > 4);
        CHECK(paths > 3);
        CHECK_FALSE(r.fonts.empty());
    }
    const obj::ObjectResult bad = handlers::renderMermaid(fonts, u"journey\ntitle x\n", 10.0f, mo);
    CHECK_FALSE(bad.ok());
    CHECK(bad.error.find("unsupported") != std::string::npos);

    // Flow に置く（ObjectRegistry 経由）
    obj::ObjectRegistry reg;
    reg.add("mermaid", handlers::makeMermaidHandler(fonts, mo));
    TextStyle body;
    body.font.family = {"sans-ja"};
    block::Flow flow;
    flow.addObject("mermaid", u"graph TD\nA --> B", body);
    page::PageSequence seq;
    seq.master.size = page::paper::A5;
    page::FlowLayoutOptions o;
    o.objects = &reg;
    page::FlowLayouter layouter(fonts);
    const auto pages = layouter.layout(flow, seq, o);
    REQUIRE(pages.size() == 1);
    CHECK(reg.errors().empty());
}

TEST_CASE("mermaid: subgraph の解析") {
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"flowchart TB\n"
                           u"  X --> A\n"
                           u"  subgraph one [第一段]\n"
                           u"    A[入口] --> B\n"
                           u"    subgraph inner[\"内側 \\[2\\]\"]\n"
                           u"      C --> D\n"
                           u"    end\n"
                           u"  end\n"
                           u"  subgraph 空白を含む見出し\n"
                           u"    E\n"
                           u"  end\n"
                           u"  one --> two\n"
                           u"  subgraph two\n"
                           u"    F --> G\n"
                           u"  end\n"
                           u"  B --> one\n",
                           c, err));
    REQUIRE(c.clusters.size() == 4);
    CHECK(c.clusters[0].id == u"one");
    CHECK(c.clusters[0].label == u"第一段");
    CHECK(c.clusters[1].parent == 0);
    CHECK(c.clusters[2].label == u"空白を含む見出し");
    CHECK(c.clusters[3].id == u"two");
    // X は最上位、A は最上位で先に出たが subgraph の中で触れたので one に移る
    auto node = [&](const char16_t* id) {
        for (size_t i = 0; i < c.nodes.size(); ++i)
            if (c.nodes[i].id == id) return static_cast<int>(i);
        return -1;
    };
    CHECK(c.nodes[node(u"X")].cluster == -1);
    CHECK(c.nodes[node(u"A")].cluster == 0);
    CHECK(c.nodes[node(u"C")].cluster == 1);
    CHECK(c.nodes[node(u"E")].cluster == 2);
    // one --> two は subgraph どうしの線。one / two という名のノードは残らない
    CHECK(node(u"one") < 0);
    CHECK(node(u"two") < 0);
    bool found = false;
    for (const FlowEdge& e : c.edges)
        if (e.fromCluster == 0 && e.toCluster == 3) found = true;
    CHECK(found);
    // B --> one は自分の subgraph への線なので落とす
    for (const FlowEdge& e : c.edges) CHECK_FALSE((e.from == node(u"B") && e.toCluster == 0));

    Flowchart bad;
    CHECK_FALSE(parseFlowchart(u"graph TD\nA --> B\nend\n", bad, err));
}

TEST_CASE("mermaid: subgraph の層状配置（4 方向）") {
    const char16_t* body = u"  start([開始]) --> a1\n"
                           u"  subgraph s1 [前処理]\n"
                           u"    a1[読む] --> a2[解析する]\n"
                           u"    subgraph s1x [内側]\n"
                           u"      a2 --> a3{判定}\n"
                           u"    end\n"
                           u"  end\n"
                           u"  subgraph s2 [後処理]\n"
                           u"    b1[整える] --> b2[(保存)]\n"
                           u"  end\n"
                           u"  a3 -->|OK| b1\n"
                           u"  a3 -->|NG| x[捨てる]\n"
                           u"  s2 --> fin((終了))\n"
                           u"  start --> b2\n";
    for (const char16_t* head : {u"flowchart TB\n", u"flowchart LR\n", u"flowchart BT\n", u"flowchart RL\n"}) {
        INFO("head " << (head[10] == u'T' ? "TB" : head[10] == u'L' ? "LR" : head[10] == u'B' ? "BT" : "RL"));
        Flowchart c;
        std::string err;
        REQUIRE(parseFlowchart(std::u16string(head) + body, c, err));
        REQUIRE(c.clusters.size() == 3);
        const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
        checkFlowLayout(c, lay);
        checkClusters(c, lay);
        for (const PlacedCluster& pc : lay.clusters) CHECK_FALSE(pc.empty);
    }
}

TEST_CASE("mermaid: subgraph をハンドラで描く（フォントがあれば）") {
    font::FontSet fonts;
    if (!fonts.loadFile("data/NotoSansJP-Regular.otf", "sans-ja")) {
        MESSAGE("font not found; skipped");
        return;
    }
    handlers::MermaidOptions mo;
    mo.family = {"sans-ja"};
    const obj::ObjectResult r = handlers::renderMermaid(
        fonts, u"graph TD\nsubgraph g[グループ]\nA --> B\nend\nB --> C\n", 10.0f, mo);
    REQUIRE(r.ok());
    int fills = 0;
    for (const dl::Item& it : r.items)
        if (const auto* p = std::get_if<dl::PathItem>(&it))
            if (p->fill) ++fills;
    CHECK(fills >= 4);   // 枠 + ノード 3 つ
}

TEST_CASE("mermaid: classDef / class / style / linkStyle") {
    CHECK(parseCssColor(u"#f9f") == Color{0xFF, 0x99, 0xFF, 255});
    CHECK(parseCssColor(u"#12345678") == Color{0x12, 0x34, 0x56, 0x78});
    CHECK(parseCssColor(u"rgb(10, 20, 30)") == Color{10, 20, 30, 255});
    CHECK(parseCssColor(u"rgba(10,20,30,0.5)")->a == 128);
    CHECK(parseCssColor(u"Red") == Color{255, 0, 0, 255});
    CHECK(parseCssColor(u"none")->a == 0);
    CHECK_FALSE(parseCssColor(u"#12").has_value());
    CHECK_FALSE(parseCssColor(u"nosuchcolor").has_value());

    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"graph TD\n"
                           u"  A:::warn --> B\n"
                           u"  B --> C\n"
                           u"  subgraph S [枠]\n"
                           u"    D\n"
                           u"  end\n"
                           u"  C --> D\n"
                           u"  classDef warn fill:#f96,stroke:#333,stroke-width:4px,color:#fff\n"
                           u"  classDef default fill:#eee\n"
                           u"  classDef hot,cold font-weight:bold\n"
                           u"  class B,C hot\n"
                           u"  style C fill:rgb(0,128,0),stroke-dasharray: 5 5\n"
                           u"  style S fill:none,stroke:red\n"
                           u"  linkStyle 1 stroke:#00f,stroke-width:2px,color:blue\n"
                           u"  linkStyle default stroke:gray\n",
                           c, err));
    auto node = [&](const char16_t* id) -> const FlowNode& {
        for (const FlowNode& n : c.nodes)
            if (n.id == id) return n;
        FAIL("no node");
        return c.nodes[0];
    };
    const FlowNode& a = node(u"A");
    CHECK(a.paint.fill == Color{0xFF, 0x99, 0x66, 255});   // warn が default より後に重なる
    CHECK(a.paint.strokeWidth == doctest::Approx(4.0f));
    CHECK(a.paint.color == Color{255, 255, 255, 255});
    const FlowNode& b = node(u"B");
    CHECK(b.paint.fill == Color{0xEE, 0xEE, 0xEE, 255});
    CHECK(b.paint.bold.value_or(false));
    const FlowNode& cc = node(u"C");
    CHECK(cc.paint.fill == Color{0, 128, 0, 255});        // style が class より強い
    CHECK(cc.paint.dash == 1);
    REQUIRE(c.clusters.size() == 1);
    CHECK(c.clusters[0].paint.fill->a == 0);
    CHECK(c.clusters[0].paint.stroke == Color{255, 0, 0, 255});
    REQUIRE(c.edges.size() == 3);
    CHECK(c.edges[0].paint.stroke == Color{128, 128, 128, 255});
    CHECK(c.edges[1].paint.stroke == Color{0, 0, 255, 255});
    CHECK(c.edges[1].paint.strokeWidth == doctest::Approx(2.0f));
    CHECK(c.edges[1].paint.color == Color{0, 0, 255, 255});

    // 描画で色が出る（フォントがあれば）
    font::FontSet fonts;
    if (!fonts.loadFile("data/NotoSansJP-Regular.otf", "sans-ja")) return;
    handlers::MermaidOptions mo;
    mo.family = {"sans-ja"};
    const obj::ObjectResult r = handlers::renderMermaid(
        fonts, u"graph LR\nA:::w --> B\nclassDef w fill:#ff0000\nlinkStyle 0 stroke:#0000ff\n", 10.0f, mo);
    REQUIRE(r.ok());
    bool redFill = false, blueLine = false;
    for (const dl::Item& it : r.items)
        if (const auto* p = std::get_if<dl::PathItem>(&it)) {
            if (p->fill && p->fill->color == Color{255, 0, 0, 255}) redFill = true;
            if (p->stroke && p->stroke->color.color == Color{0, 0, 255, 255}) blueLine = true;
        }
    CHECK(redFill);
    CHECK(blueLine);
}

TEST_CASE("mermaid: subgraph の direction") {
    // 枠をまたぐ線が無い（subgraph 自身への線だけ）→ 中は LR で組む
    Flowchart c;
    std::string err;
    REQUIRE(parseFlowchart(u"flowchart TB\n"
                           u"  top[上] --> S\n"
                           u"  subgraph S [横並び]\n"
                           u"    direction LR\n"
                           u"    a[一] --> b[二] --> c[三]\n"
                           u"    subgraph T [縦]\n"
                           u"      direction TB\n"
                           u"      x[甲] --> y[乙]\n"
                           u"    end\n"
                           u"    c --> T\n"
                           u"  end\n"
                           u"  S --> bottom[下]\n",
                           c, err));
    REQUIRE(c.clusters.size() == 2);
    REQUIRE(c.clusters[0].dir.has_value());
    CHECK(*c.clusters[0].dir == FlowDir::LR);
    const FlowLayout lay = layoutFlowchart(c, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(c, lay);
    checkClusters(c, lay);
    auto box = [&](const char16_t* id) {
        for (size_t i = 0; i < c.nodes.size(); ++i)
            if (c.nodes[i].id == id) return lay.nodes[i].box;
        FAIL("no node");
        return Rect{};
    };
    // 一 → 二 → 三 は横に並ぶ（中心の y がそろい、x が増える）
    CHECK(center(box(u"a")).y == doctest::Approx(center(box(u"b")).y).epsilon(0.01));
    CHECK(center(box(u"a")).x < center(box(u"b")).x);
    CHECK(center(box(u"b")).x < center(box(u"c")).x);
    // 入れ子の TB は縦
    CHECK(center(box(u"x")).y < center(box(u"y")).y);
    // 外は TB のまま
    CHECK(box(u"top").bottom() <= lay.clusters[0].box.y + 0.01f);
    CHECK(lay.clusters[0].box.bottom() <= box(u"bottom").y + 0.01f);

    // 枠をまたぐ線がある → direction は無視して外の向き（TB）で組む
    Flowchart d;
    REQUIRE(parseFlowchart(u"flowchart TB\n"
                           u"  subgraph S\n"
                           u"    direction LR\n"
                           u"    a --> b\n"
                           u"  end\n"
                           u"  out --> a\n",
                           d, err));
    const FlowLayout ld = layoutFlowchart(d, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(d, ld);
    checkClusters(d, ld);
    CHECK(ld.nodes[0].box.bottom() < ld.nodes[1].box.y);   // a の下に b
}

TEST_CASE("mermaid: pie") {
    PieChart p;
    std::string err;
    REQUIRE(parsePie(u"pie showData\n  title ペット\n  \"犬\" : 386\n  \"猫\" : 85.5\n  \"鳥\" : 15\n", p, err));
    CHECK(p.showData);
    CHECK(p.title == u"ペット");
    REQUIRE(p.slices.size() == 3);
    CHECK(p.slices[1].label == u"猫");
    CHECK(p.slices[1].value == doctest::Approx(85.5));
    CHECK(diagramKind(u"pie title x\n\"a\": 1") == "pie");
    PieChart q;
    REQUIRE(parsePie(u"pie title 題\n\"a\": 1\n", q, err));
    CHECK(q.title == u"題");
    CHECK_FALSE(parsePie(u"pie\n\"a\" : x\n", q, err));
    CHECK_FALSE(parsePie(u"pie\na : 1\n", q, err));

    const PieLayout L = layoutPie(p, fixedMeasure, 10.0f);
    REQUIRE(L.slices.size() == 3);
    // 値の大きい順に 12 時から時計回りで一周
    CHECK(L.slices[0].a0 == doctest::Approx(0.0f));
    CHECK(L.slices.back().a1 == doctest::Approx(6.2831853f).epsilon(1e-4));
    CHECK(L.slices[0].color == 0);
    CHECK(L.slices[1].color == 1);
    float sum = 0.0f;
    for (const auto& s : L.slices) sum += s.a1 - s.a0;
    CHECK(sum == doctest::Approx(6.2831853f).epsilon(1e-4));
    CHECK(L.slices[0].percent == u"79%");
    CHECK(L.legend[0] == u"犬 [386]");
    // 全部が図の中、凡例は円と重ならない
    const Rect all{0, 0, L.size.w, L.size.h};
    const Rect circle{L.center.x - L.radius, L.center.y - L.radius, 2 * L.radius, 2 * L.radius};
    CHECK(contains(all, circle));
    CHECK(contains(all, L.titleBox));
    for (size_t k = 0; k < L.swatches.size(); ++k) {
        CHECK(contains(all, L.legendText[k]));
        CHECK_FALSE(overlaps(circle, L.swatches[k]));
        CHECK_FALSE(overlaps(L.titleBox, L.legendText[k]));
    }
}

TEST_CASE("mermaid: stateDiagram") {
    StateDiagram d;
    std::string err;
    REQUIRE(parseState(u"stateDiagram-v2\n"
                       u"  [*] --> 待機\n"
                       u"  待機 --> 実行 : 開始\n"
                       u"  state 実行 {\n"
                       u"    direction LR\n"
                       u"    [*] --> 読む\n"
                       u"    読む --> 書く\n"
                       u"    書く --> [*]\n"
                       u"  }\n"
                       u"  実行 --> 判定\n"
                       u"  state 判定 <<choice>>\n"
                       u"  判定 --> 待機 : 続ける\n"
                       u"  判定 --> 分ける : 並行\n"
                       u"  state 分ける <<fork>>\n"
                       u"  分ける --> A\n"
                       u"  分ける --> B\n"
                       u"  state \"長い名前の状態\" as A\n"
                       u"  B : 説明の 1 行目\n"
                       u"  B : 説明の 2 行目\n"
                       u"  A --> 合流\n"
                       u"  B --> 合流\n"
                       u"  state 合流 <<join>>\n"
                       u"  合流 --> [*]\n"
                       u"  note right of 待機 : 最初の状態\n"
                       u"  note left of B\n"
                       u"    複数行の\n"
                       u"    注記\n"
                       u"  end note\n"
                       u"  classDef bad fill:#f00\n"
                       u"  class A bad\n",
                       d, err));
    REQUIRE(d.composites.size() == 1);
    CHECK(d.composites[0].dir == FlowDir::LR);
    int starts = 0, ends = 0, notes = 0;
    for (const StateNode& n : d.nodes) {
        if (n.kind == StateKind::Start) ++starts;
        if (n.kind == StateKind::End) ++ends;
        if (n.kind == StateKind::Note) ++notes;
    }
    CHECK(starts == 2);     // 最上位と「実行」の中
    CHECK(ends == 2);
    CHECK(notes == 2);
    auto node = [&](const char16_t* id) -> const StateNode& {
        for (const StateNode& n : d.nodes)
            if (n.id == id) return n;
        FAIL("no state");
        return d.nodes[0];
    };
    CHECK(node(u"A").label == u"長い名前の状態");
    CHECK(node(u"B").desc.size() == 2);
    CHECK(node(u"判定").kind == StateKind::Choice);
    CHECK(node(u"分ける").kind == StateKind::Fork);
    CHECK(node(u"読む").parent == 0);
    // 「実行」は複合状態への線になる（同じ id の状態は残らない）
    int toComposite = 0, fromComposite = 0;
    for (const StateTransition& t : d.transitions) {
        if (t.toComposite == 0) ++toComposite;
        if (t.fromComposite == 0) ++fromComposite;
    }
    CHECK(toComposite == 1);
    CHECK(fromComposite == 1);
    for (const StateNode& n : d.nodes) CHECK(n.id != u"実行");

    const Flowchart f = stateToFlowchart(d, fixedMeasure, 10.0f);
    REQUIRE(f.clusters.size() == 1);
    for (const FlowNode& n : f.nodes) CHECK(n.fixedSize.w > 0.0f);
    const FlowLayout lay = layoutFlowchart(f, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(f, lay);
    checkClusters(f, lay);

    StateDiagram bad;
    CHECK_FALSE(parseState(u"stateDiagram\nstate X {\nA\n", bad, err));
    CHECK_FALSE(parseState(u"stateDiagram\n}\n", bad, err));
    CHECK(diagramKind(u"stateDiagram-v2\n") == "state");
}


TEST_CASE("mermaid: classDiagram") {
    ClassDiagram d;
    std::string err;
    REQUIRE(parseClass(u"classDiagram\n"
                       u"  class 動物 {\n"
                       u"    <<abstract>>\n"
                       u"    +String 名前\n"
                       u"    +int 年齢$\n"
                       u"    +鳴く()* void\n"
                       u"  }\n"
                       u"  動物 <|-- 犬\n"
                       u"  動物 <|-- 猫\n"
                       u"  犬 \"1\" *-- \"4\" 脚 : 持つ\n"
                       u"  猫 o-- 首輪\n"
                       u"  犬 ..> 骨 : 食べる\n"
                       u"  インタフェース ..|> 実装\n"
                       u"  A -- B\n"
                       u"  C .. D\n"
                       u"  <<interface>> インタフェース\n"
                       u"  犬 : +走る() void\n"
                       u"  class 箱~T~\n"
                       u"  class E[\"表示名\"]\n"
                       u"  namespace 道具 {\n"
                       u"    class 首輪\n"
                       u"    class 骨\n"
                       u"  }\n"
                       u"  note for 犬 \"よく吠える\"\n"
                       u"  classDef hot fill:#f96\n"
                       u"  cssClass \"猫\" hot\n",
                       d, err));
    auto node = [&](const char16_t* id) -> const ClassNode& {
        for (const ClassNode& n : d.nodes)
            if (!n.note && n.id == id) return n;
        FAIL("no class");
        return d.nodes[0];
    };
    const ClassNode& animal = node(u"動物");
    REQUIRE(animal.annotations.size() == 1);
    CHECK(animal.annotations[0] == u"abstract");
    REQUIRE(animal.attributes.size() == 2);
    CHECK(animal.attributes[1] == u"+int 年齢");
    REQUIRE(animal.methods.size() == 1);
    CHECK(animal.methods[0] == u"+鳴く() void");
    CHECK(node(u"犬").methods.size() == 1);
    CHECK(node(u"箱").label == u"箱<T>");
    CHECK(node(u"E").label == u"表示名");
    CHECK(node(u"インタフェース").annotations.size() == 1);
    CHECK(node(u"首輪").ns == 0);
    CHECK(node(u"猫").classes.size() == 1);
    // 関係
    auto rel = [&](const char16_t* a, const char16_t* b) -> const ClassRelation& {
        for (const ClassRelation& r : d.relations)
            if (d.nodes[r.from].id == a && d.nodes[r.to].id == b) return r;
        FAIL("no relation");
        return d.relations[0];
    };
    CHECK(rel(u"動物", u"犬").endFrom == RelEnd::Triangle);
    CHECK(rel(u"動物", u"犬").endTo == RelEnd::None);
    const ClassRelation& legs = rel(u"犬", u"脚");
    CHECK(legs.endFrom == RelEnd::DiamondFilled);
    CHECK(legs.cardFrom == u"1");
    CHECK(legs.cardTo == u"4");
    CHECK(legs.label == u"持つ");
    CHECK(rel(u"猫", u"首輪").endFrom == RelEnd::DiamondOpen);
    CHECK(rel(u"犬", u"骨").endTo == RelEnd::Arrow);
    CHECK(rel(u"犬", u"骨").dashed);
    CHECK(rel(u"インタフェース", u"実装").endTo == RelEnd::Triangle);
    CHECK(rel(u"A", u"B").endTo == RelEnd::None);
    CHECK_FALSE(rel(u"A", u"B").dashed);
    CHECK(rel(u"C", u"D").dashed);

    // 箱の区画と層状配置
    const ClassBoxMetrics m = classBoxMetrics(animal, fixedMeasure, fixedMeasure, 10.0f);
    CHECK(m.size.h == doctest::Approx(m.headerH + m.attrH + m.methodH));
    CHECK(m.size.w >= 6.0f * 10 + 16.0f);   // 「+鳴く() void」が収まる幅
    const Flowchart f = classToFlowchart(d, fixedMeasure, fixedMeasure, 10.0f);
    REQUIRE(f.clusters.size() == 1);
    const FlowLayout lay = layoutFlowchart(f, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(f, lay);
    checkClusters(f, lay);
    // 親が上（動物 <|-- 犬）
    CHECK(lay.nodes[0].box.bottom() < lay.nodes[1].box.y);

    ClassDiagram bad;
    CHECK_FALSE(parseClass(u"classDiagram\nclass A {\n+x\n", bad, err));
    CHECK(diagramKind(u"classDiagram\n") == "class");
}

TEST_CASE("mermaid: erDiagram") {
    ErDiagram d;
    std::string err;
    REQUIRE(parseEr(u"erDiagram\n"
                    u"  顧客 ||--o{ 注文 : する\n"
                    u"  注文 ||--|{ LINE-ITEM : \"含む\"\n"
                    u"  顧客 }|..|{ 配送先 : 使う\n"
                    u"  p[人] |o--o| 顧客 : なる\n"
                    u"  顧客 {\n"
                    u"    string 名前 PK \"主キー\"\n"
                    u"    string 住所\n"
                    u"    int 店 FK\n"
                    u"  }\n"
                    u"  注文 {\n"
                    u"    int 番号 PK\n"
                    u"  }\n",
                    d, err));
    REQUIRE(d.entities.size() == 5);
    CHECK(d.entities[2].id == u"LINE-ITEM");
    CHECK(d.entities[4].label == u"人");
    REQUIRE(d.relations.size() == 4);
    CHECK(d.relations[0].cardFrom == ErCard::ExactlyOne);
    CHECK(d.relations[0].cardTo == ErCard::ZeroOrMore);
    CHECK(d.relations[0].label == u"する");
    CHECK(d.relations[1].cardTo == ErCard::OneOrMore);
    CHECK(d.relations[1].label == u"含む");
    CHECK(d.relations[2].cardFrom == ErCard::OneOrMore);
    CHECK_FALSE(d.relations[2].identifying);
    CHECK(d.relations[3].cardFrom == ErCard::ZeroOrOne);
    CHECK(d.relations[3].cardTo == ErCard::ZeroOrOne);
    REQUIRE(d.entities[0].attributes.size() == 3);
    CHECK(d.entities[0].attributes[0].keys == u"PK");
    CHECK(d.entities[0].attributes[0].comment == u"主キー");
    CHECK(d.entities[0].attributes[2].keys == u"FK");

    const ErBoxMetrics m = erBoxMetrics(d.entities[0], fixedMeasure, fixedMeasure, 10.0f);
    float tw = 0.0f;
    for (float w : m.colW)
        if (w > 0.0f) tw += w + 2 * m.padX;
    CHECK(tw == doctest::Approx(m.size.w));     // 表は箱の幅
    float h = m.headerH;
    for (float r : m.rowH) h += r;
    CHECK(h == doctest::Approx(m.size.h));
    const Flowchart f = erToFlowchart(d, fixedMeasure, fixedMeasure, 10.0f);
    const FlowLayout lay = layoutFlowchart(f, fixedMeasure, FlowLayoutOptions{10.0f});
    checkFlowLayout(f, lay);

    ErDiagram bad;
    CHECK_FALSE(parseEr(u"erDiagram\nA {\nstring\n}\n", bad, err));
    CHECK_FALSE(parseEr(u"erDiagram\nA {\n", bad, err));
    CHECK(diagramKind(u"erDiagram\n") == "er");
}

TEST_CASE("mermaid: gantt") {
    GanttChart g;
    std::string err;
    REQUIRE(parseGantt(u"gantt\n"
                       u"  title 計画\n"
                       u"  dateFormat YYYY-MM-DD\n"
                       u"  axisFormat %m/%d\n"
                       u"  section 設計\n"
                       u"  要件定義 :done, a1, 2026-01-05, 5d\n"
                       u"  設計 :active, a2, after a1, 1w\n"
                       u"  section 実装\n"
                       u"  実装 :crit, b1, after a2, 2026-01-30\n"
                       u"  試験 :3d\n"
                       u"  先行 :c1, after b2, 2d\n"
                       u"  後続 :b2, 2026-02-10, 1d\n"
                       u"  準備 :p1, 2026-02-01, until b2\n"
                       u"  リリース :milestone, m1, after c1, 0d\n",
                       g, err));
    REQUIRE(g.tasks.size() == 8);
    CHECK(g.title == u"計画");
    REQUIRE(g.sections.size() == 2);
    const double jan5 = 20458.0;    // 2026-01-05 は 1970-01-01 から 20458 日
    CHECK(g.tasks[0].start == doctest::Approx(jan5));
    CHECK(g.tasks[0].end == doctest::Approx(jan5 + 5));
    CHECK(g.tasks[0].done);
    CHECK(g.tasks[1].start == doctest::Approx(jan5 + 5));    // after a1
    CHECK(g.tasks[1].end == doctest::Approx(jan5 + 12));
    CHECK(g.tasks[2].crit);
    CHECK(g.tasks[2].end == doctest::Approx(jan5 + 25));      // 2026-01-30
    CHECK(g.tasks[3].start == doctest::Approx(g.tasks[2].end)); // 前のタスクの続き
    CHECK(g.tasks[4].start == doctest::Approx(jan5 + 37));    // 後ろのタスクを after で指す
    CHECK(g.tasks[6].end == doctest::Approx(g.tasks[5].start));  // until b2
    CHECK(g.tasks[7].milestone);
    CHECK(g.tasks[7].start == doctest::Approx(g.tasks[4].end));
    CHECK(g.tasks[3].section == 1);
    CHECK(formatGanttDate(jan5, u"%Y-%m-%d %a %b %e") == u"2026-01-05 Mon Jan 5");

    // 土日を除く: 金曜から 2d は火曜の 0 時まで
    GanttChart w;
    REQUIRE(parseGantt(u"gantt\nexcludes weekends\nA :2026-01-09, 2d\n", w, err));
    CHECK(w.tasks[0].end == doctest::Approx(jan5 + 8));

    const GanttLayout L = layoutGantt(g, fixedMeasure, 10.0f);
    REQUIRE(L.bars.size() == 8);
    for (size_t k = 0; k < g.tasks.size(); ++k) {
        CHECK(L.bars[k].x >= L.chart.x - L.bars[k].h * 0.5f - 0.01f);
        CHECK(L.bars[k].right() <= L.chart.right() + L.bars[k].h * 0.5f + 0.01f);
        CHECK(L.taskText[k].right() <= L.size.w);
        if (k > 0) CHECK(L.bars[k].y > L.bars[k - 1].y);
    }
    // 棒の位置は日時に比例
    const float x0 = L.bars[0].x, x1 = L.bars[1].x;
    CHECK((x1 - x0) / L.chart.w == doctest::Approx(5.0 / (L.t1 - L.t0)).epsilon(0.001));
    REQUIRE(L.tickX.size() >= 2);
    for (size_t k = 1; k < L.tickText.size(); ++k) CHECK(L.tickText[k].x > L.tickText[k - 1].right());
    CHECK(L.sectionBands.size() == 2);

    GanttChart bad;
    CHECK_FALSE(parseGantt(u"gantt\nA :after zz, 1d\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\nA :x1, after x2, 1d\nB :x2, after x1, 1d\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\nA :2026-13-01, 1d\n", bad, err));
    // 無限・巨大な期間や日付は受け付けない（目盛りを並べるのが終わらなかった）
    CHECK_FALSE(parseGantt(u"gantt\nA :2026-01-01, infd\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\nA :2026-01-01, nand\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\nA :2026-01-01, 1e300d\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\ndateFormat X\nA :1e300, 1d\n", bad, err));
    CHECK_FALSE(parseGantt(u"gantt\nA :a1, 2026-01-01, 300000d\nB :after a1, 300000d\n", bad, err));
    CHECK(diagramKind(u"gantt\n") == "gantt");
}
