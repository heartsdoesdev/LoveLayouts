#pragma once
#include "Plan.hpp"
#include <vector>
namespace love {
// Turns the bare path into gameplay: spikes, pits, pillars, saws, gates, corridors and hanging
// hazards. Every piece is measured against the path that was really flown, so it threatens
// a missed click without touching a good one.
std::vector<Put> dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live,
    Timeline const& line, Settings const& cfg);
// Swaps pieces for others with the same hitbox, so the scenery changes through the level.
void restyle(std::vector<Put>& pieces, std::vector<PlayerSample> const& path, Timeline const& line, Settings const& cfg);
struct Point { float x, y; };
// Removes the pieces that touched the player in the test run. Returns how many went.
size_t cull(std::vector<Put>& pieces, std::vector<Point> const& hits);
}
