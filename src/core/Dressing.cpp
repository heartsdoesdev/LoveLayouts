#include "Dressing.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace love {
std::vector<Put> dress(std::vector<PlayerSample> const& path, std::vector<Put> const& live, Settings const& cfg) {
    struct Col { float lo = 1e9f, hi = -1e9f; bool fly = false, surf = false; float need = 0; };
    std::map<int, Col> cols;
    std::map<int, float> above; // lowest the player gets close to the middle of each column
    double const d = std::clamp(cfg.difficulty, 0.0, 1.0);
    auto mix = [d](double easy, double hard) { return float(easy + (hard - easy) * d); };
    for (auto const& p : path) {
        auto& c = cols[int(std::floor(p.x / kCell))];
        int const mid = int(std::floor(p.x / kCell));
        for (int k = mid - 1; k <= mid + 1; ++k)
            if (std::abs(p.x - (k * kCell + 15)) <= 24) above[k] = std::min(above.contains(k) ? above[k] : 1e9f, p.y);
        c.lo = std::min(c.lo, p.y);
        c.hi = std::max(c.hi, p.y);
        if (isFlying(p.mode)) {
            c.fly = true;
            c.need = std::max(c.need, p.mode == Mode::Wave ? mix(65, 30) : p.mode == Mode::Ufo ? mix(95, 58) : mix(85, 48));
        } else c.surf = true;
    }

    std::vector<Put> out;
    std::set<std::pair<int, int>> used;
    for (auto const& l : live)
        if (l.id == id::Block) used.insert({int(std::floor(l.x / kCell)), int(std::floor(l.y / kCell))});
    auto add = [&](int id, int c, int r) {
        if (used.insert({c, r}).second) out.push_back({id, c * kCell + 15, r * kCell + 15});
    };
    auto flying = [&](int c) { auto it = cols.find(c); return it != cols.end() && it->second.fly && !it->second.surf; };

    // Flying: first open row and first closed row above it, per column.
    int const groundRow = int(kGround / kCell);
    std::map<int, std::pair<int, int>> gap;
    for (auto const& [c, col] : cols) {
        if (!flying(c)) continue;
        float m = col.need;
        for (int k : {-2, -1, 1, 2}) if (!flying(c + k)) { m += 45; break; } // room for portals
        gap[c] = {std::max(groundRow, int(std::floor((col.lo - m) / kCell))), int(std::ceil((col.hi + m) / kCell))};
    }
    for (auto const& [c, g] : gap) {
        int low = g.first, high = g.second;
        for (int k : {-1, 1}) if (auto it = gap.find(c + k); it != gap.end()) {
            low = std::min(low, it->second.first);
            high = std::max(high, it->second.second);
        }
        for (int r = std::min(low, g.first - 1); r < g.first; ++r) if (r >= groundRow) add(id::Block, c, r);
        for (int r = g.second; r <= std::max(high - 1, g.second); ++r) add(id::Block, c, r);
    }

    // On foot: spikes on the ground wherever the player is clear of it.
    float const clear = mix(38, 26);
    for (auto const& [c, col] : cols) {
        if (!col.surf) continue;
        bool ok = above.contains(c) && above[c] - 15 >= kGround + clear;
        for (int k = -1; k <= 1 && ok; ++k) {
            auto it = cols.find(c + k);
            ok = it != cols.end() && !it->second.fly;
        }
        if (ok) add(id::Spike, c, groundRow);
    }
    return out;
}

size_t cull(std::vector<Put>& pieces, std::vector<Point> const& hits) {
    size_t before = pieces.size();
    std::erase_if(pieces, [&](Put const& p) {
        return std::any_of(hits.begin(), hits.end(), [&](Point const& h) {
            return std::abs(h.x - p.x) < 34 && std::abs(h.y - p.y) < 34;
        });
    });
    return before - pieces.size();
}
}
