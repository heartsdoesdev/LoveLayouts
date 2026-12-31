"""Local audio analysis with Librosa. Raises if there is no audio: it never guesses at something it couldn't hear."""
from __future__ import annotations
import subprocess, tempfile
from pathlib import Path
import numpy as np
from .db import Record

RATE, HOP = 22050, 256


class NoAudio(Exception): pass


def _decode(path):
    import librosa
    with tempfile.TemporaryDirectory() as d:
        wav = Path(d) / "a.wav"
        run = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", str(path), "-vn", "-ac", "1", "-ar", str(RATE), str(wav)], capture_output=True, text=True)
        if run.returncode or not wav.exists() or wav.stat().st_size < 1000: raise NoAudio((run.stderr.strip().splitlines() or ["no audio track"])[-1])
        y, _ = librosa.load(wav, sr=RATE)
    if len(y) < RATE or float(np.abs(y).max()) < 1e-4: raise NoAudio("the audio track is silent or shorter than a second")
    return y


def analyse(path):
    import librosa
    y = _decode(path)
    S = np.abs(librosa.stft(y, hop_length=HOP))
    freq = librosa.fft_frequencies(sr=RATE)
    time = librosa.frames_to_time(np.arange(S.shape[1]), sr=RATE, hop_length=HOP)
    env = librosa.onset.onset_strength(S=librosa.amplitude_to_db(S, ref=np.max), sr=RATE, hop_length=HOP)
    tempo, beats = librosa.beat.beat_track(onset_envelope=env, sr=RATE, hop_length=HOP)
    beat_t = librosa.frames_to_time(beats, sr=RATE, hop_length=HOP)
    # The tracker's own number is coarse. A line through all the beats it found gives a finer one.
    bpm = float(np.atleast_1d(tempo)[0]); steady = False
    if len(beat_t) >= 8:
        n = np.round((beat_t - beat_t[0]) / np.median(np.diff(beat_t)))
        gap, start = np.polyfit(n, beat_t, 1)
        off = np.abs(beat_t - (start + gap * n)); good = off <= max(.03, 3 * np.median(off))  # a stray beat at either end is common
        if good.sum() >= 6: gap, start = np.polyfit(n[good], beat_t[good], 1)
        steady = bool(good.mean() > .8 and np.abs(beat_t - (start + gap * n))[good].max() < .07)
        bpm = 60 / float(gap)
        if steady:  # one tempo throughout: use a full grid, on the kick rather than halfway between
            low = S[(freq >= 30) & (freq < 120)].sum(0); low = np.maximum(0, np.diff(low, prepend=low[:1]))
            heard = lambda shift: float(sum(low[(time > t - .04) & (time < t + .04)].max(initial=0) for t in np.arange(start + shift, time[-1], gap) if t > 0))
            if heard(gap / 2) > 1.3 * heard(0): start += gap / 2
            beat_t = np.arange(start % gap if start % gap < gap - .03 else start % gap - gap, time[-1], gap); beat_t = beat_t[beat_t >= -.03]
            beats = np.clip(librosa.time_to_frames(beat_t, sr=RATE, hop_length=HOP), 0, S.shape[1] - 1)
    onsets = librosa.onset.onset_detect(onset_envelope=env, sr=RATE, hop_length=HOP, units="time")

    def hits(lo, hi, gap):
        band = S[(freq >= lo) & (freq < hi)].sum(0)
        rise = np.maximum(0, np.diff(band, prepend=band[:1]))
        if rise.max() <= 0: return []
        rise /= rise.max()
        near = max(1, int(gap * RATE / HOP))
        peaks = librosa.util.peak_pick(rise, pre_max=near, post_max=near, pre_avg=near * 3, post_avg=near * 3, delta=.12, wait=near)
        return [round(float(time[p]), 3) for p in peaks]

    rms = librosa.feature.rms(S=S, hop_length=HOP)[0]
    step = .25
    n = int(time[-1] / step) + 1
    energy = np.array([rms[(time >= i * step) & (time < (i + 1) * step)].mean() if ((time >= i * step) & (time < (i + 1) * step)).any() else 0 for i in range(n)])
    energy /= max(1e-9, np.percentile(energy, 98)); energy = np.clip(energy, 0, 1)
    centroid = librosa.feature.spectral_centroid(S=S, sr=RATE)[0]

    # Sections: where the sound itself changes, by beat, on timbre, harmony and loudness together.
    length = float(len(y) / RATE)
    bounds = [0.]
    if len(beats) > 8:
        feat = np.vstack([librosa.util.normalize(librosa.feature.mfcc(S=librosa.power_to_db(librosa.feature.melspectrogram(S=S ** 2, sr=RATE)), n_mfcc=13), axis=1),
            librosa.feature.chroma_stft(S=S ** 2, sr=RATE), 2 * rms[None] / max(1e-9, rms.max())])
        sync = librosa.util.sync(feat, beats)
        k = int(np.clip(round(length / 16), 2, 14))
        cuts = librosa.segment.agglomerative(sync, k)
        edges = np.concatenate([[0], beat_t])
        bounds += [float(edges[min(c, len(edges) - 1)]) for c in cuts if c > 0]
    bounds = sorted(set(round(b, 3) for b in bounds)) + [length]
    level = lambda a, b: float(energy[int(a / step):max(int(a / step) + 1, int(b / step))].mean())
    sections = [{"t0": a, "t1": b, "energy": round(level(a, b), 3), "brightness": round(float(centroid[(time >= a) & (time < b)].mean()), 0)} for a, b in zip(bounds, bounds[1:]) if b - a > .5]
    for s, before in zip(sections, [None] + sections):
        lift = s["energy"] - (before["energy"] if before else s["energy"])
        inside = energy[int(s["t0"] / step):int(s["t1"] / step)]
        rising = len(inside) > 8 and np.polyfit(np.arange(len(inside)), inside, 1)[0] * len(inside) > .25
        s["role"] = "drop" if lift > .22 and s["energy"] > .55 else "build-up" if rising else "breakdown" if lift < -.22 else "quiet" if s["energy"] < .35 else "main"
    return {"length": length, "bpm": round(bpm, 2), "steady": steady, "beats": [round(float(b), 3) for b in beat_t], "onsets": [round(float(o), 3) for o in onsets],
        "kicks": hits(30, 120, .12), "snares": hits(1500, 5000, .15), "energy_step": step, "energy": [round(float(e), 3) for e in energy], "sections": sections}


def sync(a, inputs, window=.05):
    """How many of the inputs land on something in the music. Chance is what the same number of random clicks would score."""
    if not inputs: return None
    sounds = sorted(a["onsets"] + a["kicks"] + a["snares"])
    share = lambda marks: round(float(np.mean([min((abs(i - m) for m in marks), default=9) <= window for i in inputs])), 3)
    out = {**{k: share(a[k]) for k in ("beats", "onsets", "kicks", "snares")}, "sounds": share(sounds)}
    covered, last = 0., 0.
    for o in sounds: covered += max(0., o + window - max(last, o - window)); last = max(last, o + window)
    out["chance"] = round(min(1, covered / a["length"]), 3); out["inputs"] = len(inputs)
    return out


def records(a, ref, name="this song"):
    out = [Record("sync", f"Tempo of {name}", f"{a['bpm']:.1f} BPM, {len(a['beats'])} beats and {len(a['onsets']) / a['length']:.1f} onsets a second.", ref=ref,
        data={"bpm": a["bpm"], "onsets_per_second": round(len(a["onsets"]) / a["length"], 2)}, confidence=.6, status="measured", tags=["tempo", "music"])]
    for i, s in enumerate(a["sections"], 1):
        out.append(Record("structure", f"Part {i} of {name}: {s['role']}", f"A {s['role']} from {s['t0']:.1f} to {s['t1']:.1f} s at {s['energy']:.0%} of the song's loudest level.", ref=ref,
            t0=s["t0"], t1=s["t1"], data=s, confidence=.45, status="observation", tags=["music", s["role"]]))
    return out
