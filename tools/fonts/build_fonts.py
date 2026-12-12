#!/usr/bin/env python3
"""Builds the bundled Inter TTFs in thirdparty/inter/ from the rsms/inter 4.1 release.

    python build_fonts.py <path to Inter-4.1 extras/ttf folder> [out folder]

Needs fonttools (pip install fonttools). Per source font:
  - freezes the GSUB features `tnum` (tabular figures, digits and math signs only) and `cv11`
    (single-storey a) into the cmap, because nanokit's rasteriser (stb_truetype) does no OpenType shaping;
  - subsets to Latin (see UNICODES) and keeps only the `kern` GPOS feature (stb_truetype reads
    GPOS pair kerning); drops hinting, names and everything else not needed to draw.
Output names: Inter-<Weight>.ttf and InterDisplay-<Weight>.ttf for Light/Regular/Medium/SemiBold/Bold.
"""
import os
import sys
from fontTools.ttLib import TTFont
from fontTools import subset

WEIGHTS = ["Light", "Regular", "Medium", "SemiBold", "Bold"]
FAMILIES = ["Inter", "InterDisplay"]
FREEZE = ("tnum", "cv11")
# tnum also widens space, brackets and punctuation (.tf variants); freezing those would make running
# text look gappy. Only digits and math operators take the tabular forms; cv11 applies to all.
TABULAR_OK = set(range(0x30, 0x3A)) | {0x2B, 0x3C, 0x3D, 0x3E, 0xB1, 0xD7, 0xF7, 0x2212, 0x2248, 0x2260, 0x2264, 0x2265}

UNICODES = (
    list(range(0x20, 0x7F)) + list(range(0xA0, 0x180))
    + [0x2007, 0x2009, 0x200A, 0x202F, 0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D,
       0x201E, 0x2020, 0x2021, 0x2022, 0x2026, 0x2030, 0x2032, 0x2033, 0x2039, 0x203A, 0x20AC,
       0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2196, 0x2197, 0x2198, 0x2199, 0x2212, 0x2215,
       0x2248, 0x2260, 0x2264, 0x2265, 0x221E, 0x00B7, 0x2212, 0x25CF, 0x25CB, 0x2713]
)


def freeze(font):
    """Remap cmap entries through the single substitutions of the FREEZE features."""
    gsub = font["GSUB"].table
    lookups = set()
    for fr in gsub.FeatureList.FeatureRecord:
        if fr.FeatureTag in FREEZE:
            lookups.update(fr.Feature.LookupListIndex)
    subs = {}
    for idx in sorted(lookups):
        for st in gsub.LookupList.Lookup[idx].SubTable:
            if st.LookupType == 7:
                st = st.ExtSubTable
            if hasattr(st, "mapping"):
                subs.update(st.mapping)
    n = 0
    for table in font["cmap"].tables:
        for cp, g in list(table.cmap.items()):
            if g in subs and (not subs[g].endswith(".tf") or cp in TABULAR_OK):
                table.cmap[cp] = subs[g]
                n += 1
    return n


def build(src, dst):
    font = TTFont(src)
    n = freeze(font)
    opts = subset.Options()
    opts.layout_features = ["kern"]
    opts.hinting = False
    opts.notdef_outline = True
    opts.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    opts.drop_tables += ["DSIG", "STAT", "GDEF"]
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=UNICODES)
    sub.subset(font)
    font.save(dst)
    return n, os.path.getsize(dst)


if __name__ == "__main__":
    src_dir = sys.argv[1]
    out_dir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "..", "thirdparty", "inter")
    total = 0
    for fam in FAMILIES:
        for w in WEIGHTS:
            name = "%s-%s.ttf" % (fam, w)
            n, size = build(os.path.join(src_dir, name), os.path.join(out_dir, name))
            total += size
            print("%-28s frozen %3d  %7d bytes" % (name, n, size))
    print("total", total)
