"""python -m lovelayouts_intel <command>"""
import argparse, json, sys
from pathlib import Path
from . import difficulty, seed
from .db import CATEGORIES, KINDS, MODES, STATUS, TIERS, Knowledge, Record

KIND = {".mp4": "video", ".mkv": "video", ".mov": "video", ".webm": "video", ".avi": "video", ".mp3": "audio", ".ogg": "audio", ".wav": "audio", ".m4a": "audio", ".flac": "audio", ".gmd": "level"}


def study(k, path, title=None, tier=None, tags=(), say=lambda s: None):
    """Adds a file and everything that can be learned from it. Returns (reference, new records, what was not possible)."""
    p = Path(path)
    kind = KIND.get(p.suffix.lower())
    if not kind: raise ValueError(f"don't know what to do with a {p.suffix or 'nameless'} file")
    name = title or p.stem
    ref = k.add_reference(kind, name, str(p.resolve()), tags=tags)
    out, missing = [], []
    try:
        if kind == "level":
            from . import levels
            m = levels.measure(levels.load(p)); out += levels.records(m, ref, tier, name); k.log(ref, "level", True, f"{m['objects']} objects")
        if kind == "video":
            from . import video
            v = video.analyse(p, say); out += video.records(v, ref, name, tier); missing += v["limits"]
            k.log(ref, "video", True, f"{v['frames_studied']} frames, {v['coverage']:.0%} of the video"); k.set_reference(ref, coverage=v["coverage"])
        if kind == "audio" or kind == "video":
            from . import audio
            try:
                a = audio.analyse(p); out += audio.records(a, ref, name); k.log(ref, "audio", True, f"{a['bpm']} BPM")
                if kind == "video":
                    turns = [t["t"] for q in v["parts"] if q["line"] for t in q["line"]["turns"]]
                    s = audio.sync(a, turns)
                    if s and s["inputs"] >= 8: out.append(Record("sync", f"Sync of {name}", f"{s['sounds']:.0%} of {s['inputs']} direction changes land within 50 ms of a sound; random ones would score {s['chance']:.0%}.",
                        tier=tier, ref=ref, data=s, confidence=.4, tags=["music", "video"]))
            except audio.NoAudio as e:
                k.log(ref, "audio", False, str(e))
                if kind == "audio": raise
                if not any("audio" in m for m in missing): missing.append(f"audio not analysed: {e}")
    except Exception as e:
        k.log(ref, "failed", False, str(e)); k.set_reference(ref, status="failed"); raise
    fresh = sum(k.add(r)[1] for r in out)
    k.set_reference(ref, status="analysed", missing=missing)
    return ref, fresh, missing


def main(argv=None):
    ap = argparse.ArgumentParser(prog="lovelayouts_intel", description="LoveLayouts' library of gameplay knowledge")
    ap.add_argument("--db", default="knowledge.db")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("seed", help="add the built-in measured levels and creator advice")
    p = sub.add_parser("study", help="learn from a video, song or .gmd level"); p.add_argument("file"); p.add_argument("--title"); p.add_argument("--tier", choices=TIERS); p.add_argument("--tag", action="append", default=[])
    p = sub.add_parser("note", help="add something you noticed yourself")
    p.add_argument("category", choices=CATEGORIES); p.add_argument("name"); p.add_argument("description"); p.add_argument("--mode", choices=MODES); p.add_argument("--tier", choices=TIERS)
    p.add_argument("--source", default="own observation"); p.add_argument("--confidence", type=float, default=.6); p.add_argument("--tag", action="append", default=[]); p.add_argument("--data", type=json.loads, default={})
    p = sub.add_parser("find", help="look something up"); p.add_argument("text", nargs="?", default=""); p.add_argument("--category", choices=CATEGORIES); p.add_argument("--mode", choices=MODES)
    p.add_argument("--tier", choices=TIERS); p.add_argument("--tag", action="append", default=[]); p.add_argument("--min-confidence", type=float, default=0.); p.add_argument("--limit", type=int, default=10); p.add_argument("--json", action="store_true")
    p = sub.add_parser("fix", help="correct a record"); p.add_argument("id"); p.add_argument("--reason", default=""); p.add_argument("--status", choices=STATUS); p.add_argument("--confidence", type=float); p.add_argument("--name"); p.add_argument("--description")
    p = sub.add_parser("remove"); p.add_argument("id")
    sub.add_parser("refs"); sub.add_parser("conflicts"); sub.add_parser("stats")
    p = sub.add_parser("export", help="write the file the generator reads"); p.add_argument("out")
    a = ap.parse_args(argv)
    with Knowledge(a.db) as k:
        try:
            if a.cmd == "seed": print(f"{seed.plant(k)} new records")
            elif a.cmd == "study":
                ref, fresh, missing = study(k, a.file, a.title, a.tier, a.tag, lambda s: print("  " + s, file=sys.stderr))
                print(f"{ref}: {fresh} new records"); [print("  not possible:", m) for m in missing]
            elif a.cmd == "note":
                ref = k.add_reference("note", a.source, a.source)
                rid, new = k.add(Record(a.category, a.name, a.description, a.mode, a.tier, a.data, ref, confidence=a.confidence, tags=a.tag)); print(rid, "added" if new else "already known, source added")
            elif a.cmd == "find":
                rs = k.find(a.text, a.category, a.mode, a.tier, a.tag, None, a.min_confidence, a.limit)
                if a.json: print(json.dumps([r.__dict__ for r in rs], indent=1))
                else:
                    for r in rs: print(f"{r.id}  [{r.category}{', ' + r.mode if r.mode else ''}{', ' + r.tier if r.tier else ''}]  {r.name}\n    {r.description}\n    {r.status}, {r.confidence:.0%} sure, from {', '.join(k.reference(s)['title'] for s in k.sources(r.id)) or 'nowhere'}")
                    if not rs: print("nothing known about that yet")
            elif a.cmd == "fix": k.update(a.id, a.reason, **{f: getattr(a, f) for f in ("status", "confidence", "name", "description") if getattr(a, f) is not None}); print("corrected")
            elif a.cmd == "remove": k.remove(a.id); print("removed")
            elif a.cmd == "refs": [print(f"{r['id']}  {r['kind']:8} {r['status']:9} {r['title']}  {r['source']}") for r in k.references()]
            elif a.cmd == "conflicts": [print(f"{c['a']} / {c['b']}: {c['reason']}") for c in k.conflicts()] or print("none")
            elif a.cmd == "stats": print(json.dumps(k.stats(), indent=1))
            elif a.cmd == "export":
                from .export import header, render
                Path(a.out).write_text(header(k) if a.out.endswith(".hpp") else render(k)); print("written to", a.out)
        except (KeyError, ValueError, FileNotFoundError) as e: print("error:", e, file=sys.stderr); return 1
    return 0


if __name__ == "__main__": sys.exit(main())
