#include "Project.hpp"
#include "Runner.hpp"
#include "ui/Menu.hpp"
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>

using namespace geode::prelude;

struct $modify(LoveEditorUI, EditorUI) {
    struct Fields { CCMenu* menu = nullptr; };

    bool init(LevelEditorLayer* editor) {
        if (!EditorUI::init(editor)) return false;
        Runner::get().editorClosed(); // anything left from the previous level
        Project::get().open(editor);

        auto sprite = CCSprite::create("open.png"_spr);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(LoveEditorUI::onLoveLayouts));
        button->setID("open-button"_spr);
        auto menu = CCMenu::create();
        menu->setID("menu"_spr);
        menu->addChild(button);
        // Top left, just below the undo row.
        menu->setPosition({24, CCDirector::get()->getWinSize().height - 62});
        this->addChild(menu, 10);
        m_fields->menu = menu;
        return true;
    }

    void onLoveLayouts(CCObject*) {
        if (m_editorLayer->m_playbackMode != PlaybackMode::Not) return;
        LoveMenu::open(m_editorLayer);
    }

    void showUI(bool show) {
        EditorUI::showUI(show);
        if (m_fields->menu) m_fields->menu->setVisible(show);
    }
};

struct $modify(LoveBaseLayer, GJBaseGameLayer) {
    void update(float dt) {
        auto& runner = Runner::get();
        if (!runner.active(this)) return GJBaseGameLayer::update(dt);
        int const n = runner.updatesPerFrame();
        if (n == 1) return GJBaseGameLayer::update(dt);
        for (int i = 0; i < n && runner.active(this); ++i) GJBaseGameLayer::update(1 / 60.f);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (Runner::get().active(this)) Runner::get().step();
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        // The player's own clicks would spoil the run.
        if (Runner::get().active(this) && !Runner::get().injecting()) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

struct $modify(LoveEditorLayer, LevelEditorLayer) {
    void playerTookDamage(PlayerObject* player) {
        if (Runner::get().active(this)) return Runner::get().hit(player);
        LevelEditorLayer::playerTookDamage(player);
    }

    void onStopPlaytest() {
        LevelEditorLayer::onStopPlaytest();
        if (Runner::get().active(this)) Runner::get().playtestStopped();
    }
};
