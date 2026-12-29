#!/usr/bin/env python3
"""Turns data/squads.txt into src/squads.cpp. Usage: tools/make_squads.py

A team:   = CODE | Name | group | home shirt,shorts,socks | away shirt,shorts,socks | formation
A player: number ROLE rating[gift] Z-Name      (18 for each team; every name starts with Z-; gifts are explained in src/teams.h)
"""
import os
import re
import sys
import unicodedata

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FORMATIONS = ["4-4-2", "4-3-3", "4-2-3-1", "3-5-2", "5-3-2", "3-4-3"]
ROLES = "GK CB LB RB DM CM LM RM AM LW RW ST".split()
SPECIAL = str.maketrans({"ø": "o", "Ø": "O", "ł": "l", "Ł": "L", "đ": "d", "Đ": "D", "ı": "i", "ß": "ss", "æ": "ae", "Æ": "Ae", "ð": "d", "þ": "th", "’": "'"})


def plain(text):  # the font has only ASCII
    text = unicodedata.normalize("NFKD", text.translate(SPECIAL))
    return "".join(c for c in text if not unicodedata.combining(c)).encode("ascii").decode()


teams = []
for n, line in enumerate(open(os.path.join(here, "data", "squads.txt"), encoding="utf-8"), 1):
    line = line.split("#")[0].strip()
    if not line:
        continue
    if line.startswith("="):
        code, name, group, home, away, formation = [p.strip() for p in line[1:].split("|")]
        teams.append((code, plain(name), int(group), home.split(","), away.split(","), FORMATIONS.index(formation), []))
        continue
    m = re.fullmatch(r"(\d+) (\w+) (\d\d)([pscdt]?) (Z-.+)", line)
    if not m or m[2] not in ROLES:
        sys.exit(f"line {n}: {line}")
    teams[-1][6].append((plain(m[5]), m[2], int(m[1]), int(m[3]), m[4] or " "))
teams.sort(key=lambda t: t[2])  # stable: the order of the file within a group
out = ["// Made by tools/make_squads.py from data/squads.txt.", '#include "teams.h"', "", "namespace ze {", "", "const Team kTeams[kTeamCount] = {"]
for code, name, group, home, away, formation, squad in teams:
    if len(squad) != 18 or sum(p[1] == "GK" for p in squad) != 2:
        sys.exit(f"{name}: {len(squad)} players")
    if len({p[2] for p in squad}) != 18:
        sys.exit(f"{name}: a number twice: {sorted(p[2] for p in squad)}")
    kit = lambda k: "{" + ", ".join("0x" + c.upper() for c in k) + "}"
    out.append(f'    {{"{name}", "{code}", {group}, {kit(home)}, {kit(away)}, {formation},')
    rows = [f"{{\"{p}\", Role::{role}, {number}, {rating}, '{gift}'}}" for p, role, number, rating, gift in squad]
    lines = [", ".join(rows[i:i + 3]) for i in range(0, 18, 3)]
    out.append("     {" + ",\n      ".join(lines) + "}},")
out += ["};", "", "}  // namespace ze", ""]
open(os.path.join(here, "src", "squads.cpp"), "w").write("\n".join(out))
print(len(teams), "teams")
