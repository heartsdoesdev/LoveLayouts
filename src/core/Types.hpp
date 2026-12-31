#pragma once
#include <cstdint>
#include <vector>

// Everything in core/ is plain C++ with no Geometry Dash dependency, so it can be unit tested.
namespace love {

enum class Mode : int { Auto = 0, Cube = 1, Ship, Wave, Ufo, Ball, Robot, Spider, Swing };

constexpr float kCell = 30.f;
constexpr float kGround = 90.f; // y of the top of the ground in editor coordinates

inline bool isFlying(Mode m) {
    return m == Mode::Ship || m == Mode::Wave || m == Mode::Ufo || m == Mode::Swing;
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

struct Settings {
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

struct Put { int id = 1; float x = 0, y = 0; };

struct PlayerSample {
    double t = 0;
    float x = 0, y = 0;
    double vy = 0;
    bool ground = false, flipped = false, dashing = false;
    Mode mode = Mode::Cube;
};

struct InputEvent { double t = 0; bool down = false; };

namespace id {
    constexpr int Block = 1, Spike = 8;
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
