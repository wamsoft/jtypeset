#ifndef TYPESET_HANDLERS_MERMAID_HPP
#define TYPESET_HANDLERS_MERMAID_HPP

#include <string>
#include <vector>

#include "typeset/font/font_set.hpp"
#include "typeset/obj/object.hpp"

/**
 * mermaid ハンドラ — mermaid の図をブラウザなしで組んで obj::ObjectResult（Path + GlyphRun）にする
 *
 * mermaid.js は解析・レイアウト（dagre）を JS で行い、ノードの大きさはブラウザの getBBox で文字を測って決める。
 * ここでは解析とレイアウト（層状配置）を自前で持ち、文字は typeset のシェイパ（HarfBuzz）で測る。
 * 文字は GlyphRun で返すので、PDF でも字として埋め込まれる（検索・サブセット化の対象）。
 * mermaid.js と画素単位で一致させることは目標にしない。
 *
 * 対応:
 *  - flowchart / graph（TB / TD / BT / LR / RL）。ノード形: [] () ([]) [[]] [()] (()) ((())) {} {{}} [//] [\\] [/\] [\/] >]
 *    線: --> --- -.-> -.- ==> === ~~~ --o --x <-->、長さ（--->）、ラベル（-->|t| / -- t -->）、A & B --> C、連鎖
 *    subgraph（入れ子可・direction）は枠で囲む。classDef / class / ::: / style / linkStyle で色と線。click は読み飛ばす
 *  - sequenceDiagram: participant / actor（as 別名）、メッセージ（-> --> ->> -->> -x --x -) --) <<->>）、
 *    +/- と activate / deactivate、Note left of / right of / over、loop / alt / else / opt / par / and /
 *    critical / break / rect、autonumber
 *  - pie（mermaid_pie.cpp）、stateDiagram（mermaid_state.cpp）、classDiagram（mermaid_class.cpp）、
 *    erDiagram（mermaid_er.cpp）は Flowchart に写して層状配置で組み、GraphHooks で形を描き分ける。gantt（mermaid_gantt.cpp）
 *
 * params:
 *   theme = "default" | "neutral"
 *   font_size = 文字の大きさ（pt。既定は周囲の本文の大きさ × MermaidOptions::fontScale）
 */
namespace typeset::handlers {

struct MermaidOptions {
    /// 文字の family（FontSet のキー／family 名。フォールバック順）
    std::vector<std::string> family{"sans"};
    /// 周囲の本文に対する文字の大きさ
    float fontScale = 0.9f;
    /// 既定の配色（"default" / "neutral"）
    std::string theme = "default";
};

/// ハンドラを作る。fonts はハンドラより長生きすること
obj::ObjectHandler makeMermaidHandler(font::FontSet& fonts, MermaidOptions options = {});

/// 1 枚組む（ハンドラの中身。テスト・サンプル用）
obj::ObjectResult renderMermaid(font::FontSet& fonts, const std::u16string& source, float fontSize,
                                const MermaidOptions& options = {});

/// 解析だけして、組める図なら空文字列、組めなければ理由を返す（Markdown 変換がコードのまま出すかを決める）
std::string checkMermaid(const std::u16string& source);

} // namespace typeset::handlers

#endif // TYPESET_HANDLERS_MERMAID_HPP
