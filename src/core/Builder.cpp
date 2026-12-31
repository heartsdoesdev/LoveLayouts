#include "Builder.hpp"
#include <algorithm>
#include <cmath>

namespace love {
namespace {
constexpr float kHalf = 15.f;
constexpr float kPortalReach = 34.f, kSpeedReach = 40.f;
constexpr float kTall = kGround + kCell * 8;
constexpr double kArm = 0.009;    // orbs go down about two ticks before the click
constexpr double kLongHold = 0.3; // holds longer than this want a dash orb
}

LiveBuilder::LiveBuilder(Timeline timeline, Settings cfg)
    : m_line(std::move(timeline)), m_cfg(cfg), m_rng(cfg.seed) {}

void LiveBuilder::put(Step& out, int id, float x, float y) {
    out.puts.push_back({id, x, y});
    m_puts.push_back(out.puts.back());
}

void LiveBuilder::press(Step& out, double t, bool down) {
    out.input.push_back(down);
    m_inputs.push_back({t, down});
    m_down = down;
}

void LiveBuilder::surface(Step& out, float top, float sign, float fromX, float toX) {
    if (sign > 0 && top <= kGround + 1) return; // that's just the ground
    float cy = top - sign * kHalf;
    int row = int(std::floor(cy / kCell));
    for (int c = int(std::floor(fromX / kCell)); c <= int(std::floor(toX / kCell)); ++c)
        if (!m_cells.contains({c, row}) && !crossed(c * kCell + kHalf, cy)) {
            m_cells.insert({c, row});
            put(out, id::Block, c * kCell + kHalf, cy);
        }
}

// The finished level has every block from the start, so none may sit where the player already was.
bool LiveBuilder::crossed(float x, float y) const {
    for (auto it = m_trail.rbegin(); it != m_trail.rend() && it->x > x - 32; ++it)
        if (std::abs(it->x - x) < 30 && std::abs(it->y - y) < 29.6f) return true;
    return false;
}

void LiveBuilder::placeOrb(Step& out, PlayerSample const& p, Tap const& tap) {
    // Keep it out of reach of the previous click, which would otherwise use it up early.
    float x = p.x;
    if (!m_inputs.empty() && std::abs(m_pressSpot.y - p.y) < 36)
        x += std::clamp(36.f - (p.x - m_pressSpot.x), 0.f, 28.f);
    if (tap.dur >= kLongHold) return put(out, id::OrbDash, x, p.y);
    if (p.mode == Mode::Ball || p.mode == Mode::Spider) return put(out, id::OrbBlue, x, p.y);
    double gap = m_tap + 1 < m_line.taps.size() ? m_line.taps[m_tap + 1].t - tap.t : 1.0;
    int orb = id::OrbYellow;
    if (p.y > kTall) orb = id::OrbBlack; // bring it back down
    else if (gap < 0.28) orb = id::OrbPink;
    else if (gap > 0.7) orb = id::OrbRed;
    put(out, orb, x, p.y);
}

void LiveBuilder::takeOff(float surfaceY, Mode mode) {
    m_lastSurface = surfaceY;
    if (mode == Mode::Ball || mode == Mode::Spider) m_drop = 3 + int(m_rng() % 3);
    else m_drop = int(m_rng() % 4) - 1 + int(std::max(0.f, surfaceY - kGround) / kCell / 4);
}

void LiveBuilder::tick(PlayerSample const& p, Step& out) {
    out.puts.clear();
    out.input.clear();
    float const speed = m_path.empty() || p.t <= m_path.back().t
        ? 311.f : float((p.x - m_path.back().x) / (p.t - m_path.back().t));
    // A spider teleport sweeps everything in between, which has to stay clear too.
    if (!m_path.empty())
        for (float d = p.y - m_path.back().y, k = 15; std::abs(d) > 45 && k < std::abs(d); k += 15)
            m_trail.push_back({p.x, p.y - (d > 0 ? k : -k)});
    m_trail.push_back({p.x, p.y});
    m_path.push_back(p);
    float const sign = p.flipped ? -1.f : 1.f;
    float const foot = p.y - sign * kHalf;

    if (m_down && p.t >= m_release) press(out, p.t, false);

    // Portals go just ahead, at the point where the player first touches them.
    auto ahead = [&](float dx, float minY) {
        double v = p.dashing ? 0 : p.vy;
        return std::max(p.y + float(v * dx / std::max(200.f, speed) * 0.6), kGround + minY);
    };
    while (m_speed < m_line.speeds.size() && p.t >= m_line.speeds[m_speed].t)
        put(out, id::Speed[m_line.speeds[m_speed++].speed], p.x + kSpeedReach, ahead(kSpeedReach, 30));

    auto portal = [&] {
        float y = ahead(kPortalReach, 45);
        put(out, id::portal(m_want), p.x + kPortalReach, y);
        // Gravity only stays flipped in modes that can flip it back themselves.
        if (p.flipped && m_want != Mode::Ball && m_want != Mode::Spider && m_want != Mode::Swing)
            put(out, id::GravityNormal, p.x + kPortalReach, y);
        m_portalAt = p.t;
    };
    if (m_mode < m_line.modes.size() && p.t >= m_line.modes[m_mode].t) {
        m_want = m_line.modes[m_mode++].mode;
        m_retried = m_hasLanding = false;
        portal();
        takeOff(foot, m_want);
    } else if (m_portalAt >= 0 && p.mode != m_want && !m_retried && p.t > m_portalAt + 0.25) {
        m_retried = true;
        portal();
    }

    bool const surfaces = !isFlying(p.mode);
    bool const hasTap = m_tap < m_line.taps.size();
    double const until = hasTap ? m_line.taps[m_tap].t - p.t : 1e9;
    bool const nextLong = hasTap && m_line.taps[m_tap].dur >= kLongHold;

    if (surfaces) {
        if (p.ground) {
            float top = std::round(foot / kCell) * kCell;
            m_hasLanding = false;
            m_lastSurface = top;
            // Dash orbs need air, so let the platform run out just before one.
            bool runOut = nextLong && p.mode != Mode::Spider && until < 0.14 + 45.0 / std::max(100.f, speed);
            if (!runOut && std::abs(foot - top) < 4) surface(out, top, sign, p.x - kHalf, p.x + kCell);
        } else {
            if (m_wasGround) takeOff(m_lastSurface, p.mode);
            if (m_hasLanding) {
                if (sign * (foot - m_landing) < -12) m_hasLanding = false; // missed it
                else surface(out, m_landing, sign, p.x - kHalf, p.x + kCell);
            } else if (p.vy * sign <= 0 && !p.dashing) {
                float next = sign > 0 ? std::floor((foot - 1.5f) / kCell) * kCell
                                      : std::ceil((foot + 1.5f) / kCell) * kCell;
                float gap = sign * (foot - next);
                bool soon = until < 0.16 && until > 0.03 && !nextLong && !(sign > 0 && foot > kTall);
                bool fellFar = sign * (m_lastSurface - next) >= m_drop * kCell - 1 && !(nextLong && until < 0.4);
                bool tooHigh = sign < 0 && next > kGround + kCell * 9;
                if (gap < 16 && (soon || fellFar || tooHigh)) {
                    m_hasLanding = true;
                    m_landing = next;
                    surface(out, next, sign, p.x - kHalf, p.x + kCell);
                }
            }
        }
    } else m_hasLanding = false;
    m_wasGround = p.ground;

    if (!hasTap) return;
    auto const tap = m_line.taps[m_tap];
    if (!m_armed && until <= kArm) {
        m_armed = true;
        if (surfaces && !p.ground) placeOrb(out, p, tap);
        else if (p.mode == Mode::Spider) {
            // Somewhere to teleport to, on the other side.
            float from = std::round(foot / kCell) * kCell;
            for (int n = 3 + int(m_rng() % 4), tries = 0; tries < 6; ++tries, ++n) {
                float to = from + sign * kCell * n;
                if (sign < 0 && to <= kGround + 1) break; // the ground will do
                if (crossed(std::floor(p.x / kCell) * kCell + kHalf, to + sign * kHalf)) continue;
                surface(out, to, -sign, p.x - kHalf, p.x + kCell);
                break;
            }
        } else if ((p.mode == Mode::Ufo || p.mode == Mode::Swing) && tap.dur >= kLongHold && !p.ground)
            placeOrb(out, p, tap);
    } else if (m_armed && until <= 0) {
        if (m_down) press(out, p.t, false);
        press(out, p.t, true);
        m_pressSpot = {p.x, p.y};
        m_release = p.t + tap.dur;
        m_armed = false;
        ++m_tap;
    }
}
}
