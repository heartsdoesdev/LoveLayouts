#pragma once
#include "Types.hpp"
#include <vector>
namespace love {
// Corridors around flying sections and spikes under jumps, built around the path really flown.
std::vector<Put> dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Settings const& cfg);
struct Point { float x, y; };
// Removes the pieces that touched the player in the test run. Returns how many went.
size_t cull(std::vector<Put>& pieces, std::vector<Point> const& hits);
}
