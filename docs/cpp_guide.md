# typeset C++ リファレンス

縦書き・横書きの日本語組版（JLReq 水準）を 1 つのエンジンで行い、同一の組版結果をラスタ / PDF / SVG へ出す
C++17 ライブラリ。この文書はヘッダのコメントから生成したリファレンスの入口で、全体の流れと主要な型を示す。
設計の背景は `検討.md`、型と処理の具体化は `設計.md`、進捗と積み残しは `実装.md`（リポジトリ）にある。

## 使い方の流れ

```cpp
#include "typeset/font/font_set.hpp"
#include "typeset/block/block.hpp"
#include "typeset/page/flow_layouter.hpp"
#include "typeset/backend/pdf_writer.hpp"
using namespace typeset;

font::FontSet fonts;
fonts.loadFile("data/NotoSerifJP-Regular.otf", "serif-ja");   // キーで引く。family 名でも引ける

TextStyle body;                       // 文字スタイル（フォント列・サイズ・色…）
body.font.family = {"serif-ja"};
body.size = 10.5f;

block::Flow flow;                     // ブロックの列（段落・見出し・表・画像・目次…）
inl::Paragraph p = inl::Paragraph::plain(u"吾輩は猫である。", body);
p.annotations.push_back(inl::Annotation::ruby(0, 2, u"わがはい"));
flow.addParagraph(p);

page::PageSequence seq;               // 判型・余白・段・柱・ノンブル
seq.master.size = page::paper::A5;
seq.master.writingMode = WritingMode::VerticalRl;

page::FlowLayouter layouter(fonts);
std::vector<page::Page> pages = layouter.layout(flow, seq);   // 流し込み（相互参照・目次は多パス）

backend::PdfWriter pdf;
for (const page::Page& pg : pages) pdf.addPage(pg.dl);
pdf.save("out.pdf");
```

1 段落だけ組みたいときは `inl::ParagraphLayouter::layout()` で `inl::ParagraphFragment`（行の列）を得て、
`inl::emitParagraph()` で表示リスト（`dl::DisplayList`）にする。表示リストは 3 つの backend（
`backend::RasterRenderer` / `backend::PdfWriter` / `backend::SvgWriter`）がそのまま描く。

## レイヤーと主要な型

| 層 | 主要な型 | 役割 |
|---|---|---|
| `typeset` | `Pt` `Point` `Rect` `Matrix` `Color` `Paint` `Path`（geom.hpp）、`WritingMode`（writing_mode.hpp）、`TextStyle` `TextLayer` `TextShadow` `TextDecoration` `ParagraphStyle` `SpacingOptions` `BreakOptions`（style.hpp） | 幾何・書字方向・スタイル。文字の外観は塗り＋縁取りのほか、影・多層の縁取り（`layers`）・下線・打消し線。塗りは `Paint`（単色／線形・放射グラデーション。`Color` から暗黙変換） |
| `typeset::font` | `FontSet` `FontDeclaration` | フォントをキー／family 名で引き、文字カバレッジでフォールバックを解決。同じ family の複数 face から weight / italic の最近傍を選ぶ（無ければフェイクボールド／斜体）。`declare()` はメタデータだけ登録して初回使用時に開く。`setLanguageFonts()` で言語ごとに先に試す family。バリアブルフォントは `FontSpec::variations` / weight で軸を固定した別 Face（`instance()`）。シェイピング用の `hb_font_t` も持つ |
| `typeset::text` | `CharClass` `SpacingTable`（JLReq 附属書 A・表 3）、`orientation`（UAX #50）、`line_break`（UAX #14）、`Hyphenator` `HyphenationDictionary`（Liang のパターン） | 文字クラスとアキ量、向き、分割機会。双方向（UAX #9）は shaper が glyphware の SheenBidi で解き、行ごとに視覚順へ並べ替える（`ParagraphStyle::direction`） |
| `typeset::inl` | `Paragraph` `InlineRun` `Annotation`、`ParagraphLayouter` `ParagraphFragment` `LineBox`、`LineShapeProvider`、`shapeText()` | 行内組版。Box / Glue / Penalty 列を Greedy / Knuth–Plass で解く。ルビ・縦中横・圏点・割注・字取り・行内画像／オブジェクト／プレースホルダ（`addPlaceholder`）・脚注記号 |
| `typeset::inl`（組版オプション） | `BreakOptions::wrap`（Mixed / Char / Word / None）、`SpacingOptions::kinsoku`（Strict / Normal / Loose）と禁則の追加・除外、`ParagraphStyle::hangingIndent` `ellipsis` `tabStops`、`Annotation::indent` `moveTo` `offset`、`fitParagraph()` `originInBox()` | 折返し・禁則・字下げ・タブ・自動縮小・箱の中での揃え |
| `typeset::inl`（タグ記法） | `parseTaggedText()` `stripTags()`（tag_parser.hpp） | richtext 互換のタグ付きテキスト → `Paragraph` ＋ リンク・マーカー・プレースホルダ |
| `typeset::inl`（取り出し口） | `charBoxes()` `rectsFor()` `placeholderRects()` `hitTest()` `caretRect()` `measureText()`、`emitParagraph(..., maxChars)` | 組んだあとの問い合わせ。文字の箱、文字範囲 → 矩形（リンク・選択）、プレースホルダの位置、点 → 文字、キャレット、1 行計測。`maxChars` で組み直さずに途中まで描く（段階表示） |
| `typeset::block` | `Flow`、`ParagraphBlock` `HeadingBlock` `RuleBlock` `SpacerBlock` `LabeledBlock` `SectionBlock` `ImageBlock` `TableBlock` `ListBlock` `TocBlock` `IndexBlock` `ObjectBlock`、`BlockStyle` | ブロックの列と改ページ制御（orphans / widows / keepWithNext / keepTogether / spanColumns） |
| `typeset::inl`（組み直し） | `ShapeCache`、`ParagraphLayouter::setShapeCache()` | 行長に依存しないシェイピングと Box / Glue / Penalty 列を使い回す（幅を変えた組み直しが速くなる） |
| `typeset::page` | `PageMaster` `PageSequence` `Margins` `RunningText` `Region`、`FlowLayouter` `FlowLayoutOptions`、`Page` `PlacedParagraph` | 判型・段・柱・ノンブル。Flow をページ列へ流し込み、採番・相互参照・目次・索引・脚注を多パスで解く。描いた段落は `Page::paragraphs` に残る（あとで文字を引くため） |
| `typeset::page`（連続モード） | `FlowLayouter::layoutContinuous()`、`ContinuousDocument` `BlockResult` `ContinuousOptions` `ContinuousHeading` `Anchor` | ページに分けず 1 本に組み、ブロックごとの表示リストで返す（ビューワー用）。範囲だけの組み直し |
| `typeset::dl` | `DisplayList`、`GlyphRun` `PathItem` `RectItem` `ImageItem` `Group` `Bookmark`、`glyphMatrix()`、`conservativeBounds()` `BandIndex` | レイアウトと backend の分割線。グリフ変形は 1 箇所。要素の外接矩形と縦の帯の索引（間引き描画） |
| `typeset::view` | `DocumentIndex` `renderRows()` `renderColumns()`、`hitText()` `selectionRects()` `selectedText()` `linkAt()` `anchorPosition()` `findText()` `ScrollAnchor` | 連続モードの文書を場所で引いて見える行だけ描く。点 → 文字・選択・コピー・リンク・検索・組み直しの前後の位置の控え |
| `typeset::backend` | `RasterRenderer` `PdfWriter` `SvgWriter` | 表示リストの描画。PDF は Identity-H・サブセット・Flate・しおり・fsType 判定。ラスタは `RasterOptions::antialias = false` でカバレッジを 2 値化できる（小サイズのゲーム用途。C++ のみ） |
| `typeset::image` | `Image`、`loadFile()` `encodePng()` | 画像の読み込み（stb_image）と PNG 出力 |
| `typeset::obj` | `ObjectRegistry` `ObjectRequest` `ObjectResult`、`importSvg()` | 外部オブジェクト（数式・グラフ）の差し込み口。関数／外部コマンドのハンドラ、SVG サブセット読み込み |
| `typeset::handlers` | `makeMicroTexHandler()`（`handlers/microtex`）、mermaid（`handlers/mermaid`） | 外部オブジェクトのハンドラの実装。LaTeX 数式（MicroTeX）と mermaid の図（flowchart / sequence / pie / state / class / er / gantt）。どちらも任意のターゲット |
| `typeset::md`（`tools/md`） | `Converter` `Options` `Safety` `SourceRange`、`reachesNetwork()` | Markdown（md4c）→ Flow。Python 版 `jtypeset.md` と同じ記法・設定。ライブラリ本体とは別のターゲット `typeset_md` |

## 座標と単位の約束

- 文書内部の単位は **pt**。ページ座標は左上原点・y-down。ラスタは dpi/72 を掛ける
- 行内は論理座標（`inline_` = 送り方向、`block` = 行の中心線からのずれ。縦組みは右が正、横組みは下が正）で組み、
  物理化は `inl::emitParagraph()` の 1 箇所。注記（ルビ・圏点）の付く側は `inl::annotationSide()`（縦: 右、横: 上）
- ブロック軸は「em box の中心＝行の中心線」。横組みのベースラインは第一候補フォントから `inl::baselineOffset()` で決める
- 和文組版は Box / Glue / Penalty 列を解く（禁則は Glue 直前の Penalty(∞)、ぶら下げは幅が負の Penalty、
  和字間には `SpacingOptions::kanjiSkipStretch` の伸び）
- 本文中の `{page}` `{pages}` `{title}`（柱・ノンブル）、`{ref:label}` `{page:label}`（相互参照）、`{fig}` `{table}` `{eq}`
  （キャプションの番号）、`{index:よみ|用語}`（索引）は `page::FlowLayouter` が置換・収集する。
  `InlineRun::literal` を立てた run は置換しない

## 文字の装飾と塗り

```cpp
TextStyle body;
body.underline = TextDecoration{};                       // 下線（縦組みでは右側の傍線）
body.strikethrough = TextDecoration{Color::rgb(200, 0, 0)};
body.shadow = TextShadow{Color::rgba(0, 0, 0, 110), Point{0.7f, 0.7f}, 1.2f};   // 色・ずらし・ぼかし半径

Stroke outer{Color::rgb(30, 60, 160), 1.6f};             // 二重縁取りは層で
Stroke inner{Color::rgb(255, 255, 255), 0.8f};
body.layers = {TextLayer::outlined(outer), TextLayer::outlined(inner),
               TextLayer::filled(Color::rgb(30, 60, 160))};

body.fill = Paint::linear(Point{0, 0}, Point{1, 0},      // 既定は対象の外接矩形の 0〜1
                          {{0.0f, Color::rgb(220, 30, 30)}, {1.0f, Color::rgb(20, 80, 220)}});
```

`Paint` は `Color` から暗黙に作れるので、単色のときは今までどおり色を代入すればよい。グラデーションの座標系は
`PaintUnits::BoundingBox`（対象の外接矩形。**GlyphRun 単位**なので face が変われば区切れる）と `PaintUnits::UserSpace`
（ページ座標 pt。行や文書をまたいで 1 本にしたいとき）から選ぶ。

## フォントの選び方

```cpp
font::FontSet fonts;
fonts.loadFile("NotoSerifJP-Regular.otf", "serif");
fonts.loadFile("NotoSerifJP-Bold.otf", "serif-b");       // family 名が同じなので weight で選ばれる

font::FontDeclaration decl;                              // 初回に使うまで開かない
decl.key = "sans-sc";
decl.path = "NotoSansSC-Regular.otf";
decl.languages = {"zh"};
decl.ranges = {{0x4E00, 0x9FFF}};                        // カバレッジを宣言すれば開かずに判定できる
fonts.declare(decl);
fonts.setLanguageFonts("zh", {"sans-sc"});               // 中国語の run だけ別フォント

body.font.weight = 700;                                  // 太字の face があればそれ、無ければ合成ボールド
body.font.variations = {{"wght", 350.0f}, {"wdth", 87.5f}};   // バリアブルフォントの軸
body.features = {"palt"};                                // OpenType feature
body.emojiPresentation = EmojiPresentation::Text;        // 絵文字を字形で（Emoji でカラー、Auto は VS15/VS16 に従う）
```

## 折返し・禁則・ハイフネーション

```cpp
ParagraphStyle ps;
ps.lineBreak.wrap = WrapMode::Char;              // 欧文の語中でも切る（Word / None もある）
ps.spacing.kinsoku = KinsokuLevel::Normal;       // 弱い禁則
ps.spacing.lineStartProhibited = u"ヶ";           // 文字クラスより優先の追加・除外
ps.ellipsis = u"…";                              // 行数上限で切れたときの省略記号
ps.hangingIndent = 1.0f;                         // 2 行目以降の字下げ（em）
ps.tabStops = {TabStop{50.0f}, TabStop{200.0f, TabAlign::Right}};
ps.direction = Direction::Rtl;                   // 基底方向（行内の双方向は UAX #9 で常に並べ替える）
ps.rotation = 15.0f;                             // 段落全体を回す（度。行頭を中心に時計回り）

text::HyphenationDictionary hyph;                // 欧文のハイフネーション（TeX のパターン）
hyph.forLanguage("en").addPatternFile("hyph-en-us.tex");
ps.lineBreak.hyphenation = &hyph;                // 所有しないので、組版の間は生かしておくこと
```

パターンが無くても本文中のソフトハイフン `U+00AD` は常に分割位置になる（字面は出ない）。
辞書は `TextStyle::language` で引き、見つからなければ**最初に足した言語**（`setDefaultLanguage()` で変えられる）に落ちる。
和文の文書に混ざる英単語を英語のパターンで割る、という使い方がそのまま動く。

## 組んだあとの問い合わせ

リンク・ヒットテスト・キャレット・段階表示は `inl/paragraph.hpp` の取り出し口で作る。`origin` は `emitParagraph()` に
渡すものと同じ「1 行目の行頭」。

```cpp
const inl::ParagraphFragment frag = layouter.layout(para, wm, shape);
const Point origin{20.0f, 30.0f};

for (const inl::CharBox& b : inl::charBoxes(frag, wm, 0)) {        // 行 0 の文字ごとの箱
    const Rect r = b.rect(wm, inl::lineOriginOf(frag, wm, origin, 0));
}
const std::vector<Rect> link = inl::rectsFor(frag, wm, origin, 3, 8);   // 文字範囲 → 行ごとの矩形
const auto hit = inl::hitTest(frag, wm, origin, Point{45, 30});        // 点 → 文字
const auto caret = inl::caretRect(frag, wm, origin, 5);
const auto phs = inl::placeholderRects(frag, wm, origin);              // addPlaceholder した空箱の位置
inl::emitParagraph(page, frag, wm, origin, 0, 12);                     // 12 文字目まで描く（組み直さない）

const inl::TextMetrics m = inl::measureText(fonts, u"見出し", body);    // 折り返さない 1 行の計測
const inl::FitResult fit = inl::fitParagraph(layouter, para, wm, shape, 3);   // 3 行に収まるまで縮める
const Point o = inl::originInBox(fit.fragment, wm, Rect{10, 10, 150, 90}, BlockAlign::Center);
```

## タグ記法

ゲームのタグ付きテキスト（`<b>` `<ruby>` `<color>` `<outline>` `<link>` …）は `inl/tag_parser.hpp` で段落にする。
書式は [タグ記法](tags.md) を参照。

```cpp
inl::TagParseOptions opts;
opts.baseStyle = body;
const inl::TagParseResult r = inl::parseTaggedText(u"<ruby text=\"わがはい\">吾輩</ruby>は<b>猫</b>である。", opts);
// r.paragraph をそのまま組む。r.links / r.markers / r.placeholders / r.errors も返る
```

## ビューワー向け: 連続モードと view

画面でスクロールして読むものは、ページに分けずに 1 本で組む**連続モード**を使う。結果は最上位のブロックごとの表示リストで、
ブロックは文書の縦位置（`top`）の順に隙間なく並ぶ。見出しの番号・図表番号・`{ref:}`・目次は 1 パスで決まる
（目次にページ番号は無く、索引は置かない）。脚注は文末か節末にまとめる（`ContinuousOptions::notes`）。横組みだけ。

```cpp
#include "typeset/page/flow_layouter.hpp"
#include "typeset/view/document_view.hpp"
#include "typeset/view/document_text.hpp"

page::FlowLayouter layouter(fonts);
layouter.setShapeCache(std::make_shared<inl::ShapeCache>());     // 幅を変えた組み直しで使い回す

page::PageMaster master;                                         // 幅と左右・上下の余白だけを使う
master.size = {600.0f, 0.0f};
page::ContinuousDocument doc = layouter.layoutContinuous(flow, master);

view::DocumentIndex index(doc);                                  // ブロックの二分探索＋ブロック内の帯
backend::RasterRenderer renderer;
std::vector<uint32_t> tile(width * 256, 0xFFFFFFFFu);            // 背景は先に塗っておく
view::renderRows(renderer, index, scale, 0.0f, scrollPx, tile.data(), width, 256, width);   // 見えている行だけ描く

auto pos = view::hitText(doc, Point{x, y});                       // 点 → 文字（文書座標 pt）
std::u16string text = view::selectedText(doc, a, b);             // 段落は改行、表は TSV
auto link = view::linkAt(doc, Point{x, y});                       // InlineRun::link を持つ文字の上なら href
auto y = view::anchorPosition(doc, "heading:3");                 // 文書内リンクの行き先（BlockStyle::label、見出し、脚注）
auto hits = view::findText(doc, u"組版");
```

窓の幅を変えたときは、見えている所からブロックの範囲だけ組み直せる（`ContinuousOptions::firstBlock` / `endBlock` と
`resumeFrom` に前の結果。各ブロックの `BlockResult::resume` が採番の状態を持つ）。組み直しの前後で同じ行を見せるには、
組み直す前に `view::scrollAnchorAt(doc, top)` で控え、組み直したあとで `view::resolveScrollAnchor()` で新しい上端を得る。

`renderRows` はブロックを自分の上端を 0 行目とする座標で描き、`RasterRenderer::render` の `deviceTop` で描く行を動かす。
同じ倍率なら、行をどう分けて描いても（タイルの切り方によらず）結果のピクセルは同じになる。

判型の書字方向が縦組み（右から左、`WritingMode::VerticalRl`）なら、連続モードも縦組みで組み、ブロックは右から左へ並ぶ
（行の長さは判型の高さから上下の余白を引いたもの。`VerticalLr` は横組みで組む）。文書座標の x は右端が 0 で左へ負になり、
`BlockResult::top` と `ContinuousDocument::height` は右端からの距離と横幅を表す。描くのは列の範囲を描く `renderColumns`。
`hitText` などの「位置」（`blockAt`・`selectionRects` の範囲・`anchorPosition`・`ScrollAnchor`）も右端からの距離で、
点からは `view::positionOf(doc, p)`（横組みは y、縦組みは −x）で求める。

```cpp
master.writingMode = WritingMode::VerticalRl;
master.size = {0.0f, 500.0f};                                    // 高さと上下・左右の余白を使う
page::ContinuousDocument doc = layouter.layoutContinuous(flow, master);
view::DocumentIndex index(doc);
// 画面の右端に文書の右端を合わせ、左へ scrollPx 送った所を描く（devLeft は負）
view::renderColumns(renderer, index, scale, 0.0f, -scrollPx - width, tile.data(), width, height, width);
```

これらを使ったビューワーの実例が [mdyomu](https://github.com/wamsoft/mdyomu) にある（SDL3。タイル描画・幅に合わせた組み直し・選択・検索・リンク・目次）。

## Markdown 変換器（C++、`typeset_md`）

`tools/md/` の `typeset_md` は Python 版 `jtypeset.md` と同じ記法・front matter を C++ で読む（コマンドライン版は `md2pdf`。
[Markdown → PDF の手引き](markdown.md) の §8）。

```cpp
#include "md_convert.hpp"   // target_link_libraries(... typeset_md)

md::Converter conv(md::Options{}, "path/to/doc-folder", md::Value::makeMap(), md::Safety::untrusted());
conv.convert(markdownUtf8);                        // Flow を作る（front matter も読む）
std::vector<page::Page> pages = conv.layout();     // ページに組む（layoutContinuous で連続モード）
for (const std::string& w : conv.warnings()) { /* 読めない画像・未対応の記法など */ }
const auto& ranges = conv.sourceRanges();          // Flow のブロックごとの元の行範囲（エディタとの同期）
```

プレーンテキストは `format` を overrides で渡し、ファイルのバイト列をそのまま `convert` に渡す（文字コードを判定して読む。
判定した文字コードは `conv.sourceEncoding()`）。記法は [テキストの記法](text-notation.md)。行ごとに解くだけなら
`typeset/notation/notation.hpp` の `notation::parseLine`（エディタの色分け用の記法の範囲も返す）、文字コードは
`typeset/text/encoding.hpp` の `text::decodeText` / `encodeText`（保存のときに元の文字コードへ戻す）を直接使える。

```cpp
md::Value ov = md::Value::makeMap();
ov.set("format", md::Value::makeString("text"));        // text / plain
ov.set("writing", md::Value::makeString("vertical"));
md::Converter textConv(md::Options{}, "path/to/doc-folder", ov);
textConv.convert(fileBytes);                             // UTF-8・UTF-16・Shift_JIS
```

ダウンロードした文書など**信頼できない Markdown** を開くときは `md::Safety::untrusted()` を渡す。外部コマンドのハンドラ
（`math.handler: command`）を使わない、文書のフォルダの外のネットワークのパス（UNC・シンボリックリンク経由も）を開かない、
読むファイルの大きさと画像の画素数に上限を付ける。front matter からは変えられない。入れ子の深さ・脚注の展開回数・mermaid の
図の大きさ・SVG の展開量などの上限は、Safety によらず常に掛かる。ビューワーで文書のリンク先を開く前には
`md::reachesNetwork()` でネットワークに触れないかを確かめられる。

## 拡張点

- **行の形**: `inl::LineShapeProvider::at(lineIndex, extraBlock)` を実装すると行ごとの行長・字下げを与えられる
  （回り込みの `page::RegionLineShape` がこれ。吹き出しなどの形もここで）
- **外部オブジェクト**: `obj::ObjectRegistry::add()` に関数を登録すると、`inl::Paragraph::addObject()` /
  `block::ObjectBlock` から呼ばれ、返した箱（大きさ・ベースライン）で配置される。`addCommand()` なら外部コマンドの
  標準出力（SVG）を読む。`handlers/microtex/` が MicroTeX（LaTeX 数式）、`handlers/mermaid/` が mermaid の図を
  この口でつないだ例
- **出力先**: `dl::DisplayList` を受けて描くものを書けば backend が増える（`dl::Item` の variant を訪問する）

## サンプル

`samples/` に用途別の例がある: `sample_dl`（表示リスト直書き）、`sample_inline`（縦横同一文）、`sample_script`（台本）、
`sample_novel`（小説 2 段）、`sample_tech`（技術文書）、`sample_report`（レポート: 目次・採番・図表番号・脚注・索引）、
`sample_objects`（外部オブジェクト）、`sample_text_style`（装飾とフォント）、`sample_game`（タグ記法と取り出し口）、
`sample_intl`（多言語・ハイフネーション）、`handlers/microtex/sample_microtex`（LaTeX 数式）、`handlers/mermaid/sample_mermaid`（mermaid の図）。
すべてリポジトリルートで実行し、`data/` のフォントを読む（`make samples` でまとめて走る）。
一覧と画像は [サンプル](samples.md)。
