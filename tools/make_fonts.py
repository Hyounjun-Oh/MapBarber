# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

"""Small fonts for Korean, Japanese and Chinese, for computers that have none: share/fonts/*.otf.

    python3 tools/make_fonts.py        (needs fontTools and the fonts of the package fonts-noto-cjk)

Each holds what the window itself says in that language; the Korean one also every syllable of KS X 1001, so that names
of classes typed in can be read. They are cut out of Noto Sans CJK (SIL Open Font License 1.1, share/fonts/OFL.txt).
"""
import json
import os

from fontTools import subset
from fontTools.ttLib import TTCollection

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"


def texts(code):
    """Every character the interface uses in a language."""
    out = set()
    with open(os.path.join(ROOT, "share", "locales", code + ".json")) as f:
        out.update("".join(str(v) for v in json.load(f).values()))
    with open(os.path.join(ROOT, "share", "locales", "cpp.json")) as f:
        out.update("".join(json.load(f)[code].values()))
    return out


def syllables():
    """The 2,350 syllables of KS X 1001 and the single letters."""
    pairs = (bytes((high, low)) for high in range(0xB0, 0xC9) for low in range(0xA1, 0xFF))
    return set("".join(pair.decode("euc_kr", "ignore") for pair in pairs)) | {chr(c) for c in range(0x3131, 0x3164)}


always = set("한국어日本語简体中文「」『』、。·…×～") | {chr(c) for c in range(0x20, 0x7F)}
wanted = {"KR": texts("ko") | syllables() | always, "JP": texts("ja") | always | {chr(c) for c in range(0x3041, 0x30FF)}, "SC": texts("zh") | always}
fonts = {font["name"].getDebugName(1): font for font in TTCollection(SOURCE).fonts}
for kind, characters in wanted.items():
    options = subset.Options(layout_features=["kern", "ccmp", "locl"], name_IDs=["*"], notdef_outline=True, hinting=False, desubroutinize=False)
    cut = subset.Subsetter(options)
    cut.populate(unicodes=[ord(c) for c in characters])
    font = fonts["Noto Sans CJK " + kind]
    cut.subset(font)
    path = os.path.join(ROOT, "share", "fonts", f"NotoSansCJK{kind.lower()}-interface.otf")
    font.save(path)
    print(os.path.relpath(path, ROOT), len(characters), "characters,", os.path.getsize(path) // 1024, "KB")
