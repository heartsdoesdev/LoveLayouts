#include "Builder.hpp"
#include "Knowledge.hpp"
#include <algorithm>
#include <cmath>

namespace love {
namespace {
constexpr float kHalf = 15.f;
constexpr float kPortalReach = 34.f, kSpeedReach = 40.f;
constexpr double kArm = 0.009;    // orbs go down about two ticks before the click
constexpr double kRealHold = 0.15; // anything shorter is a tap
constexpr double kLongHold = 0.3; // holds longer than this want a dash orb
}

LiveBuilder::LiveBuilder(Timeline timeline, Settings cfg, Rerolls rerolls)
    : m_line(std::move(timeline)), m_cfg(cfg), m_rerolls(std::move(rerolls)), m_rng(cfg.seed), m_ideas(cfg.seed) {
    m_learned = library().style(cfg.difficulty);
}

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
            put(out, id::Block, c * kCell + kHalf, cy);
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
    ++m_orbRun;
    float const off = p.y - lane(); // above or below the lane
    if (tap.dur >= kLongHold) { // a dash dead straight is the dullest thing there is: tilt it back towards the lane
        float tilt = off > 20 ? 12.f : off < -20 ? -14.f : m_rng() % 2 ? 7.f : -7.f;
        // The longer the hold the flatter, or it ends up off the top of the map.
        float const v = m_path.size() > 1 ? float((p.x - m_path[m_path.size() - 2].x) / std::max(1e-4, p.t - m_path[m_path.size() - 2].t)) : 311.f;
        float const most = std::atan2(tilt < 0 ? std::max(40.f, 150.f - off) : std::max(40.f, 110.f + off), std::max(1.f, v * float(tap.dur))) * 180 / 3.14159265f;
        tilt = std::clamp(tilt, -most, most);
        return put(out, Put{id::OrbDash, x, p.y, tilt});
    }
    if (p.mode == Mode::Ball || p.mode == Mode::Spider) return put(out, id::OrbBlue, x, p.y);
    double const gap = m_tap + 1 < m_line.taps.size() ? m_line.taps[m_tap + 1].t - tap.t : 1.0;
    bool const above = off > 60, below = off < -60;
    int const jump = gap < 0.28 ? id::OrbPink : gap > 0.7 && !p.flipped ? id::OrbRed : id::OrbYellow;
    // Green swings the other way before turning over, so it needs room there.
    bool const room = p.t - m_airSince > 0.22 && (p.flipped ? m_lastSurface - p.y : p.y - m_lastSurface) > 95;
    // Each phrase has one orb idea and repeats it, instead of a new surprise on every click.
    constexpr int J = 0, B = id::OrbBlue, G = id::OrbGreen, K = id::OrbBlack;
    constexpr int ideas[6][2] = {{J, J}, {J, K}, {B, B}, {G, G}, {J, B}, {G, B}};
    int const ph = phrase(p.t);
    if (ph != m_orbPhrase) { m_orbPhrase = ph; m_orbIndex = 0; }
    int pick = m_lifted && m_cfg.difficulty > 0.15 ? phraseChoice(m_ideas, ph, 21, 6) : 0;
    if (m_learned.trust > 0 && pick >= 0 && m_lifted && m_cfg.difficulty > 0.15) {
        // Ideas made of the orbs real levels use in this gamemode come up more.
        auto const& row = m_learned.orbs[size_t(p.mode)];
        auto often = [&](int o) { return o == J ? row[OrbKYellow] + row[OrbKPink] + row[OrbKRed] : o == B ? row[OrbKBlue] : o == G ? row[OrbKGreen] : row[OrbKBlack]; };
        float chance[6], sum = 0;
        for (int i = 0; i < 6; ++i) { chance[i] = often(ideas[i][0]) + often(ideas[i][1]); sum += chance[i]; }
        if (sum > 0) {
            float roll = float(phraseChoice(m_ideas, ph, 21, 1000)) / 1000;
            for (pick = 0; pick < 5; ++pick) if ((roll -= (1 - m_learned.trust) / 6 + m_learned.trust * chance[pick] / sum) < 0) break;
        }
    }
    int orb = ideas[pick][m_orbIndex++ % 2];
    if (orb == J) orb = jump;
    // Unless that would leave the lane.
    if (orb == G && !room) orb = B;
    if (p.t - m_flippedSince < 0.4 || p.t - m_flipPortal < 0.25) orb = K; // a jump would slam back into where it came from
    else if (p.flipped) {
        if (above) orb = orb == G ? G : B;
        else if (p.y < lane() - 20 && orb != G) orb = K; // a jump would go down, and there is no room
    } else {
        if (above && orb != K) orb = K;
        else if (below && orb == K) orb = jump;
    }
    put(out, orb, x, p.y);
}

void LiveBuilder::takeOff(float surfaceY, Mode mode) {
    m_lastSurface = surfaceY;
    int const ph = phrase(m_path.empty() ? 0 : m_path.back().t);
    if (mode == Mode::Ball || mode == Mode::Spider) m_drop = 3 + int(m_rng() % 3);
    else {
        // Climb, stay level, step down, or wander: one direction for a whole phrase.
        int const trend = phraseChoice(m_ideas, ph, 12, 4);
        m_drop = trend == 0 ? -1 : trend == 1 ? 0 : trend == 2 ? 1 : (m_orbIndex + int(m_tap)) % 2 ? -1 : 1;
        if (surfaceY < lane() - kCell * 3) m_drop = -1; // climb up into the lane
        else if (surfaceY > lane() + kCell * 2) m_drop = std::max(m_drop, 1 + int(m_rng() % 2));
    }
}

// The snag may be a planned portal, not a choice made here: move the coming ones, or drop them.
void LiveBuilder::replan(double t) {
    double const shift = 0.06 * double(m_rng() % 5);
    for (size_t i = m_mode; i < m_line.modes.size() && m_line.modes[i].t < t + 4; ++i) m_line.modes[i].t += shift;
    for (size_t i = m_twist; i < m_line.twists.size() && m_line.twists[i].t < t + 4;) {
        auto& twist = m_line.twists[i];
        twist.t += shift;
        bool const starts = twist.kind == Twist::Mini || twist.kind == Twist::FlipUp;
        if (starts && m_rng() % 2) m_line.twists.erase(m_line.twists.begin() + ptrdiff_t(i));
        else ++i;
    }
}

// How long a click lasts in a wave or a ship. Real holds are kept to the letter. A quick tap only says when to turn up;
// real waves then turn back down in rhythm, and early enough to stay in their lane. So that's what this works out.
double LiveBuilder::flyHold(PlayerSample const& p, Tap const& tap) {
    if (tap.dur >= (p.mode == Mode::Wave ? .36 : kRealHold)) return tap.dur;
    double const next = m_tap < m_line.taps.size() ? m_line.taps[m_tap].t - p.t : m_line.end - p.t; // m_tap is already the one after
    double const gap = std::clamp(next, .05, 1.2);
    double const v = m_path.size() > 1 ? std::max(200.0, double(p.x - m_path[m_path.size() - 2].x) / std::max(1e-4, p.t - m_path[m_path.size() - 2].t)) : 311.0;
    // Where to be when the next click comes. Real waves use nearly all the height there is, so each phrase gets a figure
    // that does: shelves, stairs, one big sweep after another. 0 is as low as it goes, 1 as high.
    constexpr float figures[7][4] = {{0, 0, 1, 1}, {0, .35f, .7f, 1}, {0, 1, 0, 1}, {1, .5f, 0, .5f}, {.5f, 1, .5f, 0}, {1, 1, 0, 0}, {.3f, .3f, .9f, .1f}};
    int const ph = phrase(p.t);
    bool const ship = p.mode == Mode::Ship;
    // Fast clicks share a step of the figure, or the route would only ever tremble.
    int const step = int(std::floor((p.t - m_line.origin) / (m_line.beat * (ship || gap < m_line.beat * .6 ? 2 : 1))));
    if (ph != m_wavePhrase) { m_wavePhrase = ph; m_waveIndex = 0; m_waveStep = step; }
    else if (step != m_waveStep) { m_waveStep = step; ++m_waveIndex; }
    float const edge = ship ? 75.f : 48.f, swing = ship ? 0.f : float(std::min(gap * v / 2, 90.0));
    float const bottom = m_band.lo + edge + 12 * m_raise, top = std::max(bottom, m_band.hi - edge - 14 * m_lower - swing);
    float const aim = bottom + (top - bottom) * figures[phraseChoice(m_ideas, ph, 27, 7)][m_waveIndex % 4] + (p.flipped ? swing : 0);
    double const sign = p.flipped ? -1 : 1;
    // A ship answers slowly: half the time up and half down keeps it level, corrected for where it is and where it's heading.
    double const want = ship ? gap * (.5 + sign * (aim - p.y) / 420 - sign * p.vy / 1400) : (gap + sign * (aim - p.y) / v) / 2;
    double const least = std::min(.05, gap / 3), low = std::max(least, gap * .22), high = gap * .78;
    double hold = std::clamp(want, low, high);
    if (tap.dur >= kRealHold) return std::clamp(hold, tap.dur * .65, std::min(tap.dur * 1.35, std::max(tap.dur, high))); // a short hold stays one, give or take a third
    for (double step : {m_line.beat / 4, m_line.beat / 8}) { // turn on the beat if there is one close by
        double const at = m_line.origin + step * std::round((p.t + hold - m_line.origin) / step) - p.t;
        if (at >= low && at <= high && std::abs(at - hold) < step * .6) { hold = at; break; }
    }
    return hold;
}

// Will the button be down at this moment?
bool LiveBuilder::heldAt(double t) const {
    if (m_down && t < m_release) return true;
    for (size_t i = m_tap; i < m_line.taps.size() && m_line.taps[i].t <= t; ++i)
        if (t < m_line.taps[i].end() + (m_line.taps[i].dur < kRealHold ? .09 : 0)) return true; // quick taps last a little longer here, see flyHold()
    return false;
}

// Solid ground is deadly to a wave, so nothing new goes down just before one starts.
bool LiveBuilder::waveSoon(PlayerSample const& p) const {
    if (sinking(p)) return false; // catching a fall comes first
    if (m_want == Mode::Wave && p.mode != Mode::Wave && p.t - m_portalAt < 0.3) return true;
    return m_mode < m_line.modes.size() && m_line.modes[m_mode].mode == Mode::Wave && m_line.modes[m_mode].t - p.t < 0.25;
}

// The button, or a run of quick clicks, is about to push the player into the ceiling (or upside down, the floor).
// Gravity turns round before that happens, so the same clicks now lead the other way.
bool LiveBuilder::turnRound(Step& out, PlayerSample const& p, double until) {
    if (p.x + kPortalReach - m_lastPortal <= 46) return false;
    bool const markSoon = m_mode < m_line.modes.size() && m_line.modes[m_mode].t - p.t < 0.3;
    if (markSoon || p.t - m_portalAt < 0.15) return false;
    float const sign = p.flipped ? -1.f : 1.f;
    float const room = (p.flipped ? p.y - m_band.lo : m_band.hi - p.y) - p.half;
    if (p.vy * sign < 0 || (p.vy == 0 && !p.ground)) return false;
    bool pushing = false;
    if (p.mode == Mode::Ship) {
        double const left = m_down ? m_release - p.t : 0;
        pushing = left > .12 && room < 78 + 8 * m_lower;
    } else if (p.mode == Mode::Ufo) {
        // Every click throws it up by the same amount, so quick ones only ever climb.
        double const next = m_tap + 1 < m_line.taps.size() ? m_line.taps[m_tap + 1].t - p.t : 1e9;
        pushing = until < .3 && next < .75 && (room < 82 + 8 * m_lower || (p.flipped ? m_floor : m_roof) > 0);
    }
    if (!pushing || p.t - m_lastSteer < .4) return false;
    portalPut(out, p, p.flipped ? id::GravityNormal : id::GravityUp, kPortalReach, 45, 311);
    m_lastSteer = p.t;
    return true;
}

// Keeps flying modes off the game's own floor and ceiling, with things you'd find in a level: ledges, pads, gravity portals.
void LiveBuilder::steer(Step& out, PlayerSample const& p, double until) {
    if (!m_band.locked()) return;
    bool const markSoon = m_mode < m_line.modes.size() && m_line.modes[m_mode].t - p.t < 0.3;
    bool const settled = p.t - m_portalAt > 0.25 && p.t - m_lastSteer > 0.55;
    if (p.mode == Mode::Wave) {
        m_roof = m_floor = 0;
        auto const& was = m_path[m_path.size() > 1 ? m_path.size() - 2 : 0];
        double const dt = p.t - was.t;
        if (dt <= 0) return;
        double const climb = (p.y - was.y) / dt, run = std::max(1.0, (p.x - was.x) / dt);
        float const low = m_band.lo + 38 + 9 * m_raise, high = m_band.hi - 38 - 9 * m_lower;
        // The next click or release may well turn it round in time. Only when neither does is a portal needed.
        double const turn = m_down ? m_release - p.t : until, there = p.y + climb * std::min(turn, 3.0);
        if (there > low - 12 && there < high + 12) return;
        // A click or release that comes this soon is as good as any portal, and together they'd cancel out.
        if (turn < .16 && there > m_band.lo + 16 && there < m_band.hi - 16) return;
        // Quick clicks turn it round all the time, and flyHold() sees to it that they lead back. Portals would only pile up.
        size_t const soon = m_tap + (until < .05 ? 1 : 0);
        bool const quick = soon < m_line.taps.size() && m_line.taps[soon].t - p.t < .24 && (!m_down || m_release - p.t < .1);
        if (quick && p.y > m_band.lo + 24 && p.y < m_band.hi - 24) return;
        float const reach = kPortalReach * float(std::abs(climb) / run), limit = there > high ? high - p.y : p.y - low;
        if (limit > reach + 8 || p.x + kPortalReach - m_lastPortal <= 46) return;
        bool const wantUp = there < low, held = heldAt(p.t + 0.12), flip = wantUp != held;
        if (flip == p.flipped) return; // the click already takes care of it
        float const y = std::clamp(p.y + (climb > 0 ? reach : -reach), m_band.lo + 40, m_band.hi - 40);
        m_lastPortal = p.x + kPortalReach;
        put(out, flip ? id::GravityUp : id::GravityNormal, p.x + kPortalReach, y);
        m_lastSteer = p.t;
        return;
    }
    if (turnRound(out, p, until)) { m_roof = m_floor = 0; return; }
    // Upside down is for getting out of the way, not for staying up there.
    if (p.mode == Mode::Ufo && p.flipped && p.t - m_lastSteer > m_line.beat * 5 && !markSoon && until > .1 && p.x + kPortalReach - m_lastPortal > 46) {
        portalPut(out, p, id::GravityNormal, kPortalReach, 45, 311);
        m_lastSteer = p.t;
        m_roof = m_floor = 0;
        return;
    }
    // How deep it may sink changes every four beats, so the ledges form stairs instead of one long floor.
    constexpr float steps[4][4] = {{0, 2, 1, 3}, {3, 1, 2, 0}, {0, 0, 3, 3}, {1, 3, 0, 2}};
    int const four = int(std::floor((p.t - m_line.origin) / (m_line.beat * 4)));
    float const sink = steps[phraseChoice(m_ideas, phrase(p.t), 28, 4)][size_t(std::max(0, four)) % 4];
    float const low = m_band.lo + kCell * (1.5f + m_raise * .5f + sink), high = std::max(low + 110, m_band.hi - kCell * (1.5f + m_lower * .5f + (p.flipped ? sink : 0)));
    float const head = p.y + p.half, foot = p.y - p.half;
    if (m_roof > 0) {
        if (head < m_roof - 14 || head > m_roof + 12 || waveSoon(p)) m_roof = 0;
        else surface(out, m_roof, -1, p.x - p.half, p.x + kCell);
    } else if (p.vy > 0 && head > high && !p.dashing && !waveSoon(p)) {
        float next = std::ceil((head + 1.5f) / kCell) * kCell;
        if (next - head < 16 && next < m_band.hi - 1) { m_roof = next; surface(out, next, -1, p.x - p.half, p.x + kCell); }
    }
    if (m_floor > 0) {
        if (foot > m_floor + 14 || foot < m_floor - 12 || waveSoon(p)) m_floor = 0;
        else surface(out, m_floor, 1, p.x - p.half, p.x + kCell);
    } else if (p.vy < 0 && foot < low && !p.dashing && !waveSoon(p)) {
        float next = std::floor((foot - 1.5f) / kCell) * kCell;
        if (foot - next < 16 && next > m_band.lo + 1) { m_floor = next; surface(out, next, 1, p.x - p.half, p.x + kCell); }
    }
    // Sliding along a ledge is dull: a pad throws it back up.
    if (p.ground && m_wasGround && !p.flipped && settled && !markSoon && until > 0.16 && !m_down && foot < m_band.mid()) {
        float const cell = std::round(foot / kCell) * kCell + kHalf;
        put(out, Put{p.mode == Mode::Ufo ? id::PadPink : id::PadYellow, p.x + 31, cell, 0, false, true});
        m_lastSteer = p.t;
    }
}

// Portals face the way the player is moving, a little ahead at the point of first contact.
void LiveBuilder::portalPut(Step& out, PlayerSample const& p, int id, float reach, float minY, float speed) {
    double const v = p.dashing ? 0 : p.vy;
    float y = std::max(p.y + float(v * reach / std::max(200.f, speed) * 0.6), kGround + minY);
    // On a platform, portals stand on it rather than through it.
    if (p.ground && !p.dashing) y = p.flipped ? p.y + p.half - 45 : p.y - p.half + 45;
    m_lastPortal = p.x + reach;
    for (int m = 1; m <= 8; ++m) if (id == id::portal(Mode(m))) m_nextBand = bandFor(Mode(m), y);
    // Always upright. A tilted portal reaches further once the level starts with it than it did when it was put down
    // mid-run, so the player would change early and everything after it would shift.
    put(out, Put{id, p.x + reach, y});
}

// An orb put down in the middle of a run doesn't always dash the way it is tilted, but the same orb does
// once the level starts with it. Record the way the player really went, so every later run goes there too.
void LiveBuilder::learnDash(PlayerSample const& p) {
    if (!p.dashing) { m_dashOrb = -1; return; }
    if (m_dashOrb == -1) {
        m_dashOrb = -2;
        for (size_t i = m_puts.size(); i-- > 0 && m_puts[i].x > p.x - 90;)
            if (m_puts[i].id == id::OrbDash && std::abs(m_puts[i].x - p.x) < 60) { m_dashOrb = int(i); break; }
        m_dashFrom = {p.x, p.y};
    } else if (m_dashOrb >= 0 && p.x - m_dashFrom.x > 18) {
        auto& orb = m_puts[size_t(m_dashOrb)];
        float const real = -std::atan2(p.y - m_dashFrom.y, p.x - m_dashFrom.x) * 180 / 3.14159265f;
        if (std::abs(real - orb.rot) > 2) orb.rot = std::abs(real) < 1 ? 0.f : real;
        m_dashOrb = -2;
    }
}

void LiveBuilder::tick(PlayerSample const& p, Step& out) {
    out.puts.clear();
    out.input.clear();
    for (auto const& list = m_rerolls.list(); m_reroll < list.size() && p.t >= list[m_reroll].first; ++m_reroll) {
        m_rng.seed(m_cfg.seed + 7919 * list[m_reroll].second);
        m_ideas = m_cfg.seed + 104729 * list[m_reroll].second; // new ideas from here on, not just new dice
        m_raise = float(list[m_reroll].second % 3);      // 1, 2, 0, 1, ...
        m_lower = float(list[m_reroll].second / 3 % 2);
        replan(p.t);
    }
    float const speed = m_path.empty() || p.t <= m_path.back().t
        ? 311.f : float((p.x - m_path.back().x) / (p.t - m_path.back().t));
    // A spider teleport sweeps everything in between, which has to stay clear too.
    if (!m_path.empty())
        for (float d = p.y - m_path.back().y, k = 15; std::abs(d) > 45 && k < std::abs(d); k += 15)
            m_trail.push_back({p.x, p.y - (d > 0 ? k : -k), p.half});
    m_trail.push_back({p.x, p.y, p.half});
    m_path.push_back(p);
    learnDash(p);
    if (m_path.size() > 1 && m_path[m_path.size() - 2].mode != p.mode) m_band = m_nextBand;
    float const sign = p.flipped ? -1.f : 1.f;
    float const foot = p.y - sign * p.half;

    if (m_path.size() > 1 && m_path[m_path.size() - 2].flipped != p.flipped) m_flippedSince = p.t;
    if (m_down && p.t >= m_release) press(out, p.t, false);

    double const untilTap = m_tap < m_line.taps.size() ? m_line.taps[m_tap].t - p.t : 1e9;
    double const lead = kPortalReach / std::max(200.f, speed); // from touching a portal to being inside it
    // Portals never overlap each other, and only share a spot with an orb when that is the point.
    auto roomFor = [&](float reach) { return p.x + reach - m_lastPortal > 46; };
    bool const quiet = untilTap > 0.26 && p.x - m_pressSpot.x > 22;

    if (m_speed < m_line.speeds.size() && p.t >= m_line.speeds[m_speed].t && roomFor(kSpeedReach)
        && (quiet || p.t > m_line.speeds[m_speed].t + 0.8))
        portalPut(out, p, id::Speed[m_line.speeds[m_speed++].speed], kSpeedReach, 30, speed);

    // Turning gravity round while dropping onto something would slam into it. Wait for a good moment.
    bool const steady = p.ground || p.dashing || p.vy * sign > 200;
    // A wave dies on whatever the player was standing on, so it has to begin in the air.
    bool const grounded = p.ground && foot > kGround + 3;
    if (m_mode < m_line.modes.size()) {
        auto const& mark = m_line.modes[m_mode];
        bool const late = p.t > mark.t + 0.6;
        // Gravity only stays flipped in modes that can flip it back themselves. Its portal goes first, on its own.
        bool const upright = mark.mode != Mode::Ball && mark.mode != Mode::Spider && mark.mode != Mode::Swing;
        if (p.flipped && upright) {
            if (p.t + lead + 52 / std::max(200.f, speed) >= mark.t && (steady || isFlying(p.mode) || late)
                && p.t - m_flipPortal > 0.3 && roomFor(kPortalReach)) {
                portalPut(out, p, id::GravityNormal, kPortalReach, 45, speed);
                m_flipPortal = p.t;
                m_hasLanding = false;
            }
        } else if (p.t + lead >= mark.t && !(mark.mode == Mode::Wave && grounded) && roomFor(kPortalReach)) {
            m_want = mark.mode;
            m_markTime = mark.t;
            ++m_mode;
            m_hasLanding = false;
            portalPut(out, p, id::portal(m_want), kPortalReach, 45, speed);
            m_portalAt = p.t;
            takeOff(foot, m_want);
        }
    }
    if (m_portalAt >= 0 && p.mode != m_want && p.t > m_portalAt + 0.3 && roomFor(kPortalReach)) { // missed it
        for (size_t i = m_puts.size(); i-- > 0;) if (m_puts[i].id == id::portal(m_want)) { m_puts.erase(m_puts.begin() + ptrdiff_t(i)); break; }
        portalPut(out, p, id::portal(m_want), kPortalReach, 45, speed);
        m_portalAt = p.t;
    }

    while (m_twist < m_line.twists.size() && p.t >= m_line.twists[m_twist].t) {
        constexpr int ids[] = {id::GravityUp, id::GravityNormal, id::Mini, id::Big};
        auto kind = m_line.twists[m_twist].kind;
        bool const flip = kind == Twist::FlipUp || kind == Twist::FlipDown, late = p.t > m_line.twists[m_twist].t + 1.5;
        if (kind == Twist::Big && p.half > 12) { ++m_twist; continue; } // never went mini
        if (flip && p.flipped == (kind == Twist::FlipUp)) { ++m_twist; continue; } // already that way
        if ((kind == Twist::FlipUp || kind == Twist::Mini) && late) { ++m_twist; continue; }
        if ((flip && !steady) || !roomFor(kPortalReach) || (!quiet && !late)) break;
        ++m_twist;
        if (flip) m_flipPortal = p.t;
        portalPut(out, p, ids[kind], kPortalReach, 45, speed);
    }

    // A cube upside down is a change of scenery. Left there, every quick part ends up as a row of clicks along the ceiling.
    if ((p.mode == Mode::Cube || p.mode == Mode::Robot) && p.flipped && steady && p.t - m_flippedSince > m_line.beat * 6 && p.t - m_flipPortal > m_line.beat * 4
        && untilTap > .06 && p.x - m_pressSpot.x > 22 && roomFor(kPortalReach)
        && !(m_mode < m_line.modes.size() && m_line.modes[m_mode].t - p.t < .5)) {
        portalPut(out, p, id::GravityNormal, kPortalReach, 45, speed);
        m_flipPortal = p.t;
        m_hasLanding = false;
    }

    if (p.y > kLane - kCell * 2) m_lifted = true;
    bool const surfaces = !isFlying(p.mode);
    bool const hasTap = m_tap < m_line.taps.size();
    double const until = hasTap ? m_line.taps[m_tap].t - p.t : 1e9;
    bool const nextLong = hasTap && m_line.taps[m_tap].dur >= kLongHold;

    if (surfaces) {
        if (p.ground) {
            float top = std::round(foot / kCell) * kCell;
            m_orbRun = 0;
            m_hasLanding = false;
            m_lastSurface = top;
            // Dash orbs need air, so let the platform run out just before one.
            // Still on it when the click comes? Then it has to stay, or the click finds neither block nor orb.
            bool runOut = nextLong && p.mode != Mode::Spider && until > 0.017 && until < 0.14 + 45.0 / std::max(100.f, speed);
            if (waveSoon(p)) runOut = true;
            if (!runOut && std::abs(foot - top) < 4) surface(out, top, sign, p.x - p.half, p.x + kCell);
        } else {
            if (m_wasGround) { takeOff(m_lastSurface, p.mode); m_airSince = p.t; }
            if (p.flipped != m_wasFlipped) { // now falling to the other side
                m_lastSurface = foot;
                m_drop = 3 + int(m_rng() % 3);
                m_hasLanding = false;
            }
            // Nor when gravity is about to turn over: the player would hit it head first.
            if (waveSoon(p) || (p.t - m_flipPortal < 0.14 && !sinking(p))) m_hasLanding = false;
            else if (m_hasLanding) {
                if (sign * (foot - m_landing) < -12) m_hasLanding = false; // missed it
                else surface(out, m_landing, sign, p.x - p.half, p.x + kCell);
            } else if (p.vy * sign <= 0 && !p.dashing) {
                float next = sign > 0 ? std::floor((foot - 1.5f) / kCell) * kCell
                                      : std::ceil((foot + 1.5f) / kCell) * kCell;
                float gap = sign * (foot - next);
                bool const change = m_mode < m_line.modes.size() && hasTap && std::abs(m_line.modes[m_mode].t - m_line.taps[m_tap].t) < 0.01 && m_orbRun < 3;
                // A click that changes gamemode is best taken in the air, on an orb inside the portal.
                bool soon = until < 0.16 && until > 0.03 && !nextLong && !m_airTap && !(change && m_lifted) && !(sign > 0 && foot > highest());
                bool fellFar = sign * (m_lastSurface - next) >= m_drop * kCell - 1 && !(nextLong && until < 0.4);
                bool leaving = sign < 0 ? next > highest() - 16 : (m_lifted || m_band.locked()) && next <= lowest() + 1; // leaving the lane
                // Upside down, jumps go towards the bottom of the map: only land where there is room.
                if (sign < 0 && next < lane() - kCell) soon = fellFar = false;
                if (gap < 16 && (soon || fellFar || leaving)) {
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
            int pad = m_band.locked() ? id::PadPink : until > 1.5 && roll < 3 ? id::PadRed : roll < 7 ? id::PadYellow : id::PadPink;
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
            float from = std::round(foot / kCell) * kCell;
            int n = 3 + int(m_rng() % 4);
            int const room = int((sign > 0 ? highest() - from : from - lowest()) / kCell + .1f); // never out onto the game's own floor or ceiling
            n = std::clamp(n, 2, std::max(2, room));
            // The end of an earlier ceiling may still be overhead. That's where the teleport goes, so carry that one on.
            for (int k = 1; k < n; ++k) {
                int const row = int(std::floor((from + sign * (kCell * float(k) + kHalf)) / kCell));
                bool there = false;
                for (int c = int(std::floor((p.x - p.half) / kCell)); c <= int(std::floor((p.x + p.half + 6) / kCell)); ++c) there |= m_cells.contains({c, row});
                if (there) { n = k; break; }
            }
            for (int tries = 0; tries < 6; ++tries, ++n) {
                float to = from + sign * kCell * n;
                if (sign < 0 && to <= std::max(kGround, m_band.lo) + 1) break; // the ground will do
                if (sign > 0 && to >= m_band.hi - 1) break;
                if (crossed(std::floor(p.x / kCell) * kCell + kHalf, to + sign * kHalf)) continue;
                surface(out, to, -sign, p.x - p.half, p.x + kCell);
                break;
            }
        } else if ((p.mode == Mode::Ufo || p.mode == Mode::Swing) && tap.dur >= kLongHold && !p.ground)
            placeOrb(out, p, tap);
        else if ((p.mode == Mode::Ufo || p.mode == Mode::Ship) && std::abs(tap.t - m_markTime) < 0.02 && !p.ground)
            // The orb inside the portal: throws the new gamemode off towards the lane.
            put(out, (p.y > lane() + 50) != p.flipped ? id::OrbBlack : id::OrbYellow, p.x, p.y);
    } else if (m_armed && until <= 0) {
        if (m_down) press(out, p.t, false);
        press(out, p.t, true);
        m_pressSpot = {p.x, p.y};
        m_armed = false;
        ++m_tap;
        m_release = p.t + (p.mode == Mode::Wave || p.mode == Mode::Ship ? flyHold(p, tap) : tap.dur);
        // Tighter layouts take more of their clicks in mid-air.
        // But never too many in a row: touching a block puts everyone back in the same place.
        int const most = m_cfg.difficulty < 0.34 ? 1 : m_cfg.difficulty < 0.67 ? 2 : std::min(3, knowledge().orbsInARow);
        m_airTap = m_lifted && m_orbRun < most && int(m_rng() % 100) < 8 + 52 * m_cfg.difficulty;
    }
}
}
