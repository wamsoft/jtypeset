#ifndef TYPESET_HANDLERS_MERMAID_DIAGRAMS_HPP
#define TYPESET_HANDLERS_MERMAID_DIAGRAMS_HPP

/**
 * mermaid_diagrams.hpp — flowchart / sequenceDiagram 以外の図（pie / stateDiagram / classDiagram / erDiagram / gantt）
 *
 * pie と gantt は自前の配置、state / class / er は Flowchart に写して層状配置（layoutFlowchart）で組む。
 * どれもフォントを持たず、文字の大きさは MeasureFn で受け取る（座標は図の左上原点・y-down・pt）。
 */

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

} // namespace typeset::handlers::mermaid

#endif
