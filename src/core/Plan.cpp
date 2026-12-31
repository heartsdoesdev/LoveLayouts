#include "Plan.hpp"
#include <algorithm>
#include <cmath>
#include <random>

namespace love {
namespace {
constexpr double kMinGap = 0.05, kMinDur = 0.03;

// Never switch in the middle of a hold: wait for the release.
double clearOfHolds(double t, std::vector<Tap> const& taps) {
    for (auto const& tap : taps)
        if (t > tap.t - 0.03 && t < tap.end() + 0.02) t = tap.end() + 0.02;
    return std::max(0.0, t);
}
}

Timeline makeTimeline(Take const& take, Analysis const& song, double songStart, Settings const& cfg) {
    Timeline out;
    double const beat = 60.0 / std::clamp(song.bpm, 30.0, 400.0);
    double const grid = beat / std::max(1, cfg.snapDiv);
    double const origin = song.firstBeat - songStart;
    auto snap = [&](double t) { return origin + std::round((t - origin) / grid) * grid; };

    out.taps = take.taps;
    std::sort(out.taps.begin(), out.taps.end(), [](Tap const& a, Tap const& b) { return a.t < b.t; });
    if (cfg.snap) for (auto& tap : out.taps) {
        double end = tap.end();
        tap.t = snap(tap.t);
        // Only real holds have a release worth snapping.
        if (tap.dur > grid * 1.5) tap.dur = std::max(grid, snap(end) - tap.t);
    }
    std::vector<Tap> clean;
    for (auto tap : out.taps) {
        if (tap.t < 0.1) continue;
        tap.dur = std::max(kMinDur, tap.dur);
        if (!clean.empty()) {
            if (tap.t - clean.back().t < kMinGap) { // two taps snapped to one line
                clean.back().dur = std::max(clean.back().dur, tap.end() - clean.back().t);
                continue;
            }
            clean.back().dur = std::max(0.02, std::min(clean.back().dur, tap.t - clean.back().t - 0.02));
        }
        clean.push_back(tap);
    }
    out.taps = std::move(clean);
    out.end = take.end;
    if (!out.taps.empty()) out.end = std::max(out.end, out.taps.back().end() + 1.0);

    struct Section { double a, b, rate = 0, held = 0, energy = 0; };
    std::vector<Section> sections;
    double const len = beat * 16;
    double first = std::fmod(origin, beat * 4);
    if (first < 0) first += beat * 4;
    if (first > beat * 2) first -= beat * 4;
    for (double a = first; a < out.end; a += len) {
        Section s{std::max(0.0, a), std::min(a + len, out.end)};
        if (s.b - s.a < beat) continue;
        for (auto const& tap : out.taps) {
            if (tap.t >= s.a && tap.t < s.b) s.rate += 1;
            s.held += std::max(0.0, std::min(tap.end(), s.b) - std::max(tap.t, s.a));
        }
        s.rate /= s.b - s.a;
        s.held /= s.b - s.a;
        int n = 0;
        for (double t = s.a; t < s.b; t += Analysis::kEnergyStep, ++n) {
            size_t i = size_t(std::max(0.0, t + songStart) / Analysis::kEnergyStep);
            s.energy += i < song.energy.size() ? song.energy[i] : 0.5;
        }
        if (n) s.energy /= n;
        sections.push_back(s);
    }

    if (!sections.empty()) {
        auto [lo, hi] = std::minmax_element(sections.begin(), sections.end(), [](Section const& a, Section const& b) { return a.energy < b.energy; });
        double const low = lo->energy, range = hi->energy - low;
        // A song that's the same all the way through has no quiet parts to go easy in.
        for (auto const& s : sections) out.heat.push_back({s.a, range > .12 ? float((s.energy - low) / range) : .5f});
    }

    // Game modes. A number key pins a mode until the next key; 0 hands it back to auto.
    auto manual = take.modes;
    std::stable_sort(manual.begin(), manual.end(), [](ModeMark const& a, ModeMark const& b) { return a.t < b.t; });
    auto pinnedAt = [&](double t) {
        Mode m = Mode::Auto;
        for (auto const& k : manual) if (k.t <= t) m = k.mode;
        return m;
    };
    std::mt19937 rng(cfg.seed);
    // Nobody presses a number key exactly on the beat. The change happens with the click next to it,
    // so the portal and the orb end up in the same place.
    auto nearestTap = [&](double t, double reach) {
        double best = t;
        for (auto const& tap : out.taps) if (std::abs(tap.t - t) < reach) { reach = std::abs(tap.t - t); best = tap.t; }
        return best;
    };
    for (auto& k : manual) if (k.mode != Mode::Auto) k.t = nearestTap(k.t, beat * 1.5);
    std::vector<ModeMark> marks;
    {
        // Gamemodes change where the song does: on whole bars, more often the tighter it gets.
        double const d = std::clamp(cfg.difficulty, 0.0, 1.0);
        double const base = d < 0.3 ? 32 : d < 0.7 ? 16 : d < 0.9 ? 8 : 4;
        Mode last = Mode::Auto;
        for (double a = std::max(0.0, first); a < out.end - beat;) {
            double b = a + beat * base * (rng() % 5 == 0 && base < 32 ? 2 : 1);
            int n = 0;
            double held = 0, longest = 0;
            for (auto const& tap : out.taps) {
                if (tap.t >= a - 0.05 && tap.t < b) { ++n; longest = std::max(longest, tap.dur); }
                held += std::max(0.0, std::min(tap.end(), b) - std::max(tap.t, a));
            }
            held /= b - a;
            double const rate = n / (b - a);
            Mode pick = n || last == Mode::Auto ? Mode::Cube : last; // nothing to click: nothing to change
            if (last == Mode::Ship || last == Mode::Wave) pick = Mode::Cube;
            if (cfg.autoModes && last != Mode::Auto && n) {
                std::vector<Mode> pool;
                if (held > 0.3 || (longest > 0.25 && rng() % 2)) pool = {Mode::Ship, Mode::Wave, Mode::Ship, Mode::Wave, Mode::Cube};
                else if (last != Mode::Cube && rng() % 100 < 45) pool = {Mode::Cube}; // cube links the rest together
                else {
                    pool = {Mode::Ufo, Mode::Ufo, Mode::Ufo, Mode::Ball, Mode::Ball, Mode::Robot, Mode::Swing, Mode::Spider};
                    if (rate > 3) { pool.push_back(Mode::Wave); pool.push_back(Mode::Spider); }
                }
                pick = pool[rng() % pool.size()];
                if (pick == last) pick = pool[rng() % pool.size()];
            }
            last = pick;
            // Land the portal on a click where there is one, so the orb sits inside it.
            double at = a;
            // Never out of a wave though: coming out on a click sends everyone somewhere different.
            bool const fromWave = !marks.empty() && marks.back().mode == Mode::Wave;
            if (!fromWave) at = nearestTap(a, beat * 1.1);
            marks.push_back({at, pick});
            a = b;
        }
    }
    std::vector<ModeMark> merged;
    for (auto const& m : marks) if (pinnedAt(m.t) == Mode::Auto) merged.push_back(m);
    for (auto const& k : manual) {
        Mode m = k.mode;
        if (m == Mode::Auto) for (auto const& a : marks) if (a.t <= k.t) m = a.mode;
        merged.push_back({k.t, m == Mode::Auto ? Mode::Cube : m});
    }
    std::stable_sort(merged.begin(), merged.end(), [](ModeMark const& a, ModeMark const& b) { return a.t < b.t; });
    Mode current = Mode::Cube; // levels start as a cube
    for (auto const& m : merged) {
        bool const onTap = std::any_of(out.taps.begin(), out.taps.end(), [&](Tap const& tap) { return std::abs(tap.t - m.t) < 1e-6; });
        double t = onTap ? m.t : clearOfHolds(m.t, out.taps);
        while (!out.modes.empty() && out.modes.back().t >= t - 0.05) { // replaced before it took effect
            out.modes.pop_back();
            current = out.modes.empty() ? Mode::Cube : out.modes.back().mode;
        }
        if (m.mode == current) continue;
        out.modes.push_back({t, m.mode});
        current = m.mode;
    }

    out.beat = beat;
    out.origin = origin;
    // Mix it up inside sections: upside-down runs and mini runs, two bars at a time.
    auto modeAt = [&](double t) { Mode m = Mode::Cube; for (auto const& k : out.modes) if (k.t <= t) m = k.mode; return m; };
    for (double a = first + beat * 8; a + beat * 8 < out.end; a += beat * 8) {
        double from = clearOfHolds(a, out.taps), to = clearOfHolds(a + beat * 8 - 0.3, out.taps);
        bool sameMode = std::none_of(out.modes.begin(), out.modes.end(), [&](ModeMark const& m) { return m.t > a - 0.3 && m.t < to + 0.2; });
        if (a < beat || !sameMode || to - from < beat * 3) continue;
        Mode m = modeAt(a);
        unsigned roll = rng() % 100;
        if ((m == Mode::Cube || m == Mode::Robot) && roll < 34) {
            out.twists.push_back({from, Twist::FlipUp});
            out.twists.push_back({to, Twist::FlipDown});
        } else if (roll > 74 && m != Mode::Wave) { // a mini wave is steeper than slopes go

            out.twists.push_back({from, Twist::Mini});
            out.twists.push_back({to, Twist::Big});
        }
    }

    // Shorter sections get their size change for the whole section instead.
    for (size_t i = 0; i < out.modes.size(); ++i) {
        double from = out.modes[i].t + 0.05, to = (i + 1 < out.modes.size() ? out.modes[i + 1].t : out.end) - 0.22;
        if (to - from < 0.5 || to - from > beat * 8 || out.modes[i].mode == Mode::Wave || rng() % 100 >= 12) continue;
        if (std::any_of(out.twists.begin(), out.twists.end(), [&](Twist const& w) { return w.t > from - beat * 8 && w.t < to + beat * 8 && w.kind >= Twist::Mini; })) continue;
        out.twists.push_back({from, Twist::Mini});
        out.twists.push_back({to, Twist::Big});
    }
    std::stable_sort(out.twists.begin(), out.twists.end(), [](Twist const& a, Twist const& b) { return a.t < b.t; });

    int speed = 1;
    if (!cfg.autoSpeed) {
        if (cfg.fixedSpeed != 1) out.speeds.push_back({0, cfg.fixedSpeed});
    } else for (auto const& s : sections) {
        double score = 0.55 * s.energy + 0.45 * std::min(1.0, s.rate / 6) + (song.bpm > 150 ? 0.08 : 0);
        int want = score < 0.15 ? 0 : score < 0.5 ? 1 : score < 0.68 ? 2 : score < 0.85 ? 3 : 4;
        if (want == speed) continue;
        // Only when the song really moves: small wobbles in loudness are no reason to change speed.
        double const edge[] = {0, 0.15, 0.5, 0.68, 0.85, 9};
        if (std::abs(want - speed) == 1 && std::abs(score - edge[std::max(want, speed)]) < 0.04) continue;
        out.speeds.push_back({clearOfHolds(s.a - 0.08, out.taps), want});
        speed = want;
    }
    return out;
}

Take autoTake(Analysis const& song, double songStart, double seconds, Settings const& cfg) {
    Take out;
    double const beat = 60.0 / std::clamp(song.bpm, 30.0, 400.0);
    std::mt19937 rng(cfg.seed * 7919u + 17u);
    double const gap = beat * (cfg.difficulty > 0.7 ? 0.45 : cfg.difficulty > 0.3 ? 0.9 : 1.4);
    double last = 0.3;
    out.end = std::min(seconds, std::max(0.0, song.length - songStart));
    for (double on : song.onsets) {
        double t = on - songStart;
        if (t >= out.end) break;
        if (t - last < gap) continue;
        double dur = rng() % 7 == 0 ? beat * 1.5 : 0.07;
        if (t + dur > out.end) dur = 0.07;
        out.taps.push_back({t, dur});
        last = t + (dur > 0.1 ? dur : 0);
    }
    return out;
}
}
