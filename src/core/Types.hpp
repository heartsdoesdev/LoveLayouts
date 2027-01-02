#pragma once
#include <cstdint>
#include <vector>

// Everything in core/ is plain C++ with no Geometry Dash dependency, so it can be unit tested.
namespace love {

enum class Mode : int { Auto = 0, Cube = 1, Ship, Wave, Ufo, Ball, Robot, Spider, Swing };

constexpr float kCell = 30.f;
constexpr float kGround = 90.f; // y of the top of the ground in editor coordinates

constexpr float kLane = kGround + kCell * 7; // gameplay is steered to run around this height

inline bool isFlying(Mode m) {
    return m == Mode::Ship || m == Mode::Wave || m == Mode::Ufo || m == Mode::Swing;
}

// Without free camera the game closes these modes in between a floor and a ceiling of its own. Where those are
// depends only on how high the portal was. Cube and robot have neither.
struct Band {
    float lo = -1e6f, hi = 1e6f;
    bool locked() const { return hi < 1e5f; }
    float mid() const { return (lo + hi) / 2; }
};
inline Band bandFor(Mode m, float portalY) {
    if (m == Mode::Cube || m == Mode::Robot || m == Mode::Auto) return {};
    float const height = kCell * (m == Mode::Ball ? 8.f : m == Mode::Spider ? 9.f : 10.f);
    float const cell = (portalY - height / 2) / kCell;
    float lo = float(int(cell)) * kCell; // never below zero, so this rounds down
    if (lo < kGround) lo = kGround;
    return {lo, lo + height};
}

// All times are seconds from the start of the level.
struct Tap { double t = 0, dur = 0; double end() const { return t + dur; } };
struct ModeMark { double t = 0; Mode mode = Mode::Auto; };
struct SpeedMark { double t = 0; int speed = 1; }; // 0 = 0.5x, 1 = 1x ... 4 = 4x

struct Take {
    std::vector<Tap> taps;
    std::vector<ModeMark> modes;
    double end = 0;
};

// Half sizes of what actually hurts. The game replaces these with what it measures.
struct Hitboxes {
    float spikeW = 3, spikeH = 6;
    float saw[3] = {12, 22, 33};
};

struct Settings {
    Hitboxes hit;
    bool autoModes = true;
    bool autoSpeed = true;
    int fixedSpeed = 1;
    bool snap = true;
    int snapDiv = 4;          // subdivisions of a beat
    double difficulty = 0.5;  // 0 = roomy, 1 = tight
    uint32_t seed = 1;
};

struct Analysis {
    double bpm = 120, firstBeat = 0, length = 0;
    std::vector<double> onsets;
    std::vector<float> energy; // loudness, one value per kEnergyStep seconds, 0..1
    static constexpr double kEnergyStep = 0.25;
};

struct Put {
    int id = 1;
    float x = 0, y = 0;
    float rot = 0;
    bool flipX = false;
    bool snap = false; // x, y is a cell centre: seat the object in the cell the way the editor does
    float scale = 1;
    float wide = 1;  // stretched sideways by this much, so platforms can end exactly where they should
    int edges = 0;   // blocks: which sides are on the outside of the shape (1 top, 2 right, 4 bottom, 8 left)
    int group = 0;   // pieces of one structure share a number and always move together
    int away = 0;    // which way is away from the path: 1 up, -1 down
    int base = 0; // the plain version of a restyled piece, 0 if it is one
};

struct PlayerSample {
    double t = 0;
    float x = 0, y = 0;
    double vy = 0;
    float half = 15; // half the hitbox: smaller when mini
    float box = 0;   // half of what spikes can hit, if known
    bool ground = false, flipped = false, dashing = false;
    Mode mode = Mode::Cube;
};

struct InputEvent { double t = 0; bool down = false; };

// Two-bar phrases in an A A B A pattern, so ideas come back like they do in a real song.
// Returns 0..n-1, the same for every phrase that shares a letter within a section.
inline int phraseChoice(uint32_t seed, int phrase, int salt, int n) {
    constexpr int pattern[4] = {0, 0, 1, 0};
    int const group = phrase >= 0 ? phrase / 4 : -1, part = phrase >= 0 ? pattern[phrase % 4] : 0;
    uint32_t h = seed * 2654435761u ^ uint32_t(group * 8 + part + 64) * 2246822519u ^ uint32_t(salt) * 3266489917u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
    return int(h % uint32_t(n));
}

namespace id {
    constexpr int Block = 1, Spike = 8, SmallSpike = 39, Pit = 1715, Slab = 1903, Slope = 1743, WideSlope = 1744;
    constexpr int Saw[3] = {1707, 1706, 1705}; // small, medium, large
    constexpr float SawRadius[3] = {12, 22, 33};
    constexpr int PadYellow = 35, PadPink = 140, PadRed = 1332;
    constexpr int Square = 467, Line = 468; // hollow block, and a single side of one
    constexpr int OrbGreen = 1022, GravityUp = 11, Mini = 101, Big = 99;
    constexpr int OrbYellow = 36, OrbPink = 141, OrbRed = 1333, OrbBlue = 84, OrbBlack = 1330, OrbDash = 1704;
    constexpr int GravityNormal = 10;
    constexpr int Speed[5] = {200, 201, 202, 203, 1334};
    inline int portal(Mode m) {
        switch (m) {
            case Mode::Ship: return 13;   case Mode::Wave: return 660;
            case Mode::Ufo: return 111;   case Mode::Ball: return 47;
            case Mode::Robot: return 745; case Mode::Spider: return 1331;
            case Mode::Swing: return 1933; default: return 12;
        }
    }
}
}
