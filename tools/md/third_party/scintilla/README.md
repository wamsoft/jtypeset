# Scintilla のヘッダ（Lexilla の字句解析器を組むのに要る分だけ）

Lexilla（`tools/md/md_highlight` が使う字句解析器）は Scintilla の `include/` のうち次の 3 つだけを参照するので、
Scintilla 5.5.8（https://www.scintilla.org/scintilla558.zip 、vcpkg の `scintilla` ポートと同じ版）から写した。
Scintilla 本体は GitHub に公式の置き場が無く、scintilla.org がつながらないと CI が止まるため、取りに行かずに持つ。

- `include/ILexer.h`
- `include/Sci_Position.h`
- `include/Scintilla.h`

ライセンスは `License.txt`（Lexilla・Scintilla・SciTE 共通）。Lexilla 本体は GitHub の
ScintillaOrg/lexilla のタグから FetchContent で取る（`tools/md/CMakeLists.txt`）。
