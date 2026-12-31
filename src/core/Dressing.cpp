#include "Dressing.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <set>

namespace love {
namespace {
constexpr int kGroundRow = int(kGround / kCell);

struct Shape { float hw, hh, dy; }; // half size, and how far it sits from its cell's centre
Shape shapeOf(int id) {
    switch (id) {
        case id::Spike: return {5, 9, 0};
        case id::SmallSpike: return {5, 6, -8};
        case id::Pit: return {13, 8, -7};
        case id::Slab: return {15, 7, 0};
        default: return {15, 15, 0};
    }
}

class Dresser {
public:
    Dresser(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Settings const& cfg)
        : m_live(live), m_rng(cfg.seed * 31u + 7u), m_d(std::clamp(cfg.difficulty, 0.0, 1.0)) {
        float before = path.empty() ? 0 : path.front().y;
        for (auto const& p : path) {
            // A spider teleport crosses everything in between: keep that clear as well.
            for (float d = p.y - before, k = 15; std::abs(d) > 45 && k < std::abs(d); k += 15) {
                auto mid = p;
                mid.y -= d > 0 ? k : -k;
                m_path[col(p.x)].push_back(mid);
            }
            before = p.y;
            m_path[col(p.x)].push_back(p);
            auto& c = m_cols[col(p.x)];
            c.lo = std::min(c.lo, p.y - p.half);
            c.hi = std::max(c.hi, p.y + p.half);
            (isFlying(p.mode) ? c.fly : c.surf) = true;
            c.flipped |= p.flipped;
            c.upright |= !p.flipped;
            c.mode = p.mode;
        }
        for (auto const& l : live) {
            if (l.id == id::Block || l.id == id::Slab) m_blocks.insert({col(l.x), col(l.y)});
            else m_reserved.push_back(l);
        }
        m_used = m_blocks;
    }

    std::vector<Put> run() {
        fillGaps();
        supports();
        flying();
        floorSpikes();
        ceilingSpikes();
        overhead();
        return std::move(m_out);
    }

private:
    struct Col {
        float lo = 1e9f, hi = -1e9f;
        bool fly = false, surf = false, flipped = false, upright = false;
        Mode mode = Mode::Cube;
    };
    using Cell = std::pair<int, int>;

    static int col(float x) { return int(std::floor(x / kCell)); }
    float mix(double easy, double hard) const { return float(easy + (hard - easy) * m_d); }
    int roll(int n) { return int(m_rng() % unsigned(n)); }
    Col const* at(int c) const { auto it = m_cols.find(c); return it == m_cols.end() ? nullptr : &it->second; }
    bool onFoot(int c) const { auto k = at(c); return k && k->surf && !k->fly; }
    bool inAir(int c) const { auto k = at(c); return k && k->fly && !k->surf; }

    // Is this box at least (mx, my) away from everywhere the player goes?
    bool clear(float x, float y, float hw, float hh, float mx, float my) const {
        for (int c = col(x - hw - mx - 16); c <= col(x + hw + mx + 16); ++c) {
            auto it = m_path.find(c);
            if (it == m_path.end()) continue;
            for (auto const& p : it->second)
                if (std::abs(p.x - x) < hw + p.half + mx && std::abs(p.y - y) < hh + p.half + my) return false;
        }
        return true;
    }
    bool reserved(float x, float y, float hw, float hh) const {
        for (auto const& o : m_reserved) {
            bool orb = o.id == id::OrbYellow || o.id == id::OrbPink || o.id == id::OrbRed || o.id == id::OrbBlue
                || o.id == id::OrbBlack || o.id == id::OrbDash || o.id == id::OrbGreen;
            bool pad = o.id == id::PadYellow || o.id == id::PadPink || o.id == id::PadRed;
            if (std::abs(o.x - x) < hw + 17 && std::abs(o.y - y) < hh + (orb ? 17 : pad ? 14 : 44)) return true;
        }
        return false;
    }
    bool fits(int id, int c, int r, float mx, float my, bool down = false) const {
        if (m_used.contains({c, r}) || r < kGroundRow) return false;
        auto s = shapeOf(id);
        float x = c * kCell + 15, y = r * kCell + 15 + (down ? -s.dy : s.dy);
        return clear(x, y, s.hw, s.hh, mx, my) && !reserved(x, y, s.hw, s.hh);
    }
    bool block(int c, int r, float m = 3) {
        if (!fits(id::Block, c, r, m, m)) return false;
        m_used.insert({c, r});
        m_blocks.insert({c, r});
        m_out.push_back({id::Block, c * kCell + 15, r * kCell + 15});
        return true;
    }
    bool spike(int id, int c, int r, bool down = false) {
        if (!fits(id, c, r, mix(9, 3), mix(9, 2), down)) return false;
        m_used.insert({c, r});
        m_out.push_back({id, c * kCell + 15, r * kCell + 15, down ? 180.f : 0.f, false, true});
        return true;
    }
    bool saw(int size, float x, float y) {
        float rad = id::SawRadius[size];
        if (!clear(x, y, rad, rad, 2, mix(9, 3)) || reserved(x, y, rad, rad)) return false;
        m_out.push_back({id::Saw[size], x, y});
        return true;
    }
    // Row of open space directly above the solid thing under the player.
    int floorRow(int c) const {
        int r = col(at(c)->lo + 2);
        while (r > kGroundRow && !m_blocks.contains({c, r - 1})) --r;
        return std::max(r, kGroundRow);
    }

    template <class F> void runs(F&& f) { // horizontal strips of blocks: f(row, from, to)
        std::vector<Cell> cells;
        for (auto [c, r] : m_blocks) cells.push_back({r, c});
        std::sort(cells.begin(), cells.end());
        for (size_t i = 0; i < cells.size();) {
            size_t j = i;
            while (j + 1 < cells.size() && cells[j + 1].first == cells[i].first && cells[j + 1].second == cells[j].second + 1) ++j;
            f(cells[i].first, cells[i].second, cells[j].second);
            i = j + 1;
        }
    }

    // Join some platforms, so there's a floor to jump over spikes on instead of only gaps.
    void fillGaps() {
        int row = -1, end = 0;
        std::vector<std::array<int, 3>> joins;
        runs([&](int r, int a, int b) {
            if (r == row && a - end <= 7 && roll(100) < 55) joins.push_back({r, end + 1, a - 1});
            row = r;
            end = b;
        });
        for (auto [r, a, b] : joins)
            for (int c = a; c <= b; ++c) if (onFoot(c)) block(c, r, 1);
    }

    // Give platforms some body: solid ground, pillars, thicker slabs, or left floating.
    void supports() {
        std::vector<std::array<int, 3>> strips;
        runs([&](int r, int a, int b) { strips.push_back({r, a, b}); });
        for (auto [r, a, b] : strips) {
            auto k = at((a + b) / 2);
            if (!k || !k->surf) continue;
            bool roof = k->lo < r * kCell + 15;
            int style = roll(4), tall = r - kGroundRow;
            if (roof) {
                for (int up = 1; up <= style; ++up) for (int c = a; c <= b; ++c) block(c, r + up);
                continue;
            }
            for (int c = a; c <= b; ++c) {
                bool leg = c == a || c == b || (c - a) % 4 == 2;
                if (style == 0 || (style == 2 && !leg)) continue;
                int down = style == 1 && tall > 5 ? 2 : style == 3 ? 1 : tall;
                for (int i = 1; i <= down && r - i >= kGroundRow; ++i) if (!block(c, r - i)) break;
            }
        }
    }

    void flying() {
        std::vector<int> cols;
        for (auto const& [c, k] : m_cols) if (inAir(c)) cols.push_back(c);
        std::map<int, Cell> gap;
        struct Part { int a, b, motif; };
        std::vector<Part> parts;
        int last = -1;
        for (size_t i = 0; i < cols.size();) {
            size_t j = i, len = size_t(9 + roll(7));
            while (j + 1 < cols.size() && cols[j + 1] == cols[j] + 1 && j - i + 1 < len) ++j;
            int motif = roll(4);
            if (motif == last) motif = (motif + 1) % 4;
            last = motif;
            parts.push_back({cols[i], cols[j], motif});
            for (size_t n = i; n <= j; ++n) {
                auto const& k = m_cols[cols[n]];
                float m = k.mode == Mode::Wave ? mix(48, 20) : k.mode == Mode::Ufo ? mix(66, 36) : mix(60, 30);
                if (motif >= 2) m += 32; // room for what goes on the walls
                gap[cols[n]] = {std::max(kGroundRow, int(std::floor((k.lo - m) / kCell))), int(std::ceil((k.hi + m) / kCell))};
            }
            i = j + 1;
        }
        for (auto const& p : parts) {
            int const step = 4 + roll(3);
            for (int c = p.a; c <= p.b; ++c) {
                auto [f, g] = gap[c];
                if (p.motif == 1) { // gates to thread
                    if ((c - p.a) % step != step / 2) continue;
                    for (int r = f - 1; r >= kGroundRow; --r) if (!block(c, r)) break;
                    for (int r = g; r < g + 5; ++r) if (!block(c, r)) break;
                    spike(id::Spike, c, f);
                    spike(id::Spike, c, g - 1, true);
                    continue;
                }
                int low = f, high = g;
                for (int k : {-1, 1}) if (auto it = gap.find(c + k); it != gap.end()) {
                    low = std::min(low, it->second.first);
                    high = std::max(high, it->second.second);
                }
                for (int r = std::min(low, f - 1); r < f; ++r) block(c, r);
                for (int r = g; r <= std::max(high - 1, g); ++r) block(c, r);
                auto next = gap.find(c + 1), prev = gap.find(c - 1);
                if (p.motif == 0 && m_cols[c].mode == Mode::Wave) { // smooth the steps
                    auto slope = [&](int r, bool roof, bool flip) {
                        if (!fits(id::Block, c, r, 1, 1)) return;
                        m_used.insert({c, r});
                        m_out.push_back({id::Slope, c * kCell + 15, r * kCell + 15, roof ? 180.f : 0.f, flip});
                    };
                    if (next != gap.end() && next->second.first == f + 1) slope(f, false, false);
                    else if (prev != gap.end() && prev->second.first == f + 1) slope(f, false, true);
                    if (prev != gap.end() && prev->second.second == g - 1) slope(g - 1, true, false);
                    else if (next != gap.end() && next->second.second == g - 1) slope(g - 1, true, true);
                } else if (p.motif == 0) {
                    if ((c - p.a) % 4 == 1) spike(id::Spike, c, f);
                    if ((c - p.a) % 4 == 3) spike(id::Spike, c, g - 1, true);
                } else if (p.motif == 2) {
                    if ((c - p.a) % 4 != 2) continue;
                    bool top = (c - p.a) / 4 % 2 == 1;
                    int size = 1 + roll(2);
                    float reach = id::SawRadius[size] + mix(16, 7);
                    saw(size, c * kCell + 15, top ? m_cols[c].hi + reach : std::max(kGround, m_cols[c].lo - reach));
                } else {
                    spike((c - p.a) % 3 == 1 ? id::SmallSpike : id::Spike, c, f);
                    spike((c - p.a) % 3 == 2 ? id::SmallSpike : id::Spike, c, g - 1, true);
                }
            }
        }
    }

    void floorSpikes() {
        std::vector<Cell> open; // columns the player is safely above, with the row to stand on
        for (auto const& [c, k] : m_cols) {
            if (!onFoot(c)) continue;
            int r = floorRow(c);
            float mx = mix(9, 3), my = mix(9, 2);
            if (fits(id::Spike, c, r, mx, my) || fits(id::SmallSpike, c, r, mx, my)) open.push_back({c, r});
        }
        auto stand = [&](int kind, Cell at) { if (!spike(kind, at.first, at.second)) spike(id::SmallSpike, at.first, at.second); };
        for (size_t i = 0; i < open.size();) {
            size_t j = i;
            while (j + 1 < open.size() && open[j + 1] == Cell{open[j].first + 1, open[i].second}) ++j;
            int const n = int(j - i + 1), style = roll(4);
            for (int k = 0; k < n; ++k) {
                Cell c = open[i + size_t(k)];
                if (n <= 2) stand(id::Spike, c);
                else if (n == 3) stand(k != 1 && style < 3 ? id::SmallSpike : id::Spike, c);
                else if (style == 0) stand(id::Pit, c);
                else if (style == 1) stand(k % 4 == 1 || k % 4 == 2 ? id::Spike : id::SmallSpike, c);
                else if (style == 2 && k % 4 == 2 && saw(1 + roll(2), c.first * kCell + 15, c.second * kCell)) m_used.insert(c);
                else if (style == 3 && k % 3 == 1) { // little towers with a spike on top
                    int h = 0, want = 1 + roll(3);
                    while (h < want && fits(id::Block, c.first, c.second + h, 6, 26) && block(c.first, c.second + h)) ++h;
                    stand(id::Spike, {c.first, c.second + h});
                } else stand(style == 3 ? id::SmallSpike : id::Spike, c);
            }
            i = j + 1;
        }
    }

    // The same idea for upside-down stretches: the "floor" is above.
    void ceilingSpikes() {
        int row = -1, seen = -100;
        for (auto const& [c, k] : m_cols) {
            if (!onFoot(c) || !k.flipped || k.upright) continue;
            int r = col(k.hi - 2);
            for (int i = 0; i < 9 && !m_blocks.contains({c, r + 1}); ++i) ++r;
            if (m_blocks.contains({c, r + 1})) { row = r; seen = c; }
            else if (c - seen <= 9 && row >= 0) { // carry the ceiling on over the gap
                r = row;
                if (!block(c, r + 1)) continue;
            } else continue;
            if (!spike(c % 3 ? id::Spike : id::SmallSpike, c, r, true)) spike(id::SmallSpike, c, r, true);
        }
    }

    // Things hanging over jumps, so jumping at the wrong time hurts too.
    void overhead() {
        std::vector<int> cols;
        for (auto const& [c, k] : m_cols) if (onFoot(c) && !k.flipped) cols.push_back(c);
        for (size_t i = 0; i < cols.size();) {
            size_t j = i, len = size_t(6 + roll(6));
            while (j + 1 < cols.size() && cols[j + 1] == cols[j] + 1 && j - i + 1 < len) ++j;
            float top = 0;
            for (size_t n = i; n <= j; ++n) top = std::max(top, m_cols[cols[n]].hi);
            int const style = roll(5), row = int(std::ceil((top + mix(34, 12)) / kCell));
            if (j - i >= 3 && row < kGroundRow + 13) for (size_t n = i; n <= j; ++n) {
                int c = cols[n], k = int(n - i);
                if (style <= 1) {
                    if (block(c, row) && (style == 0 ? k % 3 == 1 : k % 4 < 2)) spike(k % 2 ? id::Spike : id::SmallSpike, c, row - 1, true);
                } else if (style == 2 && k % 4 == 1) { // pillars from above, following the jump
                    int r = int(std::ceil((m_cols[c].hi + mix(40, 18)) / kCell));
                    int from = r;
                    while (r < from + 4 && block(c, r)) ++r;
                    if (r > from) spike(id::Spike, c, from - 1, true);
                } else if (style == 3 && k % 5 == 2)
                    saw(roll(3), c * kCell + 15, m_cols[c].hi + id::SawRadius[2] + mix(26, 10));
            }
            i = j + 1 + size_t(roll(5));
        }
    }

    std::vector<Put> const& m_live;
    std::vector<Put> m_reserved, m_out;
    std::map<int, std::vector<PlayerSample>> m_path;
    std::map<int, Col> m_cols;
    std::set<Cell> m_used, m_blocks;
    std::mt19937 m_rng;
    double m_d;
};
}

std::vector<Put> dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Settings const& cfg) {
    return Dresser(path, live, cfg).run();
}

size_t cull(std::vector<Put>& pieces, std::vector<Point> const& hits) {
    size_t before = pieces.size();
    std::erase_if(pieces, [&](Put const& p) {
        float reach = 34;
        for (int i = 0; i < 3; ++i) if (p.id == id::Saw[i]) reach = id::SawRadius[i] + 19;
        return std::any_of(hits.begin(), hits.end(), [&](Point const& h) {
            return std::abs(h.x - p.x) < reach && std::abs(h.y - p.y) < reach;
        });
    });
    return before - pieces.size();
}
}
