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
    Dresser(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Timeline const& line, Settings const& cfg)
        : m_seed(cfg.seed), m_rng(cfg.seed * 31u + 7u), m_d(std::clamp(cfg.difficulty, 0.0, 1.0)) {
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
            c.phrase = int(std::floor((p.t - line.origin) / (line.beat * 8)));
        }
        for (auto const& l : live) if (l.id == id::Slab) m_live.push_back(l);
        for (auto const& l : live) {
            if (l.id == id::Block || l.id == id::Slab) m_blocks.insert({col(l.x), col(l.y)});
            else m_reserved.push_back(l);
        }
        m_used = m_blocks;
    }

    std::vector<Put> run() {
        fillGaps();
        onFootSpikes(false);
        onFootSpikes(true);
        frameLines();
        supports();
        waves();
        structures();
        frame();
        seal();
        partitions();
        return std::move(m_out);
    }

private:
    struct Col {
        float lo = 1e9f, hi = -1e9f;
        bool fly = false, surf = false, flipped = false, upright = false;
        Mode mode = Mode::Cube;
        int phrase = 0;
    };
    using Cell = std::pair<int, int>;

    static int col(float x) { return int(std::floor(x / kCell)); }
    float mix(double easy, double hard) const { return float(easy + (hard - easy) * m_d); }
    // The idea in force at this column. Same salt, same phrase letter: same answer.
    int idea(int c, int salt, int n) const {
        auto k = at(c);
        return k ? phraseChoice(m_seed, k->phrase, salt + 100 * int(k->mode), n) : 0;
    }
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
    bool saw(int size, float x, float y, float scale = 1) {
        float rad = id::SawRadius[size] * scale;
        if (!clear(x, y, rad, rad, 2, mix(9, 3)) || reserved(x, y, rad, rad)) return false;
        m_out.push_back({id::Saw[size], x, y, 0, false, false, scale});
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
            if (r == row && a - end <= 7 && idea(a, 1, 5) < 3) joins.push_back({r, end + 1, a - 1});
            row = r;
            end = b;
        });
        for (auto [r, a, b] : joins)
            for (int c = a; c <= b; ++c) if (onFoot(c)) block(c, r, 1);
    }

    // A solid mass growing away from the player: it starts at row r as wide as a..b, widens
    // unevenly, then stands on legs. dir is the way it grows, -1 down or +1 up.
    void mass(int a, int b, int r, int dir, int deep, int legs, bool trim) {
        int l = a, w = b;
        for (int i = 0; i < deep; ++i, r += dir) {
            for (int c = l; c <= w; ++c) {
                if (i > 0 && c > l && c < w && roll(100) < 14) continue; // a few holes
                block(c, r);
            }
            int const nl = l - (roll(100) < 45), nw = w + (roll(100) < 45);
            if (trim) { // slopes on the shoulders
                if (nl < l) shoulder(l - 1, r, dir, false);
                if (nw > w) shoulder(w + 1, r, dir, true);
            }
            l = nl; w = nw;
        }
        if (w - l < 2) legs += 1;
        for (int i = 0; i < legs; ++i, r += dir) {
            block(l, r);
            if (w > l) block(w, r);
            if (w - l > 5) block((l + w) / 2, r);
        }
    }
    void shoulder(int c, int r, int dir, bool right) {
        if (!fits(id::Block, c, r, 3, 3)) return;
        m_used.insert({c, r});
        // Body away from the player: floor pieces fall off to the sides, roof pieces mirror that.
        m_out.push_back({id::Slope, c * kCell + 15, r * kCell + 15, dir > 0 ? 180.f : 0.f, dir > 0 ? !right : right});
    }

    // What the player stands on is the top of something, not a floating strip.
    void supports() {
        std::vector<std::array<int, 3>> strips;
        runs([&](int r, int a, int b) { strips.push_back({r, a, b}); });
        for (auto [r, a, b] : strips) {
            auto k = at((a + b) / 2);
            if (!k) continue;
            bool const roof = k->lo < r * kCell + 15;
            int const style = idea((a + b) / 2, 2, 5);
            bool thin = false;
            for (auto const& l : m_live) if (l.id == id::Slab && col(l.x) == a && col(l.y) == r) thin = true;
            if (style == 0 || thin) continue; // left floating
            // A long strip gets a narrower body under its middle.
            int const pad = b - a > 7 ? 1 + roll(2) : 0;
            mass(a + pad, b - pad, r + (roof ? 1 : -1), roof ? 1 : -1, 1 + roll(3), 2 + roll(4), style >= 3);
        }
    }

    // ---- flying ----
    // Walls are drawn as a line of grid heights, one per column edge, that never moves more than
    // one cell at a time. Level parts become blocks and steps become slopes.
    std::map<int, int> wall(int a, int b, bool roof, float margin, int reach) const {
        std::map<int, int> h;
        for (int e = a - 1; e <= b + 2; ++e) {
            float edge = e * kCell, ext = roof ? -1e9f : 1e9f;
            for (int c = e - 1 - reach; c <= e + reach; ++c) if (auto it = m_path.find(c); it != m_path.end())
                for (auto const& p : it->second) if (std::abs(p.x - edge) <= 13 + reach * kCell)
                    ext = roof ? std::max(ext, p.y + half(p)) : std::min(ext, p.y - half(p));
            if (std::abs(ext) > 1e8f) continue;
            h[e] = roof ? int(std::ceil((ext + margin) / kCell)) : std::max(kGroundRow, int(std::floor((ext - margin) / kCell)));
        }
        for (int pass = 0; pass < 2; ++pass) { // forwards, then back
            int last = 0; bool any = false;
            auto ease = [&](int& v) {
                if (any) v = roof ? std::max(v, last - 1) : std::min(v, last + 1);
                last = v; any = true;
            };
            if (!pass) for (auto& [e, v] : h) ease(v);
            else for (auto it = h.rbegin(); it != h.rend(); ++it) ease(it->second);
        }
        return h;
    }
    static float half(PlayerSample const& p) { return p.mode == Mode::Wave ? p.half / 3 : p.half; }

    // Does the player stay clear of a sloped edge running from y0 to y1 across this column?
    bool slopeClear(int c, float y0, float y1, bool roof, float m) const {
        for (int k = c - 1; k <= c + 1; ++k) if (auto it = m_path.find(k); it != m_path.end())
            for (auto const& p : it->second) {
                float r = half(p), from = p.x - r - c * kCell, to = p.x + r - c * kCell;
                if (to < 0 || from > kCell) continue;
                for (float at : {std::clamp(from, 0.f, kCell), std::clamp(to, 0.f, kCell)}) {
                    float edge = y0 + (y1 - y0) * at / kCell;
                    if (roof ? p.y + r + m > edge : p.y - r - m < edge) return false;
                }
            }
        return true;
    }
    // One column of wall, `deep` cells thick. Returns false if it wouldn't fit.
    bool piece(std::map<int, int> const& h, int c, bool roof, int deep, int stop = -1) {
        auto a = h.find(c), b = h.find(c + 1);
        if (a == h.end() || b == h.end()) return false;
        int const l = a->second, r = b->second;
        if (!slopeClear(c, l * kCell, r * kCell, roof, 3)) return false;
        int row; // first full cell behind the edge
        if (l == r) row = roof ? l : l - 1;
        else {
            int cell = std::min(l, r);
            row = roof ? cell + 1 : cell - 1;
            float x = c * kCell + 15, y = cell * kCell + 15;
            if (cell < kGroundRow || m_used.contains({c, cell}) || reserved(x, y, 15, 15)) return false;
            m_used.insert({c, cell});
            // The plain slope rises to the right with its body underneath.
            m_out.push_back({id::Slope, x, y, roof ? 180.f : 0.f, r < l});
        }
        for (int i = 0; i < deep; ++i) {
            int at = roof ? row + i : row - i;
            if (at < kGroundRow || (stop >= 0 && (roof ? at > stop : at < stop))) break;
            if (m_used.contains({c, at}) || reserved(c * kCell + 15, at * kCell + 15, 15, 15)) break;
            if (!clear(c * kCell + 15, at * kCell + 15, 15, 15, -10, 1)) break;
            m_used.insert({c, at});
            m_blocks.insert({c, at});
            m_out.push_back({id::Block, c * kCell + 15, at * kCell + 15});
        }
        return true;
    }

    struct Turn { int c; float y; bool peak; };
    std::vector<Turn> turns(int a, int b) const { // where the flight changes direction
        std::vector<Turn> out;
        for (int c = a; c <= b; ++c) {
            auto k = at(c);
            if (!k) continue;
            bool top = true, bottom = true;
            for (int d = -2; d <= 2; ++d) if (auto n = at(c + d)) {
                top &= n->hi <= k->hi + .01f;
                bottom &= n->lo >= k->lo - .01f;
            }
            if (top == bottom) continue;
            if (!out.empty() && c - out.back().c < 3 && out.back().peak == top) continue;
            out.push_back({c, top ? k->hi : k->lo, top});
        }
        return out;
    }
    // A wedge tucked into the inside of a turn: under a peak, or over a dip.
    void wedge(Turn const& t, std::map<int, int> const& h, int size) {
        bool const roof = !t.peak;
        auto tip = h.find(t.c);
        if (tip == h.end()) return;
        int base = roof ? tip->second + size - 1 : std::max(kGroundRow, tip->second - size);
        if (!roof && base <= kGroundRow + 2) base = kGroundRow; // close enough to stand on the ground
        for (int c = t.c - size; c <= t.c + size; ++c) {
            auto a = h.find(c), b = h.find(c + 1);
            if (a == h.end() || b == h.end()) continue;
            int inner = roof ? std::min(a->second, b->second) : std::max(a->second, b->second);
            if (roof ? inner > base : inner <= base) continue;
            piece(h, c, roof, 12, base);
        }
    }
    void waves() {
        std::vector<int> cols;
        for (auto const& [c, k] : m_cols) if (inAir(c) && k.mode == Mode::Wave) cols.push_back(c);
        for (size_t i = 0; i < cols.size();) {
            size_t j = i;
            while (j + 1 < cols.size() && cols[j + 1] == cols[j] + 1 && m_cols[cols[j + 1]].phrase == m_cols[cols[i]].phrase) ++j;
            wave(cols[i], cols[j]);
            i = j + 1;
        }
    }

    void wave(int a, int b) {
        float const m = mix(44, 14);
        auto floor = wall(a, b, false, m, 0), roof = wall(a, b, true, m, 0);
        auto const bends = turns(a, b);
        auto line = [&](std::map<int, int> const& h, bool up, int deep) {
            for (int c = a; c <= b; ++c) piece(h, c, up, deep);
        };
        int const idea_ = idea(a, 3, 5), size = 2 + idea(a, 4, 3);
        switch (idea_) {
            case 0: // a proper slope corridor
                line(floor, false, 2);
                line(roof, true, 2);
                break;
            case 1: // open air, with a wedge inside every turn
                for (auto const& t : bends) wedge(t, t.peak ? floor : roof, size);
                break;
            case 2: // slopes below, wedges hanging above
                line(floor, false, 3);
                for (auto const& t : bends) if (!t.peak) wedge(t, roof, size);
                break;
            case 3: // the other way up
                line(roof, true, 3);
                for (auto const& t : bends) if (t.peak) wedge(t, floor, size);
                break;
            default: { // wedges, with a spiked block or a saw at every third turn to cut close to
                int n = 0;
                for (auto const& t : bends) {
                    float const reach = 22 + mix(26, 10);
                    if (++n % 3 == 0 && saw(1, t.c * kCell + 15, t.peak ? t.y - 2 * half({}) - reach : t.y + 2 * half({}) + reach)) continue;
                    wedge(t, t.peak ? floor : roof, size);
                    if (n % 3 == 1) { // and something outside the turn, so overshooting hurts
                        int r = t.peak ? int(std::ceil((t.y + mix(50, 24)) / kCell)) : int(std::floor((t.y - mix(50, 24)) / kCell)) - 1;
                        if (r > kGroundRow && block(t.c, r)) spike(id::Spike, t.c, t.peak ? r - 1 : r + 1, t.peak);
                    }
                }
            }
        }
    }

    // Where the lane ends on either side. Everything behind this line is out of bounds.
    void frameLines() {
        if (m_cols.empty()) return;
        int const a = m_cols.begin()->first, b = m_cols.rbegin()->first;
        float const m = mix(150, 76);
        m_floor = wall(a, b, false, m, 3);
        m_roof = wall(a, b, true, m, 3);
    }
    // The frame's row on one side of a column, or -1.
    int frameRow(int c, bool below) const {
        auto const& h = below ? m_floor : m_roof;
        auto it = h.find(c);
        if (it == h.end()) return -1;
        return below ? std::max(kGroundRow, it->second - 1) : it->second;
    }

    // Something at every turn, joined on to the frame so there's no way round the back.
    void structures() {
        if (m_cols.empty()) return;
        int const a = m_cols.begin()->first, b = m_cols.rbegin()->first;
        float const m = mix(52, 13);
        auto floor = wall(a, b, false, m, 1), roof = wall(a, b, true, m, 1);
        auto real = turns(a, b);
        size_t next = 0;
        bool side = false;
        int const every = m_d < .34 ? 11 : m_d < .67 ? 8 : 6;
        int lastBelow = a, lastAbove = a, n = 0;
        for (int c = a + 4, prev = a; c <= b - 1; ++c) {
            while (next < real.size() && real[next].c < c) ++next;
            bool peak;
            if (next < real.size() && real[next].c == c && c - prev >= 3) peak = real[next].peak;
            else if (c - prev >= every && !(next < real.size() && real[next].c - c < 3)) peak = side = !side;
            else continue;
            auto k = at(c);
            if (!k) continue;
            int const gap = c - prev;
            prev = c;
            ++n;
            // Two shapes per phrase, one for each side, and a third that drops in now and then.
            auto kindFor = [&](bool below) { return n % 4 == 0 ? idea(c, 13, kShapes) : idea(c, below ? 5 : 9, kShapes); };
            if (k->mode == Mode::Wave && !k->surf) { if (gap > 4) floatingSaw(c - gap / 2, !peak); continue; }
            auto place = [&](int at, bool below) {
                build(at, below, below ? floor : roof, kindFor(below));
                (below ? lastBelow : lastAbove) = at;
            };
            place(c, peak);
            int const other = peak ? lastAbove : lastBelow;
            if (c - other >= every + 2 || roll(100) < 25 + int(35 * m_d)) place(c + roll(3) - 1, !peak);
            if (gap >= 5 && roll(100) < 70) floatingSaw(c - gap / 2, roll(2));
        }
    }

    // Shapes are drawn row by row starting at the end next to the player:
    //   # block   / \ slopes   ^ spike pointing at the player   < > spikes out of the sides
    //   o small saw   = thin slab   . nothing
    static constexpr int kShapes = 12;
    static std::vector<char const*> const& drawing(int kind) {
        static std::vector<char const*> const all[kShapes] = {
            {"..^..", "..#..", ".###.", "#####", "#...#", "#...#"},  // table on legs
            {"^...^", "#...#", "#...#", "#####", ".###.", "..#.."},  // two horns
            {"^....", "#....", "##...", "###..", "####.", "#...."},  // staircase
            {".^.^.", "#####", "..#..", "..#..", ".###.", "#####"},  // anchor
            {"..^..", ".###.", ".#o#.", ".###.", "..#..", "..#.."},  // box with a saw inside
            {"./#\\.", "/###\\", "\\###/", ".\\#/.", "..#..", "..#.."}, // diamond
            {"^.^.^", "#.#.#", "#.#.#", "#...#", "#####", "..#.."},  // comb
            {"..^..", "..#..", "#####", "..#..", "..#..", ".###."},  // cross
            {".^...", ".##..", "..##.", ".##..", "..##.", ".##.."},  // zigzag
            {".===.", "..#..", ".===.", "..#..", ".===.", "..#.."},  // stacked slabs
            {"..^..", ".<#>.", "..#..", ".<#>.", "..#..", ".<#>."},  // thorny pole
            {".^^^.", ".###.", "/###\\", "#.#.#", "#.#.#", "#...#"},  // crown
        };
        return all[kind];
    }
    void build(int c, bool below, std::map<int, int> const& h, int kind) {
        auto edge = h.find(c);
        if (edge == h.end()) return;
        int const dir = below ? -1 : 1, first = below ? edge->second : edge->second - 1;
        int const stop = frameRow(c, below);
        bool const mirror = roll(2);
        auto const& rows = drawing(kind);
        std::set<int> cols; // what the last row stood on, to carry through to the frame
        int r = first;
        for (size_t i = 0; i < rows.size(); ++i, r += dir) {
            if (stop >= 0 && (below ? r < stop : r > stop)) return;
            std::set<int> here;
            for (int k = 0; k < 5; ++k) {
                char ch = rows[i][mirror ? 4 - k : k];
                if (mirror) ch = ch == '/' ? '\\' : ch == '\\' ? '/' : ch == '<' ? '>' : ch == '>' ? '<' : ch;
                int const x = c + k - 2;
                switch (ch) {
                    case '#': if (block(x, r)) here.insert(x); break;
                    case '^': spike(id::Spike, x, r, !below); break;
                    case '<': case '>': sideSpike(x, r, ch == '<'); break;
                    case '/': case '\\': {
                        // Upper rows of a drawing slope away from the player, lower ones back in.
                        bool const outer = i < rows.size() / 3;
                        if (outer) shoulder(x, r, dir, ch == '\\');
                        else shoulder(x, r, -dir, ch == '/');
                        break;
                    }
                    case 'o': saw(0, x * kCell + 15, r * kCell + 15); m_used.insert({x, r}); break;
                    case '=': {
                        float const y = r * kCell + 15;
                        if (m_used.contains({x, r}) || r < kGroundRow || !clear(x * kCell + 15, y, 15, 7, 3, 3) || reserved(x * kCell + 15, y, 15, 7)) break;
                        m_used.insert({x, r});
                        m_blocks.insert({x, r});
                        m_out.push_back({id::Slab, x * kCell + 15, y});
                        here.insert(x);
                    }
                }
            }
            if (!here.empty()) cols = here;
        }
        if (stop < 0 || cols.empty()) return;
        std::set<int> const legs = cols.size() > 2 ? std::set<int>{*cols.begin(), *cols.rbegin()} : cols;
        for (; below ? r >= stop : r <= stop; r += dir) for (int x : legs) block(x, r);
    }
    void sideSpike(int c, int r, bool left) {
        if (!fits(id::Spike, c, r, mix(9, 3), mix(9, 2))) return;
        m_used.insert({c, r});
        m_out.push_back({id::Spike, c * kCell + 15, r * kCell + 15, left ? -90.f : 90.f, false, true});
    }
    void floatingSaw(int c, bool below) {
        auto k = at(c);
        if (!k) return;
        int const pick = roll(20), size = pick < 8 ? 0 : pick < 14 ? 1 : 2;
        float const scale = pick >= 18 ? 1.5f : 1.f, rad = id::SawRadius[size] * scale;
        float const reach = rad + mix(30, 9) + 4, x = c * kCell + 15, y = below ? k->lo - reach : k->hi + reach;
        if (y - rad < kGround) return;
        int const n = int(std::ceil(rad / kCell));
        for (int dc = -n; dc <= n; ++dc) for (int dr = -n; dr <= n; ++dr) if (m_used.contains({c + dc, col(y) + dr})) return;
        if (saw(size, x, y, scale)) m_used.insert({c, col(y)});
    }

    // The edge of the playable space. Always closed, but not always the same thing.
    void frame() {
        for (auto const& [c, k] : m_cols) {
            int const style = idea(c, 8, 6);
            for (bool below : {true, false}) {
                int const r = frameRow(c, below), out = below ? -1 : 1;
                if (r < 0) continue;
                if (!below && c < m_cols.begin()->first + 12) continue; // the run-up at the very start
                switch (style) {
                    case 0: spike(id::Pit, c, r, !below); break;
                    case 1: spike(id::Spike, c, r, !below); break;
                    case 2: if (block(c, r) && c % 2) spike(id::SmallSpike, c, r - out, !below); break;
                    case 3:
                        if (c % 3 == 0 && saw(1, c * kCell + 15, r * kCell + 15)) m_used.insert({c, r});
                        else spike(id::Pit, c, r, !below);
                        break;
                    case 4: if (block(c, r) && c % 4 < 2) spike(id::Spike, c, r - out, !below); break;
                    default: spike(c % 3 ? id::SmallSpike : id::Spike, c, r, !below);
                }
                // Whatever got in the way of that, the line itself has to hold.
                for (int q = r; !m_used.contains({c, q}) && q >= kGroundRow && q < r + 8 && q > r - 8; q += out) {
                    if (!clear(c * kCell + 15, q * kCell + 15, 15, 15, 3, 3)) continue;
                    m_used.insert({c, q});
                    m_blocks.insert({c, q});
                    m_out.push_back({id::Block, c * kCell + 15, q * kCell + 15});
                    break;
                }
            }
        }
    }

    // No long open strip beside the path either: every so often something reaches in from the edge.
    void partitions() {
        int const most = m_d < .34 ? 12 : 9;
        for (bool below : {true, false}) {
            int const out = below ? -1 : 1;
            int since = 0;
            for (auto const& [c, k] : m_cols) {
                int const end = frameRow(c, below);
                if (end < 0) continue;
                int const edge = col(below ? k.lo : k.hi);
                int first = edge;
                while (first != end + out && !m_used.contains({c, first}) && (below ? first > end : first < end)) first += out;
                bool shut = std::abs(first - edge) <= 3;
                for (int q = first; shut && q != end + out && (below ? q >= end : q <= end); q += out) shut = m_used.contains({c, q});
                if (shut) { since = 0; continue; }
                if (++since < most) continue;
                float const m = mix(44, 14);
                int r = edge;
                while (r != end + out && (below ? r > end : r < end) && !fits(id::Block, c, r, 4, m)) r += out;
                if (std::abs(r - edge) > 3) continue; // no good spot in this column, try the next
                int const tip = r;
                for (; below ? r >= end : r <= end; r += out) block(c, r);
                spike(id::Spike, c, tip - out, !below);
                since = 0;
            }
        }
    }

    // Close the space behind anything that isn't joined on, so nobody can sneak round it.
    void seal() {
        for (bool below : {true, false}) {
            int since = 100;
            for (auto const& [c, k] : m_cols) {
                int const end = frameRow(c, below), out = below ? -1 : 1;
                ++since;
                if (end < 0) continue;
                int r = col(below ? k.lo : k.hi);
                while (r != end + out && !m_blocks.contains({c, r}) && (below ? r > end : r < end)) r += out;
                if (!m_blocks.contains({c, r})) { since = 100; continue; } // open all the way: that's the lane itself
                bool hollow = false;
                for (int q = r; q != end + out; q += out) hollow |= !m_used.contains({c, q});
                if (!hollow) { since = 0; continue; }
                if (since < 4) continue;
                for (int q = r; q != end + out; q += out) block(c, q);
                since = 0;
            }
        }
    }

    // ---- on foot ----
    void onFootSpikes(bool above) {
        std::vector<Cell> open; // columns the player is safely clear of, with the row spikes sit in
        int row = -1, seen = -100;
        for (auto const& [c, k] : m_cols) {
            if (!onFoot(c) || (above ? !k.flipped || k.upright : k.flipped && !k.upright)) continue;
            int r;
            if (above) {
                r = col(k.hi - 2);
                for (int i = 0; i < 9 && !m_blocks.contains({c, r + 1}); ++i) ++r;
                if (m_blocks.contains({c, r + 1})) { row = r; seen = c; }
                else if (c - seen <= 9 && row >= 0 && block(c, row + 1)) r = row; // carry the ceiling over the gap
                else continue;
            } else {
                r = floorRow(c);
                if (k.lo - r * kCell > kCell * 5) continue; // far below: the frame handles that
            }
            if (fits(id::Spike, c, r, mix(9, 3), mix(9, 2), above)) open.push_back({c, r});
        }
        for (size_t i = 0; i < open.size();) {
            size_t j = i;
            while (j + 1 < open.size() && open[j + 1] == Cell{open[j].first + 1, open[i].second}) ++j;
            int const n = int(j - i + 1), first = open[i].first, r = open[i].second;
            int const style = idea(first, 6, 5);
            if (n <= 3) { // under a jump
                int const most = m_d < .34 ? 1 : m_d < .67 ? 2 : 3, use = std::min(n, most), skip = (n - use) / 2;
                for (int k = skip; k < skip + use; ++k) spike(id::Spike, first + k, r, above);
            } else if (!above && r == kGroundRow && (n >= 9 || style < 2)) { // a pit below the platforms
                for (int k = 0; k < n; ++k) spike(id::Pit, first + k, r);
            } else if (!above && style == 2 && n >= 6) { // saws half sunk in the floor
                for (int k = 1; k + 1 < n; k += 4) if (saw(1, (first + k) * kCell + 15, r * kCell)) for (int q = -1; q <= 1; ++q) m_used.insert({first + k + q, r});
            } else if (!above && style == 3) { // steps with a spike on top
                for (int k = 1; k < n; k += 4) {
                    int h = 0;
                    while (h < 1 + (k / 4) % 2 && fits(id::Block, first + k, r + h, 6, 26) && block(first + k, r + h)) ++h;
                    spike(id::Spike, first + k, r + h);
                    if (h) { spike(id::SmallSpike, first + k - 1, r); spike(id::SmallSpike, first + k + 1, r); }
                }
            } else for (int k = 0; k < n; ++k) if (k % 5 < 3) spike(id::Spike, first + k, r, above); // triples
            i = j + 1;
        }
    }

    std::vector<Put> m_live;
    uint32_t m_seed;
    std::vector<Put> m_reserved, m_out;
    std::map<int, std::vector<PlayerSample>> m_path;
    std::map<int, Col> m_cols;
    std::set<Cell> m_used, m_blocks;
    std::map<int, int> m_floor, m_roof;
    std::mt19937 m_rng;
    double m_d;
};
}

// Same pieces, different look: each stretch of the level gets its own blocks, spikes and saws.
void restyle(std::vector<Put>& pieces, std::vector<PlayerSample> const& path, Timeline const& line, Settings const& cfg) {
    struct Saws { int little, medium, large; };
    constexpr Saws saws[] = {{1707, 1706, 1705}, {98, 89, 88}, {185, 184, 183}, {188, 187, 186}, {399, 398, 397},
        {1710, 1709, 1708}, {1736, 1735, 1734}, {680, 679, 678}, {1620, 1620, 1619}};
    struct Spikes { int big, little, pit; };
    constexpr Spikes spikes[] = {{8, 39, 1715}, {216, 217, 1719}, {8, 39, 135}, {216, 217, 1715}};
    constexpr int blocks[] = {1, 467, 1210, 83, 247, 160};
    std::vector<std::pair<float, int>> marks; // x where each four-bar stretch begins
    for (auto const& p : path) {
        int const part = int(std::floor((p.t - line.origin) / (line.beat * 16)));
        if (marks.empty() || marks.back().second != part) marks.push_back({p.x, part});
    }
    for (auto& piece : pieces) {
        auto it = std::upper_bound(marks.begin(), marks.end(), piece.x, [](float x, auto const& m) { return x < m.first; });
        uint32_t const part = it == marks.begin() ? 0 : uint32_t(std::prev(it)->second + 8);
        // Stepping through the lists by odd amounts means neighbours never match.
        auto const& saw = saws[(cfg.seed + part * 2) % std::size(saws)];
        auto const& spike = spikes[(cfg.seed + part) % std::size(spikes)];
        int id = piece.id;
        if (id == id::Saw[0]) id = saw.little;
        else if (id == id::Saw[1]) id = saw.medium;
        else if (id == id::Saw[2]) id = saw.large;
        else if (id == id::Spike) id = spike.big;
        else if (id == id::SmallSpike) id = spike.little;
        else if (id == id::Pit) id = spike.pit;
        else if (id == id::Block) id = blocks[(cfg.seed / 3 + part) % std::size(blocks)];
        if (id != piece.id) { piece.base = piece.id; piece.id = id; }
    }
}

std::vector<Put> dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Timeline const& line, Settings const& cfg) {
    return Dresser(path, live, line, cfg).run();
}

size_t cull(std::vector<Put>& pieces, std::vector<Point> const& hits) {
    size_t before = pieces.size();
    std::erase_if(pieces, [&](Put const& p) {
        float reach = 34;
        for (int i = 0; i < 3; ++i) if (p.id == id::Saw[i]) reach = id::SawRadius[i] * p.scale + 19;
        return std::any_of(hits.begin(), hits.end(), [&](Point const& h) {
            return std::abs(h.x - p.x) < reach && std::abs(h.y - p.y) < reach;
        });
    });
    return before - pieces.size();
}
}
