#pragma once
#include "../core/Library.hpp"
#include <Geode/Geode.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>

// LoveLayouts Intelligence, inside the game: which levels the generator learns from, and what it makes of them.
class IntelPage : public geode::Popup {
public:
    // Asks for the password first, once each time the game runs.
    static void open(LevelEditorLayer* editor);
private:
    static void show(LevelEditorLayer* editor);
    bool init(LevelEditorLayer* editor);
    ~IntelPage() override;
    void list();
    void findings();
    void row(love::Reference const& r, float y);
    void say(std::string const& text, bool good);
    void addByID();
    void starters();
    void saved();
    void thisLevel();
    void importFile();
    geode::Button* button(std::string const& text, cocos2d::CCPoint at, cocos2d::CCSize size, bool primary, std::function<void()> action);

    LevelEditorLayer* m_editor = nullptr;
    geode::ScrollLayer* m_list = nullptr;
    cocos2d::CCNode* m_facts = nullptr;
    cocos2d::CCLabelBMFont *m_count = nullptr, *m_tierName = nullptr;
    geode::TextInput* m_id = nullptr;
    geode::async::TaskHolder<geode::utils::file::PickManyResult> m_pick;
    size_t m_tier = 0;
};
