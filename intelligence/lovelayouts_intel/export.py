"""The one door between this and the generator: a small text file the mod reads."""
from __future__ import annotations
from .difficulty import model

# Where nobody has published measurements, these are design choices, and the file says so.
CHOSEN = [("Easy", 0., 60, 110, 170), ("Hard", .2, 34, 62, 100), ("Hard Demon", .4, 17, 30, 52)]


def render(k):
    m = model(k)
    if not {"insane", "extreme", "top"} <= set(m): raise ValueError("not enough measured levels to export")
    # A harder tier is never looser. Where small samples say so anyway, the difference is noise and both get the average.
    order = ["insane", "extreme", "top"]
    for f in ("tight", "mid", "loose"):
        runs = [[m[t][f], 1] for t in order]; i = 1
        while i < len(runs):
            if runs[i][0] > runs[i - 1][0]:
                (a, n), (b, c) = runs[i - 1], runs[i]; runs[i - 1:i + 1] = [[(a * n + b * c) / (n + c), n + c]]; i = max(1, i - 1)
            else: i += 1
        flat = [v for v, n in runs for _ in range(n)]
        for t, v in zip(order, flat): m[t][f] = round(v, 1)
    lines = ["# LoveLayouts knowledge. Made by lovelayouts_intel, read by the mod.", "version 1",
        "# tier <slider> <measured> <tight> <typical> <loose> <pressure> <name>   windows in frames of 1/240 s"]
    for name, at, a, b, c in CHOSEN: lines.append(f"tier {at:.2f} 0 {a} {b} {c} 0 {name}")
    for key, at, name in (("insane", .6, "Insane Demon"), ("extreme", .8, "Extreme Demon"), ("top", 1., "Top Extreme")):
        t = m[key]; lo, hi = t["pressure"]
        lines += [f"# from {', '.join(t['levels'])}", f"tier {at:.2f} 1 {t['tight']} {t['mid']} {t['loose']} {(lo * hi) ** .5:.4f} {name}"]
    row = [r.data["value"] for r in k.find(category="readability", limit=1000) if r.data.get("about") == "orbs in a row"]
    if row: lines.append(f"orbs_in_a_row {int(min(row))}")
    return "\n".join(lines) + "\n"


def header(k):
    return '#pragma once\n// Written by lovelayouts_intel export. Don\'t edit: change the knowledge and export again.\nnamespace love {\ninline constexpr char kKnowledge[] = R"know(' + render(k) + ')know";\n}\n'
