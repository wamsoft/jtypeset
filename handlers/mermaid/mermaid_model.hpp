#ifndef TYPESET_HANDLERS_MERMAID_MODEL_HPP
#define TYPESET_HANDLERS_MERMAID_MODEL_HPP

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "typeset/geom.hpp"

/**
 * mermaid の図の中間表現（解析結果）とレイアウト結果
 *
 * 解析（mermaid_parse.cpp）とレイアウト（mermaid_layout.cpp）はフォントを持たない。文字の大きさは
 * MeasureFn で外から受け取る（ハンドラはシェイパで測る。テストは固定幅で測る）。
 * 座標は図の左上原点・y-down・pt。
 */
namespace typeset::handlers::mermaid {

/// 文字列（<br> で改行済みの複数行）の外接の大きさを返す
using MeasureFn = std::function<Size(const std::u16string& text)>;

/// ラベルを行に分ける（<br> / <br/> / <br /> と改行文字）。前後の空白は落とす
std::vector<std::u16string> splitLines(const std::u16string& text);

/// classDef / style / linkStyle の指定のうち描画に効くもの（mermaid の CSS の一部）
struct StyleProps {
    std::optional<Color> fill, stroke, color;   ///< color は文字の色。none / transparent は透明
    float strokeWidth = -1.0f;  ///< px（mermaid の 16px の文字を基準にした値。<0 は未指定）
    int dash = -1;              ///< stroke-dasharray: -1 未指定、0 実線、1 破線
    std::optional<bool> bold;   ///< font-weight
    bool empty() const { return !fill && !stroke && !color && strokeWidth < 0 && dash < 0 && !bold; }
    /// o で指定された項目だけ上書きする
    void merge(const StyleProps& o) {
        if (o.fill) fill = o.fill;
        if (o.stroke) stroke = o.stroke;
        if (o.color) color = o.color;
        if (o.strokeWidth >= 0) strokeWidth = o.strokeWidth;
        if (o.dash >= 0) dash = o.dash;
        if (o.bold) bold = o.bold;
    }
};

/// "fill:#f9f,stroke:#333,stroke-width:4px" を読む（知らない項目・読めない値は無視）
StyleProps parseStyleProps(const std::u16string& text);
/// CSS の色（#rgb / #rgba / #rrggbb / #rrggbbaa / rgb() / rgba() / 名前）。読めなければ nullopt
std::optional<Color> parseCssColor(const std::u16string& text);

//------------------------------------------------------------------------------
// flowchart
//------------------------------------------------------------------------------

enum class FlowDir { TB, BT, LR, RL };

enum class NodeShape {
    Rect,           ///< A[text]
    Round,          ///< A(text)
    Stadium,        ///< A([text])
    Subroutine,     ///< A[[text]]
    Cylinder,       ///< A[(text)]
    Circle,         ///< A((text))
    DoubleCircle,   ///< A(((text)))
    Diamond,        ///< A{text}
    Hexagon,        ///< A{{text}}
    Parallelogram,  ///< A[/text/]
    ParallelogramAlt, ///< A[\text\]
    Trapezoid,      ///< A[/text\]
    TrapezoidAlt,   ///< A[\text/]
    Flag,           ///< A>text]
};

enum class LineStyle { Solid, Dotted, Thick, Invisible };
enum class EdgeHead { None, Arrow, Circle, Cross };

struct FlowNode {
    std::u16string id;
    std::u16string label;   ///< 無ければ id
    NodeShape shape = NodeShape::Rect;
    bool shaped = false;    ///< 形・ラベルを書いて定義した（id だけの参照でない）
    int cluster = -1;       ///< 直接属する subgraph（FlowCluster の番号。-1 = 最上位）
    std::vector<std::u16string> classes;    ///< `:::name` と `class id name`（書いた順）
    /// 大きさを外から決める（w > 0 のとき。形と文字からは測らない）。state / class / er 図と、向きの違う subgraph の代理に使う
    Size fixedSize;
    StyleProps paint;       ///< 解決した見た目（classDef default → classes → style の順に重ねる）
};

/// subgraph（入れ子可）
struct FlowCluster {
    std::u16string id;
    std::u16string label;
    int parent = -1;        ///< 親の subgraph（-1 = 最上位）
    std::optional<FlowDir> dir; ///< subgraph の中の direction
    std::vector<std::u16string> classes;
    StyleProps paint;
};

struct FlowEdge {
    int from = 0, to = 0;   ///< FlowNode の番号
    LineStyle style = LineStyle::Solid;
    EdgeHead headStart = EdgeHead::None;
    EdgeHead headEnd = EdgeHead::Arrow;
    int length = 1;         ///< 線の長さ（`--->` で 2。層の最小差）
    std::u16string label;
    /// subgraph への線（`A --> sub1`）。そのときの from / to は層割り当てに使う代表のノード（入る線は subgraph の
    /// 最初のノード、出る線は最後のノード）で、
    /// 線は subgraph の枠で切る
    int fromCluster = -1, toCluster = -1;
    StyleProps paint;       ///< linkStyle
};

struct Flowchart {
    FlowDir dir = FlowDir::TB;
    std::vector<FlowNode> nodes;
    std::vector<FlowEdge> edges;
    std::vector<FlowCluster> clusters;
    std::map<std::u16string, StyleProps> classDefs;
};

/// flowchart / graph を解析する。失敗なら false と error（行番号つき）
bool parseFlowchart(const std::u16string& src, Flowchart& out, std::string& error);

struct FlowLayoutOptions {
    Pt fontSize = 10.0f;
    Pt nodeSep = 0.0f;      ///< 同じ層のノードの間（0 なら fontSize × 2.5）
    Pt rankSep = 0.0f;      ///< 層の間（0 なら fontSize × 2.5）
    Pt edgeSep = 0.0f;      ///< 線（ダミー）どうし・線とノードの間（0 なら fontSize × 0.8）
    Pt padX = 0.0f;         ///< ノードの文字の左右の余白（0 なら fontSize）
    Pt padY = 0.0f;         ///< 同 上下（0 なら fontSize × 0.6）
    Pt clusterPad = 0.0f;   ///< subgraph の枠と中身の間（0 なら fontSize × 0.8）
    int crossingIterations = 24;
};

struct PlacedNode {
    Rect box;               ///< ノードの外形の外接矩形
    Size textSize;          ///< ラベルの大きさ（中心に置く）
    int rank = 0;           ///< 層（レイアウト空間。流れの向きに 0, 2, 4…）
    int order = 0;          ///< 層の中の順
};

struct PlacedEdge {
    /// 制御点（両端はノードの枠の上。中間はダミーの位置）。points.front() が from 側
    std::vector<Point> points;
    bool hasLabel = false;
    Rect labelBox;          ///< ラベルの箱（hasLabel のとき）
    bool selfLoop = false;
    bool reversed = false;  ///< 閉路除去で向きを反転して組んだ
};

struct PlacedCluster {
    Rect box;               ///< 枠（中身と見出しを含む）。中身の無い subgraph は大きさ 0
    Rect labelBox;          ///< 見出しの箱（枠の中）
    bool empty = true;
};

struct FlowLayout {
    std::vector<PlacedNode> nodes;
    std::vector<PlacedEdge> edges;
    std::vector<PlacedCluster> clusters;
    Size size;              ///< 図全体（ラベル・線を含む外接。左上は 0,0）
    int crossings = 0;      ///< 交差削減後の交差数（レイアウト空間）
};

/// ノードの外形（枠の多角形。円は多角形で近似）。clip とテストで使う
std::vector<Point> nodeOutline(NodeShape shape, const Rect& box, int circleSegments = 48);

/// ノードの中心から外の点 toward へ向かう半直線と枠の交点
Point clipToNode(NodeShape shape, const Rect& box, Point toward);

FlowLayout layoutFlowchart(const Flowchart& chart, const MeasureFn& measure,
                           const FlowLayoutOptions& options = {});

//------------------------------------------------------------------------------
// sequenceDiagram
//------------------------------------------------------------------------------

enum class SeqLine { Solid, Dotted };
enum class SeqHead { None, Arrow, Open, Cross, BothArrow };

struct SeqParticipant {
    std::u16string id;
    std::u16string label;
    bool actor = false;
};

enum class SeqEventKind {
    Message,        ///< from → to
    Note,           ///< placement: 0 = left of, 1 = right of, 2 = over（to は over A,B の右端）
    FrameStart,     ///< loop / alt / opt / par / critical / break / rect（keyword と label）
    FrameElse,      ///< else / and / option
    FrameEnd,
    Activate,
    Deactivate,
};

struct SeqEvent {
    SeqEventKind kind = SeqEventKind::Message;
    int from = -1, to = -1;
    SeqLine line = SeqLine::Solid;
    SeqHead head = SeqHead::Arrow;
    int activate = 0;       ///< メッセージの +（1）/ -（-1）: 受け手を活性化／送り手を非活性化
    int placement = 0;      ///< Note の位置
    std::u16string keyword; ///< Frame の種類
    std::u16string text;
};

struct SequenceDiagram {
    std::vector<SeqParticipant> participants;
    std::vector<SeqEvent> events;
    bool autonumber = false;
};

bool parseSequence(const std::u16string& src, SequenceDiagram& out, std::string& error);

struct SeqLayoutOptions {
    Pt fontSize = 10.0f;
    Pt actorMargin = 0.0f;  ///< 参加者の箱の間（0 なら fontSize × 3）
    Pt boxPadX = 0.0f;      ///< 0 なら fontSize
    Pt boxPadY = 0.0f;      ///< 0 なら fontSize × 0.7
    Pt minBoxWidth = 0.0f;  ///< 0 なら fontSize × 7
    Pt messageGap = 0.0f;   ///< メッセージの縦の間（0 なら fontSize × 0.8）
};

struct SeqPlacedParticipant {
    Rect top, bottom;       ///< 上と下の箱
    Pt x = 0.0f;            ///< 生命線の x
    Size textSize;
};

struct SeqPlacedMessage {
    int event = 0;          ///< SequenceDiagram::events の番号
    Point start, end;       ///< 線の始点・終点（自分宛ては右へ出て戻る: start と end の y が違う）
    bool self = false;
    Point textCenter;       ///< ラベルの中心
    Size textSize;
    int number = 0;         ///< autonumber の番号（0 なら無し）
};

struct SeqPlacedNote {
    int event = 0;
    Rect box;
    Size textSize;
};

struct SeqPlacedFrame {
    int start = 0;          ///< FrameStart の event 番号
    Rect box;
    Rect labelTab;          ///< 左上の種類名の札
    Size keywordSize;
    Size labelSize;
    std::vector<int> sections;      ///< else / and の event 番号
    std::vector<Pt> sectionY;       ///< 区切り線の y
    std::vector<Size> sectionLabelSize;
};

struct SeqActivation {
    int participant = 0;
    Rect box;
};

struct SequenceLayout {
    std::vector<SeqPlacedParticipant> participants;
    std::vector<SeqPlacedMessage> messages;
    std::vector<SeqPlacedNote> notes;
    std::vector<SeqPlacedFrame> frames;
    std::vector<SeqActivation> activations;
    Pt lifelineTop = 0.0f, lifelineBottom = 0.0f;
    Size size;
};

SequenceLayout layoutSequence(const SequenceDiagram& diagram, const MeasureFn& measure,
                              const SeqLayoutOptions& options = {});

/// 先頭のキーワードで図の種類を判定する（"flowchart" / "sequence" / "pie" / "state" / "class" / "er" / "gantt"。
/// それ以外は空）
std::string diagramKind(const std::u16string& src);

} // namespace typeset::handlers::mermaid

#endif // TYPESET_HANDLERS_MERMAID_MODEL_HPP
