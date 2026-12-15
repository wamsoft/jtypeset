#ifndef TYPESET_HANDLERS_MERMAID_DIAGRAMS_HPP
#define TYPESET_HANDLERS_MERMAID_DIAGRAMS_HPP

/**
 * mermaid_diagrams.hpp — flowchart / sequenceDiagram 以外の図（pie / stateDiagram / classDiagram / erDiagram / gantt）
 *
 * pie と gantt は自前の配置、state / class / er は Flowchart に写して層状配置（layoutFlowchart）で組む。
 * どれもフォントを持たず、文字の大きさは MeasureFn で受け取る（座標は図の左上原点・y-down・pt）。
 */

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "mermaid_model.hpp"

namespace typeset::handlers::mermaid {

//------------------------------------------------------------------------------
// pie
//------------------------------------------------------------------------------

struct PieSlice {
    std::u16string label;
    double value = 0.0;
};

struct PieChart {
    std::u16string title;
    bool showData = false;      ///< 凡例に値を出す（`pie showData`）
    std::vector<PieSlice> slices;
};

bool parsePie(const std::u16string& src, PieChart& out, std::string& error);

struct PieLayout {
    Point center;
    float radius = 0.0f;
    struct Slice {
        float a0 = 0.0f, a1 = 0.0f;     ///< 角度（ラジアン。12 時から時計回り）
        Point labelPos;                 ///< 百分率の文字の中心
        bool showLabel = false;
        std::u16string percent;         ///< "42%"
        int color = 0;                  ///< 色の番号（入力順）
    };
    std::vector<Slice> slices;          ///< 描く順（値の大きい順。d3.pie と同じ）
    Rect titleBox;                      ///< 題（無ければ大きさ 0）
    std::vector<Rect> swatches;         ///< 凡例の色見本（入力順）
    std::vector<Rect> legendText;       ///< 凡例の文字の箱（入力順）
    std::vector<std::u16string> legend; ///< 凡例の文字（showData なら値つき）
    Size size;
};

PieLayout layoutPie(const PieChart& pie, const MeasureFn& measure, float fontSize);

//------------------------------------------------------------------------------
// stateDiagram（Flowchart に写して組む）
//------------------------------------------------------------------------------

enum class StateKind { Normal, Start, End, Fork, Join, Choice, Note };

struct StateNode {
    std::u16string id;
    std::u16string label;               ///< 名前（`state "名前" as id`。無ければ id）
    std::vector<std::u16string> desc;   ///< `id : 説明`（行ごと）
    StateKind kind = StateKind::Normal;
    int parent = -1;                    ///< 属する複合状態（StateComposite の番号）
    std::vector<std::u16string> classes;
};

/// 複合状態（`state X { … }`）。中を subgraph として組む
struct StateComposite {
    std::u16string id;
    std::u16string label;
    int parent = -1;
    std::optional<FlowDir> dir;
    std::vector<std::u16string> classes;
};

struct StateTransition {
    int from = 0, to = 0;               ///< StateNode の番号（複合状態への線は fromComposite / toComposite）
    int fromComposite = -1, toComposite = -1;
    std::u16string label;
    bool noteLink = false;              ///< 注記とつなぐ線（矢印なしの破線）
};

struct StateDiagram {
    FlowDir dir = FlowDir::TB;
    std::vector<StateNode> nodes;
    std::vector<StateComposite> composites;
    std::vector<StateTransition> transitions;
    std::map<std::u16string, StyleProps> classDefs;
};

bool parseState(const std::u16string& src, StateDiagram& out, std::string& error);

/// 層状配置に渡す Flowchart にする（ノードの大きさは fixedSize に入れる。番号は StateNode / StateComposite と同じ）
Flowchart stateToFlowchart(const StateDiagram& d, const MeasureFn& measure, float fontSize);

//------------------------------------------------------------------------------
// classDiagram（Flowchart に写して組む）
//------------------------------------------------------------------------------

/// 関係の端の印
enum class RelEnd { None, Triangle, DiamondFilled, DiamondOpen, Arrow };

struct ClassNode {
    std::u16string id;
    std::u16string label;                   ///< 表示名（ジェネリクス ~T~ は <T> にする）
    std::vector<std::u16string> annotations; ///< <<interface>> など（« » なしの中身）
    std::vector<std::u16string> attributes;
    std::vector<std::u16string> methods;    ///< `(` を含むメンバー
    int ns = -1;                            ///< namespace（ClassNamespace の番号）
    std::vector<std::u16string> classes;
    bool note = false;                      ///< note（箱ではなく注記として描く。label が本文）
};

struct ClassNamespace {
    std::u16string id;
};

struct ClassRelation {
    int from = 0, to = 0;                   ///< 左に書いた方が from（`A <|-- B` は A が from）
    RelEnd endFrom = RelEnd::None, endTo = RelEnd::None;
    bool dashed = false;                    ///< `..`
    std::u16string label, cardFrom, cardTo; ///< ラベルと多重度（"1" / "*" など）
};

struct ClassDiagram {
    FlowDir dir = FlowDir::TB;
    std::vector<ClassNode> nodes;
    std::vector<ClassNamespace> namespaces;
    std::vector<ClassRelation> relations;
    std::map<std::u16string, StyleProps> classDefs;
    std::map<std::u16string, StyleProps> styles;    ///< style id …
};

bool parseClass(const std::u16string& src, ClassDiagram& out, std::string& error);

/// 箱の区画（ノードの左上からの高さ）。描画とテストで使う
struct ClassBoxMetrics {
    float headerH = 0.0f, attrH = 0.0f, methodH = 0.0f;
    Size size;
};
ClassBoxMetrics classBoxMetrics(const ClassNode& n, const MeasureFn& measure, const MeasureFn& measureBold, float fontSize);

/// 層状配置に渡す Flowchart にする（番号は ClassNode / ClassNamespace と同じ）
Flowchart classToFlowchart(const ClassDiagram& d, const MeasureFn& measure, const MeasureFn& measureBold, float fontSize);

//------------------------------------------------------------------------------
// erDiagram（Flowchart に写して組む）
//------------------------------------------------------------------------------

enum class ErCard { ZeroOrOne, ExactlyOne, ZeroOrMore, OneOrMore };

struct ErAttribute {
    std::u16string type, name, keys, comment;   ///< keys は "PK, FK" のまま
};

struct ErEntity {
    std::u16string id;
    std::u16string label;       ///< 別名（`p[Person]`）。無ければ id
    std::vector<ErAttribute> attributes;
    std::vector<std::u16string> classes;
};

struct ErRelation {
    int from = 0, to = 0;       ///< 左に書いた方が from
    ErCard cardFrom = ErCard::ExactlyOne, cardTo = ErCard::ExactlyOne;
    bool identifying = true;    ///< `--`（`..` は false で破線）
    std::u16string label;
};

struct ErDiagram {
    FlowDir dir = FlowDir::TB;
    std::vector<ErEntity> entities;
    std::vector<ErRelation> relations;
    std::map<std::u16string, StyleProps> classDefs;
    std::map<std::u16string, StyleProps> styles;
};

bool parseEr(const std::u16string& src, ErDiagram& out, std::string& error);

/// エンティティの箱の寸法（列は 型 / 名前 / キー / 注釈。使わない列は幅 0）
struct ErBoxMetrics {
    float headerH = 0.0f;
    std::vector<float> rowH;
    float colW[4] = {0, 0, 0, 0};
    float padX = 0.0f;
    Size size;
};
ErBoxMetrics erBoxMetrics(const ErEntity& e, const MeasureFn& measure, const MeasureFn& measureBold, float fontSize);

/// 層状配置に渡す Flowchart にする（番号は ErEntity と同じ）
Flowchart erToFlowchart(const ErDiagram& d, const MeasureFn& measure, const MeasureFn& measureBold, float fontSize);

//------------------------------------------------------------------------------
// gantt
//------------------------------------------------------------------------------

struct GanttTask {
    std::u16string name, id;
    int section = -1;                   ///< GanttChart::sections の番号（-1 = 区分なし）
    bool done = false, active = false, crit = false, milestone = false;
    double start = 0.0, end = 0.0;      ///< 1970-01-01 からの日数（小数は時刻）
};

struct GanttChart {
    std::u16string title;
    std::u16string axisFormat = u"%Y-%m-%d";
    std::vector<std::u16string> sections;
    std::vector<GanttTask> tasks;
};

/// 解析して日付を解決する（dateFormat・after / until・期間・excludes weekends・inclusiveEndDates）
bool parseGantt(const std::u16string& src, GanttChart& out, std::string& error);

/// 1970-01-01 からの日数を strftime 風の書式（%Y %y %m %d %e %H %M %S %b %a %j %%）で書く
std::u16string formatGanttDate(double days, const std::u16string& format);

struct GanttLayout {
    Rect titleBox;
    Rect chart;                         ///< 棒を置く範囲（時間軸の目盛りは下）
    double t0 = 0.0, t1 = 1.0;          ///< chart の左端・右端の日時
    std::vector<Rect> bars;             ///< タスクごと（マイルストーンは菱形の外接）
    std::vector<Rect> taskText;         ///< タスク名の箱
    std::vector<bool> textInside;       ///< 名前を棒の中に置く
    std::vector<Rect> sectionBands;     ///< 区分ごとの帯（全幅）
    std::vector<Rect> sectionText;      ///< 区分名の箱（左の欄）
    std::vector<float> tickX;
    std::vector<std::u16string> tickLabel;
    std::vector<Rect> tickText;
    Size size;
};

GanttLayout layoutGantt(const GanttChart& g, const MeasureFn& measure, float fontSize);

} // namespace typeset::handlers::mermaid

#endif
