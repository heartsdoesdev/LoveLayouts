#pragma once
#include <string>
#include <string_view>
#include <vector>
// The generator's side of LoveLayouts Intelligence. The library itself lives outside the mod (see intelligence/);
// all that crosses over is one small text file, built into the mod and replaceable without rebuilding it.
namespace love {
struct Tier {
    float at = 0;           // where on the slider
    bool measured = false;  // from real levels, or a design choice
    float tight = 0, typical = 0, loose = 0; // click windows, in frames of 1/240 s
    float pressure = 0;     // tight clicks a second, weighed by how tight. 0 when unknown.
    std::string name;
};
struct Knowledge {
    std::vector<Tier> tiers;
    int orbsInARow = 4;

    // False when the text makes no sense; then nothing changes.
    static bool parse(std::string_view text, Knowledge& out);
    Tier at(double slider) const;
    // The click window for one click. rank: 0 for the tightest of its kind, 1 for the loosest.
    float window(double slider, double rank) const;
    // What a set of windows plays closest to. Only an estimate: precision isn't the same as difficulty.
    std::string closest(std::vector<int> const& windows, double seconds) const;
};
Knowledge const& knowledge();
bool useKnowledge(std::string_view text);
}
