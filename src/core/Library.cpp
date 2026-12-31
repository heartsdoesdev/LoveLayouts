#include "Library.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <sstream>
#include <utility>

namespace love {
namespace {
constexpr float kSpeedOf[5] = {251.16f, 311.58f, 387.42f, 468.f, 576.f};

int modeOf(int id) {
    for (int m = 1; m <= 8; ++m) if (id == id::portal(Mode(m))) return m;
    return 0;
}
int speedOf(int id) {
    for (int i = 0; i < 5; ++i) if (id == id::Speed[i]) return i;
    return -1;
}
int orbOf(int id) {
    switch (id) {
        case id::OrbYellow: return OrbKYellow;
        case id::OrbPink: return OrbKPink;
        case id::OrbRed: return OrbKRed;
        case id::OrbBlue: return OrbKBlue;
        case id::OrbGreen: return OrbKGreen;
        case id::OrbBlack: return OrbKBlack;
        case id::OrbDash: case 1751: return OrbKDash;
        default: return -1;
    }
}
double number(std::string_view s) {
    double v = 0;
    auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), v);
    return bad == std::errc() && std::isfinite(v) ? v : 0;
}
// Walks "key,value,key,value".
template <class F> void pairs(std::string_view s, F&& f) {
    while (!s.empty()) {
        size_t const a = s.find(',');
        if (a == s.npos) return;
        size_t const b = s.find(',', a + 1);
        f(s.substr(0, a), s.substr(a + 1, b == s.npos ? s.npos : b - a - 1));
        if (b == s.npos) return;
        s.remove_prefix(b + 1);
    }
}
std::string clean(std::string s) {
    for (char& c : s) if (static_cast<unsigned char>(c) < 32) c = ' ';
    return s.empty() ? "?" : s;
}
}

std::string measureLevel(std::string_view level, Reference& out) {
    struct Thing { float x, y; int id; };
    std::vector<Thing> things;
    size_t cut = level.find(';');
    if (cut == level.npos) return "There are no objects in this level.";
    int mode = 1, speed = 1;
    bool mini = false, platformer = false;
    pairs(level.substr(0, cut), [&](std::string_view k, std::string_view v) {
        // The game numbers its own way: cube, ship, ball, ufo, wave, robot, spider, swing.
        constexpr int modes[] = {1, 2, 5, 4, 3, 6, 7, 8};
        int const n = int(number(v));
        if (k == "kA2" && n >= 0 && n < 8) mode = modes[n];
        else if (k == "kA3") mini = n == 1;
        else if (k == "kA4") speed = n == 1 ? 0 : n == 0 ? 1 : std::clamp(n, 0, 4);
        else if (k == "kA22") platformer = n == 1;
    });
    if (platformer) return "This is a platformer level. Only classic levels can be learned from.";

    Reference r;
    float end = 0;
    for (level.remove_prefix(cut + 1); !level.empty();) {
        cut = level.find(';');
        auto const one = level.substr(0, cut);
        level.remove_prefix(cut == level.npos ? level.size() : cut + 1);
        Thing t{0, 0, 0};
        bool active = true;
        pairs(one, [&](std::string_view k, std::string_view v) {
            if (k == "1") t.id = int(number(v));
            else if (k == "2") t.x = float(number(v));
            else if (k == "3") t.y = float(number(v));
            else if (k == "13") active = number(v) != 0;
        });
        if (t.id <= 0) continue;
        ++r.objects;
        if (t.id == 901) ++r.moves;
        // Triggers and strays far out don't make a level longer: count what's played.
        bool const matters = modeOf(t.id) || orbOf(t.id) >= 0 || (speedOf(t.id) >= 0 && active)
            || t.id == id::Mini || t.id == id::Big || t.id == id::GravityUp || t.id == id::GravityNormal;
        if (matters && t.x >= 0) { things.push_back(t); end = std::max(end, t.x); }
    }
    if (r.objects < 20 || things.size() < 5) return "There isn't enough gameplay in this level to learn from.";
    std::stable_sort(things.begin(), things.end(), [](Thing const& a, Thing const& b) { return a.x < b.x; });

    std::vector<Thing> orbs;
    for (auto const& t : things) if (orbOf(t.id) >= 0) orbs.push_back(t);
    std::vector<float> lengths;
    float x = 0, inMode = 0;
    auto pass = [&](float to) {
        float const dt = std::max(0.f, to - x) / kSpeedOf[speed];
        r.seconds += dt; inMode += dt;
        r.modeSeconds[size_t(mode)] += dt;
        r.speedSeconds[size_t(speed)] += dt;
        if (mini) r.miniSeconds += dt;
        x = std::max(x, to);
    };
    for (auto const& t : things) {
        pass(t.x);
        if (int const s = speedOf(t.id); s >= 0) speed = s;
        else if (int const m = modeOf(t.id); m && m != mode) {
            ++r.changes[size_t(mode)][size_t(m)];
            // Two portals on one spot are one change, not a section of no length.
            if (inMode > .05f) lengths.push_back(inMode);
            for (auto it = std::lower_bound(orbs.begin(), orbs.end(), t.x - 26, [](Thing const& o, float v) { return o.x < v; }); it != orbs.end() && it->x < t.x + 26; ++it)
                if (std::abs(it->y - t.y) < 34) { ++r.portalOrbs; break; }
            mode = m; inMode = 0;
        } else if (int const o = orbOf(t.id); o >= 0) ++r.orbs[size_t(mode)][size_t(o)];
        else if (t.id == id::Mini) mini = true;
        else if (t.id == id::Big) mini = false;
        else if (t.id == id::GravityUp || t.id == id::GravityNormal) ++r.gravityPortals;
    }
    if (inMode > .05f) lengths.push_back(inMode);
    if (r.seconds < 5) return "This level is shorter than five seconds.";
    std::nth_element(lengths.begin(), lengths.begin() + ptrdiff_t(lengths.size() / 2), lengths.end());
    r.sections = int(lengths.size());
    r.sectionSeconds = lengths[lengths.size() / 2];
    r.id = out.id; r.name = out.name; r.source = out.source; r.at = out.at; r.on = out.on;
    out = std::move(r);
    return "";
}

bool readGmd(std::string_view file, std::string& name, std::string& packed) {
    auto value = [&](std::string_view key) -> std::string_view {
        size_t at = file.find(std::string("<k>") + std::string(key) + "</k>");
        if (at == file.npos) return {};
        at = file.find("<s>", at);
        size_t const end = at == file.npos ? at : file.find("</s>", at);
        return end == file.npos ? std::string_view() : file.substr(at + 3, end - at - 3);
    };
    packed = value("k4");
    name = value("k2");
    return !packed.empty();
}

bool Library::add(Reference r) {
    r.name = clean(r.name); r.source = clean(r.source); r.id = clean(r.id);
    std::erase(m_gone, r.id);
    if (auto old = find(r.id)) { r.on = old->on; r.at = old->at; *old = std::move(r); return false; }
    m_all.push_back(std::move(r));
    return true;
}
void Library::remove(std::string const& id) {
    if (!std::erase_if(m_all, [&](Reference const& r) { return r.id == id; })) return;
    m_gone.push_back(id);
}
Reference* Library::find(std::string const& id) {
    auto it = std::find_if(m_all.begin(), m_all.end(), [&](Reference const& r) { return r.id == id; });
    return it == m_all.end() ? nullptr : &*it;
}

Style Library::style(double slider) const {
    Style s;
    float total = 0, lengths = 0;
    auto share = [](auto const& from, auto& to, float weight) { // every level counts the same, however long it is
        float sum = 0;
        for (auto v : from) sum += float(v);
        if (sum > 0) for (size_t i = 0; i < from.size(); ++i) to[i] += weight * float(from[i]) / sum;
        return sum > 0;
    };
    for (auto const& r : m_all) {
        if (!r.on || r.seconds <= 0) continue;
        float const off = float(r.at - slider) / .2f; // one tier away counts for about a third
        float const w = std::exp(-off * off);
        if (w < .02f) continue;
        ++s.levels;
        total += w;
        lengths += w * std::log(std::max(.1f, r.sectionSeconds));
        share(r.modeSeconds, s.modes, w);
        share(r.speedSeconds, s.speeds, w);
        for (size_t m = 1; m < kModes; ++m) { share(r.changes[m], s.after[m], w); share(r.orbs[m], s.orbs[m], w); }
        s.mini += w * r.miniSeconds / r.seconds;
        s.gravityPerSecond += w * float(r.gravityPortals) / r.seconds;
    }
    if (total <= 0) return {};
    auto even = [](auto& a) { float sum = 0; for (float v : a) sum += v; if (sum > 0) for (float& v : a) v /= sum; };
    even(s.modes); even(s.speeds);
    for (size_t m = 1; m < kModes; ++m) { even(s.after[m]); even(s.orbs[m]); }
    s.sectionSeconds = std::exp(lengths / total);
    s.mini /= total; s.gravityPerSecond /= total;
    s.trust = total / (total + 1); // one level: half its way, three: three quarters
    return s;
}

// One level per line, fields split by tabs.
std::string Library::save() const {
    std::ostringstream o;
    o << "lovelayouts-library 1\n";
    for (auto const& id : m_gone) o << "gone\t" << id << '\n';
    for (auto const& r : m_all) {
        o << "level\t" << r.id << '\t' << r.name << '\t' << r.source << '\t' << r.at << '\t' << r.on << '\t' << r.seconds << '\t' << r.objects << '\t' << r.sections
          << '\t' << r.sectionSeconds << '\t' << r.miniSeconds << '\t' << r.gravityPortals << '\t' << r.portalOrbs << '\t' << r.moves;
        for (float v : r.modeSeconds) o << '\t' << v;
        for (float v : r.speedSeconds) o << '\t' << v;
        for (auto const& row : r.changes) for (int v : row) o << '\t' << v;
        for (auto const& row : r.orbs) for (int v : row) o << '\t' << v;
        o << '\n';
    }
    return o.str();
}

static bool read(std::string_view text, std::vector<Reference>& all, std::vector<std::string>& gone) {
    bool first = true;
    while (!text.empty()) {
        size_t const cut = text.find('\n');
        auto line = text.substr(0, cut);
        text.remove_prefix(cut == text.npos ? text.size() : cut + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (std::exchange(first, false)) { if (line != "lovelayouts-library 1") return false; continue; }
        std::vector<std::string_view> f;
        for (size_t at = 0; at <= line.size();) {
            size_t const tab = std::min(line.find('\t', at), line.size());
            f.push_back(line.substr(at, tab - at));
            at = tab + 1;
        }
        if (f[0] == "gone" && f.size() == 2) { gone.emplace_back(f[1]); continue; }
        if (f[0] != "level") continue;
        constexpr size_t want = 14 + kModes + 5 + kModes * kModes + kModes * kOrbKinds;
        if (f.size() != want) return false;
        size_t i = 1;
        auto str = [&] { return std::string(f[i++]); };
        auto num = [&] { return float(std::max(0., number(f[i++]))); };
        Reference r;
        r.id = str(); r.name = str(); r.source = str();
        r.at = std::min(1.f, num()); r.on = num() != 0; r.seconds = num(); r.objects = int(num()); r.sections = int(num());
        r.sectionSeconds = num(); r.miniSeconds = num(); r.gravityPortals = int(num()); r.portalOrbs = int(num()); r.moves = int(num());
        for (float& v : r.modeSeconds) v = num();
        for (float& v : r.speedSeconds) v = num();
        for (auto& row : r.changes) for (int& v : row) v = int(num());
        for (auto& row : r.orbs) for (int& v : row) v = int(num());
        if (r.id.empty() || r.seconds <= 0) return false;
        all.push_back(std::move(r));
    }
    return !first;
}
bool Library::load(std::string_view text) {
    std::vector<Reference> all; std::vector<std::string> gone;
    if (!read(text, all, gone)) return false;
    m_all = std::move(all); m_gone = std::move(gone);
    return true;
}
int Library::merge(std::string_view text) {
    std::vector<Reference> all; std::vector<std::string> gone;
    if (!read(text, all, gone)) return -1;
    int fresh = 0;
    for (auto& r : all) if (!find(r.id) && std::find(m_gone.begin(), m_gone.end(), r.id) == m_gone.end()) { m_all.push_back(std::move(r)); ++fresh; }
    return fresh;
}
Library& library() { static Library l; return l; }

std::string sha256(std::string_view text) {
    static constexpr uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::string m(text);
    uint64_t const bits = uint64_t(m.size()) * 8;
    m += char(0x80);
    while (m.size() % 64 != 56) m += '\0';
    for (int i = 7; i >= 0; --i) m += char(bits >> (i * 8) & 255);
    auto turn = [](uint32_t v, int n) { return v >> n | v << (32 - n); };
    for (size_t at = 0; at < m.size(); at += 64) {
        uint32_t w[64], v[8];
        for (size_t i = 0; i < 16; ++i) { w[i] = 0; for (size_t j = 0; j < 4; ++j) w[i] = w[i] << 8 | uint8_t(m[at + i * 4 + j]); }
        for (int i = 16; i < 64; ++i) w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::copy(h, h + 8, v);
        for (int i = 0; i < 64; ++i) {
            uint32_t const a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t const b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j) v[j] = v[j - 1];
            v[4] += a; v[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += v[i];
    }
    std::string out;
    for (uint32_t v : h) for (int i = 7; i >= 0; --i) out += "0123456789abcdef"[v >> (i * 4) & 15];
    return out;
}
std::string scramble(std::string_view salt, std::string_view word, int rounds) {
    std::string h = sha256(std::string(salt) + std::string(word));
    for (int i = 0; i < rounds; ++i) h = sha256(std::string(salt) + h);
    return h;
}
}
