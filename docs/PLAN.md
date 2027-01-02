# LoveLayouts Intelligence: plan

## What was already there
| Part | Where | State |
|---|---|---|
| Song import, tempo and energy | `src/Project.cpp`, `src/core/Rhythm.cpp` | works; tempo tested on synthetic songs |
| Click recording, gamemode keys | `src/ui/TapScreen.cpp` | works |
| Plan of modes, speeds and twists | `src/core/Plan.cpp` | works; rules, no knowledge |
| Route through GD's own physics | `src/core/Builder.cpp`, `src/Runner.cpp` | works since 0.7.1; three steps: route, platforms, test run |
| Structures and timing gates | `src/core/Dressing.cpp` | works; every gate has a measured click window |
| Automatic playtest and repair | `src/Runner.cpp` | works; bot run, retries, log |
| Moving objects | nowhere | missing |

The generator is kept. The new part sits next to it.

## Shape
```
videos, songs, .gmd levels, notes
        |  study / note / seed
intelligence/  (Python, runs on your computer, not in the game)
   references   levels.py   video.py   audio.py   difficulty.py
        \          |           |          |          /
                 knowledge.db  (SQLite)  -- find, fix, conflicts
        |  export
knowledge.txt / KnowledgeText.hpp      <- the only thing that crosses over
        |
src/core/Knowledge.cpp -> Dressing, Builder, menu
```
The mod never needs Python. It has the last export built in, and reads `config/hearts.lovelayouts/knowledge.txt` instead when that exists.

## How knowledge is trusted
* `claim`: somebody says so. `observation`: worked out from a picture or a song. `measured`: counted from data. `verified`: checked by a person; nothing gets this by itself. `rejected`: kept, but never returned.
* Hearing something again from the same source changes nothing. More sources raise confidence to 90% at most.
* Two records with clearly different numbers for the same thing are listed under `conflicts`.
* Views and likes aren't stored.

## Difficulty
From community counts of click windows (frames of 1/240 s) for 18 real levels, see `intelligence/seed/windows.json`.
* Insane Demons and entry Extremes have about the same typical window (about 14 frames). What differs is how many tight clicks come each second.
* Top Extremes: about 7 frames, with 4 or more tight clicks a second.
* Limits: counts stop at 10 to 20 frames, so typical windows are really a little wider than listed, most of all for easier levels. Two Insane Demons is a small sample. **Nothing measured was found for Hard Demon and below; those are design choices and marked `0` in the export.**

## Stages
1. **Done in 0.8**: database, references, level/audio/video analysis, difficulty model, retrieval, export, generator aims at real tiers, windows vary per click and follow the song's intensity.
   **Added in 0.9**: a page inside the mod (behind a password) that learns from any level the game can read: downloaded, saved, made here, by ID or from a `.gmd`. What it learns steers gamemodes and their order, section length, speeds, orbs, mini parts and gravity. Structures follow what was seen in seven showcase videos: brackets, facing posts, saw pairs, zigzag bands, two shape families per level.
   **Added in 0.10**: waves rebuilt on measurements of 711 real wave parts (route solved from the level files): two walls along the route, level toothed stretches for fast clicks, a quick tap is released in time to keep the wave in its lane. The ship's taps work the same way.
   **Added in 0.10.3**: a gamemode picked with a number key always gets its turn, on the click nearest the key. Portals stand upright again (tilted ones reached the player at different moments in each step). Small landings stand on a base, islands alternate plain, spiked and saws, long dashes run through a passage, speed changes by two steps at most.
   **Added in 0.11**: structures rebuilt on measurements of 11,000 parts of 2,500 real levels. Blocks sit on the grid unless the click needs them elsewhere, platforms stand on legs, arches or posts, islands in flying parts grow out of the floor or ceiling, each phrase has a main width, no ceiling over plain cube parts, little filler, nothing outside the walls of a wave. Flying parts end in a wall with the portal in it, and the tests now fail on any way round.
   **Added in 0.12**: no free camera. Ship, UFO, wave and swing stay inside the game's own 10 blocks, spider 9, ball 8, worked out from the portal's height. Waves use that whole height (shelves for fast clicks, stairs, sweeps), have walls that always fill back to the floor or ceiling, or posts into every turn, and the tests fail on a second path. Measured around wave spam in real levels: 43% blocks, 39% slopes, 18% spikes, 1% saws. Ship, UFO and swing get terrain in eight manners. Gravity turns round before fast clicks or long holds pin the player to the ceiling.
2. **Section plan**: before building, write down per part: role in the song, tier, modes, density, a motif. Repeated music repeats the clicks in another mode. Use Librosa-style sections in the mod too.
3. **Moving objects**: move triggers with sine easing on scenery first, then on gates. A gate may only move if the test run and the early/late checks pass at every phase of the movement, and it needs a visible track.
4. **Pattern library**: per mode, taken from studied levels as shapes with measured windows; chosen by retrieval, never copied whole.
5. **Learning from results**: match %, windows and your verdict on each layout go back in as records.
6. **Dashboard**: started as the page in the mod.
