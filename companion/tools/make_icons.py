#!/usr/bin/env python3
"""Turns Lucide SVG icons into Android vector drawables: make_icons.py <lucide-static/icons> <res/drawable> name..."""
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


def path(el):
    a = {k: v for k, v in el.attrib.items()}
    f = lambda k: float(a.get(k, 0))
    tag = el.tag.split("}")[-1]
    if tag == "path":
        return a["d"]
    if tag == "line":
        return f"M{a['x1']},{a['y1']}L{a['x2']},{a['y2']}"
    if tag in ("polyline", "polygon"):
        pts = re.findall(r"[-\d.]+", a["points"])
        return "M" + "L".join(f"{x},{y}" for x, y in zip(pts[::2], pts[1::2])) + ("Z" if tag == "polygon" else "")
    if tag in ("circle", "ellipse"):
        rx, ry = (f("r"), f("r")) if tag == "circle" else (f("rx"), f("ry"))
        return f"M{f('cx') - rx:g},{f('cy'):g}a{rx:g},{ry:g} 0,1 0,{2 * rx:g} 0a{rx:g},{ry:g} 0,1 0,{-2 * rx:g} 0Z"
    if tag == "rect":
        x, y, w, h, r = f("x"), f("y"), f("width"), f("height"), float(a.get("rx", a.get("ry", 0)))
        return (f"M{x + r:g},{y:g}h{w - 2 * r:g}a{r:g},{r:g} 0,0 1,{r:g} {r:g}v{h - 2 * r:g}a{r:g},{r:g} 0,0 1,{-r:g} {r:g}"
                f"h{2 * r - w:g}a{r:g},{r:g} 0,0 1,{-r:g} {-r:g}v{2 * r - h:g}a{r:g},{r:g} 0,0 1,{r:g} {-r:g}Z")
    raise SystemExit(f"unknown element {tag}")


src, dst = Path(sys.argv[1]), Path(sys.argv[2])
for name in sys.argv[3:]:
    out = ['<vector xmlns:android="http://schemas.android.com/apk/res/android"',
           '    android:width="24dp" android:height="24dp" android:viewportWidth="24" android:viewportHeight="24">']
    for el in ET.parse(src / f"{name}.svg").getroot():
        out.append(f'    <path android:pathData="{path(el)}" android:strokeWidth="2" android:strokeColor="#FFFFFFFF"'
                   ' android:strokeLineCap="round" android:strokeLineJoin="round" />')
    (dst / f"ic_{name.replace('-', '_')}.xml").write_text("\n".join(out + ["</vector>", ""]))
