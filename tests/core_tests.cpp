// Runs the generator against a small stand-in for GD's physics.
//   g++ -std=c++23 -O2 tests/core_tests.cpp src/core/*.cpp -o core_tests && ./core_tests
#include "../src/core/Builder.hpp"
#include "../src/core/Dressing.hpp"
#include "../src/core/Rhythm.hpp"
#include "../src/core/Knowledge.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <random>
using namespace love;
static int fails = 0;
static float nudge = 0; // the game shifts the player a little on landing, depending on the block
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
                around([&](Put& o) { if (o.id != 1 || std::abs(o.x - p.x) >= 15 * o.wide + p.half) return;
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
            if ((o.id != 1 && o.id != 1903) || !touch(o, 15 * o.wide, hh)) return;
            double up = o.y + hh + h - p.y, dn = p.y - (o.y - hh - h);
            bool canDn = isFlying(p.mode) || s < 0, canUp = isFlying(p.mode) || s > 0;
            if (p.mode == Mode::Wave) bad = true;
            else if (canUp && up < 11 && p.vy <= 0) { p.y += up - .001; if (nudge && !p.ground && p.vy < -30) p.x += nudge * std::sin(o.x * 1.7f + o.wide * 40); p.vy = 0; p.ground = true; }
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
// Longest stretch you could fly without going near the intended path.
static int secretWay(std::vector<PlayerSample> const& path, std::vector<Put> const& a, std::vector<Put> const& b) {
    constexpr float q = 15; auto cell = [](float v) { return int(std::floor(v / q)); };
    std::set<std::pair<int, int>> solid, seen; std::map<int, std::pair<float, float>> lane; std::set<int> flying;
    for (auto* l : {&a, &b}) for (auto& o : *l) {
        float hw = 0, hh = 0; if (o.id == 1 || o.id == 1743) hw = hh = 15; else if (o.id == 8) hw = 4, hh = 9; for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k]) hw = hh = id::SawRadius[k] * .9f;
        if (hw) for (int x = cell(o.x - hw - 11); x <= cell(o.x + hw + 11); ++x) for (int y = cell(o.y - hh - 11); y <= cell(o.y + hh + 11); ++y) solid.insert({x, y}); }
    for (auto& p : path) { int c = cell(p.x); auto [it, fresh] = lane.insert({c, {p.y, p.y}}); it->second = {std::min(it->second.first, p.y), std::max(it->second.second, p.y)}; if (isFlying(p.mode)) flying.insert(c); }
    int worst = 0, lo = lane.begin()->first + 50, hi = lane.rbegin()->first - 10;
    auto open = [&](int x, int y) { auto it = lane.find(x); if (x < lo || x > hi || it == lane.end() || y * q < 90 || y * q > 1100) return false;
        return (y * q < it->second.first - 80 || y * q > it->second.second + 80) && !solid.contains({x, y}); };
    for (int c : flying) for (int y = 6; y < 74; ++y) { if (y * q < lane[c].first - 110 || y * q > lane[c].second + 110 || !open(c, y) || !seen.insert({c, y}).second) continue;
        std::vector<std::pair<int, int>> todo{{c, y}}; std::set<int> cols;
        while (!todo.empty()) { auto [x, r] = todo.back(); todo.pop_back(); if (flying.contains(x)) cols.insert(x);
            for (auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) if (open(x + dx, r + dy) && seen.insert({x + dx, r + dy}).second) todo.push_back({x + dx, r + dy}); }
        worst = std::max(worst, int(cols.size()) / 2); }
    return worst;
}
// Pieces drawn on top of each other. An orb inside a portal is the one thing allowed to.
static int stacked(std::vector<Put> const& a, std::vector<Put> const& b) {
    struct R { float x, y, hw, hh; int kind, id, group; }; std::map<int, std::vector<R>> m; int n = 0;
    for (auto* l : {&a, &b}) for (auto& o : *l) {
        R r{o.x, o.y, o.id == 1 ? 15 * o.wide - 2 : 13, 13, 0, o.id, o.group}; for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k]) r.hw = r.hh = id::SawRadius[k] * .85f;
        if (o.id == 35 || o.id == 140 || o.id == 1332) continue;
        if (o.id == 36 || o.id == 141 || o.id == 1333 || o.id == 84 || o.id == 1330 || o.id == 1704 || o.id == 1022) { r.hw = r.hh = 12; r.kind = 1; }
        for (int k = 1; k <= 8; ++k) if (o.id == id::portal(Mode(k))) r.kind = 2; for (int s : id::Speed) if (o.id == s) r.kind = 2;
        if (o.id == 10 || o.id == 11 || o.id == 99 || o.id == 101) r.kind = 2; if (r.kind == 2) { r.hw = 12; r.hh = 38; }
        int c = int(o.x / 60); for (int k = c - 1; k <= c + 1; ++k) for (auto& q : m[k]) if (std::abs(q.x - r.x) < q.hw + r.hw && std::abs(q.y - r.y) < q.hh + r.hh && q.kind + r.kind != 3) {
            if (getenv("DBG")) std::printf("   stacked %d %.0f,%.0f g%d on %d %.0f,%.0f g%d\n", o.id, r.x, r.y, o.group, q.id, q.x, q.y, q.group); ++n; }
        m[c].push_back(r); }
    return n;
}
static std::map<int, std::vector<double>> allWindows;
static int retries = 0, snags = 0, worstHeap = 0;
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
    auto made = lay(b.path(), b.puts(), b.inputs(), line, cfg);
    size_t moved = 0; double drift = 0; int left = 0;
    // Platforms on their own first: this is the path everything else goes around.
    std::vector<PlayerSample> path;
    { Sim v; Settler settler(b.path(), made); std::vector<Put> now; size_t i = 0;
        for (auto& w : b.path()) { path.push_back(v.p); now.clear(); settler.tick(v.p, now); for (auto& o : now) v.add(o); if (snag < 0 && std::abs(w.y - v.p.y) > 12) snag = w.t;
            drift = std::max(drift, double(std::abs(w.y - v.p.y)));
            for (; i < b.inputs().size() && b.inputs()[i].t <= v.p.t + 1e-9; ++i) v.press(b.inputs()[i].down);
            v.step(dt); }
        if (snag < 0) snag = v.firstHit;
        if ((v.crashes || (drift > 12 && attempt < 3)) && attempt < 11) { ++retries; rerolls.snag(std::max(0., snag)); return run(name, m, taps, diff, strict, seed, attempt + 1, rerolls); } }
    dress(path, made, b.inputs(), line, cfg);
    auto& extra = made.pieces;
    { auto styled = extra; restyle(styled, cfg, false); CHECK(styled.size() == extra.size(), "restyle lost a piece"); }
    for (int pass = 0; pass < 6; ++pass) { // same objects from the start, same inputs
        Sim v; for (auto& o : made.fixed) v.add(o); for (auto& o : extra) v.add(o);
        size_t i = 0; drift = 0;
        for (auto& w : path) { drift = std::max(drift, double(std::abs(w.y - v.p.y))); if (snag < 0 && drift > 6) snag = w.t;
            for (; i < b.inputs().size() && b.inputs()[i].t <= v.p.t + 1e-9; ++i) v.press(b.inputs()[i].down);
            v.step(dt); }
        left = v.crashes; if (snag < 0) snag = v.firstHit; if (!left) break; moved += relax(extra, v.hits, pass > 3);
    }
    if ((left || drift > 6) && attempt < 11) { ++retries; if (snag < 0) snag = 1; rerolls.snag(snag); return run(name, m, taps, diff, strict, seed, attempt + 1, rerolls); }
    if (!strict && (left || drift > 6)) { ++snags; return; } // the mod reports these to the player
    CHECK(left == 0, "%s: still %d crash ticks", name, left);
    CHECK(drift < 6, "%s: replay drifts %.1f", name, drift);
    // The real thing: click early or late by a few ticks and see who lives.
    std::vector<double> windows; int needed = 0, tried = 0;
    if (strict) { Sim v; for (auto& o : made.fixed) v.add(o); for (auto& o : extra) v.add(o);
        auto const& in = b.inputs(); size_t i = 0; std::vector<Sim> past;
        auto lives = [&](Sim w, size_t from, size_t click, int late, bool skip) { // play on from here with one click moved
            double end = in[click].t + 1.1; double at = in[click].t + late * dt; bool done = skip;
            for (size_t k = from; w.p.t < end;) {
                if (!done && w.p.t >= at - 1e-9) { w.press(true); done = true; }
                for (; k < in.size() && in[k].t <= w.p.t + 1e-9; ++k) if (k != click && !(skip && k == click + 1)) w.press(in[k].down);
                w.step(dt); if (w.crashes) return false; }
            return std::abs(w.p.y - 0) >= 0; };
        size_t const stride = std::max<size_t>(1, in.size() / 60);
        std::map<size_t, std::pair<size_t, size_t>> dummy;
        for (size_t n = 0; n < path.size(); ++n) {
            past.push_back(v); if (past.size() > 62) past.erase(past.begin());
            for (; i < in.size() && in[i].t <= v.p.t + 1e-9; ++i) {
                if (in[i].down && (i / 2) % stride == 0 && past.size() > 61 && in[i].t > 3) {
                    v.crashes = 0; ++tried; needed += !lives(v, i, i, 0, true);
                    int late = 0, early = 0; while (late < 60 && lives(v, i, i, late + 1, false)) ++late;
                    while (early < 60) { auto w = past[past.size() - 2 - size_t(early)]; w.crashes = 0; size_t k = i; while (k > 0 && in[k - 1].t >= w.p.t - 1e-9) --k; if (!lives(w, k, i, -early - 1, false)) break; ++early; }
                    if (getenv("WIN")) { auto const& w = path; size_t z = std::min(w.size() - 1, size_t(in[i].t / dt)); std::printf("W %s %.2f mode %d ground %d late %d early %d x %.0f\n", name, diff, int(w[z].mode), w[z].ground, late, early, w[z].x); } windows.push_back((late + early + 1) * dt * 1000); }
                v.press(in[i].down); }
            v.step(dt); } }
    std::sort(windows.begin(), windows.end()); double const mid = windows.empty() ? 0 : windows[windows.size() / 2];
    if (strict) allWindows[int(diff * 100)].push_back(mid);
    int const secret = secretWay(path, made.fixed, extra), heap = stacked(made.fixed, extra); worstSecret = std::max(worstSecret, secret); worstHeap = std::max(worstHeap, heap);
    auto planned = made.windows; std::sort(planned.begin(), planned.end());
    std::printf("%-10s d%.2f | planned %3.0f | click window %3.0f ms (tightest quarter %3.0f) | skip=death %3d%% | way round %2d | stacked %d | objects %4zu + %4zu | moved %zu drift %.1f build %d\n", name, diff, planned.empty() ? 0. : planned[planned.size() / 2] * dt * 1000, mid, windows.empty() ? 0 : windows[windows.size() / 4],
        tried ? 100 * needed / tried : 0, secret, heap, made.fixed.size(), extra.size(), moved, drift, buildHits);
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
    {
        auto const& k = knowledge(); CHECK(k.tiers.size() == 6 && k.orbsInARow == 4, "built-in knowledge didn't load");
        for (double d = 0; d < 1; d += .05) { CHECK(k.window(d, .5) >= k.window(d + .05, .5) - .01, "windows grow at %.2f", d); CHECK(k.window(d, 0) < k.window(d, .5) && k.window(d, .5) < k.window(d, 1), "ranks at %.2f", d); }
        CHECK(k.closest(std::vector<int>(700, 6), 174) == "Top Extreme" && k.closest({60, 70}, 60) == "below Insane Demon", "tiers");
        Knowledge bad; for (auto t : {"", "version 1", "version 2\ntier 0 0 1 2 3 0 A\ntier 1 0 1 2 3 0 B", "version 1\ntier 0 0 5 2 3 0 A\ntier 1 0 1 2 3 0 B", "version 1\ntier 1 0 1 2 3 0 A\ntier 0 0 1 2 3 0 B", "version 1\ntier x"}) CHECK(!Knowledge::parse(t, bad), "accepted: %s", t);
        CHECK(Knowledge::parse("version 1\r\nfuture thing 3\r\ntier 0 0 1 2 3 0 A\r\ntier 1 1 1 2 3 0.1 B\r\n", bad) && bad.tiers[1].name == "B", "newer file");
    }
    double const b = 60 / 140.;
    auto every = [&](double step, double dur, int n) { std::vector<Tap> v; for (int i = 0; i < n; ++i) v.push_back({1 + i * step * b, dur}); return v; };
    std::mt19937 r(5); std::vector<Tap> human; double t = 1;
    for (int i = 0; i < 200; ++i) { double d = r() % 6 == 0 ? .6 : .06; human.push_back({t, d}); t += d + .1 + (r() % 60) / 100.; }
    char const* n[] = {"", "cube", "ship", "wave", "ufo", "ball", "robot", "spider", "swing"};
    for (int m = 1; m <= 8; ++m) for (double d : {0., .5, 1.}) { run(n[m], Mode(m), human, d); }
    for (int m : {1, 5, 7}) { run(n[m], Mode(m), every(.25, .04, 100), .5); run(n[m], Mode(m), every(2, .06, 40), .5); }
    run("auto tight", Mode::Auto, human, .9); run("auto", Mode::Auto, human, .5); run("auto fast", Mode::Auto, every(.5, .05, 150), .8);
    run("ship holds", Mode::Ship, every(1.5, .28, 100), .5); run("wave holds", Mode::Wave, every(1, .21, 120), .5);
    nudge = 2; puts("-- with landing nudges"); for (double d : {0., .5, 1.}) { run("cube", Mode::Cube, human, d); run("robot", Mode::Robot, human, d); run("auto", Mode::Auto, human, d); } nudge = 0;
    puts("-- random seeds"); for (uint32_t s = 2; s < 42; ++s) { std::mt19937 q(s); std::vector<Tap> v; double at = .8;
        for (int i = 0; i < 120; ++i) { double d = q() % 6 == 0 ? .5 : .06; v.push_back({at, d}); at += d + .12 + (q() % 90) / 100.; }
        run("mix", Mode(s % 9), v, (s % 5) / 4., false, s); }
    for (auto& [d, v] : allWindows) { std::sort(v.begin(), v.end()); std::printf("difficulty %d: typical click window %.0f ms\n", d, v[v.size() / 2]); }
    CHECK(snags <= 2, "%d random patterns still had a snag", snags);
    std::printf("%d rebuilds, %d snags, longest way round %d\n", retries, snags, worstSecret);
    std::puts(fails ? "FAILED" : "ALL PASSED"); return fails != 0;
}
