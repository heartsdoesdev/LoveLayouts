# LoveLayouts Intelligence
A library of gameplay knowledge that lives in one SQLite file on your computer.

Needs Python 3.10+, [FFmpeg](https://ffmpeg.org) and `pip install -r requirements.txt`.

```
python -m lovelayouts_intel seed                               # measured levels and creators' advice
python -m lovelayouts_intel study run.mp4 --tier "extreme demon"   # also .mp3/.ogg/.wav and .gmd
python -m lovelayouts_intel note movement "Slow doors" "Doors that close over two beats." --tag moving
python -m lovelayouts_intel find "corridor" --mode wave --tier "extreme demon"
python -m lovelayouts_intel conflicts
python -m lovelayouts_intel fix k-1234567890 --status verified --reason "counted it myself"
python -m lovelayouts_intel export knowledge.txt               # put it in GD's geode/config/hearts.lovelayouts
```
Only study videos and songs you're allowed to use. It works on files; it doesn't download anything.

**Video:** clips up to 150 s get every frame looked at; longer ones get every frame around changes, plus samples in between. It measures scrolling, the player's line, direction changes, moving things and sudden visual changes. It can tell straight wave lines from curves and standing; it can't name the other gamemodes, read orbs or see clicks that don't change the player's path. Tested on drawn footage with known answers, **not yet on real recordings**, where effects and decoration will make it less sure.

**Audio:** tempo, beats, onsets, kick and snare hits, energy and sections. If there's no sound it says so and records nothing about sync.

Tests: `python -m pytest tests`
