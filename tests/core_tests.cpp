// Runs the generator against a small stand-in for GD's physics.
//   g++ -std=c++23 -O2 tests/core_tests.cpp src/core/*.cpp -o core_tests && ./core_tests
#include "../src/core/Builder.hpp"
#include "../src/core/Dressing.hpp"
#include "../src/core/Rhythm.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <random>
using namespace love;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL %s:%d ", #c, __LINE__); std::printf(__VA_ARGS__); std::puts(""); } } while (0)

struct Sim {
    PlayerSample p; std::map<int, std::vector<Put>> objs; std::set<std::pair<float, float>> used;
    bool down = false; double speed = 311.58, robotT = 0, firstHit = -1, dash = 0; bool lifted = false;
    int ringHits = 0, wasted = 0, crashes = 0; std::vector<Point> hits;
    Sim() { p.y = 105; p.ground = true; }
    void add(Put o) {
        if (o.snap) { // stands in for the game's offsetForKey
            float dy = o.id == 35 || o.id == 140 || o.id == 1332 ? -13 : o.id == 39 ? -8 : o.id == 1715 ? -7 : 0;
            o.y += o.rot == 180 ? -dy : dy;
        }
        objs[int(std::floor(o.x / 30))].push_back(o);
    }
    template <class F> void around(F f) { int c = int(std::floor(p.x / 30)); for (int k = c - 2; k <= c + 2; ++k) if (auto it = objs.find(k); it != objs.end()) for (auto& o : it->second) f(o); }
    bool touch(Put const& o, float hw, float hh) { return std::abs(o.x - p.x) < hw + p.half && std::abs(o.y - p.y) < hh + p.half; }
    double sg() { return p.flipped ? -1 : 1; }
    void press(bool d) {
        down = d; if (!d) { p.dashing = false; robotT = 0; return; }
        double s = sg(); bool done = false;
        around([&](Put& o) {
            if (done || !touch(o, 18, 18) || used.contains({o.x, o.y})) return;
            double v = o.id == 36 ? 603 : o.id == 141 ? 430 : o.id == 1333 ? 830 : 0;
            if (v) p.vy = v * s;
            else if (o.id == 84) { p.flipped = !p.flipped; p.vy = 250 * s; }
            else if (o.id == 1022) { p.flipped = !p.flipped; p.vy = -603 * s; }
            else if (o.id == 1330) p.vy = -800 * s;
            else if (o.id == 1704) { p.dashing = true; dash = -std::tan(o.rot * 3.14159 / 180) * speed; p.vy = dash; }
            else return;
            used.insert({o.x, o.y}); p.ground = false; ++ringHits; done = true;
        });
        if (done) return;
        switch (p.mode) {
            case Mode::Cube: if (p.ground) { p.vy = 603 * s; p.ground = false; } else ++wasted; break;
            case Mode::Robot: if (p.ground) { p.vy = 330 * s; p.ground = false; robotT = .25; } else ++wasted; break;
            case Mode::Ball: if (p.ground) { p.flipped = !p.flipped; p.vy = 180 * s; p.ground = false; } else ++wasted; break;
            case Mode::Ufo: p.vy = 420 * s; p.ground = false; break;
            case Mode::Swing: p.flipped = !p.flipped; p.ground = false; break;
            case Mode::Spider: {
                if (!p.ground) { ++wasted; break; }
                double best = s > 0 ? 1e9 : 90;
                around([&](Put& o) { if (o.id != 1 || std::abs(o.x - p.x) >= 15 + p.half) return;
                    double f = o.y - s * 15;
                    if (s > 0 ? f > p.y && f < best : f < p.y && f > best) best = f; });
                if (best > 1e8) { ++wasted; break; }
                p.y = best - s * p.half; p.flipped = !p.flipped; p.vy = 0; break; }
            default: break;
        }
    }
    void step(double dt) {
        around([&](Put& o) {
            for (int m = 1; m <= 8; ++m) if (o.id == id::portal(Mode(m)) && touch(o, 17, 43)) p.mode = Mode(m);
            if (o.id == 10 && touch(o, 12, 37)) p.flipped = false;
            if (o.id == 11 && touch(o, 12, 37)) p.flipped = true;
            if (o.id == 101 && touch(o, 15, 45)) p.half = 9;
            if (o.id == 99 && touch(o, 15, 45)) p.half = 15;
            static double sp[] = {251.16, 311.58, 387.42, 468, 576};
            for (int k = 0; k < 5; ++k) if (o.id == id::Speed[k] && touch(o, 15, 22)) speed = sp[k];
            double pad = (isFlying(p.mode) ? .5 : 1.) * (o.id == 35 ? 864 : o.id == 140 ? 560 : o.id == 1332 ? 1050 : 0);
            if (pad && touch(o, 12, 3) && used.insert({o.x, o.y}).second) { p.vy = pad * sg(); p.ground = false; }
        });
        double s = sg(), g = 2794;
        if (p.mode == Mode::Wave) p.vy = (down ? 1 : -1) * s * speed * (p.half < 15 ? 2 : 1);
        else if (p.mode == Mode::Ship) p.vy = std::clamp(p.vy + (down ? 1 : -1) * s * 1100 * dt, -400., 400.);
        else if (p.mode == Mode::Swing) p.vy = std::clamp(p.vy - s * 1300 * dt, -400., 400.);
        else if (p.mode == Mode::Ufo) p.vy = std::clamp(p.vy - s * 1700 * dt, -420., 420.);
        else if (robotT > 0) robotT -= dt;
        else p.vy = std::clamp(p.vy - s * g * (p.mode == Mode::Ball ? .6 : 1) * dt, -1100., 1100.);
        if (p.dashing) p.vy = dash;
        p.x += speed * dt; p.y += p.vy * dt; p.t += dt; p.ground = false;
        float const keep = p.half; if (p.mode == Mode::Wave) p.half = keep / 3; double h = p.half; bool bad = false;
        around([&](Put& o) {
            if ((o.id == 8 && touch(o, 3, 6)) || (o.id == 39 && touch(o, 3, 3)) || (o.id == 1715 && touch(o, 5, 5))) bad = true;
            for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k] && std::hypot(std::max(0., std::abs(o.x - p.x) - h), std::max(0., std::abs(o.y - p.y) - h)) < id::SawRadius[k] * o.scale) bad = true;
            float hh = o.id == 1903 ? 7 : 15;
            if (o.id == 1743 || o.id == 1744) { // sloped edge, solid on one side
                float w = o.id == 1743 ? 15 : 30; bool roof = o.rot == 180;
                if (std::abs(o.x - p.x) < w + h && std::abs(o.y - p.y) < 15 + h) for (double at : {std::clamp(p.x - h, double(o.x - w), double(o.x + w)), std::clamp(p.x + h, double(o.x - w), double(o.x + w))}) {
                    double edge = o.y + (at - o.x) / w * 15 * (o.flipX ? -1 : 1);
                    if (roof ? p.y + h > edge : p.y - h < edge) bad = true;
                }
            }
            if ((o.id != 1 && o.id != 1903) || !touch(o, 15, hh)) return;
            double up = o.y + hh + h - p.y, dn = p.y - (o.y - hh - h);
            bool canDn = isFlying(p.mode) || s < 0, canUp = isFlying(p.mode) || s > 0;
            if (p.mode == Mode::Wave) bad = true;
            else if (canUp && up < 11 && p.vy <= 0) { p.y += up - .001; p.vy = 0; p.ground = true; }
            else if (canDn && dn < 11 && p.vy >= 0) { p.y -= dn - .001; p.vy = 0; p.ground = true; }
            else if (std::abs(o.y - p.y) < hh + h - 5) bad = true;
        });
        p.half = keep;
        lifted |= p.y > 260; // from here on, the bottom of the map is out of bounds
        if (bad || p.y > 1500 || (lifted && p.y < 90 + keep + 1)) { if (firstHit < 0) firstHit = p.t; ++crashes; hits.push_back({p.x, p.y}); }
        if (p.y < 90 + keep) { p.y = 90 + keep; p.vy = 0; p.ground = !p.flipped; }
        if (p.ground && down && p.mode == Mode::Cube) { p.vy = 603 * s; p.ground = false; }
    }
};

static Analysis song(double bpm) { Analysis a; a.bpm = bpm; a.length = 90; a.energy.assign(400, .6f); return a; }

static int worstSecret = 0;
// Longest stretch you could travel without going near the intended path.
static int secretWay(std::vector<PlayerSample> const& path, std::vector<Put> const& live, std::vector<Put> const& extra) {
    std::set<std::pair<int, int>> solid, lane, seen; std::map<int, std::pair<float, float>> span;
    auto cell = [](float v) { return int(std::floor(v / 30)); };
    for (auto* l : {&live, &extra}) for (auto& o : *l) if (o.id == 1 || o.id == 1903 || o.id == 1743 || o.id == 1744 || o.id == 8 || o.id == 39 || o.id == 1715 || o.id == 1705 || o.id == 1706 || o.id == 1707) solid.insert({cell(o.x), cell(o.y)});
    // You can only wander off where you can fly.
    std::set<int> flying; for (auto& p : path) if (isFlying(p.mode)) flying.insert(cell(p.x));
    for (auto& p : path) { auto [it, fresh] = span.insert({cell(p.x), {p.y, p.y}}); it->second = {std::min(it->second.first, p.y), std::max(it->second.second, p.y)}; }
    for (auto& [c, s] : span) for (int d = -1; d <= 1; ++d) for (int r = cell(s.first - 75); r <= cell(s.second + 75); ++r) lane.insert({c + d, r});
    int worst = 0, a = span.begin()->first + 25, b = span.rbegin()->first - 3;
    for (auto start : lane) for (int up : {-1, 1}) {
        std::pair<int, int> s{start.first, start.second + up};
        if (s.first < a || s.first > b || lane.contains(s) || solid.contains(s) || seen.contains(s) || s.second < 3) continue;
        std::vector<std::pair<int, int>> todo{s}; seen.insert(s); std::set<int> cols;
        while (!todo.empty()) { auto [c, r] = todo.back(); todo.pop_back(); if (flying.contains(c)) cols.insert(c);
            for (auto [dc, dr] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) { std::pair<int, int> n{c + dc, r + dr};
                if (n.first < a || n.first > b || n.second < 3 || n.second > 60 || lane.contains(n) || solid.contains(n) || !seen.insert(n).second) continue; todo.push_back(n); } }
        worst = std::max(worst, int(cols.size()));
    }
    return worst;
}
static int retries = 0, snags = 0;
static void run(char const* name, Mode m, std::vector<Tap> taps, double diff, bool strict = true, uint32_t seed = 1, int attempt = 0, Rerolls rerolls = {}) {
    Settings cfg; cfg.seed = seed; cfg.difficulty = diff; cfg.autoModes = m == Mode::Auto;
    Take t; t.taps = taps; if (m != Mode::Auto) t.modes = {{0, m}}; t.end = taps.back().end() + 1;
    auto line = makeTimeline(t, song(140), 0, cfg);
    LiveBuilder b(line, cfg, rerolls); Sim s; Step st; double const dt = 1 / 240.;
    while (!b.done(s.p.t)) { b.tick(s.p, st); for (auto& o : st.puts) s.add(o); for (bool d : st.input) s.press(d); s.step(dt); }
    size_t downs = std::count_if(b.inputs().begin(), b.inputs().end(), [](auto& i) { return i.down; });
    CHECK(downs == line.taps.size(), "%s: %zu presses for %zu taps", name, downs, line.taps.size());
    if (strict) CHECK(s.wasted <= int(line.taps.size() / 100), "%s: %d taps did nothing", name, s.wasted);
    int buildHits = s.crashes;
    double snag = s.firstHit;
    auto extra = dress(b.path(), b.puts(), line, cfg);
    { auto styled = extra; restyle(styled, b.path(), line, cfg);
      for (size_t i = 0; i < extra.size(); ++i) CHECK((styled[i].base ? styled[i].base : styled[i].id) == extra[i].id, "restyle lost a piece"); }
    size_t removed = 0; double drift = 0; int left = 0;
    for (int pass = 0; pass < 3; ++pass) { // same objects from the start, same inputs
        Sim v; for (auto& o : b.puts()) v.add(o); for (auto& o : extra) v.add(o);
        size_t i = 0; drift = 0;
        for (auto& w : b.path()) { drift = std::max(drift, double(std::abs(w.y - v.p.y)));
            for (; i < b.inputs().size() && b.inputs()[i].t <= v.p.t + 1e-9; ++i) v.press(b.inputs()[i].down);
            v.step(dt);
        }
        left = v.crashes; if (snag < 0) snag = v.firstHit; if (!left) break; removed += cull(extra, v.hits);
    }
    if (left && attempt < 11) { ++retries; rerolls.snag(snag); return run(name, m, taps, diff, strict, seed, attempt + 1, rerolls); }
    if (!strict && (left || drift >= 2)) { ++snags; return; } // the mod reports these to the player
    CHECK(left == 0, "%s: still %d crash ticks", name, left);
    CHECK(drift < 2, "%s: replay drifts %.1f", name, drift);
    // Skip each click in turn: a good layout kills you for it.
    int needed = 0, tried = 0; { Sim v; for (auto& o : b.puts()) v.add(o); for (auto& o : extra) v.add(o);
        auto const& in = b.inputs(); size_t i = 0;
        for (size_t n = 0; n < b.path().size(); ++n) {
            for (; i < in.size() && in[i].t <= v.p.t + 1e-9; ++i) {
                if (in[i].down && i % 3 == 0) { ++tried; Sim w = v; size_t k = i + 2; w.crashes = 0;
                    for (int q = 0; q < 480 && !w.crashes; ++q) { for (; k < in.size() && in[k].t <= w.p.t + 1e-9; ++k) w.press(in[k].down); w.step(dt); }
                    needed += w.crashes > 0; }
                v.press(in[i].down); }
            v.step(dt); } }
    std::set<int> kinds; for (auto& o : b.puts()) kinds.insert(o.id); for (auto& o : extra) kinds.insert(o.id);
    int const secret = secretWay(b.path(), b.puts(), extra);
    CHECK(secret <= (strict ? 50 : 90), "%s: a way round %d blocks long", name, secret); worstSecret = std::max(worstSecret, secret);
    std::printf("way round %2d | %-10s skip=death %3d%%  %2zu kinds | ", secret, name, tried ? 100 * needed / tried : 0, kinds.size());
    std::printf("%-6s taps %3zu orbs %3d wasted %d buildhits %d | objects %4zu + %4zu, %zu culled, drift %.2f\n", name, line.taps.size(), s.ringHits, s.wasted, buildHits, b.puts().size(), extra.size(), removed, drift);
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
    run("auto tight", Mode::Auto, human, .9); run("auto", Mode::Auto, human, .5); run("auto fast", Mode::Auto, every(.5, .05, 150), .8);
    run("ship holds", Mode::Ship, every(1.5, .28, 100), .5); run("wave holds", Mode::Wave, every(1, .21, 120), .5);
    puts("-- random seeds"); for (uint32_t s = 2; s < 42; ++s) { std::mt19937 q(s); std::vector<Tap> v; double at = .8;
        for (int i = 0; i < 120; ++i) { double d = q() % 6 == 0 ? .5 : .06; v.push_back({at, d}); at += d + .12 + (q() % 90) / 100.; }
        run("mix", Mode(s % 9), v, (s % 5) / 4., false, s); }
    CHECK(snags <= 2, "%d random patterns still had a snag", snags);
    std::printf("%d rebuilds, %d snags, longest way round %d\n", retries, snags, worstSecret);
    std::puts(fails ? "FAILED" : "ALL PASSED"); return fails != 0;
}
