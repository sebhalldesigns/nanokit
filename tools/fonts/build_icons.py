#!/usr/bin/env python3
"""Builds the bundled Phosphor icon fonts in thirdparty/phosphor/ from phosphor-icons/web v2.1.2.

    python build_icons.py <phosphor-icons/web checkout> [out folder] [names.txt]

Needs fonttools. Writes Phosphor-Light.ttf, Phosphor-Fill.ttf (private-use glyphs only, no
ligature table: nanokit does no shaping) and icons.txt, the `name codepoint` table nanokit uses
to turn an icon name in the text into its glyph (the same names as the web font's ligatures and
CSS classes, e.g. `caret-right`). Pass a names.txt (one icon name per line) to keep only those
icons and shrink the fonts; the default keeps all of them (~1500).
"""
import os
import re
import sys
from fontTools.ttLib import TTFont
from fontTools import subset


def read_names(web):
    css = open(os.path.join(web, "src", "light", "style.css"), encoding="utf-8").read()
    names = {}
    for m in re.finditer(r'\.ph-light\.ph-([a-z0-9-]+):before\s*\{\s*content:\s*"\\([0-9a-f]+)"', css):
        names[m.group(1)] = int(m.group(2), 16)
    return names


def build(src, dst, cps):
    font = TTFont(src)
    opts = subset.Options()
    opts.layout_features = []
    opts.hinting = False
    opts.notdef_outline = False
    opts.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    opts.drop_tables += ["DSIG", "STAT", "GDEF", "GSUB", "GPOS"]
    sub = subset.Subsetter(opts)
    sub.populate(unicodes=sorted(cps))
    sub.subset(font)
    font.save(dst)
    return os.path.getsize(dst)


if __name__ == "__main__":
    web = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "..", "thirdparty", "phosphor")
    names = read_names(web)
    if len(sys.argv) > 3:
        keep = [l.strip() for l in open(sys.argv[3]) if l.strip() and not l.startswith("#")]
        missing = [k for k in keep if k not in names]
        if missing:
            sys.exit("unknown icons: " + ", ".join(missing))
        names = {k: names[k] for k in keep}
    os.makedirs(out, exist_ok=True)
    cps = set(names.values())
    for w in ("Light", "Fill"):
        src = os.path.join(web, "src", w.lower(), "Phosphor-%s.ttf" % w)
        dst = os.path.join(out, "Phosphor-%s.ttf" % w)
        print(dst, build(src, dst, cps), "bytes")
    with open(os.path.join(out, "icons.txt"), "w", newline="\n") as f:
        for k in sorted(names):
            f.write("%s %x\n" % (k, names[k]))
    print(len(names), "icons")
