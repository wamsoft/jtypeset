#ifndef TYPESET_TOOLS_MD_HIGHLIGHT_HPP
#define TYPESET_TOOLS_MD_HIGHLIGHT_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "typeset/geom.hpp"

/**
 * md_highlight — コードブロックの色付け（Lexilla の字句解析器）
 *
 * fence の言語名から Lexilla の字句解析器を選び、キーワードの表を渡して字句解析し、文字（UTF-8 のバイト）ごとの
 * スタイル番号を「トークンの種類」（TokenClass）にまとめる。種類から色・太字・斜体への写しは Pygments の
 * default スタイルに合わせてある（Python 版 jtypeset-md の見た目に近づけるため。分け方までは一致しない）。
 *
 * 種類は字句解析器が持つ lexical class のタグ（"comment line" "literal string" など）から決め、タグが粗い
 * 言語（型名と識別子が同じタグ等）とタグを持たない字句解析器は、スタイル番号ごとの表で上書きする。
 */
namespace typeset::md {

enum class TokenClass : uint8_t {
    Text,
    Comment,
    Preproc,
    Keyword,
    KeywordType,
    Builtin,
    Function,
    Class,
    Decorator,
    String,
    StringEscape,
    StringInterp,
    Regex,
    Symbol,
    Number,
    Operator,
    OperatorWord,   ///< 語の演算子（Python の and / or / not / in / is）
    Tag,
    Attribute,
    Variable,
    Constant,
    Entity,
    Label,
    Heading,
    Subheading,
    Inserted,
    Deleted,
    Strong,
    Emph,
};

/// 色付けの結果の 1 区間（コードの UTF-8 のバイト位置）
struct HighlightSpan {
    size_t begin = 0;
    size_t end = 0;
    TokenClass cls = TokenClass::Text;
};

/// 種類の見た目
struct TokenAppearance {
    bool hasColor = false;
    Color color{0, 0, 0, 255};
    bool bold = false;
    bool italic = false;
};

/// Lexilla 入りのビルドか
bool highlightAvailable();

/// fence の言語名（`cpp` `py` `sh` など。大文字小文字は問わない）に対応する字句解析器があるか
bool highlightSupports(const std::string& lang);

/**
 * コードを色付けする。知らない言語・Lexilla の無いビルドなら false。
 * out は隣り合う同じ種類をまとめた区間の列で、コード全体を覆う
 */
bool highlightCode(const std::string& code, const std::string& lang, std::vector<HighlightSpan>& out);

/// 種類の見た目（style は Pygments のスタイル名。今は "default" だけ。知らなければ default）
TokenAppearance tokenAppearance(TokenClass cls, const std::string& style = "default");

/// 対応しているスタイル名か
bool highlightStyleSupported(const std::string& style);

} // namespace typeset::md

#endif // TYPESET_TOOLS_MD_HIGHLIGHT_HPP
