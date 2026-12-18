#!/usr/bin/env python3
"""
UAX #50 の VerticalOrientation.txt から src/text/vertical_orientation_data.inc を作る。

    python scripts/gen_vertical_orientation.py VerticalOrientation.txt > src/text/vertical_orientation_data.inc

データは https://www.unicode.org/Public/UCD/latest/ucd/VerticalOrientation.txt 。
既定（@missing）は R なので、R 以外（U / Tu / Tr）の範囲だけを出す。U と Tu は正立、Tr は
「フォントが縦組み用の字形を持てば正立、無ければ横倒し」として text::getCharOrientation が使う。
"""
import sys


def main(path: str) -> None:
    version = ""
    values: dict[int, str] = {}
    with open(path, encoding="utf-8") as f:
        for raw in f:
            if raw.startswith("# VerticalOrientation-"):
                version = raw[2:].strip()
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            rng, value = (x.strip() for x in line.split(";"))
            first, _, last = rng.partition("..")
            for cp in range(int(first, 16), int(last or first, 16) + 1):
                values[cp] = value

    kind = {"U": "Upright", "Tu": "Upright", "Tr": "UprightIfVerticalForm"}
    ranges: list[list] = []
    for cp in sorted(values):
        k = kind.get(values[cp])
        if k is None:
            continue
        if ranges and ranges[-1][1] == cp - 1 and ranges[-1][2] == k:
            ranges[-1][1] = cp
        else:
            ranges.append([cp, cp, k])

    out = sys.stdout
    out.reconfigure(encoding="utf-8", newline="\n")   # Windows でも UTF-8・LF で出す
    out.write(f"// 生成ファイル。scripts/gen_vertical_orientation.py で {version} から作った。手で直さない\n")
    out.write("// UAX #50 で R（横倒し）以外の範囲: {first, last, 向き}\n")
    for first, last, k in ranges:
        out.write(f"{{0x{first:04X}, 0x{last:04X}, CharOrientation::{k}}},\n")


if __name__ == "__main__":
    main(sys.argv[1])
