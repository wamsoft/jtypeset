/**
 * sample_mermaid — mermaid ハンドラで flowchart と sequenceDiagram を別行立てで差し込む
 *
 * 出力: output_mermaid_p*.png / output_mermaid.pdf / output_mermaid_p1.svg
 */

#include <cstdio>
#include <string>

#include "mermaid_handler.hpp"
#include "sample_common.hpp"
#include "typeset/block/block.hpp"
#include "typeset/page/flow_layouter.hpp"

using namespace typeset;

int main() {
    font::FontSet fonts;
    auto serifJp = fonts.loadFile("data/NotoSerifJP-Regular.otf", "serif-ja");
    auto sansJp = fonts.loadFile("data/NotoSansJP-Regular.otf", "sans-ja");
    if (!serifJp || !sansJp) {
        std::fprintf(stderr, "fonts not found (run from the repository root)\n");
        return 1;
    }
    TextStyle body;
    body.font.family = {"serif-ja"};
    body.size = 10.5f;
    TextStyle head = body;
    head.font.family = {"sans-ja"};
    head.size = 16.0f;

    obj::ObjectRegistry reg;
    handlers::MermaidOptions mo;
    mo.family = {"sans-ja"};
    reg.add("mermaid", handlers::makeMermaidHandler(fonts, mo));

    page::PageSequence seq;
    seq.master.size = page::paper::A4;
    seq.master.margin = page::Margins{60, 55, 55, 55};
    seq.master.writingMode = WritingMode::HorizontalTb;

    block::Flow flow;
    flow.addHeading(inl::Paragraph::plain(u"mermaid の図をブラウザなしで組む", head), 1);
    flow.addParagraph(inl::Paragraph::plain(
        u"解析と層状配置（閉路除去・層割り当て・交差削減・座標決め）を自前で行い、文字の寸法は "
        u"シェイパで測る。図はパスと GlyphRun で返すので、PDF / SVG / PNG で同じ絵になる。", body));

    block::BlockStyle bs;
    bs.spaceBefore = 8.0f;
    bs.spaceAfter = 8.0f;
    flow.addObject("mermaid",
                   u"flowchart TD\n"
                   u"    A[原稿を書く] --> B{レビュー}\n"
                   u"    B -->|OK| C([入稿])\n"
                   u"    B -->|直し| D(修正する)\n"
                   u"    D --> B\n"
                   u"    C --> E[(データベース)]\n"
                   u"    C -.-> F((完了))\n"
                   u"    E ==> F\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"graph LR\n"
                   u"    in[入力] --> parse[[解析]] --> layout{{層状配置}} --> draw[/描画/]\n"
                   u"    layout --o cache>キャッシュ]\n"
                   u"    draw --x err[失敗]\n"
                   u"    draw <--> out[\\PDF / SVG / PNG\\]\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"flowchart TB\n"
                   u"    md[Markdown] --> parse\n"
                   u"    subgraph core [jtypeset]\n"
                   u"        parse[解析] --> layout[組版]\n"
                   u"        subgraph mm [mermaid ハンドラ]\n"
                   u"            mp[[解析]] --> ml{{層状配置}} --> md2[描く]\n"
                   u"        end\n"
                   u"        layout --> mp\n"
                   u"        md2 --> dl[(表示リスト)]\n"
                   u"        layout --> dl\n"
                   u"    end\n"
                   u"    subgraph out [出力]\n"
                   u"        pdf[PDF]\n"
                   u"        svg[SVG]\n"
                   u"        png[PNG]\n"
                   u"    end\n"
                   u"    dl --> pdf & svg & png\n"
                   u"    core -.->|同じ絵| out\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"sequenceDiagram\n"
                   u"    autonumber\n"
                   u"    actor U as 利用者\n"
                   u"    participant V as ビューワー\n"
                   u"    participant T as jtypeset\n"
                   u"    U->>V: Markdown を開く\n"
                   u"    V->>+T: 組版を依頼\n"
                   u"    loop 図ごと\n"
                   u"        T->>T: mermaid を組む\n"
                   u"    end\n"
                   u"    Note right of T: ブラウザは使わない\n"
                   u"    alt 成功\n"
                   u"        T-->>V: ページ（表示リスト）\n"
                   u"    else 失敗\n"
                   u"        T--xV: エラー\n"
                   u"    end\n"
                   u"    deactivate T\n"
                   u"    V-)U: 表示\n"
                   u"    Note over U,V: ここまで 1 往復\n",
                   body, {{"theme", "default"}}, false, bs);

    flow.addObject("mermaid",
                   u"stateDiagram-v2\n"
                   u"    [*] --> 待機\n"
                   u"    待機 --> 組版中 : 依頼\n"
                   u"    state 組版中 {\n"
                   u"        [*] --> 段落\n"
                   u"        段落 --> ページ\n"
                   u"    }\n"
                   u"    組版中 --> 待機 : 完了\n"
                   u"    組版中 --> [*] : 失敗\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"classDiagram\n"
                   u"    class Block {\n"
                   u"        <<abstract>>\n"
                   u"        +BlockStyle style\n"
                   u"        +layout() Fragment\n"
                   u"    }\n"
                   u"    Block <|-- Paragraph\n"
                   u"    Block <|-- Table\n"
                   u"    Table \"1\" *-- \"*\" Cell : 持つ\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"erDiagram\n"
                   u"    著者 ||--o{ 原稿 : 書く\n"
                   u"    原稿 {\n"
                   u"        int 番号 PK\n"
                   u"        string 題名\n"
                   u"    }\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"pie title 出力\n"
                   u"    \"PDF\" : 5\n"
                   u"    \"SVG\" : 3\n"
                   u"    \"PNG\" : 2\n",
                   body, {}, false, bs);

    flow.addObject("mermaid",
                   u"gantt\n"
                   u"    dateFormat YYYY-MM-DD\n"
                   u"    axisFormat %m/%d\n"
                   u"    section 段 3\n"
                   u"    state :done, s, 2026-12-01, 3d\n"
                   u"    class :active, c, after s, 3d\n"
                   u"    er :crit, e, after c, 2d\n"
                   u"    gantt :after e, 2d\n",
                   body, {}, false, bs);

    page::FlowLayoutOptions opts;
    opts.objects = &reg;
    page::FlowLayouter layouter(fonts);
    const std::vector<page::Page> pages = layouter.layout(flow, seq, opts);
    for (const std::string& e : reg.errors()) std::fprintf(stderr, "object: %s\n", e.c_str());
    std::printf("pages: %zu, cached objects: %zu\n", pages.size(), reg.cacheSize());
    sample::savePages(pages, "output_mermaid", 120.0f);
    return 0;
}
