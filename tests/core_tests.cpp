// Runs the generator against a small stand-in for GD's physics.
//   g++ -std=c++23 -O2 tests/core_tests.cpp src/core/*.cpp -o core_tests && ./core_tests
#include "../src/core/Builder.hpp"
#include "../src/core/Dressing.hpp"
#include "../src/core/Rhythm.hpp"
#include "../src/core/Knowledge.hpp"
#include "../src/core/Library.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <random>
using namespace love;
static int fails = 0;
static bool flatDash = false; // as seen in the real game: a dash orb put down during a run dashes level, whatever its tilt
static bool wrongSize = false; // the spider reported as being as big as the others
static bool strictGround = true; // landing at the bottom of the map counts as a crash
static float nudge = 0; // the game shifts the player a little on landing, depending on the block
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL %s:%d ", #c, __LINE__); std::printf(__VA_ARGS__); std::puts(""); } } while (0)

struct Sim {
    PlayerSample p; std::map<int, std::vector<Put>> objs; std::set<std::pair<float, float>> used;
    bool live = false, mini = false; bool down = false; double speed = 311.58, robotT = 0, firstHit = -1, dash = 0; bool lifted = false;
    int ringHits = 0, wasted = 0, crashes = 0; std::vector<Point> hits; Band band; int edges = 0;
    Sim() { p.y = 105; p.ground = true; }
    void add(Put o) {
        if (live && flatDash && o.id == id::OrbDash) o.rot = 0;
        if (o.snap) { // stands in for the game's offsetForKey
            float dy = o.id == 35 || o.id == 140 || o.id == 1332 ? -13 : o.id == 39 ? -8 : o.id == 1715 ? -7 : 0;
            o.y += o.rot == 180 ? -dy : dy;
        }
        objs[int(std::floor(o.x / 30))].push_back(o);
    }
    template <class F> void around(F f) { int c = int(std::floor(p.x / 30)); for (int k = c - 2; k <= c + 2; ++k) if (auto it = objs.find(k); it != objs.end()) for (auto& o : it->second) f(o); }
    bool portal(Put const& o, float hw, float hh) {
        float const a = live ? 0 : std::abs(o.rot) * 3.14159f / 180;
        return touch(o, hw * std::cos(a) + hh * std::sin(a), hh * std::cos(a) + hw * std::sin(a)); }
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
            case Mode::Cube: if (p.ground) { p.vy = 603 * s * (mini ? .8 : 1); p.ground = false; } else ++wasted; break;
            case Mode::Robot: if (p.ground) { p.vy = 302 * s * (mini ? .8 : 1); p.ground = false; robotT = .25; } else ++wasted; break;
            case Mode::Ball: if (p.ground) { p.flipped = !p.flipped; p.vy = 180 * s; p.ground = false; } else ++wasted; break;
            case Mode::Ufo: p.vy = s * std::max(p.vy * s, mini ? 359. : 371.); p.ground = false; break;
            case Mode::Swing: p.flipped = !p.flipped; p.ground = false; break;
            case Mode::Spider: {
                if (!p.ground) { ++wasted; break; }
                double best = s > 0 ? 1e9 : 90;
                around([&](Put& o) { if (o.id != 1 || std::abs(o.x - p.x) >= 15 * o.wide + p.half) return;
                    double f = o.y - s * 15;
                    if (s > 0 ? f > p.y && f < best : f < p.y && f > best) best = f; });
                if (s > 0) best = std::min(best, double(band.hi)); else best = std::max(best, double(band.lo));
                if (best > 1e5) { ++wasted; break; }
                p.y = best - s * p.half; p.flipped = !p.flipped; p.vy = 0; break; }
            default: break;
        }
    }
    void step(double dt) {
        around([&](Put& o) {
            for (int m = 1; m <= 8; ++m) if (o.id == id::portal(Mode(m)) && portal(o, 17, 43)) { p.mode = Mode(m); band = bandFor(Mode(m), o.y); }
            if (o.id == 10 && p.flipped && portal(o, 12, 37)) { p.flipped = false; p.vy /= 2; }
            if (o.id == 11 && !p.flipped && portal(o, 12, 37)) { p.flipped = true; p.vy /= 2; }
            if (o.id == 101 && portal(o, 15, 45)) mini = true;
            if (o.id == 99 && portal(o, 15, 45)) mini = false;
            static double sp[] = {251.16, 311.58, 387.42, 468, 576};
            for (int k = 0; k < 5; ++k) if (o.id == id::Speed[k] && portal(o, 15, 22)) speed = sp[k];
            double pad = (isFlying(p.mode) ? .5 : 1.) * (o.id == 35 ? 864 : o.id == 140 ? 560 : o.id == 1332 ? 1050 : 0);
            if (pad && touch(o, 12, 3) && used.insert({o.x, o.y}).second) { p.vy = pad * sg(); p.ground = false; }
        });
        p.half = (mini ? 9.f : 15.f) * (p.mode == Mode::Spider ? .9f : 1.f); // the spider's hitbox is 27, not 30
        double s = sg(), g = 2794;
        if (p.mode == Mode::Wave) p.vy = (down ? 1 : -1) * s * speed * (p.half < 15 ? 2 : 1);
        else if (p.mode == Mode::Ship) { double u = p.vy * s, k = mini ? 1.176 : 1; u += (down ? (u < 0 ? 1397 : 1118) : (u > 0 ? -1341 : -894)) * k * dt; p.vy = s * std::clamp(u, -345.6 * k, 432 * k); }
        else if (p.mode == Mode::Swing) p.vy = std::clamp(p.vy - s * 1300 * dt, -400., 400.);
        else if (p.mode == Mode::Ufo) { double u = p.vy * s, k = mini ? 1.175 : 1; u -= (u > 0 ? 1677 : 1118) * k * dt; p.vy = s * std::clamp(u, -345.6 * k, 432 * k); }
        else if (robotT > 0) robotT -= dt;
        else p.vy = std::clamp(p.vy - s * g * (p.mode == Mode::Ball ? .6 : 1) * dt, -1100., 1100.);
        if (p.dashing) p.vy = dash;
        p.x += speed * dt; p.y += p.vy * dt; p.t += dt; p.ground = false;
        float const keep = p.half; if (p.mode == Mode::Wave) p.half = keep / 3; double h = p.half; bool bad = false;
        around([&](Put& o) {
            if ((o.id == 8 && touch(o, 3, 6)) || (o.id == 39 && touch(o, 3, 3)) || (o.id == 1715 && touch(o, 5, 5))) bad = true;
            for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k] && std::hypot(std::max(0., std::abs(o.x - p.x) - h), std::max(0., std::abs(o.y - p.y) - h)) < id::SawRadius[k] * o.scale) bad = true;
            float hh = o.id == 1903 ? 7 : 15 * o.scale;
            if (o.id == 1743 || o.id == 1744) { // sloped edge, solid on one side
                float w = (o.id == 1743 ? 15 : 30) * o.scale, hs = 15 * o.scale; bool roof = o.rot == 180;
                if (std::abs(o.x - p.x) < w + h && std::abs(o.y - p.y) < hs + h) for (double at : {std::clamp(p.x - h, double(o.x - w), double(o.x + w)), std::clamp(p.x + h, double(o.x - w), double(o.x + w))}) {
                    double edge = o.y + (at - o.x) / w * hs * (o.flipX ? -1 : 1);
                    if (roof ? p.y + h > edge : p.y - h < edge) bad = true;
                }
            }
            if ((o.id != 1 && o.id != 1903) || !touch(o, 15 * o.wide * o.scale, hh)) return;
            double up = o.y + hh + h - p.y, dn = p.y - (o.y - hh - h);
            bool canDn = isFlying(p.mode) || s < 0, canUp = isFlying(p.mode) || s > 0;
            if (p.mode == Mode::Wave) bad = true;
            else if (canUp && up < 11 && p.vy <= 0) { p.y += up - .001; if (nudge && !p.ground && p.vy < -30) p.x += nudge * std::sin(o.x * 1.7f + o.wide * 40); p.vy = 0; p.ground = true; }
            else if (canDn && dn < 11 && p.vy >= 0) { p.y -= dn - .001; p.vy = 0; p.ground = true; }
            else if (std::abs(o.y - p.y) < hh + h - 5) bad = true;
        });
        p.half = keep;
        lifted |= p.y > 260; // from here on, the bottom of the map is out of bounds
        if (bad || p.y > 1500 || (lifted && strictGround && !band.locked() && p.y < 90 + keep + 1)) { if (firstHit < 0) firstHit = p.t; ++crashes; hits.push_back({p.x, p.y}); }
        if (p.y < 90 + keep) { p.y = 90 + keep; p.vy = 0; p.ground = !p.flipped; }
        if (band.locked()) { // without free camera there's a floor and a ceiling
            if (p.y < band.lo + keep) { p.y = band.lo + keep; p.vy = 0; ++edges; if (isFlying(p.mode) || !p.flipped) p.ground = true; }
            if (p.y > band.hi - keep) { p.y = band.hi - keep; p.vy = 0; ++edges; if (isFlying(p.mode) || p.flipped) p.ground = true; }
        }
        if (p.ground && down && p.mode == Mode::Cube) { p.vy = 603 * s * (mini ? .8 : 1); p.ground = false; }
    }
};

static Analysis song(double bpm) { Analysis a; a.bpm = bpm; a.length = 90; a.energy.assign(400, .6f); return a; }
static Analysis theSong();

static int worstSecret = 0, worstPaths = 0;
// The floor and ceiling the game has in every stretch of 15 units. Someone who misses a portal keeps the last ones.
static std::map<int, Band> bandsOf(std::vector<PlayerSample> const& path, std::vector<Put> const& a) {
    std::map<int, Band> out; Band now;
    for (size_t i = 0; i < path.size(); ++i) {
        if (i && path[i].mode != path[i - 1].mode) { float best = 90; auto to = bandFor(path[i].mode, path[i].y); for (auto& o : a) if (o.id == id::portal(path[i].mode) && std::abs(o.x - path[i].x) < best) { best = std::abs(o.x - path[i].x); to = bandFor(path[i].mode, o.y); } if (to.locked()) now = to; }
        out.insert({int(std::floor(path[i].x / 15)), now});
    }
    return out;
}
// Share of a wave, in percent, where the free space above or below the route is cut in two by something it could pass on either side of.
static int secondPaths(std::vector<PlayerSample> const& path, std::vector<Put> const& a, std::vector<Put> const& b) {
    constexpr float q = 5; auto cell = [](float v) { return int(std::floor(v / q)); };
    std::map<int, std::vector<Put const*>> near; for (auto* l : {&a, &b}) for (auto& o : *l) for (int c = int((o.x - 60) / 60); c <= int((o.x + 60) / 60); ++c) near[c].push_back(&o);
    auto bands = bandsOf(path, a); int all = 0, split = 0;
    for (size_t i = 0; i < path.size();) {
        if (path[i].mode != Mode::Wave) { ++i; continue; }
        size_t j = i; while (j < path.size() && path[j].mode == Mode::Wave) ++j;
        float const box = path[i].half / 3; std::map<int, float> lane; for (size_t k = i; k < j; ++k) lane.insert({cell(path[k].x), path[k].y});
        int const slope = path[i].half < 12 ? 2 : 1;
        auto hit = [&](float x, float y) { auto band = bands[int(std::floor(x / 15))]; if (y < band.lo + 4 || y > band.hi - 4) return true;
            for (auto* o : near[int(x / 60)]) { float w = 0, h = 0; if (o->id == 1) { w = 15 * o->wide * o->scale; h = 15 * o->scale; } else if (o->id == 8) w = 3, h = 6; else if (o->id == 39) w = h = 3; for (int k = 0; k < 3; ++k) if (o->id == id::Saw[k]) w = h = id::SawRadius[k] * .8f;
                if (o->id == id::Slope) { float s2 = 15 * o->scale; if (std::abs(o->x - x) < s2 + box && std::abs(o->y - y) < s2 + box) { float at = o->rot == 180 ? 1 : 1; (void)at; float e1 = o->y + std::clamp(x - box - o->x, -s2, s2) * (o->flipX ? -1 : 1), e2 = o->y + std::clamp(x + box - o->x, -s2, s2) * (o->flipX ? -1 : 1); if (o->rot == 180 ? y + box > std::min(e1, e2) : y - box < std::max(e1, e2)) return true; } continue; }
                if (w && std::abs(o->x - x) < w + box && std::abs(o->y - y) < h + box) return true; } return false; };
        std::set<int> now; bool first = true;
        for (auto& [c, y0] : lane) {
            std::set<int> next; float const x = c * q + q / 2;
            if (first) { next.insert(cell(y0)); first = false; }
            for (int y : now) for (int d = -slope; d <= slope; ++d) if (!next.contains(y + d) && !hit(x, (y + d) * q + q / 2)) next.insert(y + d);
            next.insert(cell(y0)); ++all; auto band = bands[int(std::floor(x / 15))]; std::vector<std::pair<int, int>> runs; // right at the floor or the ceiling is no path, that's just the gap next to a spike
            for (int y : next) { if (runs.empty() || y - runs.back().second > 2) runs.push_back({y, y}); runs.back().second = y; }
            std::erase_if(runs, [&](auto& r) { return r.second * q < band.lo + 28 || r.first * q > band.hi - 28; });
            if (runs.size() > 1 && getenv("DBG") && split % 20 == 0) { std::printf("   split at x %.0f, route y %.0f:", x, y0); for (auto& r : runs) std::printf(" %d-%d", int(r.first * q), int(r.second * q)); std::puts(""); }
            split += runs.size() > 1; now = next; }
        i = j;
    }
    return all ? 100 * split / all : 0;
}
// Longest stretch you could fly without going near the intended path.
static int secretWay(std::vector<PlayerSample> const& path, std::vector<Put> const& a, std::vector<Put> const& b) {
    constexpr float q = 15; auto cell = [](float v) { return int(std::floor(v / q)); };
    std::set<std::pair<int, int>> solid, seen; std::map<int, std::pair<float, float>> lane; std::set<int> flying;
    for (auto* l : {&a, &b}) for (auto& o : *l) {
        float hw = 0, hh = 0; if (o.id == 1 || o.id == 1743) { hw = 15 * o.wide * o.scale; hh = 15 * o.scale; } else if (o.id == 8) hw = 4, hh = 9; for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k]) hw = hh = id::SawRadius[k] * .9f;
        if (hw) for (int x = cell(o.x - hw - 11); x <= cell(o.x + hw + 11); ++x) for (int y = cell(o.y - hh - 11); y <= cell(o.y + hh + 11); ++y) solid.insert({x, y}); }
    for (auto& p : path) { int c = cell(p.x); auto [it, fresh] = lane.insert({c, {p.y, p.y}}); it->second = {std::min(it->second.first, p.y), std::max(it->second.second, p.y)}; if (isFlying(p.mode)) flying.insert(c); }
    int worst = 0, lo = lane.begin()->first + 50, hi = lane.rbegin()->first - 10;
    // Only what can be got to from the path counts: behind a closed wall there may be all the room in the world.
    // Whoever goes through the portal at the end of a flying part is done flying.
    std::set<std::pair<int, int>> done; for (size_t i = 1; i < path.size(); ++i) if (isFlying(path[i - 1].mode) && !isFlying(path[i].mode)) for (auto* l : {&a, &b}) for (auto& o : *l)
        if (o.id == id::portal(path[i].mode) && std::abs(o.x - path[i].x) < 70) for (int x = cell(o.x - 5); x <= cell(o.x + 5) + 1; ++x) for (int y = cell(o.y - 45 - (path[i - 1].mode == Mode::Wave ? 5 : 15)); y <= cell(o.y + 45 + (path[i - 1].mode == Mode::Wave ? 5 : 15)); ++y) done.insert({x, y});
    auto bands = bandsOf(path, a); auto outside = [&](int x, int y) { auto it = bands.find(x); return it != bands.end() && (y * q < it->second.lo + 4 || y * q + q > it->second.hi - 4); };
    std::set<std::pair<int, int>> reach; std::vector<std::pair<int, int>> from; for (auto& [x, e] : lane) if (flying.contains(x)) for (int y = cell(e.first); y <= cell(e.second); ++y) if (reach.insert({x, y}).second) from.push_back({x, y});
    while (!from.empty()) { auto [x, y] = from.back(); from.pop_back(); for (auto [dx, dy] : {std::pair{1, 0}, {0, 1}, {0, -1}}) { int u = x + dx, v = y + dy; if (v * q < 90 || v * q > 1400 || outside(u, v) || !lane.contains(u) || done.contains({u, v}) || solid.contains({u, v}) || !reach.insert({u, v}).second) continue; from.push_back({u, v}); } }
    auto open = [&](int x, int y) { auto it = lane.find(x); if (x < lo || x > hi || it == lane.end() || y * q < 90 || y * q > 1100) return false;
        return (y * q < it->second.first - 80 || y * q > it->second.second + 80) && !solid.contains({x, y}) && reach.contains({x, y}); };
    for (int c : flying) for (int y = 6; y < 74; ++y) { if (y * q < lane[c].first - 110 || y * q > lane[c].second + 110 || !open(c, y) || !seen.insert({c, y}).second) continue;
        std::vector<std::pair<int, int>> todo{{c, y}}; std::set<int> cols;
        while (!todo.empty()) { auto [x, r] = todo.back(); todo.pop_back(); if (flying.contains(x)) cols.insert(x);
            for (auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) if (open(x + dx, r + dy) && seen.insert({x + dx, r + dy}).second) todo.push_back({x + dx, r + dy}); }
        if (getenv("DBG") && int(cols.size()) / 2 > 12) std::printf("   way round %d blocks, x %.0f to %.0f, from y %.0f\n", int(cols.size()) / 2, *cols.begin() * q, *cols.rbegin() * q, y * q);
        worst = std::max(worst, int(cols.size()) / 2); }
    return worst;
}
// Pieces drawn on top of each other. An orb inside a portal is the one thing allowed to.
static int stacked(std::vector<Put> const& a, std::vector<Put> const& b) {
    struct R { float x, y, hw, hh; int kind, id, group; }; std::map<int, std::vector<R>> m; int n = 0;
    for (auto* l : {&a, &b}) for (auto& o : *l) {
        R r{o.x, o.y, o.id == 1 || o.id == 1743 ? 15 * o.wide * o.scale - 2 : 13, o.id == 1 || o.id == 1743 ? 15 * o.scale - 2 : o.id == 39 ? 5.f : 13.f, 0, o.id, o.group}; for (int k = 0; k < 3; ++k) if (o.id == id::Saw[k]) r.hw = r.hh = id::SawRadius[k] * .85f;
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
static std::vector<ModeMark> chosen; // number keys pressed in the scenario being run
static double tempo = 140, downbeat = 0;
static std::vector<float> loudness;
static Analysis theSong() { auto a = song(tempo); a.firstBeat = downbeat; if (!loudness.empty()) a.energy = loudness; return a; }
static int retries = 0, snags = 0, worstHeap = 0;
static void run(char const* name, Mode m, std::vector<Tap> taps, double diff, bool strict = true, uint32_t seed = 1, int attempt = 0, Rerolls rerolls = {}) {
    if (char const* only = getenv("ONLY"); only && std::string(name).find(only) == std::string::npos) return;
    strictGround = attempt < 6;
    Settings cfg; cfg.seed = seed; cfg.difficulty = diff; cfg.autoModes = m == Mode::Auto;
    Take t; t.taps = taps; if (m != Mode::Auto) t.modes = {{0, m}}; if (!chosen.empty()) t.modes = chosen; t.end = taps.back().end() + 1;
    auto line = makeTimeline(t, theSong(), 0, cfg);
    LiveBuilder b(line, cfg, rerolls); Sim s; s.live = true; Step st; double const dt = 1 / 240.;
    while (!b.done(s.p.t)) { auto seen = s.p; if (wrongSize && seen.mode == Mode::Spider) seen.half /= .9f; b.tick(seen, st); for (auto& o : st.puts) s.add(o); for (bool d : st.input) s.press(d); s.step(dt); }
    size_t downs = std::count_if(b.inputs().begin(), b.inputs().end(), [](auto& i) { return i.down; });
    CHECK(downs == line.taps.size(), "%s: %zu presses for %zu taps", name, downs, line.taps.size());
    if (strict) CHECK(s.wasted <= int(line.taps.size() / 100), "%s: %d taps did nothing", name, s.wasted);
    int buildHits = s.crashes;
    double snag = s.firstHit;
    auto made = lay(b.path(), b.puts(), b.inputs(), line, cfg);
    size_t moved = 0; double drift = 0; int left = 0;
    // Platforms on their own first: this is the path everything else goes around.
    std::vector<PlayerSample> path;
    { Sim v; v.live = true; Settler settler(b.path(), made); std::vector<Put> now; size_t i = 0;
        for (auto& w : b.path()) { path.push_back(v.p); now.clear(); settler.tick(v.p, now); for (auto& o : now) v.add(o); if (snag < 0 && std::abs(w.y - v.p.y) > 12) snag = w.t;
            drift = std::max(drift, double(std::abs(w.y - v.p.y)));
            for (; i < b.inputs().size() && b.inputs()[i].t <= v.p.t + 1e-9; ++i) v.press(b.inputs()[i].down);
            v.step(dt); }
        if (snag < 0) snag = v.firstHit;
        if ((v.crashes || (drift > 12 && attempt < 3)) && attempt < 11) { ++retries; rerolls.snag(std::max(0., snag)); return run(name, m, taps, diff, strict, seed, attempt + 1, rerolls); } }
    dress(path, made, b.inputs(), line, cfg);
    auto& extra = made.pieces;
    { auto bands = bandsOf(path, made.fixed); std::map<int, std::pair<int, int>> top; for (auto& w : path) if (isFlying(w.mode)) { auto b2 = bands[int(std::floor(w.x / 15))]; auto& t2 = top[int(w.mode)]; ++t2.second; t2.first += w.y > b2.hi - 75; }
      for (auto& [m2, n2] : top) if (n2.second > 2400) { int share = 100 * n2.first / n2.second; if (getenv("TOP")) std::printf("   mode %d: %d%% of the time near the ceiling\n", m2, share); CHECK(share < 45, "%s: mode %d spends %d%% of its time near the ceiling", name, m2, share); } }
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
    { size_t late = 0; std::string which; for (size_t k = 0; k < chosen.size(); ++k) { auto const& q = chosen[k]; if (q.mode == Mode::Auto || q.t > path.back().t - 1) continue;
        double const until = k + 1 < chosen.size() ? chosen[k + 1].t : path.back().t; bool ok = false;
        for (auto& w : path) if (w.t > q.t - 1 && w.t < std::min(until + .5, q.t + .9) && w.mode == q.mode) { ok = true; break; } if (!ok) { ++late; which += " " + std::to_string(int(q.mode)) + "@" + std::to_string(q.t); } }
      if (!chosen.empty()) CHECK(late == 0, "%s: %zu of %zu chosen gamemodes missing or late:%s", name, late, chosen.size(), which.c_str()); }
    // Real waves have a wall on both sides most of the way. Ours have to as well.
    if (strict) { std::map<int, std::pair<bool, bool>> near; std::map<int, float> at; for (auto& w : path) if (w.mode == Mode::Wave) at[int(w.x / 30)] = w.y;
        for (auto& o : extra) if (o.id == 1 || o.id == id::Slope) for (int c = int((o.x - 12 * o.wide * o.scale) / 30); c <= int((o.x + 12 * o.wide * o.scale) / 30); ++c) if (auto it = at.find(c); it != at.end() && std::abs(o.y - it->second) < 190) (o.y > it->second ? near[c].first : near[c].second) = true;
        size_t both = 0; for (auto& [c, n] : near) both += n.first && n.second; if (at.size() > 200) CHECK(both > at.size() * 35 / 100, "%s: only %zu of %zu wave columns have both walls", name, both, at.size()); }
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
    int const secret = secretWay(path, made.fixed, extra), heap = stacked(made.fixed, extra); CHECK(secret < 30, "%s: a way round of %d blocks", name, secret); int const paths = secondPaths(path, made.fixed, extra); CHECK(paths <= 4, "%s: a second path next to %d%% of the wave", name, paths); worstPaths = std::max(worstPaths, paths); worstSecret = std::max(worstSecret, secret); worstHeap = std::max(worstHeap, heap);
    auto planned = made.windows; std::sort(planned.begin(), planned.end());
    std::printf("%-10s d%.2f | planned %3.0f | click window %3.0f ms (tightest quarter %3.0f) | skip=death %3d%% | way round %2d | 2nd path %d%% | stacked %d | objects %4zu + %4zu | moved %zu drift %.1f build %d\n", name, diff, planned.empty() ? 0. : planned[planned.size() / 2] * dt * 1000, mid, windows.empty() ? 0 : windows[windows.size() / 4],
        tried ? 100 * needed / tried : 0, secret, paths, heap, made.fixed.size(), extra.size(), moved, drift, buildHits);
}

static std::string levelText(std::vector<std::pair<int, float>> v, char const* head = "kA2,0,kA3,0,kA4,0") { std::string s = head; for (auto [i, x] : v) s += ";1," + std::to_string(i) + ",2," + std::to_string(x) + ",3,105,13,1"; for (int i = 0; i < 20; ++i) s += ";1,1,2,0,3,15"; return s + ";"; }
static void learning() {
    CHECK(sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" && sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        && sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256");
    CHECK(scramble("a", "word", 9) != scramble("b", "word", 9) && scramble("a", "word", 9) != scramble("a", "Word", 9), "salt");
    float const v = 311.58f; Reference r; r.id = "t"; r.name = "Test"; r.at = .8f;
    // 2 s of cube with one yellow, ship through a portal with a black orb in it, 3x halfway, mini ball at the end
    auto why = measureLevel(levelText({{36, v}, {13, 2 * v}, {1330, 2 * v}, {203, 3 * v}, {47, 3 * v + 468}, {101, 3 * v + 468}, {84, 3 * v + 468 * 3}}), r);
    CHECK(why.empty(), "%s", why.c_str());
    CHECK(std::abs(r.seconds - 6) < .01 && std::abs(r.modeSeconds[1] - 2) < .01 && std::abs(r.modeSeconds[2] - 2) < .01 && std::abs(r.modeSeconds[5] - 2) < .01, "times %.2f %.2f %.2f %.2f", r.seconds, r.modeSeconds[1], r.modeSeconds[2], r.modeSeconds[5]);
    CHECK(r.changes[1][2] == 1 && r.changes[2][5] == 1 && r.portalOrbs == 1 && r.orbs[1][OrbKYellow] == 1 && r.orbs[2][OrbKBlack] == 1 && r.orbs[5][OrbKBlue] == 1, "counts");
    CHECK(std::abs(r.speedSeconds[3] - 3) < .01 && std::abs(r.miniSeconds - 2) < .01 && r.sections == 3, "speed %.2f mini %.2f", r.speedSeconds[3], r.miniSeconds);
    for (auto t : {std::string(), std::string("nonsense"), std::string(";;;;1,,2;1;,,,;1,x,2,y"), levelText({{36, 1}}), levelText({{36, v}, {13, 2 * v}, {1330, 2 * v}, {203, 3 * v}, {47, 9 * v}}, "kA22,1")}) { Reference q; CHECK(!measureLevel(t, q).empty(), "accepted junk"); }
    std::string gn, gp; CHECK(readGmd("<d><k>k2</k><s>My level</s><k>k4</k><s>H4sIAAA</s></d>", gn, gp) && gn == "My level" && gp == "H4sIAAA" && !readGmd("<k>k4</k><s>cut off", gn, gp) && !readGmd("", gn, gp), "gmd");
    Library l; r.name = "Tab\there\nand there"; CHECK(l.add(r) && !l.add(r) && l.all().size() == 1, "twice");
    l.find("t")->on = false; Reference other = r; other.id = "u"; l.add(other); l.remove("u");
    Library m; CHECK(m.load(l.save()) && m.save() == l.save() && !m.all()[0].on && m.merge(l.save()) == 0, "save and load");
    Library o; o.add(other); CHECK(m.merge(o.save()) == 0, "a removed level came back"); m.add(other); CHECK(m.all().size() == 2, "adding again by hand");
    auto const before = m.save(); for (std::string t : {"", "x", "lovelayouts-library 2", "lovelayouts-library 1\nlevel\tz"}) CHECK(!m.load(t) && m.save() == before, "bad file replaced a good one");
    CHECK(l.style(.8).trust == 0, "switched off but still used"); l.find("t")->on = true;
    CHECK(l.style(.8).trust > .49 && l.style(.8).trust < .51 && l.style(0).trust == 0, "one level at %.2f", l.style(.8).trust);
    // and it has to make a difference: the same taps, before and after learning from a level that's nothing but ball and UFO
    std::vector<Tap> taps; for (int i = 0; i < 300; ++i) taps.push_back({1 + i * .3, .06});
    auto count = [&] { std::array<double, 9> n{}; for (uint32_t s = 1; s <= 30; ++s) { Settings c; c.seed = s; c.difficulty = .8; Take k; k.taps = taps; k.end = 92; auto line = makeTimeline(k, song(140), 0, c);
        for (size_t i = 0; i < line.modes.size(); ++i) n[size_t(line.modes[i].mode)] += (i + 1 < line.modes.size() ? line.modes[i + 1].t : line.end) - line.modes[i].t; } double sum = 0; for (double x : n) sum += x; for (double& x : n) x /= sum; return n; };
    auto a = count(); std::vector<std::pair<int, float>> only; for (int i = 1; i < 40; ++i) only.push_back({i % 2 ? 47 : 111, i * v});
    for (int i = 0; i < 4; ++i) { Reference q; q.id = "ballufo" + std::to_string(i); q.name = "x"; q.at = .8f; CHECK(measureLevel(levelText(only), q).empty(), "ball and ufo"); library().add(q); }
    auto b = count(); std::printf("ball and UFO share before %.0f%%, after learning %.0f%%\n", 100 * (a[4] + a[5]), 100 * (b[4] + b[5]));
    CHECK(b[4] + b[5] > .75 && b[4] + b[5] > a[4] + a[5] + .2, "learning changed nothing"); library() = {};
}

static void retriesDiffer() {
    std::vector<Tap> v; for (int i = 0; i < 60; ++i) v.push_back({1 + i * .5, .2}); Settings c; c.difficulty = .5; c.autoModes = false; Take k; k.taps = v; k.modes = {{0, Mode::Ship}}; k.end = 32; auto line = makeTimeline(k, song(140), 0, c);
    auto go = [&](Rerolls r) { LiveBuilder b(line, c, r); Sim s; s.live = true; Step st; while (!b.done(s.p.t)) { b.tick(s.p, st); for (auto& o : st.puts) s.add(o); for (bool d : st.input) s.press(d); s.step(1 / 240.); } return b.path(); };
    auto before = go({}); Rerolls r; int same = 0; for (int n = 0; n < 6; ++n) { r.snag(20); auto now = go(r); float most = 0; for (size_t i = 0; i < 20 * 240; ++i) most = std::max(most, std::abs(now[i].y - before[i].y)); same += most < 5; before = now; }
    CHECK(same <= 2, "%d of 6 ship retries changed nothing", same);
}

int main(int argc, char** argv) {
    if (argc > 1) { // tempo, seed, difficulty, then "t <time> <length>", "m <time> <mode>", "e <n> <loudness>" and "b <first beat>"
        std::vector<Tap> v; FILE* f = fopen(argv[1], "r"); double seed = 1, diff = .5, a, b; char c; if (!f || fscanf(f, "%lf %lf %lf", &tempo, &seed, &diff) != 3) return 1;
        while (fscanf(f, " %c %lf %lf", &c, &a, &b) == 3) if (c == 't') v.push_back({a, b}); else if (c == 'e') loudness.push_back(float(b)); else if (c == 'b') downbeat = a; else chosen.push_back({a, Mode(int(b))});
        flatDash = true; for (uint32_t k = 0; k < 6; ++k) run("take", Mode::Auto, v, diff, true, uint32_t(seed) + k); return fails > 0; }
    retriesDiffer();
    learning();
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
    // Number keys, as quickly after one another as a person presses them, and a button held down to the end of the song.
    { std::mt19937 k(9); for (uint32_t s = 1; s <= 6; ++s) { int last = 0; for (double at = 2 + (k() % 100) / 50.; at < 90; at += .8 + (k() % 700) / 100.) { int a; do a = 1 + int(k() % 8); while (a == last); chosen.push_back({at, Mode(a)}); last = a; } run("keys", Mode::Auto, human, s % 2 ? .5 : 1., true, s); chosen.clear(); } }
    { auto v = human; v.resize(60); v.push_back({v.back().end() + .4, 9}); for (double d : {.5, 1.}) for (int m : {1, 2, 3, 5, 7}) run("long hold", Mode(m), v, d, false, 3); }
    { std::vector<Tap> v; double at = 1; for (int bar = 0; bar < 40; ++bar) { bool fast = bar % 3 != 2; for (int i = 0; i < (fast ? 16 : 5); ++i) { v.push_back({at, fast ? .045 : .12}); at += fast ? b / 4 : b * .8; } } // bars of sixteenths
      for (int m = 1; m <= 8; ++m) if (m != 7) for (double d : {.5, 1.}) run("spam", Mode(m), v, d, false); }
    flatDash = true; for (double d : {0., .5, 1.}) { run("ball dash", Mode::Ball, every(2, .5, 40), d); run("cube dash", Mode::Cube, every(2, .5, 40), d); run("auto dash", Mode::Auto, human, d); }
    wrongSize = true; for (double d : {0., .5, 1.}) run("spider size", Mode::Spider, human, d); wrongSize = false;
    nudge = 2; puts("-- with landing nudges"); for (double d : {0., .5, 1.}) { run("cube", Mode::Cube, human, d); run("robot", Mode::Robot, human, d); run("auto", Mode::Auto, human, d); } nudge = 0;
    puts("-- having learned from a level");
    { Reference q; q.id = "all"; q.name = "x"; q.at = .7f; std::vector<std::pair<int, float>> v; int ps[] = {13, 12, 660, 12, 111, 47, 745, 1331, 1933, 12}, os[] = {1330, 84, 1022, 36, 1330}; for (int i = 1; i < 80; ++i) { v.push_back({ps[i % 10], i * 300.f}); v.push_back({os[i % 5], i * 300.f + 100}); if (i % 9 == 0) v.push_back({i % 2 ? 203 : 202, i * 300.f + 50}); if (i % 6 == 0) v.push_back({i % 4 ? 101 : 99, i * 300.f + 60}); }
      measureLevel(levelText(v), q); library().add(q); nudge = 2; for (double d : {.5, .7, .9}) run("learned", Mode::Auto, human, d); nudge = 0; library() = {}; }
    puts("-- with the levels that come with the mod");
    if (FILE* f = fopen("resources/library.txt", "rb")) { std::string s(1 << 20, 0); s.resize(fread(s.data(), 1, s.size(), f)); fclose(f); CHECK(library().merge(s) == 7, "built-in library");
        nudge = 2; for (double d : {.6, .8, 1.}) { run("shipped", Mode::Auto, human, d); run("shipped8", Mode::Auto, every(.5, .05, 150), d); } nudge = 0; library() = {}; }
    puts("-- random seeds"); for (uint32_t s = 2; s < 42; ++s) { std::mt19937 q(s); std::vector<Tap> v; double at = .8;
        for (int i = 0; i < 120; ++i) { double d = q() % 6 == 0 ? .5 : .06; v.push_back({at, d}); at += d + .12 + (q() % 90) / 100.; }
        run("mix", Mode(s % 9), v, (s % 5) / 4., false, s); }
    for (auto& [d, v] : allWindows) { std::sort(v.begin(), v.end()); std::printf("difficulty %d: typical click window %.0f ms\n", d, v[v.size() / 2]); }
    CHECK(snags <= 2, "%d random patterns still had a snag", snags);
    std::printf("%d rebuilds, %d snags, longest way round %d, most second paths %d%%\n", retries, snags, worstSecret, worstPaths);
    std::puts(fails ? "FAILED" : "ALL PASSED"); return fails != 0;
}
