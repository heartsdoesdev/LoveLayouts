"""Frame-by-frame gameplay analysis with FFmpeg and OpenCV.

Two passes. The first looks at the whole video a few times a second to find where things change. The second goes
through every single frame of the video around those places, and through all of it when the video is short.
What it measures is the picture: how the world scrolls, what stays put in it, and what moves against it.
Gamemode and clicks are worked out from the player's line, so they're observations with a confidence, never facts.
"""
from __future__ import annotations
import json, subprocess
import cv2, numpy as np
from .db import Record

WIDTH = 480


def probe(path):
    run = subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-show_format", "-of", "json", str(path)], capture_output=True, text=True)
    if run.returncode: raise ValueError(run.stderr.strip() or "not a video FFmpeg can read")
    d = json.loads(run.stdout)
    v = next((s for s in d["streams"] if s["codec_type"] == "video"), None)
    if not v: raise ValueError("no picture in this file")
    a, b = map(int, v["avg_frame_rate"].split("/"))
    return {"fps": a / b if b else 0, "width": v["width"], "height": v["height"], "length": float(d["format"].get("duration", 0)),
        "audio": any(s["codec_type"] == "audio" for s in d["streams"])}


def frames(path, info, t0=0., t1=None, fps=None):
    """Grey frames with their times, decoded by FFmpeg."""
    h = round(info["height"] * WIDTH / info["width"] / 2) * 2
    rate = fps or info["fps"]
    cmd = ["ffmpeg", "-nostdin", "-v", "error", "-ss", f"{t0:.3f}", "-i", str(path)] + (["-t", f"{t1 - t0:.3f}"] if t1 else []) + \
        ["-vf", f"fps={rate},scale={WIDTH}:{h}", "-pix_fmt", "gray", "-f", "rawvideo", "-"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    try:
        i = 0
        while len(raw := p.stdout.read(WIDTH * h)) == WIDTH * h:
            yield t0 + i / rate, np.frombuffer(raw, np.uint8).reshape(h, WIDTH); i += 1
    finally:
        p.stdout.close(); p.kill(); p.wait()


def scroll(a, b):
    """How far the world moved between two frames, from the corners most of them agree on."""
    pts = cv2.goodFeaturesToTrack(a, 220, .02, 6)
    if pts is None or len(pts) < 8: return None
    new, ok, _ = cv2.calcOpticalFlowPyrLK(a, b, pts, None, winSize=(21, 21), maxLevel=3)
    ok = ok.ravel() == 1
    if ok.sum() < 8: return None
    p, d = pts[ok, 0], (new - pts)[ok, 0]
    # The world is whatever moves left together. Things standing still on screen are the player and the interface.
    moving = d[:, 0] < -.4
    if moving.sum() < 6: return {"dx": 0., "dy": 0., "agree": 0., "points": p, "flow": d}
    mid = np.median(d[moving], 0)
    same = np.linalg.norm(d - mid, axis=1) < 1.2
    return {"dx": float(np.median(d[same, 0])) if same.any() else float(mid[0]), "dy": float(np.median(d[same, 1])) if same.any() else float(mid[1]),
        "agree": float(same.mean()), "points": p, "flow": d}


def survey(path, info, rate=8.):
    """First pass: where does the picture change suddenly?"""
    out, last = [], None
    for t, f in frames(path, info, fps=min(rate, info["fps"])):
        small = cv2.GaussianBlur(f, (9, 9), 0)
        hist = cv2.calcHist([small], [0], None, [32], [0, 256]).ravel(); hist /= hist.sum()
        if last is not None: out.append((t, float(np.abs(hist - last[0]).sum()), float(small.mean() - last[1])))
        last = hist, small.mean()
    if not out: return []
    d = np.array([o[1] for o in out]); cut = max(.12, np.median(d) + 5 * np.median(np.abs(d - np.median(d))))
    found = []
    for t, x, _ in out:
        if x > cut and (not found or t - found[-1]["t"] > .3): found.append({"t": round(t, 3), "strength": round(x, 3)})
    return found


def plan(info, changes, full_under=150., around=1.2):
    """Which stretches get every frame."""
    if info["length"] <= full_under: return [(0., info["length"])]
    spans = []
    for c in changes:
        a, b = max(0, c["t"] - around), min(info["length"], c["t"] + around)
        if spans and a <= spans[-1][1]: spans[-1] = (spans[-1][0], b)
        else: spans.append((a, b))
    # And regular samples in between, so quiet parts aren't skipped altogether.
    for t in np.arange(5, info["length"] - 2, 15):
        if not any(a <= t <= b for a, b in spans): spans.append((float(t), float(t) + 2))
    return sorted(spans)


def closely(path, info, t0, t1):
    """Second pass, every frame: world scroll, the player's height in the world, and anything moving on its own."""
    rows, last, camera, seat = [], None, 0., None
    movers = []
    for t, f in frames(path, info, t0, t1):
        if last is not None and (s := scroll(last, f)):
            camera += s["dy"]
            row = {"t": t, "dx": s["dx"], "dy": s["dy"], "agree": s["agree"], "y": None}
            if s["dx"] < -.4:
                p, d = s["points"], s["flow"]
                still = (np.abs(d[:, 0]) < max(.35, .18 * -s["dx"])) & (p[:, 0] > WIDTH * .12) & (p[:, 0] < WIDTH * .6)
                # Interface text doesn't move at all, the player nearly always does; keep to where the player was.
                if seat is not None: still &= np.linalg.norm(p - seat, axis=1) < 34
                else: still &= np.abs(d[:, 1]) > .25
                if still.sum() >= 2:
                    q = np.median(p[still], 0)
                    seat = q if seat is None else .5 * seat + .5 * q
                    row["y"] = float(camera - q[1])
                own = d - (s["dx"], s["dy"])
                odd = (np.linalg.norm(own, axis=1) > 1.6) & ~still & (d[:, 0] < -.2 * -s["dx"])
                for (px, py), (ox, oy) in zip(p[odd], own[odd]): movers.append((t, px, py, float(ox), float(oy)))
            rows.append(row)
        last = f
    return rows, movers


def line(rows, fps):
    """The player's line, and the moments it changes on purpose."""
    ys = [(r["t"], r["y"]) for r in rows if r["y"] is not None]
    if len(ys) < 12 or len(ys) < .4 * len(rows): return None
    t, y = map(np.array, zip(*ys))
    y = np.array([np.median(y[max(0, i - 1):i + 2]) for i in range(len(y))])
    v = np.gradient(y, t)
    k = max(3, int(fps * .05) | 1)
    v = np.convolve(np.pad(v, k // 2, mode="edge"), np.ones(k) / k, "valid")
    scale = np.percentile(np.abs(v), 90) + 1e-6
    # A click shows up as speed changing within a couple of frames.
    w = max(2, int(fps * .07))
    jump = np.array([v[min(len(v) - 1, i + w)] - v[max(0, i - w)] for i in range(len(v))])
    turns = []
    for i in range(1, len(jump) - 1):
        if abs(jump[i]) > 1.1 * scale and abs(jump[i]) >= abs(jump[i - 1]) and abs(jump[i]) > abs(jump[i + 1]) and (not turns or t[i] - turns[-1]["t"] > .07):
            turns.append({"t": round(float(t[i]), 3), "up": bool(jump[i] > 0)})
    # Between turns: a wave draws straight lines, a jump or a ship draws curves, and standing is flat.
    flat = straight = total = 0.
    edges = [t[0] - .05] + [q["t"] for q in turns] + [t[-1] + .05]
    for c, d in zip(edges, edges[1:]):
        m = (t > c + .05) & (t < d - .05)
        if m.sum() < 6: continue
        x, z = t[m] - t[m].mean(), y[m]; span = x[-1] - x[0]
        bend, slope, _ = np.polyfit(x, z, 2)
        rise, sag = abs(slope) * span, abs(bend) * span ** 2 / 4
        total += span
        if rise + sag < .15 * scale * span: flat += span
        elif sag < .12 * rise: straight += span
    flat, straight = (flat / total, straight / total) if total else (0., 0.)
    guess, sure = ("wave", straight) if straight > .55 else ("ground", .35 + .4 * flat) if flat > .2 else ("flying", .35)
    return {"turns": turns, "flat": round(flat, 2), "straight": round(straight, 2), "motion": guess, "confidence": round(min(.75, sure), 2)}


def moving(movers, span):
    """Groups tracked points that move against the world into objects, and checks for a repeating rhythm."""
    if len(movers) < 12: return []
    m = np.array(movers); out = []
    for axis, name in ((4, "vertical"), (3, "horizontal")):
        big = m[np.abs(m[:, axis]) > 1.6]
        if len(big) < 12: continue
        ts = np.unique(big[:, 0]); mid = np.array([np.median(big[big[:, 0] == t, axis]) for t in ts])
        flips = ts[1:][np.sign(mid[1:]) != np.sign(mid[:-1])]
        period = float(2 * np.median(np.diff(flips))) if len(flips) > 3 else None
        out.append({"direction": name, "points": len(big), "t0": float(ts[0]), "t1": float(ts[-1]), "period": round(period, 3) if period and period > .15 else None})
    return out


def analyse(path, progress=lambda s: None):
    info = probe(path)
    if info["fps"] <= 0 or info["length"] <= 0: raise ValueError("no usable frame rate or length")
    progress("looking for changes")
    changes = survey(path, info)
    spans, seen, parts = plan(info, changes), 0, []
    for a, b in spans:
        progress(f"every frame from {a:.0f} to {b:.0f} s")
        rows, movers = closely(path, info, a, b); seen += len(rows)
        cuts = [a] + [c["t"] for c in changes if a + .5 < c["t"] < b - .5] + [b]
        for c, d in zip(cuts, cuts[1:]):
            mine = [r for r in rows if c <= r["t"] < d]
            speed = [-r["dx"] * info["fps"] for r in mine if r["dx"] < -.4]
            parts.append({"t0": round(c, 3), "t1": round(d, 3), "frames": len(mine), "scroll": round(float(np.mean([x for x in speed if .5 < x / np.median(speed) < 1.6])), 1) if len(speed) > 5 else None,
                "line": line(mine, info["fps"]), "moving": moving([m for m in movers if c <= m[0] < d], d - c)})
    total = info["length"] * info["fps"]
    return {**info, "changes": changes, "parts": parts, "frames_studied": seen, "coverage": round(min(1., (seen + len(spans)) / max(1, total)), 3),
        "limits": ([] if info["audio"] else ["no audio track, so nothing here says anything about sync"]) + ([] if any(p["line"] for p in parts) else ["the player couldn't be followed"])}


def records(v, ref, name="this video", tier=None):
    out = []
    for i, p in enumerate(v["parts"], 1):
        l, secs = p["line"], p["t1"] - p["t0"]
        if l and secs > 1:
            mode = "wave" if l["motion"] == "wave" else None
            rate = len(l["turns"]) / secs
            out.append(Record("pattern", f"Part {i} of {name}", f"{l['motion'].capitalize()} movement with about {rate:.1f} direction changes a second. Worked out from the picture.", mode=mode, tier=tier, ref=ref,
                t0=p["t0"], t1=p["t1"], data={"turns": [t["t"] for t in l["turns"]], "turns_per_second": round(rate, 2), "straight": l["straight"], "flat": l["flat"]},
                confidence=round(l["confidence"] * .7, 2), tags=["video", l["motion"]]))
        for m in p["moving"]:
            out.append(Record("movement", f"{m['direction'].capitalize()} movement in part {i} of {name}", f"Something moves {m['direction']}ly against the level" +
                (f", repeating every {m['period']:.2f} s." if m["period"] else "."), tier=tier, ref=ref, t0=m["t0"], t1=m["t1"], data=m, confidence=.35, tags=["video", "moving"]))
    for c in v["changes"]:
        out.append(Record("transition", f"Visual change at {c['t']:.1f} s in {name}", "The whole picture changes at once here, as at a gamemode change, flash or drop.", tier=tier, ref=ref, t0=c["t"], t1=c["t"],
            data=c, confidence=.4, tags=["video"]))
    return out
