#include "Dressing.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

// How a layout is put together here:
//   rails       straight rows of spikes that mark where the level ends, above and below
//   decks       whatever the player lands on, finished off as a proper platform
//   structures  whole shapes standing on a rail, one at each point where the path turns
//   walls       sloped corridors for the wave and the ship
// Every shape is sketched completely first. It goes in whole, with space around it, or not at all.
namespace love {
namespace {
constexpr int kGroundRow = int(kGround / kCell);

struct Shape { float hw, hh, dy; }; // half size, and how far it sits from its cell's centre
Shape shapeOf(int id) {
    switch (id) {
        case id::Spike: return {5, 9, 0};
        case id::SmallSpike: return {5, 6, -8};
        case id::Pit: return {13, 8, -7};
        default: return {15, 15, 0};
    }
}
float half(PlayerSample const& p) { return p.mode == Mode::Wave ? p.half / 3 : p.half; }

class Dresser {
public:
    Dresser(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Timeline const& line, Settings const& cfg)
        : m_seed(cfg.seed), m_d(std::clamp(cfg.difficulty, 0.0, 1.0)) {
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
            c.lo = std::min(c.lo, p.y - half(p));
            c.hi = std::max(c.hi, p.y + half(p));
            (isFlying(p.mode) ? c.fly : c.surf) = true;
            c.flipped |= p.flipped;
            c.upright |= !p.flipped;
            c.mode = p.mode;
            c.phrase = int(std::floor((p.t - line.origin) / (line.beat * 8)));
        }
        for (auto const& l : live) {
            if (l.id == id::Block) m_blocks.insert({col(l.x), col(l.y)});
            else if (l.id == id::Slab) m_slabs.insert({col(l.x), col(l.y)});
            else m_reserved.push_back(l);
        }
        m_used = m_blocks;
        m_used.insert(m_slabs.begin(), m_slabs.end());
    }

    std::vector<Put> run() {
        if (m_cols.empty()) return {};
        rails();
        decks();
        deckSpikes();
        walls();
        structures();
        railSpikes();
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
    struct Span { int a, b; };

    static int col(float x) { return int(std::floor(x / kCell)); }
    float mix(double easy, double hard) const { return float(easy + (hard - easy) * m_d); }
    // The idea in force at this column. Same salt, same phrase letter: same answer.
    int idea(int c, int salt, int n) const {
        auto k = at(c);
        return k ? phraseChoice(m_seed, k->phrase, salt + 100 * int(k->mode), n) : 0;
    }
    Col const* at(int c) const { auto it = m_cols.find(c); return it == m_cols.end() ? nullptr : &it->second; }
    bool flies(int c) const { auto k = at(c); return k && k->fly; }

    // ---- does it fit? ----
    bool clear(float x, float y, float hw, float hh, float mx, float my) const {
        for (int c = col(x - hw - mx - 16); c <= col(x + hw + mx + 16); ++c) {
            auto it = m_path.find(c);
            if (it == m_path.end()) continue;
            for (auto const& p : it->second)
                if (std::abs(p.x - x) < hw + half(p) + mx && std::abs(p.y - y) < hh + half(p) + my) return false;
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
    // Is the player clear of a sloped edge going from y0 to y1 between two x positions?
    bool slopeClear(float x0, float x1, float y0, float y1, bool roof, float m) const {
        for (int k = col(x0) - 1; k <= col(x1) + 1; ++k) if (auto it = m_path.find(k); it != m_path.end())
            for (auto const& p : it->second) {
                float const r = half(p);
                if (p.x + r < x0 || p.x - r > x1) continue;
                for (float at : {std::clamp(p.x - r, x0, x1), std::clamp(p.x + r, x0, x1)}) {
                    float const edge = y0 + (y1 - y0) * (at - x0) / (x1 - x0);
                    if (roof ? p.y + r + m > edge : p.y - r - m < edge) return false;
                }
            }
        return true;
    }
    bool hazardFits(int id, int c, int r, float mx, float my, bool down) const {
        if (m_used.contains({c, r}) || r < kGroundRow) return false;
        auto s = shapeOf(id);
        float const x = c * kCell + 15, y = r * kCell + 15 + (down ? -s.dy : s.dy);
        return clear(x, y, s.hw, s.hh, mx, my) && !reserved(x, y, s.hw, s.hh);
    }
    bool hazard(int id, int c, int r, bool down) {
        if (!hazardFits(id, c, r, mix(10, 3), mix(10, 3), down)) return false;
        m_used.insert({c, r});
        m_out.push_back({id, c * kCell + 15, r * kCell + 15, down ? 180.f : 0.f, false, true});
        return true;
    }

    // ---- sketches ----
    struct Ramp { int c, r, wide; bool roof, falls, back = false; }; // falls: the edge drops from left to right. back: faces away from the player
    struct Sketch {
        std::set<Cell> blocks;
        std::vector<Ramp> ramps;
        std::optional<Put> saw;
        void fill(int a, int b, int r0, int r1) {
            for (int r = std::min(r0, r1); r <= std::max(r0, r1); ++r) for (int c = a; c <= b; ++c) blocks.insert({c, r});
        }
    };
    // Portals may overlap a platform, so finishing decks can ignore what is reserved.
    bool commit(Sketch const& s, float m, bool overlap = false) {
        for (auto [c, r] : s.blocks) {
            if (r < kGroundRow || m_blocks.contains({c, r})) continue; // below the level, or joins on to something
            float const x = c * kCell + 15, y = r * kCell + 15;
            if (m_used.contains({c, r}) || !clear(x, y, 15, 15, std::min(m, 8.f), m) || (!overlap && reserved(x, y, 15, 15))) return false;
        }
        for (auto const& p : s.ramps) {
            float const x0 = p.c * kCell, x1 = x0 + p.wide * kCell, y = p.r * kCell;
            if (p.r < kGroundRow || (!overlap && reserved((x0 + x1) / 2, y + 15, (x1 - x0) / 2, 15))) return false;
            for (int k = 0; k < p.wide; ++k) if (m_used.contains({p.c + k, p.r})) return false;
            if (p.back) {
                if (!clear((x0 + x1) / 2, y + 15, (x1 - x0) / 2, 15, 0, 1)) return false;
            } else if (!slopeClear(x0, x1, p.falls ? y + kCell : y, p.falls ? y : y + kCell, p.roof, m * 0.7f)) return false;
        }
        if (s.saw) {
            float const r = id::SawRadius[2];
            if (s.saw->y - r < kGround || !clear(s.saw->x, s.saw->y, r, r, 2, m * 0.6f) || reserved(s.saw->x, s.saw->y, r, r)) return false;
        }
        for (auto [c, r] : s.blocks) if (r >= kGroundRow && m_blocks.insert({c, r}).second) {
            m_used.insert({c, r});
            m_out.push_back({id::Block, c * kCell + 15, r * kCell + 15});
        }
        for (auto const& p : s.ramps) {
            for (int k = 0; k < p.wide; ++k) m_used.insert({p.c + k, p.r});
            m_out.push_back({p.wide == 2 ? id::WideSlope : id::Slope, (p.c + p.wide * .5f) * kCell, p.r * kCell + 15, p.roof ? 180.f : 0.f, p.falls});
        }
        if (s.saw) m_out.push_back(*s.saw);
        return true;
    }

    // ---- rails ----
    // One level for as long as possible: a phrase at a time, or half of one if it climbs a lot.
    void rails() {
        float const room = mix(5, 3.4) * kCell;
        std::vector<int> all;
        for (auto const& [c, k] : m_cols) all.push_back(c);
        auto level = [&](size_t i, size_t j) {
            float lo = 1e9f, hi = -1e9f;
            for (size_t n = i; n <= j; ++n) { lo = std::min(lo, m_cols[all[n]].lo); hi = std::max(hi, m_cols[all[n]].hi); }
            int const f = std::max(kGroundRow, int(std::floor((lo - room) / kCell)) - 1), g = int(std::ceil((hi + room) / kCell));
            for (size_t n = i; n <= j; ++n) { m_floor[all[n]] = f; m_roof[all[n]] = g; }
        };
        for (size_t i = 0; i < all.size();) {
            size_t j = i;
            while (j + 1 < all.size() && m_cols[all[j + 1]].phrase == m_cols[all[i]].phrase) ++j;
            float lo = 1e9f, hi = -1e9f;
            for (size_t n = i; n <= j; ++n) { lo = std::min(lo, m_cols[all[n]].lo); hi = std::max(hi, m_cols[all[n]].hi); }
            if (hi - lo > kCell * 8 && j - i > 16) { level(i, (i + j) / 2); level((i + j) / 2 + 1, j); }
            else level(i, j);
            i = j + 1;
        }
    }
    int rail(int c, bool below) const {
        auto const& h = below ? m_floor : m_roof;
        auto it = h.find(c);
        return it == h.end() ? -1 : it->second;
    }
    void railSpikes() {
        int const start = m_cols.begin()->first;
        for (bool below : {true, false}) {
            int before = -1;
            for (auto const& [c, k] : m_cols) {
                int const r = rail(c, below);
                if (before >= 0 && before != r) { // a clean step from one level to the next
                    bool const outer = below ? r > before : r < before; // the wall belongs to whichever side sticks in
                    int const at = outer ? c : c - 1;
                    for (int q = std::min(before, r); q <= std::max(before, r); ++q) if (!m_used.contains({at, q})) {
                        Sketch step;
                        step.fill(at, at, q, q);
                        commit(step, 3, true);
                    }
                }
                before = r;
            }
            for (auto const& [c, k] : m_cols) {
                int const r = rail(c, below);
                if (!below && c < start + 12) continue; // the run-up at the very start
                hazard(idea(c, 8, 2) ? id::Spike : id::Pit, c, r, !below);
            }
        }
    }

    // ---- decks ----
    struct Deck { int r, a, b; bool above; }; // above: the player is on its underside
    void decks() {
        std::vector<Cell> cells;
        for (auto [c, r] : m_blocks) cells.push_back({r, c});
        std::sort(cells.begin(), cells.end());
        for (auto [r, c] : cells) {
            auto k = at(c);
            bool const above = k && (k->lo + k->hi) / 2 < r * kCell + 15;
            if (!m_decks.empty() && m_decks.back().r == r && m_decks.back().above == above && c - m_decks.back().b <= 4) {
                // Two platforms a step apart at the same height are really one.
                Sketch join;
                join.fill(m_decks.back().b, c, r, r);
                if (c - m_decks.back().b == 1 || commit(join, 1, true)) { m_decks.back().b = c; continue; }
            }
            m_decks.push_back({r, c, c, above});
        }
        std::sort(m_decks.begin(), m_decks.end(), [](Deck const& x, Deck const& y) { return x.a < y.a; });
        for (auto& d : m_decks) // nothing narrower than four blocks
            for (int tries = 0; d.b - d.a < 3 && tries < 6; ++tries) {
                int const c = tries % 2 ? d.a - 1 : d.b + 1;
                Sketch more;
                more.fill(c, c, d.r, d.r);
                if (commit(more, 1, true)) (tries % 2 ? d.a : d.b) = c;
            }
        int lastStem[2] = {-100, -100};
        for (auto const& d : m_decks) {
            int const out = d.above ? 1 : -1, end = rail((d.a + d.b) / 2, !d.above), w = d.b - d.a + 1, r = d.r + out;
            m_taken[d.above].push_back({d.a, d.b});
            if (end < 0 || (d.above ? r > end : r < end)) continue;
            int style = idea((d.a + d.b) / 2, 2, 4), tall = std::abs(end - r) + 1;
            if (flies((d.a + d.b) / 2) && style == 0) style = 1;
            if (style == 2 && tall > 6) style = 1;
            for (int c = d.a; c <= d.b && style == 0; c += 3) if (flies(c)) style = 1;
            if (style == 2) { // solid all the way
                Sketch s;
                s.fill(d.a, d.b, r, end);
                if (commit(s, 3, true)) { lastStem[d.above] = d.b; continue; }
            }
            // One stem, or one every dozen blocks under something long.
            int const parts = std::max(1, (w + 6) / 14);
            for (int i = 0; i < parts; ++i) {
                int const a = d.a + w * i / parts, b = d.a + w * (i + 1) / parts - 1, wide = b - a + 1;
                int const stem = wide >= 8 ? 4 : wide >= 6 ? 3 : 2;
                bool done = false;
                if (style) for (int shift : {0, 1, -1, 2, -2, 3, -3}) {
                    int const l = a + (wide - stem) / 2 + shift, e = l + stem - 1, foot = rail(l, !d.above);
                    if (l < a || e > b || foot < 0 || rail(e, !d.above) != foot || l - lastStem[d.above] < 4) continue;
                    Sketch s;
                    s.fill(l, e, r, foot);
                    if (l - a >= 2 && b - e >= 2) { // brackets under the edge, on both sides or neither
                        s.ramps.push_back({l - 2, r, 2, !d.above, !d.above, true});
                        s.ramps.push_back({e + 1, r, 2, !d.above, d.above, true});
                    }
                    if (!commit(s, 3, true)) continue;
                    lastStem[d.above] = e;
                    done = true;
                    break;
                }
                if (done || parts > 1 || w < 6) continue;
                Sketch s; // floating, tapered underneath
                s.fill(d.a + 2, d.b - 2, r, r);
                s.ramps.push_back({d.a, r, 2, !d.above, !d.above, true});
                s.ramps.push_back({d.b - 1, r, 2, !d.above, d.above, true});
                commit(s, 3, true);
            }
        }
    }

    // One, two or three spikes in the middle of each jump over a deck.
    void deckSpikes() {
        int const most = m_d < .34 ? 1 : m_d < .67 ? 2 : 3;
        for (auto const& d : m_decks) {
            int const r = d.r + (d.above ? -1 : 1);
            for (int c = d.a; c <= d.b; ++c) {
                int e = c;
                while (e <= d.b && hazardFits(id::Spike, e, r, mix(12, 4), mix(12, 4), d.above)) ++e;
                int const n = e - c;
                if (!n) continue;
                int const use = std::min(n, most), first = c + (n - use) / 2;
                for (int k = 0; k < use; ++k) hazard(id::Spike, first + k, r, d.above);
                c = e;
            }
        }
    }

    // ---- structures ----
    struct Turn { int c; bool peak; };
    std::vector<Turn> turns(int a, int b) const { // where the path changes direction
        std::vector<Turn> out;
        for (int c = a; c <= b; ++c) {
            auto k = at(c);
            if (!k) continue;
            bool top = true, bottom = true;
            for (int d = -3; d <= 3; ++d) if (auto n = at(c + d)) {
                top &= n->hi <= k->hi + .01f;
                bottom &= n->lo >= k->lo - .01f;
            }
            if (top == bottom || (!out.empty() && c - out.back().c < 4 && out.back().peak == top)) continue;
            out.push_back({c, top});
        }
        return out;
    }
    bool free(int a, int b, bool above, int space) const {
        for (auto const& t : m_taken[above]) if (a - space <= t.b && b + space >= t.a) return false;
        return true;
    }
    static constexpr int kWidths[6] = {7, 4, 4, 5, 6, 4};

    // A whole structure with its tip at row t, standing on the rail. l is its left column.
    Sketch draw(int kind, int l, int t, int end, bool above) const {
        int const out = above ? 1 : -1, w = kWidths[kind], tall = std::abs(end - t) + 1;
        Sketch s;
        auto row = [&](int i) { return t + out * i; };
        auto rows = [&](int a, int b, int i, int j) { if (i < tall) s.fill(a, b, row(i), row(std::min(j, tall - 1))); };
        auto ramp = [&](int c, int i, int wide, bool left) { s.ramps.push_back({c, row(i), wide, above, above == left}); };
        switch (kind) {
            case 0: // anvil: long shoulders on a thick stem
                rows(l + 2, l + 4, 0, 0);
                ramp(l, 0, 2, true);
                ramp(l + 5, 0, 2, false);
                rows(l, l + 6, 1, 1);
                rows(l + 2, l + 4, 2, 99);
                break;
            case 1: // hammer
                rows(l, l + 3, 0, 1);
                rows(l + 1, l + 2, 2, 99);
                break;
            case 2: // tower with cut corners
                rows(l + 1, l + 2, 0, 0);
                ramp(l, 0, 1, true);
                ramp(l + 3, 0, 1, false);
                rows(l, l + 3, 1, 99);
                break;
            case 3: // two steps
                rows(l, l + 1, 0, 1);
                rows(l, l + 4, 2, 99);
                break;
            case 4: // arch
                rows(l, l + 5, 0, 1);
                rows(l, l + 1, 2, 99);
                rows(l + 4, l + 5, 2, 99);
                break;
            default: // a saw set into the top of a tower
                rows(l, l + 3, 0, 99);
                s.saw = Put{id::Saw[2], (l + w * .5f) * kCell, (above ? t : t + 1) * kCell};
        }
        return s;
    }
    // Finds the place nearest to column c where the whole thing fits. Never squeezes in a piece of one.
    bool stand(int c, bool above, int kind, int space) {
        int const w = kWidths[kind];
        float const m = mix(54, 18);
        for (int shift : {0, 1, -1, 2, -2, 3, -3}) {
            int const l = c + shift - w / 2, e = l + w - 1;
            if (!free(l, e, above, space)) continue;
            float lo = 1e9f, hi = -1e9f;
            for (int k = l; k <= e; ++k) if (auto q = at(k)) { lo = std::min(lo, q->lo); hi = std::max(hi, q->hi); }
            int const end = rail(c + shift, !above);
            if (lo > 1e8f || end < 0 || rail(l, !above) != end || rail(e, !above) != end) continue;
            float const reach = m + (kind == 5 ? id::SawRadius[2] : 0);
            int const t = above ? int(std::ceil((hi + reach) / kCell)) : int(std::floor((lo - reach) / kCell)) - 1;
            for (int back = 0; back < 3; ++back) {
                int const tip = above ? t + back : t - back;
                if (std::abs(end - tip) < 1 || (above ? tip > end : tip < end)) break; // no room for a shape
                if (!commit(draw(kind, l, tip, end, above), 6)) continue;
                m_taken[above].push_back({l, e});
                if (kind != 5 && kind != 3) { // finish the tip: a pair of spikes, or leave it plain
                    int const mid = l + (w - 1) / 2, r = tip + (above ? -1 : 1);
                    if (idea(c, 6, 3)) { hazard(id::Spike, mid, r, above); if (w % 2 == 0) hazard(id::Spike, mid + 1, r, above); }
                }
                return true;
            }
        }
        return false;
    }

    void structures() {
        int const a = m_cols.begin()->first + 10, b = m_cols.rbegin()->first - 4;
        int const space = int(std::lround(mix(8, 5)));
        for (auto const& t : turns(a, b)) {
            auto k = at(t.c);
            if (k->fly && k->mode == Mode::Wave) continue; // walls() did those
            bool const above = !t.peak;
            // One shape per phrase, with a second one for its answer on the other side.
            int const kind = idea(t.c, 5, 6), other = idea(t.c, 9, 6), scheme = idea(t.c, 7, 4);
            if (!k->fly && above && scheme == 0) continue; // some phrases keep an open sky
            bool const placed = stand(t.c, above, above ? other : kind, space);
            // Gates: the same shape facing it, so there is one clear gap to go through.
            if (placed && k->fly && scheme < 2) stand(t.c, !above, above ? other : kind, space);
        }
        // Flying past long empty stretches would be a free ride: put something there, still spaced out.
        int const most = int(mix(16, 11));
        for (bool above : {false, true}) for (int c = a, since = 0; c <= b; ++c) {
            if (!flies(c) || closed(c, above)) { since = 0; continue; }
            if (++since < most) continue;
            for (int k = 0; k < 6; ++k) if (stand(c, above, (idea(c, above ? 9 : 5, 6) + k) % 6, 2)) { since = 0; break; }
        }
    }
    // Is this side built up all the way from close to the player out to the rail?
    bool closed(int c, bool above) const {
        auto k = at(c);
        int const out = above ? 1 : -1, end = rail(c, !above);
        int r = col(above ? k->hi : k->lo), n = 0;
        while (r != end && !m_used.contains({c, r}) && n < 5) { r += out; ++n; }
        if (n >= 5) return false;
        for (; r != end; r += out) if (!m_used.contains({c, r})) return false;
        return true;
    }

    // ---- walls ----
    // The edge of a corridor as one grid height per `step` columns, moving at most a cell each time,
    // which makes 45 degree slopes for the wave and long gentle ones for the ship.
    std::map<int, int> edge(int a, int b, bool above, float margin, int step) const {
        std::map<int, int> h;
        for (int e = a; e <= b + step; e += step) {
            float const x = e * kCell, reach = step > 1 ? step * kCell * 1.5f : 13;
            float ext = above ? -1e9f : 1e9f;
            for (int c = col(x - reach) - 1; c <= col(x + reach) + 1; ++c) if (auto it = m_path.find(c); it != m_path.end())
                for (auto const& p : it->second) if (std::abs(p.x - x) <= reach)
                    ext = above ? std::max(ext, p.y + half(p)) : std::min(ext, p.y - half(p));
            if (std::abs(ext) > 1e8f) continue;
            h[e] = above ? int(std::ceil((ext + margin) / kCell)) : std::max(kGroundRow, int(std::floor((ext - margin) / kCell)));
        }
        auto ease = [&](auto from, auto to) {
            for (std::optional<int> last; from != to; ++from) {
                int& v = from->second;
                if (last) v = above ? std::max(v, *last - 1) : std::min(v, *last + 1);
                last = v;
            }
        };
        ease(h.begin(), h.end());
        ease(h.rbegin(), h.rend());
        return h;
    }
    void corridor(int a, int b, bool above, int step) {
        auto const h = edge(a, b, above, step > 1 ? mix(46, 20) : mix(40, 14), step);
        int const out = above ? 1 : -1;
        auto section = [&](int e) -> std::optional<Sketch> { // one step's worth of wall
            auto l = h.find(e), r = h.find(e + step);
            if (l == h.end() || r == h.end()) return {};
            Sketch s;
            int const base = above ? std::max(l->second, r->second) : std::min(l->second, r->second) - 1;
            if (l->second == r->second) s.fill(e, e + step - 1, base, base + out);
            else { // the back runs parallel to the front, so the wall is an even band
                bool const falls = r->second < l->second;
                s.ramps.push_back({e, std::min(l->second, r->second), step, above, falls});
                s.fill(e, e + step - 1, base, base);
                if (base + out >= kGroundRow) s.ramps.push_back({e, base + out, step, !above, falls, true});
            }
            return s;
        };
        // Only stretches long enough to read as a wall.
        std::vector<std::pair<int, Sketch>> run;
        auto flush = [&] {
            if (int(run.size()) * step >= 6) {
                int const first = run.front().first, last = run.back().first + step - 1;
                for (auto const& [e, s] : run) commit(s, 4);
                m_taken[above].push_back({first, last});
                // Tie both ends to the rail, so the back of the wall is closed. A flat piece takes a stem best.
                auto tie = [&](auto from, auto to) {
                    auto best = from;
                    int n = 0;
                    for (auto it = from; it != to && n < 6; ++it, ++n) if (it->second.ramps.empty()) { best = it; break; }
                    int const c = step > 1 ? best->first : std::min(best->first, last - 1);
                    int const end = rail(c, !above);
                    Sketch stem;
                    for (int k = c; k <= c + 1; ++k) {
                        int r = above ? int(std::ceil(at(k)->hi / kCell)) : int(std::floor(at(k)->lo / kCell)) - 1;
                        while (r != end && !m_used.contains({k, r}) && (above ? r < end : r > end)) r += out;
                        while (m_used.contains({k, r})) r += out;
                        if (above ? r <= end : r >= end) stem.fill(k, k, r, end);
                    }
                    commit(stem, 3, true);
                };
                tie(run.begin(), run.end());
                if (last - first > 12) tie(run.rbegin(), run.rend());
            }
            run.clear();
        };
        for (int e = a; e + step - 1 <= b; e += step) {
            auto s = section(e);
            bool ok = s.has_value() && free(e, e + step - 1, above, 1); // not where there is a platform already
            if (ok) for (auto [c, r] : s->blocks)
                ok &= r < kGroundRow || (!m_used.contains({c, r}) && !reserved(c * kCell + 15, r * kCell + 15, 15, 15) && clear(c * kCell + 15, r * kCell + 15, 15, 15, -10, 4));
            if (ok) for (auto const& p : s->ramps)
                ok &= (p.back || slopeClear(p.c * kCell, (p.c + p.wide) * kCell, (p.r + p.falls) * kCell, (p.r + !p.falls) * kCell, p.roof, 2.8f)) && !m_used.contains({p.c, p.r}) && !reserved((p.c + p.wide * .5f) * kCell, p.r * kCell + 15, p.wide * 15.f, 15);
            if (!ok) { flush(); continue; }
            run.push_back({e, *s});
        }
        flush();
    }
    // A clean triangle on a stem, on the inside of a turn.
    void wedge(Turn const& t, int size, int space) {
        bool const above = !t.peak;
        int const out = above ? 1 : -1;
        for (int shift : {0, -1, 1}) {
            int const c = t.c + shift, l = c - size + 1, e = c + size; // the point sits between c and c + 1
            int const end = rail(c, !above);
            if (!at(c) || end < 0 || !free(l, e, above, space)) continue;
            float const m = mix(40, 14);
            int const first = above ? int(std::ceil((at(c)->hi + m) / kCell)) : int(std::floor((at(c)->lo - m) / kCell)) - 1;
            for (int back = 0; back < 3; ++back) {
                int const tip = first + out * back;
                if (std::abs(end - tip) < 1 || (above ? tip > end : tip < end)) break;
                Sketch s;
                for (int i = 0; i < size; ++i) {
                    int const r = tip + out * i;
                    if (above ? r > end : r < end) break;
                    s.ramps.push_back({c - i, r, 1, above, above});
                    s.ramps.push_back({c + 1 + i, r, 1, above, !above});
                    if (i) s.fill(c - i + 1, c + i, r, r);
                }
                int const stem = tip + out * size;
                if (above ? stem <= end : stem >= end) s.fill(c, c + 1, stem, end);
                if (!commit(s, 6)) continue;
                m_taken[above].push_back({l, e});
                return;
            }
        }
    }

    void walls() {
        std::vector<int> cols;
        for (auto const& [c, k] : m_cols) if (k.fly && !k.surf) cols.push_back(c);
        for (size_t i = 0; i < cols.size();) {
            size_t j = i;
            while (j + 1 < cols.size() && cols[j + 1] == cols[j] + 1 && m_cols[cols[j + 1]].phrase == m_cols[cols[i]].phrase
                && m_cols[cols[j + 1]].mode == m_cols[cols[i]].mode) ++j;
            int const a = cols[i], b = cols[j];
            Mode const mode = m_cols[a].mode;
            if (mode == Mode::Wave) {
                int const scheme = idea(a, 3, 4), size = 2 + idea(a, 4, 3), space = int(mix(3, 1));
                if (scheme == 0 || scheme == 2) corridor(a, b, false, 1);
                if (scheme == 0 || scheme == 3) corridor(a, b, true, 1);
                if (scheme) for (auto const& t : turns(a, b)) wedge(t, size, space);
            } else if (mode == Mode::Ship && idea(a, 3, 2) == 0) {
                corridor(a, b, false, 2);
                corridor(a, b, true, 2);
            }
            i = j + 1;
        }
    }

    uint32_t m_seed;
    double m_d;
    std::vector<Put> m_reserved, m_out;
    std::map<int, std::vector<PlayerSample>> m_path;
    std::map<int, Col> m_cols;
    std::set<Cell> m_used, m_blocks, m_slabs;
    std::map<int, int> m_floor, m_roof;
    std::vector<Deck> m_decks;
    std::vector<Span> m_taken[2]; // columns already built on: below the path, above it
};
}

// Same pieces, different look: each stretch of the level gets its own blocks, spikes and saws.
void restyle(std::vector<Put>& pieces, std::vector<PlayerSample> const& path, Timeline const& line, Settings const& cfg) {
    struct Saws { int little, medium, large; };
    constexpr Saws saws[] = {{1707, 1706, 1705}, {98, 89, 88}, {185, 184, 183}, {188, 187, 186}, {399, 398, 397},
        {1710, 1709, 1708}, {1736, 1735, 1734}, {680, 679, 678}, {1620, 1620, 1619}};
    struct Spikes { int big, little, pit; };
    constexpr Spikes spikes[] = {{8, 39, 1715}, {216, 217, 1719}, {8, 39, 135}, {216, 217, 1715}};
    struct Blocks { int block, slope, wide; }; // only sets that come with matching slopes
    constexpr Blocks blocks[] = {{1, 1743, 1744}, {467, 1338, 1339}, {83, 289, 291}};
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
        auto const& block = blocks[(cfg.seed / 3 + part) % std::size(blocks)];
        int id = piece.id;
        if (id == id::Saw[0]) id = saw.little;
        else if (id == id::Saw[1]) id = saw.medium;
        else if (id == id::Saw[2]) id = saw.large;
        else if (id == id::Spike) id = spike.big;
        else if (id == id::SmallSpike) id = spike.little;
        else if (id == id::Pit) id = spike.pit;
        else if (id == id::Block) id = block.block;
        else if (id == id::Slope) id = block.slope;
        else if (id == id::WideSlope) id = block.wide;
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
