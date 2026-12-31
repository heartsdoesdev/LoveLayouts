#pragma once
#include "core/Plan.hpp"
#include <Geode/Geode.hpp>
#include <filesystem>

// What the player has set up for the level that is open right now.
struct Project {
    std::filesystem::path songPath;
    std::string songName = "No song";
    int importedID = 0; // non-zero: file was imported and lives under this song ID
    bool analyzing = false, analyzed = false;
    bool ownBeat = false; // BPM or first beat were typed in, so detection must not replace them
    float songStart = 0;
    bool watchBuild = false;
    love::Analysis song;
    love::Take take;
    love::Settings cfg;

    static Project& get();
    void open(LevelEditorLayer* editor);        // load what was saved for this level
    void save(LevelEditorLayer* editor) const;
    bool useLevelSong(LevelEditorLayer* editor); // false if it isn't downloaded
    geode::Result<> importSong(LevelEditorLayer* editor, std::filesystem::path const& file);
    void analyze(std::function<void()> done);
private:
    int m_job = 0;
    std::vector<std::function<void()>> m_waiting;
    void setSong(std::filesystem::path path, std::string name);
};
