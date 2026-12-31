#include "Project.hpp"
#include "core/Rhythm.hpp"
#include <Geode/fmod/fmod.hpp>
#include <cstring>
#include <thread>

using namespace geode::prelude;
namespace fs = std::filesystem;

static std::string text(fs::path const& p) { auto u = p.u8string(); return {u.begin(), u.end()}; }
static fs::path toPath(std::string const& s) { return fs::path(std::u8string(s.begin(), s.end())); }

Project& Project::get() { static Project p; return p; }

static std::string keyFor(LevelEditorLayer* editor) {
    return "level-" + std::string(editor->m_level->m_levelName);
}

void Project::setSong(fs::path path, std::string name) {
    if (path == songPath) return;
    songPath = std::move(path);
    songName = std::move(name);
    analyzed = analyzing = false;
    ++m_job;
    m_waiting.clear();
    ownBeat = false;
    song = {};
}

bool Project::useLevelSong(LevelEditorLayer* editor) {
    auto level = editor->m_level;
    int id = level->m_songID;
    auto music = MusicDownloadManager::sharedState();
    if (id > 0) {
        fs::path path = toPath(music->pathForSong(id));
        std::error_code ec;
        if (!fs::exists(path, ec)) return false;
        std::string name = fmt::format("Song {}", id);
        if (id == importedID) name = songName;
        else if (auto info = music->getSongInfoObject(id)) name = std::string(info->m_songName);
        setSong(path, name);
        return true;
    }
    std::string file = LevelTools::getAudioFileName(level->m_audioTrack);
    std::string full = CCFileUtils::get()->fullPathForFilename(file.c_str(), false);
    std::error_code ec;
    if (!fs::exists(toPath(full), ec)) return false;
    setSong(toPath(full), std::string(LevelTools::getAudioTitle(level->m_audioTrack)));
    return true;
}

Result<> Project::importSong(LevelEditorLayer* editor, fs::path const& file) {
    std::error_code ec;
    auto size = fs::file_size(file, ec);
    if (ec) return Err("Couldn't read that file");
    // GD can only play songs that have an ID, so imports get one well above real Newgrounds songs.
    auto name = text(file.stem());
    int id = 9000000 + int((std::hash<std::string>{}(name) ^ size) % 900000);
    fs::path to = toPath(MusicDownloadManager::sharedState()->pathForSong(id));
    if (!fs::exists(to, ec)) {
        fs::copy_file(file, to, ec);
        if (ec) return Err("Couldn't copy the song: {}", ec.message());
    }
    importedID = id;
    editor->m_level->m_songID = id;
    songPath.clear();
    setSong(to, name);
    return Ok();
}

static std::vector<float> decode(FMOD::System* system, std::string const& path, int& rate) {
    std::vector<float> mono;
    FMOD::Sound* sound = nullptr;
    if (system->createSound(path.c_str(), FMOD_OPENONLY | FMOD_CREATESTREAM, nullptr, &sound) != FMOD_OK) return mono;
    FMOD_SOUND_FORMAT format;
    int channels = 0, bits = 0;
    float freq = 0;
    sound->getFormat(nullptr, &format, &channels, &bits);
    sound->getDefaults(&freq, nullptr);
    rate = int(freq);
    int const bytes = bits / 8;
    if (channels > 0 && bytes > 0) {
        std::vector<char> buf(size_t(channels) * bytes * 16384);
        for (;;) {
            unsigned int got = 0;
            auto res = sound->readData(buf.data(), unsigned(buf.size()), &got);
            size_t frames = got / (size_t(channels) * bytes);
            for (size_t i = 0; i < frames; ++i) {
                float sum = 0;
                for (int c = 0; c < channels; ++c) {
                    char const* at = buf.data() + (i * channels + c) * bytes;
                    if (format == FMOD_SOUND_FORMAT_PCMFLOAT) { float f; std::memcpy(&f, at, 4); sum += f; }
                    else if (bytes == 2) { int16_t v; std::memcpy(&v, at, 2); sum += v / 32768.f; }
                    else if (bytes == 4) { int32_t v; std::memcpy(&v, at, 4); sum += float(v / 2147483648.0); }
                    else if (bytes == 3) sum += float((int(uint8_t(at[0])) | int(uint8_t(at[1])) << 8 | int(int8_t(at[2])) * 65536) / 8388608.0);
                }
                mono.push_back(sum / channels);
            }
            if (res != FMOD_OK || got == 0) break;
        }
    }
    sound->release();
    return mono;
}

void Project::analyze(std::function<void()> done) {
    if (songPath.empty()) return;
    if (done) m_waiting.push_back(std::move(done));
    if (analyzing) return;
    analyzing = true;
    int job = ++m_job;
    auto system = FMODAudioEngine::sharedEngine()->m_system;
    std::thread([=, path = text(songPath)] {
        int rate = 0;
        auto pcm = decode(system, path, rate);
        auto result = love::analyze(pcm, rate);
        queueInMainThread([=] {
            auto& p = Project::get();
            if (p.m_job != job) return; // the song changed meanwhile
            p.analyzing = false;
            p.analyzed = !pcm.empty();
            if (p.analyzed) {
                double bpm = p.song.bpm, first = p.song.firstBeat;
                p.song = result;
                p.song.bpm = p.ownBeat ? bpm : std::round(result.bpm * 100) / 100;
                if (p.ownBeat) p.song.firstBeat = first;
            }
            for (auto& f : std::exchange(p.m_waiting, {})) f();
        });
    }).detach();
}

void Project::save(LevelEditorLayer* editor) const {
    auto taps = matjson::Value::array(), modes = matjson::Value::array();
    for (auto const& t : take.taps) { taps.push(t.t); taps.push(t.dur); }
    for (auto const& m : take.modes) { modes.push(m.t); modes.push(int(m.mode)); }
    auto v = matjson::Value::object();
    v["taps"] = taps;
    v["modes"] = modes;
    v["end"] = take.end;
    v["start"] = double(songStart);
    v["imported"] = importedID;
    v["own-beat"] = ownBeat;
    v["bpm"] = song.bpm;
    v["first-beat"] = song.firstBeat;
    v["song"] = text(songPath);
    v["name"] = songName;
    v["difficulty"] = cfg.difficulty;
    v["auto-modes"] = cfg.autoModes;
    v["auto-speed"] = cfg.autoSpeed;
    v["snap"] = cfg.snap;
    v["seed"] = int(cfg.seed);
    Mod::get()->setSavedValue(keyFor(editor), v);
}

void Project::open(LevelEditorLayer* editor) {
    int const job = m_job + 1; // drops any analysis still running for another level
    *this = {};
    m_job = job;
    auto v = Mod::get()->getSavedValue<matjson::Value>(keyFor(editor));
    if (v.isObject()) {
        auto num = [](matjson::Value const& x, double d = 0) { return x.asDouble().unwrapOr(d); };
        auto const& taps = v["taps"];
        for (size_t i = 0; i + 1 < taps.size(); i += 2) take.taps.push_back({num(taps[i]), num(taps[i + 1])});
        auto const& modes = v["modes"];
        for (size_t i = 0; i + 1 < modes.size(); i += 2)
            take.modes.push_back({num(modes[i]), love::Mode(std::clamp(int(num(modes[i + 1])), 0, 8))});
        take.end = num(v["end"]);
        songStart = float(num(v["start"]));
        importedID = int(num(v["imported"]));
        songName = v["name"].asString().unwrapOr("No song");
        cfg.difficulty = num(v["difficulty"], 0.5);
        cfg.autoModes = v["auto-modes"].asBool().unwrapOr(true);
        cfg.autoSpeed = v["auto-speed"].asBool().unwrapOr(true);
        cfg.snap = v["snap"].asBool().unwrapOr(true);
        cfg.seed = uint32_t(num(v["seed"], 1));
    }
    useLevelSong(editor);
    if (v.isObject() && v["own-beat"].asBool().unwrapOr(false) && v["song"].asString().unwrapOr("") == text(songPath)) {
        ownBeat = true;
        song.bpm = std::clamp(v["bpm"].asDouble().unwrapOr(120), 30.0, 400.0);
        song.firstBeat = std::max(0.0, v["first-beat"].asDouble().unwrapOr(0));
    }
}
