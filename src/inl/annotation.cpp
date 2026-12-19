#include "typeset/inl/annotation.hpp"

namespace typeset::inl {

char32_t emphasisMarkCodePoint(EmphasisMark mark) {
    switch (mark) {
    case EmphasisMark::Sesame:       return 0xFE45;   // ﹅ 縦書き用ゴマ点
    case EmphasisMark::OpenSesame:   return 0xFE46;   // ﹆ 白ゴマ点
    case EmphasisMark::Dot:          return 0x30FB;   // ・
    case EmphasisMark::FilledCircle: return 0x25CF;   // ●
    case EmphasisMark::OpenCircle:   return 0x25CB;   // ○
    case EmphasisMark::FilledTriangle: return 0x25B2; // ▲
    case EmphasisMark::OpenTriangle: return 0x25B3;   // △
    case EmphasisMark::DoubleCircle: return 0x25CE;   // ◎
    case EmphasisMark::Bullseye:     return 0x25C9;   // ◉
    case EmphasisMark::Cross:        return 0x00D7;   // ×
    }
    return 0xFE45;
}

} // namespace typeset::inl
