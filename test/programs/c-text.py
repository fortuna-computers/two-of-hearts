#!/usr/bin/env python3
"""Writes the header that test/programs/c-text.c compares with: what Python makes of texts in many character
sets.

Usage: c-text.py > c-text.h"""
# What each language writes, and the character sets for it, as iconv and Python call them. "round": what iconv writes isn't
# what Python does, but it reads it back. "": it only reads them.
TEXTS = [
    ("Ação, coração: £1 ½ ÷ ÿ", [(name, name, "same") for name in ("utf-16le", "utf-16be", "utf-32le", "utf-32be")]),
    ("Ação 😀 日本語 𠀀", [("utf-16", "utf-16", "round"), ("utf-32", "utf-32", "round"), ("UTF-16LE", "utf-16le", "same"),
                     ("UCS-4BE", "utf-32be", "same"), ("WCHAR_T", "utf-32le", "same"), ("UTF8", "utf-8", "same")]),
    ("Plain ~\\ text", [("US-ASCII", "ascii", "same"), ("UCS-2LE", "utf-16le", "same"), ("UCS-2BE", "utf-16be", "same")]),
    ("日本語のテキスト、カタカナと漢字。「東京都」", [("EUC-JP", "euc_jp", "same"), ("Shift_JIS", "shift_jis", "same"),
                                  ("ISO-2022-JP", "iso2022_jp", "round")]),
    ("ｶﾀｶﾅ and 漢字", [("EUC-JP", "euc_jp", "same"), ("SJIS", "shift_jis", "same")]),
    ("简体中文：北京，上海。ABC", [("GB2312", "gb2312", ""), ("GBK", "gbk", ""), ("GB18030", "gb18030", "")]),
    ("é 😀 𠀀 简", [("GB18030", "gb18030", "")]),
    ("繁體中文，臺北市。ABC", [("Big5", "big5", ""), ("CP950", "cp950", ""), ("Big5-HKSCS", "big5hkscs", "")]),
    ("香港嘅嘢，Ê̄ ê̌", [("Big5-HKSCS", "big5hkscs", "")]),
    ("한국어 텍스트, 서울. ABC", [("EUC-KR", "euc_kr", ""), ("CP949", "cp949", "")]),
    ("똠방각하 펲시콜라 힣", [("CP949", "cp949", "")]),
]
# Of one byte for each character: all that Python knows.
CODE_PAGES = [(f"ISO-8859-{n}", f"iso8859_{n}") for n in (*range(1, 12), *range(13, 17))] + \
    [(f"windows-{n}", f"cp{n}") for n in range(1250, 1259)] + \
    [("KOI8-R", "koi8_r"), ("KOI8-U", "koi8_u"), ("CP437", "cp437"), ("CP850", "cp850"), ("CP866", "cp866"), ("TIS-620", "tis_620")]

# Characters of two bytes: the set, its codec, the first and last of each byte, and pairs in which musl and Python
# differ on purpose, such as the backslash of Japanese.
PAIRS = [
    ("EUC-JP", "euc_jp", (0xA1, 0xFE, 0xA1, 0xFE), (0xA1C0,)),
    ("Shift_JIS", "shift_jis", (0x81, 0xFC, 0x40, 0xFC), (0x815F,)),
    ("GB18030", "gb18030", (0x81, 0xFE, 0x40, 0xFE), ()),
    ("EUC-KR", "cp949", (0xA1, 0xFE, 0xA1, 0xFE), ()),
    ("CP949", "cp949", (0x81, 0xC6, 0x41, 0xFE), ()),
    ("Big5", "big5hkscs", (0xA4, 0xF8, 0x40, 0xFE), (0xC6CD, 0xC6CF, 0xC6D3, 0xC6D5, 0xC6D7)),
    ("Big5-HKSCS", "big5hkscs", (0x88, 0xA0, 0x40, 0xFE), ()),
    ("Big5-HKSCS", "big5hkscs", (0xFA, 0xFE, 0x40, 0xFE), ()),
]


def text(value):
    """As C writes it. Each byte that isn't plain is in octal, which ends after three digits."""
    data = value if isinstance(value, bytes) else value.encode()
    return '"' + "".join(chr(b) if 32 <= b < 127 and chr(b) not in '"\\?' else f"\\{b:03o}" for b in data) + '"'


def fnv(value, data):
    for byte in data:
        value = (value ^ byte) * 16777619 & 0xFFFFFFFF
    return value


def decoded(data, codec):
    try:
        return data.decode(codec).encode()
    except UnicodeDecodeError:
        return None


def pairs(name, codec, limits, differ):
    value = 2166136261
    for first in range(limits[0], limits[1] + 1):
        for second in range(limits[2], limits[3] + 1):
            if first << 8 | second in differ:
                continue
            result = decoded(bytes((first, second)), codec)
            if result:
                value = fnv(value, bytes((first, second)) + result)
    skipped = ", ".join(map(str, differ)) or "0"
    print(f"    {{ {text(name)}, {{ {limits[0]}, {limits[1]} }}, {{ {limits[2]}, {limits[3]} }}, {{ {skipped} }}, {value}u }},")


def four_bytes():
    """All that GB18030 writes with four bytes below U+10000, in order."""
    value = 2166136261
    for n in range(39420):
        value = fnv(value, decoded(bytes((0x81 + n // 12600, 0x30 + n // 1260 % 10, 0x81 + n // 10 % 126, 0x30 + n % 10)), "gb18030"))
    return value


def main():
    print("/* Made by test/programs/c-text.py. */")
    print("static const Encoded encoded[] = {")
    for words, sets in TEXTS:
        for name, codec, back in sets:
            data = words.encode(codec)
            print(f"    {{ {text(name)}, {text(data)}, {len(data)}, {text(words)}, {'READ_ONLY' if not back else back.upper()} }},")
    for name, codec in CODE_PAGES:
        known = [bytes((b,)) for b in range(1, 256) if decoded(bytes((b,)), codec)]
        data = b"".join(known)
        print(f"    {{ {text(name)}, {text(data)}, {len(data)}, {text(decoded(data, codec))}, SAME }},")
    print("};\nstatic const Pairs pairs[] = {")
    for case in PAIRS:
        pairs(*case)
    print(f"}};\n#define FOUR_BYTES {four_bytes()}u")


main()
