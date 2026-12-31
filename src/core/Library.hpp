#pragma once
#include "Types.hpp"
#include <array>
#include <string>
#include <string_view>
#include <vector>
// What the generator has learned from real levels. Each level is boiled down to how it's put together:
// how long gamemodes last, which follow which, which orbs and speeds it uses. Never its actual objects.
namespace love {
enum OrbKind { OrbKYellow, OrbKPink, OrbKRed, OrbKBlue, OrbKGreen, OrbKBlack, OrbKDash, kOrbKinds };
constexpr int kModes = 9; // Mode::Auto stays empty

struct Reference {
    std::string id, name, source;
    float at = .8f;      // where on the difficulty slider
    bool on = true;
    float seconds = 0;
    int objects = 0, sections = 0;
    float sectionSeconds = 0; // typical length of one gamemode
    std::array<float, kModes> modeSeconds{};
    std::array<std::array<int, kModes>, kModes> changes{}; // from, to
    std::array<std::array<int, kOrbKinds>, kModes> orbs{};
    std::array<float, 5> speedSeconds{};
    float miniSeconds = 0;
    int gravityPortals = 0, portalOrbs = 0, moves = 0;
};

// Reads a level's own text (already unpacked). Empty when it worked, otherwise what's wrong.
std::string measureLevel(std::string_view level, Reference& out);

// Takes the name and the packed level out of a .gmd file. False when it isn't one.
bool readGmd(std::string_view file, std::string& name, std::string& packed);

// Many levels boiled down to one, for one spot on the slider.
struct Style {
    float trust = 0; // 0: nothing learned, keep to the built-in rules. Nears 1 with more levels.
    float sectionSeconds = 0;
    std::array<float, kModes> modes{};
    std::array<std::array<float, kModes>, kModes> after{}; // chance of the next gamemode
    std::array<std::array<float, kOrbKinds>, kModes> orbs{};
    std::array<float, 5> speeds{};
    float mini = 0, gravityPerSecond = 0;
    int levels = 0;
};

class Library {
public:
    std::vector<Reference> const& all() const { return m_all; }
    bool add(Reference r);           // false: already there, measurements refreshed
    void remove(std::string const& id); // and it stays gone, even when it came with the mod
    Reference* find(std::string const& id);
    Style style(double slider) const;
    std::string save() const;
    bool load(std::string_view text); // all or nothing
    int merge(std::string_view text); // adds what's new, returns how many
private:
    std::vector<Reference> m_all;
    std::vector<std::string> m_gone;
};
Library& library();

// Iterated SHA-256, for the lock on the menu page.
std::string sha256(std::string_view text);
std::string scramble(std::string_view salt, std::string_view word, int rounds);
}
