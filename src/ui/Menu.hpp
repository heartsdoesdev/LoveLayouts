#pragma once
#include <Geode/Geode.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/ui/Toggler.hpp>

class LoveMenu : public geode::Popup {
public:
    static void open(LevelEditorLayer* editor);
private:
    bool init(LevelEditorLayer* editor);
    void onExit() override;
    void refresh();
    void analyzeSong();
    void pickFile();
    void tapOut();
    void fromSong();
    void generate();
    void run();
    void showTier();
    geode::Button* button(std::string const& text, cocos2d::CCPoint at, cocos2d::CCSize size, bool primary, std::function<void()> action);
    geode::TextInput* field(char const* name, cocos2d::CCPoint at, std::function<void(double)> set);
    void toggle(char const* name, cocos2d::CCPoint at, bool& value);
    void card(char const* title, cocos2d::CCRect rect);

    LevelEditorLayer* m_editor = nullptr;
    cocos2d::CCLabelBMFont *m_song = nullptr, *m_status = nullptr, *m_pattern = nullptr, *m_tier = nullptr;
    geode::TextInput *m_bpm = nullptr, *m_firstBeat = nullptr, *m_from = nullptr;
    geode::async::TaskHolder<geode::utils::file::PickResult> m_pick;
    bool m_filling = false;
};
