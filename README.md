# Love Layouts

Geometry Dash 2.2091 / Geode 6.2.0, Windows. Tap a click pattern to a song and get a layout built around it.

## Build
Push this folder to a GitHub repository. The Actions tab builds it, and the `.geode` file is under Artifacts on the finished run.
Put it in `Geometry Dash/geode/mods` and restart the game.

## Use
1. Open a new, empty classic level and press the pink L at the top left of the editor.
2. Pick a song with **Song select**, or **Import file** (imported songs only play on your PC).
3. **Tap it out**: click or hold to the song. Keys: 1 cube, 2 ship, 3 wave, 4 UFO, 5 ball, 6 robot, 7 spider, 8 swing, 0 auto. Backspace redoes the last 2 bars, Enter finishes.
4. Pick a difficulty on the slider. The names come from click windows counted in real levels.
5. **Generate**. The game plays your taps, builds around them, then does a test run and removes anything in the way.

## Intelligence
The **Intelligence** button in the menu (password needed) shows which levels layouts are learned from. Add levels by ID, from your saved levels, or from `.gmd` files. Changes count from the next Generate; nothing has to be exported or restarted. The password check keeps people out of the page, it is not real security.

`intelligence/` is a separate, searchable library of gameplay knowledge that the generator gets its difficulty from. See its README and `docs/PLAN.md`.

## Code
- `src/core`: rhythm detection, planning, building. No game code. Tests: `g++ -std=c++23 -O2 tests/core_tests.cpp src/core/*.cpp -o t && ./t`
- `src/Runner.cpp`: drives the editor playtest
- `src/ui`: menu and tap screen
