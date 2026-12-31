#pragma once
#include "Plan.hpp"
#include <vector>
namespace love {
// A platform the player stands on (or, upside down, under).
struct Deck {
    bool above; float y, left, right; int from, to; bool runOff;
    std::vector<std::pair<int, int>> jumps; // where the player leaves it and comes back, as places in the path
    bool real = false;
};
struct Dressed {
    std::vector<Put> fixed;   // what the run depends on: portals, orbs, pads, platforms
    std::vector<Deck> decks;
    std::vector<Put> pieces;  // everything built around it
    std::vector<int> windows; // per click, how many physics ticks (1/240 s) of timing survive
};
// It takes two steps, because platforms cut to size never play exactly like the rough blocks of the
// first run. lay() makes the platforms. Then the taps are replayed on just those, and dress() builds
// everything that kills around the path that really came out.
Dressed lay(std::vector<PlayerSample> const& path, std::vector<Put> const& live,
    std::vector<InputEvent> const& inputs, Timeline const& line, Settings const& cfg);
void dress(std::vector<PlayerSample> const& path, Dressed& level, std::vector<InputEvent> const& inputs,
    Timeline const& line, Settings const& cfg);
// Replays the route on the real platforms. Tiny differences in how the game handles a landing would add up
// until the taps no longer line up with anything, so each platform is only put down just before the player
// gets there, moved over by however far off the plan the player is by then.
class Settler {
public:
    Settler(std::vector<PlayerSample> const& plan, Dressed& level);
    // The pieces that have to exist by now. Also moves them inside the level itself.
    void tick(PlayerSample const& p, std::vector<Put>& out);
private:
    struct Batch { float left; std::vector<size_t> pieces; int deck = -1; };
    std::vector<PlayerSample> const& m_plan;
    Dressed& m_level;
    std::vector<Batch> m_batches;
    size_t m_next = 0, m_at = 0;
};
// Picks the actual objects: hollow outlines for blocks, one family of spikes and saws for the whole level.
// lines: draw shapes as one outline. Otherwise every block is its own hollow square.
void restyle(std::vector<Put>& pieces, Settings const& cfg, bool lines);
struct Point { float x, y; };
// Moves whole structures back from where the player touched them, or drops them if that hasn't helped.
size_t relax(std::vector<Put>& pieces, std::vector<Point> const& hits, bool drop);
}
