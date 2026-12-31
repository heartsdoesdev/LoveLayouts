#pragma once
#include "Types.hpp"
namespace love {
struct Twist {
    enum Kind { FlipUp, FlipDown, Mini, Big };
    double t = 0;
    Kind kind = FlipUp;
};
struct Timeline {
    std::vector<Twist> twists;     // gravity and size changes inside a section
    double beat = 0.5, origin = 0;
    std::vector<Tap> taps;
    std::vector<ModeMark> modes;   // resolved, never Mode::Auto
    std::vector<SpeedMark> speeds;
    double end = 0;
};
// songStart: the point in the song where the level begins.
Timeline makeTimeline(Take const& take, Analysis const& song, double songStart, Settings const& cfg);
// A click pattern taken from the song itself, for when the player doesn't tap one.
Take autoTake(Analysis const& song, double songStart, double seconds, Settings const& cfg);
}
