#!/usr/bin/env python3
"""
Shift_JIS 系の変換表 src/text/sjis_tables.inc を作る。

    python scripts/gen_sjis.py > src/text/sjis_tables.inc

版は 3 つ。どれも 1 バイト文字（ASCII、半角カナ 0xA1〜0xDF → U+FF61〜U+FF9F）は表に入れずコードで扱う
（0x5C・0x7E は JIS X 0201 の ¥ ‾ ではなく ASCII の \\ ~ として読む。実際のファイルはそう書かれている）。

- Cp932（Windows-31J）: Python の cp932 コーデック（Microsoft の CP932 の表と同じ。NEC 特殊文字・NEC 選定 IBM 拡張・
  IBM 拡張・外字領域 F040〜F9FC → U+E000〜U+E757）。書きで同じ字が 2 つ以上の符号を持つときは **Windows
  （WideCharToMultiByte）と同じ選び方**: NEC 選定 IBM 拡張（0xED40〜0xEEFC）は、ほかに符号があれば使わず、残りのうち
  符号のいちばん小さいものを選ぶ（WHATWG Encoding の Shift_JIS の書き出しと同じ）。例: 髙 → 0xFBFC（0xEEE0 ではない）、
  ≒ → 0x81E0（0x8790 ではない）。Python の cp932 コーデックは NEC 選定 IBM 拡張の方を選ぶので、ここは表から決める。
  0x80 は U+0080 として読み書きする（コードで扱う）
- Jis（JIS X 0208 の Shift_JIS。Python の shift_jis。macOS・Java・iconv の「Shift_JIS」）: CP932 と 6 字の読みが違う
  （0x8160 〜 が U+301C、0x8161 ‖ が U+2016、0x817C − が U+2212、0x8191 ¢ 0x8192 £ 0x81CA ¬ が U+00A2 U+00A3 U+00AC）。
  NEC 特殊文字・IBM 拡張は無い
- Sjis2004（JIS X 0213 の Shift_JIS-2004。Python の shift_jis_2004）: 第 3・第 4 水準を足したもの。
  1 つの符号が 2 つの文字（か + 半濁点 U+309A など 25 字）や U+10000 以上の文字（303 字）になる

書き（Unicode → 符号）の表は、どの版にも「同じ字の別の Unicode」を足す: 上の 6 組（〜 U+301C と ～ U+FF5E など）は
版の読みに無い方も同じ符号へ書く（Windows で書いた ～ を JIS 版で書き出しても ? にしない。逆も同じ）。
"""
import sys

LEADS = list(range(0x81, 0xA0)) + list(range(0xE0, 0xFD))
TRAIL_FIRST, TRAIL_LAST = 0x40, 0xFC
SEQ_BASE = 0x110000   # 読みの表でこれ以上の値は 2 文字の並び（kSjis2004Seq の番号 + SEQ_BASE）

# CP932 と JIS X 0208 で読みが違う 6 組（CP932 の字, JIS の字）
EQUIV = [(0xFF5E, 0x301C), (0x2225, 0x2016), (0xFF0D, 0x2212), (0xFFE0, 0x00A2), (0xFFE1, 0x00A3), (0xFFE2, 0x00AC)]


def read_table(codec):
    """[先頭バイトの番号][2 バイト目 - 0x40] → 文字列（読めなければ None）"""
    rows = []
    for lead in LEADS:
        row = []
        for t in range(TRAIL_FIRST, TRAIL_LAST + 1):
            s = None
            if t != 0x7F:
                try:
                    s = bytes([lead, t]).decode(codec)
                except UnicodeDecodeError:
                    pass
            row.append(s)
        rows.append(row)
    return rows


def build(codec, pick_windows):
    rows = read_table(codec)
    seqs = []
    decode = []
    codes = {}   # 文字列 → 符号の候補
    for li, lead in enumerate(LEADS):
        drow = []
        for ti, s in enumerate(rows[li]):
            code = (lead << 8) | (TRAIL_FIRST + ti)
            if s is None:
                drow.append(0)
                continue
            if len(s) == 1:
                drow.append(ord(s))
            elif len(s) == 2:
                drow.append(SEQ_BASE + len(seqs))
                seqs.append((ord(s[0]), ord(s[1])))
            else:
                raise SystemExit(f"{codec}: {code:04X} は 3 文字以上")
            codes.setdefault(s, []).append(code)
        decode.append(drow)

    def pick(s, cands):
        if pick_windows:
            rest = [c for c in cands if not (0xED40 <= c <= 0xEEFC)]
            return min(rest or cands)
        try:   # コーデックの書きに従う
            b = s.encode(codec)
            if len(b) == 2 and ((b[0] << 8) | b[1]) in cands:
                return (b[0] << 8) | b[1]
        except UnicodeEncodeError:
            pass
        return min(cands)

    encode = {s: pick(s, cs) for s, cs in codes.items()}
    # 読みの表に無い字も、コーデックが書けるものは入れる（cp932 の U+00AC ¬ → 0x81CA など。Windows も同じ）
    for cp in range(0x80, 0x10000):
        s = chr(cp)
        if 0xD800 <= cp <= 0xDFFF or s in encode or 0xFF61 <= cp <= 0xFF9F:
            continue
        try:
            b = s.encode(codec)
        except UnicodeEncodeError:
            continue
        if len(b) == 2:
            encode[s] = (b[0] << 8) | b[1]
    # 同じ字の別の Unicode
    for a, b in EQUIV:
        for have, want in ((a, b), (b, a)):
            if chr(have) in encode and chr(want) not in encode:
                encode[chr(want)] = encode[chr(have)]
    items = []
    for s, code in encode.items():
        cp1 = ord(s[0])
        cp2 = ord(s[1]) if len(s) == 2 else 0
        items.append((cp1, cp2, code))
    items.sort()
    return decode, seqs, items


def write_variant(out, name, decode, items):
    n = sum(1 for r in decode for c in r if c)
    out.write(f"/// {name}: 2 バイト文字 {n} 字、書きの対 {len(items)} 組\n")
    out.write(f"const uint32_t k{name}Decode[{len(LEADS)}][{TRAIL_LAST - TRAIL_FIRST + 1}] = {{\n")
    for row in decode:
        out.write("    {" + ",".join(f"0x{c:X}" for c in row) + "},\n")
    out.write("};\n")
    out.write(f"const SjisEncodeEntry k{name}Encode[{len(items)}] = {{\n")
    for i in range(0, len(items), 6):
        out.write("    " + ",".join(f"{{0x{a:X},0x{b:X},0x{c:04X}}}" for a, b, c in items[i:i + 6]) + ",\n")
    out.write("};\n\n")


def main() -> None:
    out = sys.stdout
    out.reconfigure(encoding="utf-8", newline="\n")   # Windows でも UTF-8・LF で書く
    out.write("// scripts/gen_sjis.py で生成（Python の cp932 / shift_jis / shift_jis_2004 コーデックの読みから。\n")
    out.write("// CP932 の書きの選び方は Windows と同じ）。手で書き換えない\n\n")
    out.write(f"constexpr int kSjisTrailFirst = 0x{TRAIL_FIRST:02X}, kSjisTrailLast = 0x{TRAIL_LAST:02X};\n")
    out.write(f"constexpr uint32_t kSjisSeqBase = 0x{SEQ_BASE:X};   ///< 読みの値がこれ以上なら 2 文字の並び（kSjis2004Seq の番号 + これ）\n\n")
    out.write("/// 読みの表は [先頭バイトの番号][2 バイト目 - 0x40] → 文字（0 は不正）。先頭バイトの番号は 0x81〜0x9F が 0〜30、0xE0〜0xFC が 31〜59。\n")
    out.write("/// 書きの表は (1 文字目, 2 文字目 または 0, 符号) を文字の順に並べたもの（二分探索）\n\n")
    seqs_2004 = None
    for name, codec, win in (("Cp932", "cp932", True), ("Jis", "shift_jis", False), ("Sjis2004", "shift_jis_2004", False)):
        decode, seqs, items = build(codec, win)
        if seqs:
            assert name == "Sjis2004"
            seqs_2004 = seqs
        write_variant(out, name, decode, items)
    out.write(f"const char32_t kSjis2004Seq[{len(seqs_2004)}][2] = {{\n")
    out.write("    " + ",".join(f"{{0x{a:X},0x{b:X}}}" for a, b in seqs_2004) + ",\n")
    out.write("};\n")


if __name__ == "__main__":
    main()
