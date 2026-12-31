// Runs the generator against a small stand-in for GD's physics.
//   g++ -std=c++23 -O2 tests/core_tests.cpp src/core/*.cpp -o core_tests && ./core_tests
#include "../src/core/Builder.hpp"
#include "../src/core/Dressing.hpp"
#include "../src/core/Rhythm.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
using namespace love;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL %s:%d ", #c, __LINE__); std::printf(__VA_ARGS__); std::puts(""); } } while (0)

struct Sim {
    PlayerSample p{0, 0, 105, 0, true};
    std::vector<Put> objs; bool down = false, fresh = false; double speed = 311.58;
    int ringHits = 0, wasted = 0, crashes = 0; std::vector<Point> hits; double robotT = 0; std::set<std::pair<float, float>> used;
    bool near(Put const& o, float hw, float hh) { return std::abs(o.x - p.x) < hw + 15 && std::abs(o.y - p.y) < hh + 15; }
    void press(bool d) {
        down = d; if (!d) { p.dashing = false; robotT = 0; return; }
        double s = p.flipped ? -1 : 1;
        for (auto& o : objs) if (near(o, 18, 18) && !used.contains({o.x, o.y})) {
            if (o.id == 36 || o.id == 141 || o.id == 1333 || o.id == 84 || o.id == 1330 || o.id == 1704) used.insert({o.x, o.y});
            double v = o.id == 36 ? 603 : o.id == 141 ? 430 : o.id == 1333 ? 830 : 0;
            if (v) { p.vy = v * s; p.ground = false; ++ringHits; return; }
            if (o.id == 84) { p.flipped = !p.flipped; p.vy = 250 * s; p.ground = false; ++ringHits; return; }
            if (o.id == 1330) { p.vy = -800 * s; ++ringHits; return; }
            if (o.id == 1704) { p.dashing = true; p.vy = 0; p.ground = false; ++ringHits; return; }
        }
        switch (p.mode) {
            case Mode::Cube: if (p.ground) { p.vy = 603 * s; p.ground = false; } else ++wasted; break;
            case Mode::Robot: if (p.ground) { p.vy = 330 * s; p.ground = false; robotT = .25; } else ++wasted; break;
            case Mode::Ball: if (p.ground) { p.flipped = !p.flipped; p.vy = 180 * s; p.ground = false; } else ++wasted; break;
            case Mode::Ufo: p.vy = 420 * s; p.ground = false; break;
            case Mode::Swing: p.flipped = !p.flipped; p.ground = false; break;
            case Mode::Spider: {
                if (!p.ground) { ++wasted; break; }
                double best = s > 0 ? 1e9 : 90;
                for (auto& o : objs) if (o.id == 1 && std::abs(o.x - p.x) < 29) {
                    double f = o.y - s * 15;
                    if (s > 0 ? f > p.y && f < best : f < p.y && f > best) best = f;
                }
                if (best > 1e8) { ++wasted; break; }
                p.y = best - s * 15; p.flipped = !p.flipped; p.vy = 0; break; }
            default: break;
        }
    }
    void step(double dt) {
        for (auto& o : objs) {
            if (std::abs(o.x - p.x) > 60) continue;
            for (int m = 1; m <= 8; ++m) if (o.id == id::portal(Mode(m)) && near(o, 17, 43)) p.mode = Mode(m);
            if (o.id == 10 && near(o, 12, 37)) p.flipped = false;
            static double sp[] = {251.16, 311.58, 387.42, 468, 576};
            for (int k = 0; k < 5; ++k) if (o.id == id::Speed[k] && near(o, 15, 22)) speed = sp[k];
        }
        double s = p.flipped ? -1 : 1, g = 2794;
        if (p.mode == Mode::Wave) { p.vy = (down ? 1 : -1) * s * speed; }
        else if (p.mode == Mode::Ship) p.vy = std::clamp(p.vy + (down ? 1 : -1) * s * 1100 * dt, -400., 400.);
        else if (p.mode == Mode::Swing) p.vy = std::clamp(p.vy - s * 1300 * dt, -400., 400.);
        else if (p.mode == Mode::Ufo) p.vy = std::max(p.vy - s * 1700 * dt, -400.);
        else if (robotT > 0) robotT -= dt;
        else p.vy = std::clamp(p.vy - s * g * (p.mode == Mode::Ball ? .6 : 1) * dt, -810., 1000.);
        if (p.dashing) p.vy = 0;
        p.x += speed * dt; p.y += p.vy * dt; p.t += dt; p.ground = false;
        double h = p.mode == Mode::Wave ? 5 : 15; bool bad = false;
        for (auto& o : objs) {
            if (o.id == 8 && std::abs(o.x - p.x) < 18 && std::abs(o.y - p.y) < 21) bad = true;
            if (o.id != 1 || std::abs(o.x - p.x) >= 15 + h || std::abs(o.y - p.y) >= 15 + h) continue;
            double up = o.y + 15 + h - p.y, dn = p.y - (o.y - 15 - h);
            bool canDn = isFlying(p.mode) || s < 0, canUp = isFlying(p.mode) || s > 0;
            if (p.mode == Mode::Wave) bad = true;
            else if (canUp && up < 11 && p.vy <= 0) { p.y += up - .001; p.vy = 0; p.ground = true; }
            else if (canDn && dn < 11 && p.vy >= 0) { p.y -= dn - .001; p.vy = 0; p.ground = true; }
            else if (std::abs(o.y - p.y) < 25) bad = true;
        }
        if (bad) { if (getenv("DBG") && (hits.empty() || p.x - hits.back().x > 5)) { printf("  hit t%.3f x%.0f y%.1f vy%.0f mode%d flip%d dash%d:", p.t, p.x, p.y, p.vy, int(p.mode), p.flipped, p.dashing); for (auto& o : objs) if (std::abs(o.x - p.x) < 32 && std::abs(o.y - p.y) < 32) printf(" [%d %.0f,%.0f]", o.id, o.x, o.y); puts(""); } ++crashes; hits.push_back({p.x, p.y}); }
        if (p.y < 90 + 15) { p.y = 105; p.vy = 0; p.ground = !p.flipped; }
        if (isFlying(p.mode) && p.y > 390 - 15) { p.y = 375; p.vy = 0; p.ground = p.flipped; }
        if (p.ground && down && p.mode == Mode::Cube) { p.vy = 603 * s; p.ground = false; }
    }
};

static Analysis song(double bpm) { Analysis a; a.bpm = bpm; a.length = 90; a.energy.assign(400, .6f); return a; }

static void run(char const* name, Mode m, std::vector<Tap> taps, double diff, bool strict = true) {
    Settings cfg; cfg.difficulty = diff; cfg.autoModes = m == Mode::Auto;
    Take t; t.taps = taps; if (m != Mode::Auto) t.modes = {{0, m}}; t.end = taps.back().end() + 1;
    auto line = makeTimeline(t, song(140), 0, cfg);
    LiveBuilder b(line, cfg); Sim s; Step st; double const dt = 1 / 240.;
    while (!b.done(s.p.t)) { b.tick(s.p, st); for (auto& o : st.puts) s.objs.push_back(o); for (bool d : st.input) s.press(d); s.step(dt); }
    size_t downs = std::count_if(b.inputs().begin(), b.inputs().end(), [](auto& i) { return i.down; });
    CHECK(downs == line.taps.size(), "%s: %zu presses for %zu taps", name, downs, line.taps.size());
    if (strict) CHECK(s.wasted == 0, "%s: %d taps did nothing", name, s.wasted);
    int buildHits = s.crashes;
    auto extra = dress(b.path(), b.puts(), cfg);
    size_t removed = 0; double drift = 0; int left = 0;
    for (int pass = 0; pass < 3; ++pass) { // same objects from the start, same inputs
        Sim v; v.objs = b.puts(); v.objs.insert(v.objs.end(), extra.begin(), extra.end());
        size_t i = 0; drift = 0;
        for (auto& w : b.path()) { drift = std::max(drift, double(std::abs(w.y - v.p.y)));
            for (; i < b.inputs().size() && b.inputs()[i].t <= v.p.t + 1e-9; ++i) v.press(b.inputs()[i].down);
            v.step(dt); }
        left = v.crashes; if (!left) break; removed += cull(extra, v.hits);
    }
    CHECK(left == 0, "%s: still %d crash ticks", name, left);
    CHECK(drift < 2, "%s: replay drifts %.1f", name, drift);
    std::printf("%-14s taps %3zu orbs %3d wasted %d buildhits %d | objects %4zu + %4zu, %zu culled, drift %.2f\n", name, line.taps.size(), s.ringHits, s.wasted, buildHits, b.puts().size(), extra.size(), removed, drift);
}

int main() {
    for (double bpm : {90., 128., 140., 174.}) { // tempo detection on a synthetic beat
        int sr = 44100; std::vector<float> a(sr * 40); std::mt19937 r(3); double off = .21;
        for (size_t i = 0; i < a.size(); ++i) a[i] = .02f * (float(r() % 2000) / 1000 - 1);
        for (int k = 0; off + k * 30 / bpm < 39; ++k) { size_t st = size_t((off + k * 30 / bpm) * sr); bool kick = k % 2 == 0;
            for (int i = 0; i < 4000; ++i) a[st + i] += kick ? .8f * std::exp(-i / 1500.f) * std::sin(i * .0085f) : .15f * std::exp(-i / 400.f) * (float(r() % 2000) / 1000 - 1); }
        auto x = analyze(a, sr); double beat = 60 / bpm, e = std::remainder(x.firstBeat - off, beat);
        CHECK(std::abs(x.bpm - bpm) < .2, "wanted %.0f got %.2f", bpm, x.bpm); CHECK(std::abs(e) < .025, "%.0f beat off by %.3f", bpm, e);
        std::printf("bpm %.0f -> %.2f, beat error %.0f ms, %zu onsets\n", bpm, x.bpm, e * 1000, x.onsets.size());
    }
    double const b = 60 / 140.;
    auto every = [&](double step, double dur, int n) { std::vector<Tap> v; for (int i = 0; i < n; ++i) v.push_back({1 + i * step * b, dur}); return v; };
    std::mt19937 r(5); std::vector<Tap> human; double t = 1;
    for (int i = 0; i < 200; ++i) { double d = r() % 6 == 0 ? .6 : .06; human.push_back({t, d}); t += d + .1 + (r() % 60) / 100.; }
    char const* n[] = {"", "cube", "ship", "wave", "ufo", "ball", "robot", "spider", "swing"};
    for (int m = 1; m <= 8; ++m) for (double d : {0., 1.}) { run(n[m], Mode(m), human, d); }
    for (int m : {1, 5, 7}) { run(n[m], Mode(m), every(.25, .04, 100), .5); run(n[m], Mode(m), every(2, .06, 40), .5); }
    run("auto", Mode::Auto, human, .5); run("auto fast", Mode::Auto, every(.5, .05, 150), .8);
    std::puts(fails ? "FAILED" : "ALL PASSED"); return fails != 0;
}
