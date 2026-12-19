#ifndef TYPESET_NOTATION_NOTATION_HPP
#define TYPESET_NOTATION_NOTATION_HPP

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "typeset/inl/annotation.hpp"

/**
 * notation — プレーンテキストの記法（ルビ・傍点・青空文庫の注記）を 1 行ずつ解く
 *
 * 仕様は docs/text-notation.md。1 行 = 1 段落で、記法を除いた本文（UTF-16）・注記（inl::Annotation）・太字などの範囲・
 * 言語の範囲・行の指示（見出し・改ページ・字下げ・地付き）を返す。本文の各 UTF-16 単位から元の行のバイト位置へ戻れる
 * （エディタのカーソルの対応用）。編集画面の色付けに使う記号の範囲（MarkupSpan）も返せる。
 *
 * `［＃ここから…］` のように行をまたぐ指定は State に持ち、次の行へ渡す。エディタは行の頭の State を覚えておけば、
 * 書き換えた行から State が前と同じになる行まで解き直せばよい。
 */
namespace typeset::notation {

struct Options {
    bool vertical = false;   ///< 縦書き（縦中横を付ける）
    int tcyDigits = 2;       ///< 縦書きで自動の縦中横にする半角数字の桁数（0 で切る、最大 4）
    bool aozora = true;      ///< 青空文庫の注記 ［＃…］ を読む（false でも ［＃言語 …］ は読む）
};

/// 編集画面の色付け用の範囲（元の行のバイト位置）
enum class MarkupKind : uint8_t {
    Marker,     ///< ｜ 《 》 《《 》》 などの記号
    Ruby,       ///< ルビの文字
    Emphasis,   ///< 《《…》》 の中の文字
    Note,       ///< ［＃…］ の注記全体（※ の外字注記を含む）
};
struct MarkupSpan {
    uint32_t begin = 0, end = 0;
    MarkupKind kind = MarkupKind::Marker;
};

/// 言語の範囲（本文の UTF-16 位置）。language が空なら文書の言語
struct LanguageSpan {
    size_t start = 0, end = 0;
    std::string language;
};

enum class SpanStyle : uint8_t {
    Bold,       ///< 太字
    Italic,     ///< 斜体（和文は傾けない）
    Sideline,   ///< 傍線（縦書きは右、横書きは下）
};
struct StyleSpan {
    size_t start = 0, end = 0;
    SpanStyle style = SpanStyle::Bold;
    bool left = false;   ///< 左（横書きでは上）。当面は描く側に反映しない
};

enum class LineRole : uint8_t {
    Body,      ///< 本文の段落
    Blank,     ///< 空行（空白だけの行も）。1 行分の空き
    Hidden,    ///< 注記だけの行（［＃改ページ］ ［＃ここから２字下げ］ など）。段落にしない
    Heading,   ///< 見出し（headingLevel）
};

/// 行をまたぐ状態（［＃ここから…］〜［＃ここで…終わり］）
struct State {
    bool bold = false;
    bool italic = false;
    bool indent = false;                 ///< ［＃ここからN字下げ］ の中
    float indentEm = 0.0f;               ///< 1 行目の字下げ
    float wrapIndentEm = 0.0f;           ///< 折り返した行の字下げ
    std::optional<float> endAlignEm;     ///< ［＃ここから地付き］（0）・［＃ここから地からN字上げ］（N）の中

    bool operator==(const State& o) const {
        return bold == o.bold && italic == o.italic && indent == o.indent && indentEm == o.indentEm &&
               wrapIndentEm == o.wrapIndentEm && endAlignEm == o.endAlignEm;
    }
    bool operator!=(const State& o) const { return !(*this == o); }
};

struct Line {
    std::u16string text;                        ///< 記法を除いた本文
    std::vector<uint32_t> sourceOfUnit;         ///< text の各 UTF-16 単位 → 元の行のバイト位置（末尾に行の長さ。size = text.size() + 1）
    std::vector<inl::Annotation> annotations;   ///< ルビ・傍点・縦中横（自動の縦中横も）
    std::vector<StyleSpan> styles;              ///< 太字・斜体・傍線
    std::vector<LanguageSpan> languages;        ///< ［＃言語 …］ の範囲（自動の英字は languageRuns で足す）
    LineRole role = LineRole::Body;
    int headingLevel = 0;                       ///< 見出しの大きさ（1 = 大、2 = 中、3 = 小）
    bool pageBreakBefore = false;               ///< ［＃改ページ］ ［＃改丁］ ［＃改見開き］
    bool columnBreakBefore = false;             ///< ［＃改段］
    float indentEm = 0.0f;                      ///< 1 行目の字下げ（em）
    float wrapIndentEm = 0.0f;                  ///< 折り返した行の字下げ（em）
    std::optional<float> endAlignEm;            ///< 行末に寄せる（地付き = 0、地から N 字上げ = N）
    std::vector<MarkupSpan> markup;             ///< 色付け用（parseLine の collectMarkup が true のとき）

    /// 元の行のバイト位置 → 本文の UTF-16 位置（記号の中なら次の本文の文字）
    size_t unitOfSource(uint32_t byte) const;
};

/// 1 行（改行を含まない UTF-8）を解く。state は行の頭の状態を受け、行の終わりの状態にして返す
Line parseLine(std::string_view utf8Line, State& state, const Options& options = {}, bool collectMarkup = false);

/// 文書全体の言語: 行が ［＃言語 xx］ だけ（前後の空白は可）なら xx
std::optional<std::string> documentLanguage(std::string_view utf8Line);

/// 言語の範囲を本文全体に広げる: ［＃言語］ の範囲に、英字の続きを latinLanguage として足し、残りを空（文書の言語）で埋める。
/// latinLanguage が空なら英字を自動では分けない。並びは本文の順で、重ならず、[0, text.size()) を覆う
std::vector<LanguageSpan> languageRuns(const Line& line, const std::string& latinLanguage);

/// 縦書きで正立させる略語: 前後に英字・数字の無い大文字の続き（1..maxLetters 字）。ルビ・縦中横の中は除く
std::vector<std::pair<size_t, size_t>> uprightAbbreviations(const Line& line, int maxLetters);

/// `｜` を省いたルビの親文字になる字（CJK 統合漢字とその拡張・互換漢字、々〆〇ヶ仝〻）
bool isRubyKanji(char32_t c);

} // namespace typeset::notation

#endif // TYPESET_NOTATION_NOTATION_HPP
