"""jtypeset.md のコードブロックの色付け（Pygments）のテスト。

ビルドした拡張と markdown-it-py / Pygments が要る。リポジトリルートで動かす:

    PYTHONPATH=build/x64-windows/python/Release python -m unittest discover -s python/tests
"""
import unittest

try:
    from pygments.styles import get_style_by_name
    from pygments.token import Token
    HAVE_PYGMENTS = True
except ImportError:
    HAVE_PYGMENTS = False

try:
    from jtypeset.md import convert
    HAVE_MD = True
except ImportError:
    HAVE_MD = False


class _RunRecorder:
    """Paragraph の代わりに add_run の呼び出しを記録する"""

    def __init__(self):
        self.runs = []

    def add_run(self, text, style, literal=False):
        self.runs.append((text, style))


@unittest.skipUnless(HAVE_MD, "jtypeset.md が読めない（拡張か markdown-it-py が無い）")
class ParseHexColorTest(unittest.TestCase):
    def test_forms(self):
        self.assertEqual(convert._parse_hex_color("008000"), (0, 128, 0))
        self.assertEqual(convert._parse_hex_color("#3D7B7B"), (0x3D, 0x7B, 0x7B))
        self.assertEqual(convert._parse_hex_color("f00"), (255, 0, 0))
        self.assertIsNone(convert._parse_hex_color(None))
        self.assertIsNone(convert._parse_hex_color(""))
        self.assertIsNone(convert._parse_hex_color("ansired"))
        self.assertIsNone(convert._parse_hex_color("12345"))


@unittest.skipUnless(HAVE_MD and HAVE_PYGMENTS, "Pygments か jtypeset.md が無い")
class TokenStyleTest(unittest.TestCase):
    def setUp(self):
        self.style = get_style_by_name("default")

    def test_unknown_token_type_falls_back_to_parent(self):
        # スタイルのクラスより後に作ったトークン型は style_for_token で KeyError になる
        t = Token.Comment.JtypesetTestOnly
        info = convert._token_style(self.style, t)
        self.assertEqual(info, self.style.style_for_token(Token.Comment))

    def test_yaml_scalar_plain(self):
        # Pygments 2.21 の YAML lexer が出す型（以前はここで落ちた）
        info = convert._token_style(self.style, Token.Literal.Scalar.Plain)
        self.assertIn("color", info)

    def test_non_token_value(self):
        self.assertEqual(convert._token_style(self.style, object()), convert._PLAIN_TOKEN_STYLE)


@unittest.skipUnless(HAVE_MD and HAVE_PYGMENTS, "Pygments か jtypeset.md が無い")
class HighlightTest(unittest.TestCase):
    def _highlight(self, text, lang):
        conv = convert.build_flow("x\n")   # 文字スタイル（conv.mono など）は convert() で作られる
        rec = _RunRecorder()
        self.assertTrue(conv._highlight(rec, text, lang))
        return conv, rec

    def test_yaml_is_colored(self):
        conv, rec = self._highlight("title: x\nlist:\n  - a # c", "yaml")
        self.assertEqual("".join(t for t, _ in rec.runs), "title: x\nlist:\n  - a # c")
        def rgb(st):
            c = st.fill.color
            return (c.r, c.g, c.b)
        plain = rgb(conv.mono)
        colored = [t for t, st in rec.runs if rgb(st) != plain]
        self.assertIn("title", colored)
        self.assertIn("# c", colored)

    def test_other_languages_do_not_raise(self):
        samples = {
            "python": "def f(x):\n    return x  # c\n",
            "json": '{"a": [1, true, null]}',
            "toml": '[a]\nb = "c"\n',
            "ini": "[a]\nb=c\n",
            "cpp": "int main() { return 0; }\n",
            "bash": "echo $HOME | grep x\n",
            "xml": '<a b="c">d</a>\n',
            "sql": "SELECT * FROM t WHERE a = 1;\n",
        }
        for lang, text in samples.items():
            with self.subTest(lang=lang):
                self._highlight(text, lang)

    def test_yaml_document_builds(self):
        conv = convert.build_flow("```yaml\ntitle: x\n```\n")
        pages = conv.layout()
        self.assertEqual(len(pages), 1)


if __name__ == "__main__":
    unittest.main()
