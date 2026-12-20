#ifndef TYPESET_TOOLS_MD_CONVERT_HPP
#define TYPESET_TOOLS_MD_CONVERT_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "md_yaml.hpp"
#include "typeset/block/block.hpp"
#include "typeset/text/encoding.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/obj/object.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/page/page.hpp"

/**
 * md_convert — Markdown → block::Flow（Python 版 jtypeset.md.convert の C++ 版）
 *
 * 記法と設定は Python 版と同じ:
 *  - front matter（YAML）の設定。キーは kebab-case でもよい
 *  - 見出し・図・表・数式の `{#label}` と本文の `{ref:label}` `{page:label}`
 *  - 脚注 `[^id]`、ルビ（｜漢字《かんじ》・漢字《かんじ》・{漢字|かんじ}）、数式（$..$ / $$..$$）、
 *    ```mermaid（ハンドラがあれば図）、`[toc]` `[index]`、`<!-- pagebreak -->` などの HTML コメント
 *
 * Python 版との違い: コードブロックの色付け（Pygments）は無い（単色で組む）。数式の mathtext ハンドラも無い。
 */
namespace typeset::md {

/// front matter / コマンドラインで指定できる設定（Python 版の Options と同じ名前・既定値）
struct Options {
    std::string title;
    std::string author;
    std::string date;
    std::string paper = "A4";               ///< A4 / A5 / B5 / B6 / 文庫 / 新書 / "148x210mm"
    bool landscape = false;
    std::string writing = "horizontal";     ///< horizontal / vertical
    std::string direction = "auto";         ///< auto / ltr / rtl
    std::string wrap = "mixed";             ///< mixed / char / word / none
    Value hyphenation;                      ///< パターンファイルのパス、または {言語: パス}
    std::string lang = "ja";
    std::string kinsoku = "strict";         ///< strict / normal / loose
    double rubyOffset = 0.0;
    int columns = 1;
    double columnGap = 0.0;                 ///< pt（0 = 既定の 2 字 = 本文の大きさの 2 倍）
    Value margin;                           ///< mm。数値、または {top, bottom, inner, outer}
    Value fonts = Value::makeList();        ///< パス、または {path, key, index, family, weight, italic, languages, lazy}
    Value fontLanguages = Value::makeMap(); ///< 言語 → 先に試す family の列
    std::vector<std::string> fontBody{"serif"};
    std::vector<std::string> fontHeading{"sans"};
    std::vector<std::string> fontMono{"sans"};
    double size = 10.5;
    double lineHeight = 1.75;
    bool indent = true;
    bool justify = true;
    bool cjkEmphasis = true;                ///< 和文の中で閉じなかった ** を太字にする（closeCjkEmphasis）
    bool toc = false;
    int tocDepth = 2;
    bool numbering = true;
    int headingPageBreak = 0;
    bool hasHeader = false;                 ///< header が指定されたか（無ければ題名）
    std::string header;
    bool hasFooter = true;
    std::string footer = "{page} / {pages}";
    std::string links = "footnote";         ///< footnote / inline / none
    std::string linkColor;                  ///< リンクの文字色（"#rrggbb"。空なら付けない。ビューワーが使う）
    Value math = Value::makeMap();          ///< handler: auto / microtex / command / none、command、res_dir
    Value mermaid = Value::makeMap();       ///< handler: auto / none、theme、font、font_scale
    std::string figureFormat = "図 {n}";
    std::string tableFormat = "表 {n}";
    std::string equationFormat = "({n})";
    std::string footnoteMarkerFormat = "{n}";
    std::string footnoteLabelFormat = "{n} ";
    bool footnotePerPage = false;
    bool titlePage = false;
    bool highlight = true;                  ///< C++ 版では効かない（Pygments が無い）
    std::string highlightStyle = "default";
    int tabWidth = 4;
    bool balanceLastPage = true;
    bool drawGuides = false;
    /// 入力の種類: markdown / text（ルビ・傍点・青空文庫の注記を読むテキスト。docs/text-notation.md）/ plain（そのまま）
    std::string format = "markdown";
    /// text / plain の文字コード: auto（判定する）/ utf-8 / utf-8-bom / utf-16le / utf-16be / shift_jis（CP932）/
    /// shift_jis_x0208 / shift_jis_2004（text::encodingFromName の名前）
    std::string encoding = "auto";
    int tcyDigits = 2;                      ///< text の縦書きで自動の縦中横にする半角数字の桁数（0〜4）
    std::string latinLanguage = "en";       ///< text で英字の続きに付ける言語（空なら付けない）
    bool verticalQuotes = true;             ///< text の縦書きで和文の “ ” を 〝 〟 で組む
    int uprightCapitals = 0;                ///< text の縦書きで正立させる略語の字数（0 = しない）

    /// mapping の値で上書きする。知らないキーは警告を返す
    std::vector<std::string> update(const Value& map);
};

/// Flow のブロックに対応する入力の行範囲（0 始まりの半開区間。ビューワーの位置の対応付け・エディタとの同期に使う）
struct SourceRange {
    int begin = -1;
    int end = -1;
    bool valid() const { return begin >= 0; }
};

/**
 * 信頼できない文書（ダウンロードしたもの等）を開くときの制限。ビューワーが Converter に渡す。front matter からは変えられない。
 * 既定はすべて許す（自分の文書を PDF にするコマンドラインと同じ）
 */
struct Safety {
    bool allowCommands = true;       ///< 外部コマンドのハンドラ（math.handler: command）を許す
    bool allowNetworkPaths = true;   ///< 文書のフォルダの外の UNC（\\host\share、//host/share）を開く
    uint64_t maxFileBytes = 0;       ///< 読むファイル（画像・フォント・ハイフネーションのパターン）の上限。0 = 無制限
    uint64_t maxImagePixels = 0;     ///< 画像の画素数の上限（幅 × 高さ。展開の前に見る）。0 = 無制限

    /// 信頼できない文書向けの値（コマンドなし、文書のフォルダの外のネットワークのパスなし、256MB、64M 画素）
    static Safety untrusted();
};

/// ネットワークに触れるパスか: 字面がネットワーク（UNC・\\?\UNC・//host）か、パスの途中か末尾のシンボリックリンクが
/// ネットワークを指す。ネットワークの行き先にはファイルシステムで触れずに判定する（ビューワーで文書のリンクを開く前など）
bool reachesNetwork(const std::string& path);

/**
 * 変換器。convert() で Flow を作り、layout() でページにする。fonts / registry は Converter が持つので、
 * ページ（表示リスト）を描き終わるまで Converter を生かしておくこと
 */
class Converter {
public:
    /// overrides は front matter より優先する設定（コマンドライン）。baseDir は画像・フォントの相対パスの基準
    explicit Converter(Options options = {}, std::string baseDir = ".", Value overrides = Value::makeMap(),
                       Safety safety = {});
    ~Converter();
    Converter(const Converter&) = delete;
    Converter& operator=(const Converter&) = delete;

    /**
     * Markdown（UTF-8）→ Flow。format が text / plain なら、markdown はファイルのバイト列のまま渡す（文字コードを判定して読む）。何度呼んでもよい（エディタのプレビューで書き換えのたびに変換し直すなど）。呼ぶたびに
     * 前の Flow・行範囲・警告を捨て、設定を構築時のものに戻してから front matter と overrides を当て直す。フォントは
     * 前と同じキー・同じ指定なら開いたものをそのまま使う
     */
    const block::Flow& convert(const std::string& markdown);
    /// ページ列に組む
    std::vector<page::Page> layout();
    /// 判型を差し替えて組む（ビューワーの縦長 1 ページなど。設定の判型は pageSequence() で取って書き換える）
    std::vector<page::Page> layout(const page::PageSequence& seq);
    /// 連続モードで組む（ビューワー用。FlowLayouter::layoutContinuous。master の幅と余白で組み、高さは使わない）
    page::ContinuousDocument layoutContinuous(const page::PageMaster& master,
                                              const page::ContinuousOptions& copts = {});
    /// 組むときに使うシェイピングのキャッシュ（layout / layoutContinuous で共有。幅を変えた組み直しで当たる）
    inl::ShapeCache& shapeCache();
    page::PageSequence pageSequence() const;

    const block::Flow& flow() const;
    const Options& options() const;
    font::FontSet& fonts();
    obj::ObjectRegistry* registry();
    const std::vector<std::string>& warnings() const;
    /**
     * flow().blocks と同じ長さ・同じ並びの、各ブロックの元の行範囲。1 つの Markdown のブロックから複数の Flow の
     * ブロック（入れ子の箇条書きで分けたもの、表とキャプション等）ができたときは同じ範囲になる。ソースに文字の無い
     * ブロック（罫線・題・目次・索引など）は前後のブロックの間（前の終わり〜次の始め）にする
     */
    const std::vector<SourceRange>& sourceRanges() const;
    /// format が text / plain のとき、読んだ文字コード（markdown では UTF-8 として扱うので nullopt）
    std::optional<text::TextEncoding> sourceEncoding() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// 結果（ページ数と警告）
struct ConvertResult {
    bool ok = false;
    int pages = 0;
    std::string output;
    std::vector<std::string> warnings;
    /// 段階ごとの時間（秒）: Markdown → Flow（フォントの準備を含む）、組版、PDF、PNG
    double convertSeconds = 0.0;
    double layoutSeconds = 0.0;
    double pdfSeconds = 0.0;
    double pngSeconds = 0.0;
};

/**
 * Markdown ファイル → PDF。output が空なら入力と同名の .pdf。pngDpi > 0 なら各ページの PNG（<stem>_p<n>.png）も出す。
 * パスは UTF-8
 */
ConvertResult convertFile(const std::string& input, const std::string& output = std::string(),
                          const Options& options = {}, double pngDpi = 0.0,
                          const Value& overrides = Value::makeMap());

/// ファイルの読み書き（UTF-8 のパス。Windows でも日本語のパスが通る）
bool readFileBytes(const std::string& path, std::string& out);
bool writeFileBytes(const std::string& path, const std::string& bytes);
bool fileExists(const std::string& path);

} // namespace typeset::md

#endif // TYPESET_TOOLS_MD_CONVERT_HPP
