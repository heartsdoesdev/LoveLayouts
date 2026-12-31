"""Reads a .gmd level and measures how it is put together. Exact, because it's the level itself rather than a recording."""
from __future__ import annotations
import base64, collections, re, statistics as st, zlib
from pathlib import Path
from .db import Record

PORTALS = {12: "cube", 13: "ship", 47: "ball", 111: "ufo", 660: "wave", 745: "robot", 1331: "spider", 1933: "swing"}
SPEEDS = {200: 251.16, 201: 311.58, 202: 387.42, 203: 468.0, 1334: 576.0}  # units a second
SPEED_NAMES = {200: "0.5x", 201: "1x", 202: "2x", 203: "3x", 1334: "4x"}
ORBS = {36: "yellow", 141: "pink", 1333: "red", 84: "blue", 1022: "green", 1330: "black", 1704: "dash", 1751: "gravity dash"}
PADS = {35: "yellow", 140: "pink", 1332: "red", 67: "blue"}
GRAVITY = {10, 11, 2926}
EASING = ("none", "ease in out", "ease in", "ease out", "elastic in out", "elastic in", "elastic out", "bounce in out", "bounce in", "bounce out",
    "exponential in out", "exponential in", "exponential out", "sine in out", "sine in", "sine out", "back in out", "back in", "back out")


def load(path):
    text = Path(path).read_text(errors="replace")
    keys = dict(re.findall(r"<k>(k\w+)</k><[sir]>(.*?)</[sir]>", text, re.S))
    if "k4" not in keys: raise ValueError("no level data in this file")
    raw = keys["k4"]
    if not raw.startswith("kS") and "," not in raw[:200]:
        packed = base64.urlsafe_b64decode(raw + "=" * (-len(raw) % 4))
        unpack = zlib.decompressobj(47)
        raw = unpack.decompress(packed, 200_000_000).decode(errors="replace")  # a cap, so a bad file can't fill the memory
        if unpack.unconsumed_tail: raise ValueError("level data is unreasonably large")
    head, *rest = raw.strip(";").split(";")
    objects = []
    for part in rest:
        f = part.split(",")
        o = {f[i]: f[i + 1] for i in range(0, len(f) - 1, 2)}
        if "1" in o and "2" in o and "3" in o: objects.append(o)
    h = head.split(",")
    return {"name": keys.get("k2", Path(path).stem), "head": {h[i]: h[i + 1] for i in range(0, len(h) - 1, 2)}, "objects": objects}


def num(o, k, default=0.):
    try: return float(o.get(k, default))
    except ValueError: return default


def timeline(level):
    """x to seconds, following the speed portals."""
    start = {"0": 311.58, "1": 251.16, "2": 387.42, "3": 468., "4": 576.}.get(level["head"].get("kA4", "0"), 311.58)
    marks, t, x, v = [(0., 0., start)], 0., 0., start
    for px, o in sorted((num(o, "2"), int(float(o["1"]))) for o in level["objects"] if int(float(o["1"])) in SPEEDS and o.get("13", "1") != "0"):
        if px <= x: v = SPEEDS[o]; marks[-1] = (x, t, v); continue
        t += (px - x) / v; x = px; v = SPEEDS[o]; marks.append((x, t, v))
    def at(q):
        m = marks[0]
        for k in marks:
            if k[0] > q: break
            m = k
        return m[1] + (q - m[0]) / m[2]
    return at, marks


def measure(level):
    at, marks = timeline(level)
    ids = lambda o: int(float(o["1"]))
    objs = level["objects"]
    portals = sorted((num(o, "2"), num(o, "3"), PORTALS[ids(o)], num(o, "6")) for o in objs if ids(o) in PORTALS)
    orbs = sorted((num(o, "2"), num(o, "3"), ORBS[ids(o)]) for o in objs if ids(o) in ORBS)
    end = max((num(o, "2") for o in objs), default=0)
    sections, moves = [], []
    mode, since = {"0": "cube", "1": "ship", "2": "ball", "3": "ufo", "4": "wave", "5": "robot", "6": "spider", "7": "swing"}.get(level["head"].get("kA2", "0"), "cube"), 0.
    for x, y, m, rot in portals:
        if m == mode: continue
        inside = [c for ox, oy, c in orbs if abs(ox - x) < 26 and abs(oy - y) < 34]
        sections.append({"mode": mode, "x0": since, "x1": x, "t0": at(since), "t1": at(x)})
        moves.append({"from": mode, "to": m, "t": at(x), "orb": inside[0] if inside else None, "rotated": abs(rot) % 180 not in (0,)})
        mode, since = m, x
    sections.append({"mode": mode, "x0": since, "x1": end, "t0": at(since), "t1": at(end)})
    for s in sections:
        inside = [o for o in orbs if s["x0"] <= o[0] < s["x1"]]
        s["orbs"] = len(inside); s["orb_kinds"] = dict(collections.Counter(o[2] for o in inside))
    triggers = []
    for o in objs:
        if ids(o) != 901: continue
        dx, dy, dur, ease = num(o, "28"), num(o, "29"), num(o, "10"), int(num(o, "30"))
        if dx or dy: triggers.append({"t": at(num(o, "2")), "dx": dx, "dy": dy, "duration": dur, "easing": EASING[ease] if ease < len(EASING) else str(ease), "group": int(num(o, "51"))})
    return {"length": at(end), "objects": len(objs), "sections": sections, "transitions": moves, "speeds": [(m[1], m[2]) for m in marks],
        "orbs": dict(collections.Counter(o[2] for o in orbs)), "moves": sorted(triggers, key=lambda m: m["t"])}


def records(m, ref, tier=None, name="this level"):
    """What the measurements say. One level is one example, so confidence stays modest."""
    out, s = [], m["sections"]
    add = lambda *a, **k: out.append(Record(*a, ref=ref, tier=tier, **{"status": "measured", "confidence": .55, **k}))
    long = [x["t1"] - x["t0"] for x in s if x["t1"] > x["t0"]]
    if len(long) > 3:
        add("structure", f"Section length in {name}", f"A gamemode typically lasts {st.median(long):.1f} s here, between {min(long):.1f} and {max(long):.1f} s, over {len(long)} sections.",
            data={"about": "section seconds", "value": round(st.median(long), 2), "sections": len(long)}, tags=["pacing"])
    for mode in sorted({x["mode"] for x in s}):
        mine = [x for x in s if x["mode"] == mode and x["t1"] - x["t0"] > .1]
        if len(mine) < 2: continue
        secs = sum(x["t1"] - x["t0"] for x in mine)
        kinds = collections.Counter()
        for x in mine: kinds.update(x["orb_kinds"])
        add("mode", f"{mode.capitalize()} sections in {name}", f"{len(mine)} {mode} sections, {secs:.0f} s in all, with {sum(kinds.values()) / secs:.1f} orbs a second"
            + (f", mostly {' and '.join(k for k, _ in kinds.most_common(2))}." if kinds else "."), mode=mode,
            data={"orbs_per_second": round(sum(kinds.values()) / secs, 2), "orbs": dict(kinds), "seconds": round(secs, 1)}, tags=["orbs"])
    t = m["transitions"]
    if len(t) > 3:
        share = sum(bool(x["orb"]) for x in t) / len(t)
        add("transition", f"Orbs inside portals in {name}", f"{share:.0%} of its {len(t)} gamemode changes have an orb inside the portal, so the change happens on a click.",
            data={"about": "orb in portal share", "value": round(share, 2), "orbs": dict(collections.Counter(x["orb"] for x in t if x["orb"]))}, tags=["orbs", "portals"])
        pairs = collections.Counter((x["from"], x["to"]) for x in t)
        add("transition", f"Most common gamemode changes in {name}", "; ".join(f"{a} to {b} {n} times" for (a, b), n in pairs.most_common(4)) + ".",
            data={"pairs": [[a, b, n] for (a, b), n in pairs.most_common(12)]}, tags=["portals"])
    mv = m["moves"]
    if len(mv) > 3:
        ease = collections.Counter(x["easing"] for x in mv)
        d = [x["duration"] for x in mv if x["duration"] > 0]
        add("movement", f"Move triggers in {name}", f"{len(mv)} move triggers. Easing is mostly {' and '.join(k for k, _ in ease.most_common(2))}; half of the moves take {st.median(d):.2f} s or less." if d else f"{len(mv)} instant moves.",
            data={"easing": dict(ease), "median_seconds": round(st.median(d), 3) if d else 0, "vertical": sum(abs(x["dy"]) > abs(x["dx"]) for x in mv)}, tags=["easing", "triggers"],
            confidence=.45)
    return out
