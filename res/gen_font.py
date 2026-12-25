#!/usr/bin/env python3
"""Cut the heading font: only the characters used in TT(L"...") headings, from Noto Serif SC (SIL OFL 1.1).
Usage: python res/gen_font.py path/to/NotoSerifSC-VF.ttf      (needs: pip install fonttools)
Run again after changing any heading marked TT() in the sources."""
import glob, os, re, sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

here = os.path.dirname(os.path.abspath(__file__))
chars = set("Lumina0123456789（）()., ")
for f in glob.glob(os.path.join(here, "../src/*.cpp")):
    for s in re.findall(r'TT\(L"([^"]*)"\)', open(f, encoding="utf-8").read()):
        chars |= set(s)
font = TTFont(sys.argv[1])
missing = [c for c in chars if ord(c) not in font.getBestCmap()]
assert not missing, missing
o = subset.Options()
o.hinting = False
o.layout_features = ["kern"]
o.name_IDs = [0, 13, 14]
o.notdef_outline = True
sub = subset.Subsetter(o)
sub.populate(unicodes=[ord(c) for c in chars])
sub.subset(font)
font = instantiateVariableFont(font, {"wght": 600})
for i, v in ((1, "Lumina Serif"), (2, "Regular"), (3, "Lumina Serif subset"), (4, "Lumina Serif"), (6, "LuminaSerif-Regular")):
    font["name"].setName(v, i, 3, 1, 0x409)
font["OS/2"].usWeightClass = 400
font["OS/2"].fsSelection = 0x40
font["head"].macStyle = 0
out = os.path.join(here, "heading.ttf")
font.save(out)
print(len(chars), "characters,", os.path.getsize(out), "bytes")
