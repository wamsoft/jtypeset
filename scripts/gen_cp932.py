#!/usr/bin/env python3
"""
Shift_JIS（Windows の CP932）の変換表 src/text/cp932_table.inc を作る。

    python scripts/gen_cp932.py > src/text/cp932_table.inc

表は Python 標準の cp932 コーデック（Microsoft の CP932 の表と同じ。NEC 特殊文字・NEC 選定 IBM 拡張・IBM 拡張・
外字領域 F040〜F9FC → U+E000〜U+E757 を含む）から取る。

- 2 バイト文字の読み: 先頭バイト 0x81〜0x9F・0xE0〜0xFC と 2 バイト目 0x40〜0xFC の表（0 は不正）
- 書き: Unicode → CP932 の対の並び（Unicode の順。二分探索）。同じ字が 2 つ以上の符号を持つときは
  **Windows（WideCharToMultiByte）と同じ選び方**にする: NEC 選定 IBM 拡張（0xED40〜0xEEFC）は、ほかに符号があれば使わず、
  残りのうち符号のいちばん小さいものを選ぶ（WHATWG Encoding の Shift_JIS の書き出しと同じ規則）。
  例: 髙 → 0xFBFC（IBM 拡張。0xEEE0 ではない）、≒ → 0x81E0（0x8790 ではない）、Ⅰ → 0x8754（0xFA4A ではない）、
  ⅰ → 0xFA40（0xEEEF ではない）。Python の cp932 コーデックは NEC 選定 IBM 拡張の方を選ぶので、ここは表から自分で決める。
  読みの表に無い字（U+00AC ¬ → 0x81CA など）は、コーデックが書けるものを入れる
1 バイト文字（ASCII、0x80 → U+0080、半角カナ 0xA1〜0xDF → U+FF61〜U+FF9F）は表に入れず、コードで扱う。
"""
import sys

LEADS = list(range(0x81, 0xA0)) + list(range(0xE0, 0xFD))
TRAIL_FIRST, TRAIL_LAST = 0x40, 0xFC


def main() -> None:
    decode = []
    chars = set()
    for lead in LEADS:
        row = []
        for t in range(TRAIL_FIRST, TRAIL_LAST + 1):
            cp = 0
            if t != 0x7F:
                try:
                    s = bytes([lead, t]).decode("cp932")
                    if len(s) == 1 and ord(s) <= 0xFFFF:
                        cp = ord(s)
                        chars.add(s)
                except UnicodeDecodeError:
                    pass
            row.append(cp)
        decode.append(row)

    # 書き: 読みの表にある字は、その字になる符号のうちから Windows と同じ規則で選ぶ
    codes = {}
    for li, lead in enumerate(LEADS):
        for ti, cp in enumerate(decode[li]):
            if cp:
                codes.setdefault(cp, []).append((lead << 8) | (TRAIL_FIRST + ti))

    def pick(cands):
        rest = [c for c in cands if not (0xED40 <= c <= 0xEEFC)]
        return min(rest or cands)

    encode = {cp: pick(cs) for cp, cs in codes.items()}
    # 読みの表に無い字も、コーデックが書けるものは入れる（U+00AC ¬ → 0x81CA など。Windows も同じ）
    for cp in range(0x80, 0x10000):
        if 0xD800 <= cp <= 0xDFFF or cp in encode:
            continue
        try:
            b = chr(cp).encode("cp932")
        except UnicodeEncodeError:
            continue
        if len(b) == 2:
            encode[cp] = (b[0] << 8) | b[1]
    encode = sorted(encode.items())

    out = sys.stdout
    out.reconfigure(encoding="utf-8", newline="\n")   # Windows でも UTF-8・LF で書く
    out.write("// scripts/gen_cp932.py で生成（Python の cp932 コーデックの読みから。書きの選び方は Windows と同じ）。手で書き換えない\n")
    out.write(f"// 2 バイト文字 {sum(1 for r in decode for c in r if c)} 字、書きの対 {len(encode)} 組\n\n")
    out.write(f"constexpr int kCp932TrailFirst = 0x{TRAIL_FIRST:02X}, kCp932TrailLast = 0x{TRAIL_LAST:02X};\n")
    out.write(f"constexpr int kCp932TrailCount = {TRAIL_LAST - TRAIL_FIRST + 1};\n\n")
    out.write("/// [先頭バイトの番号][2 バイト目 - 0x40] → UTF-16（0 は不正）。先頭バイトの番号は 0x81〜0x9F が 0〜30、0xE0〜0xFC が 31〜59\n")
    out.write(f"const uint16_t kCp932Decode[{len(LEADS)}][{TRAIL_LAST - TRAIL_FIRST + 1}] = {{\n")
    for row in decode:
        out.write("    {")
        out.write(",".join(f"0x{c:04X}" for c in row))
        out.write("},\n")
    out.write("};\n\n")
    out.write("/// Unicode → CP932（Unicode の順）\n")
    out.write(f"const uint16_t kCp932Encode[{len(encode)}][2] = {{\n")
    for i in range(0, len(encode), 8):
        out.write("    " + ",".join(f"{{0x{u:04X},0x{s:04X}}}" for u, s in encode[i:i + 8]) + ",\n")
    out.write("};\n")


if __name__ == "__main__":
    main()
