# Markdown → PDF の手引き

`jtypeset-md` は Markdown を typeset で組版して PDF にします。見出しの採番・目次・索引・脚注・表・図・数式・ルビなど、
レポートや小説に必要な要素を Markdown の記法（と少しの拡張）で書けます。

C++ 版の `md2pdf`（`tools/md2pdf/`、CMake の `TYPESET_BUILD_TOOLS`）も同じ記法・front matter・オプションを受けます。
Python を入れずに使えます。違いは §8 にまとめました。

## 1. インストール

```bash
pip install "jtypeset[md]"            # markdown-it-py / mdit-py-plugins / PyYAML
pip install "jtypeset[md,highlight]"  # + Pygments（コードブロックの色付け。無くても単色で組める）
pip install matplotlib                # 任意: 数式を MicroTeX でなく matplotlib の mathtext で組むとき
```

確認:

```bash
jtypeset-md --help
```

## 2. 最初の 1 枚

`hello.md`:

```markdown
---
title: はじめての組版
author: 名前
paper: A5
---

# 見出し

本文は既定で一字下げになり、行末は両端揃えです。**強調**、*斜体*、`コード`、リンクは
[typeset](https://github.com/wamsoft/jtypeset) のように書けます（URL は脚注に落ちます）。

- 箇条書き
- 二つ目

> 引用。
```

```bash
jtypeset-md hello.md            # hello.pdf ができる
jtypeset-md hello.md --png 120  # hello_p1.png … も出す（確認用）
```

`**強調**` の太字は、同じ書体の Bold（`data/NotoSerifJP-Bold.otf`、Windows の游明朝 Demibold、Linux の Noto CJK Bold など）が
見つかればそれを使い、無ければ合成します。

フォントを指定しなければ、カレントの `data/` の Noto → OS のフォント（Windows: 游明朝・游ゴシック、macOS: ヒラギノ、
Linux: Noto CJK）の順に探します。見つからなければエラーになるので、`--font` か front matter の `fonts` で指定してください。
絵文字は `data/` の Noto 絵文字フォント（`make fontdata`）か OS のカラー絵文字フォント（Segoe UI Emoji / Apple Color Emoji /
Noto Color Emoji）が見つかれば自動でフォールバックに加わり、PDF / SVG / PNG のどれでもカラーで組まれます（縦組みでは正立）。

## 3. コマンドラインオプション

| オプション | 内容 |
|---|---|
| `-o OUT` | 出力 PDF（既定: 入力と同名の `.pdf`） |
| `--paper A4\|A5\|B5\|B6\|文庫\|新書\|148x210mm` | 判型 |
| `--landscape` | 横置き |
| `--vertical` | 縦組み |
| `--columns N` | 段数 |
| `--font PATH`（複数可） | フォントファイル。最初のものが本文の第一候補。TTC も可 |
| `--font-body KEY` `--font-heading KEY` | 本文・見出しの family（読み込んだフォントのキー） |
| `--size PT` | 本文サイズ |
| `--toc` | 先頭に目次 |
| `--no-numbering` | 見出しを採番しない |
| `--no-indent` | 段落の一字下げをしない |
| `--math <handler>` | 数式ハンドラ（`auto` / `microtex` / `mathtext` / `none` / `command:<cmd>`） |
| `--png DPI` | 各ページを PNG にも出す |
| `--guides` | 版面と段の枠を描く（レイアウト確認用） |

コマンドラインの指定は front matter より優先します。

## 4. front matter（文書の設定）

Markdown の先頭に `---` で囲んだ YAML を書きます。キーは `snake_case` でも `kebab-case` でも構いません。

```yaml
---
title: 組版エンジン評価レポート
author: 組版基盤チーム
date: 2026 年 9 月 8 日
paper: A4                 # A4 / A5 / B5 / B6 / 文庫 / 新書 / "148x210mm"
landscape: false
writing: horizontal       # horizontal / vertical
direction: auto           # auto / ltr / rtl（段落の基底方向。行内のアラビア文字・ヘブライ文字は常に双方向で並ぶ）
wrap: mixed               # mixed / char / word / none（折返し: 既定は和文が字ごと・欧文が語ごと）
lang: ja                  # 本文の言語（BCP47）
hyphenation: hyph-en-us.tex   # 欧文のハイフネーション（TeX のパターン。{en: 〜.tex} と言語ごとにも書ける）
                              # 本文が lang: ja でも、最初に読んだ言語のパターンで欧文の単語を割る
kinsoku: strict           # strict / normal / loose（禁則の強さ。狭い段では normal / loose で行末が揃いやすい）
ruby-offset: 0            # ルビと親文字の間隔（親文字の em）
columns: 1
column-gap: 0             # 段間（pt。0 で既定の 2 字 = 本文の大きさの 2 倍）
margin: 20                # mm。{top: 25, bottom: 20, inner: 22, outer: 18} も可
fonts:                    # フォントファイル（相対パスは Markdown の場所から）
  - fonts/NotoSerifJP-Regular.otf
  - {path: fonts/NotoSansJP-Regular.otf, key: sans}
  - {path: C:/Windows/Fonts/YuGothM.ttc, key: yugo, index: 0}
  - {path: fonts/NotoSerifJP-Bold.otf, key: serif-b, family: [serif], weight: 700}   # 同じ family の太字（**強調** で使われる）
  - {path: fonts/NotoSansSC-Regular.otf, key: sans-sc, languages: [zh]}             # 中国語のテキストで先に試す
  - {path: fonts/big.otf, key: big, lazy: true}    # lazy: true でも初回使用時まで開かない
font-languages: {zh: [sans-sc]}   # 言語 → 先に試す family（宣言の languages と同じ意味）
font-body: [serif]        # 本文の family（キー）。最初に無い字は次へフォールバック
font-heading: [sans]
font-mono: [sans]
size: 10.5
line-height: 1.75
indent: true              # 一字下げ
justify: true             # 両端揃え
cjk-emphasis: true        # 和文の中で閉じなかった **…** を太字にする（下の「段落」）
toc: true                 # 先頭に目次（本文の [toc] でも置ける）
toc-depth: 2
numbering: true           # 見出しの採番（1. / 1.1 / 1.1.1）
heading-page-break: 0     # このレベル以下の見出しで改ページ（1 なら章ごとに改ページ）
header: "{title}"         # 柱。"" （空文字）で無し。null は既定（題名）と同じ。{page} {pages} {title} {author} {date} が使える
footer: "{page} / {pages}"
links: footnote           # footnote / inline / none
math:
  handler: auto           # auto（MicroTeX があれば使う）/ microtex / mathtext / command（command: "..."）/ none
mermaid:
  handler: auto           # auto（組み込みがあれば ```mermaid を図にする）/ none（コードのまま）
  theme: default          # default / neutral
  font_scale: 0.9         # 図の文字の大きさ（本文に対する比）。font: [sans] で family も選べる（既定は見出しの family）
highlight: true           # コードブロックの色付け（Pygments）
highlight-style: default  # Pygments のスタイル名
tab-width: 4
footnote-per-page: false  # 脚注番号をページごとに 1 から
footnote-marker-format: "{n}"
footnote-label-format: "{n} "
figure-format: "図 {n}"
table-format: "表 {n}"
equation-format: "({n})"
---
```

`fonts:` を書かないときは、serif / sans の既定のフォントを次の順で探します: Markdown のフォルダの `data/NotoSerifJP-Regular.otf`
（sans は `NotoSansJP-Regular.otf`、太字は `-Bold`）→ 今のフォルダの `data/` → **共有フォントフォルダ** → OS のフォント（游明朝・ヒラギノ・Noto CJK など）。
共有フォントフォルダは、同じフォントを使う複数のアプリが 1 組だけ持つための場所です
（Windows `%LOCALAPPDATA%\wamsoft\fonts`・`%ProgramData%\wamsoft\fonts`、macOS `~/Library/Application Support/wamsoft/fonts`・
`/Library/Application Support/wamsoft/fonts`、Linux `~/.local/share/wamsoft/fonts`・`/usr/share/wamsoft/fonts`）。
C++ は `typeset/font/font_files.hpp`、Python は `jtypeset.shared_font_dirs()` などで同じ場所を引けます。

キーの一覧は `jtypeset.md.Options` のフィールドです（`python -c "import jtypeset.md as m; help(m.Options)"`）。

## 5. 記法

### 見出し・参照・しおり

```markdown
# 章の見出し {#sec-intro}
## 節の見出し
### 項の見出し
```

`numbering: true`（既定）なら `1.` `1.1` `1.1.1` と採番され、PDF のしおり（アウトライン）になります。
末尾の `{#label}` を付けると本文から参照できます:

```markdown
第 {ref:sec-intro} 章（{page:sec-intro} ページ）を参照。
```

`{ref:label}` は番号、`{page:label}` はページ番号に置き換わります。図・表・数式・見出しのどれにも使えます。
`{` をそのまま出したいときはコードスパン（`` `{…}` ``）に入れてください（コードは置換の対象外）。

### 段落

- 段落は空行で区切ります。既定で一字下げ（`indent: false` で無し）、両端揃え（`justify: false` で行頭揃え）
- 行末に空白 2 つ、または `<br>` で段落内の改行
- **強調**は太字、*斜体*は欧文だけが傾きます（和文は立てたまま）。`インラインコード` はゴシック体
- `**「選択」**を押す` のように、閉じの `**` が約物の直後で次が和字だと、CommonMark の規則では太字になりません。
  和字の隣にある `**` に限って組にし、太字にします（`cjk-emphasis: false` で CommonMark どおり）。`*` 1 つの斜体は対象外です
- `~~打消し線~~`（`<s>` `<del>` でも）と `<u>下線</u>`（`<ins>` でも）。縦組みの下線は右側の傍線になります
- リンク `[表示](URL)` は表示文字を本文に置き、URL を脚注へ落とします（`links: inline` で本文に、`none` で捨てる）

### 箇条書き

```markdown
- 項目
- 項目
    - 入れ子は 4 空白で
1. 番号付き
2. 二つ目。折り返した行は番号のぶん下がった位置から始まる
```

項目の中に置いたコードブロック・引用・表・2 つ目からの段落は、項目の本文の位置まで下げて置きます（項目の行頭から
4 空白、または番号のぶん下げて書く）。入れ子の記号は 2 段目が ◦、3 段目から ▪ です。番号は途中にブロックを挟んでも続きます。

### 引用

`>` の中には、段落のほかに箇条書き・コード・表・入れ子の引用も置けます。全体を 1 字下げ、左に線を引きます。

### コードブロック

````markdown
```python
def hello():
	print("タブは 4 桁のタブ位置に展開される")
```
````

背景付き・空白保持で組まれます。言語名があり Pygments が入っていれば色が付きます（`highlight: false` で切る）。
コードの中の `{…}` は置換されません。

### mermaid の図

言語名が `mermaid` の fence は、図として組みます（ブラウザも JavaScript も使いません）。

````markdown
```mermaid
flowchart TD
    A[原稿] --> B{レビュー}
    B -->|OK| C([入稿])
    B -->|直し| A
```
````

解析と配置（層状配置）は jtypeset が自前で行い、ノードの大きさは文字を実際に組んで測って決めます。
文字は PDF に字として埋め込まれます。mermaid.js と画素単位で同じ絵にはなりません。対応しているのは次のサブセットです。

- `flowchart` / `graph`（向き TB / TD / BT / LR / RL）。ノードの形 `[]` `()` `([])` `[[]]` `[()]` `(())` `{}` `{{}}` `[//]` `>]` など、
  線 `-->` `---` `-.->` `==>` `~~~` `--o` `--x` `<-->`、線のラベル（`-->|文字|` / `-- 文字 -->`）、`A & B --> C`。
  `subgraph id [見出し]` 〜 `end` は枠で囲みます（入れ子可）。subgraph の id を線の端に書く（`A --> sub1`）と、線は枠で止まります。
  subgraph の中の `direction` は、枠をまたぐ線が無いときに効きます。`classDef` / `class` / `:::` / `style` / `linkStyle` で
  塗り・線の色と太さ・破線・文字の色と太字を変えられます（`click` は無視）
- `sequenceDiagram`。`participant` / `actor`（`as` で別名）、メッセージ（`->>` `-->>` `-x` `-)` など）、`+` / `-` と
  `activate` / `deactivate`、`Note left of` / `right of` / `over`、`loop` / `alt` / `else` / `opt` / `par` / `critical` / `break`、`autonumber`
- `pie`（`title`、`showData`、`"名前" : 値`）
- `stateDiagram` / `stateDiagram-v2`。`[*]`、遷移とラベル、`state "名前" as id`、`id : 説明`、複合状態 `state id { … }`（入れ子・`direction`）、
  `<<fork>>` / `<<join>>` / `<<choice>>`、`note left of` / `right of`
- `classDiagram`。`class 名前 { … }`（属性・操作・`<<interface>>` などの注釈）、`名前 : メンバー`、ジェネリクス `~T~`、
  関係 `<|--` `*--` `o--` `-->` `--` `..>` `..|>` `..`（多重度 `"1"` `"*"`、ラベル）、`namespace`、`note` / `note for`
- `erDiagram`。関係（`||--o{` など。`--` 識別 / `..` 非識別、ラベル）、属性 `型 名前 PK "注釈"`、別名 `p[人]`
- `gantt`。`title` / `dateFormat` / `axisFormat` / `excludes weekends` / `section`、タスク（`done` / `active` / `crit` / `milestone`、
  id、開始は日付か `after id`、終了は日付・期間（`3d` `1w` `12h` など）・`until id`）

それ以外の図（`journey` / `mindmap` / `timeline` など）や構文エラーは、警告を出してコードブロックのまま組みます。
`mermaid: {handler: none}` で常にコードのまま出せます。

### 表（GFM）

```markdown
| 項目 | 説明 | 値 |
|:-----|:-----|---:|
| A    | 左揃え | 1 |
| B    | セル内は 1 段落 | 22 |

表: キャプションは直後の「表: 〜」で書く {#tab-a}
```

列幅は内容から自動で決まり（3 列以上は版面いっぱい）、ヘッダ行はページをまたぐと繰り返されます。
段より高い行は途中で分けて続きます。セル内で `|` を書くときは `\|`。

### 画像

```markdown
![キャプション。alt から取る {#fig-a}](figure.png)

文中の画像 ![](icon.png) は行の高さに合わせて行内に置かれる。
```

画像だけの段落は図になり、`{fig}` の番号（図 1）とキャプションが付きます。版面より大きい画像は段に合わせて縮みます。
PNG / JPEG / BMP を読めます（JPEG は PDF にそのまま入ります）。GIF は stb_image の脆弱性が直るまで読みません。

### 脚注

```markdown
本文[^1]。
[^1]: 注の本文。**強調**やコードも書ける。
```

記号は上付きの番号、注はその行が載った段の末尾に集まり、本文との間に短い罫が入ります。
番号は文書を通して連番（`footnote-per-page: true` でページごとに 1 から）。

### 数式

```markdown
行内の数式 $e^{i\pi} + 1 = 0$ と、別行立て:

$$
\int_{-\infty}^{\infty} e^{-x^2}\,dx = \sqrt{\pi}
$$ (eq-gauss)

式 {ref:eq-gauss} を参照。
```

既定では同梱の **MicroTeX**（LaTeX 数式のレンダラ）が組み、数式のグリフは数式フォント（Computer Modern 系）として PDF に埋め込まれます。
分数・根号・積分・総和・行列（`pmatrix`）・場合分け（`cases`）・ギリシャ文字・`\mathbf` `\text{}` などが使えます。
`math` でハンドラを切り替えられます（無い環境では `[tex]` の代替テキストになるだけで、組版は止まりません）。

- `math: {handler: auto}`（既定）— MicroTeX があればそれ、無ければ何もしない
- `math: {handler: microtex}` — 同梱の MicroTeX。`res_dir` で数式フォントの場所を差し替え可
- `math: {handler: mathtext}` — matplotlib の mathtext（`pip install matplotlib`）。TeX のサブセット
- `math: {handler: command, command: "..."}` — 外部コマンド。要求（JSON ファイル）を引数に受け、SVG を標準出力に書く。
  MathJax / dvisvgm / Typst など、SVG を吐けるものなら何でも接続できます。要求の形式とベースラインの伝え方は
  [Python ガイド](python_guide.md) の「外部オブジェクト」を参照
- `math: {handler: none}` — 数式を組まない

### ルビ・縦組み向けの記法

```markdown
｜組版《くみはん》     ← 青空文庫形式（| でも可）
漢字《かんじ》         ← 直前の漢字の連続に付く
《《傍点》》           ← 傍点（ゴマ）
｜《                   ← 《 をそのまま出す
{東京|とうきょう}      ← 波括弧形式
```

`｜` `《》` `《《》》` の規則（親文字 20 字・ルビ 50 字まで、漢字の続きが 20 字を超えれば末尾の 20 字に付く等）は
[テキストの記法](text-notation.md) と同じです。

縦組み（`writing: vertical`）では数字や欧文は横倒しになり、ルビは右側、脚注は段の左端に付きます。
縦中横や傍点の種類は Markdown 記法を用意していないので、必要なら Python API（`Annotation`）で組んでください。

### 改ページ・段組・目次・索引

```markdown
<!-- pagebreak -->        改ページ（<!-- newpage --> でも同じ）
<!-- columnbreak -->      改段
<!-- columns: 2 -->       ここから 2 段組（ページ単位で切り替わる）
[toc]                     目次をここに（<!-- toc --> でも同じ）
[index]                   索引をここに。本文の {index:よみ|用語} を集める
```

索引の項目は本文に `{index:くみはん|組版}`（読み|用語）と書きます。読みでかなの五十音順（欧文は A–Z）に並び、
見出し文字（あ・か・さ…）を挟んで用語とページ番号を点線で結びます。

## 6. Python から呼ぶ

```python
from jtypeset.md import convert_file, convert_text, build_flow, Options

pages, warnings = convert_file("report.md", "report.pdf", Options(), png_dpi=110,
                               overrides={"paper": "A5", "writing": "vertical"})
for w in warnings:
    print(w)

# Flow を取り出して自分で手を加える
conv = build_flow(open("report.md", encoding="utf-8").read(), base_dir=".")
conv.flow.add_page_break()
pages = conv.layout()
```

## 7. 困ったとき

| 症状 | 見るところ |
|---|---|
| `no font could be loaded` | `--font` か front matter の `fonts` でフォントファイルを指定する。TTC も可 |
| 文字が豆腐（□）になる | そのフォントに無い字。`font-body` に別のフォントのキーを続けて書くとフォールバックする |
| `font not embedded: … (fsType: Restricted License embedding)` | 埋め込みが許可されていないフォント。別のフォントを使う |
| 数式が `[tex: …]` のまま | `math` のハンドラが無い、または失敗。警告メッセージに原因が出る |
| mermaid の図がコードのまま | 未対応の図の種類か構文エラー。警告メッセージ（`mermaid: line N: …`）に原因が出る |
| 表の列が狭い／広い | 列数が 3 以上なら版面いっぱいに広がる。セルの内容の自然幅で配分されるので、長い語を分けるか列を減らす |
| 版面を確認したい | `--guides` で版面と段の枠を描く |
| 図がページの先頭に送られる | 図＋キャプションが残りに入らないと次の段へ移る。図を小さくするか位置を変える |

## 8. C++ 版（md2pdf）

`md2pdf` は `jtypeset-md` と同じ変換を C++ だけで行うコマンドです。Markdown の解析は md4c、変換は `tools/md/`
（`typeset_md`。ビューワーと共有する）。オプションは §3 と同じで、加えて次を受けます。

| オプション | 内容 |
|---|---|
| `--set KEY=VALUE`（複数可） | front matter と同じキーを 1 つ上書きする（`--set links=inline`、`--set margin={top: 15}`） |
| `--timings` | 変換・組版・PDF・PNG の時間を出す |

入力が `.txt` なら [テキストの記法](text-notation.md)（ルビ・傍点・青空文庫の注記）で読み、既定は縦組みです
（`--set writing=horizontal` で横組み）。文字コードは判定します（UTF-8・UTF-16・Shift_JIS）。テキスト用の設定は次のとおりで、
`--set` で渡します（C++ 版だけ）。

| キー | 既定 | 内容 |
|---|---|---|
| `format` | `markdown`（`.txt` なら `text`） | `markdown` / `text`（記法を読む）/ `plain`（記法を読まず、1 行 = 1 段落でそのまま） |
| `encoding` | `auto` | `auto` / `utf-8` / `utf-8-bom` / `utf-16le` / `utf-16be` / `shift_jis`（CP932）/ `shift_jis_x0208` / `shift_jis_2004` |
| `tcy-digits` | 2 | 縦組みで自動の縦中横にする半角数字の桁数（0〜4） |
| `latin-language` | `en` | 英字の続きに付ける言語（ハイフネーションと欧文の組み方に効く。空なら付けない） |
| `vertical-quotes` | true | 縦組みの和文の “ ” を 〝 〟 で組む |
| `upright-capitals` | 0 | 縦組みで正立させる大文字の略語の字数（`NHK` など。0 = しない） |

```bash
./build/x64-windows/tools/md2pdf/Release/md2pdf.exe report.md -o report.pdf --png 90
```

Python 版との違い:

- コードブロックの色付けは Pygments ではなく Lexilla（Scintilla の字句解析器）で行います。色は Pygments の `default`
  スタイルに合わせてありますが、トークンの分け方は少し違います（`import` の後のモジュール名に色が付かない等）。
  `highlight-style` は `default` だけで、他の名前なら単色で組みます。言語名は C / C++ / C# / Java / JavaScript /
  TypeScript / Go / Rust / Python / Ruby / Perl / Lua / シェル / PowerShell / バッチ / SQL / JSON / YAML / TOML / INI /
  CMake / Makefile / CSS / HTML / XML / Markdown / diff（と別名）。ビルドで `TYPESET_TOOLS_HIGHLIGHT=OFF` にすると単色です
- 数式のハンドラは `microtex`（MicroTeX 入りのビルド）・`command`・`none`。`mathtext`（matplotlib）はありません
- `$5 and $10` のように閉じの `$` の直前が空白のときは数式にしません（md4c の規則。Python 版は数式にします）
- front matter の YAML は部分集合（mapping・列・flow・引用符・`|` `>`）。アンカーやタグは読めません
- `link_color: "#rrggbb"` でリンクの文字を色付きの下線にできます（C++ 版だけ。ビューワーは既定で `links: none` と
  合わせて使う）。見出しには文書内リンク `[…](#slug)` の行き先が付きます（GitHub と同じ作り方。ビューワーで飛べる）

それ以外は同じ Flow を作ります（サンプルの Markdown と 34 万字の文書で、全ページの PNG が Python 版と画素単位で一致）。

