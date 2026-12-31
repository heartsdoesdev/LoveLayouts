import json, sys
from pathlib import Path
import numpy as np, pytest
sys.path[:0] = [str(Path(__file__).parents[1]), str(Path(__file__).parent)]
import clip
from lovelayouts_intel import Knowledge, Record, audio, difficulty, export, levels, seed, video
from lovelayouts_intel.__main__ import main, study


@pytest.fixture
def k(tmp_path):
    with Knowledge(tmp_path / "k.db") as k: yield k


def rec(name="Tight corners", text="Corners a block wide at three times speed.", **a): return Record(a.pop("category", "pattern"), name, text, **{"mode": "wave", "tier": "extreme demon", **a})


def test_survives_a_restart(tmp_path):
    with Knowledge(tmp_path / "k.db") as k: rid, _ = k.add(rec(data={"gap": 1}))
    with Knowledge(tmp_path / "k.db") as k: assert k.get(rid).data == {"gap": 1}


def test_duplicates_merge_and_repeats_do_not_become_truth(k):
    refs = [k.add_reference("note", f"n{i}", f"https://x/{i}") for i in range(30)]
    ids = {k.add(rec(ref=r))[0] for r in refs}
    assert len(ids) == 1
    r = k.get(ids.pop()); assert r.seen == 30 and .5 < r.confidence <= .9 and r.status == "observation"
    before = r.confidence; k.add(rec(ref=refs[0])); assert k.get(r.id).confidence == before
    assert k.add(rec("Tight corner", "Corners a block wide at three times speed!"))[1] is False
    assert k.add(rec(mode="ship"))[1] is True


def test_conflicts_are_flagged(k):
    a, _ = k.add(rec("A", "Two and a half.", data={"about": "cps", "value": 2.5})); b, _ = k.add(rec("B", "Eight or more.", data={"about": "cps", "value": 8}))
    k.add(rec("C", "Nearly the same.", data={"about": "cps", "value": 2.6}))
    assert {(c["a"], c["b"]) for c in k.conflicts()} >= {tuple(sorted((a, b)))}
    n = len(k.conflicts()); k.settle(a, b); assert len(k.conflicts()) == n - 1


def test_corrections_keep_history_and_bad_values_are_refused(k):
    rid, _ = k.add(rec()); k.update(rid, "checked by hand", status="verified", confidence=.95)
    assert [e["field"] for e in k.edits(rid)] == ["status", "confidence"] and k.get(rid).status == "verified"
    for bad in ({"confidence": 2}, {"status": "true"}, {"mode": "plane"}, {"id": "x"}):
        with pytest.raises(ValueError): k.update(rid, **bad)
    assert k.get(rid).confidence == .95
    k.remove(rid)
    with pytest.raises(KeyError): k.get(rid)


def test_find_is_specific(k):
    seed.plant(k)
    got = k.find("wave", mode="wave", tier="extreme demon"); assert got and all(r.mode in ("wave", None) and r.tier in ("extreme demon", None) for r in got) and got[0].mode == "wave"
    assert k.find("ship", mode="ship", tier="extreme demon")[0].mode == "ship"
    assert all(r.category == "transition" for r in k.find(category="transition")) and len(k.find(limit=5)) == 5 and not k.find("xylophone")
    rid = got[0].id; k.update(rid, status="rejected"); assert rid not in [r.id for r in k.find("wave", mode="wave", limit=99)]


def test_seed_twice_changes_nothing(k):
    assert seed.plant(k) > 40; n = k.stats()["records"]; assert seed.plant(k) == 0 and k.stats()["records"] == n
    assert k.stats()["status"].get("verified") is None  # nothing here has been checked independently
    assert all(k.sources(r.id) for r in k.find(limit=999))


def test_difficulty_follows_the_measured_levels(k):
    seed.plant(k); m = difficulty.model(k)
    assert min(m["insane"]["mid"], m["extreme"]["mid"]) > 1.5 * m["top"]["mid"] and max(m["insane"]["pressure"]) < max(m["extreme"]["pressure"]) < max(m["top"]["pressure"])
    assert "LiGHtmArE" not in sum((v["levels"] for v in m.values()), [])
    assert difficulty.estimate([6] * 700, 174, m)["tier"] == "top" and difficulty.estimate([60] * 100, 100, m)["tier"] == "below insane demon"
    rows = [l.split() for l in export.render(k).splitlines() if l.startswith("tier")]
    assert [float(r[1]) for r in rows] == sorted(float(r[1]) for r in rows) and all(float(a[4]) >= float(b[4]) for a, b in zip(rows, rows[1:])) and [r[2] for r in rows] == ["0"] * 3 + ["1"] * 3


def gmd(path):
    objs = ["1,13,2,311.58,3,100", "1,36,2,311.58,3,100", "1,203,2,623.16,3,100", "1,47,2,1091.16,3,100", "1,901,2,400,3,0,29,30,10,0.5,30,13,51,4"]
    path.write_text("<k>k2</k><s>Test</s><k>k4</k><s>kA2,0,kA4,0;" + ";".join(objs) + ";</s>")


def test_level(tmp_path):
    gmd(tmp_path / "a.gmd"); m = levels.measure(levels.load(tmp_path / "a.gmd"))
    assert [(t["from"], t["to"], t["orb"], round(t["t"], 3)) for t in m["transitions"]] == [("cube", "ship", "yellow", 1.0), ("ship", "ball", None, 3.0)]
    assert m["moves"][0]["easing"] == "sine in out" and m["moves"][0]["dy"] == 30


def test_audio(tmp_path):
    clip.song(tmp_path / "s.wav"); a = audio.analyse(tmp_path / "s.wav")
    assert abs(a["bpm"] - 120) < 1 and len(a["kicks"]) > 20
    on = [min(abs(o - i * .25) for i in range(70)) for o in a["onsets"]]; assert np.median(on) < .03
    assert any(s["role"] == "drop" and abs(s["t0"] - 8) < .8 for s in a["sections"]), a["sections"]
    assert audio.sync(a, [i * .5 for i in range(2, 30)])["beats"] > .9


def test_silence_is_not_analysed(tmp_path):
    clip.video(tmp_path / "v.mp4", seconds=2)
    with pytest.raises(audio.NoAudio): audio.analyse(tmp_path / "v.mp4")


def test_wave_video(tmp_path):
    clip.song(tmp_path / "s.wav", 8, drop=99); clip.video(tmp_path / "v.mp4", tmp_path / "s.wav")
    v = video.analyse(tmp_path / "v.mp4"); assert v["coverage"] > .97 and v["audio"]
    l = max((p for p in v["parts"] if p["line"]), key=lambda p: p["t1"] - p["t0"])
    turns = [t["t"] for t in l["line"]["turns"]]; true = [i * .5 for i in range(1, 16)]
    found = sum(any(abs(t - q) < .06 for t in turns) for q in true); extra = sum(all(abs(t - q) >= .06 for q in true) for t in turns)
    assert l["line"]["motion"] == "wave" and found >= 13 and extra <= 2, (turns, l["line"])
    assert abs(l["scroll"] - 260 * 480 / 640) < 8
    up = [m for p in v["parts"] for m in p["moving"] if m["direction"] == "vertical"]; assert up and up[0]["period"] and abs(up[0]["period"] - 1) < .25, up


def test_cube_video_is_not_called_a_wave(tmp_path):
    clip.video(tmp_path / "v.mp4", kind="cube", period=0); v = video.analyse(tmp_path / "v.mp4")
    assert v["parts"][0]["line"]["motion"] != "wave" and v["limits"]


def test_long_videos_get_every_frame_near_changes():
    spans = video.plan({"length": 600.}, [{"t": 100.}, {"t": 100.8}, {"t": 300.}]); assert (98.8, 102.0) in [(round(a, 2), round(b, 2)) for a, b in spans] and len(spans) > 20 and sum(b - a for a, b in spans) < 200


def test_study_end_to_end(k, tmp_path):
    clip.song(tmp_path / "s.wav", 8, drop=99); clip.video(tmp_path / "v.mp4", tmp_path / "s.wav")
    ref, fresh, missing = study(k, tmp_path / "v.mp4", tier="extreme demon"); r = k.reference(ref)
    assert fresh > 3 and not missing and r["status"] == "analysed" and [h["step"] for h in r["history"]] == ["added", "video", "audio"]
    assert study(k, tmp_path / "v.mp4", tier="extreme demon")[1] == 0
    s = [x for x in k.find(category="sync", limit=50) if x.name.startswith("Sync of")]; assert s and s[0].data["beats"] > .8 > s[0].data["chance"]
    (tmp_path / "bad.mp4").write_bytes(b"not a video")
    with pytest.raises(ValueError): study(k, tmp_path / "bad.mp4")
    assert k.references()[-1]["status"] == "failed"


def test_command_line(tmp_path, capsys):
    db = ["--db", str(tmp_path / "k.db")]; assert main(db + ["seed"]) == 0 and main(db + ["note", "movement", "Slow doors", "Doors that close over two beats.", "--tag", "moving"]) == 0
    capsys.readouterr(); main(db + ["find", "doors", "--category", "movement", "--json"]); assert json.loads(capsys.readouterr().out)[0]["name"] == "Slow doors"
    assert main(db + ["export", str(tmp_path / "o.txt")]) == 0 and main(db + ["remove", "k-nope"]) == 1
