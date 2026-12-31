"""First knowledge: measured levels and what experienced creators say, each with its source."""
import json
from pathlib import Path
from .db import Record
from .difficulty import level_records
HERE = Path(__file__).resolve().parent.parent / "seed"


def plant(k):
    fresh = 0
    for e in json.loads((HERE / "windows.json").read_text())["levels"]:
        ref = k.add_reference("analysis", f"{e['name']}: frame window count", e["url"], tags=["windows"], meta={"read": "numbers from the video's description; the footage itself was not watched"})
        k.set_reference(ref, status="analysed")
        for r in level_records(e, ref): fresh += k.add(r)[1]
    d = json.loads((HERE / "principles.json").read_text())
    refs = {}
    for key, s in d["sources"].items():
        refs[key] = k.add_reference("note", s["title"], s["url"], tags=["advice"], meta={"read": s["how"]}); k.set_reference(refs[key], status="analysed")
    for r in d["records"]: fresh += k.add(Record(r["category"], r["name"], r["description"], r["mode"], r["tier"], r["data"], refs[r["source"]], confidence=r["confidence"], status=r.get("status", "claim"), tags=r["tags"]))[1]
    return fresh
