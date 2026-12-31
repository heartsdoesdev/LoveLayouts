"""Difficulty from what a level asks of the player: how small the click windows are, and how fast they come.

Windows are in frames of 1/240 s. Published counts stop at 10, 12 or 20 frames, so only clicks of ten frames or fewer
are compared between levels: that's the one part every count includes.
"""
from __future__ import annotations
import math, statistics as st
from .db import Record

FRAME_MS = 1000 / 240


def pressure(windows, seconds):
    """Tight clicks a second, each weighing more the smaller it is."""
    return sum(1 / w for w in windows if 1 <= w <= 10) / seconds if seconds > 0 else 0.


def spread(counts): return [w for w, n in enumerate(counts, 1) for _ in range(n)]


def quantile(values, q):
    v = sorted(values)
    return v[min(len(v) - 1, int(q * len(v)))] if v else None


def level_records(entry, ref):
    w = spread(entry["windows"]); limit = len(entry["windows"])
    p, half = pressure(w, entry["seconds"]), quantile(w, .5)
    sure = .5 if "accurate" in entry["note"] else .65
    return [Record("timing", f"Click windows of {entry['name']}", f"{len(w)} clicks of {limit} frames or tighter in {entry['seconds']} s. Half of those are {half} frames ({half * FRAME_MS:.0f} ms) or less. "
        + f"Wider clicks weren't counted. {entry['note']}".strip(), tier=entry["tier"], ref=ref, confidence=sure, status="measured", tags=["windows"],
        data={"windows": entry["windows"], "limit": limit, "seconds": entry["seconds"], "median": half, "pressure": round(p, 4)})]


def model(k):
    """Pools the measured levels into the tiers the generator can aim for."""
    rows = [r for r in k.find(category="timing", tags=["windows"], status="measured", limit=1000) if "possibly impossible" not in r.description]
    groups = {"insane": [r for r in rows if r.tier == "insane demon"]}
    ext = sorted((r for r in rows if r.tier == "extreme demon"), key=lambda r: r.data["pressure"])
    # There's a clear gap between ordinary extremes and the ones made to be the hardest.
    groups["extreme"], groups["top"] = [r for r in ext if r.data["pressure"] < .15], [r for r in ext if r.data["pressure"] >= .15]
    out = {}
    for name, rs in groups.items():
        if not rs: continue
        # Every level counts the same, however many clicks it has.
        q = lambda f: round(st.mean(quantile(spread(r.data["windows"]), f) for r in rs), 1)
        out[name] = {"tight": q(.1), "mid": q(.5), "loose": q(.9), "pressure": [min(r.data["pressure"] for r in rs), max(r.data["pressure"] for r in rs)],
            "levels": [r.name.removeprefix("Click windows of ") for r in rs]}
    return out


def estimate(windows, seconds, m):
    """Closest tier for a set of windows. An estimate: precision is not the same as difficulty."""
    p = pressure(windows, seconds)
    if not m or p <= 0: return {"pressure": round(p, 4), "tier": "below insane demon", "sure": False}
    best = min(m, key=lambda t: abs(math.log(p) - st.mean(math.log(max(x, 1e-4)) for x in m[t]["pressure"])))
    low = min(v["pressure"][0] for v in m.values())
    return {"pressure": round(p, 4), "tier": "below insane demon" if p < .6 * low else best, "sure": sum(a <= p <= b for a, b in (v["pressure"] for v in m.values())) == 1}
