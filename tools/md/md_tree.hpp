#ifndef TYPESET_TOOLS_MD_TREE_HPP
#define TYPESET_TOOLS_MD_TREE_HPP

#include <map>
#include <string>
#include <vector>

/**
 * md_tree — md4c の呼び出し列を木にする（変換器が先読みできるように）
 *
 * md4c に無いものは前処理で足す:
 *  - front matter（先頭の `---` 〜 `---`）は切り出して frontMatter に入れる
 *  - 脚注の定義（`[^id]: 本文`、字下げした続きの行を含む）は本文から外し、別に解析して footnotes に入れる。
 *    本文中の `[^id]` はテキストのまま残る（変換器が定義のある id だけ脚注にする）
 * 外した行は空行に置き換えるので、本文の行番号は元のファイルと同じ。
 *
 * ソースの位置: 各ノードは元の入力の行範囲（lineBegin / lineEnd。0 始まりの半開区間）を持つ。md4c は位置を返さないので、
 * テキストの callback が入力のバッファの中を指していることを使い、ノードに届いたテキストの行の範囲を親へ畳み込む。
 * テキストの無いブロック（罫線など）と、fence の行・見出しの `#` のような記号だけの行は範囲に入らない。
 * 脚注の定義は別に解析するので範囲を持たない（-1）。
 */
namespace typeset::md {

enum class NodeKind {
    // ブロック
    Document,
    Paragraph,
    Heading,        ///< level
    BulletList,     ///< tight
    OrderedList,    ///< start, tight
    ListItem,
    Blockquote,
    CodeBlock,      ///< text = 中身（末尾の改行込み）、info = 情報文字列
    HtmlBlock,      ///< text
    Rule,
    Table,
    TableHead,
    TableBody,
    TableRow,
    TableCell,      ///< align（0 既定 / 1 左 / 2 中 / 3 右）、header
    // 行内
    Text,           ///< text（実体参照は展開済み）
    SoftBreak,
    HardBreak,
    CodeSpan,       ///< text
    HtmlInline,     ///< text
    Math,           ///< text（$...$）
    MathDisplay,    ///< text（$$...$$）
    Emphasis,
    Strong,
    Strike,
    Underline,
    Link,           ///< href, title
    Image,          ///< href = src, title。children = 代替テキスト
};

struct Node {
    NodeKind kind = NodeKind::Document;
    std::string text;
    std::string info;
    std::string href;
    std::string title;
    int level = 0;
    int align = 0;
    bool header = false;
    bool tight = false;
    unsigned start = 1;
    int lineBegin = -1;   ///< 元の入力の行（0 始まり）。-1 なら不明
    int lineEnd = -1;     ///< 範囲の終わり（含まない）
    std::vector<Node> children;

    bool hasLines() const { return lineBegin >= 0; }
    /// 行範囲を広げる（-1 の側は無視）
    void extendLines(int begin, int end) {
        if (begin < 0) return;
        if (lineBegin < 0 || begin < lineBegin) lineBegin = begin;
        if (end > lineEnd) lineEnd = end;
    }

    bool isInline() const { return kind >= NodeKind::Text; }
    /// 子孫のテキストをつないだもの（代替テキスト・見出しの判定用）
    std::string plainText() const;
};

struct ParsedDocument {
    Node root;
    std::string frontMatter;                        ///< `---` の間（無ければ空）
    bool hasFrontMatter = false;
    std::map<std::string, Node> footnotes;          ///< id → 定義の本文（Document）
    std::vector<std::string> footnoteOrder;         ///< 定義の順
};

/// md4c で使うフラグ（表・打消し線・$ 数式。HTML は通す）
unsigned markdownFlags();

/// Markdown（UTF-8）を解析する
ParsedDocument parseMarkdown(const std::string& text);

/// md4c で 1 つの文書を木にする（前処理なし。行範囲は text の行）
Node parseBlocks(const std::string& text);

/**
 * 和文の強調を閉じる（markdown-cjk-friendly と同じ考え方）。CommonMark の flanking の規則では、
 * `**「選択」**を` のように約物の直後に和字が続くと閉じにならず、`**` が文字のまま残る。
 * 文字のまま残った `**` を前から順に組にし、組の内側か外側の隣に和字（かな・漢字・全角の約物など）があるものだけ
 * 太字にする。開きの直後・閉じの直前が空白のものは組にしない。`*` 1 つ（斜体）は扱わない（`*start` のような書き方が多い）
 */
void closeCjkEmphasis(Node& root);

/// HTML の文字参照（&amp; &#123; &#x1F600; など）を UTF-8 にする。知らない名前ならそのまま
std::string decodeEntity(const std::string& entity);

} // namespace typeset::md

#endif // TYPESET_TOOLS_MD_TREE_HPP
