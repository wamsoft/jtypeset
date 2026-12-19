"""jtypeset.md の箇条書き・引用の中のブロックと、和文の強調のテスト（C++ 版 tests/test_md.cpp と同じ文書）。

ビルドした拡張と markdown-it-py が要る。組むテストは data/ のフォントも要る。リポジトリルートで動かす:

    PYTHONPATH=build/x64-windows/python/Release python -m unittest discover -s python/tests
"""
import os
import unittest

try:
    from jtypeset.md import convert
    HAVE_MD = True
except ImportError:
    HAVE_MD = False

HAVE_FONTS = os.path.exists("data/NotoSerifJP-Regular.otf") and os.path.exists("data/NotoSansJP-Regular.otf")


def _strong_texts(md_text):
    md = convert.make_markdown()
    tokens = md.parse(md_text)
    convert.close_cjk_emphasis(tokens)
    out = []
    for t in tokens:
        if t.type != "inline":
            continue
        cur = None
        for c in t.children or []:
            if c.type == "strong_open":
                cur = ""
            elif c.type == "strong_close":
                out.append(cur)
                cur = None
            elif cur is not None and c.type == "text":
                cur += c.content
    return out


def _plain(md_text):
    md = convert.make_markdown()
    tokens = md.parse(md_text)
    convert.close_cjk_emphasis(tokens)
    return "".join(c.content for t in tokens if t.type == "inline" for c in (t.children or []) if c.type == "text")


@unittest.skipUnless(HAVE_MD, "jtypeset.md が読めない（拡張か markdown-it-py が無い）")
class CjkEmphasisTest(unittest.TestCase):
    def test_closes_after_cjk_punctuation(self):
        s = _strong_texts("ツールバー **「選択範囲」＞「すべて選択」**を選択\n")
        self.assertEqual(s, ["「選択範囲」＞「すべて選択」"])
        self.assertNotIn("**", _plain("ツールバー **「選択範囲」＞「すべて選択」**を選択\n"))

    def test_two_pairs_with_code_between(self):
        self.assertEqual(len(_strong_texts("**「a」**を押し、`x` の**「b」**を選ぶ\n")), 2)

    def test_commonmark_strong_unchanged(self):
        self.assertEqual(_strong_texts("これは **太字** です\n"), ["太字"])

    def test_leaves_other_cases(self):
        self.assertEqual(_strong_texts("a ** b ** c\n"), [])
        self.assertEqual(_strong_texts("*start と *label\n"), [])
        self.assertEqual(_strong_texts("「a」** と **「b」\n"), [])


ITEMS = (
    "---\nindent: true\n---\n"
    "本文。\n"
    "\n"
    "1. 一つ目\n"
    "\n"
    "   ```ks\n"
    "   *start\n"
    "   [jump storage=hoge.ks]\n"
    "   ```\n"
    "\n"
    "   続きの段落。\n"
    "\n"
    "       indented code\n"
    "\n"
    "2. 二つ目\n"
    "\n"
    "   > 引用の中\n"
    "\n"
    "   | a | b |\n"
    "   |---|---|\n"
    "   | 1 | 2 |\n"
    "\n"
    "   - 入れ子\n"
    "\n"
    "3. 三つ目\n"
)

QUOTE = (
    "前の段落。\n"
    "\n"
    "> 地の文。\n"
    ">\n"
    ">     [msgmode mode=true]\n"
    ">\n"
    ">1. 一つ目\n"
    ">2. 二つ目\n"
    ">    + 入れ子\n"
    ">3. 三つ目\n"
    ">\n"
    "> > 入れ子の引用\n"
    "\n"
    "後ろの段落。\n"
)


@unittest.skipUnless(HAVE_MD and HAVE_FONTS, "jtypeset.md かフォント（make fontdata）が無い")
class NestedBlocksTest(unittest.TestCase):
    def test_list_item_blocks(self):
        # 本文 / 列(1) / コード / 段落 / コード / 列(2) / 引用 / 表 / 入れ子の列 / 列(3)（C++ 版と同じ数）
        conv = convert.build_flow(ITEMS)
        self.assertEqual(conv.flow.size, 10)
        self.assertGreaterEqual(len(conv.layout()), 1)

    def test_quote_blocks(self):
        # 前 / 地の文 / コード / 列(1–2) / 入れ子の列 / 列(3) / 入れ子の引用 / 後ろ
        conv = convert.build_flow(QUOTE)
        self.assertEqual(conv.flow.size, 8)
        self.assertGreaterEqual(len(conv.layout()), 1)

    def test_cjk_emphasis_option(self):
        on = convert.build_flow("**「選択」**を押す\n")
        off = convert.build_flow("---\ncjk-emphasis: false\n---\n**「選択」**を押す\n")
        self.assertTrue(on.opts.cjk_emphasis)
        self.assertFalse(off.opts.cjk_emphasis)

    def test_column_gap_default(self):
        # 段間は 0 なら 2 字（本文の大きさの 2 倍。C++ 版と同じ）。決めたものはそのまま
        two = convert.build_flow("---\ncolumns: 2\nsize: 10\n---\n本文\n")
        self.assertAlmostEqual(two.page_sequence().master.column_gap, 20.0)
        given = convert.build_flow("---\ncolumns: 2\ncolumn-gap: 12\n---\n本文\n")
        self.assertAlmostEqual(given.page_sequence().master.column_gap, 12.0)


if __name__ == "__main__":
    unittest.main()
