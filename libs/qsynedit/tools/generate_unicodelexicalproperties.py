#!/usr/bin/env python3
"""Generate Unicode lexical property tables from Python's Unicode tables."""

from pathlib import Path
import unicodedata

OUTPUT = Path(__file__).resolve().parents[1] / "qsynedit" / "unicodelexicalproperties.inc"


def build_ranges(predicate):
    ranges = []
    start = None
    previous = None
    for code_point in range(0x10000, 0x110000):
        if predicate(chr(code_point)):
            if start is None:
                start = code_point
            previous = code_point
        elif start is not None:
            ranges.append((start, previous))
            start = None
    if start is not None:
        ranges.append((start, previous))
    return ranges


def emit_ranges(lines, name, count_name, ranges):
    lines.append(f"const Range {name}[] = {{")
    lines.extend(
        f"    {{0x{first:X}, 0x{last:X}}}," for first, last in ranges
    )
    lines.append("};")
    lines.append(f"const int {count_name} = {len(ranges)};")
    lines.append("")


def main():
    def is_cpp_start(ch):
        return ch == "_" or ch == "$" or ch.isidentifier()

    def is_cpp_part(ch):
        return ch == "$" or ("a" + ch).isidentifier()

    def is_search_word(ch):
        category = unicodedata.category(ch)
        return category[0] in "LNM" or category == "Pc"

    properties = (
        (1, "cppIdentifierStartRanges", "cppIdentifierStartRangeCount", is_cpp_start),
        (2, "cppIdentifierPartRanges", "cppIdentifierPartRangeCount", is_cpp_part),
        (4, "searchWordCharRanges", "searchWordCharRangeCount", is_search_word),
    )
    bmp = bytearray(0x10000)
    for code_point in range(0x10000):
        ch = chr(code_point)
        for flag, _, _, predicate in properties:
            if predicate(ch):
                bmp[code_point] |= flag

    lines = [
        f"// Generated from Python Unicode {unicodedata.unidata_version} properties.",
        "// Regenerate with tools/generate_unicodelexicalproperties.py.",
        "",
        "const unsigned char bmpTable[0x10000] = {",
    ]
    for offset in range(0, len(bmp), 16):
        lines.append("    " + ", ".join(f"0x{value:02X}" for value in bmp[offset:offset + 16]) + ",")
    lines.extend(["};", ""])
    for _, name, count_name, predicate in properties:
        ranges = build_ranges(predicate)
        emit_ranges(lines, name, count_name, ranges)
    OUTPUT.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {OUTPUT}")


if __name__ == "__main__":
    main()
