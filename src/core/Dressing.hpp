#pragma once
#include "Plan.hpp"
#include <vector>
namespace love {
struct Dressed {
    std::vector<Put> fixed;   // what the run depends on: portals, orbs, pads, platforms
    std::vector<Put> pieces;  // everything built around it
    std::vector<int> windows; // per click, how many physics ticks (1/240 s) of timing survive
};
// Turns the bare path into a level: an island gate for every click, platforms where the player
// lands, scenery that follows the same line, and a border that closes it all off.
Dressed dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live,
    std::vector<InputEvent> const& inputs, Timeline const& line, Settings const& cfg);
// Picks the actual objects: hollow outlines for blocks, one family of spikes and saws for the whole level.
void restyle(std::vector<Put>& pieces, Settings const& cfg, bool joined);
struct Point { float x, y; };
// Moves whole structures back from where the player touched them, or drops them if that hasn't helped.
size_t relax(std::vector<Put>& pieces, std::vector<Point> const& hits, bool drop);
}
