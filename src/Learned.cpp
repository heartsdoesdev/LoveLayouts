#include "Learned.hpp"
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/utils/file.hpp>
#include <thread>

using namespace geode::prelude;

namespace learned {
static auto place() { return Mod::get()->getSaveDir() / "learned.txt"; }

void load() {
    auto& lib = love::library();
    if (auto text = file::readString(place()); text && !lib.load(text.unwrap())) {
        log::warn("learned.txt can't be read; keeping it as learned-broken.txt and starting over");
        (void)file::writeStringSafe(Mod::get()->getSaveDir() / "learned-broken.txt", text.unwrap());
    }
    // Levels that come with the mod, unless they were removed here before.
    if (auto text = file::readString(Mod::get()->getResourcesDir() / "library.txt")) {
        int const fresh = lib.merge(text.unwrap());
        if (fresh < 0) log::warn("the built-in library can't be read");
        else if (fresh) save();
    } else log::warn("the built-in library is missing");
    log::info("{} learned levels", lib.all().size());
}
void save() {
    if (auto done = file::writeStringSafe(place(), love::library().save()); !done) log::error("couldn't save what was learned");
}

void study(std::string packed, love::Reference about, Done done) {
    std::thread([packed = std::move(packed), about = std::move(about), done = std::move(done)]() mutable {
        std::string error;
        // A level is either plain text or the same thing zipped.
        bool const plain = packed.substr(0, 300).find(',') != std::string::npos;
        std::string const text = plain ? packed : std::string(ZipUtils::decompressString(packed, false, 11));
        if (text.empty()) error = "The level data couldn't be unpacked.";
        else error = love::measureLevel(text, about);
        queueInMainThread([about = std::move(about), error = std::move(error), done = std::move(done)] {
            if (error.empty()) {
                love::library().add(about);
                save();
                log::info("learned from {}: {:.0f} s, {} sections, {} objects", about.name, about.seconds, about.sections, about.objects);
            } else log::info("didn't learn from {}: {}", about.name, error);
            if (done) done(error);
        });
    }).detach();
}

float tierOf(GJGameLevel* level, float otherwise) {
    if (level->m_demon.value() > 0) switch (level->m_demonDifficulty) {
        case 3: return .3f;  // easy
        case 4: return .35f; // medium
        case 5: return .6f;  // insane
        case 6: return .8f;  // extreme
        default: return .4f; // hard
    }
    int const stars = level->m_stars.value();
    return stars <= 0 ? otherwise : stars <= 3 ? 0.f : stars <= 7 ? .15f : .25f;
}

void study(GJGameLevel* level, Done done) {
    std::string packed = level->m_levelString;
    if (packed.empty()) { if (done) done("This level isn't downloaded. Open it in the game once, or add it by its ID."); return; }
    int const number = level->m_levelID.value();
    bool const online = number > 0 && level->m_levelType != GJLevelType::Editor;
    love::Reference r;
    r.name = level->m_levelName;
    r.id = online ? fmt::format("gd-{}", number) : "own-" + r.name;
    r.source = online ? fmt::format("level {} by {}", number, std::string(level->m_creatorName)) : "made on this computer";
    r.at = tierOf(level, .8f);
    study(std::move(packed), std::move(r), std::move(done));
}

void studyFile(std::string const& data, float at, Done done) {
    love::Reference r;
    std::string packed;
    if (!love::readGmd(data, r.name, packed)) { if (done) done("That file isn't a .gmd level."); return; }
    r.id = "file-" + love::sha256(packed).substr(0, 16);
    r.source = "imported file";
    r.at = at;
    study(std::move(packed), std::move(r), std::move(done));
}

void Fetcher::add(int id, float at) {
    for (auto const& w : m_queue) if (w.id == id) return;
    m_queue.push_back({id, at});
    this->next();
}

void Fetcher::next() {
    if (m_busy) return;
    if (m_queue.empty()) return this->letGo();
    m_busy = true;
    auto const want = m_queue.front();
    int const turn = ++m_turn;
    auto glm = GameLevelManager::get();
    if (auto have = glm->getSavedLevel(want.id); have && !std::string(have->m_levelString).empty()) return this->levelDownloadFinished(have);
    if (!m_hooked) m_hooked = true;
    glm->m_levelDownloadDelegate = this;
    glm->downloadLevel(want.id, false, 0);
    // The game doesn't always answer. Don't wait forever.
    std::thread([turn] {
        std::this_thread::sleep_for(std::chrono::seconds(25));
        queueInMainThread([turn] { auto& f = Fetcher::get(); if (f.m_busy && f.m_turn == turn) f.finish(f.m_queue.front().id, "no answer from the servers"); });
    }).detach();
}

void Fetcher::levelDownloadFinished(GJGameLevel* level) {
    if (!m_busy || m_queue.empty() || !level || level->m_levelID.value() != m_queue.front().id) return;
    auto const want = m_queue.front();
    ++m_turn; // it answered, so the time limit no longer counts
    if (std::string(level->m_levelString).empty()) return this->finish(want.id, "it came back empty");
    study(level, [this, want](std::string error) {
        // A level nobody has rated yet says nothing about its difficulty: go by what was chosen for it.
        if (auto r = love::library().find(fmt::format("gd-{}", want.id)); r && error.empty() && want.at >= 0) { r->at = want.at; save(); }
        this->finish(want.id, error);
    });
}
void Fetcher::levelDownloadFailed(int response) {
    if (m_busy && !m_queue.empty()) this->finish(m_queue.front().id, response == -1 ? "it wasn't found, or the servers refused" : fmt::format("error {}", response));
}

void Fetcher::finish(int id, std::string const& error) {
    if (!m_queue.empty() && m_queue.front().id == id) m_queue.erase(m_queue.begin());
    ++m_turn;
    auto r = love::library().find(fmt::format("gd-{}", id));
    if (error.empty() && r) Notification::create(fmt::format("Learned from {}", r->name), NotificationIcon::Success)->show();
    else Notification::create(fmt::format("Level {}: {}", id, error), NotificationIcon::Error, 4.f)->show();
    if (changed) changed();
    // A pause in between: the servers turn away anyone asking too fast.
    int const turn = m_turn;
    if (m_queue.empty()) { m_busy = false; return this->letGo(); }
    std::thread([turn] {
        std::this_thread::sleep_for(std::chrono::seconds(4));
        queueInMainThread([turn] { auto& f = Fetcher::get(); if (f.m_turn != turn) return; f.m_busy = false; f.next(); });
    }).detach();
}
void Fetcher::letGo() {
    if (!m_hooked) return;
    auto glm = GameLevelManager::get();
    // Whoever was listening before may have closed since, so just stop listening.
    if (glm->m_levelDownloadDelegate == this) glm->m_levelDownloadDelegate = nullptr;
    m_hooked = false;
}
}

$on_mod(Loaded) { learned::load(); }
