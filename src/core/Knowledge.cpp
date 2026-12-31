#include "Knowledge.hpp"
#include "KnowledgeText.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace love {
bool Knowledge::parse(std::string_view text, Knowledge& out) {
    Knowledge k;
    std::istringstream in{std::string(text)};
    int version = 0;
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::istringstream words(line);
        std::string what;
        if (!(words >> what) || what[0] == '#') continue;
        if (what == "version") words >> version;
        else if (what == "orbs_in_a_row") { if (!(words >> k.orbsInARow) || k.orbsInARow < 1) return false; }
        else if (what == "tier") {
            Tier t;
            if (!(words >> t.at >> t.measured >> t.tight >> t.typical >> t.loose >> t.pressure)) return false;
            std::getline(words >> std::ws, t.name);
            if (t.name.empty() || t.tight < 1 || t.typical < t.tight || t.loose < t.typical || t.loose > 2000) return false;
            if (!k.tiers.empty() && t.at <= k.tiers.back().at) return false;
            k.tiers.push_back(t);
        } // anything else is for a newer version of the mod
    }
    if (version != 1 || k.tiers.size() < 2) return false;
    out = std::move(k);
    return true;
}

static float between(float a, float b, float f) { return a * std::pow(b / a, f); }

Tier Knowledge::at(double slider) const {
    auto it = std::find_if(tiers.begin(), tiers.end(), [&](Tier const& t) { return t.at >= slider; });
    if (it == tiers.begin()) return tiers.front();
    if (it == tiers.end()) return tiers.back();
    auto const &a = *(it - 1), &b = *it;
    float const f = float((slider - a.at) / (b.at - a.at));
    Tier t = f < .5f ? a : b; // the name of the nearest one
    t.at = float(slider);
    t.tight = between(a.tight, b.tight, f);
    t.typical = between(a.typical, b.typical, f);
    t.loose = between(a.loose, b.loose, f);
    return t;
}

float Knowledge::window(double slider, double rank) const {
    auto const t = at(slider);
    float const r = float(std::clamp(rank, 0., 1.));
    return r < .5f ? between(t.tight, t.typical, r * 2) : between(t.typical, t.loose, r * 2 - 1);
}

std::string Knowledge::closest(std::vector<int> const& windows, double seconds) const {
    double sum = 0;
    for (int w : windows) if (w >= 1 && w <= 10) sum += 1. / w;
    double const p = seconds > 0 ? sum / seconds : 0;
    Tier const *best = nullptr, *first = nullptr;
    for (auto const& t : tiers) if (t.pressure > 0) {
        if (!first) first = &t;
        if (p > 0 && (!best || std::abs(std::log(p / t.pressure)) < std::abs(std::log(p / best->pressure)))) best = &t;
    }
    if (!first) return "";
    return !best || p < first->pressure * .4 ? "below " + first->name : best->name;
}

static Knowledge& current() {
    static Knowledge k = [] { Knowledge b; Knowledge::parse(kKnowledge, b); return b; }();
    return k;
}
Knowledge const& knowledge() { return current(); }
bool useKnowledge(std::string_view text) { return Knowledge::parse(text, current()); }
}
