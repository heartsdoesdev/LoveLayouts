#pragma once
#include "Plan.hpp"
#include <cmath>
#include <random>
#include <set>
#include <utility>

namespace love {
struct Step { std::vector<Put> puts; std::vector<bool> input; };

// Runs alongside the real game. Every physics tick it sees where the player is and
// places whatever that moment needs: a surface to land on, an orb to hit, a portal.
class LiveBuilder {
public:
    LiveBuilder(Timeline timeline, Settings cfg);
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
    bool waveSoon(PlayerSample const& p) const;
    bool crossed(float x, float y, float hh = 15) const;
    void placeOrb(Step& out, PlayerSample const& p, Tap const& tap);
    void press(Step& out, double t, bool down);
    int phrase(double t) const { return int(std::floor((t - m_line.origin) / (m_line.beat * 8))); }
    void steer(Step& out, PlayerSample const& p, double until);
    void portalPut(Step& out, PlayerSample const& p, int id, float reach, float minY, float speed);
    void takeOff(float surfaceY, Mode mode);

    Timeline m_line;
    Settings m_cfg;
    std::mt19937 m_rng;
    std::set<std::pair<int, int>> m_cells;
    struct Spot { float x, y, half = 15; };
    std::vector<Spot> m_trail;
    Spot m_pressSpot{-1e6f, 0};
    std::vector<PlayerSample> m_path;
    std::vector<Put> m_puts;
    std::vector<InputEvent> m_inputs;
    size_t m_tap = 0, m_mode = 0, m_speed = 0, m_twist = 0;
    bool m_armed = false, m_down = false, m_wasGround = true, m_retried = false;
    double m_release = 0, m_portalAt = -1;
    Mode m_want = Mode::Cube;
    float m_lastSurface = kGround, m_landing = 0;
    bool m_hasLanding = false;
    int m_drop = 0, m_lastBeat = -1000000;
    bool m_wasFlipped = false, m_slabs = false;
    double m_airSince = 0, m_flippedSince = -9, m_flipPortal = -9, m_lastSteer = -9;
    float m_roof = 0, m_floor = 0;
    bool m_lifted = false, m_airTap = false;
};
}
