"""
Markdown（markdown-it-py のトークン列）→ typeset の Flow

方針: Markdown の要素と typeset のブロックはほぼ 1:1 なので、トークンを順に読んで Flow に足していく。
見出し・図・表・数式のラベルは `{#label}` をテキスト末尾（図はキャプション末尾）に書き、本文から
`{ref:label}` `{page:label}` で参照する（typeset の置換にそのまま渡す）。
"""
from __future__ import annotations

import os
import re
import sys
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .. import _jtypeset as ts  # 拡張モジュール

try:
    from markdown_it import MarkdownIt
    from markdown_it.token import Token
    from mdit_py_plugins.dollarmath import dollarmath_plugin
    from mdit_py_plugins.footnote import footnote_plugin
    from mdit_py_plugins.front_matter import front_matter_plugin
except ImportError as e:  # pragma: no cover
    raise ImportError("jtypeset.md には markdown-it-py と mdit-py-plugins が要ります: pip install jtypeset[md]") from e


# ------------------------------------------------------------------------------
# 設定
# ------------------------------------------------------------------------------

PAPERS = {
    "A4": "A4", "A5": "A5", "B5": "B5", "B6": "B6",
    "BUNKO": "BUNKO", "文庫": "BUNKO", "SHINSHO": "SHINSHO", "新書": "SHINSHO",
}

# フォントが指定されないときに探す場所（見つかった最初のものを使う）
DEFAULT_FONT_CANDIDATES = {
    "serif": [
        "data/NotoSerifJP-Regular.otf",
        "C:/Windows/Fonts/yumin.ttf", "C:/Windows/Fonts/msmincho.ttc",
        "/System/Library/Fonts/ヒラギノ明朝 ProN.ttc",
        "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSerifCJK-Regular.ttc",
    ],
    "emoji": [
        "data/Noto-COLRv1.ttf",          # make fontdata で取る Noto の絵文字（COLR v1、ベクター）
        "data/NotoColorEmoji.ttf",       # 同（CBDT ビットマップ）
        "C:/Windows/Fonts/seguiemj.ttf",
        "/System/Library/Fonts/Apple Color Emoji.ttc",
        "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf",
        "/usr/share/fonts/noto-color-emoji/NotoColorEmoji.ttf",
        "/usr/share/fonts/google-noto-emoji/NotoColorEmoji.ttf",
    ],
    "sans": [
        "data/NotoSansJP-Regular.otf",
        "C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/meiryo.ttc", "C:/Windows/Fonts/msgothic.ttc",
        "/System/Library/Fonts/ヒラギノ角ゴシック W4.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    ],
}

# 太字の face（あれば **強調** で使う。無ければ今までどおり合成ボールドになる）。
# 見つかっても実際に太字を使うまで開かない（declare）
DEFAULT_BOLD_CANDIDATES = {
    "serif": [
        "data/NotoSerifJP-Bold.otf",
        "C:/Windows/Fonts/yumindb.ttf",
        "/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc",
        "/usr/share/fonts/noto-cjk/NotoSerifCJK-Bold.ttc",
    ],
    "sans": [
        "data/NotoSansJP-Bold.otf",
        "C:/Windows/Fonts/YuGothB.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
    ],
}


@dataclass
class Options:
    """front matter / CLI で指定できる設定（キーは front matter では kebab-case でもよい）"""
    title: str = ""
    author: str = ""
    date: str = ""
    paper: str = "A4"                 # A4 / A5 / B5 / B6 / 文庫 / 新書 / "148x210mm"
    landscape: bool = False
    writing: str = "horizontal"       # horizontal / vertical
    direction: str = "auto"           # auto / ltr / rtl（段落の基底方向。行内の双方向は常に UAX #9）
    wrap: str = "mixed"               # mixed / char / word / none（折返しの方式）
    hyphenation: Any = None           # 欧文のハイフネーション: パターンファイルのパス、または {言語: パス}
    lang: str = "ja"                  # 本文の言語（BCP47）。ハイフネーションと字形の選択に使う
    kinsoku: str = "strict"           # strict / normal / loose（禁則の強さ）
    ruby_offset: float = 0.0          # ルビと親文字の間隔（親文字の em）
    columns: int = 1
    column_gap: float = 0.0           # pt（0 = 既定の 2 字 = 本文の大きさの 2 倍）
    margin: Any = None                # mm。数値、または {top, bottom, inner, outer}
    fonts: List[Any] = field(default_factory=list)   # ファイルパス、または {path, key, index, family, weight, italic, languages, lazy}
    font_languages: Dict[str, Any] = field(default_factory=dict)   # 言語 → 先に試す family（キー）の列
    font_body: List[str] = field(default_factory=lambda: ["serif"])
    font_heading: List[str] = field(default_factory=lambda: ["sans"])
    font_mono: List[str] = field(default_factory=lambda: ["sans"])
    size: float = 10.5
    line_height: float = 1.75
    indent: bool = True               # 段落の一字下げ
    justify: bool = True
    cjk_emphasis: bool = True         # 和文の中で閉じなかった ** を太字にする（close_cjk_emphasis）
    toc: bool = False                 # 先頭に目次（本文の [toc] でも置ける）
    toc_depth: int = 2
    numbering: bool = True            # 見出しの採番
    heading_page_break: int = 0       # このレベル以下の見出しで改ページ（0 = しない）
    header: Optional[str] = None      # 柱（{title} {page} {pages}）。None なら題名
    footer: Optional[str] = "{page} / {pages}"
    links: str = "footnote"           # footnote / inline / none
    math: Dict[str, Any] = field(default_factory=dict)   # handler: auto（既定。MicroTeX があれば使う）/ microtex / mathtext / command / none
    mermaid: Dict[str, Any] = field(default_factory=dict)   # handler: auto（既定。組み込みがあれば使う）/ none、theme、font、font_scale
    figure_format: str = "図 {n}"
    table_format: str = "表 {n}"
    equation_format: str = "({n})"
    footnote_marker_format: str = "{n}"
    footnote_label_format: str = "{n} "
    footnote_per_page: bool = False   # 脚注の番号をページごとに 1 から
    title_page: bool = False          # 表題を独立したページに
    highlight: bool = True            # コードブロックの色付け（Pygments があれば。fence の言語名で判定）
    highlight_style: str = "default"  # Pygments のスタイル名
    tab_width: int = 4                # コードブロックのタブ幅
    balance_last_page: bool = True
    draw_guides: bool = False

    @classmethod
    def from_dict(cls, d: Dict[str, Any]) -> "Options":
        o = cls()
        o.update(d)
        return o

    def update(self, d: Dict[str, Any]) -> None:
        for k, v in d.items():
            key = k.replace("-", "_")
            if not hasattr(self, key):
                print(f"jtypeset.md: unknown option '{k}' (ignored)", file=sys.stderr)
                continue
            if key in ("fonts", "font_body", "font_heading", "font_mono") and isinstance(v, str):
                v = [v]
            setattr(self, key, v)


# ------------------------------------------------------------------------------
# 補助
# ------------------------------------------------------------------------------

def utf16len(s: str) -> int:
    return len(s.encode("utf-16-le")) // 2


LABEL_RE = re.compile(r"\s*\{#([A-Za-z0-9_:\-.]+)\}\s*$")
# ルビ: ｜漢字《かんじ》 / |漢字《かんじ》 / 漢字《かんじ》（直前の漢字連続） / {漢字|かんじ}
# ルビ・傍点の記法。｜《 のエスケープ・《《傍点》》・｜親文字《ルビ》・漢字《ルビ》はテキストの記法（C++ の notation、
# docs/text-notation.md）と同じ規則（親文字 20 字・ルビ 50 字・傍点 100 字まで）。C++ 版 md_convert.cpp の rubyAt と揃える
_RUBY_KANJI = "\u4E00-\u9FFF\u3400-\u4DBF\uF900-\uFAFF\U00020000-\U0003FFFF々〆〇ヶ仝〻"
RUBY_RE = re.compile(
    r"(?P<esc>[｜|]《)"
    r"|《《(?P<em>[^《]{1,100}?)》》"
    r"|[｜|](?P<b1>[^《》｜|]{1,20})《(?P<r1>[^《》｜|]{1,50})》"
    r"|(?P<b2>[" + _RUBY_KANJI + r"]{1,20})《(?P<r2>[^《》｜|]{1,50})》"
    r"|\{(?!index:|ref:|page:)(?P<b3>[^{}|]+)\|(?P<r3>[^{}]+)\}"
)


def split_label(text: str) -> Tuple[str, str]:
    """末尾の {#label} を切り出す"""
    m = LABEL_RE.search(text)
    if not m:
        return text, ""
    return text[:m.start()].rstrip(), m.group(1)


def parse_paper(spec: str, landscape: bool) -> Any:
    key = PAPERS.get(spec.strip().upper() if spec.strip().upper() in PAPERS else spec.strip())
    if key:
        size = getattr(ts.paper, key)
    else:
        m = re.match(r"^\s*([\d.]+)\s*[x×]\s*([\d.]+)\s*(mm|pt|in)?\s*$", spec)
        if not m:
            raise ValueError(f"unknown paper: {spec}")
        unit = {"mm": ts.MM, "pt": 1.0, "in": ts.INCH, None: ts.MM}[m.group(3)]
        size = ts.Size(float(m.group(1)) * unit, float(m.group(2)) * unit)
    return ts.paper.landscape(size) if landscape else size


def parse_margins(spec: Any, default_mm: float) -> Any:
    if spec is None:
        return ts.Margins(default_mm * ts.MM, default_mm * ts.MM, default_mm * ts.MM, default_mm * ts.MM)
    if isinstance(spec, (int, float)):
        v = float(spec) * ts.MM
        return ts.Margins(v, v, v, v)
    g = lambda k: float(spec.get(k, default_mm)) * ts.MM  # noqa: E731
    return ts.Margins(g("top"), g("bottom"), g("inner"), g("outer"))


_PLAIN_TOKEN_STYLE: Dict[str, Any] = {"color": None, "bold": False, "italic": False}


def _token_style(style: Any, ttype: Any) -> Dict[str, Any]:
    """Pygments のスタイルからトークン型の書式を引く。スタイルが知らない型でも落ちない。

    Style.style_for_token は、スタイルのクラスを作った時点で存在したトークン型しか引けない。
    lexer が後から作る型（YAML の Token.Literal.Scalar.Plain など）は KeyError になるので、
    親の型をたどってスタイルが知っている型を探す。それでも引けなければ単色にする"""
    t = ttype
    while t is not None:
        try:
            if style.styles_token(t):
                return style.style_for_token(t)
        except Exception:
            break
        t = getattr(t, "parent", None)
    return _PLAIN_TOKEN_STYLE


def _parse_hex_color(value: Any) -> Optional[Tuple[int, int, int]]:
    """Pygments の色（'rrggbb'。'#' 付きや 'rgb' も受ける）を (r, g, b) にする。読めなければ None"""
    if not value or not isinstance(value, str):
        return None
    s = value.lstrip("#")
    if len(s) == 3:
        s = "".join(ch * 2 for ch in s)
    if len(s) != 6:
        return None
    try:
        c = int(s, 16)
    except ValueError:
        return None
    return ((c >> 16) & 255, (c >> 8) & 255, c & 255)


def _is_cjk(c: str) -> bool:
    o = ord(c)
    return (0x1100 <= o <= 0x11FF or 0x2E80 <= o <= 0x2FFF or 0x3000 <= o <= 0x303F or 0x3040 <= o <= 0x30FF
            or 0x3100 <= o <= 0x31FF or 0x3200 <= o <= 0x9FFF or 0xA960 <= o <= 0xA97F or 0xAC00 <= o <= 0xD7FF
            or 0xF900 <= o <= 0xFAFF or 0xFE30 <= o <= 0xFE4F or 0xFF00 <= o <= 0xFFEF or 0x20000 <= o <= 0x3FFFF)


def _is_space(c: str) -> bool:
    return c == "" or c in " \t\n\r\u3000"


_OTHER = "\ufffc"   # 文字以外の行内要素（コード・リンクの開き閉じなど）の隣


def _close_cjk_inline(children: List[Token]) -> List[Token]:
    """行内の token 列で、文字のまま残った ** を組にして strong_open / strong_close にする"""
    # 隣り合う text をまとめる（** が別の token に分かれていることがある）
    merged: List[Token] = []
    for t in children:
        if t.type == "text" and merged and merged[-1].type == "text":
            merged[-1].content += t.content
        else:
            merged.append(t)
    children = merged
    depth = []
    d = 0
    for t in children:
        if t.nesting < 0:
            d -= 1
        depth.append(d)
        if t.nesting > 0:
            d += 1

    def edge(i: int, last: bool) -> str:
        if i < 0 or i >= len(children):
            return ""
        t = children[i]
        if t.type == "text":
            return (t.content[-1] if last else t.content[0]) if t.content else ""
        if t.type in ("softbreak", "hardbreak"):
            return " "
        return _OTHER

    marks = []   # (token, offset, before, after, depth)
    for i, t in enumerate(children):
        if t.type != "text":
            continue
        s = t.content
        k = 0
        while k < len(s):
            if s[k] != "*":
                k += 1
                continue
            e = k
            while e < len(s) and s[e] == "*":
                e += 1
            if e - k == 2:
                before = s[k - 1] if k > 0 else edge(i - 1, True)
                after = s[e] if e < len(s) else edge(i + 1, False)
                marks.append((i, k, before, after, depth[i]))
            k = e
    pairs = []
    a = 0
    while a + 1 < len(marks):
        o = marks[a]
        if _is_space(o[3]):
            a += 1
            continue
        for b in range(a + 1, len(marks)):
            c = marks[b]
            if _is_space(c[2]):
                continue
            if c[0] == o[0] and c[1] == o[1] + 2:
                continue   # 中が空
            # 開きと閉じが同じ入れ子の中にあること（リンクなどをまたがない）
            same = c[4] == o[4] and all(depth[x] >= o[4] for x in range(o[0], c[0] + 1))
            if same and any(_is_cjk(x) for x in (o[2], o[3], c[2], c[3]) if x):
                pairs.append((o, c))
                a = b
            break
        a += 1
    # 後ろの組から置き換える（前の組の位置が動かない）
    for o, c in reversed(pairs):
        oi, ooff = o[0], o[1]
        ci, coff = c[0], c[1]
        ot = children[oi]
        ct = children[ci]
        so = Token("strong_open", "strong", 1, markup="**")
        sc = Token("strong_close", "strong", -1, markup="**")
        def text(s: str) -> List[Token]:
            if not s:
                return []
            tk = Token("text", "", 0)
            tk.content = s
            return [tk]
        if oi == ci:
            s = ot.content
            repl = text(s[:ooff]) + [so] + text(s[ooff + 2:coff]) + [sc] + text(s[coff + 2:])
            children[oi:oi + 1] = repl
        else:
            head = text(ot.content[:ooff]) + [so] + text(ot.content[ooff + 2:])
            tail = text(ct.content[:coff]) + [sc] + text(ct.content[coff + 2:])
            children[ci:ci + 1] = tail
            children[oi:oi + 1] = head
    return children


def close_cjk_emphasis(tokens: List[Token]) -> None:
    """和文の強調を閉じる（markdown-cjk-friendly と同じ考え方。C++ 版の closeCjkEmphasis と同じ規則）。
    CommonMark の flanking の規則では、`**「選択」**を` のように約物の直後に和字が続くと閉じにならず、
    `**` が文字のまま残る。文字のまま残った `**` を前から順に組にし、組の内側か外側の隣に和字（かな・漢字・
    全角の約物など）があるものだけ太字にする。開きの直後・閉じの直前が空白のものは組にしない。
    `*` 1 つ（斜体）は扱わない（`*start` のような書き方が多い）"""
    for t in tokens:
        if t.type == "inline" and t.children:
            t.children = _close_cjk_inline(t.children)


def make_markdown() -> MarkdownIt:
    md = MarkdownIt("commonmark", {"typographer": False, "html": True})
    md.enable(["table", "strikethrough"])
    md.use(footnote_plugin)
    md.use(front_matter_plugin)
    md.use(dollarmath_plugin, allow_labels=True, double_inline=True)
    return md


# ------------------------------------------------------------------------------
# 変換本体
# ------------------------------------------------------------------------------

class Converter:
    def __init__(self, opts: Options, base_dir: str = ".", overrides: Optional[Dict[str, Any]] = None):
        self.opts = opts
        self.overrides = overrides or {}     # front matter より優先する設定（CLI）
        self.base_dir = base_dir
        self.fonts = ts.FontSet()
        self.registry: Optional[ts.ObjectRegistry] = None
        self.mermaid = False                 # ```mermaid を図として組むか（_setup_mermaid）
        self.warnings: List[str] = []
        self.footnote_defs: Dict[int, List[Token]] = {}
        self.flow = ts.Flow()
        self._quote_depth = 0

    # ---- 準備 ----

    def _find_default_font(self, cand: str) -> str:
        """既定のフォントの候補を探す。data/ の候補は文書のフォルダ → 今のフォルダ → 共有フォントフォルダの順"""
        if os.path.isabs(cand):
            return cand if os.path.exists(cand) else ""
        full = os.path.join(self.base_dir, cand)
        if os.path.exists(full):
            return full
        if os.path.exists(cand):
            return cand
        if cand.startswith("data/"):
            for d in ts.shared_font_dirs():
                p = os.path.join(d, cand[5:])
                if os.path.exists(p):
                    return p
        return ""

    def _setup_fonts(self) -> None:
        loaded: Dict[str, bool] = {}
        for f in self.opts.fonts:
            if isinstance(f, str):
                f = {"path": f}
            path, key, index = f.get("path", ""), f.get("key", ""), int(f.get("index", 0))
            full = path if os.path.isabs(path) else os.path.join(self.base_dir, path)
            if not os.path.exists(full):
                full = path
            family = f.get("family", [])
            if isinstance(family, str):
                family = [family]
            languages = f.get("languages", [])
            if isinstance(languages, str):
                languages = [languages]
            italic = f.get("italic")
            declared = any(k in f for k in ("family", "weight", "italic", "languages")) or f.get("lazy", False)
            if declared:
                # メタデータ付きは宣言だけにして初回使用時に開く（別ウェイトや言語用フォントを並べても軽い）
                if not os.path.exists(full):
                    self.warnings.append(f"font not found: {path}")
                    continue
                self.fonts.declare(full, key, family, int(f.get("weight", 0)),
                                   None if italic is None else bool(italic), languages, [], index)
                loaded[key or path] = True
            elif not self.fonts.load_file(full, key, index):
                self.warnings.append(f"font not loaded: {path}")
            else:
                loaded[key or path] = True
        for lang, fams in (self.opts.font_languages or {}).items():
            if isinstance(fams, str):
                fams = [fams]
            self.fonts.set_language_fonts(str(lang), [str(x) for x in fams])
        # 既定のキー serif / sans が無ければ探す。絵文字フォントは見つかれば末尾のフォールバックに足す
        for key in ("serif", "sans", "emoji"):
            if key in loaded:
                continue
            for cand in DEFAULT_FONT_CANDIDATES[key]:
                full = self._find_default_font(cand)
                if full and self.fonts.load_file(full, key):
                    loaded[key] = True
                    break
        # 太字の face（同じ family 名で weight 700 として宣言する。使うまで開かない）
        for key in ("serif", "sans"):
            if key not in loaded or f"{key}-bold" in loaded:
                continue
            for cand in DEFAULT_BOLD_CANDIDATES.get(key, []):
                full = self._find_default_font(cand)
                if full:
                    self.fonts.declare(full, f"{key}-bold", [key], 700)
                    break
        if self.fonts.size == 0:
            raise RuntimeError("no font could be loaded: specify fonts in the front matter or --font")
        if "emoji" in loaded:
            for attr in ("font_body", "font_heading", "font_mono"):
                fams = list(getattr(self.opts, attr))
                if "emoji" not in fams:
                    fams.append("emoji")
                    setattr(self.opts, attr, fams)
        if "serif" not in loaded and "sans" in loaded:
            pass  # family 解決は FontSet 側でフォールバックする

    def _setup_styles(self) -> None:
        o = self.opts
        self.body = ts.TextStyle(o.font_body, o.size)
        self.body.language = o.lang
        self.mono = ts.TextStyle(o.font_mono, o.size * 0.9)
        self.small = ts.TextStyle(o.font_body, o.size * 0.8)
        self.head_styles = {}
        for level, scale in ((1, 1.7), (2, 1.35), (3, 1.15), (4, 1.05), (5, 1.0), (6, 1.0)):
            st = ts.TextStyle(o.font_heading, o.size * scale)
            st.font.weight = 600
            self.head_styles[level] = st
        direction = {"ltr": ts.Direction.LTR, "rtl": ts.Direction.RTL}.get(str(o.direction).lower(), ts.Direction.AUTO)
        # 欧文のハイフネーション（TeX のパターン）。辞書は Converter が持ち続ける
        self.hyphenation = None
        if o.hyphenation:
            spec = o.hyphenation
            if isinstance(spec, str):
                spec = {"en": spec}
            self.hyphenation = ts.HyphenationDictionary()
            for lang, path in spec.items():
                full = path if os.path.isabs(path) else os.path.join(self.base_dir, path)
                if not os.path.exists(full):
                    full = path
                n = self.hyphenation.for_language(str(lang)).add_pattern_file(full)
                if n == 0:
                    self.warnings.append(f"hyphenation patterns not loaded: {path}")
            if self.hyphenation.empty():
                self.hyphenation = None
        wrap = {"char": ts.WrapMode.CHAR, "word": ts.WrapMode.WORD, "none": ts.WrapMode.NONE}.get(
            str(o.wrap).lower(), ts.WrapMode.MIXED)
        kinsoku = {"normal": ts.KinsokuLevel.NORMAL, "loose": ts.KinsokuLevel.LOOSE}.get(
            str(o.kinsoku).lower(), ts.KinsokuLevel.STRICT)

        def tune(ps: "ts.ParagraphStyle") -> "ts.ParagraphStyle":
            ps.direction = direction
            if wrap != ts.WrapMode.MIXED or self.hyphenation is not None:
                bo = ps.line_break
                bo.wrap = wrap
                if self.hyphenation is not None:
                    bo.hyphenation = self.hyphenation
                ps.line_break = bo
            if kinsoku != ts.KinsokuLevel.STRICT:
                sp = ps.spacing
                sp.kinsoku = kinsoku
                ps.spacing = sp
            return ps

        self.tune_pstyle = tune
        self.pstyle = ts.ParagraphStyle()
        self.pstyle.line_height = o.line_height
        self.pstyle.first_line_indent = 1.0 if o.indent else 0.0   # em
        tune(self.pstyle)
        if not o.justify:
            self.pstyle.align = ts.Align.START
        self.plain_pstyle = ts.ParagraphStyle()
        self.plain_pstyle.line_height = o.line_height
        self.plain_pstyle.first_line_indent = 0.0
        tune(self.plain_pstyle)
        self.head_pstyle = ts.ParagraphStyle()
        tune(self.head_pstyle)
        self.head_pstyle.align = ts.Align.START
        self.head_pstyle.line_height = 1.4
        self.head_pstyle.first_line_indent = 0.0

    def _setup_math(self) -> None:
        m = self.opts.math or {}
        handler = str(m.get("handler", "auto")).lower()
        if handler == "auto":
            handler = "microtex" if getattr(ts, "HAS_MICROTEX", False) else "none"
        if handler in ("none", ""):
            return
        self.registry = ts.ObjectRegistry()
        if handler == "microtex":
            if not getattr(ts, "HAS_MICROTEX", False):
                self.warnings.append("this build of jtypeset has no MicroTeX handler")
                self.registry = None
                return
            from .. import microtex_res_dir
            res = str(m.get("res_dir", "")) or microtex_res_dir()
            body = self.opts.font_body[0] if self.opts.font_body else "serif"
            sans = self.opts.font_heading[0] if self.opts.font_heading else "sans"
            self.registry.add_microtex("tex", self.fonts, body, sans, res)
        elif handler == "command":
            cmd = m.get("command")
            if not cmd:
                self.warnings.append("math.handler=command needs math.command")
                return
            self.registry.add_command("tex", str(cmd), str(m.get("workdir", "")))
        elif handler == "mathtext":
            self.registry.add("tex", mathtext_handler)
        else:
            self.warnings.append(f"unknown math handler: {handler}")

    def _setup_mermaid(self) -> None:
        """```mermaid の fence を図にするハンドラを登録する（組み込みの無いビルドではコードのまま）"""
        m = self.opts.mermaid or {}
        handler = str(m.get("handler", "auto")).lower()
        if handler in ("none", "", "off", "false"):
            return
        if not getattr(ts, "HAS_MERMAID", False):
            if handler != "auto":
                self.warnings.append("this build of jtypeset has no mermaid handler")
            return
        family = m.get("font") or self.opts.font_heading or ["sans"]
        if isinstance(family, str):
            family = [family]
        if self.registry is None:
            self.registry = ts.ObjectRegistry()
        self.registry.add_mermaid("mermaid", self.fonts, list(family), float(m.get("font_scale", 0.9)),
                                  str(m.get("theme", "default")))
        self.mermaid = True

    # ---- 文書 ----

    def convert(self, text: str) -> ts.Flow:
        md = make_markdown()
        tokens = md.parse(text)
        # front matter
        for t in tokens:
            if t.type == "front_matter":
                try:
                    import yaml  # type: ignore
                    data = yaml.safe_load(t.content) or {}
                except ImportError:
                    data = simple_yaml(t.content)
                if isinstance(data, dict):
                    self.opts.update(data)
                break
        self.opts.update(self.overrides)
        if self.opts.cjk_emphasis:
            close_cjk_emphasis(tokens)
        self._setup_fonts()
        self._setup_styles()
        self._setup_math()
        self._setup_mermaid()
        self._collect_footnotes(tokens)

        self._title_block()
        if self.opts.toc:
            self._add_toc()
        self._blocks(tokens, 0, len(tokens))
        return self.flow

    def _title_block(self) -> None:
        o = self.opts
        if not o.title:
            return
        st = ts.TextStyle(o.font_heading, o.size * 2.2)
        st.font.weight = 600
        center = ts.ParagraphStyle()
        center.align = ts.Align.CENTER
        center.first_line_indent = 0.0
        center.line_height = 1.4
        bs = ts.BlockStyle()
        bs.space_before = o.size * 3
        bs.space_after = o.size * 1.2
        self.flow.add_paragraph(ts.Paragraph(o.title, st, center), bs)
        sub = " ".join(x for x in (o.author, o.date) if x)
        if sub:
            bs2 = ts.BlockStyle()
            bs2.space_after = o.size * 2
            self.flow.add_paragraph(ts.Paragraph(sub, ts.TextStyle(o.font_body, o.size), center), bs2)
        if o.title_page:
            self.flow.add_page_break()

    def _add_toc(self) -> None:
        toc = ts.TocBlock()
        toc.style = ts.TextStyle(self.opts.font_body, self.opts.size)
        toc.max_level = self.opts.toc_depth
        toc.block.space_after = self.opts.size
        head = ts.Paragraph("目次", self.head_styles[2], self.head_pstyle)
        bs = ts.BlockStyle()
        bs.keep_with_next = True
        bs.space_before = self.opts.size
        bs.space_after = self.opts.size * 0.5
        self.flow.add_paragraph(head, bs)
        self.flow.add_toc(toc)

    def _add_index(self) -> None:
        idx = ts.IndexBlock(ts.TextStyle(self.opts.font_body, self.opts.size * 0.9))
        idx.block.space_after = self.opts.size
        self.flow.add_index(idx)

    def _collect_footnotes(self, tokens: List[Token]) -> None:
        i = 0
        while i < len(tokens):
            t = tokens[i]
            if t.type == "footnote_open":
                fid = int(t.meta["id"])
                j = i + 1
                body: List[Token] = []
                while j < len(tokens) and tokens[j].type != "footnote_close":
                    body.append(tokens[j])
                    j += 1
                self.footnote_defs[fid] = body
                i = j
            i += 1

    # ---- ブロック ----

    def _blocks(self, tokens: List[Token], start: int, end: int, list_depth: int = 0, indent: float = 0.0) -> None:
        """tokens[start:end] のブロックを組む。箇条書きは list_depth の段で（項目の中の入れ子）、
        ほかのブロックは indent だけ下げる（項目の中のブロックを項目の本文の位置へ）"""
        i = start
        while i < end:
            t = tokens[i]
            typ = t.type
            if typ in ("front_matter", "footnote_block_open"):
                if typ == "footnote_block_open":
                    break   # 脚注定義は本文の末尾。ここで終わり
                i += 1
                continue
            if typ in ("bullet_list_open", "ordered_list_open"):
                i = self._list(tokens, i, list_depth)
                continue
            first = self.flow.size
            i = self._block(tokens, i)
            if indent:
                self.flow.indent_from(first, indent)

    def _block(self, tokens: List[Token], i: int) -> int:
        """tokens[i] から 1 つのブロックを組み、次の位置を返す"""
        t = tokens[i]
        typ = t.type
        if typ == "heading_open":
            return self._heading(tokens, i)
        if typ == "paragraph_open":
            return self._paragraph_block(tokens, i)
        if typ in ("bullet_list_open", "ordered_list_open"):
            return self._list(tokens, i, 0)
        if typ in ("fence", "code_block"):
            lang = (t.info or "").strip().split(" ")[0] if typ == "fence" else ""
            if lang == "mermaid" and self._mermaid_block(t.content):
                return i + 1
            self._code(t.content, lang)
            return i + 1
        if typ == "table_open":
            return self._table(tokens, i)
        if typ == "blockquote_open":
            return self._blockquote(tokens, i)
        if typ == "hr":
            bs = ts.BlockStyle()
            bs.space_before = self.opts.size * 0.8
            bs.space_after = self.opts.size * 0.8
            self.flow.add_rule(0.5, ts.Color(0, 0, 0, 255), bs)
            return i + 1
        if typ == "html_block":
            self._html(t.content)
            return i + 1
        if typ in ("math_block", "math_block_label", "math_block_eqno"):
            self._math_block(t.content, t.info if typ != "math_block" else "")
            return i + 1
        return i + 1

    def _close_index(self, tokens: List[Token], i: int, open_type: str) -> int:
        """tokens[i] が open のとき、対応する close の位置"""
        close_type = open_type.replace("_open", "_close")
        depth = 0
        for j in range(i, len(tokens)):
            if tokens[j].type == open_type:
                depth += 1
            elif tokens[j].type == close_type:
                depth -= 1
                if depth == 0:
                    return j
        return len(tokens) - 1

    def _heading(self, tokens: List[Token], i: int) -> int:
        level = int(tokens[i].tag[1])
        inline = tokens[i + 1]
        text = inline.content
        _, label = split_label(text)
        if label and inline.children:
            # 末尾の {#label} をテキストから取る
            last = inline.children[-1]
            if last.type == "text":
                last.content = LABEL_RE.sub("", last.content).rstrip()
        p = self._inline(inline.children or [], self.head_styles[min(level, 6)], self.head_pstyle)
        bs = ts.BlockStyle()
        bs.keep_with_next = True
        bs.space_before = self.opts.size * (1.6 if level == 1 else 1.0 if level == 2 else 0.7)
        bs.space_after = self.opts.size * (0.6 if level == 1 else 0.4)
        bs.label = label
        if self.opts.heading_page_break and level <= self.opts.heading_page_break and self.flow.size > 0:
            bs.break_before = ts.BreakKind.PAGE
        self.flow.add_heading(p, level, bs, self.opts.numbering and level <= 3)
        return i + 3

    def _paragraph_block(self, tokens: List[Token], i: int) -> int:
        inline = tokens[i + 1]
        children = inline.children or []
        # [toc] / [index]
        if inline.content.strip().lower() == "[toc]":
            self._add_toc()
            return i + 3
        if inline.content.strip().lower() == "[index]":
            self._add_index()
            return i + 3
        # 画像だけの段落 → 図
        non_ws = [c for c in children if not (c.type == "text" and not c.content.strip()) and c.type != "softbreak"]
        if len(non_ws) == 1 and non_ws[0].type == "image":
            self._figure(non_ws[0])
            return i + 3
        # 表の直後の「表: 〜」はキャプションとして表に付ける（_table が先読みする）
        p = self._inline(children, self.body, self.pstyle)
        bs = ts.BlockStyle()
        bs.orphans = 2
        bs.widows = 2
        bs.space_after = self.opts.size * 0.3
        self.flow.add_paragraph(p, bs)
        return i + 3

    def _list(self, tokens: List[Token], i: int, depth: int) -> int:
        ordered = tokens[i].type == "ordered_list_open"
        end = self._close_index(tokens, i, tokens[i].type)
        lb = ts.ListBlock()
        lb.marker = ts.ListMarker.NUMBERED if ordered else ts.ListMarker.BULLET
        if ordered:
            lb.start_number = int(tokens[i].attrs.get("start", 1) or 1)
        lb.label_style = self.body   # 記号・番号は本文の書式（項目が太字で始まっても番号は太字にしない）
        if depth > 0:
            # 入れ子は記号を字下げする（ラベル欄は行頭から始まるので、全角空白で押す）。‣ は同梱の Noto JP に無い
            lb.bullet = "　" * depth + ("◦" if depth == 1 else "▪")
        lb.label_width = self.opts.size * (1.5 + 1.0 * depth)
        lb.item_gap = self.opts.size * 0.15
        lb.block.space_before = self.opts.size * (0.3 if depth == 0 else 0.1)
        lb.block.space_after = self.opts.size * (0.5 if depth == 0 else 0.1)
        # 項目の中のブロック: (この番号の項目の後に置く, 項目の中の始まり, 項目の終わり)
        after: List[Tuple[int, int, int]] = []
        items: List[Any] = []                 # pybind の vector 属性はコピーを返すので、集めてから代入する
        j = i + 1
        item_pstyle = ts.ParagraphStyle()
        item_pstyle.line_height = self.opts.line_height
        item_pstyle.first_line_indent = 0.0
        if not self.opts.justify:
            item_pstyle.align = ts.Align.START
        while j < end:
            t = tokens[j]
            if t.type == "list_item_open":
                item_end = self._close_index(tokens, j, "list_item_open")
                # 項目の本文: 先頭から続く段落（改行でつなぐ）。最初のブロックから後ろは項目の後ろに置く
                runs: List[Token] = []
                k = j + 1
                while k < item_end and tokens[k].type == "paragraph_open":
                    if runs:
                        runs.append(Token("hardbreak", "br", 0))
                    runs.extend(tokens[k + 1].children or [])
                    k += 3
                items.append(self._inline(runs, self.body, item_pstyle))
                if k < item_end:
                    after.append((len(items), k, item_end))
                j = item_end + 1
            else:
                j += 1
        lb.items = items
        if not after:
            self.flow.add_list(lb)
            return end + 1
        # その項目までを 1 ブロック、項目の中のブロック、残りを次のブロックと分けて置く。
        # 入れ子の列は記号の字下げで、ほかのブロックは項目の本文の位置（ラベル欄の後ろ）まで下げる
        body_indent = lb.label_width + lb.gap
        cursor = 0
        for after_item, k, item_end in after:
            part = self._slice_list(lb, cursor, after_item)
            if len(part.items):
                self.flow.add_list(part)
            saved = self.pstyle.first_line_indent
            self.pstyle.first_line_indent = 0.0   # 項目の続きの段落は字下げしない
            self._blocks(tokens, k, item_end, list_depth=depth + 1, indent=body_indent)
            self.pstyle.first_line_indent = saved
            cursor = after_item
        rest = self._slice_list(lb, cursor, len(items))
        if len(rest.items):
            self.flow.add_list(rest)
        return end + 1

    @staticmethod
    def _slice_list(lb: ts.ListBlock, a: int, b: int) -> ts.ListBlock:
        part = ts.ListBlock()
        part.marker = lb.marker
        part.bullet = lb.bullet
        part.number_suffix = lb.number_suffix
        part.start_number = lb.start_number + min(a, len(lb.items))   # 番号は続きから
        part.label_style = lb.label_style
        part.label_width = lb.label_width
        part.gap = lb.gap
        part.item_gap = lb.item_gap
        part.block = lb.block
        part.items = list(lb.items)[a:b]
        return part

    def _code(self, content: str, lang: str = "") -> None:
        text = content.rstrip("\n")
        ps = ts.ParagraphStyle()
        ps.preserve_spaces = True
        ps.align = ts.Align.START
        ps.line_height = 1.45
        ps.first_line_indent = 0.0
        ps.tab_width = int(self.opts.tab_width)
        p = ts.Paragraph()
        p.style = ps
        if not self._highlight(p, text, lang):
            p.add_run(text, self.mono, literal=True)   # コードブロックは {...} を置換しない
        bs = ts.BlockStyle()
        bs.background = ts.Color(242, 242, 242, 255)
        bs.padding = self.opts.size * 0.6
        bs.keep_together = True
        bs.space_before = self.opts.size * 0.4
        bs.space_after = self.opts.size * 0.8
        self.flow.add_paragraph(p, bs)

    def _highlight(self, p: Any, text: str, lang: str) -> bool:
        """Pygments があれば fence の言語名に応じて色を付ける（opts.highlight が False なら使わない）。
        Pygments が無い・言語名が無い・不明な言語なら False を返し、呼び出し側が単色で組む"""
        if not self.opts.highlight or not lang:
            return False
        try:
            from pygments import lex  # type: ignore
            from pygments.lexers import get_lexer_by_name  # type: ignore
            from pygments.styles import get_style_by_name  # type: ignore
            from pygments.util import ClassNotFound  # type: ignore
        except ImportError:
            return False
        try:
            lexer = get_lexer_by_name(lang, stripnl=False, stripall=False)
            style = get_style_by_name(self.opts.highlight_style)
        except ClassNotFound:
            return False
        tokens = list(lex(text, lexer))
        # lexer は末尾に改行を足すので落とす
        while tokens and tokens[-1][1].strip("\n") == "" and tokens[-1][1]:
            tokens.pop()
        for ttype, value in tokens:
            if not value:
                continue
            st = self.mono.copy()
            info = _token_style(style, ttype)
            color = _parse_hex_color(info.get("color"))
            if color is not None:
                st.fill = ts.Color(color[0], color[1], color[2], 255)
            if info.get("bold"):
                st.font.weight = 700
            if info.get("italic"):
                st.fake_italic = True
            p.add_run(value, st, literal=True)
        return True

    def _table(self, tokens: List[Token], i: int) -> int:
        end = self._close_index(tokens, i, "table_open")
        tb = ts.TableBlock()
        cell_pstyle = ts.ParagraphStyle()
        cell_pstyle.align = ts.Align.START
        cell_pstyle.first_line_indent = 0.0
        cell_pstyle.line_height = 1.4
        cell_style = ts.TextStyle(self.opts.font_body, self.opts.size * 0.9)
        aligns: List[Any] = []
        rows: List[Any] = []
        j = i + 1
        in_head = False
        while j < end:
            t = tokens[j]
            if t.type == "thead_open":
                in_head = True
            elif t.type == "thead_close":
                in_head = False
            elif t.type == "tr_open":
                row = ts.TableRow()
                row.header = in_head
                tr_end = self._close_index(tokens, j, "tr_open")
                cells: List[Any] = []
                k = j + 1
                col = 0
                while k < tr_end:
                    tk = tokens[k]
                    if tk.type in ("th_open", "td_open"):
                        style_attr = tk.attrGet("style") or ""
                        al = ts.Align.START
                        if "center" in style_attr:
                            al = ts.Align.CENTER
                        elif "right" in style_attr:
                            al = ts.Align.END
                        if in_head:
                            aligns.append(al)
                        cell = ts.TableCell()
                        ps = cell_pstyle.copy()
                        ps.align = al
                        cell.paras = [self._inline(tokens[k + 1].children or [], cell_style, ps)]
                        cells.append(cell)
                        col += 1
                        k += 3
                    else:
                        k += 1
                row.cells = cells
                rows.append(row)
                j = tr_end
            j += 1
        tb.rows = rows
        ncol = max((len(r.cells) for r in rows), default=0)
        columns: List[Any] = []
        for c in range(ncol):
            tc = ts.TableColumn()
            tc.align = aligns[c] if c < len(aligns) else ts.Align.START
            columns.append(tc)
        tb.columns = columns
        tb.block.space_before = self.opts.size * 0.6
        tb.block.space_after = self.opts.size * 0.8
        tb.align = ts.Align.CENTER
        tb.full_width = len(columns) >= 3   # 列が多ければ版面いっぱいに
        # 直後の段落が「表: 〜」ならキャプション
        nxt = end + 1
        if nxt + 1 < len(tokens) and tokens[nxt].type == "paragraph_open":
            content = tokens[nxt + 1].content.strip()
            m = re.match(r"^(表|Table)\s*[:：]\s*(.*)$", content, re.S)
            if m:
                text, label = split_label(m.group(2))
                cap = ts.ParagraphStyle()
                cap.align = ts.Align.CENTER
                cap.first_line_indent = 0.0
                tb.caption = ts.Paragraph("{table}　" + text, self.small, cap)
                tb.block.label = label
                end = nxt + 2
        self.flow.add_table(tb)
        return end + 1

    # 深い入れ子は QUOTE_MAX_INDENT 段までしか下げない（行が無くならないように）
    QUOTE_MAX_INDENT = 8

    def _blockquote(self, tokens: List[Token], i: int) -> int:
        """引用: 中のブロック（段落・リスト・コード・表・入れ子の引用…）をそのまま組み、全体を下げて左に線を引く"""
        end = self._close_index(tokens, i, "blockquote_open")
        first = self.flow.size
        saved = self.pstyle.first_line_indent
        self.pstyle.first_line_indent = 0.0   # 引用の中の段落は一字下げしない
        self._quote_depth += 1
        self._blocks(tokens, i + 1, end)
        self._quote_depth -= 1
        self.pstyle.first_line_indent = saved
        if self._quote_depth < self.QUOTE_MAX_INDENT:
            bar = ts.StartBar()
            bar.offset = self.opts.size * 0.1
            bar.width = self.opts.size * 0.25
            bar.color = ts.Color(208, 215, 222, 255)
            self.flow.indent_from(first, self.opts.size * 1.0, bar)
        return end + 1

    def _html(self, content: str) -> None:
        c = content.strip().lower()
        if "pagebreak" in c or "newpage" in c:
            self.flow.add_page_break()
        elif "columnbreak" in c:
            self.flow.add_column_break()
        elif c.startswith("<!--") and "columns" in c:
            m = re.search(r"columns\s*[:=]\s*(\d+)", c)
            if m:
                self.flow.add_section(int(m.group(1)))
        elif "toc" in c and c.startswith("<!--"):
            self._add_toc()

    def _mermaid_block(self, content: str) -> bool:
        """mermaid の図を ObjectBlock にする。ハンドラが無い・未対応の図・構文エラーなら False（呼び出し側がコードで出す）"""
        if not self.mermaid:
            return False
        err = ts.mermaid_check(content)
        if err:
            self.warnings.append(f"mermaid: {err} (shown as code)")
            return False
        ob = ts.ObjectBlock("mermaid", content, self.body, {})
        ob.block.space_before = self.opts.size * 0.6
        ob.block.space_after = self.opts.size * 0.8
        ob.block.keep_together = True
        self.flow.add_object(ob)
        return True

    def _math_block(self, content: str, label: str) -> None:
        ob = ts.ObjectBlock("tex", content.strip(), self.body, {}, numbered=bool(label))
        ob.block.space_before = self.opts.size * 0.5
        ob.block.space_after = self.opts.size * 0.5
        ob.block.label = label
        self.flow.add_object(ob)

    def _figure(self, img: Token) -> None:
        src = img.attrGet("src") or ""
        alt = img.content or ""
        title = img.attrGet("title") or ""
        caption_text, label = split_label(title or alt)
        if not label:
            alt2, label = split_label(alt)
            if not title:
                caption_text = alt2
        image = self._load_image(src)
        if image is None:
            p = ts.Paragraph(f"[image not found: {src}]", self.small, self.plain_pstyle)
            self.flow.add_paragraph(p)
            return
        blk = ts.ImageBlock()
        blk.image = image
        # 幅は版面の 70% を上限（大きければ段に合わせて縮む）
        blk.size = ts.Size(0.0, 0.0)
        blk.placement = ts.ImagePlacement.BLOCK
        blk.align = ts.Align.CENTER
        if caption_text:
            cap = ts.ParagraphStyle()
            cap.align = ts.Align.CENTER
            cap.first_line_indent = 0.0
            blk.caption = ts.Paragraph("{fig}　" + caption_text, self.small, cap)
        blk.block.space_before = self.opts.size * 0.6
        blk.block.space_after = self.opts.size * 0.8
        blk.block.label = label
        self.flow.add_image(blk)

    def _load_image(self, src: str) -> Any:
        path = src if os.path.isabs(src) else os.path.join(self.base_dir, src)
        if not os.path.exists(path):
            path = src
        if not os.path.exists(path):
            self.warnings.append(f"image not found: {src}")
            return None
        try:
            return ts.load_image(path)
        except Exception as e:  # noqa: BLE001
            self.warnings.append(f"image load failed: {src}: {e}")
            return None

    # ---- インライン ----

    def _inline(self, children: Sequence[Token], base: ts.TextStyle, pstyle: ts.ParagraphStyle) -> ts.Paragraph:
        p = ts.Paragraph()
        p.style = pstyle
        state = {"pos": 0, "bold": 0, "italic": 0, "code": 0, "underline": 0, "strike": 0,
                 "href": None, "link_text": ""}

        def cur_style() -> ts.TextStyle:
            st = self.mono.copy() if state["code"] else base.copy()
            if state["bold"]:
                st.font.weight = 700       # 太字 face があればそれを、無ければフェイクボールド
            if state["italic"]:
                st.font.italic = True      # 斜体 face があればそれを、無ければフェイク斜体（欧文だけ傾く）
            if state["underline"]:
                st.underline = ts.TextDecoration()
            if state["strike"]:
                st.strikethrough = ts.TextDecoration()
            return st

        def add_text(text: str) -> None:
            if not text:
                return
            # ルビ記法
            pos = 0
            for m in RUBY_RE.finditer(text):
                if m.start() > pos:
                    emit(text[pos:m.start()])
                pos = m.end()
                if m.group("esc"):
                    emit("《")
                    continue
                start = state["pos"]
                if m.group("em"):
                    emit(m.group("em"))
                    p.annotate(ts.Annotation.emphasis(start, state["pos"]))
                    continue
                base_text = m.group("b1") or m.group("b2") or m.group("b3")
                ruby = m.group("r1") or m.group("r2") or m.group("r3")
                emit(base_text)
                ann = ts.Annotation.ruby(start, state["pos"], ruby)
                if self.opts.ruby_offset:
                    ann.offset = float(self.opts.ruby_offset)
                p.annotate(ann)
            emit(text[pos:])

        def emit(text: str) -> None:
            if not text:
                return
            p.add_run(text, cur_style(), literal=bool(state["code"]))   # コードは {…} をそのまま出す
            state["pos"] += utf16len(text)
            if state["href"] is not None:
                state["link_text"] += text

        for c in children:
            t = c.type
            if t == "text":
                add_text(c.content)
            elif t == "softbreak":
                # 和文の途中の改行はアキにしない。欧文同士なら空白
                prev = p.text[-1:] if p.text else ""
                if prev and prev.isascii() and not prev.isspace():
                    emit(" ")
            elif t == "hardbreak":
                emit("\n")
            elif t == "strong_open":
                state["bold"] += 1
            elif t == "strong_close":
                state["bold"] -= 1
            elif t == "em_open":
                state["italic"] += 1
            elif t == "em_close":
                state["italic"] -= 1
            elif t == "code_inline":
                state["code"] += 1
                emit(c.content)
                state["code"] -= 1
            elif t == "link_open":
                state["href"] = c.attrGet("href") or ""
                state["link_text"] = ""
            elif t == "link_close":
                href = state["href"] or ""
                shown = state["link_text"]
                state["href"] = None
                if href and href != shown and not href.startswith("#"):
                    if self.opts.links == "footnote":
                        note = ts.Paragraph(href, ts.TextStyle(self.opts.font_mono, self.opts.size * 0.75), self.plain_pstyle)
                        p.add_footnote(note, ts.superscript_style(base))
                        state["pos"] += utf16len("{fn}")   # 番号に置き換わる（幅は変わるが位置は typeset 側で補正）
                    elif self.opts.links == "inline":
                        emit(f"（{href}）")
            elif t == "image":
                image = self._load_image(c.attrGet("src") or "")
                if image is not None:
                    p.add_image(image, ts.Size(0.0, base.size), cur_style())
                    state["pos"] += 1
                else:
                    add_text(c.content)
            elif t == "footnote_ref":
                fid = int(c.meta["id"])
                note = self._footnote_paragraph(fid)
                p.add_footnote(note, ts.superscript_style(base))
                state["pos"] += utf16len("{fn}")
            elif t == "math_inline" or t == "math_inline_double":
                p.add_object("tex", c.content.strip(), cur_style())
                state["pos"] += 1
            elif t == "html_inline":
                low = c.content.lower().replace(" ", "")
                if low.startswith("<br"):
                    emit("\n")
                elif low in ("<u>", "<ins>"):
                    state["underline"] += 1
                elif low in ("</u>", "</ins>"):
                    state["underline"] = max(0, state["underline"] - 1)
                elif low in ("<s>", "<del>", "<strike>"):
                    state["strike"] += 1
                elif low in ("</s>", "</del>", "</strike>"):
                    state["strike"] = max(0, state["strike"] - 1)
            elif t == "s_open":
                state["strike"] += 1
            elif t == "s_close":
                state["strike"] = max(0, state["strike"] - 1)
            elif c.children:
                # 未対応の入れ子はテキストだけ拾う
                for cc in c.children:
                    if cc.type == "text":
                        add_text(cc.content)
        return p

    def _footnote_paragraph(self, fid: int) -> ts.Paragraph:
        body = self.footnote_defs.get(fid, [])
        children: List[Token] = []
        first = True
        for t in body:
            if t.type == "inline":
                if not first:
                    children.append(Token("hardbreak", "br", 0))
                children.extend(x for x in (t.children or []) if x.type != "footnote_anchor")
                first = False
        ps = ts.ParagraphStyle()
        ps.first_line_indent = 0.0
        ps.line_height = 1.4
        ps.align = ts.Align.START
        return self._inline(children, self.small, ps)

    # ---- ページ ----

    def page_sequence(self) -> ts.PageSequence:
        o = self.opts
        seq = ts.PageSequence()
        seq.master.size = parse_paper(o.paper, o.landscape)
        vertical = str(o.writing).lower().startswith("v")
        seq.master.writing_mode = ts.WritingMode.VERTICAL_RL if vertical else ts.WritingMode.HORIZONTAL_TB
        seq.master.margin = parse_margins(o.margin, 20.0 if o.paper.upper() in ("A4", "B5") else 16.0)
        seq.master.columns = max(1, int(o.columns))
        # 段間は 0 なら既定の 2 字（本文の大きさの 2 倍）。決めないと段がくっつく
        seq.master.column_gap = float(o.column_gap) if o.column_gap else 2.0 * float(o.size)
        running = ts.TextStyle(o.font_heading, o.size * 0.8)
        header = o.header if o.header is not None else ("{title}" if o.title else None)
        if header:
            ps = ts.ParagraphStyle()
            ps.align = ts.Align.START
            ps.first_line_indent = 0.0
            seq.master.header = ts.RunningText(ts.Paragraph(header, running, ps), 8 * ts.MM)
        if o.footer:
            ps = ts.ParagraphStyle()
            ps.align = ts.Align.CENTER
            ps.first_line_indent = 0.0
            seq.master.footer = ts.RunningText(ts.Paragraph(o.footer, running, ps), 10 * ts.MM)
        return seq

    def layout(self) -> List[ts.Page]:
        o = self.opts
        layouter = ts.FlowLayouter(self.fonts)
        fields = {"title": o.title, "author": o.author, "date": o.date}
        pages = layouter.layout(
            self.flow, self.page_sequence(), fields=fields, draw_guides=o.draw_guides,
            balance_last_page=o.balance_last_page, figure_format=o.figure_format, table_format=o.table_format,
            equation_format=o.equation_format, objects=self.registry,
            footnote_marker_format=o.footnote_marker_format, footnote_label_format=o.footnote_label_format,
            footnote_per_page=o.footnote_per_page)
        if self.registry is not None:
            self.warnings.extend(self.registry.errors)
        return pages


# ------------------------------------------------------------------------------
# 数式ハンドラ（matplotlib の mathtext。任意）
# ------------------------------------------------------------------------------

def mathtext_handler(req: Dict[str, Any]) -> Any:
    """matplotlib の mathtext で TeX のサブセットを SVG にする（`pip install matplotlib`）"""
    try:
        import io
        import matplotlib  # type: ignore
        matplotlib.use("Agg")
        from matplotlib import rcParams  # type: ignore
        from matplotlib.figure import Figure  # type: ignore
        from matplotlib.mathtext import MathTextParser  # type: ignore
        from matplotlib.font_manager import FontProperties  # type: ignore
    except ImportError:
        return {"error": "matplotlib is not installed (pip install matplotlib)"}
    size = float(req["font_size"])
    src = "$" + req["source"] + "$"
    prop = FontProperties(size=size)
    parser = MathTextParser("path")
    width, height, depth, _glyphs, _rects = parser.parse(src, dpi=72, prop=prop)
    pad = 1.0
    w, h = width + pad * 2, height + pad * 2
    rcParams["svg.fonttype"] = "path"
    fig = Figure(figsize=(w / 72.0, h / 72.0), dpi=72)
    fig.patch.set_alpha(0.0)
    fig.text(pad / w, (depth + pad) / h, src, fontproperties=prop)
    buf = io.StringIO()
    fig.savefig(buf, format="svg", dpi=72, transparent=True)
    return {"svg": buf.getvalue(), "baseline": h - depth - pad}


# ------------------------------------------------------------------------------
# 簡易 YAML（PyYAML が無いときの front matter 用: `key: value` と `key: [a, b]` だけ）
# ------------------------------------------------------------------------------

def simple_yaml(text: str) -> Dict[str, Any]:
    out: Dict[str, Any] = {}
    for line in text.splitlines():
        if not line.strip() or line.strip().startswith("#") or ":" not in line:
            continue
        k, v = line.split(":", 1)
        v = v.strip()
        if v.startswith("[") and v.endswith("]"):
            out[k.strip()] = [x.strip().strip("'\"") for x in v[1:-1].split(",") if x.strip()]
        elif v.lower() in ("true", "false"):
            out[k.strip()] = v.lower() == "true"
        else:
            try:
                out[k.strip()] = float(v) if "." in v else int(v)
            except ValueError:
                out[k.strip()] = v.strip("'\"")
    return out


# ------------------------------------------------------------------------------
# 入口
# ------------------------------------------------------------------------------

def build_flow(text: str, opts: Optional[Options] = None, base_dir: str = ".",
               overrides: Optional[Dict[str, Any]] = None) -> Converter:
    """Markdown → Converter（flow / fonts / registry を持つ）。overrides は front matter より優先する設定"""
    conv = Converter(opts or Options(), base_dir, overrides)
    conv.convert(text)
    return conv


def convert_text(text: str, output: str, opts: Optional[Options] = None, base_dir: str = ".",
                 png_dpi: float = 0.0, overrides: Optional[Dict[str, Any]] = None) -> Tuple[int, List[str]]:
    """Markdown 文字列 → PDF。(ページ数, 警告) を返す。png_dpi > 0 なら各ページの PNG も出す"""
    conv = build_flow(text, opts, base_dir, overrides)
    pages = conv.layout()
    ok, warnings = ts.save_pdf(pages, output, conv.opts.title, conv.opts.author)
    if not ok:
        conv.warnings.append(f"failed to write {output}")
    conv.warnings.extend(warnings)
    if png_dpi > 0:
        stem = os.path.splitext(output)[0]
        for pg in pages:
            pg.save_png(f"{stem}_p{pg.number}.png", dpi=png_dpi)
    return len(pages), conv.warnings


def convert_file(path: str, output: Optional[str] = None, opts: Optional[Options] = None,
                 png_dpi: float = 0.0, overrides: Optional[Dict[str, Any]] = None) -> Tuple[int, List[str]]:
    with open(path, encoding="utf-8") as f:
        text = f.read()
    if output is None:
        output = os.path.splitext(path)[0] + ".pdf"
    return convert_text(text, output, opts, os.path.dirname(os.path.abspath(path)), png_dpi, overrides)
