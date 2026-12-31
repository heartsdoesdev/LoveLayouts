"""Draws gameplay-like test footage where every answer is known."""
import subprocess, wave
import numpy as np, cv2


def song(path, seconds=16., bpm=120., drop=8., rate=22050):
    y = np.zeros(int(seconds * rate)); r = np.random.default_rng(1); beat = 60 / bpm
    for k in range(int(seconds / beat)):
        t = k * beat; i = int(t * rate); loud = .9 if t >= drop else .22; n = np.arange(2600)
        kick = np.sin(2 * np.pi * 60 * n / rate) * np.exp(-n / 700); y[i:i + 2600] += loud * kick[:len(y[i:i + 2600])]
        j = int((t + beat / 2) * rate); s = r.normal(size=1200) * np.exp(-np.arange(1200) / 250); y[j:j + 1200] += .35 * loud * s[:len(y[j:j + 1200])]
    if drop < seconds:
        i = int(drop * rate); n = np.arange(len(y) - i); y[i:] += .25 * np.sign(np.sin(2 * np.pi * 220 * n / rate))
    y = np.clip(y, -1, 1)
    with wave.open(str(path), "wb") as w: w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes((y * 32000).astype("<i2").tobytes())


def video(path, sound=None, kind="wave", seconds=8., fps=60, step=.5, period=1., speed=260.):
    W, H = 640, 360; r = np.random.default_rng(2); long = int(speed * seconds) + W + 50
    world = np.full((H, long, 3), 40, np.uint8)
    for _ in range(long // 16):
        x, y, w = r.integers(0, long), r.integers(0, H), r.integers(8, 34); cv2.rectangle(world, (int(x), int(y)), (int(x + w), int(y + w)), tuple(int(c) for c in r.integers(70, 200, 3)), 2)
    icon = r.integers(0, 255, (26, 26, 3), dtype=np.uint8); icon = cv2.resize(cv2.resize(icon, (6, 6)), (26, 26), interpolation=cv2.INTER_NEAREST)
    block = cv2.resize(r.integers(60, 255, (8, 8, 3), dtype=np.uint8), (50, 50), interpolation=cv2.INTER_NEAREST)
    cmd = ["ffmpeg", "-y", "-v", "error", "-f", "rawvideo", "-pix_fmt", "bgr24", "-s", f"{W}x{H}", "-r", str(fps), "-i", "-"] + (["-i", str(sound), "-shortest"] if sound else []) + ["-c:v", "libx264", "-crf", "16", "-pix_fmt", "yuv420p", str(path)]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    for i in range(int(seconds * fps)):
        t = i / fps; f = world[:, int(t * speed):int(t * speed) + W].copy()
        if kind == "wave": u = (t / step) % 2; y = 180 + 150 * step * (u if u < 1 else 2 - u) - 75 * step
        elif kind == "cube": u = (t % step) / step; y = 230 - 90 * 4 * u * (1 - u)
        by = int(90 + 45 * np.sin(2 * np.pi * t / (period or 1))); bx = 620 - int((t * speed) % 700)
        if period and 0 < bx < W - 50: f[by:by + 50, bx:bx + 50] = block
        y = int(y); f[y - 13:y + 13, 187:213] = icon
        p.stdin.write(f.tobytes())
    p.stdin.close(); assert p.wait() == 0
