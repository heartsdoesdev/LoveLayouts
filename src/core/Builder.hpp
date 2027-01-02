#pragma once
#include "Library.hpp"
#include "Plan.hpp"
#include <cmath>
#include <random>
#include <set>
#include <utility>
#include <vector>

namespace love {
// Where earlier attempts went wrong. Everything before each point is kept exactly as it was;
// from there on the builder makes different choices.
class Rerolls {
public:
    void snag(double t) {
        m_same = std::abs(t - m_last) < 1.0 ? m_same + 1 : 0;
        m_last = t;
        double const from = std::max(0.0, t - 1.5 - 1.2 * m_same - .15 * m_same * m_same); // stuck? go back further
        std::erase_if(m_list, [&](auto const& r) { return r.first >= from; });
        m_list.push_back({from, ++m_count});
    }
    std::vector<std::pair<double, uint32_t>> const& list() const { return m_list; }
private:
    std::vector<std::pair<double, uint32_t>> m_list;
    double m_last = -100;
    int m_same = 0;
    uint32_t m_count = 0;
};

struct Step { std::vector<Put> puts; std::vector<bool> input; };

// Runs alongside the real game. Every physics tick it sees where the player is and
// places whatever that moment needs: a surface to land on, an orb to hit, a portal.
class LiveBuilder {
public:
    LiveBuilder(Timeline timeline, Settings cfg, Rerolls rerolls = {});
    void tick(PlayerSample const& p, Step& out);
    bool done(double t) const { return t >= m_line.end; }
    double end() const { return m_line.end; }

    std::vector<PlayerSample> const& path() const { return m_path; }
    std::vector<Put> const& puts() const { return m_puts; }
    std::vector<InputEvent> const& inputs() const { return m_inputs; }

private:
    void put(Step& out, Put p);
    void put(Step& out, int id, float x, float y) { put(out, Put{id, x, y}); }
    void surface(Step& out, float top, float sign, float fromX, float toX);
    void replan(double t);
    void learnDash(PlayerSample const& p);
    bool heldAt(double t) const;
    double flyHold(PlayerSample const& p, Tap const& tap);
    // Low enough that falling any further means the bottom of the map.
    bool sinking(PlayerSample const& p) const { return m_lifted && p.vy < 0 && p.y - p.half < kGround + kCell * 2.4f; }
    bool waveSoon(PlayerSample const& p) const;
    bool crossed(float x, float y, float hh = 15) const;
    void placeOrb(Step& out, PlayerSample const& p, Tap const& tap);
    void press(Step& out, double t, bool down);
    int phrase(double t) const { return int(std::floor((t - m_line.origin) / (m_line.beat * 8))); }
    void steer(Step& out, PlayerSample const& p, double until);
    void portalPut(Step& out, PlayerSample const& p, int id, float reach, float minY, float speed);
    void takeOff(float surfaceY, Mode mode);
    // The height everything is steered around, and how far up and down a platform may go.
    float lane() const { return m_band.locked() ? m_band.mid() : kLane; }
    float lowest() const { return m_band.locked() ? m_band.lo + kCell : kLane - kCell * 3; }
    float highest() const { return m_band.locked() ? m_band.hi - kCell : kLane + kCell * 4; }
    bool turnRound(Step& out, PlayerSample const& p, double until);

    Timeline m_line;
    Settings m_cfg;
    Style m_learned; // what real levels around this difficulty do
    Rerolls m_rerolls;
    size_t m_reroll = 0;
    std::mt19937 m_rng;
    uint32_t m_ideas = 1;
    std::set<std::pair<int, int>> m_cells;
    struct Spot { float x, y, half = 15; };
    std::vector<Spot> m_trail;
    Spot m_pressSpot{-1e6f, 0}, m_dashFrom{0, 0};
    int m_wavePhrase = -1, m_waveIndex = 0, m_waveStep = 0;
    float m_raise = 0, m_lower = 0; // how much narrower the flying lane is, in blocks
    int m_dashOrb = -1; // which orb the current dash came from: -1 not dashing, -2 done with it
    std::vector<PlayerSample> m_path;
    std::vector<Put> m_puts;
    std::vector<InputEvent> m_inputs;
    size_t m_tap = 0, m_mode = 0, m_speed = 0, m_twist = 0;
    bool m_armed = false, m_down = false, m_wasGround = true;
    double m_release = 0, m_portalAt = -1;
    Mode m_want = Mode::Cube;
    Band m_band, m_nextBand;
    float m_lastSurface = kGround, m_landing = 0;
    bool m_hasLanding = false;
    int m_drop = 0, m_lastBeat = -1000000;
    bool m_wasFlipped = false;
    double m_airSince = 0, m_flippedSince = -9, m_flipPortal = -9, m_lastSteer = -9, m_markTime = -9;
    float m_lastPortal = -1e6f;
    float m_roof = 0, m_floor = 0;
    int m_orbRun = 0, m_orbIndex = 0, m_orbPhrase = -1000;
    bool m_lifted = false, m_airTap = false;
};
}
