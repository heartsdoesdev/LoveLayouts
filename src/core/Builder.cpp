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

void LiveBuilder::put(Step& out, Put p) {
    out.puts.push_back(p);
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
            if (m_slabs) put(out, id::Slab, c * kCell + kHalf, top - sign * 7);
            else put(out, id::Block, c * kCell + kHalf, cy);
        }
}

// The finished level has every block from the start, so none may sit where the player already was.
bool LiveBuilder::crossed(float x, float y, float hh) const {
    for (auto it = m_trail.rbegin(); it != m_trail.rend() && it->x > x - 32; ++it)
        if (std::abs(it->x - x) < 15 + it->half && std::abs(it->y - y) < hh + it->half - .4f) return true;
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
    float const height = (p.y - kGround) / kCell;
    int const roll = int(m_rng() % 100);
    int orb = id::OrbYellow;
    if (p.t - m_flippedSince < 0.4 || p.t - m_flipPortal < 0.25) {
        orb = id::OrbBlack; // only just turned over: a jump would slam back into where it came from
    } else if (p.flipped) {
        // Upside down: sooner or later an orb brings it back.
        if (height > 9 || (p.t - m_flippedSince > 1.2 && roll < 45)) orb = id::OrbBlue;
        else if (gap < 0.28) orb = id::OrbPink;
    } else if (p.y > kTall) orb = roll < 80 ? id::OrbBlack : id::OrbYellow;
    else if (roll < 8 && gap > 0.3) orb = id::OrbBlue;
    else if (roll < 16 && gap > 0.45 && p.t - m_airSince > 0.25 && p.y - m_lastSurface > 95) orb = id::OrbGreen;
    else if (gap < 0.28) orb = id::OrbPink;
    else if (gap > 0.7) orb = id::OrbRed;
    put(out, orb, x, p.y);
}

void LiveBuilder::takeOff(float surfaceY, Mode mode) {
    m_lastSurface = surfaceY;
    int const ph = phrase(m_path.empty() ? 0 : m_path.back().t);
    m_slabs = phraseChoice(m_cfg.seed, ph, 11, 4) == 0; // whole phrases of thin platforms
    if (mode == Mode::Ball || mode == Mode::Spider) m_drop = 3 + int(m_rng() % 3);
    else {
        // Climb, stay level, step down, or wander: one direction for a whole phrase.
        int const trend = phraseChoice(m_cfg.seed, ph, 12, 4);
        m_drop = trend == 0 ? -1 : trend == 1 ? 0 : trend == 2 ? 1 + int(m_rng() % 2) : int(m_rng() % 4) - 1;
        m_drop += int(std::max(0.f, surfaceY - kGround) / kCell / 5);
    }
}

// Portals use the free camera, so flying modes have no invisible floor or roof to lean on.
// Keep them in a playable band with things you'd find in a level: pads, roofs, gravity portals.
void LiveBuilder::steer(Step& out, PlayerSample const& p, double until) {
    float const low = kGround + kCell * 2.5f, high = kGround + kCell * 11;
    bool const settled = p.t - m_portalAt > 0.3 && p.t - m_lastSteer > 0.55;
    bool const markSoon = m_mode < m_line.modes.size() && m_line.modes[m_mode].t - p.t < 0.35;
    if (p.mode == Mode::Wave) {
        m_roof = 0;
        if (!settled || markSoon || until < 0.04) return;
        // Give each flip time to carry the wave somewhere before allowing another.
        bool const rested = p.t - m_lastSteer > 2.5;
        if ((rested && p.y < low && p.vy < 0) || (rested && p.y > high && p.vy > 0) || p.y > high + kCell * 5 || (p.ground && !m_down && until > 0.12)) {
            float dy = float(std::clamp(p.vy / 311.0, -1.2, 1.2)) * kPortalReach;
            put(out, p.flipped ? id::GravityNormal : id::GravityUp, p.x + kPortalReach, std::max(p.y + dy, kGround + 40));
            m_lastSteer = p.t;
        }
        return;
    }
    // Roof: somewhere to slide until the next click turns it around.
    float const head = p.y + p.half;
    if (m_roof > 0) {
        if (head < m_roof - 14) m_roof = 0;
        else surface(out, m_roof, -1, p.x - p.half, p.x + kCell);
    } else if (p.vy > 0 && head > high && !p.dashing) {
        float next = std::ceil((head + 1.5f) / kCell) * kCell;
        if (next - head < 16) { m_slabs = false; m_roof = next; surface(out, next, -1, p.x - p.half, p.x + kCell); }
    }
    // Scraping along the ground is dull: a pad throws it back up.
    if (p.ground && m_wasGround && !p.flipped && p.y < kGround + kCell && settled && !markSoon && until > 0.16 && !m_down) {
        put(out, Put{p.mode == Mode::Ufo ? id::PadPink : id::PadYellow, p.x + 31, kGround + kHalf, 0, false, true});
        m_lastSteer = p.t;
    }
}

void LiveBuilder::tick(PlayerSample const& p, Step& out) {
    out.puts.clear();
    out.input.clear();
    float const speed = m_path.empty() || p.t <= m_path.back().t
        ? 311.f : float((p.x - m_path.back().x) / (p.t - m_path.back().t));
    // A spider teleport sweeps everything in between, which has to stay clear too.
    if (!m_path.empty())
        for (float d = p.y - m_path.back().y, k = 15; std::abs(d) > 45 && k < std::abs(d); k += 15)
            m_trail.push_back({p.x, p.y - (d > 0 ? k : -k), p.half});
    m_trail.push_back({p.x, p.y, p.half});
    m_path.push_back(p);
    float const sign = p.flipped ? -1.f : 1.f;
    float const foot = p.y - sign * p.half;

    if (m_path.size() > 1 && m_path[m_path.size() - 2].flipped != p.flipped) m_flippedSince = p.t;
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
        if (p.flipped && m_want != Mode::Ball && m_want != Mode::Spider && m_want != Mode::Swing) m_flipPortal = p.t;
        if (m_flipPortal == p.t)
            put(out, id::GravityNormal, p.x + kPortalReach, y);
        m_portalAt = p.t;
    };
    // Turning gravity round while dropping onto something would slam into it. Wait for a good moment.
    bool const steady = p.ground || p.dashing || p.vy * sign > 200;
    if (m_mode < m_line.modes.size() && p.t >= m_line.modes[m_mode].t
        && (!p.flipped || steady || isFlying(p.mode) || p.t > m_line.modes[m_mode].t + 0.6)) {
        m_want = m_line.modes[m_mode++].mode;
        m_retried = m_hasLanding = false;
        portal();
        takeOff(foot, m_want);
    } else if (m_portalAt >= 0 && p.mode != m_want && !m_retried && p.t > m_portalAt + 0.25) {
        m_retried = true;
        portal();
    }

    while (m_twist < m_line.twists.size() && p.t >= m_line.twists[m_twist].t) {
        constexpr int ids[] = {id::GravityUp, id::GravityNormal, id::Mini, id::Big};
        auto kind = m_line.twists[m_twist].kind;
        bool const flip = kind == Twist::FlipUp || kind == Twist::FlipDown;
        if (flip && p.flipped == (kind == Twist::FlipUp)) { ++m_twist; continue; } // already that way
        if (flip && !steady) {
            if (kind == Twist::FlipUp && p.t > m_line.twists[m_twist].t + 1.5) { ++m_twist; continue; }
            break;
        }
        ++m_twist;
        if (flip) m_flipPortal = p.t;
        put(out, ids[kind], p.x + kPortalReach, ahead(kPortalReach, 45));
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
            if (!runOut && std::abs(foot - top) < 4) surface(out, top, sign, p.x - p.half, p.x + kCell);
        } else {
            if (m_wasGround) { takeOff(m_lastSurface, p.mode); m_airSince = p.t; }
            if (p.flipped != m_wasFlipped) { // now falling to the other side
                m_lastSurface = foot;
                m_drop = 3 + int(m_rng() % 3);
                m_hasLanding = false;
            }
            if (m_hasLanding) {
                if (sign * (foot - m_landing) < -12) m_hasLanding = false; // missed it
                else surface(out, m_landing, sign, p.x - p.half, p.x + kCell);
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
                    surface(out, next, sign, p.x - p.half, p.x + kCell);
                }
            }
        }
    } else {
        m_hasLanding = false;
        steer(out, p, until);
    }

    // Nothing to click for a while? Bounce along on pads, on the beat.
    int const beat = int(std::floor((p.t - m_line.origin) / m_line.beat));
    if (beat != m_lastBeat && surfaces && p.ground && m_wasGround && p.mode != Mode::Spider && !m_down && until > 0.95
        && m_line.end - p.t > 1.5 && m_rng() % 100 < 70) {
        bool nextMark = m_mode < m_line.modes.size() && m_line.modes[m_mode].t - p.t < 0.5;
        bool nextTwist = m_twist < m_line.twists.size() && m_line.twists[m_twist].t - p.t < 0.5;
        if (!nextMark && !nextTwist) {
            unsigned roll = m_rng() % 10;
            int pad = until > 1.5 && roll < 3 ? id::PadRed : roll < 7 ? id::PadYellow : id::PadPink;
            float cellY = std::round(foot / kCell) * kCell + sign * kHalf;
            put(out, Put{pad, p.x + 31, cellY, sign < 0 ? 180.f : 0.f, false, true});
        }
    }
    m_lastBeat = beat;
    m_wasGround = p.ground;
    m_wasFlipped = p.flipped;

    if (!hasTap) return;
    auto const tap = m_line.taps[m_tap];
    if (!m_armed && until <= kArm) {
        m_armed = true;
        if (surfaces && !p.ground) placeOrb(out, p, tap);
        else if (p.mode == Mode::Spider) {
            // Somewhere to teleport to, on the other side.
            m_slabs = false;
            float from = std::round(foot / kCell) * kCell;
            for (int n = 3 + int(m_rng() % 4), tries = 0; tries < 6; ++tries, ++n) {
                float to = from + sign * kCell * n;
                if (sign < 0 && to <= kGround + 1) break; // the ground will do
                if (crossed(std::floor(p.x / kCell) * kCell + kHalf, to + sign * kHalf)) continue;
                surface(out, to, -sign, p.x - p.half, p.x + kCell);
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
