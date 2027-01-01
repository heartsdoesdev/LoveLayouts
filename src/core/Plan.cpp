#include "Plan.hpp"
#include "Library.hpp"
#include <algorithm>
#include <array>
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
    // Close enough to still be the moment that was meant, and never two of them on the same click.
    // Pressed during a hold, it goes to whichever end of the hold is nearer.
    for (size_t i = 0; i < manual.size(); ++i) {
        auto& k = manual[i];
        double const before = i ? manual[i - 1].t + .3 : 0, after = i + 1 < manual.size() ? (k.t + manual[i + 1].t) / 2 : 1e9;
        double best = k.t, reach = std::min(.5, beat * 1.5);
        bool inside = false;
        for (auto const& tap : out.taps) if (k.t > tap.t - .03 && k.t < tap.end() + .02) { inside = true; reach = 1e9; }
        for (auto const& tap : out.taps) for (double at : {tap.t, tap.end() + .02}) {
            if (at != tap.t && !(k.t > tap.t - .03 && k.t < tap.end() + .02)) continue; // a release only counts for its own hold
            if (at < before || (at > after && !inside) || std::abs(at - k.t) >= reach) continue;
            reach = std::abs(at - k.t);
            best = at;
        }
        k.t = std::max(best, before);
    }
    // What real levels around this difficulty do. Your clicks still decide what is possible at all.
    Style const learned = library().style(cfg.difficulty);
    auto lean = [&](double own, double theirs) { return own + (theirs - own) * learned.trust; };
    std::vector<ModeMark> marks;
    {
        // Gamemodes change where the song does: on whole bars, more often the tighter it gets.
        double const d = std::clamp(cfg.difficulty, 0.0, 1.0);
        double base = d < 0.3 ? 32 : d < 0.7 ? 16 : d < 0.9 ? 8 : 4;
        if (learned.trust > 0) // still whole bars, or it stops following the song
            base = std::clamp(std::exp2(std::round(lean(std::log2(base), std::log2(std::max(.5, learned.sectionSeconds / beat))))), d < 0.7 ? 8. : 4., 32.);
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
                    if (rate > 1.5) pool.push_back(Mode::Wave); // real waves turn about three times a second
                    if (rate > 3) { pool.push_back(Mode::Wave); pool.push_back(Mode::Spider); }
                }
                if (learned.trust > 0) {
                    std::array<double, kModes> chance{};
                    for (Mode m : pool) chance[size_t(m)] += (1 - learned.trust) / double(pool.size());
                    for (size_t m = 1; m < kModes; ++m) {
                        // Without holds there's nothing to steer a ship with, and a wave needs holds or a steady pattern.
                        if (Mode(m) == Mode::Ship && held < 0.12 && longest < 0.2) continue;
                        if (Mode(m) == Mode::Wave && held < 0.12 && longest < 0.2 && rate < 1.5) continue;
                        double const next = learned.after[size_t(last)][m], anywhere = learned.modes[m];
                        chance[m] += learned.trust * (next * .75 + anywhere * .25);
                    }
                    chance[size_t(last)] = 0;
                    double sum = 0;
                    for (double c : chance) sum += c;
                    double roll = double(rng() % 10000) / 10000 * sum;
                    pick = Mode::Cube;
                    for (size_t m = 1; m < kModes; ++m) if (chance[m] > 0) { pick = Mode(m); if ((roll -= chance[m]) < 0) break; }
                } else {
                    pick = pool[rng() % pool.size()];
                    if (pick == last) pick = pool[rng() % pool.size()];
                }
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
        auto const isChosen = [&](ModeMark const& x) { return std::any_of(manual.begin(), manual.end(), [&](ModeMark const& k) { return k.mode == x.mode && k.mode != Mode::Auto && std::abs(k.t - x.t) < .7; }); };
        // One that was asked for always gets its turn, however short.
        if (!out.modes.empty() && out.modes.back().t >= t - 0.25 && isChosen(out.modes.back())) t = out.modes.back().t + .3;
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
    // A flipped stretch takes two gravity portals.
    unsigned const flips = unsigned(std::clamp(lean(34, learned.gravityPerSecond * beat * 8 / 2 * 100), 5., 70.));
    unsigned const minis = unsigned(std::clamp(lean(25, learned.mini * 100), 0., 60.));
    for (double a = first + beat * 8; a + beat * 8 < out.end; a += beat * 8) {
        double from = clearOfHolds(a, out.taps), to = clearOfHolds(a + beat * 8 - 0.3, out.taps);
        bool sameMode = std::none_of(out.modes.begin(), out.modes.end(), [&](ModeMark const& m) { return m.t > a - 0.3 && m.t < to + 0.2; });
        if (a < beat || !sameMode || to - from < beat * 3) continue;
        Mode m = modeAt(a);
        unsigned roll = rng() % 100;
        if ((m == Mode::Cube || m == Mode::Robot) && roll < flips) {
            out.twists.push_back({from, Twist::FlipUp});
            out.twists.push_back({to, Twist::FlipDown});
        } else if (roll >= 100 - std::min(minis, 100 - flips) && m != Mode::Wave) { // a mini wave is steeper than slopes go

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

    // Real levels say how much of a level goes at each speed; the song says which parts those are.
    std::vector<double> ranks;
    for (auto const& s : sections) ranks.push_back(0.55 * s.energy + 0.45 * std::min(1.0, s.rate / 6));
    std::sort(ranks.begin(), ranks.end());
    int speed = 1;
    if (!cfg.autoSpeed) {
        if (cfg.fixedSpeed != 1) out.speeds.push_back({0, cfg.fixedSpeed});
    } else for (auto const& s : sections) {
        double score = 0.55 * s.energy + 0.45 * std::min(1.0, s.rate / 6) + (song.bpm > 150 ? 0.08 : 0);
        int want = score < 0.15 ? 0 : score < 0.5 ? 1 : score < 0.68 ? 2 : score < 0.85 ? 3 : 4;
        if (learned.trust > 0) {
            double const mine = 0.55 * s.energy + 0.45 * std::min(1.0, s.rate / 6);
            double const below = double(std::lower_bound(ranks.begin(), ranks.end(), mine - 1e-9) - ranks.begin()), same = double(std::upper_bound(ranks.begin(), ranks.end(), mine + 1e-9) - ranks.begin()) - below;
            double rank = (below + same / 2) / double(ranks.size());
            int theirs = 0;
            for (; theirs < 4 && (rank -= learned.speeds[size_t(theirs)]) > 0; ++theirs) {}
            int const mix = std::clamp(int(std::lround(lean(want, theirs))), std::max(0, speed - 2), std::min(4, speed + 2));
            if (mix != want) { want = mix; if (want != speed) { out.speeds.push_back({clearOfHolds(s.a - 0.08, out.taps), want}); speed = want; } continue; }
        }
        want = std::clamp(want, speed - 2, speed + 2); // from the slowest straight to the fastest is a shock, not a drop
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
