#include "Dressing.hpp"
#include "Knowledge.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

// The rules this follows:
//   Every click gets a gate: islands placed so that clicking too early or too late runs into them.
//   How much "too" is comes straight from the difficulty. Heights are on the grid, as they are in nearly
//   every real level, unless only something in between makes the click as tight as it has to be.
//   Structures stand on the floor or hang from the ceiling where they can, and leave room to breathe.
//   All islands come from one small vocabulary picked for the whole level, so it looks like one person made it.
//   Nothing overlaps anything else.
//   Only the wave gets slopes, because only the wave travels along them.
namespace love {
namespace {
struct Box { float x, y, hw, hh; bool soft = false; }; // soft: walls may run past it
bool touch(Box const& a, Box const& b, float gap) {
    return std::abs(a.x - b.x) < a.hw + b.hw + gap && std::abs(a.y - b.y) < a.hh + b.hh + gap;
}
float boxOf(PlayerSample const& p) { return p.box > 0 ? p.box : p.mode == Mode::Wave ? p.half / 3 : p.half; }
float tickLength(PlayerSample const& a, PlayerSample const& b) { return std::max(0.5f, b.x - a.x); }

// One object inside a structure, relative to its origin.
struct Part { int id; float dx, dy; float rot = 0; int edges = 0; bool flip = false; float wide = 1; float size = 1; };
using Shape = std::vector<Part>;

class Dresser {
public:
    Dresser(std::vector<PlayerSample> const& path, std::vector<Put> const& live, std::vector<InputEvent> const& inputs,
        Timeline const& line, Settings const& cfg)
        : m_path(path), m_inputs(inputs), m_line(line), m_cfg(cfg) {
        // Platforms follow the typical click of the chosen tier. Each gate then gets a window of its own.
        m_d = tightness(sideOf(knowledge().window(cfg.difficulty, .5)));
        aim(knowledge().window(cfg.difficulty, .5));
        m_space = 70.f + (20.f - 70.f) * m_d;
        m_family[0] = int(cfg.seed % 4);
        m_family[1] = (m_family[0] + 1 + int(cfg.seed / 4 % 3)) % 4;
        for (size_t i = 0; i < path.size(); ++i) {
            m_at[col(path[i].x)].push_back(path[i]);
            // A spider teleport crosses everything in between: keep that clear as well.
            if (i) for (float d = path[i].y - path[i - 1].y, k = 12; std::abs(d) > 45 && k < std::abs(d); k += 12) {
                auto mid = path[i];
                mid.y -= d > 0 ? k : -k;
                m_at[col(path[i].x)].push_back(mid);
            }
        }
        for (auto const& [c, all] : m_at) {
            auto& e = m_edge[c];
            for (auto const& p : all) { e.first = std::min(e.first, p.y - boxOf(p)); e.second = std::max(e.second, p.y + boxOf(p)); }
        }
        for (auto const& l : live) {
            if (l.id == id::Block) m_cells.insert({col(l.x), col(l.y)});
            else m_out.fixed.push_back(l);
        }
    }

    Dressed lay() {
        if (m_path.size() < 10) return std::move(m_out);
        centrePortals();
        for (auto const& o : m_out.fixed) reserve(o);
        heights();
        platforms();
        lift();
        m_out.decks = std::move(m_decks);
        return std::move(m_out);
    }

    void dress(Dressed& level) {
        if (m_path.size() < 10) return;
        m_decks = level.decks;
        m_fixed = &level.fixed;
        for (auto const& o : level.fixed) {
            m_groups = std::max(m_groups, o.group);
            if (o.id != id::Block) { reserve(o); continue; }
            Part const p{o.id, 0, 0, o.rot, o.edges, false, o.wide};
            occupy(looks(p, o.x, o.y));
            for (int c = col(o.x - 50); c <= col(o.x + 50); ++c) m_solid[c].push_back({p, o.x, o.y});
        }
        int const last = int(m_path.size()) - 1;
        for (auto& d : m_decks) {
            d.from = std::min(d.from, last);
            d.to = std::min(d.to, last);
            for (auto [from, to] : d.jumps) jump(d, std::min(from, last), std::min(to, last));
        }
        heights();
        corridors();
        exits();
        gates();
        dashes();
        legs();
        pillars();
        rails();
        scenery();
        measure();
        level.pieces = std::move(m_out.pieces);
        level.windows = std::move(m_out.windows);
    }

private:
    struct Edge { float first = 1e9f, second = -1e9f; }; // lowest and highest the player gets in a column
    struct Event { int at; float speed, vy; int limit; bool flying; float bend = 0; };

    // A window of so many frames is half early and half late, with the right moment in the middle.
    static float sideOf(float window) { return std::max(1.f, (window + 1) / 2); }
    // 0 for 44 ticks to either side, 1 for 3. Every other measure follows from this one.
    static float tightness(float side) { return std::clamp(std::log(44 / side) / std::log(44 / 3.f), 0.f, 1.15f); }
    void aim(float window) {
        float const side = sideOf(window);
        m_target = std::max(1, int(std::lround(side)));
        m_margin = 48.f * std::pow(2.5f / 48.f, tightness(side)); // clearances fall off exponentially with it
    }
    // Real levels mix tight clicks with looser ones. Which is which repeats with the phrases,
    // and the loud parts of the song get more of the tight ones.
    float windowFor(double t, int nth) const {
        float const roll = float(idea(t, 200 + nth % 8, 11)) / 10;
        return knowledge().window(m_cfg.difficulty, std::clamp(roll * .8f + .1f + (.5f - m_line.heatAt(t)) * .5f, 0.f, 1.f));
    }

    static int col(float x) { return int(std::floor(x / kCell)); }
    int idea(double t, int salt, int n) const {
        return phraseChoice(m_cfg.seed, int(std::floor((t - m_line.origin) / (m_line.beat * 8))), salt, n);
    }

    // ---- what is where ----
    void occupy(Box b) {
        b.soft |= m_walling; // the two walls of a tight diagonal overlap as boxes, but not as triangles
        for (int c = col(b.x - b.hw) / 4 - 1; c <= col(b.x + b.hw) / 4 + 1; ++c) m_taken[c].push_back(b);
    }
    bool vacant(Box const& b, float gap, bool wall = false) const {
        auto it = m_taken.find(col(b.x) / 4);
        if (it == m_taken.end()) return true;
        return std::none_of(it->second.begin(), it->second.end(), [&](Box const& o) { return !(wall && o.soft) && touch(b, o, gap); });
    }
    void reserve(Put const& o) {
        bool const orb = o.id == id::OrbYellow || o.id == id::OrbPink || o.id == id::OrbRed || o.id == id::OrbBlue
            || o.id == id::OrbBlack || o.id == id::OrbDash || o.id == id::OrbGreen;
        bool const pad = o.id == id::PadYellow || o.id == id::PadPink || o.id == id::PadRed;
        if (orb) occupy({o.x, o.y, 18, 18});
        else if (pad) occupy({o.x, o.y + (o.rot == 180 ? 12.f : -12.f), 14, 2});
        else {
            // A tilted portal takes up more room, but the walls of a wave may come right up to its middle.
            bool const light = o.id == id::GravityUp || o.id == id::GravityNormal || std::count(std::begin(id::Speed), std::end(id::Speed), o.id) > 0;
            float const lean = std::abs(std::sin(o.rot * 0.01745f));
            occupy({o.x, o.y, 18 + 26 * lean, 44, true});
            if (!light) occupy({o.x, o.y, 16, 44 - 14 * lean});
        }
    }
    // What the eye sees, for keeping pieces apart.
    static Box looks(Part const& p, float ox, float oy) {
        for (int i = 0; i < 3; ++i) if (p.id == id::Saw[i]) return {ox + p.dx, oy + p.dy, id::SawRadius[i], id::SawRadius[i]};
        if (p.id == id::SmallSpike) return {ox + p.dx, oy + p.dy, 14.8f, 6.8f};
        return {ox + p.dx, oy + p.dy, 15 * p.wide * p.size - .2f, 15 * p.size - .2f};
    }
    // What hurts.
    Box hurts(Part const& p, float ox, float oy) const {
        if (p.id == id::Spike) return {ox + p.dx, oy + p.dy, m_cfg.hit.spikeW, m_cfg.hit.spikeH};
        for (int i = 0; i < 3; ++i) if (p.id == id::Saw[i]) return {ox + p.dx, oy + p.dy, m_cfg.hit.saw[i], m_cfg.hit.saw[i]};
        if (p.id == id::SmallSpike) return {ox + p.dx, oy + p.dy, 3, 3};
        return {ox + p.dx, oy + p.dy, 15 * p.wide * p.size, 15 * p.size};
    }
    // Height of a slope's surface where a box between x0 and x1 would first meet it.
    static float slopeEdge(Part const& p, float ox, float oy, float x0, float x1) {
        bool const roof = p.rot == 180;
        float const h = 15 * p.size, l = ox + p.dx - h, r = l + 2 * h;
        auto y = [&](float x) { return oy + p.dy + (std::clamp(x, l, r) - l - h) * (p.flip ? -1.f : 1.f); };
        return roof ? std::min(y(x0), y(x1)) : std::max(y(x0), y(x1));
    }
    bool hits(Part const& p, float ox, float oy, float x, float y, float half) const {
        auto const b = hurts(p, ox, oy);
        if (std::abs(b.x - x) >= b.hw + half || std::abs(b.y - y) >= b.hh + half) return false;
        if (p.id != id::Slope) return true;
        float const edge = slopeEdge(p, ox, oy, x - half, x + half);
        return p.rot == 180 ? y + half > edge : y - half < edge;
    }
    enum Contact { Miss, Safe, Death };
    struct Ghost { float x, y, half, lastX, lastY; Mode mode; bool flipped; };
    // Touching a block is only fatal head on. Landing on it is fine, and so is sliding along it in a ship.
    Contact contact(Part const& p, float ox, float oy, Ghost const& g) const {
        if (!hits(p, ox, oy, g.x, g.y, g.half)) return Miss;
        if (p.id != id::Block || g.mode == Mode::Wave) return Death;
        auto const b = hurts(p, ox, oy);
        float const deep = b.hh + g.half - std::abs(b.y - g.y);
        bool const below = g.y > b.y; // the block is under the player
        bool const feet = isFlying(g.mode) || below != g.flipped;
        if (deep < 10) return feet ? Safe : deep < 5 ? Miss : Death;
        bool const fromSide = std::abs(g.lastX - b.x) >= b.hw + g.half;
        return fromSide || !feet ? Death : Safe;
    }
    bool clear(Part const& p, float ox, float oy, float m) const {
        auto const b = hurts(p, ox, oy);
        for (int c = col(b.x - b.hw - m - 16); c <= col(b.x + b.hw + m + 16); ++c)
            if (auto it = m_at.find(c); it != m_at.end())
                for (auto const& s : it->second) if (hits(p, ox, oy, s.x, s.y, boxOf(s) + m)) return false;
        return true;
    }

    // ---- the vocabulary ----
    // Fills in which sides of each block face outwards, which is all a hollow outline draws.
    static Shape outline(Shape s) {
        for (auto& p : s) if (p.id == id::Block) {
            p.edges = 15;
            for (auto const& q : s) if (q.id == id::Block || q.id == id::Slope) {
                float const x = q.dx - p.dx, y = q.dy - p.dy;
                if (std::abs(x) < 1 && std::abs(y - 30) < 1) p.edges &= ~1;
                if (std::abs(y) < 1 && std::abs(x - 15 * (p.wide + q.wide)) < 1) p.edges &= ~2;
                if (std::abs(x) < 1 && std::abs(y + 30) < 1) p.edges &= ~4;
                if (std::abs(y) < 1 && std::abs(x + 15 * (p.wide + q.wide)) < 1) p.edges &= ~8;
            }
        }
        return s;
    }
    // A level gets two families of shapes that belong together, and trades them between parts of the song.
    void enter(double t) { m_look = m_family[size_t(std::max(0, int(std::floor((t - m_line.origin) / (m_line.beat * 32))))) % 2]; }

    // An island w blocks wide. Its first row faces the path; the rest hangs off the back in the family's own manner.
    Shape island(int w, bool above, bool mirror, bool spikes, bool body = true) const {
        float const back = above ? 30.f : -30.f, left = -15.f * float(w - 1);
        Shape s;
        auto block = [&](float x, int deep) { s.push_back({id::Block, x, back * float(deep)}); };
        for (int i = 0; i < w; ++i) block(left + 30 * i, 0);
        float const leg = mirror ? left : -left;
        if (body && w == 1) { if (m_look != 0) { block(0, 1); if (m_look != 1) block(0, 2); } } // a post with its tip to the path
        else if (body && w == 2) { if (m_look >= 2) { block(leg, 1); if (m_look == 2) block(leg, 2); } }
        else if (body) switch (m_look) {
            case 0: break;                                                                  // slabs
            case 1: for (int i = 1; i < w - 1; ++i) block(left + 30 * i, 1); break;          // stepped
            case 2: block(leg, 1); block(leg, 2); break;                                     // brackets
            default: block(left, 1); block(-left, 1);                                        // tables
        }
        s = outline(s);
        if (spikes) { // always centred, always leaving the corners bare once there is room to
            int const n = w <= 2 ? w : w - 2;
            for (int i = 0; i < n; ++i) s.push_back({id::Spike, -15.f * float(n - 1) + 30 * i, -back, above ? 180.f : 0.f});
        }
        return s;
    }
    // For the wave: a triangle whose sides run along its path.
    static Shape wedge(int size, bool above) {
        float const out = above ? 30.f : -30.f;
        Shape s;
        for (int i = 0; i < size; ++i) {
            float const x = 15 + 30.f * i;
            s.push_back({id::Slope, -x, out * i, above ? 180.f : 0.f, 0, above});
            s.push_back({id::Slope, x, out * i, above ? 180.f : 0.f, 0, !above});
            for (int k = 0; k < i; ++k) for (float side : {-1.f, 1.f}) s.push_back({id::Block, side * (15 + 30.f * k), out * i});
        }
        return outline(s);
    }
    // The same corner as a band of one thickness, so it reads as a line running along the path.
    static Shape chevron(int size, bool above) {
        float const out = above ? 30.f : -30.f;
        Shape s;
        for (int i = 0; i < size; ++i) for (float side : {-1.f, 1.f}) {
            float const x = side * (15 + 30.f * i);
            bool const flip = (side < 0) == above;
            s.push_back({id::Slope, x, out * i, above ? 180.f : 0.f, 0, flip});
            s.push_back({id::Slope, x, out * (i + 1), above ? 0.f : 180.f, 0, flip}); // the other half, facing away
        }
        return s;
    }
    // A big saw with a small one at its side.
    static Shape saws(bool above, bool mirror) {
        return {{id::Saw[1], 0, 0}, {id::Saw[0], mirror ? -42.f : 42.f, above ? 22.f : -22.f}};
    }

    // Pushes a shape towards the path from below or above until it is exactly m away.
    bool settle(Shape const& s, float ox, bool above, float m, float& oy) const {
        oy = above ? -1e9f : 1e9f;
        for (auto const& p : s) {
            auto const b = hurts(p, ox, 0);
            for (int c = col(b.x - b.hw - m - 16); c <= col(b.x + b.hw + m + 16); ++c) {
                auto it = m_at.find(c);
                if (it == m_at.end()) continue;
                for (auto const& q : it->second) {
                    float const h = boxOf(q) + m;
                    if (std::abs(q.x - b.x) >= b.hw + h) continue;
                    if (p.id == id::Slope) {
                        float const edge = slopeEdge(p, ox, 0, q.x - h, q.x + h);
                        oy = above ? std::max(oy, q.y + h - edge) : std::min(oy, q.y - h - edge);
                    } else {
                        // A player falls a few units within one tick, so a block this close to a landing would get touched first.
                        float const v = p.id == id::Block && !isFlying(q.mode) ? std::max(h, boxOf(q) + 6) : h;
                        oy = above ? std::max(oy, q.y + v + b.hh - b.y) : std::min(oy, q.y - v - b.hh - b.y);
                    }
                }
            }
        }
        if (std::abs(oy) > 1e8f) return false;
        oy += above ? .05f : -.05f;
        return true;
    }
    // The nearest height on the grid that is no closer to the path. Whole blocks line up with the platforms.
    static float snapped(float y, bool above, float grid) {
        float const off = grid > 20 ? 15.f : 0.f;
        return (above ? std::ceil((y - off) / grid - .01f) : std::floor((y - off) / grid + .01f)) * grid + off;
    }
    bool fits(Shape const& s, float ox, float oy, float gap) const {
        for (auto const& p : s) {
            auto const b = looks(p, ox, oy);
            if (b.y - b.hh < kGround + 2 || !vacant(b, gap)) return false;
        }
        return true;
    }
    void place(Shape const& s, float ox, float oy, bool above, bool fixed = false) {
        ++m_groups;
        for (auto const& p : s) {
            Put o{p.id, ox + p.dx, oy + p.dy, p.rot, p.flip};
            o.wide = p.wide;
            o.scale = p.size;
            o.edges = p.edges;
            o.group = m_groups;
            o.away = above ? 1 : -1;
            (fixed ? m_out.fixed : m_out.pieces).push_back(o);
        }
        for (auto const& p : s) {
            occupy(looks(p, ox, oy));
            for (int c = col(ox + p.dx - 50); c <= col(ox + p.dx + 50); ++c) m_solid[c].push_back({p, ox, oy});
        }
    }

    // ---- transitions ----
    // The orb of a transition sits in the exact middle of its portal.
    void centrePortals() {
        for (auto& o : m_out.fixed) for (int m = 1; m <= 8; ++m) if (o.id == id::portal(Mode(m)))
            for (auto const& q : m_out.fixed)
                if ((q.id == id::OrbYellow || q.id == id::OrbPink || q.id == id::OrbRed || q.id == id::OrbBlue || q.id == id::OrbBlack
                    || q.id == id::OrbGreen || q.id == id::OrbDash) && std::abs(q.x - o.x) < 26 && std::abs(q.y - o.y) < 34) o.y = q.y;
    }

    // A portal stands on a platform, never in it.
    void lift() {
        for (auto& o : m_out.fixed) {
            bool portal = o.id == id::Mini || o.id == id::Big || o.id == id::GravityUp || o.id == id::GravityNormal, exit = false;
            for (int m = 1; m <= 8; ++m) if (o.id == id::portal(Mode(m))) { portal = true; exit = !isFlying(Mode(m)); }
            if (!portal) continue;
            for (auto const& d : m_decks) {
                if (o.x + 14 < d.left || o.x - 14 > d.right || std::abs(o.y - (d.above ? d.y + 15 : d.y - 15)) > (exit ? 130 : 59)) continue; // nothing may slip through underneath where flying ends
                float const y = d.above ? d.y - 45 : d.y + 45;
                bool caught = true;
                for (int c = col(o.x - 60); c <= col(o.x); ++c) if (auto it = m_at.find(c); it != m_at.end())
                    for (auto const& p : it->second) if (p.x > o.x - 34 && p.x < o.x) caught &= std::abs(p.y - y) < 36;
                for (auto const& q : m_out.fixed) if (&q != &o && q.group == 0 && std::abs(q.x - o.x) < 20 && std::abs(q.y - o.y) < 4) caught = false;
                if (caught) { o.y = y; occupy({o.x, y, 18, 44}); }
                break;
            }
        }
    }

    // ---- platforms ----
    void platforms() {
        std::vector<Deck> decks;
        // Where the player really touches the blocks laid down during the run.
        for (int i = 0; i < int(m_path.size()); ++i) {
            auto const& p = m_path[i];
            if (p.mode == Mode::Wave) continue;
            for (bool above : {false, true}) {
                float const face = above ? p.y + p.half : p.y - p.half;
                int const line = int(std::lround(face / kCell)), r = above ? line : line - 1;
                // Holding the button lands and jumps again in a single step, so the landing itself is never on record.
                float const up = above ? -1.f : 1.f;
                bool const bounce = i && i + 1 < int(m_path.size()) && !p.dashing && up * (p.y - m_path[i - 1].y) <= 0 && up * (m_path[i + 1].y - p.y) > 0;
                if (std::abs(face - line * kCell) > (bounce ? 7.f : 1.6f)) continue;
                int hit = -1000000;
                for (int c = col(p.x - p.half + .5f); c <= col(p.x + p.half - .5f); ++c) if (m_cells.contains({c, r})) hit = c;
                if (hit < -999999) continue;
                Deck* d = nullptr;
                for (auto it = decks.rbegin(); it != decks.rend() && !d; ++it) if (it->above == above) { d = &*it; break; }
                if (!d || i - d->to > 6 || std::abs(d->y - line * kCell) > 1) {
                    decks.push_back({above, line * kCell, 0, 0, i, i, false, {}});
                    d = &decks.back();
                }
                d->to = i;
                // Only counts if the player came to rest on it, not if it just flew past at that height.
                d->real |= p.ground || bounce || (i && std::abs(p.y - m_path[i - 1].y) < .02f);
                float edge = (hit + 1) * kCell;
                while (m_cells.contains({int(edge / kCell), r})) edge += kCell;
                d->right = edge;
            }
        }
        std::erase_if(decks, [](Deck const& d) { return !d.real; });
        // How much platform there is in front of the landing. Tight ones start right under the player's front edge,
        // so arriving early means arriving at nothing.
        auto slack = [&](float half, float v) {
            float const tight = -(2 * half - v * float(m_target) - 4);
            return 28.f + (std::min(4.f, tight) - 28.f) * m_d;
        };
        for (auto& d : decks) {
            auto const &a = m_path[d.from], &b = m_path[d.to];
            float const v = tickLength(m_path[std::max(0, d.to - 1)], b);
            // Going up from it means a click, new or held. Otherwise the player simply walked off the end.
            auto const& after = m_path[std::min(d.to + 3, int(m_path.size()) - 1)];
            bool const upwards = d.above ? after.y < b.y - .3f : after.y > b.y + .3f;
            bool const click = upwards;
            float pad = 0;
            for (auto const& o : m_out.fixed)
                if ((o.id == id::PadYellow || o.id == id::PadPink || o.id == id::PadRed) && std::abs(o.x - b.x) < 45 && std::abs(o.y - d.y) < 30) pad = o.x + 15;
            d.left = a.x - a.half - slack(a.half, v);
            if (d.from < 2 || a.dashing) d.left = a.x - a.half - 20;
            // Nor may it catch the player any sooner than it did in the run.
            float const mid = d.above ? d.y + 15 : d.y - 15;
            for (int i = d.from - 1; i >= 0 && i > d.from - 90; --i)
                if (std::abs(m_path[i].y - mid) < 14.9f + m_path[i].half) d.left = std::max(d.left, std::min(m_path[i].x + m_path[i].half + .1f, a.x + a.half - .2f));
            // The far end is the last moment to click: past it there is nothing left to jump from.
            if (pad > 0) d.right = pad;
            else if (click) d.right = b.x - b.half + std::max(6.f, v * float(m_target));
            else { // the player drops off this one, so it ends exactly where that happened
                d.runOff = true;
                if (d.to + 1 < int(m_path.size())) d.right = b.x - b.half + v * .5f;
            }
        }
        // Neighbours at the same height become one platform with something to jump over.
        std::vector<Deck> joined;
        for (auto const& d : decks) {
            Deck* last = nullptr;
            for (auto it = joined.rbegin(); it != joined.rend(); ++it) // the same stretch again, or nearly
                if (it->above == d.above && std::abs(it->y - d.y) < 1 && d.left < it->right + 24 && d.right > it->left - 24) { last = &*it; break; }
            if (last) {
                if (m_path[d.from].mode != Mode::Spider && !isFlying(m_path[d.from].mode)) last->jumps.push_back({last->to, d.from});
                if (d.right >= last->right) { last->right = d.right; last->runOff = d.runOff; last->to = d.to; }
                last->left = std::min(last->left, d.left);
                continue;
            }
            for (auto it = joined.rbegin(); it != joined.rend(); ++it) if (it->above == d.above) { last = &*it; break; }
            if (last && std::abs(last->y - d.y) < 1 && d.left - last->right < 165 && idea(m_path[d.from].t, 31, 5) < 3
                && m_path[d.from].mode != Mode::Spider && !isFlying(m_path[d.from].mode)) {
                last->jumps.push_back({last->to, d.from});
                last->to = d.to;
                last->right = d.right;
                last->runOff = d.runOff;
            } else joined.push_back(d);
        }
        for (auto& d : joined) deck(d);
        m_decks = std::move(joined);
    }
    void deck(Deck& d) {
        enter(m_path[size_t(d.from)].t);
        // Rarely a whole number of blocks, so they all stretch or shrink a touch to fit.
        float const cy = d.above ? d.y + 15 : d.y - 15;
        auto free = [&](Shape const& s, float m) { return std::all_of(s.begin(), s.end(), [&](Part const& p) { return clear(p, 0, 0, m); }); };
        // Anything of it the player would hit from the side goes: it must have flown past there.
        auto probe = [&](float l, float r) { return free({{id::Block, (l + r) / 2, cy, 0, 0, false, (r - l) / 30}}, -2.2f); }; // resting on it is not the same as being inside it
        if (d.right - d.left < 4) d.right = d.left + 4;
        while (d.right - d.left > 24 && !probe(d.left, d.left + 6)) d.left += 6;
        while (d.right - d.left > 24 && !probe(d.right - 6, d.right)) d.right -= 6;
        // Very short ones may grow, but only into free space.
        auto open = [&](float l, float r) { return free({{id::Block, (l + r) / 2, cy, 0, 0, false, (r - l) / 30}}, -.05f); };
        for (int i = 0; i < 12 && d.right - d.left < 24; ++i) {
            if (open(d.right, d.right + 2)) d.right += 2;
            if (open(d.left - 2, d.left)) d.left -= 2;
        }
        int const n = std::max(1, int(std::lround((d.right - d.left) / kCell)));
        float const wide = (d.right - d.left) / kCell / float(n), step = kCell * wide;
        Shape s;
        for (int i = 0; i < n; ++i) s.push_back({id::Block, d.left + step * (float(i) + .5f), cy, 0, 0, false, wide});
        // The back of it follows the same manner as every island.
        int const w = n;
        float const back = d.above ? 30.f : -30.f, l = d.left + step / 2, r = d.right - step / 2;
        Shape body;
        if (w >= 3) switch (m_look) {
            case 0: break;
            case 1: for (int i = 1; i < w - 1; ++i) body.push_back({id::Block, l + step * float(i), cy + back, 0, 0, false, wide}); break;
            case 2: body.push_back({id::Block, (d.from / 7) % 2 ? l : r, cy + back, 0, 0, false, wide}); break;
            default: body.push_back({id::Block, l, cy + back, 0, 0, false, wide}); body.push_back({id::Block, r, cy + back, 0, 0, false, wide});
        }
        if (w < 3) { // a landing of a block or two stands on something, instead of floating there as a lone square
            float const mid = (d.left + d.right) / 2;
            auto base = [&](int rows, int feet) {
                Shape b;
                for (int i = 1; i < rows; ++i) b.push_back({id::Block, mid, cy + back * float(i), 0, 0, false, w == 1 ? wide : 1.f});
                for (int i = 0; i < feet; ++i) b.push_back({id::Block, mid + 30 * (float(i) - float(feet - 1) / 2), cy + back * float(rows), 0, 0, false, feet == 1 && w == 1 ? wide : 1.f});
                return b;
            };
            bool const tall = m_look >= 2;
            // With the floor in reach a plain post goes all the way down, and needs no foot of its own.
            bool const stands = !column(mid, cy + back, w == 1 ? wide : 1.f, d.above, 8, m_margin + 8).empty();
            if (stands) { if (auto const b = base(1, 1); fits(b, 0, 0, 4) && free(b, 8)) body = b; }
            if (body.empty()) for (auto const& b : {base(tall ? 3 : 1, 3), base(tall ? 2 : 1, tall ? 1 : 3), base(2, 1), base(1, 1)}) {
                if (std::any_of(b.begin(), b.end(), [](Part const& p) { return p.dy < kGround + 16; }) || !fits(b, 0, 0, 4) || !free(b, 8)) continue;
                body = b;
                break;
            }
        }
        if (fits(body, 0, 0, 2) && free(body, 6)) s.insert(s.end(), body.begin(), body.end());
        place(outline(s), 0, 0, d.above, true);
    }
    // Spikes on a platform, filling exactly the stretch the jump clears.
    void jump(Deck const& d, int from, int to) {
        float const y = d.above ? d.y - 15 : d.y + 15;
        Part const spike{id::Spike, 0, y, d.above ? 180.f : 0.f};
        float first = 0, last = 0;
        for (float x = m_path[from].x; x <= m_path[to].x; x += 1) if (clear(spike, x, 0, m_margin)) { if (first == 0) first = x; last = x; }
        if (first == 0 || first - 15 < d.left || last + 15 > d.right) return;
        float const wide = last - first;
        int n = int(wide / 30) + 1;
        std::vector<float> xs;
        if (m_d < 0.35f || n == 1) xs = {(first + last) / 2};
        else if (m_d < 0.62f) xs = {(first + last) / 2 - 15, (first + last) / 2 + 15};
        else if (n <= 4) for (int i = 0; i < n; ++i) xs.push_back(first + wide * float(i) / float(std::max(1, n - 1)));
        else xs = {first, first + 30, last - 30, last}; // long jumps: a pair at either end
        Shape s;
        for (float x : xs) if (vacant({x, y, 14.8f, 14.f}, 0)) s.push_back({id::Spike, x, y, spike.rot});
        place(s, 0, 0, !d.above ? false : true);
    }

    // ---- the wave ----
    // Measured in over seven hundred wave parts of real levels: two walls run along the route the whole way, at a steady
    // distance, and turn where it turns. Where the clicks come too fast for that they stay level, with teeth.
    struct Bend { float x, h; };
    // The wall on one side as a line of slopes and level stretches. Heights count away from the path.
    // Where loose(x) says so the wall keeps its distance instead, and the dips it skips are reported.
    template <class L> std::vector<Bend> wall(int from, int to, float x0, float x1, float dir, float smallest, L&& loose, std::vector<Bend>& dips) const {
        int const n = int(x1 - x0) + 1;
        std::vector<float> f(static_cast<size_t>(n));
        for (int i = 0, k = from; i < n; ++i) {
            float const x = x0 + float(i);
            while (k + 1 < to && m_path[size_t(k + 1)].x < x) ++k;
            auto const &a = m_path[size_t(k)], &b = m_path[size_t(k + 1)];
            float const u = b.x > a.x ? std::clamp((x - a.x) / (b.x - a.x), 0.f, 1.f) : 0.f;
            f[size_t(i)] = dir * (a.y + (b.y - a.y) * u);
        }
        // Dips too narrow to build into are bridged.
        auto sweep = [&](std::vector<float> const& v, int w, bool most) {
            std::vector<float> out(v.size());
            for (int i = 0; i < n; ++i) {
                float best = v[size_t(i)];
                for (int k = std::max(0, i - w); k <= std::min(n - 1, i + w); ++k) best = most ? std::max(best, v[size_t(k)]) : std::min(best, v[size_t(k)]);
                out[size_t(i)] = best;
            }
            return out;
        };
        int const w = int(smallest);
        auto bridged = sweep(sweep(f, w, true), w, false);
        for (int i = 0; i < n;) {
            if (bridged[size_t(i)] < f[size_t(i)] + .01f) { ++i; continue; }
            int const a = i;
            while (i < n && bridged[size_t(i)] >= f[size_t(i)] + .01f) ++i;
            // Only the end of a deep one got filled? Then the wall reaches down into it, point and all.
            int const l = std::max(0, a - 14), h = std::min(n - 1, i + 13);
            bool const deep = f[size_t(l)] > f[size_t(a)] + 10 && f[size_t(h)] > f[size_t(std::max(a, i - 1))] + 10;
            if (!deep) for (int k = a; k < i; ++k) f[size_t(k)] = bridged[size_t(k)];
        }
        for (int i = 0; i < n;) {
            if (!loose(x0 + float(i))) { ++i; continue; }
            int const a = i;
            while (i < n && loose(x0 + float(i))) ++i;
            int const b = i - 1;
            if (b - a < 150) continue;
            auto const wideAway = sweep(sweep(f, 150, true), 150, false);
            auto const near_ = f;
            for (int k = a; k <= b; ++k)
                f[size_t(k)] = std::max(near_[size_t(k)], std::min({wideAway[size_t(k)], near_[size_t(a)] + float(k - a), near_[size_t(b)] + float(b - k)}));
            for (int k = a + 12; k <= b - 12; ++k) {
                float const h = near_[size_t(k)];
                if (f[size_t(k)] - h > 44 && h <= near_[size_t(k - 1)] && h < near_[size_t(k + 1)] && h < near_[size_t(k - 10)] && h < near_[size_t(k + 10)]) dips.push_back({x0 + float(k), h});
            }
        }
        struct Run { int a, b, way; };
        auto runs = [&] {
            std::vector<Run> out;
            for (int i = 0; i + 1 < n; ++i) {
                float const d = f[size_t(i + 1)] - f[size_t(i)];
                int const way = d > .5f ? 1 : d < -.5f ? -1 : 0;
                if (!out.empty() && out.back().way == way) out.back().b = i + 1;
                else if (!out.empty() && i + 2 < n && i > 0 && std::abs(f[size_t(std::min(n - 1, i + 3))] - f[size_t(i)] - float(out.back().way * 3)) < .9f) out.back().b = i + 1;
                else out.push_back({i, i + 1, way});
            }
            return out;
        };
        // Steps too small to be worth a slope are levelled, always away from the path.
        for (int round = 0; round < 60; ++round) {
            bool changed = false;
            for (auto const& r : runs()) {
                if (r.way == 0 || r.b - r.a >= 13 || r.a < 3 || r.b > n - 4) continue;
                float const high = std::max(f[size_t(r.a)], f[size_t(r.b)]);
                int a = r.a, b = r.b; // the low side, as far as it stays low
                if (r.way > 0) while (a > 0 && f[size_t(a - 1)] < high - .01f && r.a - a < 400) --a;
                else while (b < n - 1 && f[size_t(b + 1)] < high - .01f && b - r.b < 400) ++b;
                float low = high;
                for (int i = a; i <= b; ++i) low = std::min(low, f[size_t(i)]);
                if (high - low > 14) { a = r.a; b = r.b; }
                for (int i = std::max(0, a - 15); i <= std::min(n - 1, b + 15); ++i) {
                    float const off = float(i < a ? a - i : i > b ? i - b : 0), up = high - off;
                    if (up > f[size_t(i)] + .01f) { f[size_t(i)] = up; changed = true; }
                }
                if (changed) break;
            }
            if (!changed) break;
        }
        std::vector<Bend> out{{x0, f[0]}};
        auto const all = runs();
        for (size_t i = 1; i < all.size(); ++i) {
            auto const &p = all[i - 1], &q = all[i];
            // Where the two lines really meet, taken from the middle of each.
            int const pm = (p.a + p.b) / 2, qm = (q.a + q.b) / 2;
            float x = float(q.a);
            if (p.way != q.way) x = (f[size_t(qm)] - f[size_t(pm)] + float(p.way * pm - q.way * qm)) / float(p.way - q.way);
            x = std::clamp(x, float(q.a) - 3, float(q.a) + 3);
            out.push_back({x0 + x, f[size_t(pm)] + float(p.way) * (x - float(pm))});
        }
        out.push_back({x0 + float(n - 1), f.back()});
        return out;
    }

    void corridors() {
        int const size = int(m_path.size());
        for (int i = 0; i < size;) {
            if (m_path[size_t(i)].mode != Mode::Wave) { ++i; continue; }
            int from = i;
            while (i < size && m_path[size_t(i)].mode == Mode::Wave) ++i;
            int const to = i - 1;
            float const x0 = m_path[size_t(from)].x + 62, x1 = m_path[size_t(to)].x - (i < size ? 24.f : 0.f);
            if (x1 - x0 < 60 || m_path[size_t(from)].half < 12) continue;
            float const v = (m_path[size_t(to)].x - m_path[size_t(from)].x) / float(std::max(1, to - from));
            // Turning late by n steps carries the wave n up and n along, so it ends up two n closer to the wall.
            float const box = boxOf(m_path[size_t(from)]);
            float const room = std::clamp(2 * box + v * knowledge().window(m_cfg.difficulty, .5), 2 * box + 5, 97.f);
            auto time = [&](float x) { return m_path[size_t(std::clamp(from + int((x - m_path[size_t(from)].x) / v), from, to))].t; };
            // One part in six opens up: only the corners are marked, with points, posts and saws.
            auto open = [&](double t) { return idea(t, 61, 6) == 0; };
            for (float x = x0; x < x1; x += kCell) if (!open(time(x))) m_walled.insert(col(x));
            m_walling = true;
            for (bool above : {true, false}) side(from, to, x0, x1, above, room, box, time, open);
            m_walling = false;
        }
    }
    template <class T, class O> void side(int from, int to, float x0, float x1, bool above, float room, float box, T&& time, O&& open) {
        float const dir = above ? 1.f : -1.f, rot = above ? 180.f : 0.f;
        std::vector<Bend> dips;
        // Now and then only one wall follows the route, while the other stays level with a saw in every dip.
        auto const bends = wall(from, to, x0, x1, dir, 40, [&](float x) { double const t = time(x); return !open(t) && idea(t, 64, 3) == 0 && (idea(t, 65, 2) == 0) == above; }, dips);
        // The wall goes on in one manner for a good while: a plain edge, a thick one, or a second edge behind the first.
        auto manner = [&](double t) { return int(phraseChoice(m_cfg.seed, int(std::floor((t - m_line.origin) / (m_line.beat * 16))), 62, 3)); };
        auto add = [&](Shape const& s) {
            Shape kept;
            for (auto const& p : s) {
                auto const b = looks(p, 0, 0);
                if (b.y - b.hh < kGround + 1 || !vacant(b, -2.5f, true) || !clear(p, 0, 0, (room - 2 * box) * .4f)) continue;
                kept.push_back(p);
            }
            if (!kept.empty()) place(kept, 0, 0, above);
        };
        // Closed off wherever the walls begin or end, so there's no going round the outside.
        bool was = true;
        auto seal = [&](float x, int how) { // stands behind the last bit of wall, where no portal gets in the way
            auto const& border = above ? m_high : m_low;
            auto it = border.find(col(x));
            if (it == border.end()) return;
            float top = -1e9f;
            for (size_t i = 0; i + 1 < bends.size(); ++i) for (float at : {x - 15, x, x + 15}) {
                auto const &a = bends[i], &b = bends[i + 1];
                if (b.x > a.x && at >= a.x - 1 && at <= b.x + 1) top = std::max(top, a.h + (b.h - a.h) * (at - a.x) / (b.x - a.x));
            }
            if (top < -1e8f) return;
            Shape post;
            for (float h = top + room + (how == 1 ? 72.f : 45.f); h - 15 < dir * it->second && post.size() < 30; h += 30) {
                Part const b{id::Block, x, dir * h};
                if (b.dy > kGround + 16 && clear(b, 0, 0, (room - 2 * box) * .4f)) post.push_back(b);
            }
            add(outline(post));
        };
        for (size_t i = 0; i + 1 < bends.size(); ++i) {
            auto const &a = bends[i], &b = bends[i + 1];
            float const len = b.x - a.x, rise = b.h - a.h;
            if (len < 2) continue;
            bool const level = std::abs(rise) < len * .5f;
            double const t = time((a.x + b.x) / 2);
            bool const opened = open(t);
            if (opened != was) seal(opened ? a.x - 15 : a.x + 15, manner(opened ? time(a.x - 20) : t));
            was = opened;
            if (opened) { corner(bends, i, above, room, box, t); continue; }
            int const how = manner(t), n = std::max(1, int(std::lround(len / kCell)));
            float const cell = len / float(n), scale = cell / kCell;
            Shape s, behind;
            for (int k = 0; k < n; ++k) {
                float const x = a.x + cell * (float(k) + .5f), h = a.h + room + rise * (float(k) + .5f) / float(n);
                if (level) {
                    s.push_back({id::Block, x, dir * (h + 15), 0, 0, false, scale});
                    if (how == 1) s.push_back({id::Block, x, dir * (h + 45), 0, 0, false, scale});
                    if (how == 2) behind.push_back({id::Block, x, dir * (h + 90), 0, 0, false, scale});
                } else {
                    bool const falls = (rise > 0) != above; // as seen on screen
                    s.push_back({id::Slope, x, dir * h, rot, 0, falls, 1, scale});
                    if (how == 1) s.push_back({id::Block, x, dir * (h + cell), 0, 15, false, 1, scale});
                    if (how == 2) behind.push_back({id::Slope, x, dir * (h + 75), rot, 0, falls, 1, scale});
                }
            }
            if (level) { s = outline(s); behind = outline(behind); }
            add(s);
            add(behind);
            // Teeth on the level parts, as big as there is room for.
            float const spare = room - box;
            if (level && len > 44 && spare > 15) {
                bool const big = spare > 32;
                int const m = std::max(1, int((len - 8) / kCell));
                Shape teeth;
                for (int k = 0; k < m; ++k) teeth.push_back({big ? id::Spike : id::SmallSpike, (a.x + b.x) / 2 + kCell * (float(k) - float(m - 1) / 2), dir * (a.h + room - (big ? 15.f : 7.f)), rot});
                std::erase_if(teeth, [&](Part const& p) { return !clear(p, 0, 0, std::min(8.f, spare - (big ? 24.f : 11.f))); });
                add(teeth);
            }
        }
        for (auto const& d : dips) {
            float y, level = 1e9f;
            for (size_t i = 0; i + 1 < bends.size(); ++i) if (d.x >= bends[i].x && d.x <= bends[i + 1].x && bends[i + 1].x > bends[i].x)
                level = bends[i].h + (bends[i + 1].h - bends[i].h) * (d.x - bends[i].x) / (bends[i + 1].x - bends[i].x) + room;
            for (int size : {2, 1, 0}) {
                Shape const saw{{id::Saw[size], 0, 0}};
                if (!settle(saw, d.x, above, std::max(2.f, (room - 2 * box) * .45f), y) || dir * y + id::SawRadius[size] > level + 8 || !fits(saw, d.x, y, 2)) continue;
                place(saw, d.x, y, above);
                break;
            }
        }
        if (!was) seal(bends.back().x - 15, manner(time(bends.back().x - 15)));
    }
    // In the open parts only the turns are marked: a point where the wave comes closest, a saw in the hollows.
    void corner(std::vector<Bend> const& bends, size_t i, bool above, float room, float box, double t) {
        if (i == 0) return;
        auto const &a = bends[i - 1], &b = bends[i], &c = bends[i + 1];
        float const dir = above ? 1.f : -1.f, m = std::max(3.f, (room - box) / 2);
        bool const falls = b.h - a.h < (a.x - b.x) * .5f, rises = c.h - b.h > (c.x - b.x) * .5f;
        float y;
        if (falls && rises) {
            int const reach = std::clamp(int(std::min(b.x - a.x, c.x - b.x) / kCell), 1, 3);
            bool const post = idea(t, 63, 2) == 0;
            for (int size = reach; size >= 1; --size) {
                Shape const s = post ? island(size > 1 ? 2 : 1, above, false, true) : wedge(size, above);
                if (settle(s, b.x, above, m, y) && fits(s, b.x, y, 4)) { place(s, b.x, y, above); return; }
            }
        } else if (!falls && !rises && std::min(b.x - a.x, c.x - b.x) > 40) {
            Shape const s{{id::Saw[1], 0, 0}};
            if (settle(s, b.x, above, m + 6, y) && fits(s, b.x, y, 4)) place(s, b.x, y, above);
        }
        (void)dir;
    }

    // Where flying ends, a wall above and below the portal. Without it you could sail over the top of whatever comes next.
    void exits() {
        for (size_t i = 1; i < m_path.size(); ++i) {
            if (!isFlying(m_path[i - 1].mode) || isFlying(m_path[i].mode)) continue;
            enter(m_path[i].t);
            float px = m_path[i].x, py = m_path[i].y;
            for (auto const& o : *m_fixed) if (o.id == id::portal(m_path[i].mode) && std::abs(o.x - px) < 70) { px = o.x; py = o.y; break; }
            for (bool above : {false, true}) {
                float const dir = above ? 1.f : -1.f;
                auto const& border = above ? m_high : m_low;
                Shape best;
                float missing = 1e9f;
                for (float shift : {0.f, 15.f, -15.f, 30.f, -30.f, 45.f, 60.f, 75.f}) {
                    float const x = px + shift;
                    auto it = border.find(col(x));
                    if (it == border.end()) continue;
                    float end = it->second; // as far as the border reaches on either side, which needn't be the same
                    for (int k = it->first - 5; k <= it->first + 3; ++k)
                        if (auto q = border.find(k); q != border.end() && (q->second - end) * dir > 0) end = q->second;
                    float const from = std::abs(shift) < 34 ? py + dir * 44 : m_path[i].y + dir * 20;
                    Shape s;
                    float holes = std::abs(shift) * .1f;
                    for (float y = snapped(from + dir * 15, above, 30); (end - y) * dir > 0; y += dir * 30) {
                        Part const b{id::Block, x, y};
                        if (clear(b, 0, 0, 5) && vacant(looks(b, 0, 0), -1)) s.push_back(b); // close, however roomy the level: a gap here is a way out
                        else holes += s.empty() ? 12.f : 40.f; // right at the portal a wall or platform may be doing the job already
                    }
                    if (s.empty() || holes >= missing) continue;
                    missing = holes;
                    best = s;
                }
                if (best.empty()) continue;
                int const c = col(best[0].dx);
                if (above) for (int k = c - 5; k <= c + 1; ++k) if (m_high.contains(k)) m_roof.insert(k);
                place(outline(best), 0, 0, above);
            }
        }
    }

    // ---- gates ----
    std::vector<Event> events() const {
        std::vector<Event> out;
        size_t at = 1;
        for (size_t n = 0; n < m_inputs.size(); ++n) {
            while (at + 1 < m_path.size() && m_path[at].t < m_inputs[n].t - 1e-6) ++at;
            if (at < 4 || at + 4 >= m_path.size()) continue;
            auto const& p = m_path[at];
            bool const steers = p.mode == Mode::Wave || p.mode == Mode::Ship;
            if (!m_inputs[n].down && !steers) continue;
            Event e{int(at), tickLength(m_path[at - 1], p), m_path[at].y - m_path[at - 1].y, 0, isFlying(p.mode)};
            if (std::abs(e.vy) > 20) e.vy = 0;
            // A ship keeps its speed, so an error in timing turns into a drift that keeps growing.
            if (p.mode == Mode::Ship && at > 4 && at + 5 < m_path.size()) {
                auto pull = [&](size_t i) { return m_path[i + 1].y - 2 * m_path[i].y + m_path[i - 1].y; };
                e.bend = (pull(at + 2) + pull(at + 3)) / 2 - (pull(at - 2) + pull(at - 3)) / 2;
            }
            // The comparison only holds until something else happens to the player.
            double until = p.t + 0.6;
            for (size_t k = n + 1; k < m_inputs.size(); ++k) if (p.mode != Mode::Ship && (m_inputs[k].down || steers)) { until = std::min(until, m_inputs[k].t + 0.03); break; }
            size_t end = at;
            while (end + 1 < m_path.size() && m_path[end].t < until) ++end;
            if (p.mode == Mode::Ship) for (size_t i = at; i < end; ++i) if (m_path[i].mode != Mode::Ship) { end = i; break; }
            e.limit = int(end);
            out.push_back(e);
        }
        return out;
    }
    // Clicking `ticks` late (or early, if negative) moves the rest of the path sideways by that much,
    // and up or down by however far the player would have carried on. Does that run into this?
    template <class F> bool off(Event const& e, int ticks, F&& solid) const {
        float const dx = e.speed * float(ticks), dy = e.vy * float(ticks);
        Ghost g{0, 0, 0, -1e9f, 0, Mode::Cube, false};
        for (int i = e.at; i <= e.limit; i += 2) {
            auto const& p = m_path[i];
            float const x = e.bend != 0 ? p.x : p.x + dx;
            float const y = e.bend != 0 ? p.y - e.bend * float(ticks) * float(i - e.at) : p.y + dy;
            g = {x, y, boxOf(p), i == e.at ? x - 3 : g.x, i == e.at ? y : g.y, p.mode, p.flipped};
            auto const c = solid(g);
            if (c == Death) return true;
            // Came down somewhere else than planned: from here on it's a different run, and it's alive.
            if (c == Safe && i > e.at + 12 && std::abs(y - m_path[i].y) > 2) return false;
        }
        return false;
    }
    static constexpr int kSteps[] = {1, 2, 3, 4, 5, 6, 8, 10, 13, 17, 22, 28, 36, 46};
    template <class F> int survives(Event const& e, int sign, F&& solid) const {
        for (int n : kSteps) if (off(e, n * sign, solid)) return n;
        return 60;
    }
    Contact anything(Ghost const& g) const {
        auto it = m_solid.find(col(g.x));
        Contact worst = Miss;
        if (it != m_solid.end()) for (auto const& [p, ox, oy] : it->second) worst = std::max(worst, contact(p, ox, oy, g));
        return worst;
    }
    int window(Event const& e, int sign) const {
        int n = survives(e, sign, [&](Ghost const& g) { return anything(g); });
        if (sign > 0) for (auto const& d : m_decks) // too late to jump: the platform has ended
            if (!d.runOff && std::abs(m_path[e.at].x - m_path[d.to].x) < 8 && std::abs(m_path[e.at].y - m_path[d.to].y) < 8)
                n = std::min(n, std::max(1, int((d.right - (m_path[e.at].x - m_path[e.at].half)) / e.speed)));
        return n;
    }

    void gates() {
        int number = 0, phrase = -1000, nth = 0;
        for (auto const& e : events()) {
            ++number;
            auto const& p = m_path[e.at];
            if (p.y - p.half < kGround + 5) continue; // still on the run-up
            if (p.mode == Mode::Wave && m_walled.contains(col(p.x))) continue; // the walls see to it
            int const ph = int(std::floor((p.t - m_line.origin) / (m_line.beat * 8)));
            if (ph != phrase) { phrase = ph; nth = 0; }
            aim(windowFor(p.t, nth++));
            enter(p.t);
            for (int sign : {1, -1}) {
                int const now = window(e, sign);
                if (now <= m_target) continue;
                struct Best { float score = 1e9f; Shape s; float x = 0, y = 0; bool above = false; } best;
                // A figure of four that repeats, so neighbours differ and the part still hangs together.
                constexpr int figures[4][4] = {{1, 0, 1, 2}, {1, 1, 0, 2}, {0, 1, 2, 1}, {1, 0, 2, 0}};
                int const turn = figures[idea(p.t, 41, 4)][size_t(nth + (sign > 0)) % 4];
                bool const spiky = turn == 1, gear = turn == 2 && p.mode != Mode::Wave;
                // Real layouts are mostly rows of three blocks and up. Worth a little timing, but less the tighter it gets.
                float const broad = std::min(1.1f, .1f + .07f * float(m_target));
                // A part is built from one or two shapes, used over and over. The next part gets others.
                constexpr int widths[2][6] = {{3, 1, 4, 2, 3, 5}, {4, 1, 3, 5, 2, 4}};
                int const mine = widths[e.flying][idea(p.t, 45, 6)];
                float const again = 1.5f + .35f * float(m_target);
                auto attempt = [&](Shape const& s, float x, bool above, float bonus, float extra = 0) {
                    float y;
                    if (p.mode != Mode::Wave && s[0].id == id::Block && std::abs(s[0].dx + 15.f * float(mine - 1)) < 1) bonus += again;
                    if (float(m_target) - bonus - 1.5f - .5f * float(m_target) >= best.score) return; // couldn't win even if it were perfect
                    if (!settle(s, x, above, m_margin + extra, y)) return;
                    float const exact = y;
                    bool const blocks = p.mode != Mode::Wave && s[0].id == id::Block;
                    for (float grid : {30.f, 15.f, 0.f}) {
                        if (grid > 0 && !blocks) continue;
                        float const neat = (grid > 20 ? 1 : grid > 0 ? .7f : 0) * (1.5f + .5f * float(m_target));
                        if (float(m_target) - bonus - neat >= best.score) break;
                        y = grid > 0 ? snapped(exact, above, grid) : exact;
                        if (!fits(s, x, y, m_space * .5f)) continue;
                        int const n = survives(e, sign, [&](Ghost const& g) {
                            Contact worst = Miss;
                            for (auto const& q : s) worst = std::max(worst, contact(q, x, y, g));
                            return worst;
                        });
                        if (n >= now) continue;
                        float const score = float(std::max(n, m_target)) - bonus - neat;
                        if (score < best.score) best = {score, s, x, y, above};
                        if (n <= m_target) break; // can't get any better than this
                    }
                };
                for (int step = 6; e.at + step <= e.limit; step += 9) for (bool above : {false, true}) {
                    float const x = m_path[e.at + step].x;
                    if (p.mode == Mode::Wave)
                        for (int size : {4, 3, 2, 1}) for (float shift : {0.f, -12.f, 12.f}) {
                            bool const band = size > 1 && idea(p.t, 42, 3) > 0; // whole phrases of one or the other
                            attempt(band ? chevron(size, above) : wedge(size, above), x + shift, above, .3f * float(size));
                        }
                    if (p.mode == Mode::Wave && idea(p.t, 43, 3) == 0) attempt({{id::Saw[1], 0, 0}}, x, above, 2.f);
                    if (gear) for (int size : {2, 1}) attempt({{id::Saw[size], 0, 0}}, x, above, broad * 5 + float(size));
                    for (int w : {6, 5, 4, 3, 2, 1}) for (float shift : {0.f, 15.f * float(w), -15.f * float(w)})
                        for (bool tips : {false, true}) // the section's own style first, the other if it's needed
                            attempt(island(w, above, sign < 0, tips || w == 1), x + shift, above, broad * float(w) + (tips == spiky ? 1.5f : 0.f)
                                - (p.mode == Mode::Wave ? 6.f : 0.f)); // slopes come first for the wave
                }
                // Jumping too early: something low overhead just before the edge.
                if (sign < 0 && !e.flying && p.mode != Mode::Spider) for (int w : {3, 2}) for (float back : {10.f, 25.f, 40.f, 60.f})
                    for (bool tips : {false, true}) attempt(island(w, !p.flipped, true, tips), p.x - back - 15.f * float(w), !p.flipped, .25f * float(w) + (tips == spiky ? 1.5f : 0.f), 6);
                if (best.score > 1e8f) continue;
                place(best.s, best.x, best.y, best.above);
                m_gates.push_back({best.x, best.y, best.above, e.flying});
                if (e.flying && p.mode != Mode::Wave) tower(best.s, best.x, best.y, best.above);
                // Facing pairs are an idea of their own, for some phrases. Elsewhere one side is enough.
                if (idea(p.t, 44, e.flying ? 2 : 4) == 0) this->partner(e, best.s, best.x, best.above);
            }
        }
    }

    // The same shape again on the other side of the path, facing the first. Only for small ones,
    // and only where it leaves the click exactly as hard as it was meant to be.
    void partner(Event const& e, Shape s, float x, bool above) {
        if (s.empty() || s.size() > 5 || std::any_of(s.begin(), s.end(), [](Part const& p) { return p.id != id::Block && p.id != id::Spike; })) return;
        for (auto& p : s) {
            p.dy = -p.dy;
            if (p.id == id::Spike) p.rot = 180 - p.rot;
            else p.edges = (p.edges & 10) | (p.edges & 1 ? 4 : 0) | (p.edges & 4 ? 1 : 0);
        }
        float y;
        if (!settle(s, x, !above, std::max(m_margin + 4, 14.f), y)) return;
        if (m_path[e.at].mode != Mode::Wave) y = snapped(y, !above, 30);
        if (!fits(s, x, y, m_space * .5f)) return;
        for (int sign : {1, -1}) if (survives(e, sign, [&](Ghost const& g) {
            Contact worst = Miss;
            for (auto const& q : s) worst = std::max(worst, contact(q, x, y, g));
            return worst;
        }) < m_target) return;
        place(s, x, y, !above);
        if (e.flying && m_path[e.at].mode != Mode::Wave) tower(s, x, y, !above);
    }

    // A column of whole blocks from just behind (x, y) to the floor or ceiling. Empty when something is in the way,
    // when it would be taller than it should, or when it wouldn't come out even.
    Shape column(float x, float y, float wide, bool above, int most, float m) const {
        auto const& border = above ? m_high : m_low;
        float const dir = above ? 1.f : -1.f, hw = 15 * wide;
        auto a = border.find(col(x - hw + 1)), b = border.find(col(x + hw - 1));
        if (a == border.end() || b == border.end() || a->second != b->second || (above && !m_roof.contains(a->first))) return {};
        float const rows = (a->second - (y + dir * 15)) * dir / 30;
        int const n = int(std::lround(rows));
        if (n < 1 || n > most || std::abs(rows - float(n)) > .05f) return {};
        Shape s;
        for (int i = 1; i <= n; ++i) {
            Part const q{id::Block, x, y + dir * 30 * float(i), 0, 10, false, wide};
            auto const b2 = looks(q, 0, 0);
            if (!clear(q, 0, 0, m) || !vacant({b2.x, b2.y + dir * 2, b2.hw, b2.hh - 2}, 0)) return {};
            // Not right alongside something else either.
            if (i > 1 && !vacant({b2.x, b2.y + dir * 2, b2.hw + 12, b2.hh - 2}, 0)) return {};
            s.push_back(q);
        }
        return s;
    }
    // In flying parts an island grows out of the floor or the ceiling where it can.
    void tower(Shape const& s, float x, float y, bool above) {
        float const dir = above ? 1.f : -1.f;
        float deep = -1e9f;
        for (auto const& q : s) if (q.id == id::Block) deep = std::max(deep, q.dy * dir);
        std::vector<Part> ends;
        for (auto const& q : s) if (q.id == id::Block && std::abs(q.dy * dir - deep) < 1) ends.push_back(q);
        if (ends.empty()) return;
        std::sort(ends.begin(), ends.end(), [](Part const& a, Part const& b) { return a.dx < b.dx; });
        std::vector<Part> use;
        if (ends.size() <= 2) use = ends;
        else if (m_look % 2) use = {ends.front(), ends.back()};
        else use = ends.size() % 2 ? std::vector<Part>{ends[ends.size() / 2]} : std::vector<Part>{ends[ends.size() / 2 - 1], ends[ends.size() / 2]};
        Shape all;
        for (auto const& q : use) {
            auto const c = column(x + q.dx, y + q.dy, q.wide, above, 12, m_margin + 8);
            if (c.empty()) return;
            all.insert(all.end(), c.begin(), c.end());
        }
        if (use.size() == 2 && std::abs(use[1].dx - use[0].dx) < 31) for (auto& q : all) q.edges = q.dx < x + (use[0].dx + use[1].dx) / 2 ? 8 : 2;
        place(all, 0, 0, above);
        m_towers.push_back({x, y, above, true});
    }

    // Platforms stand on the floor: one post under a small one, a pair under a wide one.
    void legs() {
        for (auto const& d : m_decks) {
            auto const& p = m_path[size_t(d.from)];
            if (p.mode == Mode::Wave || d.right - d.left > 30 * 14) continue;
            enter(p.t);
            float const dir = d.above ? 1.f : -1.f, cy = d.y + dir * 15;
            // The deepest block the platform has in each of its columns.
            std::map<int, Put const*> deep;
            int group = -1;
            for (auto const& o : *m_fixed) if (o.id == id::Block && std::abs(o.y - cy) < 1 && o.x > d.left - 1 && o.x < d.right + 1) { group = o.group; break; }
            if (group < 0) continue;
            for (auto const& o : *m_fixed) if (o.id == id::Block && o.group == group) {
                auto& q = deep[int(std::lround(o.x))];
                if (!q || (o.y - q->y) * dir > 0) q = &o;
            }
            std::vector<Put const*> all;
            for (auto const& [x, o] : deep) all.push_back(o);
            float most = -1e9f;
            for (auto o : all) most = std::max(most, o->y * dir);
            std::vector<Put const*> feet;
            for (auto o : all) if (std::abs(o->y * dir - most) < 1) feet.push_back(o);
            if (feet.empty()) continue;
            size_t const n = feet.size();
            std::vector<std::vector<Put const*>> plans;
            if (n >= 4 && m_look != 1) plans.push_back({feet[m_look == 0 ? 1 : 0], feet[n - (m_look == 0 ? 2 : 1)]});
            plans.push_back({feet[n / 2]});
            if (n >= 2) { plans.push_back({feet[0]}); plans.push_back({feet[n - 1]}); }
            for (auto const& plan : plans) {
                Shape s;
                for (auto o : plan) {
                    auto const c = column(o->x, o->y, o->wide, d.above, 8, m_margin + 8);
                    if (c.empty()) { s.clear(); break; }
                    s.insert(s.end(), c.begin(), c.end());
                }
                if (s.empty()) continue;
                place(s, 0, 0, d.above);
                break;
            }
        }
    }

    // A long dash is a straight line. Rows above and below turn it into a passage, one pair every two beats.
    void dashes() {
        for (size_t i = 0; i < m_path.size();) {
            if (!m_path[i].dashing) { ++i; continue; }
            size_t const from = i;
            while (i < m_path.size() && m_path[i].dashing) ++i;
            enter(m_path[from].t);
            int n = 0;
            for (double t = m_path[from].t + .3; t < m_path[i - 1].t - .25; t += m_line.beat * 2, ++n) {
                size_t k = from;
                while (k + 1 < i && m_path[k].t < t) ++k;
                for (bool above : {false, true}) {
                    bool done = false;
                    for (int w : {5, 4, 3}) for (float shift : {0.f, 30.f, 60.f, 90.f}) { // a portal or orb may be in the way
                        float const x = m_path[k].x + shift;
                        Shape const s = island(w, above, n % 2 == 0, (n + above) % 2 == 0);
                        float y;
                        if (done || x + 90 > m_path[i - 1].x || !settle(s, x, above, std::max(m_margin, 20.f), y)) continue;
                        y = snapped(y, above, 15);
                        if (!fits(s, x, y, 14)) continue;
                        place(s, x, y, above);
                        done = true;
                    }
                }
            }
        }
    }

    // ---- the border ----
    void heights() {
        std::map<int, std::vector<int>> phrases;
        for (auto const& [c, all] : m_at) phrases[int(std::floor((all.front().t - m_line.origin) / (m_line.beat * 8)))].push_back(c);
        for (auto const& [ph, cols] : phrases) {
            float lo = 1e9f, hi = -1e9f;
            // A cube or ball can't fly away, so its floor is close and it only gets a ceiling where it walks on one.
            bool flying = false, flipped = false;
            for (int c : cols) {
                lo = std::min(lo, m_edge[c].first);
                hi = std::max(hi, m_edge[c].second);
                for (auto const& p : m_at[c]) { flying |= isFlying(p.mode); flipped |= p.flipped || p.mode == Mode::Spider; }
            }
            float const room = (flying ? 6.f + (5.f - 6.f) * m_d : 4.f) * kCell;
            if (flying || flipped) m_roof.insert(cols.begin(), cols.end());
            for (int c : cols) {
                m_low[c] = std::max(kGround, std::floor((lo - room) / kCell) * kCell);
                m_high[c] = std::ceil((hi + room) / kCell) * kCell;
            }
        }
    }
    void rails() {
        int const start = m_at.begin()->first;
        for (bool above : {false, true}) {
            auto const& h = above ? m_high : m_low;
            float before = -1;
            for (auto const& [c, y] : h) {
                if (above && ((c < start + 14 && !m_walled.contains(c)) || !m_roof.contains(c))) { before = -1; continue; }
                float const x = c * kCell + 15, out = above ? 30.f : -30.f;
                Shape s;
                bool const ground = !above && y <= kGround + 1;
                if (!ground) s.push_back({id::Block, x, y + out / 2, 0, above ? 4 : 1});
                if (before >= 0 && std::abs(before - y) > 1) { // step to the next level
                    bool const inward = above ? before > y : before < y;
                    float const at = inward ? x : x - 30;
                    for (float q = std::min(before, y) + 15; q < std::max(before, y); q += 30)
                        if (q > kGround && !(at == x && std::abs(q - (y + out / 2)) < 1)) s.push_back({id::Block, at, q, 0, 10});
                }
                if (Part const spike{id::Spike, x, y - out / 2, above ? 180.f : 0.f}; clear(spike, 0, 0, 30)
                    && !(before >= 0 && std::abs(before - y) > 1)) s.push_back(spike);
                before = y;
                // Steps can meet the spike of the column before: whatever is there already wins.
                // A block that only overlaps in part shrinks to what is left, because even a slit is a way out for a wave.
                for (auto& p : s) if (p.id == id::Block && !vacant(looks(p, 0, 0), -1)) {
                    bool done = false;
                    for (float wide : {.84f, .67f, .5f, .34f, .17f}) for (float dir : {-1.f, 1.f}) {
                        Part q = p;
                        q.wide = wide;
                        q.dx += dir * 15 * (1 - wide);
                        if (!done && vacant(looks(q, 0, 0), -1)) { p = q; done = true; }
                    }
                }
                std::erase_if(s, [&](Part const& p) { return !vacant(looks(p, 0, 0), -1) || !clear(p, 0, 0, 3); });
                if (!s.empty()) place(s, 0, 0, above);
            }
        }
    }

    // Flying sections could simply be flown around. So every few blocks a pillar reaches from the border
    // to just short of the path, always the same two blocks wide, and closes that off.
    void pillars() {
        int last[2] = {-1000, -1000};
        for (auto const& [c, e] : m_edge) {
            bool const flying = isFlying(m_at[c].front().mode);
            if (!flying || m_walled.contains(c) || m_walled.contains(c + 1)) continue;
            for (bool above : {false, true}) {
                int const since = c - last[above];
                if (since < 9) continue;
                if (std::any_of(m_towers.begin(), m_towers.end(), [&](Gate const& g) { return g.above == above && std::abs(col(g.x) - c) < 7; })) continue;
                auto const& border = above ? m_high : m_low;
                auto here = border.find(c), next = border.find(c + 1);
                if (here == border.end() || next == border.end() || here->second != next->second) continue;
                float const x = (c + 1) * kCell, dir = above ? -1.f : 1.f;
                // As far in as it goes while leaving the player and whatever is already there alone.
                Shape s;
                for (int i = 0; i < 40; ++i) {
                    float const y = here->second + dir * (15 + 30.f * float(i));
                    Part const l{id::Block, x - 15, y}, r{id::Block, x + 15, y};
                    if (!clear(l, 0, 0, 34) || !clear(r, 0, 0, 34) || !vacant(looks(l, 0, 0), 10) || !vacant(looks(r, 0, 0), 10)) break;
                    s.push_back(l);
                    s.push_back(r);
                }
                if (s.size() < 4) { if (since > 14) last[above] = c - 6; continue; }
                if (s.size() > 6) { // ends in a cap as wide as the other islands
                    Shape cap;
                    for (float side : {-45.f, 45.f}) cap.push_back({id::Block, x + side, s.back().dy});
                    if (std::all_of(cap.begin(), cap.end(), [&](Part const& p) { return clear(p, 0, 0, 34) && vacant(looks(p, 0, 0), 10); })) s.insert(s.end(), cap.begin(), cap.end());
                }
                s = outline(s);
                bool const ground = !above && here->second <= kGround + 1;
                if (!ground) for (int i : {0, 1}) s[size_t(i)].edges &= above ? ~1 : ~4; // grows out of the border
                place(s, 0, 0, above);
                last[above] = c;
            }
        }
    }

    // ---- scenery ----
    // Out of reach, but it follows the path up and down, so the level itself points where to go.
    void scenery() {
        float const near_ = 130.f + (90.f - 130.f) * m_d, gap = 40.f;
        int n = 0;
        double const step = m_line.beat * (m_d > .45f ? 1 : 2);
        for (double t = m_line.origin + step * std::ceil((1.5 - m_line.origin) / step); t < m_path.back().t - .5; t += step, ++n) {
            auto it = std::lower_bound(m_path.begin(), m_path.end(), t, [](PlayerSample const& p, double v) { return p.t < v; });
            if (it == m_path.end()) break;
            int const c = col(it->x);
            float lo = 1e9f, hi = -1e9f;
            for (int k = c - 3; k <= c + 3; ++k) if (auto e = m_edge.find(k); e != m_edge.end()) { lo = std::min(lo, e->second.first); hi = std::max(hi, e->second.second); }
            if (lo > 1e8f || lo < kGround + 60) continue;
            int const plan = idea(t, 51, 3);
            bool const wave = it->mode == Mode::Wave, flying = isFlying(it->mode);
            enter(t);
            for (bool above : {false, true}) {
                int const turn = (n + (above ? 2 : 0)) % 4; // four steps, then the same again
                Shape s;
                if (wave) { // nothing outside of its walls, saws where it has none
                    if (turn % 2 || m_walled.contains(c) || m_walled.contains(c - 3) || m_walled.contains(c + 3)) continue;
                    s = plan == 1 ? Shape{{id::Saw[2], 0, 0}} : saws(above, plan == 2);
                } else if (flying) { // saws in the open, between the towers
                    if (turn != 0) continue;
                    s = plan == 1 ? Shape{{id::Saw[2], 0, 0}} : saws(above, plan == 2);
                } else { // one thing at a time: a hanging block, or saws in the air
                    if (turn != 0 || (!above && plan != 2)) continue;
                    s = above && plan == 0 ? island(1, above, false, true, false) : plan == 1 ? Shape{{id::Saw[1], 0, 0}} : saws(above, n % 8 < 4);
                }
                float const x = it->x;
                for (float extra : {0.f, 20.f, 40.f}) {
                    float y = above ? hi + near_ + extra : lo - near_ - extra;
                    if (!wave) y = snapped(y, above, 30);
                    auto const low = m_low.find(c), high = m_high.find(c);
                    if (low == m_low.end() || y - 50 < low->second + 24 || y + 50 > high->second - 24) continue;
                    if (!fits(s, x, y, gap)) continue;
                    place(s, x, y, above);
                    break;
                }
            }
        }
    }

    void measure() {
        for (auto const& e : events()) if (m_path[e.at].y - m_path[e.at].half > kGround + 5)
            m_out.windows.push_back(window(e, 1) + window(e, -1) - 1);
    }

    struct Placed { Part part; float ox, oy; };
    struct Gate { float x, y; bool above, flying; };
    std::vector<PlayerSample> const& m_path;
    std::vector<InputEvent> const& m_inputs;
    Timeline const& m_line;
    Settings const& m_cfg;
    float m_d, m_margin = 0, m_space = 0;
    int m_target = 0, m_look = 0, m_family[2] = {0, 1}, m_groups = 0;
    std::map<int, std::vector<PlayerSample>> m_at;
    std::map<int, Edge> m_edge;
    std::map<int, std::vector<Box>> m_taken;
    std::map<int, std::vector<Placed>> m_solid;
    std::map<int, float> m_low, m_high;
    bool m_walling = false;
    std::set<int> m_walled; // columns where walls follow a wave on both sides
    std::set<std::pair<int, int>> m_cells;
    std::vector<Deck> m_decks;
    std::vector<Gate> m_gates, m_towers;
    std::set<int> m_roof; // columns that have a ceiling
    std::vector<Put> const* m_fixed = nullptr;
    Dressed m_out;
};
}

Dressed lay(std::vector<PlayerSample> const& path, std::vector<Put> const& live, std::vector<InputEvent> const& inputs,
    Timeline const& line, Settings const& cfg) {
    return Dresser(path, live, inputs, line, cfg).lay();
}
void dress(std::vector<PlayerSample> const& path, Dressed& level, std::vector<InputEvent> const& inputs,
    Timeline const& line, Settings const& cfg) {
    Dresser(path, {}, inputs, line, cfg).dress(level);
}

Settler::Settler(std::vector<PlayerSample> const& plan, Dressed& level) : m_plan(plan), m_level(level) {
    std::map<int, size_t> groups;
    for (size_t i = 0; i < level.fixed.size(); ++i) {
        auto const& p = level.fixed[i];
        float const left = p.x - 15 * p.wide;
        if (p.group) {
            auto [it, fresh] = groups.insert({p.group, m_batches.size()});
            if (!fresh) {
                auto& b = m_batches[it->second];
                b.left = std::min(b.left, left);
                b.pieces.push_back(i);
                continue;
            }
        }
        m_batches.push_back({left, {i}});
    }
    for (size_t i = 0; i < level.decks.size(); ++i) for (auto& b : m_batches) { // which platform is which
        auto const& p = level.fixed[b.pieces[0]];
        auto const& d = level.decks[i];
        if (p.group && b.deck < 0 && std::abs(b.left - d.left) < 1 && std::abs(p.y - (d.above ? d.y + 15 : d.y - 15)) < 1) { b.deck = int(i); break; }
    }
    std::stable_sort(m_batches.begin(), m_batches.end(), [](Batch const& a, Batch const& b) { return a.left < b.left; });
}

void Settler::tick(PlayerSample const& p, std::vector<Put>& out) {
    while (m_at + 1 < m_plan.size() && m_plan[m_at + 1].t <= p.t + 1e-6) ++m_at;
    if (m_plan.empty()) return;
    float const off = std::clamp(p.x - m_plan[m_at].x, -60.f, 60.f);
    for (; m_next < m_batches.size() && m_batches[m_next].left + off - p.x < 80; ++m_next) {
        auto const& b = m_batches[m_next];
        for (size_t i : b.pieces) { m_level.fixed[i].x += off; out.push_back(m_level.fixed[i]); }
        if (b.deck >= 0) { m_level.decks[size_t(b.deck)].left += off; m_level.decks[size_t(b.deck)].right += off; }
    }
}

void restyle(std::vector<Put>& pieces, Settings const& cfg, bool lines) {
    constexpr int saws[][3] = {{1707, 1706, 1705}, {188, 187, 186}, {1710, 1709, 1708}, {1736, 1735, 1734}, {98, 89, 88}};
    auto const& saw = saws[cfg.seed % std::size(saws)];
    std::vector<Put> out;
    out.reserve(pieces.size() * 3 / 2);
    for (auto p : pieces) {
        auto as = [&](int id, float rot) {
            Put q = p;
            q.base = p.id;
            q.id = id;
            q.rot = rot;
            out.push_back(q);
        };
        if (p.id == id::Block && lines && p.group && p.edges != 15) {
            // One line for every side that faces outwards. Blocks buried inside a shape draw nothing.
            for (int side = 0; side < 4; ++side) if (p.edges & (1 << side)) as(id::Line, 90.f * float(side));
        } else if (p.id == id::Block) as(id::Square, 0);
        else if (p.id == id::Slope) as(1338, p.rot);
        else if (p.id == id::Saw[0]) as(saw[0], p.rot);
        else if (p.id == id::Saw[1]) as(saw[1], p.rot);
        else if (p.id == id::Saw[2]) as(saw[2], p.rot);
        else out.push_back(p);
    }
    pieces = std::move(out);
}

size_t relax(std::vector<Put>& pieces, std::vector<Point> const& hits, bool drop) {
    std::set<int> moved;
    for (auto const& p : pieces) {
        float reach = 36;
        for (int i = 0; i < 3; ++i) if (p.id == id::Saw[i]) reach = id::SawRadius[i] * p.scale + 21;
        for (auto const& h : hits) if (std::abs(h.x - p.x) < reach && std::abs(h.y - p.y) < reach) { moved.insert(p.group); break; }
    }
    if (drop) std::erase_if(pieces, [&](Put const& p) { return moved.contains(p.group); });
    else for (auto& p : pieces) if (moved.contains(p.group)) p.y += 4.f * float(p.away);
    return moved.size();
}
}
