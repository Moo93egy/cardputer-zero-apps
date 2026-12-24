#!/usr/bin/env python3
"""Makes the page's icons and texts from the Android app's, so that both say the same.

Usage: tools/make_web.py [--check]    (--check only reports files that are out of date)
"""
import json
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent
RES = ROOT / "android/app/src/main/res"
WEB = ROOT / "device/web"
ANDROID = "{http://schemas.android.com/apk/res/android}"


def icons():
    found = {}
    for f in sorted((RES / "drawable").glob("ic_*.xml")):
        paths = [p.get(ANDROID + "pathData") for p in ET.parse(f).getroot().iter("path")]
        found[f.stem[3:]] = "|".join(paths)  # one path each, because some begin with a relative step
    return found


def texts(folder):
    def text(e):
        return re.sub(r"\\(.)", lambda m: "\n" if m[1] == "n" else m[1], "".join(e.itertext()))

    root = ET.parse(RES / folder / "strings.xml").getroot()
    found = {e.get("name"): text(e) for e in root.iter("string")}
    for p in root.iter("plurals"):
        found[p.get("name")] = {i.get("quantity"): text(i) for i in p.iter("item")}
    return dict(sorted(found.items()))


def module(data):
    return "// Made by tools/make_web.py from the Android app. Do not edit.\nexport default " + json.dumps(data, ensure_ascii=False, indent=0) + "\n"


made = {"icons.js": icons(), "text-en.js": texts("values"), "text-ar.js": texts("values-ar")}
old = [n for n, d in made.items() if not (WEB / n).exists() or (WEB / n).read_text("utf-8") != module(d)]
if "--check" in sys.argv:
    sys.exit(f"Run tools/make_web.py, out of date: {', '.join(old)}" if old else 0)
for n in old:
    (WEB / n).write_text(module(made[n]), "utf-8")
    print("wrote", n)
