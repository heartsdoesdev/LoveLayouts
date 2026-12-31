#pragma once
#include "core/Library.hpp"
#include <Geode/Geode.hpp>
#include <functional>

// Keeps the library of learned levels on disk and feeds it from the game.
namespace learned {
using Done = std::function<void(std::string error)>; // empty when it worked
void load();
void save();
// Any level the game has: made here, saved, or just downloaded.
void study(GJGameLevel* level, Done done);
void study(std::string packed, love::Reference about, Done done);
void studyFile(std::string const& file, float at, Done done);
float tierOf(GJGameLevel* level, float otherwise);

// Downloads levels by ID, one after another, and studies each.
class Fetcher : public LevelDownloadDelegate {
public:
    static Fetcher& get() { static Fetcher f; return f; }
    void add(int id, float at);
    size_t left() const { return m_queue.size(); }
    std::function<void()> changed; // the page, while it's open
private:
    void next();
    void finish(int id, std::string const& error);
    void levelDownloadFinished(GJGameLevel* level) override;
    void levelDownloadFailed(int response) override;
    void letGo();
    struct Want { int id; float at; };
    std::vector<Want> m_queue;
    bool m_busy = false, m_hooked = false;
    int m_turn = 0;
};
}
