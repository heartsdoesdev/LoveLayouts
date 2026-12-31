"""Knowledge database, reference manager and retrieval, on SQLite."""
from __future__ import annotations
import hashlib, json, re, sqlite3, time, uuid
from dataclasses import dataclass, field, asdict
from difflib import SequenceMatcher
from pathlib import Path

CATEGORIES = ("pattern", "mode", "difficulty", "movement", "sync", "transition", "structure", "readability", "timing")
MODES = ("cube", "ship", "ball", "ufo", "wave", "robot", "spider", "swing")
TIERS = ("easy", "normal", "hard", "harder", "insane", "easy demon", "medium demon", "hard demon", "insane demon", "extreme demon")
# How far to trust a record. Only a person or an independent check can make something "verified".
STATUS = ("observation", "claim", "measured", "verified", "rejected")
KINDS = ("video", "audio", "level", "analysis", "note")

SCHEMA = """
CREATE TABLE IF NOT EXISTS refs(
  id TEXT PRIMARY KEY, kind TEXT NOT NULL, title TEXT NOT NULL, source TEXT NOT NULL, hash TEXT,
  description TEXT DEFAULT '', tags TEXT DEFAULT '[]', status TEXT DEFAULT 'added', meta TEXT DEFAULT '{}', added REAL);
CREATE UNIQUE INDEX IF NOT EXISTS refs_hash ON refs(hash) WHERE hash IS NOT NULL;
CREATE TABLE IF NOT EXISTS history(ref TEXT REFERENCES refs(id) ON DELETE CASCADE, at REAL, step TEXT, ok INTEGER, detail TEXT);
CREATE TABLE IF NOT EXISTS records(
  id TEXT PRIMARY KEY, category TEXT NOT NULL, name TEXT NOT NULL, description TEXT NOT NULL, mode TEXT, tier TEXT,
  data TEXT DEFAULT '{}', ref TEXT REFERENCES refs(id) ON DELETE SET NULL, t0 REAL, t1 REAL,
  confidence REAL NOT NULL, status TEXT NOT NULL, tags TEXT DEFAULT '[]', seen INTEGER DEFAULT 1,
  fingerprint TEXT, created REAL, updated REAL);
CREATE INDEX IF NOT EXISTS records_find ON records(category, mode, tier);
CREATE UNIQUE INDEX IF NOT EXISTS records_print ON records(fingerprint);
CREATE TABLE IF NOT EXISTS sources(record TEXT REFERENCES records(id) ON DELETE CASCADE, ref TEXT, PRIMARY KEY(record, ref));
CREATE TABLE IF NOT EXISTS edits(record TEXT, at REAL, field TEXT, old TEXT, new TEXT, reason TEXT);
CREATE TABLE IF NOT EXISTS conflicts(a TEXT, b TEXT, reason TEXT, settled INTEGER DEFAULT 0, PRIMARY KEY(a, b));
"""


@dataclass
class Record:
    category: str
    name: str
    description: str
    mode: str | None = None
    tier: str | None = None
    data: dict = field(default_factory=dict)
    ref: str | None = None
    t0: float | None = None
    t1: float | None = None
    confidence: float = 0.5
    status: str = "observation"
    tags: list = field(default_factory=list)
    id: str = ""
    seen: int = 1

    def check(self):
        if self.category not in CATEGORIES: raise ValueError(f"unknown category {self.category!r}")
        if self.mode and self.mode not in MODES: raise ValueError(f"unknown mode {self.mode!r}")
        if self.tier and self.tier not in TIERS: raise ValueError(f"unknown tier {self.tier!r}")
        if self.status not in STATUS: raise ValueError(f"unknown status {self.status!r}")
        if not 0 <= self.confidence <= 1: raise ValueError("confidence goes from 0 to 1")
        if not self.name.strip() or not self.description.strip(): raise ValueError("a record needs a name and a description")
        json.dumps(self.data)

    @property
    def fingerprint(self):
        words = " ".join(re.findall(r"[a-z0-9]+", self.name.lower()))
        return hashlib.sha1(f"{self.category}|{self.mode}|{self.tier}|{words}".encode()).hexdigest()


def file_hash(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""): h.update(block)
    return h.hexdigest()


class Knowledge:
    def __init__(self, path="knowledge.db"):
        self.path = str(path)
        self.sql = sqlite3.connect(self.path)
        self.sql.row_factory = sqlite3.Row
        self.sql.execute("PRAGMA foreign_keys=ON")
        self.sql.executescript(SCHEMA)

    def close(self): self.sql.close()
    def __enter__(self): return self
    def __exit__(self, *_): self.close()

    # ---- references ----
    def add_reference(self, kind, title, source, description="", tags=(), meta=None):
        """Adds a reference, or returns the one already there. Files are recognised by content, not by name."""
        if kind not in KINDS: raise ValueError(f"unknown kind of reference {kind!r}")
        local = Path(source)
        is_file = "://" not in source and local.is_file()
        if kind in ("video", "audio", "level") and "://" not in source and not is_file: raise FileNotFoundError(source)
        key = file_hash(local) if is_file else hashlib.sha256(f"{kind}|{source}|{title}".encode()).hexdigest()
        old = self.sql.execute("SELECT id FROM refs WHERE hash=?", (key,)).fetchone()
        if old: return old["id"]
        rid = "ref-" + uuid.uuid4().hex[:10]
        with self.sql:
            self.sql.execute("INSERT INTO refs VALUES(?,?,?,?,?,?,?,?,?,?)", (rid, kind, title, source, key, description,
                json.dumps(sorted(set(tags))), "added", json.dumps(meta or {}), time.time()))
        self.log(rid, "added", True, source)
        return rid

    def log(self, ref, step, ok, detail=""):
        with self.sql: self.sql.execute("INSERT INTO history VALUES(?,?,?,?,?)", (ref, time.time(), step, int(ok), detail))

    def set_reference(self, ref, status=None, **meta):
        row = self.reference(ref)
        with self.sql: self.sql.execute("UPDATE refs SET status=?, meta=? WHERE id=?",
            (status or row["status"], json.dumps({**row["meta"], **meta}), ref))

    def reference(self, ref):
        row = self.sql.execute("SELECT * FROM refs WHERE id=?", (ref,)).fetchone()
        if not row: raise KeyError(ref)
        out = dict(row); out["tags"] = json.loads(out["tags"]); out["meta"] = json.loads(out["meta"])
        out["history"] = [dict(h) for h in self.sql.execute("SELECT at, step, ok, detail FROM history WHERE ref=? ORDER BY at", (ref,))]
        return out

    def references(self, kind=None):
        rows = self.sql.execute("SELECT id FROM refs WHERE ? IS NULL OR kind=? ORDER BY added", (kind, kind)).fetchall()
        return [self.reference(r["id"]) for r in rows]

    # ---- records ----
    def _load(self, row):
        d = dict(row)
        return Record(**{k: d[k] for k in ("category", "name", "description", "mode", "tier", "ref", "t0", "t1", "confidence", "status", "id", "seen")},
            data=json.loads(d["data"]), tags=json.loads(d["tags"]))

    def get(self, rid):
        row = self.sql.execute("SELECT * FROM records WHERE id=?", (rid,)).fetchone()
        if not row: raise KeyError(rid)
        return self._load(row)

    def _twin(self, r):
        same = self.sql.execute("SELECT * FROM records WHERE fingerprint=?", (r.fingerprint,)).fetchone()
        if same: return self._load(same)
        for row in self.sql.execute("SELECT * FROM records WHERE category=? AND mode IS ? AND tier IS ?", (r.category, r.mode, r.tier)):
            other = self._load(row)
            if SequenceMatcher(None, r.name.lower(), other.name.lower()).ratio() > .92 and \
               SequenceMatcher(None, r.description.lower(), other.description.lower()).ratio() > .85: return other
        return None

    def add(self, r: Record):
        """Returns (id, fresh). Something already known gets another source instead of a second copy."""
        r.check()
        twin = self._twin(r)
        if twin:
            known = {s["ref"] for s in self.sql.execute("SELECT ref FROM sources WHERE record=?", (twin.id,))}
            if r.ref and r.ref not in known:
                with self.sql:
                    self.sql.execute("INSERT INTO sources VALUES(?,?)", (twin.id, r.ref))
                    # An independent second source helps, but repetition alone never makes something certain.
                    better = min(.9, max(twin.confidence, 1 - (1 - twin.confidence) * (1 - r.confidence * .5)))
                    if twin.status != "rejected": self.sql.execute(
                        "UPDATE records SET confidence=?, seen=seen+1, updated=? WHERE id=?", (max(better, twin.confidence), time.time(), twin.id))
                why = self._contradicts(twin, r)
                if why: self._conflict_note(twin.id, r, why)
            return twin.id, False
        r.id = "k-" + uuid.uuid4().hex[:10]
        now = time.time()
        with self.sql:
            self.sql.execute("INSERT INTO records VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)", (r.id, r.category, r.name, r.description, r.mode, r.tier,
                json.dumps(r.data), r.ref, r.t0, r.t1, r.confidence, r.status, json.dumps(sorted(set(r.tags))), 1, r.fingerprint, now, now))
            if r.ref: self.sql.execute("INSERT INTO sources VALUES(?,?)", (r.id, r.ref))
        for row in self.sql.execute("SELECT * FROM records WHERE category=? AND id<>? AND status<>'rejected'", (r.category, r.id)).fetchall():
            other = self._load(row)
            if other.mode == r.mode and other.tier == r.tier and (why := self._contradicts(other, r)): self._conflict(other.id, r.id, why)
        return r.id, True

    @staticmethod
    def _contradicts(a, b):
        """Two records disagree when they put clearly different numbers, or opposite advice, on the same `about`."""
        if not a.data.get("about") or a.data.get("about") != b.data.get("about"): return None
        x, y = a.data.get("value"), b.data.get("value")
        if isinstance(x, bool) or isinstance(y, bool) or isinstance(x, str) or isinstance(y, str):
            return f"{a.data['about']}: {x} against {y}" if x != y else None
        if x is None or y is None: return None
        return f"{a.data['about']}: {x} against {y}" if abs(x - y) > .35 * max(abs(x), abs(y)) else None

    def _conflict(self, a, b, why):
        with self.sql: self.sql.execute("INSERT OR IGNORE INTO conflicts VALUES(?,?,?,0)", (*sorted((a, b)), why))
    def _conflict_note(self, rid, r, why): self._conflict(rid, f"{r.ref}", why)

    def conflicts(self): return [dict(c) for c in self.sql.execute("SELECT a, b, reason FROM conflicts WHERE settled=0")]
    def settle(self, a, b):
        with self.sql: self.sql.execute("UPDATE conflicts SET settled=1 WHERE a=? AND b=?", tuple(sorted((a, b))))

    def update(self, rid, reason="", **changes):
        """A manual correction. Every change is kept in the record's history."""
        r = self.get(rid)
        for k in changes:
            if k not in ("category", "name", "description", "mode", "tier", "data", "t0", "t1", "confidence", "status", "tags"): raise ValueError(f"can't change {k!r}")
        old = asdict(r)
        for k, v in changes.items(): setattr(r, k, v)
        r.check()
        clash = self.sql.execute("SELECT id FROM records WHERE fingerprint=? AND id<>?", (r.fingerprint, rid)).fetchone()
        if clash: raise ValueError(f"that would make it the same as {clash['id']}")
        with self.sql:
            for k, v in changes.items(): self.sql.execute("INSERT INTO edits VALUES(?,?,?,?,?,?)", (rid, time.time(), k, json.dumps(old[k]), json.dumps(v), reason))
            self.sql.execute("""UPDATE records SET category=?, name=?, description=?, mode=?, tier=?, data=?, t0=?, t1=?, confidence=?, status=?, tags=?,
                fingerprint=?, updated=? WHERE id=?""", (r.category, r.name, r.description, r.mode, r.tier, json.dumps(r.data), r.t0, r.t1, r.confidence,
                r.status, json.dumps(sorted(set(r.tags))), r.fingerprint, time.time(), rid))

    def edits(self, rid): return [dict(e) for e in self.sql.execute("SELECT * FROM edits WHERE record=? ORDER BY at", (rid,))]
    def sources(self, rid): return [s["ref"] for s in self.sql.execute("SELECT ref FROM sources WHERE record=?", (rid,))]

    def remove(self, rid):
        self.get(rid)
        with self.sql:
            self.sql.execute("DELETE FROM records WHERE id=?", (rid,))
            self.sql.execute("DELETE FROM conflicts WHERE a=? OR b=?", (rid, rid))

    # ---- retrieval ----
    def find(self, text="", category=None, mode=None, tier=None, tags=(), status=None, min_confidence=0., limit=10):
        """The few records that answer a request, best first. A record for any mode or tier still counts, just less."""
        words = [w for w in re.findall(r"[a-z0-9]+", text.lower()) if len(w) > 2]
        out = []
        for row in self.sql.execute("SELECT * FROM records WHERE confidence>=?", (min_confidence,)):
            r = self._load(row)
            if category and r.category != category or status and r.status != status or not status and r.status == "rejected": continue
            if mode and r.mode not in (mode, None) or tier and r.tier not in (tier, None): continue
            if tags and not set(tags) <= set(r.tags): continue
            name, body = r.name.lower(), f"{r.description} {' '.join(r.tags)} {r.mode or ''} {r.tier or ''} {r.category}".lower()
            hits = sum(3 * (w in name) + (w in body) for w in words)
            if words and not hits: continue
            score = hits / max(1, 4 * len(words)) + r.confidence + {"verified": .4, "measured": .3}.get(r.status, 0)
            score += .5 * bool(mode and r.mode == mode) + .5 * bool(tier and r.tier == tier)
            out.append((score, r))
        out.sort(key=lambda x: (-x[0], x[1].id))
        return [r for _, r in out[:limit]]

    def stats(self):
        one = lambda q: self.sql.execute(q).fetchone()[0]
        group = lambda c: {r[0] or "any": r[1] for r in self.sql.execute(f"SELECT {c}, COUNT(*) FROM records GROUP BY {c} ORDER BY 2 DESC")}
        return {"references": one("SELECT COUNT(*) FROM refs"), "records": one("SELECT COUNT(*) FROM records"),
            "categories": group("category"), "status": group("status"), "modes": group("mode"), "open_conflicts": len(self.conflicts())}
